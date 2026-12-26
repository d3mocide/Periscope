// Shared Observatory screen layout and chrome for Live, Panorama, and Find,
// in both Portrait (240 x 320, tactile control deck along the bottom) and
// Landscape (320 x 240, control column on the right).
//
// Every screen shares eight buttons: navigation (< - + >), three mode options,
// and MENU. Visual chrome renders flicker-free via strip canvas.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "obs_gfx.h"

typedef struct {
    int16_t x, y, w, h;
} ui_rect_t;

// Hit test for buttons: 2 px of slack all round (gaps between buttons are 4 px
// or more), and a button whose bottom is within 12 px of the screen edge takes
// taps down to the edge. The bottom of a resistive panel lies outside the
// calibration targets and reads least well.
#define UI_HIT_SLACK  2
#define UI_HIT_EDGE   12
static inline bool ui_hit(ui_rect_t r, int x, int y, int screen_h)
{
    int y1 = r.y + r.h + UI_HIT_SLACK;
    if (r.y + r.h >= screen_h - UI_HIT_EDGE) y1 = screen_h;
    return x >= r.x - UI_HIT_SLACK && x < r.x + r.w + UI_HIT_SLACK && y >= r.y - UI_HIT_SLACK && y < y1;
}

enum { UI_LEFT, UI_MINUS, UI_PLUS, UI_RIGHT, UI_OPT1, UI_OPT2, UI_OPT3, UI_MENU, UI_NBTN };

typedef struct {
    int plot_w;                 // trace columns (x 0 .. plot_w - 1)
    ui_rect_t header;           // Observatory telemetry header dock
    ui_rect_t spec;             // spectrum (or Find's readout) aperture
    ui_rect_t axis;             // calibrated axis strip with tick marks
    ui_rect_t wf;               // waterfall (or Find's history), scrolling
    ui_rect_t deck;             // full button deck bounding rect
    ui_rect_t btn[UI_NBTN];     // touch hit rects (seamless, no dead gaps)
} ui_layout_t;

typedef struct {
    obs_sigil_t sigil;
    const char *primary;        // Chakra Petch Head (e.g. "2437 MHZ" or "2400-2500")
    uint16_t primary_color;
    const char *meta;           // short Micro tag next to primary (e.g. "20M A8")
    const char *badge;          // right pill label ("LIVE", "PAN", "FIND", "PAUSE")
    obs_badge_tone_t badge_tone;
    uint16_t accent_color;      // top/bottom datum bar accent
    const char *sub_left;       // bottom-left telemetry (e.g. "PK 2462.1 +28DB")
    uint16_t sub_left_color;
    bool sub_left_dot;          // draw small Signal Pink focus dot before sub_left
    const char *sub_right;      // bottom-right telemetry (e.g. "46.2 FPS")
    uint16_t sub_right_color;
} ui_header_t;

typedef struct {
    const char *tag;            // optional micro caption on top (e.g. "STEP", "BAND", "AVG")
    const char *val;            // main label (e.g. "5M", "2.4W", "HOLD", "<", "MENU")
} ui_btn_t;

// The layout for the current display orientation.
const ui_layout_t *ui(void);
// Button under screen point (x, y), or -1.
int ui_button_at(int x, int y);
// True if (x, y) is on the spectrum or waterfall.
bool ui_in_plot(int x, int y);
// Draws the Observatory telemetry header dock in one flicker-free strip pass.
void ui_draw_header(const ui_header_t *hdr);
// Draws the calibrated axis strip (ticks + left/center/right labels).
void ui_draw_axis(const char *left, const char *center, const char *right, bool highlight_center);
// Draws the eight tactile Observatory buttons. Bits in `lit` (1 << UI_x) light
// up that button with Selection Glow + Calibration Yellow accent & LED dot.
void ui_draw_buttons(const ui_btn_t btns[UI_NBTN], unsigned lit);
