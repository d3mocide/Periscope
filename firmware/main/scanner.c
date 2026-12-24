#include "scanner.h"

#include <stdio.h>
#include <string.h>

#include "board_pins.h"
#include "capture.h"
#include "display.h"
#include "dsp.h"
#include "touch.h"

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "scan";

// ---- Layout (landscape 320 x 240) ----
#define STATUS_Y    0
#define AXIS_Y      8
#define SPEC_Y      16
#define SPEC_H      80
#define WF_Y        (SPEC_Y + SPEC_H)
#define WF_H        112
#define BTN_Y       (WF_Y + WF_H)          // 208
#define BTN_H       (DISPLAY_H - BTN_Y)    // 32
#define BTN_N       5
#define BTN_W       (DISPLAY_W / BTN_N)    // 64

// Spectrum scale: floor - 10 dB at the bottom, 0.75 dB per pixel (60 dB span).
#define SPEC_BOTTOM_DB10  (-100)
#define SPEC_DB10_PER_PX  (7.5)
// Waterfall colour: floor - 5 dB .. floor + 45 dB over the palette.
#define WF_LO_DB10        (-50)
#define WF_SPAN_DB10      500

static const uint8_t RATE_DIV[] = { 0, 1, 2, 3, 5 };          // 80, 40, 20, 10, 4 MS/s
static const uint8_t RATE_MSPS[] = { 80, 40, 20, 10, 4 };
static const uint8_t STEPS[] = { 1, 5, 20 };
static const uint8_t AVGS[] = { 4, 8, 16, 24 };

typedef struct {
    uint32_t mhz;
    int rate, step, avg;          // indices into the tables above
    bool paused;
} scan_state_t;

static scan_state_t st = { .mhz = 2437, .rate = 2, .step = 1, .avg = 1 };

static int16_t s_db[DSP_N];
static int16_t s_col[DISPLAY_W];            // per-column peak of the bins it covers, dB*10
static int16_t s_floor = 0;                 // smoothed in-band floor, dB*10
static uint16_t s_pal[256];                 // waterfall palette, big-endian RGB565
static uint16_t *s_wf;                      // WF_H rows x DISPLAY_W, PSRAM ring
static int s_wf_head;                       // row index of the newest line

static void make_palette(void)
{
    for (int i = 0; i < 256; i++) {
        int r, g, b;
        if (i < 64)       { r = 0;              g = 0;              b = i * 4; }
        else if (i < 128) { r = 0;              g = (i - 64) * 4;   b = 255; }
        else if (i < 192) { r = (i - 128) * 4;  g = 255;            b = 255 - (i - 128) * 4; }
        else              { r = 255;            g = 255 - (i - 192) * 3; b = (i - 192) * 2; }
        s_pal[i] = DISPLAY_BE(RGB565(r, g, b));
    }
}

static void bins_to_columns(void)
{
    for (int c = 0; c < DISPLAY_W; c++) {
        int b0 = c * DSP_N / DISPLAY_W, b1 = (c + 1) * DSP_N / DISPLAY_W;
        int16_t m = s_db[b0];
        for (int b = b0 + 1; b < b1; b++) if (s_db[b] > m) m = s_db[b];
        s_col[c] = m;
    }
}

// ---- Row renderers ----
static void spec_row(int y, uint16_t *row, void *ctx)
{
    static const uint16_t BG = DISPLAY_BE(RGB565(0, 0, 0));
    static const uint16_t GRID = DISPLAY_BE(RGB565(40, 40, 40));
    static const uint16_t FILL = DISPLAY_BE(RGB565(0, 90, 120));
    static const uint16_t EDGE = DISPLAY_BE(RGB565(80, 255, 255));
    static const uint16_t CTR = DISPLAY_BE(RGB565(90, 40, 40));
    // dB*10 relative to floor at this row's bottom edge
    const int level = SPEC_BOTTOM_DB10 + (int)((SPEC_H - 1 - y) * SPEC_DB10_PER_PX);
    const int next = SPEC_BOTTOM_DB10 + (int)((SPEC_H - y) * SPEC_DB10_PER_PX);
    const bool grid = (level / 100) != (next / 100);   // every 10 dB
    for (int c = 0; c < DISPLAY_W; c++) {
        const int v = s_col[c] - s_floor;
        uint16_t px = grid ? GRID : BG;
        if (c == DISPLAY_W / 2) px = CTR;
        if (v >= next) px = FILL;
        else if (v >= level) px = EDGE;
        row[c] = px;
    }
}

static void wf_row(int y, uint16_t *row, void *ctx)
{
    const int r = (s_wf_head - y + WF_H) % WF_H;
    memcpy(row, s_wf + r * DISPLAY_W, DISPLAY_W * 2);
}

static void push_waterfall_line(void)
{
    s_wf_head = (s_wf_head + 1) % WF_H;
    uint16_t *line = s_wf + s_wf_head * DISPLAY_W;
    for (int c = 0; c < DISPLAY_W; c++) {
        int idx = (s_col[c] - s_floor - WF_LO_DB10) * 256 / WF_SPAN_DB10;
        line[c] = s_pal[idx < 0 ? 0 : (idx > 255 ? 255 : idx)];
    }
}

// ---- Text ----
static void fmt_mhz10(char *b, size_t n, int32_t mhz10)
{
    // tuning is clamped to 2200..5900 MHz, so this always fits
    snprintf(b, n, "%d.%d", (int)(mhz10 / 10) % 100000, (int)(mhz10 % 10 < 0 ? -(mhz10 % 10) : mhz10 % 10));
}

static void draw_axis(void)
{
    char l[16], m[16], r[16], line[80];
    const int32_t half10 = RATE_MSPS[st.rate] * 5;   // rate/2 in 0.1 MHz
    fmt_mhz10(l, sizeof l, st.mhz * 10 - half10);
    fmt_mhz10(m, sizeof m, st.mhz * 10);
    fmt_mhz10(r, sizeof r, st.mhz * 10 + half10);
    snprintf(line, sizeof line, "%-22.15s%-9.9s%22.15s", l, m, r);
    display_text(0, AXIS_Y, line, COLOR_GREY, COLOR_BLACK, 1);
}

static void draw_buttons(void)
{
    char lab[BTN_N][10];
    snprintf(lab[0], sizeof lab[0], "F-");
    snprintf(lab[1], sizeof lab[1], "F+");
    snprintf(lab[2], sizeof lab[2], "S%u", STEPS[st.step]);
    snprintf(lab[3], sizeof lab[3], "R%u", RATE_MSPS[st.rate]);
    snprintf(lab[4], sizeof lab[4], "A%u", AVGS[st.avg]);
    for (int i = 0; i < BTN_N; i++) {
        const int x = i * BTN_W;
        display_fill(x, BTN_Y, BTN_W, BTN_H, COLOR_GREY);
        display_fill(x + 2, BTN_Y + 2, BTN_W - 4, BTN_H - 4, COLOR_BLACK);
        const int tw = (int)strlen(lab[i]) * 12;
        display_text(x + (BTN_W - tw) / 2, BTN_Y + 9, lab[i], COLOR_WHITE, COLOR_BLACK, 2);
    }
}

static void retune(uint32_t mhz)
{
    if (mhz < 2200) mhz = 2200;
    if (mhz > 5900) mhz = 5900;
    st.mhz = mhz;
    esp_err_t err = capture_tune(mhz);
    ESP_LOGI(TAG, "tune %lu MHz: %s", (unsigned long)mhz, esp_err_to_name(err));
    draw_axis();
}

static volatile int s_req_rate = -1, s_req_avg = -1;   // console requests

bool scanner_set(int rate_idx, int avg_idx)
{
    if (rate_idx < 0 || rate_idx >= (int)sizeof RATE_DIV || avg_idx < 0 || avg_idx >= (int)sizeof AVGS) return false;
    s_req_avg = avg_idx;
    s_req_rate = rate_idx;
    return true;
}

static void on_tap(int x, int y)
{
    if (y >= BTN_Y) {
        switch (x / BTN_W) {
        case 0: retune(st.mhz - STEPS[st.step]); break;
        case 1: retune(st.mhz + STEPS[st.step]); break;
        case 2: st.step = (st.step + 1) % (int)sizeof STEPS; break;
        case 3: st.rate = (st.rate + 1) % (int)sizeof RATE_DIV; draw_axis(); break;
        case 4: st.avg = (st.avg + 1) % (int)sizeof AVGS; break;
        }
        draw_buttons();
    } else if (y >= SPEC_Y) {
        // tap on spectrum or waterfall: centre on that frequency (nearest MHz)
        const int32_t off10 = (x - DISPLAY_W / 2) * RATE_MSPS[st.rate] * 10 / DISPLAY_W;
        const int32_t mhz = (int32_t)st.mhz + (off10 >= 0 ? (off10 + 5) / 10 : (off10 - 5) / 10);
        if (mhz != (int32_t)st.mhz) retune((uint32_t)mhz);
    }
}

void scanner_run(const touch_cal_t *cal)
{
    if (dsp_init() != ESP_OK) ESP_LOGE(TAG, "dsp: no memory");
    s_wf = heap_caps_calloc(WF_H * DISPLAY_W, 2, MALLOC_CAP_SPIRAM);
    if (!s_wf) {
        ESP_LOGE(TAG, "waterfall: no memory");
        return;
    }
    make_palette();
    display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
    st.mhz = capture_tuned_mhz() ? capture_tuned_mhz() : 2437;
    draw_axis();
    draw_buttons();

    bool was_pressed = false;
    int last_btn = 1;
    int frames = 0;
    int64_t t_win = esp_timer_get_time(), t_cap = 0, t_dsp = 0, t_draw = 0;
    char status[96];
    int fps10 = 0;

    for (;;) {
        // ---- input ----
        touch_sample_t t;
        if (cal && touch_read(&t) == ESP_OK) {
            if (t.pressed && !was_pressed) {
                int sx, sy;
                touch_cal_map(cal, &t, &sx, &sy);
                on_tap(sx, sy);
            }
            was_pressed = t.pressed;
        }
        const int b = gpio_get_level(PIN_BOOT_BTN);
        if (b != last_btn) {
            if (!b) {
                st.paused = !st.paused;
                ESP_LOGI(TAG, "%s", st.paused ? "paused" : "running");
            }
            last_btn = b;
        }
        if (s_req_rate >= 0) {
            st.rate = s_req_rate; st.avg = s_req_avg; s_req_rate = -1;
            draw_axis(); draw_buttons();
        }
        if (st.paused) {
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }

        // ---- capture + DSP (bank 1 read in place, under the capture lock) ----
        const uint32_t count = dsp_samples_for(AVGS[st.avg]);
        const uint32_t *words;
        cap_info_t info;
        int64_t t0 = esp_timer_get_time();
        capture_lock();
        if (capture_tuned_mhz() != st.mhz) st.mhz = capture_tuned_mhz();   // host retuned us
        esp_err_t err = capture_snapshot_fast(RATE_DIV[st.rate], count, &words, &info);
        int64_t t1 = esp_timer_get_time();
        int blocks = err == ESP_OK ? dsp_spectrum(words, count, s_db) : 0;
        capture_unlock();
        int64_t t2 = esp_timer_get_time();
        if (!blocks) {
            ESP_LOGW(TAG, "capture %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        const int16_t fl = dsp_noise_floor(s_db);
        s_floor = (frames == 0 && s_floor == 0) ? fl : (int16_t)(s_floor + (fl - s_floor) / 4);
        bins_to_columns();
        int pk = 0;
        for (int c = 1; c < DISPLAY_W; c++) {
            if (c >= DISPLAY_W / 2 - 1 && c <= DISPLAY_W / 2 + 1) continue;   // skip the DC column
            if (s_col[c] > s_col[pk]) pk = c;
        }

        // ---- draw ----
        push_waterfall_line();
        display_render(0, SPEC_Y, DISPLAY_W, SPEC_H, spec_row, NULL);
        display_render(0, WF_Y, DISPLAY_W, WF_H, wf_row, NULL);
        char pkf[16];
        fmt_mhz10(pkf, sizeof pkf, (int32_t)st.mhz * 10 + (pk - DISPLAY_W / 2) * RATE_MSPS[st.rate] * 10 / DISPLAY_W);
        const int pkdb = (s_col[pk] - s_floor) / 10;
        snprintf(status, sizeof status, "%4lu MHZ %2u MS/S PK %s +%2d DB  %2d.%d FPS",
                 (unsigned long)st.mhz, RATE_MSPS[st.rate], pkf, pkdb, fps10 / 10, fps10 % 10);
        display_text(0, STATUS_Y, status, COLOR_YELLOW, COLOR_BLACK, 1);
        int64_t t3 = esp_timer_get_time();

        // ---- measured frame rate ----
        frames++;
        t_cap += t1 - t0; t_dsp += t2 - t1; t_draw += t3 - t2;
        const int64_t now = esp_timer_get_time();
        if (now - t_win >= 2000000) {
            fps10 = (int)(frames * 10000000LL / (now - t_win));
            ESP_LOGI(TAG, "%d.%d fps over %d frames | per frame: capture %lld us, dsp %lld us (%d FFTs), draw %lld us | %lu MHz %u MS/s avg %u floor %d.%d dB peak %s +%d dB",
                     fps10 / 10, fps10 % 10, frames, t_cap / frames, t_dsp / frames, blocks, t_draw / frames,
                     (unsigned long)st.mhz, RATE_MSPS[st.rate], AVGS[st.avg], s_floor / 10, (s_floor < 0 ? -s_floor : s_floor) % 10, pkf, pkdb);
            frames = 0; t_cap = t_dsp = t_draw = 0; t_win = now;
        }
        vTaskDelay(1);   // single core: always yield
    }
}
