#include "capture.h"

#include <string.h>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "capture";

// ---- Registers (spec section 3) ----
#define REG_SRAM_OWNER   0x60095004u   // bits 8-11 bank for the dump, bit 16 half
#define REG_DUMP_CTRL    0x600a9004u
#define REG_DUMP_MODE    0x600a9008u
#define REG_DUMP_LANE    0x600a9018u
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

// Dump control fields (spec section 3)
#define CTRL_COUNT_MASK  0x1ffffu
#define CTRL_TRIGGER     (1u << 19)
#define CTRL_ENABLE      (1u << 31)
#define CTRL_DONE_A      (1u << 18)    // open question 1: one of these two
#define CTRL_DONE_B      (1u << 22)
#define MODE_DIV_SHIFT   21
#define MODE_DIV_MASK    (7u << MODE_DIV_SHIFT)
#define MODE_SRC_SHIFT   17
#define MODE_SRC_MASK    (0xfu << MODE_SRC_SHIFT)
#define MODE_SRC_IQ      15u
#define OWNER_BANK_SHIFT 8
#define OWNER_BANK_MASK  (0xfu << OWNER_BANK_SHIFT)
#define OWNER_BANK1      2u
#define OWNER_HALF       (1u << 16)
#define DONE_TIMEOUT_US  20000

static portMUX_TYPE s_cap_mux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_mhz;
static uint32_t s_trigger_hold_us;

void capture_set_trigger_hold(uint32_t us)
{
    s_trigger_hold_us = us > 1000 ? 1000 : us;
}

esp_err_t capture_radio_init(void)
{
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

esp_err_t capture_tune(uint32_t mhz)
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

uint32_t capture_tuned_mhz(void)
{
    return s_mhz;
}

static inline int sx10(uint32_t v)
{
    v &= 0x3ff;
    return (v & 0x200) ? (int)v - 1024 : (int)v;
}

esp_err_t capture_snapshot(uint32_t divider, uint32_t count, uint32_t *half_out, cap_info_t *info)
{
    if (divider > 7 || count < 1 || count > CAP_MAX_SAMPLES || !half_out || !info) {
        return ESP_ERR_INVALID_ARG;
    }
    volatile uint32_t *bank1 = (volatile uint32_t *)BANK1_BASE;
    memset(info, 0, sizeof *info);
    info->mhz = s_mhz;
    info->divider = divider;
    info->count = count;

    // Sentinel fill (CPU owns bank 1 here; nothing else may use it).
    for (int i = 0; i < BANK1_WORDS; i++) bank1[i] = SENTINEL;

    info->owner_before = REG32(REG_SRAM_OWNER);
    info->ctrl_before = REG32(REG_DUMP_CTRL);
    info->mode_before = REG32(REG_DUMP_MODE);
    info->lane_before = REG32(REG_DUMP_LANE);

    // Whole capture inside a critical section; bank 1 is not touched here.
    // Only dump-engine registers are written: nothing here can transmit.
    portENTER_CRITICAL(&s_cap_mux);
    REG32(REG_DUMP_MODE) = (info->mode_before & ~(MODE_DIV_MASK | MODE_SRC_MASK))
                         | (divider << MODE_DIV_SHIFT) | (MODE_SRC_IQ << MODE_SRC_SHIFT);
    REG32(REG_SRAM_OWNER) = (info->owner_before & ~(OWNER_BANK_MASK | OWNER_HALF))
                          | (OWNER_BANK1 << OWNER_BANK_SHIFT) | OWNER_HALF;   // upper half
    info->owner_during = REG32(REG_SRAM_OWNER);
    const uint32_t ctrl = (info->ctrl_before & ~(CTRL_COUNT_MASK | CTRL_TRIGGER)) | CTRL_ENABLE | count;
    REG32(REG_DUMP_CTRL) = ctrl;
    int64_t t0 = esp_timer_get_time();
    REG32(REG_DUMP_CTRL) = ctrl | CTRL_TRIGGER;   // software trigger: pulse 1 then 0
    if (s_trigger_hold_us) esp_rom_delay_us(s_trigger_hold_us);
    REG32(REG_DUMP_CTRL) = ctrl;
    uint32_t c = 0, pos_max = 0;
    int64_t t1;
    do {
        c = REG32(REG_DUMP_CTRL);
        uint32_t pos = REG32(REG_DUMP_MODE) & 0x1ffffu;
        if (pos > pos_max) pos_max = pos;
        t1 = esp_timer_get_time();
    } while (!(c & (CTRL_DONE_A | CTRL_DONE_B)) && t1 - t0 < DONE_TIMEOUT_US);
    info->pos_max = pos_max;
    info->ctrl_after = c;
    info->mode_after = REG32(REG_DUMP_MODE);
    info->lane_after = REG32(REG_DUMP_LANE);
    REG32(REG_DUMP_CTRL) = info->ctrl_before;     // engine back as it was
    REG32(REG_DUMP_MODE) = info->mode_before;
    REG32(REG_SRAM_OWNER) = info->owner_before;   // hand bank 1 back to the CPU
    info->owner_after = REG32(REG_SRAM_OWNER);
    portEXIT_CRITICAL(&s_cap_mux);
    info->call_us = (uint32_t)(t1 - t0);
    info->done_bits = c & (CTRL_DONE_A | CTRL_DONE_B);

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
