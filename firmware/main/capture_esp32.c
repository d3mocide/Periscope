// Dump-engine capture on the original ESP32 (docs/esp32-capture-mechanism.md).
// Receive-only: only dump-engine, DPORT dump-mode, ADC-force and RX-gain
// registers are written, plus the PHY's own tuning and receive-on calls.
#include "capture.h"

#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "soc/dport_access.h"
#include "soc/dport_reg.h"
#include "soc/rtc.h"

static const char *TAG = "capture";

// ---- Registers (spec section 3) ----
#define REG_DUMP_CTRL    0x60033d90u   // n bits 0-14, 40M bit 15, 16M bit 16, done 18, trigger 19, enable 31
#define REG_DUMP_STATUS  0x60033d94u   // low 15 bits = words written
#define REG_DUMP_LANE    0x60033dc4u
#define REG_ADC_CTRL     0x3ff460a0u   // bits 8, 9 = force the ADC on (DPORT space)
#define REG_RX_GAIN      0x3ff5c02cu   // index bits 24-31, manual bit 23, max bits 8-14 (DPORT space)
#define REG32(a)         (*(volatile uint32_t *)(uintptr_t)(a))

#define CTRL_COUNT_MASK  0x7fffu
#define CTRL_40M         (1u << 15)
#define CTRL_16M         (1u << 16)
#define CTRL_DONE        (1u << 18)
#define CTRL_TRIGGER     (1u << 19)
#define CTRL_ENABLE      (1u << 31)
#define ADC_FORCE        (3u << 8)
#define RX_GAIN_MANUAL   (1u << 23)
#define LANE_CAPTURE     0x03020100u   // spec open question 4: ESP-SDR's value first
#define DUMP_MODE_ALL    3u            // whole 64 KiB window to the dump engine
#define DONE_TIMEOUT_US  20000
#define MIN_COUNT        256           // spec section 4

// The capture window, reserved from the heap by components/capture_guard.
#define WINDOW_BASE      0x3ffe8000u
#define SENTINEL         0x5aa5c33cu   // bits 28-31 = 0x5: outside the 28-bit sample word

// ---- PHY entry points (spec section 6). Prototypes are ours. ----
extern void set_chanfreq(uint32_t mhz, uint32_t mode);                 // libphy.a
extern uint8_t ram_chip_i2c_readReg(uint8_t block, uint8_t host, uint8_t reg);
extern void ram_chip_i2c_writeReg(uint8_t block, uint8_t host, uint8_t reg, uint8_t data);
extern void rom_set_rf_freq_offset(uint32_t xtal_sel, uint32_t mhz, uint32_t offset);
extern void rom_pbus_workmode(void);
extern void rom_pbus_xpd_tx_off(void);
extern void rom_pbus_xpd_rx_on(uint32_t);
extern void rom_set_rxclk_en(uint32_t);

#define I2C_RF_PLL       0x62          // host 1, reg 0, bit 7 = fixed PLL capacitor
#define I2C_CKGEN        0x65          // host 4, reg 0, bit 4 = LO 5/6 divider
#define DIV56_LO_MHZ     1842
#define DIV56_HI_MHZ     2209
#define TUNE_MAX_MHZ     2900          // console reach; nothing received at 2950 (spec section 1)

static SemaphoreHandle_t s_lock;
static uint32_t s_mhz;
static uint32_t s_trigger_hold_us;
static int s_gain = -1;                // -1 = hardware AGC
static uint8_t s_gain_max;             // read at start-up (spec section 6)
static uint32_t s_xtal_sel;
static bool s_div56;

void capture_lock(void) { xSemaphoreTakeRecursive(s_lock, portMAX_DELAY); }
void capture_unlock(void) { xSemaphoreGiveRecursive(s_lock); }

void capture_set_trigger_hold(uint32_t us) { s_trigger_hold_us = us > 1000 ? 1000 : us; }

// ---- Gain (spec section 10): one write, clamped to the calibrated maximum ----
static void gain_apply(void)
{
    if (s_gain < 0) return;
    int g = s_gain;
    if (s_gain_max && g > s_gain_max) g = s_gain_max;
    const uint32_t v = (DPORT_REG_READ(REG_RX_GAIN) & 0x007fffffu) | RX_GAIN_MANUAL | ((uint32_t)g << 24);
    DPORT_REG_WRITE(REG_RX_GAIN, v);
}

// LO divider for 1842-2209 MHz (spec section 6). Returns true if it changed.
static bool lo_div56(bool on)
{
    if (on == s_div56) return false;
    uint8_t r = ram_chip_i2c_readReg(I2C_CKGEN, 4, 0);
    r = on ? (r | 0x10) : (r & ~0x10);
    ram_chip_i2c_writeReg(I2C_CKGEN, 4, 0, r);
    s_div56 = on;
    return true;
}

// Spec section 7, steps 1-5.
static void rx_setup(void)
{
    rom_pbus_workmode();
    rom_pbus_xpd_tx_off();
    rom_pbus_xpd_rx_on(1);
    rom_set_rxclk_en(1);
    gain_apply();   // the work-mode step releases a forced gain
}

static bool standard_channel(uint32_t mhz)
{
    return mhz == 2484 || (mhz >= 2412 && mhz <= 2472 && (mhz - 2412) % 5 == 0);
}

// PLL to pll_khz (spec section 6). Always through set_chanfreq.
static void pll_tune(uint32_t pll_khz)
{
    const uint32_t mhz = pll_khz / 1000, frac_khz = pll_khz % 1000;
    if (!frac_khz && standard_channel(mhz)) {
        set_chanfreq(mhz, 0);
        return;
    }
    set_chanfreq(2412, 0);   // calibrate on a real channel first
    const uint8_t r = ram_chip_i2c_readReg(I2C_RF_PLL, 1, 0);
    ram_chip_i2c_writeReg(I2C_RF_PLL, 1, 0, r & ~0x80);   // release the fixed PLL capacitor
    // the ESP32 offset is in 1/1024 MHz units
    rom_set_rf_freq_offset(s_xtal_sel, mhz, (frac_khz * 1024 + 500) / 1000);
}

static esp_err_t tune_impl(uint32_t mhz)
{
    if (mhz < DIV56_LO_MHZ || mhz > TUNE_MAX_MHZ) return ESP_ERR_INVALID_ARG;
    const bool div = mhz <= DIV56_HI_MHZ;
    pll_tune(div ? mhz * 1200 : mhz * 1000);   // 5/6 divider: PLL at 1.2x the request
    rx_setup();
    if (lo_div56(div)) esp_rom_delay_us(3000);  // step 6
    s_mhz = mhz;
    return ESP_OK;
}

esp_err_t capture_radio_init(void)
{
    s_lock = xSemaphoreCreateRecursiveMutex();
    if (!s_lock) return ESP_ERR_NO_MEM;
    switch (rtc_clk_xtal_freq_get()) {   // spec section 2: 40 -> 0, 26 -> 1, 24 -> 2
    case SOC_XTAL_FREQ_40M: s_xtal_sel = 0; break;
    case SOC_XTAL_FREQ_26M: s_xtal_sel = 1; break;
    case SOC_XTAL_FREQ_24M: s_xtal_sel = 2; break;
    default: ESP_LOGE(TAG, "unknown crystal"); return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    // Spec section 6 start-up. Mode NULL: no interface, nothing to send.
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
    ESP_RETURN_ON_ERROR(esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE), TAG, "channel 1");
    esp_log_level_set("wifi", ESP_LOG_WARN);

    capture_lock();
    rx_setup();
    const uint32_t g = DPORT_REG_READ(REG_RX_GAIN);
    s_gain_max = (g >> 8) & 0x7f;
    DPORT_REG_WRITE(REG_RX_GAIN, g & ~RX_GAIN_MANUAL);   // hardware AGC as default
    capture_unlock();
    ESP_LOGI(TAG, "radio up: Wi-Fi mode NULL, promiscuous, PS off; xtal sel %lu, gain max %u",
             (unsigned long)s_xtal_sel, s_gain_max);
    return ESP_OK;
}

void capture_rx_on(void)
{
    capture_lock();
    rx_setup();
    capture_unlock();
}

esp_err_t capture_tune(uint32_t mhz)
{
    capture_lock();
    esp_err_t err = tune_impl(mhz);
    capture_unlock();
    return err;
}

uint32_t capture_tuned_mhz(void) { return s_mhz; }

esp_err_t capture_set_gain(int index)
{
    if (index > 127) return ESP_ERR_INVALID_ARG;
    const int want = index < 0 ? -1 : index;
    if (want == s_gain) return ESP_OK;
    capture_lock();
    s_gain = want;
    if (s_gain < 0) DPORT_REG_WRITE(REG_RX_GAIN, DPORT_REG_READ(REG_RX_GAIN) & ~RX_GAIN_MANUAL);
    else gain_apply();
    capture_unlock();
    ESP_LOGI(TAG, "gain %s%d (calibrated max %u)", s_gain < 0 ? "AGC " : "forced ", s_gain, s_gain_max);
    return ESP_OK;
}

int capture_gain(void) { return s_gain; }
uint8_t capture_gain_max(void) { return s_gain_max; }
// 2.4 GHz only: the C5's 5 GHz driver step (its spec 7.1) has nothing to do here.
void capture_set_driver_fix(bool on) { (void)on; }
uint8_t capture_driver_channel(void) { return 1; }

esp_err_t capture_read_reg(uint32_t addr, uint32_t *val)
{
    if (addr & 3) return ESP_ERR_INVALID_ARG;
    if (addr >= 0x3ff00000u && addr <= 0x3ff7fffcu) *val = DPORT_REG_READ(addr);
    else if (addr >= 0x60000000u && addr <= 0x6003fffcu) *val = REG32(addr);
    else return ESP_ERR_INVALID_ARG;
    return ESP_OK;
}

static uint32_t rate_bits(uint32_t divider)
{
    return divider == 1 ? CTRL_40M : divider == 2 ? CTRL_16M : 0;
}

static inline int sx10(uint32_t v)
{
    v &= 0x3ff;
    return (v & 0x200) ? (int)v - 1024 : (int)v;
}

// Spec section 4 steps 2 and 5-11. Caller holds the capture lock and has
// put sentinels in the window. Interrupts stay on, as in ESP-SDR.
// cap_info_t reuse: owner_* = MAC_DUMP_MODE before/during/after,
// mode_* = ADC control before/after, clken = status, pos_max = status words.
static void dump_run(uint32_t divider, uint32_t count, cap_info_t *info)
{
    info->ctrl_before = REG32(REG_DUMP_CTRL);
    REG32(REG_DUMP_CTRL) = 0;                                                 // 2
    const uint32_t adc = DPORT_REG_READ(REG_ADC_CTRL);                         // 5
    info->mode_before = adc;
    DPORT_REG_WRITE(REG_ADC_CTRL, adc | ADC_FORCE);
    esp_rom_delay_us(2);
    const uint32_t sel = DPORT_REG_READ(DPORT_IRAM_DRAM_AHB_SEL_REG);          // 6
    info->owner_before = (sel & DPORT_MAC_DUMP_MODE_M) >> DPORT_MAC_DUMP_MODE_S;
    info->lane_before = REG32(REG_DUMP_LANE);
    DPORT_REG_WRITE(DPORT_IRAM_DRAM_AHB_SEL_REG,
                    (sel & ~DPORT_MAC_DUMP_MODE_M) | (DUMP_MODE_ALL << DPORT_MAC_DUMP_MODE_S));
    REG32(REG_DUMP_LANE) = LANE_CAPTURE;
    info->owner_during = (DPORT_REG_READ(DPORT_IRAM_DRAM_AHB_SEL_REG) & DPORT_MAC_DUMP_MODE_M) >> DPORT_MAC_DUMP_MODE_S;

    const uint32_t ctrl = (count & CTRL_COUNT_MASK) | rate_bits(divider) | CTRL_ENABLE;   // 7, source 0
    REG32(REG_DUMP_CTRL) = ctrl;
    const int64_t t0 = esp_timer_get_time();
    REG32(REG_DUMP_CTRL) = ctrl | CTRL_TRIGGER;                                // 8
    if (s_trigger_hold_us) esp_rom_delay_us(s_trigger_hold_us);
    REG32(REG_DUMP_CTRL) = ctrl;

    uint32_t c;                                                                // 9
    int64_t t1;
    do {
        c = REG32(REG_DUMP_CTRL);
        t1 = esp_timer_get_time();
    } while (!(c & CTRL_DONE) && t1 - t0 < DONE_TIMEOUT_US);
    info->ctrl_after = c;                                                      // 10
    info->clken = REG32(REG_DUMP_STATUS);
    info->pos_max = info->clken & CTRL_COUNT_MASK;
    REG32(REG_DUMP_CTRL) = 0;
    esp_rom_delay_us(10);

    DPORT_REG_WRITE(DPORT_IRAM_DRAM_AHB_SEL_REG, sel);                        // 11
    REG32(REG_DUMP_LANE) = info->lane_before;
    DPORT_REG_WRITE(REG_ADC_CTRL, (DPORT_REG_READ(REG_ADC_CTRL) & ~ADC_FORCE) | (adc & ADC_FORCE));
    info->owner_after = (DPORT_REG_READ(DPORT_IRAM_DRAM_AHB_SEL_REG) & DPORT_MAC_DUMP_MODE_M) >> DPORT_MAC_DUMP_MODE_S;
    info->lane_after = REG32(REG_DUMP_LANE);
    info->mode_after = DPORT_REG_READ(REG_ADC_CTRL);
    info->call_us = (uint32_t)(t1 - t0);
    info->done_bits = c & CTRL_DONE;
}

static bool args_ok(uint32_t divider, uint32_t count)
{
    return divider <= 2 && count >= MIN_COUNT && count <= CAP_MAX_SAMPLES;
}

static void info_start(cap_info_t *info, uint32_t divider, uint32_t count)
{
    memset(info, 0, sizeof *info);
    info->mhz = s_mhz;
    info->divider = divider;
    info->count = count;
}

static esp_err_t snapshot_impl(uint32_t divider, uint32_t count, uint32_t *out, cap_info_t *info)
{
    if (!args_ok(divider, count) || !out || !info) return ESP_ERR_INVALID_ARG;
    volatile uint32_t *win = (volatile uint32_t *)WINDOW_BASE;
    info_start(info, divider, count);
    for (int i = 0; i < CAP_HALF_WORDS; i++) win[i] = SENTINEL;               // 3
    dump_run(divider, count, info);

    // Step 12: every word below n changed, every word from n up untouched.
    uint32_t n = 0, first = 0, last = 0, below = 0;
    uint64_t p = 0;
    for (uint32_t i = 0; i < CAP_HALF_WORDS; i++) {
        const uint32_t w = win[i];
        out[i] = w;
        if (w == SENTINEL) continue;
        if (n == 0) first = i;
        last = i;
        n++;
        if (i < count) below++;
        const int iv = sx10(w), qv = sx10(w >> 10);
        p += (uint64_t)(iv * iv + qv * qv);
    }
    info->changed[0] = n;
    info->first[0] = first;
    info->last[0] = last;
    info->power = p;
    info->half = n ? 0 : -1;
    if (!info->done_bits) return ESP_ERR_TIMEOUT;
    if (!n) return ESP_ERR_NOT_FOUND;
    if (info->pos_max != count || below != count) return ESP_ERR_INVALID_SIZE;
    if (n != count) return ESP_ERR_INVALID_STATE;   // wrote past n
    return ESP_OK;
}

esp_err_t capture_snapshot(uint32_t divider, uint32_t count, uint32_t *half_out, cap_info_t *info)
{
    capture_lock();
    esp_err_t err = snapshot_impl(divider, count, half_out, info);
    capture_unlock();
    return err;
}

// Live path: sentinels only on the last expected word and the guard words.
esp_err_t capture_snapshot_fast(uint32_t divider, uint32_t count, const uint32_t **data, cap_info_t *info)
{
    if (!args_ok(divider, count) || !data || !info) return ESP_ERR_INVALID_ARG;
    volatile uint32_t *win = (volatile uint32_t *)WINDOW_BASE;
    info_start(info, divider, count);
    for (uint32_t i = count - 1; i < count + 4 && i < CAP_HALF_WORDS; i++) win[i] = SENTINEL;
    dump_run(divider, count, info);
    info->half = 0;
    *data = (const uint32_t *)win;
    if (!info->done_bits) return ESP_ERR_TIMEOUT;
    if (win[count - 1] == SENTINEL || info->pos_max != count) return ESP_ERR_INVALID_SIZE;
    if (win[count] != SENTINEL) return ESP_ERR_INVALID_STATE;
    return ESP_OK;
}
