#include "capture.h"

#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_attr.h"
#include "esp_private/phy.h"
#include <sys/lock.h>
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "capture";

// ---- Registers (spec section 3) ----
#define REG_SRAM_OWNER   0x60095004u   // bits 8-11 bank for the dump, bit 16 half
#define REG_DUMP_CTRL    0x600a9004u
#define REG_DUMP_MODE    0x600a9008u
#define REG_DUMP_LANE    0x600a9018u
#define REG_DUMP_CLKEN   0x600a9c04u   // dump clock enables (spec 3.1 step 3)
#define REG_A0800        0x600a0800u   // unnamed; OR in bit 2 (spec 3.1 step 4)
#define REG_SRC15_GATE   0x600a20b4u   // bit 0 must be clear for source 15 (step 8)
#define REG32(a)         (*(volatile uint32_t *)(uintptr_t)(a))

#define BANK1_BASE       0x40820000u
#define BANK1_WORDS      (2 * CAP_HALF_WORDS)
#define SENTINEL         0x5aa5c33cu   // bits 28-31 = 0x5, an unlikely sample word

// ---- Private PHY library entry points (spec section 7) ----
// Prototypes are ours: the spec gives names and arguments, not types.
extern void phy_set_chanfreq(uint32_t mhz, uint32_t mode);
extern void phy_stop_tx_tone(uint32_t);
extern void phy_pbus_workmode(void);
extern void phy_pbus_xpd_tx_off(void);
extern void phy_pbus_xpd_rx_on(uint32_t);
extern void phy_set_rxclk_en(uint32_t);
// Spec section 10 (DC calibration). phy_param is 0x438 bytes; offsets are bytes.
extern uint8_t phy_param[];
extern void phy_adc_rate_cal_rxdc(void);
extern void phy_set_rx_gain_cal_dc(uint32_t, uint32_t, void *, void *);
extern void phy_set_rx_gain_table(uint32_t mhz, uint32_t);

// ---- Link-time wrappers (spec section 10.1; -Wl,--wrap in main/CMakeLists.txt) ----
// phy_chip_set_chan_ana(mhz) only reprograms the RF PLL. The DC calibration
// calls it with fixed reference frequencies (2432 MHz at 2.4 GHz); while
// s_meas_mhz is non-zero we substitute our LO, so DC is measured where we
// capture. Otherwise the argument passes through unchanged.
extern void __real_phy_chip_set_chan_ana(uint32_t mhz);
extern void __real_phy_set_rx_gain_cal_dc(uint32_t, uint32_t, void *, void *);
static volatile uint32_t s_meas_mhz;
static volatile uint32_t s_rxdc_calls;   // every DC measurement, ours or the PHY's own

// Bench diagnostics: what the PHY asked for while we were substituting.
#define WRAP_LOG 8
static volatile uint32_t s_wrap_n, s_wrap_args[WRAP_LOG];

void IRAM_ATTR __wrap_phy_chip_set_chan_ana(uint32_t mhz)
{
    uint32_t m = s_meas_mhz;
    if (m) {
        uint32_t n = s_wrap_n++;
        if (n < WRAP_LOG) s_wrap_args[n] = mhz;
    }
    __real_phy_chip_set_chan_ana(m ? m : mhz);
}

void __wrap_phy_set_rx_gain_cal_dc(uint32_t a, uint32_t b, void *c, void *d)
{
    s_rxdc_calls++;
    __real_phy_set_rx_gain_cal_dc(a, b, c, d);
}

#define REG_MANUAL_GAIN  0x600a702cu   // bit 23 = manual gain force (spec section 9)
#define PHY_FLAGS_OFF    148
#define PHY_FLAG_TX_LOOP 0x280u        // cleared: skip the TX loopback step
#define PHY_FLAG_DONE    0x480u

// Dump control fields (spec section 3)
#define CTRL_COUNT_MASK  0x1ffffu
#define CTRL_BIT17       (1u << 17)
#define CTRL_DONE        (1u << 18)
#define CTRL_TRIGGER     (1u << 19)
#define CTRL_BITS20_21   (3u << 20)
#define CTRL_ENABLE      (1u << 31)
#define MODE_DIV_SHIFT   21
#define MODE_DIV_MASK    (7u << MODE_DIV_SHIFT)
#define MODE_SRC_SHIFT   17
#define MODE_SRC_MASK    (0xfu << MODE_SRC_SHIFT)
#define MODE_SRC_IQ      15u
#define MODE_POS_MASK    0x1ffffu
#define LANE_FIELDS_MASK 0x00ffffffu
#define LANE_PLAIN_IQ    (24u | 25u << 6 | 26u << 12 | 27u << 18)   // = 0x006DA658 (spec hex is a slip)
#define LANE_ENABLE      (1u << 24)
#define OWNER_BANK_MASK  (0xfu << 8)
#define OWNER_BANK1      0x200u
#define OWNER_HALF       (1u << 16)
#define DONE_TIMEOUT_US  20000

static uint32_t s_mhz;
static SemaphoreHandle_t s_lock;

void capture_lock(void)
{
    xSemaphoreTakeRecursive(s_lock, portMAX_DELAY);
}

void capture_unlock(void)
{
    xSemaphoreGiveRecursive(s_lock);
}
static uint32_t s_trigger_hold_us;

void capture_set_trigger_hold(uint32_t us)
{
    s_trigger_hold_us = us > 1000 ? 1000 : us;
}

esp_err_t capture_radio_init(void)
{
    s_lock = xSemaphoreCreateRecursiveMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), TAG, "wifi init");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_NULL), TAG, "mode NULL");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
    ESP_RETURN_ON_ERROR(esp_wifi_set_ps(WIFI_PS_NONE), TAG, "ps off");
    wifi_promiscuous_filter_t none = { .filter_mask = 0 };
    err = esp_wifi_set_promiscuous_filter(&none);
    if (err != ESP_OK) ESP_LOGW(TAG, "promiscuous filter 0: %s", esp_err_to_name(err));
    ESP_RETURN_ON_ERROR(esp_wifi_set_promiscuous(true), TAG, "promiscuous");
    esp_log_level_set("wifi", ESP_LOG_WARN);
    ESP_LOGI(TAG, "radio up: Wi-Fi mode NULL, promiscuous, PS off");
    return ESP_OK;
}

void capture_rx_on(void)
{
    capture_lock();
    phy_stop_tx_tone(1);
    phy_pbus_workmode();
    phy_pbus_xpd_tx_off();
    phy_pbus_xpd_rx_on(1);
    phy_set_rxclk_en(1);
    capture_unlock();
}

static esp_err_t tune_impl(uint32_t mhz)
{
    if (mhz < 2000 || mhz > 6000) return ESP_ERR_INVALID_ARG;
    phy_set_chanfreq(mhz, 0);
    phy_stop_tx_tone(1);
    phy_pbus_workmode();
    phy_pbus_xpd_tx_off();
    phy_pbus_xpd_rx_on(1);
    phy_set_rxclk_en(1);
    s_mhz = mhz;
    return ESP_OK;
}

static uint32_t s_cal_mhz, s_cal_calls;   // our last calibration and the call count after it

static esp_err_t dc_cal_impl(cap_dccal_t *out)
{
    if (!s_mhz || !out) return ESP_ERR_INVALID_STATE;
    const uint32_t mhz = s_mhz;
    volatile uint32_t *flags = (volatile uint32_t *)(phy_param + PHY_FLAGS_OFF);
    memset(out, 0, sizeof *out);
    out->mhz = mhz;

    _lock_t phy_lock = phy_get_lock();                                         // 0 (interrupts stay on)
    _lock_acquire(&phy_lock);
    s_wrap_n = 0;
    __real_phy_chip_set_chan_ana(mhz);                                          // 1
    s_meas_mhz = mhz;
    out->gain_reg_before = REG32(REG_MANUAL_GAIN);
    REG32(REG_MANUAL_GAIN) = out->gain_reg_before & ~(1u << 23);                // 2
    out->band = phy_param[42];                                                 // 3
    out->flags_before = *flags;                                                // 4
    *flags = out->flags_before & ~PHY_FLAG_TX_LOOP;
    out->flags_cal = *flags;
    int64_t t0 = esp_timer_get_time();
    if (out->band) {                                                           // 5
        phy_set_rx_gain_cal_dc(0, 1, phy_param + 384, phy_param + 912);
    } else {
        phy_set_rx_gain_cal_dc(0, 1, phy_param + 312, phy_param + 896);
        phy_adc_rate_cal_rxdc();
        phy_set_rx_gain_cal_dc(1, 1, phy_param + 348, phy_param + 904);
    }
    *flags |= PHY_FLAG_DONE;                                                   // 6
    phy_set_rx_gain_table(mhz, 0);
    s_meas_mhz = 0;
    _lock_release(&phy_lock);
    out->flags_after = *flags;
    out->call_us = (uint32_t)(esp_timer_get_time() - t0);

    esp_err_t err = capture_tune(mhz);                                         // 7: full retune
    s_cal_mhz = mhz;
    s_cal_calls = s_rxdc_calls;
    out->wrap_n = s_wrap_n;
    for (int i = 0; i < WRAP_LOG; i++) out->wrap_args[i] = s_wrap_args[i];
    out->rxdc_calls = s_rxdc_calls;
    ESP_LOGI(TAG, "DC cal at %lu MHz (band %u): flags %08lx -> %08lx -> %08lx, %lu us, retune %s, rxdc calls %lu",
             (unsigned long)mhz, out->band, (unsigned long)out->flags_before, (unsigned long)out->flags_cal,
             (unsigned long)out->flags_after, (unsigned long)out->call_us, esp_err_to_name(err),
             (unsigned long)s_rxdc_calls);
    return err;
}

// True if our calibration matches the tuned LO and nothing has re-measured DC since.
bool capture_dc_cal_fresh(void)
{
    return s_cal_mhz && s_cal_mhz == s_mhz && s_cal_calls == s_rxdc_calls;
}

uint32_t capture_rxdc_calls(void)
{
    return s_rxdc_calls;
}

uint32_t capture_tuned_mhz(void)
{
    return s_mhz;
}

static inline int sx10(uint32_t v)
{
    v &= 0x3ff;
    return (v & 0x200) ? (int)v - 1024 : (int)v;
}

static inline void fence(void)
{
    __asm__ volatile("fence" ::: "memory");
}

// Step 8: checked once per boot (every access stalls ~0.82 ms, spec section 3).
static bool s_gate_checked;
static uint32_t s_gate_value;

// Spec section 3.1 arm / go / wait / stop. Caller holds the capture lock.
static void dump_run(uint32_t divider, uint32_t count, cap_info_t *info)
{
    // Spec section 3.1. Interrupts stay on (spec correction 2026-12-23): only
    // this code ever touches bank 1, and the heap can't reach it (section 2).
    // Only dump-engine and SRAM-owner registers are written; nothing here
    // can transmit.
    info->ctrl_before = REG32(REG_DUMP_CTRL);
    info->mode_before = REG32(REG_DUMP_MODE);
    info->lane_before = REG32(REG_DUMP_LANE);

    // Arm
    info->owner_before = REG32(REG_SRAM_OWNER);                               // 1
    REG32(REG_DUMP_CTRL) = 0;
    REG32(REG_DUMP_MODE) = (REG32(REG_DUMP_MODE) & ~MODE_DIV_MASK)             // 2
                         | (divider << MODE_DIV_SHIFT);
    REG32(REG_DUMP_CLKEN) = 0xffffffffu;                                       // 3
    REG32(REG_A0800) |= 0x4u;                                                  // 4
    REG32(REG_DUMP_CTRL) = count & CTRL_COUNT_MASK;                            // 5 (enable, 17, 20-21 clear)
    REG32(REG_DUMP_LANE) = (REG32(REG_DUMP_LANE) & ~LANE_FIELDS_MASK)          // 6
                         | LANE_PLAIN_IQ;
    REG32(REG_DUMP_LANE) |= LANE_ENABLE;
    REG32(REG_SRAM_OWNER) = (info->owner_before & ~(OWNER_BANK_MASK | OWNER_HALF))  // 7
                          | OWNER_BANK1 | OWNER_HALF;
    fence();
    info->owner_during = REG32(REG_SRAM_OWNER);
    if (!s_gate_checked) {                                                     // 8
        s_gate_value = REG32(REG_SRC15_GATE);
        if (s_gate_value & 1u) {
            REG32(REG_SRC15_GATE) = s_gate_value & ~1u;
        }
        s_gate_checked = true;
        ESP_LOGI(TAG, "source-15 gate 0x600a20b4 = %08lx at first capture", (unsigned long)s_gate_value);
    }
    REG32(REG_DUMP_MODE) = (REG32(REG_DUMP_MODE) & ~MODE_SRC_MASK)             // 9
                         | (MODE_SRC_IQ << MODE_SRC_SHIFT);
    info->clken = REG32(REG_DUMP_CLKEN);
    info->a0800 = REG32(REG_A0800);

    // Go
    uint32_t ctrl = REG32(REG_DUMP_CTRL) | CTRL_ENABLE;                        // 10
    REG32(REG_DUMP_CTRL) = ctrl;
    int64_t t0 = esp_timer_get_time();
    REG32(REG_DUMP_CTRL) = ctrl | CTRL_TRIGGER;
    if (s_trigger_hold_us) esp_rom_delay_us(s_trigger_hold_us);
    REG32(REG_DUMP_CTRL) = ctrl & ~CTRL_TRIGGER;

    // Wait and stop
    uint32_t c, pos_max = 0;                                                   // 11
    int64_t t1;
    do {
        c = REG32(REG_DUMP_CTRL);
        uint32_t pos = REG32(REG_DUMP_MODE) & MODE_POS_MASK;
        if (pos > pos_max) pos_max = pos;
        t1 = esp_timer_get_time();
    } while (!(c & CTRL_DONE) && t1 - t0 < DONE_TIMEOUT_US);
    info->ctrl_after = c;
    info->mode_after = REG32(REG_DUMP_MODE);                                   // 12
    info->lane_after = REG32(REG_DUMP_LANE);
    info->pos_max = pos_max;
    REG32(REG_DUMP_CTRL) = REG32(REG_DUMP_CTRL) & ~CTRL_ENABLE;                // 13
    REG32(REG_DUMP_CTRL) = 0;
    REG32(REG_SRAM_OWNER) = info->owner_before;
    fence();
    info->owner_after = REG32(REG_SRAM_OWNER);
    info->call_us = (uint32_t)(t1 - t0);
    info->done_bits = c & CTRL_DONE;
}


static esp_err_t snapshot_impl(uint32_t divider, uint32_t count, uint32_t *half_out, cap_info_t *info)
{
    if (divider > 7 || count < 1 || count > CAP_MAX_SAMPLES || !half_out || !info) {
        return ESP_ERR_INVALID_ARG;
    }
    volatile uint32_t *bank1 = (volatile uint32_t *)BANK1_BASE;
    memset(info, 0, sizeof *info);
    info->mhz = s_mhz;
    info->divider = divider;
    info->count = count;

    // Sentinel fill while the CPU owns bank 1.
    for (int i = 0; i < BANK1_WORDS; i++) bank1[i] = SENTINEL;
    fence();

    dump_run(divider, count, info);

    // Which half did the dump write, and how much of it?
    info->half = -1;
    for (int h = 0; h < 2; h++) {
        uint32_t n = 0, first = 0, last = 0;
        for (int i = 0; i < CAP_HALF_WORDS; i++) {
            if (bank1[h * CAP_HALF_WORDS + i] != SENTINEL) {
                if (n == 0) first = i;
                last = i;
                n++;
            }
        }
        info->changed[h] = n;
        info->first[h] = first;
        info->last[h] = last;
    }
    if (info->changed[0] || info->changed[1]) {
        info->half = info->changed[1] > info->changed[0] ? 1 : 0;
    }
    int h = info->half < 0 ? 1 : info->half;
    uint64_t p = 0;
    for (int i = 0; i < CAP_HALF_WORDS; i++) {
        uint32_t w = bank1[h * CAP_HALF_WORDS + i];
        half_out[i] = w;
        if (w != SENTINEL) {
            int iv = sx10(w), qv = sx10(w >> 10);
            p += (uint64_t)(iv * iv + qv * qv);
        }
    }
    info->power = p;
    return info->half < 0 ? ESP_ERR_NOT_FOUND : (info->done_bits ? ESP_OK : ESP_ERR_TIMEOUT);
}

esp_err_t capture_read_reg(uint32_t addr, uint32_t *val)
{
    if (addr < 0x60000000u || addr > 0x600ffffcu || (addr & 3)) return ESP_ERR_INVALID_ARG;
    *val = REG32(addr);
    return ESP_OK;
}

esp_err_t capture_tune(uint32_t mhz)
{
    capture_lock();
    esp_err_t err = tune_impl(mhz);
    capture_unlock();
    return err;
}

esp_err_t capture_dc_cal(cap_dccal_t *out)
{
    capture_lock();
    esp_err_t err = dc_cal_impl(out);
    capture_unlock();
    return err;
}

esp_err_t capture_snapshot(uint32_t divider, uint32_t count, uint32_t *half_out, cap_info_t *info)
{
    capture_lock();
    esp_err_t err = snapshot_impl(divider, count, half_out, info);
    capture_unlock();
    return err;
}

esp_err_t capture_snapshot_fast(uint32_t divider, uint32_t count, const uint32_t **data, cap_info_t *info)
{
    if (divider > 7 || count < 1 || count > CAP_MAX_SAMPLES || !data || !info) {
        return ESP_ERR_INVALID_ARG;
    }
    volatile uint32_t *half = (volatile uint32_t *)(BANK1_BASE + 4 * CAP_HALF_WORDS);
    memset(info, 0, sizeof *info);
    info->mhz = s_mhz;
    info->divider = divider;
    info->count = count;
    // Short-capture check: sentinels on the last expected word and the guard words.
    for (uint32_t i = count - 1; i < count + 4 && i < CAP_HALF_WORDS; i++) half[i] = SENTINEL;
    fence();
    dump_run(divider, count, info);
    info->half = 1;
    *data = (const uint32_t *)half;
    if (!info->done_bits) return ESP_ERR_TIMEOUT;
    if (half[count - 1] == SENTINEL) return ESP_ERR_INVALID_SIZE;   // short capture
    if (count < CAP_HALF_WORDS && half[count] != SENTINEL) return ESP_ERR_INVALID_STATE;   // overran
    return ESP_OK;
}
