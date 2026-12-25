#include "boot.h"

#include <stdio.h>
#include <string.h>

#include "display.h"
#include "obs_gfx.h"
#include "obs_theme.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "boot";

#define LAND     display_landscape()
#define HDR_H    (LAND ? 34 : 42)
#define AP_X     6
#define AP_Y     (LAND ? 38 : 46)
#define AP_W     (DISPLAY_W - 12)
#define AP_H     (LAND ? 166 : 224)
#define ROW_Y0   (LAND ? 45 : 56)
#define ROW_H    (LAND ? 13 : 17)
#define DOCK_Y   (DISPLAY_H - (LAND ? 32 : 44))
#define MAX_ROWS 13

static struct {
    char name[10];
    char detail[18];
    int8_t result;   // -1 running
} s_rows[MAX_ROWS];
static int s_n, s_total;
static size_t s_free0;
static int64_t s_t0;
static char s_msg[48];
static uint16_t s_msg_color;

static uint16_t map_msg_color(uint16_t c)
{
    if (c == COLOR_GREEN) return OBS_OK_MINT;
    if (c == COLOR_YELLOW) return OBS_YELLOW;
    if (c == COLOR_RED) return OBS_RED;
    if (c == COLOR_GREY) return OBS_SLATE;
    if (c == COLOR_CYAN) return OBS_GREEN;
    return c;
}

static void draw_row_into(obs_canvas_t *c, int i)
{
    if (i < 0 || i >= MAX_ROWS || !s_rows[i].name[0]) return;
    static const char *const RES[] = { "OK", "FAIL", "NONE", "SKIP" };
    const uint16_t COL[] = { OBS_OK_MINT, OBS_RED, OBS_SLATE, OBS_BORDER };
    const int y = ROW_Y0 + i * ROW_H;
    const int r = s_rows[i].result;
    const uint16_t rc = r < 0 ? OBS_YELLOW : COL[r];
    const char *rt = r < 0 ? "..." : RES[r];
    const bool solid = (r == BOOT_OK || r == BOOT_FAIL || r < 0);

    // Clear inner row strip on Void Ink
    obs_fill(c, AP_X + 4, y, AP_W - 8, ROW_H, OBS_VOID_INK);

    // Status indicator dot
    const int dy = y + (ROW_H - 3) / 2;
    if (solid) obs_fill(c, AP_X + 8, dy, 3, 3, rc);
    else obs_rect(c, AP_X + 8, dy, 3, 3, rc);

    if (LAND) {
        const int ty = y + 3;
        obs_micro(c, AP_X + 16, ty, s_rows[i].name, OBS_PAPER, OBS_ALIGN_LEFT);
        if (s_rows[i].detail[0]) {
            obs_micro(c, AP_X + 94, ty, s_rows[i].detail, OBS_SLATE, OBS_ALIGN_LEFT);
        }
        obs_micro(c, AP_X + AP_W - 10, ty, rt, rc, OBS_ALIGN_RIGHT);
    } else {
        obs_text(c, AP_X + 15, y + 4, s_rows[i].name, OBS_FONT_MONO, OBS_PAPER, 74, OBS_ALIGN_LEFT);
        if (s_rows[i].detail[0]) {
            obs_micro(c, AP_X + 92, y + 5, s_rows[i].detail, OBS_SLATE, OBS_ALIGN_LEFT);
        }
        obs_micro(c, AP_X + AP_W - 10, y + 5, rt, rc, OBS_ALIGN_RIGHT);
    }
}

static void draw_dock_into(obs_canvas_t *c)
{
    const int dh = DISPLAY_H - DOCK_Y;
    obs_fill(c, 0, DOCK_Y, DISPLAY_W, dh, OBS_PANEL_DARK);
    obs_hline(c, 0, DISPLAY_W - 1, DOCK_Y, OBS_BORDER);
    obs_hline(c, 0, 18, DOCK_Y, OBS_GREEN);
    obs_hline(c, DISPLAY_W - 19, DISPLAY_W - 1, DOCK_Y, OBS_GREEN);

    const int pct = s_total ? (s_n * 100 / s_total) : 0;
    const int segs = LAND ? 32 : 24;
    const int bar_y = DOCK_Y + (LAND ? 6 : 8);
    const int bar_h = LAND ? 6 : 8;
    obs_seg_bar(c, 10, bar_y, DISPLAY_W - 20, bar_h, segs, pct, OBS_GREEN);

    const int msg_y = DOCK_Y + (LAND ? 18 : 24);
    obs_micro(c, DISPLAY_W / 2, msg_y, s_msg, map_msg_color(s_msg_color), OBS_ALIGN_CENTER);
}

static void draw_full_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);

    // Header band
    obs_fill(c, 0, 0, DISPLAY_W, HDR_H, OBS_PANEL_DARK);
    obs_hline(c, 0, DISPLAY_W - 1, HDR_H - 1, OBS_BORDER);
    obs_hline(c, 0, 18, HDR_H - 1, OBS_GREEN);
    obs_hline(c, DISPLAY_W - 19, DISPLAY_W - 1, HDR_H - 1, OBS_GREEN);

    const int mr = LAND ? 11 : 13;
    obs_periscope_mark(c, 22, HDR_H / 2, mr);
    obs_text(c, 42, LAND ? 5 : 7, "PERISCOPE", OBS_FONT_TITLE, OBS_PAPER, DISPLAY_W - 108, OBS_ALIGN_LEFT);

    char ver[40];
    snprintf(ver, sizeof ver, "%.24s // POST", esp_app_get_description()->version);
    obs_micro(c, 42, LAND ? 22 : 27, ver, OBS_SLATE, OBS_ALIGN_LEFT);
    obs_pill(c, DISPLAY_W - 56, LAND ? 8 : 10, 50, 14, "BOOT", OBS_BADGE_LIVE);

    // Octagonal diagnostic aperture
    obs_aperture(c, AP_X, AP_Y, AP_W, AP_H, OBS_DIM_GREEN, OBS_GREEN);

    for (int i = 0; i < MAX_ROWS; i++) {
        if (s_rows[i].name[0]) draw_row_into(c, i);
    }

    draw_dock_into(c);
}

static void draw_row_cb(obs_canvas_t *c, void *ctx)
{
    draw_row_into(c, *(const int *)ctx);
}

static void draw_dock_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    draw_dock_into(c);
}

static void draw_row(int i)
{
    const int y = ROW_Y0 + i * ROW_H;
    obs_render(AP_X + 4, y, AP_W - 8, ROW_H, draw_row_cb, &i);
}

static void draw_dock(void)
{
    obs_render(0, DOCK_Y - 1, DISPLAY_W, DISPLAY_H - DOCK_Y + 1, draw_dock_cb, NULL);
}

void boot_begin(int n_steps)
{
    s_total = n_steps;
    s_n = 0;
    memset(s_rows, 0, sizeof s_rows);
    s_t0 = esp_timer_get_time();
    snprintf(s_msg, sizeof s_msg, "INITIALIZING OBSERVATORY...");
    s_msg_color = OBS_SLATE;
    obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_full_cb, NULL);
}

void boot_redraw(void)
{
    obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_full_cb, NULL);
}

void boot_step(const char *name)
{
    if (s_n >= MAX_ROWS) return;
    snprintf(s_rows[s_n].name, sizeof s_rows[s_n].name, "%s", name);
    s_rows[s_n].detail[0] = 0;
    s_rows[s_n].result = -1;
    s_free0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    draw_row(s_n);
}

void boot_done(boot_result_t r, const char *detail)
{
    if (s_n >= MAX_ROWS) return;
    s_rows[s_n].result = (int8_t)r;
    snprintf(s_rows[s_n].detail, sizeof s_rows[s_n].detail, "%s", detail ? detail : "");
    draw_row(s_n);
    const size_t f = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    static const char *const RES[] = { "ok", "FAIL", "none", "skip" };
    ESP_LOGI(TAG, "%-8s %-4s %-13s internal %+6d B (free %u, low %u) at %lld ms", s_rows[s_n].name, RES[r],
             s_rows[s_n].detail, (int)f - (int)s_free0, (unsigned)f,
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL), (esp_timer_get_time() - s_t0) / 1000);
    s_n++;
    draw_dock();
}

void boot_done_err(esp_err_t err, const char *detail_ok)
{
    if (err == ESP_OK) {
        boot_done(BOOT_OK, detail_ok);
    } else {
        boot_done(BOOT_FAIL, esp_err_to_name(err));
    }
}

void boot_message(const char *msg, uint16_t color)
{
    snprintf(s_msg, sizeof s_msg, "%s", msg);
    s_msg_color = color;
    draw_dock();
}
