#include "menu.h"

#include <stdio.h>
#include <string.h>

#include "display.h"
#include "settings.h"

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

// Portrait 240 x 320 or landscape 320 x 240; sizes follow the screen.
// Home: title band, then five full-width tiles.
#define TITLE_H     44
#define TILE_Y0     48
#define TILE_GAP    4
#define N_TILES     5
#define TILE_H      ((DISPLAY_H - TILE_Y0) / N_TILES - TILE_GAP)   // 50 portrait, 34 landscape
// Settings and About: title, rows, BACK at the bottom.
#define N_ROWS      6
#define ROW_Y0      38
#define BACK_H      34
#define BACK_Y      (DISPLAY_H - BACK_H - 2)
#define ROW_H       ((BACK_Y - ROW_Y0 - 2) / N_ROWS)                // 40 portrait, 27 landscape

static menu_screen_t s_screen;
static int32_t s_find_khz;
static int64_t s_tick;

static void title(const char *t, const char *sub)
{
    display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
    const int scale = sub ? 3 : 2;
    const int tw = (int)strlen(t) * 6 * scale;
    display_text((DISPLAY_W - tw) / 2, sub ? 6 : 12, t, COLOR_CYAN, COLOR_BLACK, scale);
    if (sub) display_text((DISPLAY_W - (int)strlen(sub) * 6) / 2, 32, sub, COLOR_GREY, COLOR_BLACK, 1);
    display_fill(8, sub ? TITLE_H - 2 : 34, DISPLAY_W - 16, 1, COLOR_GREY);
}

static void frame(int x, int y, int w, int h, uint16_t accent)
{
    display_fill(x, y, w, h, COLOR_GREY);
    display_fill(x + 1, y + 1, w - 2, h - 2, COLOR_BLACK);
    if (accent) display_fill(x + 1, y + 1, 5, h - 2, accent);
}

static void draw_home(void)
{
    title("PERISCOPE", "RECEIVE-ONLY SPECTRUM SCANNER");
    char find_sub[40];
    snprintf(find_sub, sizeof find_sub, "HOT/COLD ON %ld.%ld MHZ", (long)(s_find_khz / 1000),
             (long)(s_find_khz % 1000 / 100));
    const struct { const char *name, *sub; uint16_t accent; } tiles[N_TILES] = {
        { "LIVE", "SPECTRUM AND WATERFALL", COLOR_GREEN },
        { "PANORAMA", "SWEEP 2.4 / 2.4 WIDE / 5 GHZ", COLOR_CYAN },
        { "FIND", find_sub, COLOR_YELLOW },
        { "SETTINGS", "START, SOUND, LED, SCREEN, TOUCH", COLOR_GREY },
        { "ABOUT", "VERSION, UPTIME, MEMORY", COLOR_GREY },
    };
    for (int i = 0; i < N_TILES; i++) {
        const int y = TILE_Y0 + i * (TILE_H + TILE_GAP);
        const int ty = y + (TILE_H - 26) / 2;
        frame(4, y, DISPLAY_W - 8, TILE_H, tiles[i].accent);
        display_text(16, ty, tiles[i].name, COLOR_WHITE, COLOR_BLACK, 2);
        display_text(16, ty + 19, tiles[i].sub, COLOR_GREY, COLOR_BLACK, 1);
        display_text(DISPLAY_W - 22, y + (TILE_H - 16) / 2, ">", COLOR_GREY, COLOR_BLACK, 2);
    }
}

static void back_button(void)
{
    frame(4, BACK_Y, DISPLAY_W - 8, BACK_H, 0);
    display_text((DISPLAY_W - 4 * 12) / 2, BACK_Y + 9, "BACK", COLOR_WHITE, COLOR_BLACK, 2);
}

static void draw_row(int i)
{
    static const char *const names[N_ROWS] = { "START IN", "FIND BEEPS", "FIND LED", "SCREEN", "TURN", "TOUCH" };
    char val[16] = "";
    switch (i) {
    case 0: snprintf(val, sizeof val, "%s", settings_get(SET_START, 0) ? "MENU" : "LAST"); break;
    case 1: snprintf(val, sizeof val, "%s", settings_get(SET_FIND_BEEP, 0) ? "ON" : "OFF"); break;
    case 2: snprintf(val, sizeof val, "%s", settings_get(SET_FIND_LED, 1) ? "ON" : "OFF"); break;
    case 3: snprintf(val, sizeof val, "%s", display_landscape() ? "LANDSCAPE" : "PORTRAIT"); break;
    case 4: snprintf(val, sizeof val, "180"); break;
    case 5: snprintf(val, sizeof val, "CALIBRATE"); break;
    default: return;
    }
    const int y = ROW_Y0 + i * ROW_H, ty = y + (ROW_H - 4 - 16) / 2;
    frame(4, y, DISPLAY_W - 8, ROW_H - 4, 0);
    display_text(12, ty, names[i], COLOR_WHITE, COLOR_BLACK, 2);
    const int vw = (int)strlen(val) * 12;
    display_text(DISPLAY_W - 12 - vw, ty, val, i < 4 ? COLOR_YELLOW : COLOR_CYAN, COLOR_BLACK, 2);
}

static void draw_settings(void)
{
    title("SETTINGS", NULL);
    for (int i = 0; i < N_ROWS; i++) draw_row(i);
    back_button();
}

static void about_values(void)
{
    char line[48];
    const int64_t up = esp_timer_get_time() / 1000000;
    const int y0 = ROW_Y0 + 4;
    snprintf(line, sizeof line, "UPTIME   %3lldH %02lldM %02lldS     ", up / 3600, up / 60 % 60, up % 60);
    display_text(12, y0 + 5 * 14, line, COLOR_WHITE, COLOR_BLACK, 1);
    snprintf(line, sizeof line, "RAM FREE %6u B, LOWEST %6u B  ", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
    display_text(12, y0 + 6 * 14, line, COLOR_WHITE, COLOR_BLACK, 1);
    snprintf(line, sizeof line, "PSRAM    %4u KB FREE          ",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    display_text(12, y0 + 7 * 14, line, COLOR_WHITE, COLOR_BLACK, 1);
}

static void draw_about(void)
{
    title("ABOUT", NULL);
    const esp_app_desc_t *d = esp_app_get_description();
    char line[48];
    const int y0 = ROW_Y0 + 4;
    snprintf(line, sizeof line, "PERISCOPE %.28s", d->version);
    display_text(12, y0, line, COLOR_CYAN, COLOR_BLACK, 1);
    snprintf(line, sizeof line, "BUILT    %.11s %.8s", d->date, d->time);
    display_text(12, y0 + 14, line, COLOR_WHITE, COLOR_BLACK, 1);
    display_text(12, y0 + 28, "BOARD    ESP32-C5, ST7789 240X320", COLOR_WHITE, COLOR_BLACK, 1);
    display_text(12, y0 + 42, "RADIO    2200-2650, 5180-5800 MHZ", COLOR_WHITE, COLOR_BLACK, 1);
    display_text(12, y0 + 56, "         CAPTURE UP TO 80 MS/S", COLOR_WHITE, COLOR_BLACK, 1);
    about_values();
    display_text(12, y0 + 9 * 14, "RECEIVE ONLY: THERE IS NO TRANSMIT", COLOR_GREEN, COLOR_BLACK, 1);
    display_text(12, y0 + 10 * 14, "PATH IN THIS FIRMWARE.", COLOR_GREEN, COLOR_BLACK, 1);
    back_button();
}

void menu_show(menu_screen_t screen, int32_t find_khz)
{
    s_screen = screen;
    s_find_khz = find_khz;
    display_scroll_off();
    switch (screen) {
    case MENU_HOME: draw_home(); break;
    case MENU_SETTINGS: draw_settings(); break;
    case MENU_ABOUT: draw_about(); break;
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
        if (y < TILE_Y0) return MENU_NONE;
        const int i = (y - TILE_Y0) / (TILE_H + TILE_GAP);
        switch (i) {
        case 0: return MENU_GO_LIVE;
        case 1: return MENU_GO_PAN;
        case 2: return MENU_GO_FIND;
        case 3: menu_show(MENU_SETTINGS, s_find_khz); return MENU_NONE;
        case 4: menu_show(MENU_ABOUT, s_find_khz); return MENU_NONE;
        default: return MENU_NONE;
        }
    }
    if (y >= BACK_Y) {
        menu_show(MENU_HOME, s_find_khz);
        return MENU_NONE;
    }
    if (s_screen != MENU_SETTINGS || y < ROW_Y0) return MENU_NONE;
    const int i = (y - ROW_Y0) / ROW_H;
    switch (i) {
    case 0: settings_set(SET_START, !settings_get(SET_START, 0)); break;
    case 1: settings_set(SET_FIND_BEEP, !settings_get(SET_FIND_BEEP, 0)); break;
    case 2: settings_set(SET_FIND_LED, !settings_get(SET_FIND_LED, 1)); break;
    case 3: return MENU_DO_ORIENT;
    case 4: return MENU_DO_FLIP;
    case 5: return MENU_DO_CALIBRATE;
    default: return MENU_NONE;
    }
    draw_row(i);
    return MENU_NONE;
}

void menu_tick(void)
{
    const int64_t now = esp_timer_get_time();
    if (now - s_tick < 1000000) return;
    s_tick = now;
    if (s_screen == MENU_ABOUT) about_values();
}
