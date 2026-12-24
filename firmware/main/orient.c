#include "orient.h"

#include <stdlib.h>

#include "display.h"
#include "touch.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "orient";

#define NVS_NS     "periscope"
#define KEY_UP     "orient_up"    // panel variant that is upright (USB at the bottom)
#define KEY_FLIP   "orient_flip"  // user turned the screen 180 degrees
#define KEY_LAND   "orient_land"  // landscape (USB on the right)

static uint8_t s_up = 0xff;   // 0xff = not known yet
static uint8_t s_flip, s_land;

static uint8_t get_u8(const char *key, uint8_t dflt)
{
    nvs_handle_t h;
    uint8_t v = dflt;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, key, &v) != ESP_OK) v = dflt;
        nvs_close(h);
    }
    return v;
}

static void set_u8(const char *key, uint8_t v)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, v);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void apply(void)
{
    const int up = s_up == 0xff ? 0 : s_up;
    display_set_mode(s_land, up ^ s_flip);
    touch_cal_set_orientation(s_land, s_flip);
}

void orient_init(void)
{
    s_up = get_u8(KEY_UP, 0xff);
    s_flip = get_u8(KEY_FLIP, 0) ? 1 : 0;
    s_land = get_u8(KEY_LAND, 0) ? 1 : 0;
    if (s_up != 0xff) s_up &= 1;
    apply();
    ESP_LOGI(TAG, "upright variant %s, flipped %d, %s", s_up == 0xff ? "unknown" : (s_up ? "1" : "0"), s_flip,
             s_land ? "landscape" : "portrait");
}

bool orient_flipped(void)
{
    return s_flip;
}

bool orient_landscape(void)
{
    return s_land;
}

void orient_set_landscape(bool on)
{
    s_land = on ? 1 : 0;
    set_u8(KEY_LAND, s_land);
    apply();
    ESP_LOGI(TAG, "%s", s_land ? "landscape" : "portrait");
}

void orient_toggle_flip(void)
{
    s_flip ^= 1;
    set_u8(KEY_FLIP, s_flip);
    apply();
    ESP_LOGI(TAG, "flipped %d", s_flip);
}

bool orient_check(const touch_cal_t *cal, int timeout_ms)
{
    if (s_up != 0xff) return true;
    if (!cal) return false;
    // Show variant 0 and a box in the top-left quarter. The calibration maps
    // taps to upright coordinates, so a tap near the box means variant 0 is
    // upright; a tap near the opposite corner means variant 1 is.
    display_set_mode(false, 0);
    touch_cal_set_orientation(false, false);
    const int bx = 40, by = 56, bw = 50, bh = 50;
    const int cx = bx + bw / 2, cy = by + bh / 2;
    display_fill(bx, by, bw, bh, COLOR_YELLOW);
    display_text(8, 150, "TAP THE YELLOW", COLOR_WHITE, COLOR_BLACK, 2);
    display_text(8, 170, "BOX (ONE TIME,", COLOR_WHITE, COLOR_BLACK, 2);
    display_text(8, 190, "SETS SCREEN", COLOR_WHITE, COLOR_BLACK, 2);
    display_text(8, 210, "ORIENTATION)", COLOR_WHITE, COLOR_BLACK, 2);
    ESP_LOGI(TAG, "orientation check: waiting %d ms for a tap", timeout_ms);
    const TickType_t end = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    bool was = true;   // wait for a release first
    while (xTaskGetTickCount() < end) {
        touch_sample_t t;
        if (touch_read(&t) == ESP_OK) {
            if (t.pressed && !was) {
                int x, y;
                touch_cal_map(cal, &t, &x, &y);
                const int d0 = abs(x - cx) + abs(y - cy);
                const int d1 = abs(x - (DISPLAY_W - 1 - cx)) + abs(y - (DISPLAY_H - 1 - cy));
                ESP_LOGI(TAG, "tap at upright (%d,%d): distance %d to the box, %d to its mirror", x, y, d0, d1);
                if (d0 < 70 || d1 < 70) {
                    s_up = d0 <= d1 ? 0 : 1;
                    set_u8(KEY_UP, s_up);
                    ESP_LOGI(TAG, "upright variant is %d (saved)", s_up);
                    apply();
                    return true;
                }
            }
            was = t.pressed;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    ESP_LOGW(TAG, "orientation check timed out; using variant 0 for now");
    apply();
    return false;
}
