#include "chip.h"
#include "menu.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "display.h"
#include "obs_gfx.h"
#include "obs_theme.h"
#include "settings.h"
#include "ui.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#define N_HOME_TILES 6   // 0-2 LIVE, PANORAMA, FIND; 3-4 the dock; 5 SIGNALS
#define N_SET_ROWS   7

static menu_screen_t s_screen;
static int32_t s_find_khz;
static int64_t s_tick;

// ---- Shared geometry helpers (single source of truth for drawing & touch hit-testing) ----
// Portrait rects are drawn for 240 x 320; a larger portrait panel (the 3.5"
// 320 x 480) scales them to fit. Text keeps its size, so cards just get roomier.
static ui_rect_t fit(ui_rect_t r)
{
    if (display_landscape() || (DISPLAY_W == 240 && DISPLAY_H == 320)) return r;
    const int x0 = r.x * DISPLAY_W / 240, x1 = (r.x + r.w) * DISPLAY_W / 240;
    const int y0 = r.y * DISPLAY_H / 320, y1 = (r.y + r.h) * DISPLAY_H / 320;
    return (ui_rect_t){ (int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0) };
}

static ui_rect_t home_tile_rect(int i)
{
    if (display_landscape()) {
        // Landscape 320 x 240: 3 equal vertical RF instruments + slim utility dock
        switch (i) {
        case 0: return (ui_rect_t){   8,  50,  73, 132 };   // 01 LIVE
        case 1: return (ui_rect_t){  85,  50,  73, 132 };   // 02 PANORAMA
        case 2: return (ui_rect_t){ 162,  50,  73, 132 };   // 03 FIND
        case 5: return (ui_rect_t){ 239,  50,  73, 132 };   // 04 SIGNALS
        case 3: return (ui_rect_t){   8, 190, 149,  42 };   // SETTINGS
        case 4: return (ui_rect_t){ 163, 190, 149,  42 };   // SYSTEM
        default: return (ui_rect_t){ 0, 0, 0, 0 };
        }
    }
    // Portrait 240 x 320: 3 equal horizontal RF instruments + slim utility dock
    switch (i) {
    case 0: return fit((ui_rect_t){   8,  58, 224,  49 });   // 01 LIVE
    case 1: return fit((ui_rect_t){   8, 111, 224,  49 });   // 02 PANORAMA
    case 2: return fit((ui_rect_t){   8, 164, 224,  49 });   // 03 FIND
    case 5: return fit((ui_rect_t){   8, 217, 224,  49 });   // 04 SIGNALS
    case 3: return fit((ui_rect_t){   8, 274, 109,  38 });   // SETTINGS
    case 4: return fit((ui_rect_t){ 123, 274, 109,  38 });   // SYSTEM
    default: return (ui_rect_t){ 0, 0, 0, 0 };
    }
}

static ui_rect_t set_row_rect(int i)
{
    if (display_landscape()) {
        // Row 0 (THEME) spans full width across the top with a live color-wave swatch;
        // Rows 1..6 sit in a clean 2 x 3 grid below.
        if (i == 0) return (ui_rect_t){ 8, 40, 304, 34 };
        const int k = i - 1;
        const int col = k / 3, row = k % 3;
        return (ui_rect_t){ (int16_t)(8 + col * 156), (int16_t)(80 + row * 41), 148, 37 };
    }
    // Portrait: 7 crisp rows (30 px tall, 34 px pitch)
    return fit((ui_rect_t){ 8, (int16_t)(40 + i * 34), 224, 30 });
}

static ui_rect_t back_rect(void)
{
    if (display_landscape()) return (ui_rect_t){ 8, 206, 304, 28 };
    return fit((ui_rect_t){ 8, 282, 224, 32 });
}

static bool hit(ui_rect_t r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void draw_sub_header(obs_canvas_t *c, const char *idx, const char *title,
                            const char *badge, obs_badge_tone_t tone)
{
    const int hh = display_landscape() ? 34 : 36;
    obs_fill(c, 0, 0, DISPLAY_W, hh, OBS_PANEL_DARK);
    obs_hline(c, 0, DISPLAY_W - 1, hh - 1, OBS_BORDER);
    obs_hline(c, 0, 14, hh - 1, OBS_GREEN);
    obs_hline(c, DISPLAY_W - 15, DISPLAY_W - 1, hh - 1, OBS_GREEN);

    int pw = 0;
    if (badge && badge[0]) {
        const int bw = (int)strlen(badge) * 6 + 18;
        pw = bw < 48 ? 48 : bw;
        obs_pill(c, DISPLAY_W - 6 - pw, (hh - 13) / 2, pw, 13, badge, tone);
    }
    obs_text(c, 10, (hh - 10) / 2, idx, OBS_FONT_MONO, OBS_GREEN, 24, OBS_ALIGN_LEFT);
    obs_text(c, 30, (hh - 12) / 2 + 1, title, OBS_FONT_HEAD, OBS_PAPER, DISPLAY_W - 40 - pw, OBS_ALIGN_LEFT);
}

static void draw_back_into(obs_canvas_t *c)
{
    const ui_rect_t r = back_rect();
    obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, OBS_DIM_GREEN, OBS_GREEN);
    obs_text(c, r.x + r.w / 2, r.y + (r.h - 10) / 2, "< BACK", OBS_FONT_HEAD, OBS_PAPER, r.w - 16, OBS_ALIGN_CENTER);
}

// Live 6-chip color-wave preview of the active theme's waterfall ramp.
static void draw_theme_swatch(obs_canvas_t *c, int x, int y, int h)
{
    static const int SAMPLES[6] = { 56, 96, 136, 176, 212, 246 };
    for (int i = 0; i < 6; i++) {
        obs_fill(c, x + i * 7, y, 5, h, obs_thermal_color(SAMPLES[i]));
    }
}

// Minimalist hardware faceplate glyphs (bold geometric primitives, zero clutter).
static void draw_home_glyph(obs_canvas_t *c, int cx, int cy, int id, uint16_t accent)
{
    switch (id) {
    case 0: {
        // LIVE: smooth RF spectrum peak crest over baseline
        const int base = cy + 7;
        obs_hline(c, cx - 12, cx + 12, base, OBS_BORDER);
        static const int8_t h[25] = { 0,0,1,1,2,3,5,8,11,13,15,16,17,16,15,13,11,8,5,3,2,1,1,0,0 };
        for (int i = 0; i < 25; i++) {
            const int x = cx - 12 + i;
            const int top = base - h[i];
            if (h[i] > 1) obs_vline(c, x, top + 2, base - 1, OBS_SPEC_FILL);
            obs_pixel(c, x, top, accent);
            if (h[i] > 0) obs_pixel(c, x, top + 1, accent);
        }
        break;
    }
    case 1: {
        // PANORAMA: wide-span aperture brackets [ ╵┃╵ ]
        obs_vline(c, cx - 13, cy - 8, cy + 8, accent);
        obs_vline(c, cx - 12, cy - 8, cy + 8, accent);
        obs_hline(c, cx - 13, cx - 8, cy - 8, accent);
        obs_hline(c, cx - 13, cx - 8, cy + 8, accent);

        obs_vline(c, cx + 12, cy - 8, cy + 8, accent);
        obs_vline(c, cx + 13, cy - 8, cy + 8, accent);
        obs_hline(c, cx + 8, cx + 13, cy - 8, accent);
        obs_hline(c, cx + 8, cx + 13, cy + 8, accent);

        obs_dashed_h(c, cx - 9, cx + 9, cy, OBS_BORDER, 2, 2);
        obs_vline(c, cx - 5, cy - 4, cy + 4, OBS_SLATE);
        obs_vline(c, cx + 5, cy - 4, cy + 4, OBS_SLATE);
        obs_fill(c, cx - 1, cy - 6, 3, 13, OBS_PAPER);
        obs_pixel(c, cx, cy, accent);
        break;
    }
    case 2: {
        // FIND: precision target-lock ring + cardinal ticks + core
        obs_circle(c, cx, cy, 9, accent);
        obs_circle(c, cx, cy, 8, accent);
        obs_hline(c, cx - 13, cx - 7, cy, OBS_PAPER);
        obs_hline(c, cx + 7, cx + 13, cy, OBS_PAPER);
        obs_vline(c, cx, cy - 13, cy - 7, OBS_PAPER);
        obs_vline(c, cx, cy + 7, cy + 13, OBS_PAPER);
        obs_fill_circle(c, cx, cy, 2, OBS_PAPER);
        break;
    }
    case 5: {
        // SIGNALS: a short list, each row a label chip and a level bar
        for (int r = 0; r < 3; r++) {
            const int y = cy - 7 + r * 6;
            obs_fill(c, cx - 12, y, 7, 4, r == 0 ? accent : OBS_SLATE);
            obs_fill(c, cx - 3, y + 1, 15 - r * 4, 2, OBS_PAPER);
        }
        break;
    }
    case 3: {
        // SETTINGS: machined hex nut with center bore
        obs_hexagon(c, cx, cy, 7, OBS_PAPER);
        obs_hexagon(c, cx, cy, 6, OBS_PAPER);
        obs_circle(c, cx, cy, 2, accent);
        break;
    }
    case 4: {
        // SYSTEM: IC chip package with pins and core die
        obs_rect(c, cx - 5, cy - 5, 11, 11, OBS_PAPER);
        obs_fill(c, cx - 2, cy - 2, 5, 5, accent);
        obs_hline(c, cx - 8, cx - 6, cy - 2, OBS_SLATE);
        obs_hline(c, cx - 8, cx - 6, cy + 2, OBS_SLATE);
        obs_hline(c, cx + 6, cx + 8, cy - 2, OBS_SLATE);
        obs_hline(c, cx + 6, cx + 8, cy + 2, OBS_SLATE);
        obs_vline(c, cx - 2, cy - 8, cy - 6, OBS_SLATE);
        obs_vline(c, cx + 2, cy - 8, cy - 6, OBS_SLATE);
        obs_vline(c, cx - 2, cy + 6, cy + 8, OBS_SLATE);
        obs_vline(c, cx + 2, cy + 6, cy + 8, OBS_SLATE);
        break;
    }
    }
}

// ---- HOME SCREEN: Unified Option C across Portrait and Landscape ----
static void draw_home_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    const bool land = display_landscape();
    const int hh = land ? 42 : 54;
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);

    // Unified Masthead (shared grammar in both Portrait and Landscape)
    obs_fill(c, 0, 0, DISPLAY_W, hh, OBS_PANEL_DARK);
    obs_hline(c, 0, DISPLAY_W - 1, hh - 1, OBS_BORDER);
    obs_hline(c, 0, 16, hh - 1, OBS_GREEN);
    obs_hline(c, DISPLAY_W - 17, DISPLAY_W - 1, hh - 1, OBS_GREEN);

    const int mr = land ? 13 : 16;
    obs_periscope_mark(c, 9 + mr, hh / 2, mr);
    const int tx = 9 + mr * 2 + 8;
    if (land) {
        obs_text(c, tx, 7, "PERISCOPE", OBS_FONT_TITLE, OBS_PAPER, 150, OBS_ALIGN_LEFT);
        obs_micro(c, tx + 1, 26, "RF SPECTRUM SCANNER", OBS_SLATE, OBS_ALIGN_LEFT);
        obs_vline(c, DISPLAY_W - 96, 8, hh - 8, OBS_BORDER);
        obs_micro(c, DISPLAY_W - 10, 10, CHIP_HAS_5G ? "2.4 / 5.8 GHZ" : "2.4 GHZ", OBS_GREEN, OBS_ALIGN_RIGHT);
        obs_micro(c, DISPLAY_W - 10, 23, "80 MHZ", OBS_SLATE, OBS_ALIGN_RIGHT);
    } else {
        obs_text(c, tx, 10, "PERISCOPE", OBS_FONT_HERO, OBS_PAPER, 128, OBS_ALIGN_LEFT);
        obs_micro(c, tx + 1, 36, "RF SPECTRUM SCANNER", OBS_SLATE, OBS_ALIGN_LEFT);
        obs_vline(c, DISPLAY_W - 62, 10, hh - 10, OBS_BORDER);
        obs_micro(c, DISPLAY_W - 9, 12, "2.4 GHZ", OBS_GREEN, OBS_ALIGN_RIGHT);
        obs_micro(c, DISPLAY_W - 9, 24, CHIP_HAS_5G ? "5.8 GHZ" : "LITE", OBS_YELLOW, OBS_ALIGN_RIGHT);
        obs_micro(c, DISPLAY_W - 9, 36, "80 MHZ", OBS_SLATE, OBS_ALIGN_RIGHT);
    }

    // 4 Equal Primary RF Instruments: 01 LIVE, 02 PANORAMA, 03 FIND, 04 SIGNALS
    static const char *const RF_NAMES[4] = { "LIVE", "PANORAMA", "FIND", "SIGNALS" };
    static const char *const RF_IDX[4]   = { "01", "02", "03", "04" };
    static const int RF_TILE[4] = { 0, 1, 2, 5 };
    const uint16_t rf_acc[4] = { OBS_GREEN, OBS_YELLOW, OBS_PINK, OBS_GREEN };

    for (int i = 0; i < 4; i++) {
        const ui_rect_t r = home_tile_rect(RF_TILE[i]);
        obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, i == 0 ? OBS_DIM_GREEN : OBS_BORDER, rf_acc[i]);
        obs_micro(c, r.x + 10, r.y + 8, RF_IDX[i], rf_acc[i], OBS_ALIGN_LEFT);
        if (land) {
            draw_home_glyph(c, r.x + r.w / 2, r.y + 54, RF_TILE[i], rf_acc[i]);
            obs_hline(c, r.x + 10, r.x + r.w - 11, r.y + 88, OBS_BORDER);
            obs_text(c, r.x + r.w / 2, r.y + 102, RF_NAMES[i], OBS_FONT_HEAD, OBS_PAPER, r.w - 8, OBS_ALIGN_CENTER);
        } else {
            draw_home_glyph(c, r.x + 46, r.y + r.h / 2 + 2, RF_TILE[i], rf_acc[i]);
            obs_vline(c, r.x + 78, r.y + 12, r.y + r.h - 12, OBS_BORDER);
            obs_text(c, r.x + 92, r.y + (r.h - 14) / 2, RF_NAMES[i], OBS_FONT_TITLE, OBS_PAPER, 120, OBS_ALIGN_LEFT);
        }
    }

    // Slim Utility Dock: SETTINGS | SYSTEM (centered icon + label inside each button)
    static const char *const UTIL_NAMES[2] = { "SETTINGS", "SYSTEM" };
    for (int i = 0; i < 2; i++) {
        const ui_rect_t r = home_tile_rect(3 + i);
        obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, OBS_BORDER, 0);
        const int tw = obs_text_width(UTIL_NAMES[i], OBS_FONT_HEAD);
        const int icon_w = 16, gap = 7;
        const int x0 = r.x + (r.w - (icon_w + gap + tw)) / 2;
        draw_home_glyph(c, x0 + icon_w / 2, r.y + r.h / 2, 3 + i, OBS_GREEN);
        obs_text(c, x0 + icon_w + gap, r.y + (r.h - 10) / 2, UTIL_NAMES[i], OBS_FONT_HEAD, OBS_PAPER, r.w - 24, OBS_ALIGN_LEFT);
    }
}

// ---- SETTINGS SCREEN ----
static void draw_setting_row_into(obs_canvas_t *c, int i)
{
    static const char *const NAMES[N_SET_ROWS] = {
        "THEME", "START IN", "FIND BEEPS", "FIND LED", "DISPLAY", "ROTATE", "TOUCH CAL"
    };
    const ui_rect_t r = set_row_rect(i);
    char val[16] = "";
    obs_badge_tone_t tone = OBS_BADGE_MUTED;
    switch (i) {
    case 0:
        snprintf(val, sizeof val, "%s", obs_theme()->name);
        tone = OBS_BADGE_LIVE;
        break;
    case 1: {
        const bool m = settings_get(SET_START, 0) != 0;
        snprintf(val, sizeof val, "%s", m ? "MENU" : "LAST");
        tone = m ? OBS_BADGE_WARN : OBS_BADGE_LIVE;
        break;
    }
    case 2: {
        const bool on = settings_get(SET_FIND_BEEP, 0) != 0;
        snprintf(val, sizeof val, "%s", on ? "ON" : "OFF");
        tone = on ? OBS_BADGE_LIVE : OBS_BADGE_MUTED;
        break;
    }
    case 3: {
        const bool on = settings_get(SET_FIND_LED, 1) != 0;
        snprintf(val, sizeof val, "%s", on ? "ON" : "OFF");
        tone = on ? OBS_BADGE_LIVE : OBS_BADGE_MUTED;
        break;
    }
    case 4:
        snprintf(val, sizeof val, "%s", display_landscape() ? "LAND" : "PORT");
        tone = OBS_BADGE_WARN;
        break;
    case 5:
        snprintf(val, sizeof val, "180 DEG");
        tone = OBS_BADGE_MUTED;
        break;
    case 6:
        snprintf(val, sizeof val, "RUN CAL");
        tone = OBS_BADGE_PINK;
        break;
    default: return;
    }

    obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, i == 0 ? OBS_DIM_GREEN : OBS_BORDER, i == 0 ? OBS_GREEN : 0);

    const int pw = (int)strlen(val) * 6 + 20;
    const int w = pw < 56 ? 56 : pw;

    if (display_landscape() && i > 0) {
        obs_micro(c, r.x + 10, r.y + 6, NAMES[i], OBS_SLATE, OBS_ALIGN_LEFT);
        obs_pill(c, r.x + 10, r.y + 18, w, 14, val, tone);
    } else {
        obs_text(c, r.x + 12, r.y + (r.h - 10) / 2, NAMES[i], OBS_FONT_HEAD, OBS_PAPER, 110, OBS_ALIGN_LEFT);
        if (i == 0) {
            // Preview the active theme's color wave beside its diamond tag
            draw_theme_swatch(c, r.x + r.w - 10 - w - 48, r.y + (r.h - 8) / 2, 8);
        }
        obs_pill(c, r.x + r.w - 10 - w, r.y + (r.h - 15) / 2, w, 15, val, tone);
    }
}

static void draw_settings_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    draw_sub_header(c, "04", "SETTINGS", "CONFIG", OBS_BADGE_WARN);
    for (int i = 0; i < N_SET_ROWS; i++) draw_setting_row_into(c, i);
    draw_back_into(c);
}

static void draw_set_row_cb(obs_canvas_t *c, void *ctx)
{
    draw_setting_row_into(c, *(const int *)ctx);
}

// ---- SYSTEM / ABOUT SCREEN ----
static ui_rect_t about_live_rect(void)
{
    if (display_landscape()) return (ui_rect_t){ 8, 128, 304, 72 };
    return fit((ui_rect_t){ 8, 154, 224, 116 });
}

static void draw_about_live_into(obs_canvas_t *c)
{
    const ui_rect_t r = about_live_rect();
    const bool land = display_landscape();
    obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, OBS_DIM_GREEN, OBS_GREEN);

    const int64_t up = esp_timer_get_time() / 1000000;
    const size_t ram_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t ram_min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    const size_t ram_tot = heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
    const size_t ps_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const size_t ps_tot = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    const int ram_pct = ram_tot ? (int)(ram_free * 100 / ram_tot) : 0;
    const int ps_pct = ps_tot ? (int)(ps_free * 100 / ps_tot) : 0;

    char b[32];
    if (land) {
        const int b1 = r.x + 100, b2 = r.x + 204;
        obs_vline(c, b1, r.y + 8, r.y + r.h - 8, OBS_BORDER);
        obs_vline(c, b2, r.y + 8, r.y + r.h - 8, OBS_BORDER);

        obs_micro(c, r.x + 10, r.y + 10, "UPTIME", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%" PRId64 ":%02" PRId64 ":%02" PRId64, up / 3600, up / 60 % 60, up % 60);
        obs_text(c, r.x + 10, r.y + 27, b, OBS_FONT_HEAD, OBS_YELLOW, 84, OBS_ALIGN_LEFT);
        obs_micro(c, r.x + 10, r.y + 48, "CONTINUOUS", OBS_SLATE, OBS_ALIGN_LEFT);

        obs_micro(c, b1 + 10, r.y + 10, "INT RAM FREE", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%u.%u KB", (unsigned)(ram_free / 1024), (unsigned)(ram_free % 1024 * 10 / 1024));
        obs_text(c, b1 + 10, r.y + 25, b, OBS_FONT_HEAD, OBS_GREEN, 88, OBS_ALIGN_LEFT);
        obs_seg_bar(c, b1 + 10, r.y + 43, 82, 6, 12, ram_pct, OBS_GREEN);
        snprintf(b, sizeof b, "MIN %u KB", (unsigned)(ram_min / 1024));
        obs_micro(c, b1 + 10, r.y + 55, b, OBS_SLATE, OBS_ALIGN_LEFT);

        obs_micro(c, b2 + 10, r.y + 10, "PSRAM FREE", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%u KB", (unsigned)(ps_free / 1024));
        obs_text(c, b2 + 10, r.y + 25, b, OBS_FONT_HEAD, OBS_PAPER, 88, OBS_ALIGN_LEFT);
        obs_seg_bar(c, b2 + 10, r.y + 43, 82, 6, 12, ps_pct, OBS_PAPER);
        snprintf(b, sizeof b, "%d%% AVAIL", ps_pct);
        obs_micro(c, b2 + 10, r.y + 55, b, OBS_SLATE, OBS_ALIGN_LEFT);
    } else {
        obs_micro(c, r.x + 12, r.y + 12, "UPTIME", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%" PRId64 "H %02" PRId64 "M %02" PRId64 "S", up / 3600, up / 60 % 60, up % 60);
        obs_text(c, r.x + r.w - 12, r.y + 10, b, OBS_FONT_HEAD, OBS_YELLOW, 140, OBS_ALIGN_RIGHT);
        obs_hline(c, r.x + 10, r.x + r.w - 11, r.y + 30, OBS_BORDER);

        const int mid = r.x + r.w / 2;
        obs_vline(c, mid, r.y + 38, r.y + r.h - 10, OBS_BORDER);

        obs_micro(c, r.x + 12, r.y + 40, "INT RAM", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%u.%u KB", (unsigned)(ram_free / 1024), (unsigned)(ram_free % 1024 * 10 / 1024));
        obs_text(c, r.x + 12, r.y + 55, b, OBS_FONT_HEAD, OBS_GREEN, 94, OBS_ALIGN_LEFT);
        obs_seg_bar(c, r.x + 12, r.y + 76, 90, 8, 12, ram_pct, OBS_GREEN);
        snprintf(b, sizeof b, "MIN %u KB", (unsigned)(ram_min / 1024));
        obs_micro(c, r.x + 12, r.y + 93, b, OBS_SLATE, OBS_ALIGN_LEFT);

        obs_micro(c, mid + 10, r.y + 40, "PSRAM", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%u KB", (unsigned)(ps_free / 1024));
        obs_text(c, mid + 10, r.y + 55, b, OBS_FONT_HEAD, OBS_PAPER, 94, OBS_ALIGN_LEFT);
        obs_seg_bar(c, mid + 10, r.y + 76, 90, 8, 12, ps_pct, OBS_PAPER);
        snprintf(b, sizeof b, "%d%% AVAIL", ps_pct);
        obs_micro(c, mid + 10, r.y + 93, b, OBS_SLATE, OBS_ALIGN_LEFT);
    }
}

static void draw_about_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    const bool land = display_landscape();
    const esp_app_desc_t *d = esp_app_get_description();
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    draw_sub_header(c, "05", "SYSTEM // INFO", CHIP_HAS_5G ? "C5" : "LITE", OBS_BADGE_LIVE);

    const ui_rect_t doc = land ? (ui_rect_t){ 8, 42, 304, 80 } : fit((ui_rect_t){ 8, 42, 224, 104 });
    obs_card(c, doc.x, doc.y, doc.w, doc.h, OBS_PANEL_DARK, OBS_BORDER, 0);

    char line[64];
    snprintf(line, sizeof line, "PERISCOPE %.20s", d->version);
    obs_text(c, doc.x + 12, doc.y + 10, line, OBS_FONT_HEAD, OBS_PAPER, doc.w - 24, OBS_ALIGN_LEFT);
    snprintf(line, sizeof line, "BUILT   %.11s %.8s", d->date, d->time);
    obs_micro(c, doc.x + 12, doc.y + 28, line, OBS_SLATE, OBS_ALIGN_LEFT);
    snprintf(line, sizeof line, "BOARD   %s / %s %dX%d", CHIP_NAME, BOARD_LCD_NAME, PANEL_W, PANEL_H);
    obs_micro(c, doc.x + 12, doc.y + 42, line, OBS_PAPER, OBS_ALIGN_LEFT);
    obs_micro(c, doc.x + 12, doc.y + 56, "BANDS   " CHIP_BANDS_TEXT, OBS_PAPER, OBS_ALIGN_LEFT);
    if (!land) {
        obs_micro(c, doc.x + 12, doc.y + 70, "CAPTURE DIRECT I/Q UP TO 80 MS/S", OBS_SLATE, OBS_ALIGN_LEFT);
        obs_micro(c, doc.x + 12, doc.y + 86, "CLEAN-ROOM MIT // D3FRAG", OBS_GREEN, OBS_ALIGN_LEFT);
    } else {
        obs_micro(c, doc.x + 12, doc.y + 66, "CAPTURE DIRECT I/Q UP TO 80 MS/S // MIT", OBS_GREEN, OBS_ALIGN_LEFT);
    }

    draw_about_live_into(c);
    draw_back_into(c);
}

static void draw_about_live_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    draw_about_live_into(c);
}

void menu_show(menu_screen_t screen, int32_t find_khz)
{
    s_screen = screen;
    s_find_khz = find_khz;
    display_scroll_off();
    switch (screen) {
    case MENU_HOME:
        obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_home_cb, NULL);
        break;
    case MENU_SETTINGS:
        obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_settings_cb, NULL);
        break;
    case MENU_ABOUT:
        obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_about_cb, NULL);
        break;
    }
    s_tick = esp_timer_get_time();
}

menu_screen_t menu_screen(void)
{
    return s_screen;
}

menu_action_t menu_tap(int x, int y)
{
    if (s_screen == MENU_HOME) {
        for (int i = 0; i < N_HOME_TILES; i++) {
            if (!hit(home_tile_rect(i), x, y)) continue;
            switch (i) {
            case 0: return MENU_GO_LIVE;
            case 1: return MENU_GO_PAN;
            case 2: return MENU_GO_FIND;
            case 3: menu_show(MENU_SETTINGS, s_find_khz); return MENU_NONE;
            case 4: menu_show(MENU_ABOUT, s_find_khz); return MENU_NONE;
            case 5: return MENU_GO_SIGNALS;
            }
        }
        return MENU_NONE;
    }
    if (hit(back_rect(), x, y)) {
        menu_show(MENU_HOME, s_find_khz);
        return MENU_NONE;
    }
    if (s_screen != MENU_SETTINGS) return MENU_NONE;
    for (int i = 0; i < N_SET_ROWS; i++) {
        if (!hit(set_row_rect(i), x, y)) continue;
        switch (i) {
        case 0: {
            const uint8_t next = (uint8_t)((obs_theme_id() + 1) % OBS_THEME_COUNT);
            obs_theme_set(next);
            settings_set(SET_THEME, next);
            // Redraw the whole settings screen live in the new theme!
            obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_settings_cb, NULL);
            return MENU_NONE;
        }
        case 1: settings_set(SET_START, !settings_get(SET_START, 0)); break;
        case 2: settings_set(SET_FIND_BEEP, !settings_get(SET_FIND_BEEP, 0)); break;
        case 3: settings_set(SET_FIND_LED, !settings_get(SET_FIND_LED, 1)); break;
        case 4: return MENU_DO_ORIENT;
        case 5: return MENU_DO_FLIP;
        case 6: return MENU_DO_CALIBRATE;
        }
        const ui_rect_t r = set_row_rect(i);
        obs_render(r.x, r.y, r.w, r.h, draw_set_row_cb, &i);
        return MENU_NONE;
    }
    return MENU_NONE;
}

void menu_tick(void)
{
    const int64_t now = esp_timer_get_time();
    if (now - s_tick < 1000000) return;
    s_tick = now;
    if (s_screen == MENU_ABOUT) {
        const ui_rect_t r = about_live_rect();
        obs_render(r.x, r.y, r.w, r.h, draw_about_live_cb, NULL);
    }
}
