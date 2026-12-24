// Strip-clipped 2D Observatory drawing primitives backed by display's DMA strip
// buffer (zero extra SRAM allocation, zero flicker).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "obs_fonts.h"
#include "obs_theme.h"

typedef struct {
    uint16_t *buf_be;   // big-endian RGB565 strip buffer (stride = w)
    int ox, oy;         // screen origin of this strip
    int w, h;           // strip dimensions
} obs_canvas_t;

typedef void (*obs_draw_fn)(obs_canvas_t *c, void *ctx);

typedef enum {
    OBS_ALIGN_LEFT = 0,
    OBS_ALIGN_CENTER = 1,
    OBS_ALIGN_RIGHT = 2,
} obs_align_t;

typedef enum {
    OBS_BADGE_LIVE = 0,
    OBS_BADGE_WARN,
    OBS_BADGE_PINK,
    OBS_BADGE_MUTED,
    OBS_BADGE_FAULT,
} obs_badge_tone_t;

typedef enum {
    OBS_SIGIL_PRISM = 0,     // Periscope prism / hex aperture mark
    OBS_SIGIL_WAVE,          // Live spectrum scope
    OBS_SIGIL_BARS,          // Panorama sweep bars
    OBS_SIGIL_RETICLE,       // Signal Find crosshair reticle
    OBS_SIGIL_GEAR,          // Settings hex-orbit
    OBS_SIGIL_CORE,          // System / About core
} obs_sigil_t;

// Renders screen region (x, y, w, h) strip-by-strip through fn, compositing in
// RAM and DMAing each strip cleanly to the panel.
void obs_render(int x, int y, int w, int h, obs_draw_fn fn, void *ctx);

// ---- Basic primitives (screen coordinates) ----
void obs_pixel(obs_canvas_t *c, int x, int y, uint16_t color);
void obs_fill(obs_canvas_t *c, int x, int y, int w, int h, uint16_t color);
void obs_hline(obs_canvas_t *c, int x0, int x1, int y, uint16_t color);
void obs_vline(obs_canvas_t *c, int x, int y0, int y1, uint16_t color);
void obs_rect(obs_canvas_t *c, int x, int y, int w, int h, uint16_t color);
void obs_line(obs_canvas_t *c, int x0, int y0, int x1, int y1, uint16_t color);
void obs_dashed_h(obs_canvas_t *c, int x0, int x1, int y, uint16_t color, int on, int off);
void obs_dashed_v(obs_canvas_t *c, int x, int y0, int y1, uint16_t color, int on, int off);
void obs_circle(obs_canvas_t *c, int cx, int cy, int r, uint16_t color);
void obs_fill_circle(obs_canvas_t *c, int cx, int cy, int r, uint16_t color);

// ---- Sacred geometry & Observatory chrome ----
void obs_hexagon(obs_canvas_t *c, int cx, int cy, int r, uint16_t color);
void obs_diamond(obs_canvas_t *c, int cx, int cy, int r, uint16_t color);
void obs_diamond_fill(obs_canvas_t *c, int cx, int cy, int r, uint16_t color);
void obs_target_lock(obs_canvas_t *c, int cx, int cy, int half, int arm, uint16_t color);
// Chamfered card: dark fill, clipped top-right & bottom-left corners, border,
// and optional crisp corner ticks (no bar fingernail).
void obs_card(obs_canvas_t *c, int x, int y, int w, int h, uint16_t fill, uint16_t border, uint16_t corner_accent);
// Chamfered octagonal aperture with bright Field Green corner L-accents and datum ticks.
void obs_aperture(obs_canvas_t *c, int x, int y, int w, int h, uint16_t border, uint16_t corner);
// Chamfered top-right/top-left status badge pill with status dot + 1x micro label.
void obs_pill(obs_canvas_t *c, int x, int y, int w, int h, const char *label, obs_badge_tone_t tone);
// Segmented progress / strength bar.
void obs_seg_bar(obs_canvas_t *c, int x, int y, int w, int h, int segs, int pct, uint16_t color);
// Small 10x10 mode sigil (top-left of headers and menu cards).
void obs_sigil(obs_canvas_t *c, int x, int y, obs_sigil_t s);
// Larger Periscope optical prism + hex aperture emblem (radius ~16-22 px).
void obs_periscope_mark(obs_canvas_t *c, int cx, int cy, int r);

// ---- Typography ----
int obs_text_width(const char *s, obs_font_id_t id);
// Draws flash bitmap font text; clips cleanly to max_w (with "..." if max_w > 0).
// Returns rendered width in pixels.
int obs_text(obs_canvas_t *c, int x, int y, const char *s, obs_font_id_t id,
             uint16_t color, int max_w, obs_align_t align);
// Crisp 1x 5x7 micro text (never integer-scaled!). Transparent background.
int obs_micro(obs_canvas_t *c, int x, int y, const char *s, uint16_t color, obs_align_t align);

// ---- Observatory thermal / waterfall color ramp ----
// Returns native RGB565 for t in [0, 255]:
// Abyssal Plasma RF ramp: True Black -> Cobalt -> Electric Cyan -> Solar Amber -> Coral-Red -> White-Hot.
uint16_t obs_thermal_color(int t);
