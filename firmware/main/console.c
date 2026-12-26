#include "console.h"
#include "signals.h"
#include "scanner.h"

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "capture.h"
#include "chip.h"
#include "display.h"
#include "dsp.h"

#include "board.h"
#include "driver/gpio.h"
#if BOARD_CONSOLE_USJ
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#else
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#endif
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "console";
static uint32_t *s_buf, *s_best;   // CAP_HALF_WORDS each: PSRAM, or the heap only while a command runs

// Without PSRAM the two 64 KiB capture copies come from the heap per command.
static bool bufs_get(bool both)
{
    if (BOARD_HAS_PSRAM) return true;
    if (!s_buf) s_buf = heap_caps_malloc(CAP_HALF_WORDS * 4, MALLOC_CAP_DEFAULT);
    if (both && !s_best) s_best = heap_caps_malloc(CAP_HALF_WORDS * 4, MALLOC_CAP_DEFAULT);
    return s_buf && (!both || s_best);
}

static void bufs_put(void)
{
    if (BOARD_HAS_PSRAM) return;
    heap_caps_free(s_buf);
    heap_caps_free(s_best);
    s_buf = s_best = NULL;
}

static void show(const char *msg)
{
    // The screen belongs to the scanner; console results go to the log only.
    ESP_LOGI(TAG, "%s", msg);
}

static void dump(const cap_info_t *in, const uint32_t *words)
{
    printf("@CAP mhz=%lu div=%lu count=%lu half=%d changed0=%lu first0=%lu last0=%lu "
           "changed1=%lu first1=%lu last1=%lu power=%llu call_us=%lu done_bits=%08lx pos_max=%lu clken=%08lx a0800=%08lx "
           "owner=%08lx/%08lx/%08lx ctrl=%08lx/%08lx mode=%08lx/%08lx lane=%08lx/%08lx words=%d\n",
           in->mhz, in->divider, in->count, in->half,
           in->changed[0], in->first[0], in->last[0], in->changed[1], in->first[1], in->last[1],
           (unsigned long long)in->power, in->call_us, in->done_bits, in->pos_max, in->clken, in->a0800,
           in->owner_before, in->owner_during, in->owner_after,
           in->ctrl_before, in->ctrl_after, in->mode_before, in->mode_after,
           in->lane_before, in->lane_after, CAP_HALF_WORDS);
    const uint8_t *b = (const uint8_t *)words;
    char line[4 + 128 + 2];
    static const char hx[] = "0123456789abcdef";
    for (int off = 0; off < CAP_HALF_WORDS * 4; off += 64) {
        memcpy(line, "@HX ", 4);
        for (int i = 0; i < 64; i++) {
            line[4 + 2 * i] = hx[b[off + i] >> 4];
            line[5 + 2 * i] = hx[b[off + i] & 15];
        }
        line[132] = '\n';
        line[133] = 0;
        fputs(line, stdout);
    }
    printf("@END crc32=%08lx\n", (unsigned long)esp_rom_crc32_le(0, b, CAP_HALF_WORDS * 4));
    fflush(stdout);
}

static void heap_line(const char *head);

static void cmd_impl(char *line);

static void cmd(char *line)
{
    cmd_impl(line);
    bufs_put();
}

static void cmd_impl(char *line)
{
    char *argv[6] = { 0 };
    int argc = 0;
    for (char *t = strtok(line, " \t\r\n"); t && argc < 6; t = strtok(NULL, " \t\r\n")) argv[argc++] = t;
    if (argc == 0) return;

    if (!strcmp(argv[0], "tune") && argc == 2) {
        esp_err_t err = capture_tune(strtoul(argv[1], NULL, 0));
        printf("@OK tune %s mhz=%lu\n", esp_err_to_name(err), (unsigned long)capture_tuned_mhz());
    } else if ((!strcmp(argv[0], "cap") || !strcmp(argv[0], "best")) && argc >= 3) {
        uint32_t div = strtoul(argv[1], NULL, 0), n = strtoul(argv[2], NULL, 0);
        int tries = (!strcmp(argv[0], "best") && argc >= 4) ? atoi(argv[3]) : 1;
        if (tries < 1) tries = 1;
        if (!bufs_get(tries > 1)) {
            printf("@ERR cap no memory for the capture copies\n");
            return;
        }
        cap_info_t info, best = { 0 };
        esp_err_t err = ESP_FAIL;
        bool have = false;
        for (int i = 0; i < tries; i++) {
            err = capture_snapshot(div, n, s_buf, &info);
            if (err != ESP_OK) break;   // dump below shows the evidence
            if (!have || info.power > best.power) {
                best = info;
                if (tries > 1) memcpy(s_best, s_buf, CAP_HALF_WORDS * 4);
                have = true;
            }
            if ((i & 7) == 7) vTaskDelay(1);   // single core: let others run
        }
        if (!have) {
            dump(&info, s_buf);   // still send it: the sentinel scan is the evidence
            printf("@ERR cap %s\n", esp_err_to_name(err));
            return;
        }
        dump(&best, tries > 1 ? s_best : s_buf);
        char msg[60];
        snprintf(msg, sizeof msg, "CAP %luMHZ DIV%lu N%lu HALF%d CHG%lu %luUS", best.mhz, best.divider,
                 best.count, best.half, best.changed[best.half], best.call_us);
        show(msg);
    } else if (!strcmp(argv[0], "tcap") && argc >= 4) {
        // bench: tune, optional wait, capture at once (settling after a retune)
        uint32_t mhz = strtoul(argv[1], NULL, 0), div = strtoul(argv[2], NULL, 0), n = strtoul(argv[3], NULL, 0);
        uint32_t wait = argc >= 5 ? strtoul(argv[4], NULL, 0) : 0;
        cap_info_t info;
        if (!bufs_get(false)) {
            printf("@ERR tcap no memory\n");
            return;
        }
        capture_lock();
        int64_t t0 = esp_timer_get_time();
        esp_err_t err = capture_tune(mhz);
        int64_t t1 = esp_timer_get_time();
        if (wait) esp_rom_delay_us(wait);
        if (err == ESP_OK) err = capture_snapshot(div, n, s_buf, &info);
        capture_unlock();
        printf("@INFO tcap tune_us=%lld wait_us=%lu\n", t1 - t0, (unsigned long)wait);
        if (err != ESP_OK) {
            printf("@ERR tcap %s\n", esp_err_to_name(err));
            return;
        }
        dump(&info, s_buf);
    } else if (!strcmp(argv[0], "rd") && argc == 2) {
        uint32_t a = strtoul(argv[1], NULL, 16), v = 0;
        esp_err_t err = capture_read_reg(a, &v);
        printf("@OK rd %08lx=%08lx %s\n", (unsigned long)a, (unsigned long)v, esp_err_to_name(err));
#if CONFIG_IDF_TARGET_ESP32C5
    } else if (!strcmp(argv[0], "pp") && argc == 3) {
        // read-only hex dump of phy_param bytes (bench diagnostics)
        extern uint8_t phy_param[];
        unsigned off = strtoul(argv[1], NULL, 0), len = strtoul(argv[2], NULL, 0);
        if (off >= 0x438) off = 0x438;
        if (off + len > 0x438) len = 0x438 - off;
        printf("@OK pp %u", off);
        for (unsigned i = 0; i < len; i++) printf(" %02x", phy_param[off + i]);
        printf("\n");
#endif
    } else if (!strcmp(argv[0], "pin") && argc == 3) {
        // bench: drive a GPIO as an output (pin identification on new boards)
        const int n = atoi(argv[1]), v = atoi(argv[2]) != 0;
        if (n < 0 || n >= GPIO_NUM_MAX || !GPIO_IS_VALID_OUTPUT_GPIO(n)) {
            printf("@ERR pin %d is not an output\n", n);
            return;
        }
        gpio_set_direction(n, GPIO_MODE_INPUT_OUTPUT);
        gpio_set_level(n, v);
        printf("@OK pin %d=%d read %d\n", n, v, gpio_get_level(n));
    } else if (!strcmp(argv[0], "rxon")) {
        capture_rx_on();
        printf("@OK rxon\n");
    } else if (!strcmp(argv[0], "gain") && argc <= 2) {
        // manual gain (spec 9.1): gain <0-127> forces, gain -1 = AGC, no argument = show
        if (argc == 2 && capture_set_gain(atoi(argv[1])) != ESP_OK) {
            printf("@ERR gain 0-127 or -1\n");
            return;
        }
        uint32_t r = 0;
        capture_read_reg(CHIP_REG_RX_GAIN, &r);
        printf("@OK gain set=%d max=%u reg=%08lx\n", capture_gain(), capture_gain_max(), (unsigned long)r);
    } else if (!strcmp(argv[0], "pwr") && argc >= 3) {
        // bench (R-4, spec 7.1 A/B): pwr <mhz> <n> [div]. n captures of 2048 samples at one
        // tune, one tick (10 ms) apart; per capture the mean power (DC removed) and the largest |I|,|Q|.
        const uint32_t mhz = strtoul(argv[1], NULL, 0), div = argc > 3 ? strtoul(argv[3], NULL, 0) : 2;
        int n = atoi(argv[2]);
        if (n < 1 || n > 2000 || div > 7) { printf("@ERR pwr <mhz> <1-2000> [div]\n"); return; }
        float *p = malloc(n * sizeof *p);
        if (!p) { printf("@ERR pwr no memory\n"); return; }
        int clip = 0, got = 0, gmn = 127, gmx = 0;
        capture_lock();
        const uint32_t prev = capture_tuned_mhz();
        esp_err_t err = capture_tune(mhz);
        vTaskDelay(pdMS_TO_TICKS(5));
        for (int i = 0; i < n && err == ESP_OK; i++) {
            const uint32_t *w;
            cap_info_t info;
            if (capture_snapshot_fast(div, 2048, &w, &info) != ESP_OK) continue;
            int64_t si = 0, sq = 0, ss = 0;
            int pk = 0;
            for (int k = 0; k < 2048; k++) {
                int vi = (int)(w[k] & 0x3ff), vq = (int)((w[k] >> 10) & 0x3ff);
                vi = vi & 0x200 ? vi - 1024 : vi;
                vq = vq & 0x200 ? vq - 1024 : vq;
                si += vi; sq += vq; ss += vi * vi + vq * vq;
                const int a = abs(vi) > abs(vq) ? abs(vi) : abs(vq);
                if (a > pk) pk = a;
                const int g = (w[k] >> 20) & 0x7f;
                if (g < gmn) gmn = g;
                if (g > gmx) gmx = g;
            }
            const double mi = si / 2048.0, mq = sq / 2048.0;
            const double pw = ss / 2048.0 - mi * mi - mq * mq;
            p[got++] = 10.0f * log10f(pw > 1e-3 ? (float)pw : 1e-3f);
            if (pk >= 500) clip++;
            vTaskDelay(1);
        }
        if (prev) capture_tune(prev);
        capture_unlock();
        if (!got) { free(p); printf("@ERR pwr no captures\n"); return; }
        for (int i = 1; i < got; i++) {   // insertion sort: n is small
            const float v = p[i];
            int j = i - 1;
            while (j >= 0 && p[j] > v) { p[j + 1] = p[j]; j--; }
            p[j + 1] = v;
        }
#define PCT(q) p[(int)((got - 1) * (q) + 0.5f)]
        printf("@OK pwr mhz=%lu n=%d gain=%d..%d p10=%.1f p50=%.1f p90=%.1f p99=%.1f max=%.1f clip=%d\n",
               (unsigned long)mhz, got, gmn, gmx, PCT(0.10f), PCT(0.50f), PCT(0.90f), PCT(0.99f), p[got - 1], clip);
#undef PCT
        free(p);
    } else if (!strcmp(argv[0], "pangain") && argc == 2) {
        // panorama gain: pangain <0-127> forced, -1 = AGC
        scanner_set_pan_gain(atoi(argv[1]));
        printf("@OK pangain %d\n", atoi(argv[1]));
    } else if (!strcmp(argv[0], "drvfix") && argc == 2) {
        // bench A/B of the spec 7.1 driver-band step: drvfix <0|1>
        capture_set_driver_fix(atoi(argv[1]) != 0);
        printf("@OK drvfix %d chan=%u\n", atoi(argv[1]) != 0, capture_driver_channel());
    } else if (!strcmp(argv[0], "hold") && argc == 2) {
        capture_set_trigger_hold(strtoul(argv[1], NULL, 0));
        printf("@OK hold\n");
    } else if (!strcmp(argv[0], "scan") && argc == 3) {
        // scanner settings by table index: scan <rate 0-4> <avg 0-3>
        bool ok = scanner_set(atoi(argv[1]), atoi(argv[2]));
        printf(ok ? "@OK scan\n" : "@ERR scan <rate 0-4> <avg 0-3>\n");
    } else if (!strcmp(argv[0], "pan") && argc == 3) {
        // panorama by table index: pan <band 0-2> <avg 0-3>
        bool ok = scanner_pan(atoi(argv[1]), atoi(argv[2]));
        printf(ok ? "@OK pan\n" : "@ERR pan <band 0-2> <avg 0-3>\n");
    } else if (!strcmp(argv[0], "panfft") && argc == 2) {
        const int l = atoi(argv[1]);
        if (l == 0 || (l >= 5 && l <= 9)) { scanner_pan_fft(l); printf("@OK panfft\n"); }
        else printf("@ERR panfft <0 | 5-9>\n");
    } else if (!strcmp(argv[0], "drag") && argc == 2) {
        bool ok = scanner_drag(atoi(argv[1]));
        printf(ok ? "@OK drag\n" : "@ERR drag <dx -240..240, not 0>\n");
    } else if (!strcmp(argv[0], "sigs")) {
        // P5: classified signals seen in the last 5 s
        signals_log((uint32_t)(esp_timer_get_time() / 1000));
    } else if (!strcmp(argv[0], "sigtrace") && argc == 2) {
        signals_trace(atoi(argv[1]));
        printf("@OK sigtrace\n");
    } else if (!strcmp(argv[0], "tap") && argc == 3) {
        bool ok = scanner_tap(atoi(argv[1]), atoi(argv[2]));
        printf(ok ? "@OK tap\n" : "@ERR tap <x 0-239> <y 0-319>\n");
    } else if (!strcmp(argv[0], "go") && argc == 2) {
        // go <home|signals>: open a screen without taps (any layout)
        const int w = !strcmp(argv[1], "home") ? SCANNER_GO_HOME : !strcmp(argv[1], "signals") ? SCANNER_GO_SIGNALS : -1;
        printf(scanner_goto(w) ? "@OK go\n" : "@ERR go <home|signals>\n");
    } else if (!strcmp(argv[0], "touchlog") && argc == 2) {
        // touchlog <0|1>: log raw and screen position of each press and release
        scanner_touch_log(atoi(argv[1]) != 0);
        printf("@OK touchlog\n");
    } else if (!strcmp(argv[0], "find") && argc == 2) {
        // P4 find on one frequency: find <khz>
        bool ok = scanner_find(strtol(argv[1], NULL, 0));
        printf(ok ? "@OK find\n" : "@ERR find <khz 2200000-5900000>\n");
    } else if (!strcmp(argv[0], "dsptest") && argc >= 3) {
        // bench A/B: fast FFT vs the P2 reference on the same capture
        // dsptest <div> <blocks>
        const uint32_t div = strtoul(argv[1], NULL, 0), count = dsp_samples_for(atoi(argv[2]));
        // bench only: buffers from the heap while the command runs
        int16_t *a = heap_caps_malloc(DSP_N * 2, MALLOC_CAP_DEFAULT), *b = heap_caps_malloc(DSP_N * 2, MALLOC_CAP_DEFAULT);
        if (!a || !b) {
            free(a); free(b);
            printf("@ERR dsptest no memory\n");
            return;
        }
        const uint32_t *words;
        cap_info_t info;
        capture_lock();
        esp_err_t err = capture_snapshot_fast(div, count, &words, &info);
        int64_t t0 = esp_timer_get_time(), t1 = t0, t2 = t0;
        if (err == ESP_OK) {
            dsp_use_reference(true);
            dsp_spectrum(words, count, a);
            t1 = esp_timer_get_time();
            dsp_use_reference(false);
            dsp_spectrum(words, count, b);
            t2 = esp_timer_get_time();
            uint32_t pr[5];
            dsp_last_profile(pr);
            printf("@INFO dsp cycles: mean %lu, input %lu, fft %lu, acc %lu, out %lu\n",
                   (unsigned long)pr[0], (unsigned long)pr[1], (unsigned long)pr[2], (unsigned long)pr[3], (unsigned long)pr[4]);
        }
        capture_unlock();
        if (err != ESP_OK) {
            printf("@ERR dsptest %s\n", esp_err_to_name(err));
            free(a); free(b);
            return;
        }
        int maxd = 0, sum = 0, maxk = 0, amax = -32768;
        for (int k = 0; k < DSP_N; k++) {
            const int d = b[k] - a[k];
            sum += d;
            if ((d < 0 ? -d : d) > (maxd < 0 ? -maxd : maxd)) { maxd = d; maxk = k; }
            if (a[k] > amax) amax = a[k];
        }
        printf("@OK dsptest ref_us=%lld fast_us=%lld maxdiff_db10=%d at_bin=%d (ref %d fast %d) meandiff_db10=%d.%02d ref_peak_db10=%d floor_ref=%d floor_fast=%d\n",
               t1 - t0, t2 - t1, maxd, maxk, a[maxk], b[maxk], sum / DSP_N, (sum < 0 ? -sum : sum) * 100 / DSP_N % 100,
               amax, dsp_noise_floor(a), dsp_noise_floor(b));
        free(a); free(b);
    } else if (!strcmp(argv[0], "pandump")) {
        scanner_dump();
    } else if (!strcmp(argv[0], "holdclr")) {
        scanner_hold_reset();
        printf("@OK holdclr\n");
    } else if (!strcmp(argv[0], "tasks")) {
        // stack headroom per task (bytes never used since the task started)
        TaskStatus_t *ts = malloc(16 * sizeof *ts);
        if (!ts) { printf("@ERR tasks no memory\n"); return; }
        const UBaseType_t n = uxTaskGetSystemState(ts, 16, NULL);
        for (UBaseType_t i = 0; i < n; i++) {
            printf("@INFO task %-12s prio %2u free_stack_min %5u B\n", ts[i].pcTaskName, (unsigned)ts[i].uxCurrentPriority,
                   (unsigned)ts[i].usStackHighWaterMark * (unsigned)sizeof(StackType_t));
        }
        free(ts);
        printf("@OK tasks %u\n", (unsigned)n);
    } else if (!strcmp(argv[0], "heap")) {
        heap_line("@OK heap");
    } else if (!strcmp(argv[0], "ping")) {
        printf("@OK pong mhz=%lu\n", (unsigned long)capture_tuned_mhz());
    } else {
        printf("@ERR unknown: tune <mhz> | gain [idx|-1] | drvfix <0|1> | cap <div> <n> | best <div> <n> <tries> | rd <hexaddr> | scan <rate> <avg> | pan <band> <avg> | find <khz> | tap <x> <y> | tcap <mhz> <div> <n> [us] | heap | tasks | ping\n");
    }
    fflush(stdout);
}

// Heap figures: free now, the lowest free since the scanner started (the
// boot calibration's dip is in the boot log), and the largest block.
static void heap_line(const char *head)
{
    printf("%s internal free=%u runmin=%u largest=%u | psram free=%u runmin=%u largest=%u | up=%llds\n", head,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
           esp_timer_get_time() / 1000000);
}

static void heap_tick(void *arg)
{
    heap_line("I heapmon:");
}

static void console_task(void *arg)
{
    char line[96];
    for (;;) {
        if (fgets(line, sizeof line, stdin)) {
            cmd(line);
        } else {
            clearerr(stdin);
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
}

esp_err_t console_start(void)
{
#if BOARD_HAS_PSRAM
    s_buf = heap_caps_malloc(CAP_HALF_WORDS * 4, MALLOC_CAP_SPIRAM);
    s_best = heap_caps_malloc(CAP_HALF_WORDS * 4, MALLOC_CAP_SPIRAM);
    ESP_RETURN_ON_FALSE(s_buf && s_best, ESP_ERR_NO_MEM, TAG, "psram");
#endif

#if BOARD_CONSOLE_USJ
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    cfg.tx_buffer_size = 4096;
    cfg.rx_buffer_size = 512;
    ESP_RETURN_ON_ERROR(usb_serial_jtag_driver_install(&cfg), TAG, "usj driver");
    usb_serial_jtag_vfs_use_driver();
#else
    ESP_RETURN_ON_ERROR(uart_driver_install(CONFIG_ESP_CONSOLE_UART_NUM, 512, 4096, 0, NULL, 0), TAG, "uart driver");
    uart_vfs_dev_use_driver(CONFIG_ESP_CONSOLE_UART_NUM);
#endif
    setvbuf(stdin, NULL, _IONBF, 0);

    // heap low-water log every 5 minutes, from the esp_timer task (no new stack)
    static esp_timer_handle_t heap_timer;
    const esp_timer_create_args_t targs = { .callback = heap_tick, .name = "heapmon" };
    if (esp_timer_create(&targs, &heap_timer) == ESP_OK) esp_timer_start_periodic(heap_timer, 300 * 1000000LL);

    BaseType_t ok = xTaskCreate(console_task, "console", 4608, NULL, 3, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
