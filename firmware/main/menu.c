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

#define N_HOME_TILES 5
#define N_SET_ROWS   6

static menu_screen_t s_screen;
static int32_t s_find_khz;
static int64_t s_tick;

// ---- Shared geometry helpers (used for both drawing and hit-testing!) ----
static ui_rect_t home_tile_rect(int i)
{
    if (display_landscape()) {
        // 320 x 240: 2-column Observatory control deck
        // Left column: primary RF instruments (LIVE, PAN, FIND)
        // Right column: SETTINGS, SYSTEM (+ non-interactive telemetry card below)
        if (i < 3) return (ui_rect_t){ 8, (int16_t)(46 + i * 62), 196, 56 };
        return (ui_rect_t){ 210, (int16_t)(46 + (i - 3) * 62), 102, 56 };
    }
    // Portrait 240 x 320: five full-width chamfered cards
    return (ui_rect_t){ 8, (int16_t)(52 + i * 50), 224, 46 };
}

static ui_rect_t set_row_rect(int i)
{
    if (display_landscape()) {
        // 2 columns x 3 rows
        const int col = i / 3, row = i % 3;
        return (ui_rect_t){ (int16_t)(8 + col * 156), (int16_t)(42 + row * 52), 148, 46 };
    }
    return (ui_rect_t){ 8, (int16_t)(42 + i * 38), 224, 34 };
}

static ui_rect_t back_rect(void)
{
    if (display_landscape()) return (ui_rect_t){ 8, 204, 304, 30 };
    return (ui_rect_t){ 8, 280, 224, 34 };
}

static bool hit(ui_rect_t r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static void draw_header(obs_canvas_t *c, obs_sigil_t sigil, const char *title, const char *sub,
                        const char *badge, obs_badge_tone_t tone, bool brand_mark)
{
    const int hh = display_landscape() ? 38 : (brand_mark ? 46 : 36);
    obs_fill(c, 0, 0, DISPLAY_W, hh, OBS_PANEL_DARK);
    obs_hline(c, 0, DISPLAY_W - 1, hh - 1, OBS_DIM_GREEN);
    obs_fill(c, 8, hh - 2, 42, 2, OBS_GREEN);

    const int bw = (int)strlen(badge) * 6 + 16;
    const int pw = bw < 46 ? 46 : bw;

    if (brand_mark) {
        const int mr = display_landscape() ? 12 : 14;
        obs_periscope_mark(c, 22, hh / 2, mr);
        obs_pill(c, DISPLAY_W - 6 - pw, display_landscape() ? 6 : 7, pw, 14, badge, tone);
        obs_text(c, 42, display_landscape() ? 6 : 8, title, OBS_FONT_TITLE, OBS_PAPER, DISPLAY_W - 54 - pw, OBS_ALIGN_LEFT);
        if (sub) obs_micro(c, 42, display_landscape() ? 24 : 29, sub, OBS_SLATE, OBS_ALIGN_LEFT);
    } else {
        obs_pill(c, DISPLAY_W - 6 - pw, (hh - 14) / 2, pw, 14, badge, tone);
        obs_sigil(c, 10, (hh - 10) / 2, sigil);
        obs_text(c, 26, (hh - 12) / 2 + 1, title, OBS_FONT_HEAD, OBS_PAPER, DISPLAY_W - 36 - pw, OBS_ALIGN_LEFT);
    }
}

static void draw_back_into(obs_canvas_t *c)
{
    const ui_rect_t r = back_rect();
    obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, OBS_DIM_GREEN, OBS_GREEN);
    obs_text(c, r.x + r.w / 2, r.y + (r.h - 10) / 2, "< BACK", OBS_FONT_HEAD, OBS_PAPER, r.w - 16, OBS_ALIGN_CENTER);
}

// ---- HOME SCREEN ----
static void draw_home_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    const bool land = display_landscape();
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    draw_header(c, OBS_SIGIL_PRISM, "PERISCOPE", "PASSIVE RF OBSERVATORY", "RX ONLY", OBS_BADGE_LIVE, true);

    char find_sub[40], find_short[32];
    snprintf(find_sub, sizeof find_sub, "TARGET %ld.%ld MHZ / HOT-COLD",
             (long)(s_find_khz / 1000), (long)(s_find_khz % 1000 / 100));
    snprintf(find_short, sizeof find_short, "%ld.%ld MHZ / HOT-COLD",
             (long)(s_find_khz / 1000), (long)(s_find_khz % 1000 / 100));

    const struct {
        const char *name;
        const char *sub;
        const char *short_sub;
        obs_sigil_t sigil;
        uint16_t accent;
    } tiles[N_HOME_TILES] = {
        { "LIVE SCOPE",  "REALTIME FFT + WATERFALL", "FFT + WATERFALL", OBS_SIGIL_WAVE,    OBS_GREEN  },
        { "PANORAMA",    "SWEEP 2.4 / 2.4W / 5 GHZ", "WIDEBAND SWEEP",  OBS_SIGIL_BARS,    OBS_YELLOW },
        { "SIGNAL FIND", find_sub,                   find_short,        OBS_SIGIL_RETICLE, OBS_PINK   },
        { "SETTINGS",    "BOOT, BEEP, LED, DISPLAY", "CONFIG & CAL",    OBS_SIGIL_GEAR,    OBS_SLATE  },
        { "SYSTEM INFO", "VERSION, UPTIME, MEMORY",  "UPTIME & HEAP",   OBS_SIGIL_CORE,    OBS_SLATE  },
    };

    for (int i = 0; i < N_HOME_TILES; i++) {
        const ui_rect_t r = home_tile_rect(i);
        const bool compact = land && i >= 3;
        obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, i < 3 ? OBS_DIM_GREEN : OBS_BORDER, tiles[i].accent);
        // Subtle left accent rail
        obs_fill(c, r.x + 1, r.y + 8, 2, r.h - 16, tiles[i].accent);

        if (compact) {
            obs_sigil(c, r.x + 9, r.y + 10, tiles[i].sigil);
            obs_text(c, r.x + 24, r.y + 10, i == 4 ? "SYSTEM" : tiles[i].name,
                     OBS_FONT_HEAD, OBS_PAPER, r.w - 30, OBS_ALIGN_LEFT);
            obs_micro(c, r.x + 9, r.y + 34, tiles[i].short_sub, OBS_SLATE, OBS_ALIGN_LEFT);
        } else {
            obs_sigil(c, r.x + 10, r.y + (r.h - 10) / 2, tiles[i].sigil);
            const int ty = r.y + (r.h >= 54 ? 11 : 7);
            const obs_font_id_t fid = (r.h >= 54) ? OBS_FONT_TITLE : OBS_FONT_HEAD;
            obs_text(c, r.x + 28, ty, tiles[i].name, fid, OBS_PAPER, r.w - 46, OBS_ALIGN_LEFT);
            obs_micro(c, r.x + 28, ty + (r.h >= 54 ? 22 : 18),
                      land ? tiles[i].short_sub : tiles[i].sub, OBS_SLATE, OBS_ALIGN_LEFT);
            // Geometric chevron bracket on right
            const int cx = r.x + r.w - 13, cy = r.y + r.h / 2;
            obs_line(c, cx - 3, cy - 4, cx + 1, cy, tiles[i].accent);
            obs_line(c, cx + 1, cy, cx - 3, cy + 4, tiles[i].accent);
        }
    }

    if (land) {
        // Right-bottom Observatory telemetry mini-card
        const ui_rect_t tr = { 210, 170, 102, 56 };
        obs_card(c, tr.x, tr.y, tr.w, tr.h, OBS_PANEL_DARK, OBS_BORDER, OBS_DIM_GREEN);
        obs_micro(c, tr.x + 8, tr.y + 7, "RX STATUS", OBS_GREEN, OBS_ALIGN_LEFT);
        char b[24];
        snprintf(b, sizeof b, "RAM %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
        obs_micro(c, tr.x + 8, tr.y + 20, b, OBS_PAPER, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "PSR %u MB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / (1024 * 1024)));
        obs_micro(c, tr.x + 8, tr.y + 31, b, OBS_SLATE, OBS_ALIGN_LEFT);
        obs_micro(c, tr.x + 8, tr.y + 42, "NO TX PATH", OBS_DIM_GREEN, OBS_ALIGN_LEFT);
    } else {
        obs_fill(c, 0, 304, DISPLAY_W, 16, OBS_PANEL_DARK);
        obs_hline(c, 0, DISPLAY_W - 1, 304, OBS_BORDER);
        obs_micro(c, DISPLAY_W / 2, 309, "PASSIVE RX ONLY // NO TX PATH", OBS_DIM_GREEN, OBS_ALIGN_CENTER);
    }
}

// ---- SETTINGS SCREEN ----
static void draw_setting_row_into(obs_canvas_t *c, int i)
{
    static const char *const NAMES[N_SET_ROWS] = {
        "START IN", "FIND BEEPS", "FIND LED", "DISPLAY", "ROTATE", "TOUCH CAL"
    };
    const ui_rect_t r = set_row_rect(i);
    char val[16] = "";
    obs_badge_tone_t tone = OBS_BADGE_MUTED;
    switch (i) {
    case 0: {
        const bool m = settings_get(SET_START, 0) != 0;
        snprintf(val, sizeof val, "%s", m ? "MENU" : "LAST");
        tone = m ? OBS_BADGE_WARN : OBS_BADGE_LIVE;
        break;
    }
    case 1: {
        const bool on = settings_get(SET_FIND_BEEP, 0) != 0;
        snprintf(val, sizeof val, "%s", on ? "ON" : "OFF");
        tone = on ? OBS_BADGE_LIVE : OBS_BADGE_MUTED;
        break;
    }
    case 2: {
        const bool on = settings_get(SET_FIND_LED, 1) != 0;
        snprintf(val, sizeof val, "%s", on ? "ON" : "OFF");
        tone = on ? OBS_BADGE_LIVE : OBS_BADGE_MUTED;
        break;
    }
    case 3:
        snprintf(val, sizeof val, "%s", display_landscape() ? "LAND" : "PORT");
        tone = OBS_BADGE_WARN;
        break;
    case 4:
        snprintf(val, sizeof val, "180 DEG");
        tone = OBS_BADGE_MUTED;
        break;
    case 5:
        snprintf(val, sizeof val, "RUN CAL");
        tone = OBS_BADGE_PINK;
        break;
    default: return;
    }

    const uint16_t accent = (tone == OBS_BADGE_LIVE) ? OBS_GREEN
                          : (tone == OBS_BADGE_WARN) ? OBS_YELLOW
                          : (tone == OBS_BADGE_PINK) ? OBS_PINK : 0;
    obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, OBS_BORDER, accent);

    if (display_landscape()) {
        obs_micro(c, r.x + 10, r.y + 8, NAMES[i], OBS_SLATE, OBS_ALIGN_LEFT);
        const int pw = (int)strlen(val) * 6 + 18;
        obs_pill(c, r.x + 10, r.y + 22, pw < 56 ? 56 : pw, 15, val, tone);
    } else {
        obs_text(c, r.x + 10, r.y + (r.h - 10) / 2, NAMES[i], OBS_FONT_HEAD, OBS_PAPER, 124, OBS_ALIGN_LEFT);
        const int pw = (int)strlen(val) * 6 + 18;
        const int w = pw < 54 ? 54 : pw;
        obs_pill(c, r.x + r.w - 8 - w, r.y + (r.h - 16) / 2, w, 16, val, tone);
    }
}

static void draw_settings_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    draw_header(c, OBS_SIGIL_GEAR, "SETTINGS", NULL, "CONFIG", OBS_BADGE_WARN, false);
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
    if (display_landscape()) return (ui_rect_t){ 8, 128, 304, 70 };
    return (ui_rect_t){ 8, 146, 224, 96 };
}

static void draw_about_live_into(obs_canvas_t *c)
{
    const ui_rect_t r = about_live_rect();
    const bool land = display_landscape();
    obs_card(c, r.x, r.y, r.w, r.h, OBS_PANEL_DARK, OBS_DIM_GREEN, OBS_YELLOW);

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
        // 3 vertical telemetry bays side by side
        const int b1 = r.x + 100, b2 = r.x + 204;
        obs_vline(c, b1, r.y + 8, r.y + r.h - 8, OBS_BORDER);
        obs_vline(c, b2, r.y + 8, r.y + r.h - 8, OBS_BORDER);

        obs_micro(c, r.x + 10, r.y + 10, "UPTIME", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%" PRId64 ":%02" PRId64 ":%02" PRId64, up / 3600, up / 60 % 60, up % 60);
        obs_text(c, r.x + 10, r.y + 26, b, OBS_FONT_HEAD, OBS_YELLOW, 84, OBS_ALIGN_LEFT);
        obs_micro(c, r.x + 10, r.y + 46, "CONTINUOUS", OBS_DIM_GREEN, OBS_ALIGN_LEFT);

        obs_micro(c, b1 + 10, r.y + 10, "INT RAM FREE", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%u.%u KB", (unsigned)(ram_free / 1024), (unsigned)(ram_free % 1024 * 10 / 1024));
        obs_text(c, b1 + 10, r.y + 24, b, OBS_FONT_HEAD, OBS_GREEN, 88, OBS_ALIGN_LEFT);
        obs_seg_bar(c, b1 + 10, r.y + 42, 82, 6, 12, ram_pct, OBS_GREEN);
        snprintf(b, sizeof b, "MIN %u KB", (unsigned)(ram_min / 1024));
        obs_micro(c, b1 + 10, r.y + 53, b, OBS_SLATE, OBS_ALIGN_LEFT);

        obs_micro(c, b2 + 10, r.y + 10, "PSRAM FREE", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%u KB", (unsigned)(ps_free / 1024));
        obs_text(c, b2 + 10, r.y + 24, b, OBS_FONT_HEAD, OBS_PAPER, 88, OBS_ALIGN_LEFT);
        obs_seg_bar(c, b2 + 10, r.y + 42, 82, 6, 12, ps_pct, OBS_YELLOW);
        snprintf(b, sizeof b, "%d%% AVAIL", ps_pct);
        obs_micro(c, b2 + 10, r.y + 53, b, OBS_SLATE, OBS_ALIGN_LEFT);
    } else {
        // Portrait: Uptime row + 2 memory bays with segmented bars
        obs_micro(c, r.x + 10, r.y + 9, "UPTIME", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%" PRId64 "H %02" PRId64 "M %02" PRId64 "S", up / 3600, up / 60 % 60, up % 60);
        obs_text(c, r.x + r.w - 10, r.y + 7, b, OBS_FONT_HEAD, OBS_YELLOW, 140, OBS_ALIGN_RIGHT);
        obs_hline(c, r.x + 8, r.x + r.w - 9, r.y + 24, OBS_BORDER);

        const int mid = r.x + r.w / 2;
        obs_vline(c, mid, r.y + 30, r.y + r.h - 8, OBS_BORDER);

        obs_micro(c, r.x + 10, r.y + 31, "INT RAM", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%u.%u KB", (unsigned)(ram_free / 1024), (unsigned)(ram_free % 1024 * 10 / 1024));
        obs_text(c, r.x + 10, r.y + 44, b, OBS_FONT_HEAD, OBS_GREEN, 96, OBS_ALIGN_LEFT);
        obs_seg_bar(c, r.x + 10, r.y + 62, 92, 7, 12, ram_pct, OBS_GREEN);
        snprintf(b, sizeof b, "MIN %u KB", (unsigned)(ram_min / 1024));
        obs_micro(c, r.x + 10, r.y + 76, b, OBS_SLATE, OBS_ALIGN_LEFT);

        obs_micro(c, mid + 10, r.y + 31, "PSRAM", OBS_SLATE, OBS_ALIGN_LEFT);
        snprintf(b, sizeof b, "%u KB", (unsigned)(ps_free / 1024));
        obs_text(c, mid + 10, r.y + 44, b, OBS_FONT_HEAD, OBS_PAPER, 96, OBS_ALIGN_LEFT);
        obs_seg_bar(c, mid + 10, r.y + 62, 92, 7, 12, ps_pct, OBS_YELLOW);
        snprintf(b, sizeof b, "%d%% AVAIL", ps_pct);
        obs_micro(c, mid + 10, r.y + 76, b, OBS_SLATE, OBS_ALIGN_LEFT);
    }
}

static void draw_about_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    const bool land = display_landscape();
    const esp_app_desc_t *d = esp_app_get_description();
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    draw_header(c, OBS_SIGIL_CORE, "SYSTEM // INFO", NULL, "RX ONLY", OBS_BADGE_LIVE, false);

    // Dossier card
    const ui_rect_t doc = land ? (ui_rect_t){ 8, 44, 304, 78 } : (ui_rect_t){ 8, 42, 224, 98 };
    obs_card(c, doc.x, doc.y, doc.w, doc.h, OBS_PANEL_DARK, OBS_BORDER, OBS_GREEN);

    char line[64];
    snprintf(line, sizeof line, "PERISCOPE %.20s", d->version);
    obs_text(c, doc.x + 10, doc.y + 9, line, OBS_FONT_HEAD, OBS_PAPER, doc.w - 20, OBS_ALIGN_LEFT);
    snprintf(line, sizeof line, "BUILT   %.11s %.8s", d->date, d->time);
    obs_micro(c, doc.x + 10, doc.y + 26, line, OBS_SLATE, OBS_ALIGN_LEFT);
    obs_micro(c, doc.x + 10, doc.y + 39, "BOARD   ESP32-C5 / ST7789 240X320", OBS_PAPER, OBS_ALIGN_LEFT);
    obs_micro(c, doc.x + 10, doc.y + 52, "BANDS   2200-2650 / 5180-5800 MHZ", OBS_PAPER, OBS_ALIGN_LEFT);
    if (!land) {
        obs_micro(c, doc.x + 10, doc.y + 65, "CAPTURE DIRECT I/Q UP TO 80 MS/S", OBS_SLATE, OBS_ALIGN_LEFT);
        obs_micro(c, doc.x + 10, doc.y + 80, "CLEAN-ROOM MIT // D3FRAG", OBS_DIM_GREEN, OBS_ALIGN_LEFT);
    } else {
        obs_micro(c, doc.x + 10, doc.y + 64, "CAPTURE UP TO 80 MS/S // NO TX PATH COMPILED", OBS_GREEN, OBS_ALIGN_LEFT);
    }

    draw_about_live_into(c);

    if (!land) {
        // Dedicated Receive-Only Guarantee Banner in portrait
        obs_card(c, 8, 248, 224, 26, OBS_TRACK_DARK, OBS_GREEN, OBS_GREEN);
        obs_fill(c, 16, 259, 4, 4, OBS_GREEN);
        obs_micro(c, 26, 258, "RECEIVE ONLY: NO TX PATH BUILT", OBS_GREEN, OBS_ALIGN_LEFT);
    }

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
        case 0: settings_set(SET_START, !settings_get(SET_START, 0)); break;
        case 1: settings_set(SET_FIND_BEEP, !settings_get(SET_FIND_BEEP, 0)); break;
        case 2: settings_set(SET_FIND_LED, !settings_get(SET_FIND_LED, 1)); break;
        case 3: return MENU_DO_ORIENT;
        case 4: return MENU_DO_FLIP;
        case 5: return MENU_DO_CALIBRATE;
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
