// Screen layout shared by the live, panorama and Find screens, for portrait
// (240 x 320, buttons along the bottom) and landscape (320 x 240, buttons in a
// column on the right, by the USB ports).
//
// Every screen has the same eight buttons: a navigation group (< - + >: move
// and zoom, each screen decides what that means), three option buttons, and
// MENU. Modes are switched from the menu.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int16_t x, y, w, h;
} ui_rect_t;

enum { UI_LEFT, UI_MINUS, UI_PLUS, UI_RIGHT, UI_OPT1, UI_OPT2, UI_OPT3, UI_MENU, UI_NBTN };

typedef struct {
    int plot_w;                 // trace columns (x 0 .. plot_w - 1)
    int status_y;               // two 8 px text lines
    ui_rect_t spec;             // spectrum (or Find's readout)
    int axis_y;                 // 8 px axis label line
    ui_rect_t wf;               // waterfall (or Find's history), scrolling
    ui_rect_t btn[UI_NBTN];
} ui_layout_t;

// The layout for the current display orientation.
const ui_layout_t *ui(void);
// Button under screen point (x, y), or -1.
int ui_button_at(int x, int y);
// True if (x, y) is on the spectrum or waterfall.
bool ui_in_plot(int x, int y);
// Draws the eight buttons. Empty labels draw as blank slots; bits set in
// `lit` (1 << UI_x) draw that label in yellow.
void ui_draw_buttons(const char *const lab[UI_NBTN], unsigned lit);
