#include "ui.h"

#include <string.h>

#include "display.h"

// Portrait: status 0-15, spectrum 16-111, axis 112, waterfall 120-271, then
// two button rows: options + MENU (272), navigation (296), thumb nearest.
static const ui_layout_t PORTRAIT = {
    .plot_w = 240,
    .status_y = 0,
    .spec = { 0, 16, 240, 96 },
    .axis_y = 112,
    .wf = { 0, 120, 240, 152 },
    .btn = {
        [UI_LEFT] = { 0, 296, 60, 24 },   [UI_MINUS] = { 60, 296, 60, 24 },
        [UI_PLUS] = { 120, 296, 60, 24 }, [UI_RIGHT] = { 180, 296, 60, 24 },
        [UI_OPT1] = { 0, 272, 60, 24 },   [UI_OPT2] = { 60, 272, 60, 24 },
        [UI_OPT3] = { 120, 272, 60, 24 }, [UI_MENU] = { 180, 272, 60, 24 },
    },
};

// Landscape: plot 256 wide on the left (status 0-15, spectrum 16-95, axis 96,
// waterfall 104-239), a 64 px button column on the right: < >, - +, three
// options, MENU at the bottom.
static const ui_layout_t LANDSCAPE = {
    .plot_w = 256,
    .status_y = 0,
    .spec = { 0, 16, 256, 80 },
    .axis_y = 96,
    .wf = { 0, 104, 256, 136 },
    .btn = {
        [UI_LEFT] = { 256, 0, 32, 40 },   [UI_RIGHT] = { 288, 0, 32, 40 },
        [UI_MINUS] = { 256, 40, 32, 40 }, [UI_PLUS] = { 288, 40, 32, 40 },
        [UI_OPT1] = { 256, 80, 64, 40 },  [UI_OPT2] = { 256, 120, 64, 40 },
        [UI_OPT3] = { 256, 160, 64, 40 }, [UI_MENU] = { 256, 200, 64, 40 },
    },
};

const ui_layout_t *ui(void)
{
    return display_landscape() ? &LANDSCAPE : &PORTRAIT;
}

static bool in(const ui_rect_t *r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

int ui_button_at(int x, int y)
{
    const ui_layout_t *l = ui();
    for (int i = 0; i < UI_NBTN; i++) if (in(&l->btn[i], x, y)) return i;
    return -1;
}

bool ui_in_plot(int x, int y)
{
    const ui_layout_t *l = ui();
    return x < l->plot_w && y >= l->spec.y && y < l->wf.y + l->wf.h;
}

void ui_draw_buttons(const char *const lab[UI_NBTN], unsigned lit)
{
    const ui_layout_t *l = ui();
    for (int i = 0; i < UI_NBTN; i++) {
        const ui_rect_t *r = &l->btn[i];
        const bool on = lab[i] && lab[i][0];
        const bool nav = i <= UI_RIGHT;
        display_fill(r->x, r->y, r->w, r->h, on ? (nav ? RGB565(0, 110, 140) : COLOR_GREY) : COLOR_BLACK);
        display_fill(r->x + 2, r->y + 2, r->w - 4, r->h - 4, COLOR_BLACK);
        if (!on) continue;
        const int n = (int)strlen(lab[i]);
        const int scale = n * 12 <= r->w - 4 ? 2 : 1;      // long labels drop to the small font
        const int tw = n * 6 * scale, th = 8 * scale;
        display_text(r->x + (r->w - tw) / 2, r->y + (r->h - th) / 2, lab[i],
                     (lit >> i) & 1 ? COLOR_YELLOW : COLOR_WHITE, COLOR_BLACK, scale);
    }
}
