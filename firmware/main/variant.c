#include "variant.h"

#include <stdio.h>
#include <string.h>

#include "board.h"
#include "board_pins.h"
#include "display.h"
#include "extras.h"
#include "obs_gfx.h"
#include "touch.h"

#include "driver/gpio.h"
#include "esp_chip_info.h"
#include "esp_efuse.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#if BOARD_VARIANT_CHECK

static const char *TAG = "variant";

#define NVS_NS   "periscope"
#define KEY_REC  "cyd_var"
#define FIX_OK   0x80        // fix bits are valid
#define FIX_INV  0x01
#define FIX_BGR  0x02
#define FIX_MX   0x04
#define HOLD_MS  2000

typedef struct {
    uint8_t mac[6];
    uint8_t fix;   // FIX_* bits
    uint8_t led;   // VARIANT_LED_*
} rec_t;

static rec_t s_rec;

static void save(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    esp_err_t err = nvs_set_blob(h, KEY_REC, &s_rec, sizeof s_rec);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "saved: fix %02x, led %d (%s)", s_rec.fix, s_rec.led, esp_err_to_name(err));
}

static void log_chip(void)
{
    esp_chip_info_t ci;
    esp_chip_info(&ci);
    uint32_t flash = 0;
    esp_flash_get_size(NULL, &flash);
    const uint32_t pkg = esp_efuse_get_pkg_ver();
    ESP_LOGI(TAG, "chip rev %d.%d, %d core(s), package %lu, flash %lu KB", ci.revision / 100, ci.revision % 100,
             ci.cores, (unsigned long)pkg, (unsigned long)(flash / 1024));
    if (ci.cores != 2 || flash < 4 * 1024 * 1024)
        ESP_LOGW(TAG, "not the ESP32-D0WD with 4 MB flash the 2.8\" boards carry");
}

void variant_load(bool force)
{
    uint8_t mac[6];
    esp_efuse_mac_get_default(mac);
    log_chip();
    rec_t r = { 0 };
    size_t n = sizeof r;
    nvs_handle_t h;
    bool have = false;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        have = nvs_get_blob(h, KEY_REC, &r, &n) == ESP_OK && n == sizeof r;
        nvs_close(h);
    }
    if (!have || memcmp(r.mac, mac, 6) != 0) {
        if (have) ESP_LOGW(TAG, "record is for another board (MAC differs); asking again");
        memset(&r, 0, sizeof r);
    }
    memcpy(r.mac, mac, 6);
    if (force) {
        r.fix = 0;
        r.led = VARIANT_LED_UNKNOWN;
    }
    s_rec = r;
    if (s_rec.fix & FIX_OK)
        display_fix_preset(s_rec.fix & FIX_INV, s_rec.fix & FIX_BGR, s_rec.fix & FIX_MX);
    ESP_LOGI(TAG, "%02x:%02x:%02x:%02x:%02x:%02x: panel fix %s, LED %s", mac[0], mac[1], mac[2], mac[3], mac[4],
             mac[5], s_rec.fix & FIX_OK ? "known" : "unknown",
             s_rec.led == VARIANT_LED_NEW ? "new pattern" : s_rec.led == VARIANT_LED_CLASSIC ? "classic" : "unknown");
}

void variant_apply_led(void)
{
    if (s_rec.led == VARIANT_LED_NEW) rgb_led_use_alt();
}

// ---- panel test pattern ----

typedef struct { int idx; } pat_t;

static void draw_pattern(obs_canvas_t *c, void *vctx)
{
    const pat_t *p = (const pat_t *)vctx;
    const int w = DISPLAY_W, h = DISPLAY_H;
    const int x0 = 16, bw = w - 32;
    char s[32];
    obs_fill(c, 0, 0, w, h, RGB565(64, 64, 64));
    obs_text(c, w / 2, 10, "DISPLAY CHECK", OBS_FONT_TITLE, COLOR_WHITE, w - 16, OBS_ALIGN_CENTER);
    snprintf(s, sizeof s, "SETTING %d OF 8", p->idx + 1);
    obs_micro(c, w / 2, 32, s, COLOR_WHITE, OBS_ALIGN_CENTER);

    const struct { uint16_t col; const char *name; } bars[3] = {
        { COLOR_RED, "RED" }, { COLOR_GREEN, "GREEN" }, { COLOR_BLUE, "BLUE" },
    };
    const int bh = h >= 400 ? 48 : 32;
    int y = 46;
    for (int i = 0; i < 3; i++, y += bh + 6) {
        obs_fill(c, x0, y, bw, bh, bars[i].col);
        obs_text(c, x0 + 8, y + bh / 2 - 8, bars[i].name, OBS_FONT_TITLE, COLOR_WHITE, 0, OBS_ALIGN_LEFT);
    }
    // White and black patches; inverted colours swap them.
    const int pw = bw / 2 - 4;
    obs_fill(c, x0, y, pw, bh, COLOR_WHITE);
    obs_text(c, x0 + pw / 2, y + bh / 2 - 8, "WHITE", OBS_FONT_TITLE, COLOR_BLACK, 0, OBS_ALIGN_CENTER);
    obs_fill(c, x0 + bw - pw, y, pw, bh, COLOR_BLACK);
    obs_text(c, x0 + bw - pw / 2, y + bh / 2 - 8, "BLACK", OBS_FONT_TITLE, COLOR_WHITE, 0, OBS_ALIGN_CENTER);
    y += bh + 12;
    // Text that reads backwards when the columns are mirrored.
    obs_text(c, x0, y, "<- LEFT", OBS_FONT_TITLE, COLOR_YELLOW, 0, OBS_ALIGN_LEFT);
    obs_text(c, x0 + bw, y, "RIGHT ->", OBS_FONT_TITLE, COLOR_CYAN, 0, OBS_ALIGN_RIGHT);
    y += 30;
    obs_micro(c, w / 2, y, "KEEP THE ONE WHERE EACH BAR", COLOR_WHITE, OBS_ALIGN_CENTER);
    obs_micro(c, w / 2, y + 12, "MATCHES ITS NAME AND THE", COLOR_WHITE, OBS_ALIGN_CENTER);
    obs_micro(c, w / 2, y + 24, "TEXT READS LEFT TO RIGHT", COLOR_WHITE, OBS_ALIGN_CENTER);
    obs_micro(c, w / 2, h - 40, "TAP: TRY THE NEXT ONE", COLOR_YELLOW, OBS_ALIGN_CENTER);
    obs_micro(c, w / 2, h - 26, "HOLD 2 S (SCREEN OR BOOT): KEEP", COLOR_YELLOW, OBS_ALIGN_CENTER);
}

static void draw_kept(obs_canvas_t *c, void *vctx)
{
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
    obs_text(c, DISPLAY_W / 2, DISPLAY_H / 2 - 8, "SAVED", OBS_FONT_HERO, COLOR_GREEN, 0, OBS_ALIGN_CENTER);
    obs_micro(c, DISPLAY_W / 2, DISPLAY_H / 2 + 20, "RELEASE TO GO ON", COLOR_WHITE, OBS_ALIGN_CENTER);
}

static bool pressed_now(void)
{
    touch_sample_t t;
    const bool tp = touch_read(&t) == ESP_OK && t.pressed;
    return tp || gpio_get_level(PIN_BOOT_BTN) == 0;
}

static void wait_release(void)
{
    int quiet = 0;
    while (quiet < 5) {
        quiet = pressed_now() ? 0 : quiet + 1;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void show_fix(int idx)
{
    display_set_fix(idx & FIX_INV, idx & FIX_BGR, idx & FIX_MX);
    pat_t p = { .idx = idx };
    obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_pattern, &p);
}

void variant_panel_check(void)
{
    if (s_rec.fix & FIX_OK) return;
    bool inv, bgr, mx;
    display_fix_get(&inv, &bgr, &mx);
    const int start = (inv ? FIX_INV : 0) | (bgr ? FIX_BGR : 0) | (mx ? FIX_MX : 0);
    ESP_LOGI(TAG, "display check: controller %04x, starting at fix %d", display_controller(), start);
    wait_release();
    int idx = start;
    show_fix(idx);
    const TickType_t give_up = xTaskGetTickCount() + pdMS_TO_TICKS(180000);
    while (xTaskGetTickCount() < give_up) {
        if (!pressed_now()) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        const TickType_t t0 = xTaskGetTickCount();
        bool kept = false;
        int up = 0;
        while (up < 3) {   // debounce the release
            up = pressed_now() ? 0 : up + 1;
            if (!kept && xTaskGetTickCount() - t0 >= pdMS_TO_TICKS(HOLD_MS)) {
                kept = true;
                obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_kept, NULL);
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
        if (kept) {
            s_rec.fix = FIX_OK | (uint8_t)idx;
            save();
            ESP_LOGI(TAG, "display check: kept fix %d (invert %d, %s, mirror X %d)", idx, !!(idx & FIX_INV),
                     idx & FIX_BGR ? "BGR" : "RGB", !!(idx & FIX_MX));
            display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
            return;
        }
        idx = (idx + 1) & 7;
        ESP_LOGI(TAG, "display check: trying fix %d", idx);
        show_fix(idx);
    }
    ESP_LOGW(TAG, "display check timed out; keeping the board default for now");
    display_set_fix(start & FIX_INV, start & FIX_BGR, start & FIX_MX);
}

// ---- LED question ----

typedef struct { int yes_x, no_x, by, bw, bh; } q_t;

static void draw_question(obs_canvas_t *c, void *vctx)
{
    const q_t *q = (const q_t *)vctx;
    const int w = DISPLAY_W;
    obs_fill(c, 0, 0, w, DISPLAY_H, COLOR_BLACK);
    obs_text(c, w / 2, 40, "LED CHECK", OBS_FONT_TITLE, COLOR_WHITE, w - 16, OBS_ALIGN_CENTER);
    obs_micro(c, w / 2, 76, "LOOK AT THE LED ON THE BACK", COLOR_WHITE, OBS_ALIGN_CENTER);
    obs_micro(c, w / 2, 92, "IS IT LIT RED?", COLOR_YELLOW, OBS_ALIGN_CENTER);
    obs_fill(c, q->yes_x, q->by, q->bw, q->bh, RGB565(0, 96, 0));
    obs_text(c, q->yes_x + q->bw / 2, q->by + q->bh / 2 - 8, "YES", OBS_FONT_TITLE, COLOR_WHITE, 0, OBS_ALIGN_CENTER);
    obs_fill(c, q->no_x, q->by, q->bw, q->bh, RGB565(128, 0, 0));
    obs_text(c, q->no_x + q->bw / 2, q->by + q->bh / 2 - 8, "NO", OBS_FONT_TITLE, COLOR_WHITE, 0, OBS_ALIGN_CENTER);
}

void variant_led_check(const touch_cal_t *cal)
{
    if (s_rec.led != VARIANT_LED_UNKNOWN || !cal) return;
    // GPIO 4 low: the red LED on classic boards, the amp enable on new-pattern
    // ones (both safe, revisions guide 10). GPIO 22 stays untouched.
    rgb_led_set(255, 0, 0);
    const int bw = DISPLAY_W / 2 - 24;
    const q_t q = { .yes_x = 16, .no_x = DISPLAY_W - 16 - bw, .by = DISPLAY_H / 2, .bw = bw, .bh = 64 };
    obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_question, (void *)&q);
    ESP_LOGI(TAG, "LED check: GPIO %d low, waiting for YES/NO", PIN_LED_R);
    wait_release();
    int ans = VARIANT_LED_UNKNOWN;
    const TickType_t give_up = xTaskGetTickCount() + pdMS_TO_TICKS(120000);
    bool was = false;
    while (ans == VARIANT_LED_UNKNOWN && xTaskGetTickCount() < give_up) {
        touch_sample_t t;
        if (touch_read(&t) == ESP_OK) {
            if (t.pressed && !was) {
                int x, y;
                touch_cal_map(cal, &t, &x, &y);
                if (y >= q.by && y < q.by + q.bh) {
                    if (x >= q.yes_x && x < q.yes_x + q.bw) ans = VARIANT_LED_CLASSIC;
                    else if (x >= q.no_x && x < q.no_x + q.bw) ans = VARIANT_LED_NEW;
                }
            }
            was = t.pressed;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    rgb_led_set(0, 0, 0);
    if (ans == VARIANT_LED_UNKNOWN) {
        ESP_LOGW(TAG, "LED check timed out; classic wiring for now");
        return;
    }
    s_rec.led = ans;
    save();
    if (ans == VARIANT_LED_NEW) {
        rgb_led_use_alt();
        rgb_led_set(255, 0, 0);   // red on the new pin, to show it worked
        speaker_beep(1320, 80);
        vTaskDelay(pdMS_TO_TICKS(400));
        rgb_led_set(0, 0, 0);
    }
    ESP_LOGI(TAG, "LED check: %s", ans == VARIANT_LED_NEW ? "new pattern (red on 22, amp enable on 4)" : "classic (red on 4)");
    wait_release();
}

#else

void variant_load(bool force) { (void)force; }
void variant_apply_led(void) {}
void variant_panel_check(void) {}
void variant_led_check(const touch_cal_t *cal) { (void)cal; }

#endif
