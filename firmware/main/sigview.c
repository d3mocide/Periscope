#include "sigview.h"

#include <stdio.h>

#include "chip.h"
#include "display.h"
#include "obs_gfx.h"
#include "obs_theme.h"
#include "signals.h"
#include "ui.h"

#include "esp_timer.h"

#define HDR_H    34
#define ROW_H    28
#define FOOT_H   34
#define PAD      6
#define MAX_ROWS 16
#define AGE_MS   60000
#define TICK_US  500000

static const sig_info_t *s_rows[MAX_ROWS];
static int s_n;
static int64_t s_drawn;

static ui_rect_t row_rect(int i)
{
    return (ui_rect_t){ PAD, (int16_t)(HDR_H + 6 + i * ROW_H), (int16_t)(DISPLAY_W - 2 * PAD), ROW_H - 3 };
}

static int rows_fit(void)
{
    const int n = (DISPLAY_H - HDR_H - 6 - FOOT_H - 8) / ROW_H;
    return n > MAX_ROWS ? MAX_ROWS : n;
}

static ui_rect_t back_rect(void)
{
    return (ui_rect_t){ PAD, (int16_t)(DISPLAY_H - FOOT_H - 4), (int16_t)((DISPLAY_W - 2 * PAD) / 2 - 3), FOOT_H };
}

static ui_rect_t clear_rect(void)
{
    const ui_rect_t b = back_rect();
    return (ui_rect_t){ (int16_t)(b.x + b.w + 6), b.y, b.w, FOOT_H };
}

static bool hit(ui_rect_t r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

static uint16_t class_color(sig_class_t c)
{
    switch (c) {
    case SIG_WIFI: return OBS_GREEN;
    case SIG_BLE_ADV: case SIG_BT_HOP: return OBS_YELLOW;
    case SIG_MICROWAVE: return OBS_RED;
    case SIG_VIDEO_ANALOG: case SIG_VIDEO_DIGITAL: return OBS_PINK;
    default: return OBS_SLATE;
    }
}

// Classified signals first, then unknown ones worth a look (wide, or
// strong); hopping and internal spurs are listed too, so they're explained.
static void collect(uint32_t now)
{
    const sig_info_t *all[32];
    const int n = signals_list(all, 32, now, AGE_MS);
    s_n = 0;
    const int fit = rows_fit();
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < n && s_n < fit; i++) {
            const sig_info_t *s = all[i];
            const bool known = s->cls != SIG_UNKNOWN;
            if (pass == 0 && !known) continue;
            if (pass == 1 && (known || (s->width_khz < 5000 && s->level < 300))) continue;
            s_rows[s_n++] = s;
        }
    }
}

static void draw_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    obs_fill(c, 0, 0, DISPLAY_W, HDR_H, OBS_PANEL_DARK);
    obs_hline(c, 0, DISPLAY_W - 1, HDR_H - 1, OBS_BORDER);
    obs_hline(c, 0, 14, HDR_H - 1, OBS_GREEN);
    obs_hline(c, DISPLAY_W - 15, DISPLAY_W - 1, HDR_H - 1, OBS_GREEN);
    obs_text(c, 10, (HDR_H - 16) / 2, "SIGNALS", OBS_FONT_TITLE, OBS_PAPER, 110, OBS_ALIGN_LEFT);
    obs_micro(c, DISPLAY_W - 10, 9, CHIP_HAS_5G ? "SURVEY 2.4 + 5" : "SURVEY 2.4", OBS_GREEN, OBS_ALIGN_RIGHT);
    char cnt[16];
    snprintf(cnt, sizeof cnt, "%d SHOWN", s_n);
    obs_micro(c, DISPLAY_W - 10, 20, cnt, OBS_SLATE, OBS_ALIGN_RIGHT);

    if (!s_n) {
        obs_micro(c, DISPLAY_W / 2, HDR_H + 40, "LISTENING...", OBS_SLATE, OBS_ALIGN_CENTER);
        obs_micro(c, DISPLAY_W / 2, HDR_H + 54, "LABELS NEED A FEW SECONDS", OBS_SLATE, OBS_ALIGN_CENTER);
    }
    for (int i = 0; i < s_n; i++) {
        const sig_info_t *s = s_rows[i];
        const ui_rect_t r = row_rect(i);
        const uint16_t ac = class_color(s->cls);
        obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, OBS_BORDER, ac);
        obs_text(c, r.x + 8, r.y + (r.h - 12) / 2, signals_name(s->cls), OBS_FONT_HEAD, ac, 92, OBS_ALIGN_LEFT);
        char f[24], m[32];
        snprintf(f, sizeof f, "%ld.%01ld", (long)(s->centre_khz / 1000), (long)(s->centre_khz % 1000 / 100));
        obs_text(c, r.x + r.w - 8, r.y + 3, f, OBS_FONT_MONO, OBS_PAPER, 80, OBS_ALIGN_RIGHT);
        const uint32_t age = signals_age_ms(s, now) / 1000;
        snprintf(m, sizeof m, "%ldM +%dDB %s%luS", (long)((s->width_khz + 500) / 1000), s->level / 10,
                 s->conf ? "" : "? ", (unsigned long)age);
        obs_micro(c, r.x + r.w - 8, r.y + 16, m, OBS_SLATE, OBS_ALIGN_RIGHT);
    }
    const ui_rect_t b = back_rect(), k = clear_rect();
    obs_card(c, b.x, b.y, b.w, b.h, OBS_PANEL_DARK, OBS_BORDER, 0);
    obs_text(c, b.x + b.w / 2, b.y + (b.h - 12) / 2, "BACK", OBS_FONT_HEAD, OBS_PAPER, b.w - 6, OBS_ALIGN_CENTER);
    obs_card(c, k.x, k.y, k.w, k.h, OBS_PANEL_DARK, OBS_BORDER, 0);
    obs_text(c, k.x + k.w / 2, k.y + (k.h - 12) / 2, "CLEAR", OBS_FONT_HEAD, OBS_PAPER, k.w - 6, OBS_ALIGN_CENTER);
}

static void draw(void)
{
    collect((uint32_t)(esp_timer_get_time() / 1000));
    obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_cb, NULL);
    s_drawn = esp_timer_get_time();
}

void sigview_show(void)
{
    display_scroll_off();
    draw();
}

void sigview_tick(void)
{
    if (esp_timer_get_time() - s_drawn >= TICK_US) draw();
}

sigview_tap_t sigview_tap(int x, int y, int32_t *find_khz)
{
    if (hit(back_rect(), x, y)) return SIGVIEW_BACK;
    if (hit(clear_rect(), x, y)) {
        signals_clear();
        draw();
        return SIGVIEW_STAY;
    }
    for (int i = 0; i < s_n; i++) {
        if (hit(row_rect(i), x, y) && s_rows[i]->width_khz < 60000) {   // not the hopping span
            *find_khz = s_rows[i]->centre_khz;
            return SIGVIEW_FIND;
        }
    }
    return SIGVIEW_STAY;
}
