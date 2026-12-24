#include "touch_cal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "display.h"
#include "obs_gfx.h"
#include "obs_theme.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "touch_cal";

#define NVS_NS        "periscope"
#define NVS_KEY       "touch_cal_p"   // portrait (upright, USB at the bottom)
#define NVS_KEY_LAND  "touch_cal"     // landscape, P0-P3: 320 x 240, USB on the right edge
#define CAL_MIN_Z     800     // ignore light, noisy contact while pressing/lifting
#define CAL_SAMPLES   32
#define CAL_MAX_ERR   12.0f   // px; worst residual allowed for a good fit
#define POLL_MS       20

static bool s_rot180, s_land;

void touch_cal_set_orientation(bool landscape, bool rot180)
{
    s_land = landscape;
    s_rot180 = rot180;
}

// Upright portrait (stored) -> screen. Landscape has the USB ports on the
// right: landscape x = portrait y, landscape y = 239 - portrait x.
static void to_screen(int px, int py, int *sx, int *sy)
{
    int x = px, y = py;
    if (s_land) {
        x = py;
        y = (PANEL_W - 1) - px;
    }
    if (s_rot180) {
        x = DISPLAY_W - 1 - x;
        y = DISPLAY_H - 1 - y;
    }
    *sx = x;
    *sy = y;
}

static esp_err_t load_key(const char *key, touch_cal_t *cal)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err;
    size_t len = sizeof *cal;
    err = nvs_get_blob(h, key, cal, &len);
    nvs_close(h);
    if (err == ESP_OK && len != sizeof *cal) err = ESP_ERR_INVALID_SIZE;
    return err;
}

esp_err_t touch_cal_save(const touch_cal_t *cal);

esp_err_t touch_cal_load(touch_cal_t *cal)
{
    esp_err_t err = load_key(NVS_KEY, cal);
    if (err == ESP_OK) return ESP_OK;
    touch_cal_t l;
    if (load_key(NVS_KEY_LAND, &l) != ESP_OK) return err;
    // Landscape had the USB ports on the right edge (Will, 2026-12-24), so
    // upright portrait is landscape turned a quarter: portrait x = 239 - ly,
    // portrait y = lx.
    *cal = (touch_cal_t){ -l.d, -l.e, (PANEL_W - 1) - l.f, l.a, l.b, l.c };
    ESP_LOGI(TAG, "converted the landscape calibration to portrait");
    return touch_cal_save(cal);
}

esp_err_t touch_cal_save(const touch_cal_t *cal)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, NVS_KEY, cal, sizeof *cal);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void touch_cal_map(const touch_cal_t *cal, const touch_sample_t *t, int *sx, int *sy)
{
    int x, y;
    to_screen((int)lroundf(cal->a * t->x + cal->b * t->y + cal->c),
              (int)lroundf(cal->d * t->x + cal->e * t->y + cal->f), &x, &y);
    *sx = x < 0 ? 0 : (x >= DISPLAY_W ? DISPLAY_W - 1 : x);
    *sy = y < 0 ? 0 : (y >= DISPLAY_H ? DISPLAY_H - 1 : y);
}

typedef struct {
    int tx, ty, idx;
    bool err;
} cal_draw_t;

static void draw_cal_cb(obs_canvas_t *c, void *vctx)
{
    const cal_draw_t *d = (const cal_draw_t *)vctx;
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    obs_aperture(c, 6, 6, DISPLAY_W - 12, DISPLAY_H - 12, OBS_DIM_GREEN, OBS_GREEN);

    const int cx = DISPLAY_W / 2, cy = DISPLAY_H / 2;
    if (d->err) {
        obs_card(c, cx - 96, cy - 26, 192, 52, OBS_RED_DARK, OBS_RED, OBS_RED);
        obs_text(c, cx, cy - 12, "FIT REJECTED", OBS_FONT_TITLE, OBS_RED, 180, OBS_ALIGN_CENTER);
        obs_micro(c, cx, cy + 10, "TAP FIRMLY ON EACH RETICLE", OBS_PAPER, OBS_ALIGN_CENTER);
        return;
    }

    obs_text(c, cx, cy - 20, "TOUCH CALIBRATION", OBS_FONT_HEAD, OBS_PAPER, DISPLAY_W - 32, OBS_ALIGN_CENTER);
    char buf[32];
    snprintf(buf, sizeof buf, "TAP RETICLE %d / 4", (d->idx + 1) & 7);
    obs_micro(c, cx, cy, buf, OBS_YELLOW, OBS_ALIGN_CENTER);
    obs_seg_bar(c, cx - 44, cy + 14, 88, 6, 4, (d->idx + 1) * 25, OBS_PINK);

    // Target-lock reticle at (tx, ty)
    obs_hline(c, d->tx - 12, d->tx + 12, d->ty, OBS_DIM_GREEN);
    obs_vline(c, d->tx, d->ty - 12, d->ty + 12, OBS_DIM_GREEN);
    obs_target_lock(c, d->tx, d->ty, 10, 4, OBS_PINK);
    obs_diamond_fill(c, d->tx, d->ty, 3, OBS_YELLOW);
}

static int cmp_u16(const void *a, const void *b)
{
    return (int)*(const uint16_t *)a - (int)*(const uint16_t *)b;
}

// Waits for one firm press and release; returns the median raw position.
static void wait_tap(uint16_t *rx, uint16_t *ry)
{
    uint16_t xs[CAL_SAMPLES], ys[CAL_SAMPLES];
    for (;;) {
        int n = 0, released = 0;
        touch_sample_t t;
        // wait for contact
        do {
            vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        } while (touch_read(&t) != ESP_OK || !t.pressed);
        // collect until lifted for 160 ms
        while (released < 8) {
            if (touch_read(&t) == ESP_OK && t.pressed) {
                released = 0;
                if (t.z >= CAL_MIN_Z && n < CAL_SAMPLES) {
                    xs[n] = t.x;
                    ys[n] = t.y;
                    n++;
                }
            } else {
                released++;
            }
            vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        }
        if (n >= 5) {
            qsort(xs, n, sizeof xs[0], cmp_u16);
            qsort(ys, n, sizeof ys[0], cmp_u16);
            *rx = xs[n / 2];
            *ry = ys[n / 2];
            return;
        }
        ESP_LOGW(TAG, "tap too light or short (%d firm samples), again", n);
    }
}

static float det3(const double m[3][3])
{
    return (float)(m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1])
                 - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
                 + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]));
}

// Least-squares solve of [x y 1] . p = target for p (Cramer on the normal equations).
static bool fit_axis(const float *x, const float *y, const float *tgt, int n, float p[3])
{
    double m[3][3] = { 0 }, v[3] = { 0 };
    for (int i = 0; i < n; i++) {
        const double r[3] = { x[i], y[i], 1.0 };
        for (int j = 0; j < 3; j++) {
            v[j] += r[j] * tgt[i];
            for (int k = 0; k < 3; k++) m[j][k] += r[j] * r[k];
        }
    }
    float d = det3(m);
    if (fabsf(d) < 1e-6f) return false;
    for (int c = 0; c < 3; c++) {
        double mc[3][3];
        for (int j = 0; j < 3; j++)
            for (int k = 0; k < 3; k++) mc[j][k] = (k == c) ? v[j] : m[j][k];
        p[c] = det3(mc) / d;
    }
    return true;
}

esp_err_t touch_cal_run(touch_cal_t *cal)
{
    const int inset = 24;
    const float tx[4] = { inset, DISPLAY_W - 1 - inset, DISPLAY_W - 1 - inset, inset };
    const float ty[4] = { inset, inset, DISPLAY_H - 1 - inset, DISPLAY_H - 1 - inset };
    float rx[4], ry[4];

    for (;;) {
        for (int i = 0; i < 4; i++) {
            cal_draw_t d = { (int)tx[i], (int)ty[i], i, false };
            obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_cal_cb, &d);
            uint16_t x, y;
            wait_tap(&x, &y);
            rx[i] = x;
            ry[i] = y;
            ESP_LOGI(TAG, "target %d (%d,%d): raw x=%u y=%u", i, (int)tx[i], (int)ty[i], x, y);
        }
        float px[3], py[3];
        bool ok = fit_axis(rx, ry, tx, 4, px) && fit_axis(rx, ry, ty, 4, py);
        float worst = 0;
        if (ok) {
            *cal = (touch_cal_t){ px[0], px[1], px[2], py[0], py[1], py[2] };
            for (int i = 0; i < 4; i++) {
                float ex = cal->a * rx[i] + cal->b * ry[i] + cal->c - tx[i];
                float ey = cal->d * rx[i] + cal->e * ry[i] + cal->f - ty[i];
                float e = sqrtf(ex * ex + ey * ey);
                if (e > worst) worst = e;
            }
        }
        ESP_LOGI(TAG, "fit %s, worst residual %.1f px: sx=%.5f*x%+.5f*y%+.1f sy=%.5f*x%+.5f*y%+.1f",
                 ok ? "ok" : "singular", worst, cal->a, cal->b, cal->c, cal->d, cal->e, cal->f);
        if (ok && worst <= CAL_MAX_ERR) {
            // fitted to the screen as shown: store it upright portrait
            if (s_rot180) {
                *cal = (touch_cal_t){ -cal->a, -cal->b, (DISPLAY_W - 1) - cal->c,
                                      -cal->d, -cal->e, (DISPLAY_H - 1) - cal->f };
            }
            if (s_land) {
                // portrait x = 239 - landscape y, portrait y = landscape x
                *cal = (touch_cal_t){ -cal->d, -cal->e, (PANEL_W - 1) - cal->f, cal->a, cal->b, cal->c };
            }
            display_fill(0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
            return ESP_OK;
        }
        cal_draw_t d = { 0, 0, 0, true };
        obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_cal_cb, &d);
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}
