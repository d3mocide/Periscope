#include "tune.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chip.h"
#include "display.h"
#include "obs_gfx.h"
#include "obs_theme.h"
#include "presets.h"
#include "ui.h"

#include "esp_log.h"

static const char *TAG = "tune";

enum { TAB_KEYS, TAB_PRESETS, TAB_RECENT, N_TABS };
static const char *const TAB_NAMES[N_TABS] = { "KEYPAD", "PRESETS", "RECENT" };

static struct {
    int tab;
    int group;            // presets tab: -1 = group list, else the open group
    char entry[5];        // keypad digits (MHz, up to 4)
    uint32_t cur;         // tuned frequency when the screen opened
    bool bad;             // last GO was out of range
    uint32_t res_mhz;
    int res_group, res_index;
} t = { .group = -1 };

// ---- Geometry (shared by drawing and hit tests) ----
#define HDR_H   34
#define TAB_H   28
#define FOOT_H  34
#define PAD     6

static ui_rect_t tab_rect(int i)
{
    const int w = (DISPLAY_W - 2 * PAD) / N_TABS;
    return (ui_rect_t){ (int16_t)(PAD + i * w), HDR_H + 4, (int16_t)(w - 4), TAB_H };
}

static ui_rect_t body(void)
{
    const int y0 = HDR_H + 4 + TAB_H + 6, y1 = DISPLAY_H - FOOT_H - 8;
    return (ui_rect_t){ PAD, (int16_t)y0, (int16_t)(DISPLAY_W - 2 * PAD), (int16_t)(y1 - y0) };
}

// Footer: BACK on the left, GO on the right (keypad only).
static ui_rect_t back_rect(void)
{
    return (ui_rect_t){ PAD, (int16_t)(DISPLAY_H - FOOT_H - 4), (int16_t)((DISPLAY_W - 2 * PAD) / 2 - 3), FOOT_H };
}

static ui_rect_t go_rect(void)
{
    const ui_rect_t b = back_rect();
    return (ui_rect_t){ (int16_t)(b.x + b.w + 6), b.y, b.w, FOOT_H };
}

// Grid cell i of a cols x rows grid filling the body (below an optional top band).
static ui_rect_t cell(int i, int cols, int rows, int top, int max_h)
{
    const ui_rect_t b = body();
    const int gap = 4;
    const int cw = (b.w - (cols - 1) * gap) / cols;
    int ch = (b.h - top - (rows - 1) * gap) / rows;
    if (max_h && ch > max_h) ch = max_h;
    const int c = i % cols, r = i / cols;
    return (ui_rect_t){ (int16_t)(b.x + c * (cw + gap)), (int16_t)(b.y + top + r * (ch + gap)), (int16_t)cw, (int16_t)ch };
}

#define KEY_TOP 44   // keypad: the entry readout sits above the keys
static const char *const KEYS[12] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "DEL", "0", "CLR" };

static ui_rect_t key_rect(int i) { return cell(i, 3, 4, KEY_TOP, 0); }

static int group_rows(void) { return (presets_count() + 1) / 2; }
static ui_rect_t group_rect(int i) { return cell(i, 2, group_rows() < 5 ? 5 : group_rows(), 0, 40); }

static ui_rect_t item_rect(int i, int n)
{
    const int rows = (n + 3) / 4;
    return cell(i, 4, rows < 4 ? 4 : rows, 18, 52);
}

static ui_rect_t recent_rect(int i) { return cell(i, 1, RECENT_MAX, 0, 36); }

static bool hit(ui_rect_t r, int x, int y)
{
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

// ---- Drawing ----
static void button(obs_canvas_t *c, ui_rect_t r, const char *label, const char *sub, bool lit, uint16_t accent)
{
    obs_card(c, r.x, r.y, r.w, r.h, lit ? OBS_SEL_GLOW : OBS_PANEL_DARK, lit ? OBS_YELLOW : OBS_BORDER, accent);
    if (sub) {
        obs_text(c, r.x + r.w / 2, r.y + (r.h - 22) / 2, label, OBS_FONT_HEAD, OBS_PAPER, r.w - 6, OBS_ALIGN_CENTER);
        obs_micro(c, r.x + r.w / 2, r.y + (r.h - 22) / 2 + 15, sub, OBS_SLATE, OBS_ALIGN_CENTER);
    } else {
        obs_text(c, r.x + r.w / 2, r.y + (r.h - 12) / 2, label, OBS_FONT_HEAD, lit ? OBS_YELLOW : OBS_PAPER,
                 r.w - 6, OBS_ALIGN_CENTER);
    }
}

static void draw_keys(obs_canvas_t *c)
{
    const ui_rect_t b = body();
    obs_card(c, b.x, b.y, b.w, KEY_TOP - 6, OBS_PANEL_DARK, t.bad ? OBS_RED : OBS_DIM_GREEN, OBS_GREEN);
    char e[24];
    snprintf(e, sizeof e, "%s%s MHZ", t.entry, strlen(t.entry) < 4 ? "_" : "");
    obs_text(c, b.x + 12, b.y + 8, e, OBS_FONT_HERO, t.bad ? OBS_RED : OBS_YELLOW, b.w - 24, OBS_ALIGN_LEFT);
    char range[32];
    snprintf(range, sizeof range, "%d-%d", CHIP_TUNE_MIN_MHZ, CHIP_TUNE_MAX_MHZ);
    obs_micro(c, b.x + b.w - 10, b.y + 15, range, OBS_SLATE, OBS_ALIGN_RIGHT);
    for (int i = 0; i < 12; i++) button(c, key_rect(i), KEYS[i], NULL, false, 0);
}

static void draw_presets(obs_canvas_t *c)
{
    if (t.group < 0) {
        for (int i = 0; i < presets_count(); i++) {
            const preset_group_t *g = presets_group(i);
            char n[8];
            snprintf(n, sizeof n, "%u CH", g->n);
            button(c, group_rect(i), g->name, n, false, OBS_GREEN);
        }
        return;
    }
    const preset_group_t *g = presets_group(t.group);
    if (!g) return;
    const ui_rect_t b = body();
    obs_micro(c, b.x + 2, b.y + 3, g->name, OBS_GREEN, OBS_ALIGN_LEFT);
    obs_micro(c, b.x + b.w - 2, b.y + 3, "TAP A CHANNEL", OBS_SLATE, OBS_ALIGN_RIGHT);
    for (int i = 0; i < g->n; i++) {
        char f[8];
        snprintf(f, sizeof f, "%u", g->item[i].mhz);
        button(c, item_rect(i, g->n), g->item[i].label, f, g->item[i].mhz == t.cur, 0);
    }
}

static void draw_recent(obs_canvas_t *c)
{
    uint16_t r[RECENT_MAX];
    const int n = recent_get(r);
    if (!n) {
        const ui_rect_t b = body();
        obs_micro(c, b.x + b.w / 2, b.y + 20, "NOTHING TUNED FROM HERE YET", OBS_SLATE, OBS_ALIGN_CENTER);
        return;
    }
    for (int i = 0; i < n; i++) {
        char f[16];
        snprintf(f, sizeof f, "%u MHZ", r[i]);
        button(c, recent_rect(i), f, NULL, r[i] == t.cur, 0);
    }
}

static void draw_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    obs_fill(c, 0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    obs_fill(c, 0, 0, DISPLAY_W, HDR_H, OBS_PANEL_DARK);
    obs_hline(c, 0, DISPLAY_W - 1, HDR_H - 1, OBS_BORDER);
    obs_hline(c, 0, 14, HDR_H - 1, OBS_GREEN);
    obs_hline(c, DISPLAY_W - 15, DISPLAY_W - 1, HDR_H - 1, OBS_GREEN);
    obs_text(c, 10, (HDR_H - 16) / 2, "TUNE", OBS_FONT_TITLE, OBS_PAPER, 80, OBS_ALIGN_LEFT);
    char cur[20];
    snprintf(cur, sizeof cur, "NOW %lu MHZ", (unsigned long)t.cur);
    obs_text(c, DISPLAY_W - 10, (HDR_H - 12) / 2, cur, OBS_FONT_HEAD, OBS_YELLOW, DISPLAY_W - 100, OBS_ALIGN_RIGHT);

    for (int i = 0; i < N_TABS; i++) button(c, tab_rect(i), TAB_NAMES[i], NULL, i == t.tab, 0);

    if (t.tab == TAB_KEYS) draw_keys(c);
    else if (t.tab == TAB_PRESETS) draw_presets(c);
    else draw_recent(c);

    button(c, back_rect(), t.tab == TAB_PRESETS && t.group >= 0 ? "< GROUPS" : "BACK", NULL, false, 0);
    if (t.tab == TAB_KEYS) button(c, go_rect(), "GO", NULL, true, OBS_GREEN);
}

void tune_redraw(void)
{
    display_scroll_off();
    obs_render(0, 0, DISPLAY_W, DISPLAY_H, draw_cb, NULL);
}

void tune_show(uint32_t cur_mhz)
{
    t.cur = cur_mhz;
    t.entry[0] = 0;
    t.bad = false;
    tune_redraw();
}

static tune_action_t go(uint32_t mhz, int group, int index)
{
    if (mhz < CHIP_TUNE_MIN_MHZ || mhz > CHIP_TUNE_MAX_MHZ) {
        t.bad = true;
        tune_redraw();
        return TUNE_NONE;
    }
    t.res_mhz = mhz;
    t.res_group = group;
    t.res_index = index;
    recent_push(mhz);
    ESP_LOGI(TAG, "go %lu MHz (group %d item %d)", (unsigned long)mhz, group, index);
    return TUNE_GO;
}

tune_action_t tune_tap(int x, int y)
{
    for (int i = 0; i < N_TABS; i++) {
        if (hit(tab_rect(i), x, y)) {
            t.tab = i;
            t.group = -1;
            t.bad = false;
            tune_redraw();
            return TUNE_NONE;
        }
    }
    if (hit(back_rect(), x, y)) {
        if (t.tab == TAB_PRESETS && t.group >= 0) {
            t.group = -1;
            tune_redraw();
            return TUNE_NONE;
        }
        return TUNE_BACK;
    }
    if (t.tab == TAB_KEYS) {
        if (hit(go_rect(), x, y)) {
            if (!t.entry[0]) return TUNE_NONE;
            return go((uint32_t)atoi(t.entry), -1, -1);
        }
        for (int i = 0; i < 12; i++) {
            if (!hit(key_rect(i), x, y)) continue;
            const size_t n = strlen(t.entry);
            if (i == 9) { if (n) t.entry[n - 1] = 0; }          // DEL
            else if (i == 11) t.entry[0] = 0;                    // CLR
            else if (n < 4) { t.entry[n] = KEYS[i][0]; t.entry[n + 1] = 0; }
            t.bad = false;
            tune_redraw();
            return TUNE_NONE;
        }
    } else if (t.tab == TAB_PRESETS) {
        if (t.group < 0) {
            for (int i = 0; i < presets_count(); i++) {
                if (hit(group_rect(i), x, y)) {
                    t.group = i;
                    tune_redraw();
                    return TUNE_NONE;
                }
            }
        } else {
            const preset_group_t *g = presets_group(t.group);
            for (int i = 0; g && i < g->n; i++) {
                if (hit(item_rect(i, g->n), x, y)) return go(g->item[i].mhz, t.group, i);
            }
        }
    } else {
        uint16_t r[RECENT_MAX];
        const int n = recent_get(r);
        for (int i = 0; i < n; i++) {
            if (hit(recent_rect(i), x, y)) return go(r[i], -1, -1);
        }
    }
    return TUNE_NONE;
}

void tune_result(uint32_t *mhz, int *group, int *index)
{
    *mhz = t.res_mhz;
    *group = t.res_group;
    *index = t.res_index;
}
