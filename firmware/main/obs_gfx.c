#include "obs_gfx.h"

#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "font5x7.h"

static inline int min_i(int a, int b) { return a < b ? a : b; }
static inline int max_i(int a, int b) { return a > b ? a : b; }

typedef struct {
    obs_draw_fn fn;
    void *ctx;
    int rx;
} render_wrap_t;

static void strip_cb(uint16_t *buf_be, int y0, int w, int h, void *vctx)
{
    const render_wrap_t *rw = (const render_wrap_t *)vctx;
    obs_canvas_t c = { .buf_be = buf_be, .ox = rw->rx, .oy = y0, .w = w, .h = h };
    rw->fn(&c, rw->ctx);
}

void obs_render(int x, int y, int w, int h, obs_draw_fn fn, void *ctx)
{
    render_wrap_t rw = { .fn = fn, .ctx = ctx, .rx = x };
    display_draw_strips(x, y, w, h, strip_cb, &rw);
}

void obs_pixel(obs_canvas_t *c, int x, int y, uint16_t color)
{
    const int lx = x - c->ox, ly = y - c->oy;
    if ((unsigned)lx < (unsigned)c->w && (unsigned)ly < (unsigned)c->h) {
        c->buf_be[ly * c->w + lx] = DISPLAY_BE(color);
    }
}

void obs_fill(obs_canvas_t *c, int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    int x0 = max_i(x, c->ox), x1 = min_i(x + w, c->ox + c->w);
    int y0 = max_i(y, c->oy), y1 = min_i(y + h, c->oy + c->h);
    if (x0 >= x1 || y0 >= y1) return;
    const uint16_t be = DISPLAY_BE(color);
    for (int py = y0; py < y1; py++) {
        uint16_t *row = c->buf_be + (py - c->oy) * c->w + (x0 - c->ox);
        const int n = x1 - x0;
        for (int i = 0; i < n; i++) row[i] = be;
    }
}

void obs_hline(obs_canvas_t *c, int x0, int x1, int y, uint16_t color)
{
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    obs_fill(c, x0, y, x1 - x0 + 1, 1, color);
}

void obs_vline(obs_canvas_t *c, int x, int y0, int y1, uint16_t color)
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    obs_fill(c, x, y0, 1, y1 - y0 + 1, color);
}

void obs_rect(obs_canvas_t *c, int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    obs_hline(c, x, x + w - 1, y, color);
    obs_hline(c, x, x + w - 1, y + h - 1, color);
    obs_vline(c, x, y, y + h - 1, color);
    obs_vline(c, x + w - 1, y, y + h - 1, color);
}

void obs_line(obs_canvas_t *c, int x0, int y0, int x1, int y1, uint16_t color)
{
    // Quick vertical strip reject
    const int ymin = min_i(y0, y1), ymax = max_i(y0, y1);
    if (ymax < c->oy || ymin >= c->oy + c->h) return;
    if (y0 == y1) { obs_hline(c, x0, x1, y0, color); return; }
    if (x0 == x1) { obs_vline(c, x0, y0, y1, color); return; }

    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    const uint16_t be = DISPLAY_BE(color);
    for (;;) {
        const int lx = x0 - c->ox, ly = y0 - c->oy;
        if ((unsigned)lx < (unsigned)c->w && (unsigned)ly < (unsigned)c->h) {
            c->buf_be[ly * c->w + lx] = be;
        }
        if (x0 == x1 && y0 == y1) break;
        const int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void obs_dashed_h(obs_canvas_t *c, int x0, int x1, int y, uint16_t color, int on, int off)
{
    if (y < c->oy || y >= c->oy + c->h) return;
    const int step = on + off;
    if (step <= 0) return;
    for (int x = x0; x <= x1; x += step) {
        obs_hline(c, x, min_i(x1, x + on - 1), y, color);
    }
}

void obs_dashed_v(obs_canvas_t *c, int x, int y0, int y1, uint16_t color, int on, int off)
{
    if (x < c->ox || x >= c->ox + c->w) return;
    const int step = on + off;
    if (step <= 0) return;
    for (int y = y0; y <= y1; y += step) {
        obs_vline(c, x, y, min_i(y1, y + on - 1), color);
    }
}

void obs_circle(obs_canvas_t *c, int cx, int cy, int r, uint16_t color)
{
    if (cy + r < c->oy || cy - r >= c->oy + c->h || r < 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        obs_pixel(c, cx + x, cy + y, color);
        obs_pixel(c, cx + y, cy + x, color);
        obs_pixel(c, cx - y, cy + x, color);
        obs_pixel(c, cx - x, cy + y, color);
        obs_pixel(c, cx - x, cy - y, color);
        obs_pixel(c, cx - y, cy - x, color);
        obs_pixel(c, cx + y, cy - x, color);
        obs_pixel(c, cx + x, cy - y, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void obs_fill_circle(obs_canvas_t *c, int cx, int cy, int r, uint16_t color)
{
    if (cy + r < c->oy || cy - r >= c->oy + c->h || r < 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        obs_hline(c, cx - x, cx + x, cy + y, color);
        obs_hline(c, cx - x, cx + x, cy - y, color);
        obs_hline(c, cx - y, cx + y, cy + x, color);
        obs_hline(c, cx - y, cx + y, cy - x, color);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void obs_hexagon(obs_canvas_t *c, int cx, int cy, int r, uint16_t color)
{
    if (cy + r < c->oy || cy - r >= c->oy + c->h || r <= 0) return;
    // Point-top regular hexagon: dx = r * sqrt(3)/2 (~0.866), dy = r / 2
    const int dx = (r * 866 + 500) / 1000;
    const int dy = (r + 1) / 2;
    const int vx[6] = { cx, cx + dx, cx + dx, cx, cx - dx, cx - dx };
    const int vy[6] = { cy - r, cy - dy, cy + dy, cy + r, cy + dy, cy - dy };
    for (int i = 0; i < 6; i++) {
        obs_line(c, vx[i], vy[i], vx[(i + 1) % 6], vy[(i + 1) % 6], color);
    }
}

void obs_diamond(obs_canvas_t *c, int cx, int cy, int r, uint16_t color)
{
    if (cy + r < c->oy || cy - r >= c->oy + c->h) return;
    obs_line(c, cx, cy - r, cx + r, cy, color);
    obs_line(c, cx + r, cy, cx, cy + r, color);
    obs_line(c, cx, cy + r, cx - r, cy, color);
    obs_line(c, cx - r, cy, cx, cy - r, color);
}

void obs_diamond_fill(obs_canvas_t *c, int cx, int cy, int r, uint16_t color)
{
    if (cy + r < c->oy || cy - r >= c->oy + c->h) return;
    for (int dy = -r; dy <= r; dy++) {
        const int span = r - abs(dy);
        obs_hline(c, cx - span, cx + span, cy + dy, color);
    }
}

void obs_target_lock(obs_canvas_t *c, int cx, int cy, int half, int arm, uint16_t color)
{
    if (cy + half < c->oy || cy - half >= c->oy + c->h) return;
    obs_hline(c, cx - half, cx - half + arm, cy - half, color);
    obs_vline(c, cx - half, cy - half, cy - half + arm, color);
    obs_hline(c, cx + half - arm, cx + half, cy - half, color);
    obs_vline(c, cx + half, cy - half, cy - half + arm, color);
    obs_hline(c, cx - half, cx - half + arm, cy + half, color);
    obs_vline(c, cx - half, cy + half - arm, cy + half, color);
    obs_hline(c, cx + half - arm, cx + half, cy + half, color);
    obs_vline(c, cx + half, cy + half - arm, cy + half, color);
}

void obs_card(obs_canvas_t *c, int x, int y, int w, int h, uint16_t fill, uint16_t border, uint16_t accent)
{
    if (y + h <= c->oy || y >= c->oy + c->h || w < 8 || h < 8) return;
    const int ch = 4;   // top-right chamfer size
    // Fill interior (skip chamfered top-right triangle)
    for (int r = 1; r < h - 1; r++) {
        const int py = y + r;
        if (py < c->oy || py >= c->oy + c->h) continue;
        const int trim = (r < ch) ? (ch - r) : 0;
        obs_hline(c, x + 1, x + w - 2 - trim, py, fill);
    }
    // Chamfered outline
    obs_hline(c, x, x + w - 1 - ch, y, border);
    obs_line(c, x + w - 1 - ch, y, x + w - 1, y + ch, border);
    obs_vline(c, x + w - 1, y + ch, y + h - 1, border);
    obs_hline(c, x, x + w - 1, y + h - 1, border);
    obs_vline(c, x, y, y + h - 1, border);
    // Optional top-left accent bar
    if (accent) {
        const int aw = min_i(32, w - ch - 4);
        if (aw > 0) obs_fill(c, x, y, aw, 2, accent);
    }
}

void obs_aperture(obs_canvas_t *c, int x, int y, int w, int h, uint16_t border, uint16_t corner)
{
    if (y + h <= c->oy || y >= c->oy + c->h || w < 16 || h < 16) return;
    const int ch = 5;
    const int x1 = x + w - 1, y1 = y + h - 1;
    // Octagonal outline
    obs_hline(c, x + ch, x1 - ch, y, border);
    obs_line(c, x1 - ch, y, x1, y + ch, border);
    obs_vline(c, x1, y + ch, y1 - ch, border);
    obs_line(c, x1, y1 - ch, x1 - ch, y1, border);
    obs_hline(c, x + ch, x1 - ch, y1, border);
    obs_line(c, x + ch, y1, x, y1 - ch, border);
    obs_vline(c, x, y + ch, y1 - ch, border);
    obs_line(c, x, y + ch, x + ch, y, border);
    // Bright chamfer corner accents + center datum ticks
    const int arm = 9;
    obs_vline(c, x, y + ch, y + ch + arm, corner);
    obs_line(c, x, y + ch, x + ch, y, corner);
    obs_hline(c, x + ch, x + ch + arm, y, corner);

    obs_hline(c, x1 - ch - arm, x1 - ch, y, corner);
    obs_line(c, x1 - ch, y, x1, y + ch, corner);
    obs_vline(c, x1, y + ch, y + ch + arm, corner);

    obs_vline(c, x, y1 - ch - arm, y1 - ch, corner);
    obs_line(c, x, y1 - ch, x + ch, y1, corner);
    obs_hline(c, x + ch, x + ch + arm, y1, corner);

    obs_hline(c, x1 - ch - arm, x1 - ch, y1, corner);
    obs_line(c, x1 - ch, y1, x1, y1 - ch, corner);
    obs_vline(c, x1, y1 - ch - arm, y1 - ch, corner);

    const int cx = x + w / 2;
    obs_fill(c, cx - 6, y, 12, 2, corner);
    obs_fill(c, cx - 6, y1 - 1, 12, 2, corner);
}

void obs_pill(obs_canvas_t *c, int x, int y, int w, int h, const char *label, obs_badge_tone_t tone)
{
    if (y + h <= c->oy || y >= c->oy + c->h || w < 16 || h < 10) return;
    uint16_t fill, stroke, fg;
    bool solid_dot = true;
    switch (tone) {
    case OBS_BADGE_LIVE:
        fill = OBS_TRACK_DARK; stroke = OBS_GREEN; fg = OBS_GREEN; break;
    case OBS_BADGE_WARN:
        fill = OBS_SEL_GLOW; stroke = OBS_YELLOW; fg = OBS_YELLOW; break;
    case OBS_BADGE_PINK:
        fill = OBS_PINK_DARK; stroke = OBS_PINK; fg = OBS_PINK; break;
    case OBS_BADGE_FAULT:
        fill = OBS_RED_DARK; stroke = OBS_RED; fg = OBS_RED; break;
    default:
        fill = OBS_PANEL_DARK; stroke = OBS_BORDER; fg = OBS_SLATE; solid_dot = false; break;
    }
    const int ch = 3;
    const int x1 = x + w - 1, y1 = y + h - 1;
    // Fill inside top-left and top-right chamfers
    for (int r = 1; r < h - 1; r++) {
        const int py = y + r;
        if (py < c->oy || py >= c->oy + c->h) continue;
        const int trim = (r < ch) ? (ch - r) : 0;
        obs_hline(c, x + 1 + trim, x1 - 1 - trim, py, fill);
    }
    // Chamfered pill border
    obs_hline(c, x + ch, x1 - ch, y, stroke);
    obs_line(c, x1 - ch, y, x1, y + ch, stroke);
    obs_vline(c, x1, y + ch, y1, stroke);
    obs_hline(c, x, x1, y1, stroke);
    obs_vline(c, x, y + ch, y1, stroke);
    obs_line(c, x, y + ch, x + ch, y, stroke);
    // Indicator dot + centered micro label
    const int dy = y + (h - 3) / 2;
    if (solid_dot) obs_fill(c, x + 5, dy, 3, 3, fg);
    else obs_rect(c, x + 5, dy, 3, 3, fg);
    const int tx = x + 11 + ((w - 13) - (int)strlen(label) * 6) / 2;
    obs_micro(c, max_i(x + 11, tx), y + (h - 7) / 2, label, fg, OBS_ALIGN_LEFT);
}

void obs_seg_bar(obs_canvas_t *c, int x, int y, int w, int h, int segs, int pct, uint16_t color)
{
    if (segs <= 0 || y + h <= c->oy || y >= c->oy + c->h) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    const int active = (pct * segs + 50) / 100;
    const int gap = 2;
    const int step = (w + gap) / segs;
    const int sw = max_i(2, step - gap);
    for (int i = 0; i < segs; i++) {
        obs_fill(c, x + i * step, y, sw, h, i < active ? color : OBS_TRACK_DARK);
    }
}

void obs_sigil(obs_canvas_t *c, int x, int y, obs_sigil_t s)
{
    if (y + 12 < c->oy || y - 2 >= c->oy + c->h) return;
    switch (s) {
    case OBS_SIGIL_PRISM:
        obs_hexagon(c, x + 5, y + 5, 5, OBS_GREEN);
        obs_vline(c, x + 5, y + 1, y + 9, OBS_DIM_GREEN);
        obs_diamond(c, x + 5, y + 5, 2, OBS_PAPER);
        obs_pixel(c, x + 5, y + 5, OBS_YELLOW);
        break;
    case OBS_SIGIL_WAVE:
        obs_hline(c, x, x + 2, y + 7, OBS_GREEN);
        obs_line(c, x + 2, y + 7, x + 4, y + 2, OBS_GREEN);
        obs_line(c, x + 4, y + 2, x + 6, y + 8, OBS_GREEN);
        obs_line(c, x + 6, y + 8, x + 8, y + 5, OBS_GREEN);
        obs_hline(c, x + 8, x + 10, y + 5, OBS_GREEN);
        break;
    case OBS_SIGIL_BARS:
        obs_fill(c, x + 1, y + 5, 2, 5, OBS_DIM_GREEN);
        obs_fill(c, x + 4, y + 1, 2, 9, OBS_YELLOW);
        obs_fill(c, x + 7, y + 4, 2, 6, OBS_GREEN);
        break;
    case OBS_SIGIL_RETICLE:
        obs_circle(c, x + 5, y + 5, 4, OBS_PINK);
        obs_vline(c, x + 5, y, y + 10, OBS_DIM_GREEN);
        obs_hline(c, x, x + 10, y + 5, OBS_DIM_GREEN);
        obs_fill(c, x + 4, y + 4, 3, 3, OBS_YELLOW);
        break;
    case OBS_SIGIL_GEAR:
        obs_hexagon(c, x + 5, y + 5, 5, OBS_SLATE);
        obs_fill(c, x + 4, y + 4, 3, 3, OBS_YELLOW);
        break;
    case OBS_SIGIL_CORE:
        obs_hexagon(c, x + 5, y + 5, 5, OBS_GREEN);
        obs_diamond(c, x + 5, y + 5, 2, OBS_PAPER);
        obs_pixel(c, x + 5, y + 5, OBS_YELLOW);
        break;
    }
}

void obs_periscope_mark(obs_canvas_t *c, int cx, int cy, int r)
{
    if (cy + r + 2 < c->oy || cy - r - 2 >= c->oy + c->h) return;
    // Outer Field Green hexagonal aperture
    obs_hexagon(c, cx, cy, r, OBS_GREEN);
    // Subtle inner concentric reticle + orthogonal sightlines (no pink)
    obs_circle(c, cx, cy, r * 65 / 100, OBS_DIM_GREEN);
    obs_hline(c, cx - r - 2, cx - r / 2, cy, OBS_DIM_GREEN);
    obs_hline(c, cx + r / 2, cx + r + 2, cy, OBS_DIM_GREEN);
    obs_vline(c, cx, cy - r - 2, cy - r / 2, OBS_DIM_GREEN);
    obs_vline(c, cx, cy + r / 2, cy + r + 2, OBS_DIM_GREEN);
    // Crisp Paper Phosphor optical prism diamond
    obs_diamond(c, cx, cy, r * 42 / 100, OBS_PAPER);
    // Calibration Yellow focal dot
    obs_fill_circle(c, cx, cy, max_i(2, r / 7), OBS_YELLOW);
}

static inline uint8_t clean_ch(unsigned char raw)
{
    return (raw >= 0x20 && raw <= 0x7E) ? raw : '.';
}

int obs_text_width(const char *s, obs_font_id_t id)
{
    if (!s) return 0;
    const obs_font_t *f = obs_font_get(id);
    int w = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        const uint8_t ch = clean_ch(*p);
        w += f->glyphs[ch - f->first_char].x_advance;
    }
    return w;
}

int obs_text(obs_canvas_t *c, int x, int y, const char *s, obs_font_id_t id,
             uint16_t color, int max_w, obs_align_t align)
{
    if (!s || !*s) return 0;
    const obs_font_t *f = obs_font_get(id);
    char buf[68];
    size_t len = strlen(s);
    if (len >= sizeof(buf) - 1) len = sizeof(buf) - 1;
    memcpy(buf, s, len);
    buf[len] = 0;

    int w = obs_text_width(buf, id);
    if (max_w > 0 && w > max_w) {
        const int dots = obs_text_width("...", id);
        if (max_w <= dots) return 0;
        while (len > 0 && obs_text_width(buf, id) + dots > max_w) {
            buf[--len] = 0;
        }
        memcpy(buf + len, "...", 4);
        w = obs_text_width(buf, id);
    }

    int cx = align == OBS_ALIGN_RIGHT ? x - w : align == OBS_ALIGN_CENTER ? x - w / 2 : x;
    if (y - 4 >= c->oy + c->h || y + (int)f->line_height + 4 <= c->oy) return w;

    const uint16_t be = DISPLAY_BE(color);
    for (const unsigned char *p = (const unsigned char *)buf; *p; p++) {
        const uint8_t ch = clean_ch(*p);
        const obs_glyph_t *g = &f->glyphs[ch - f->first_char];
        if (g->width && g->height) {
            const int gx = cx + g->x_offset;
            const int gy = y + g->y_offset;
            const int stride = (g->width + 7) / 8;
            const int r0 = max_i(0, c->oy - gy);
            const int r1 = min_i((int)g->height, c->oy + c->h - gy);
            for (int r = r0; r < r1; r++) {
                const uint8_t *row_ptr = f->bitmap + g->offset + r * stride;
                const int ly = gy + r - c->oy;
                uint16_t *dst = c->buf_be + ly * c->w;
                for (int col = 0; col < g->width; col++) {
                    if (row_ptr[col >> 3] & (0x80u >> (col & 7))) {
                        const int lx = gx + col - c->ox;
                        if ((unsigned)lx < (unsigned)c->w) dst[lx] = be;
                    }
                }
            }
        }
        cx += g->x_advance;
    }
    return w;
}

int obs_micro(obs_canvas_t *c, int x, int y, const char *s, uint16_t color, obs_align_t align)
{
    if (!s || !*s) return 0;
    const int n = (int)strlen(s);
    const int w = n * 6;
    int cx = align == OBS_ALIGN_RIGHT ? x - w : align == OBS_ALIGN_CENTER ? x - w / 2 : x;
    if (y >= c->oy + c->h || y + FONT_H <= c->oy) return w;
    const uint16_t be = DISPLAY_BE(color);
    const int r0 = max_i(0, c->oy - y);
    const int r1 = min_i(FONT_H, c->oy + c->h - y);
    for (int i = 0; i < n; i++) {
        const char ch = s[i];
        const int gx = cx + i * 6;
        if (gx + FONT_W <= c->ox) continue;
        if (gx >= c->ox + c->w) break;
        for (int r = r0; r < r1; r++) {
            uint16_t *dst = c->buf_be + (y + r - c->oy) * c->w;
            for (int col = 0; col < FONT_W; col++) {
                if (font5x7_pixel(ch, col, r)) {
                    const int lx = gx + col - c->ox;
                    if ((unsigned)lx < (unsigned)c->w) dst[lx] = be;
                }
            }
        }
    }
    return w;
}

// Perceptual Observatory Phosphor color ramp (0..255):
//   0: Void Ink (#0B090D)
//  36: Deep Teal-Emerald (#132A24)
//  96: Dim Observatory Green (#4E7B3E)
// 148: Field Green (#A8DF65)
// 196: Calibration Yellow (#F5D658)
// 232: Signal Pink (#F05D9D)
// 255: Paper Phosphor (#F4ECD9)
uint16_t obs_thermal_color(int t)
{
    static const struct { uint8_t pos, r, g, b; } stops[] = {
        {   0, 0x0B, 0x09, 0x0D },
        {  36, 0x13, 0x2A, 0x24 },
        {  96, 0x4E, 0x7B, 0x3E },
        { 148, 0xA8, 0xDF, 0x65 },
        { 196, 0xF5, 0xD6, 0x58 },
        { 232, 0xF0, 0x5D, 0x9D },
        { 255, 0xF4, 0xEC, 0xD9 },
    };
    if (t <= 0) return OBS_VOID_INK;
    if (t >= 255) return OBS_PAPER;
    for (size_t i = 0; i + 1 < sizeof(stops) / sizeof(stops[0]); i++) {
        if (t <= stops[i + 1].pos) {
            const int d = stops[i + 1].pos - stops[i].pos;
            const int f = t - stops[i].pos;
            const int r = stops[i].r + (stops[i + 1].r - stops[i].r) * f / d;
            const int g = stops[i].g + (stops[i + 1].g - stops[i].g) * f / d;
            const int b = stops[i].b + (stops[i + 1].b - stops[i].b) * f / d;
            return RGB565(r, g, b);
        }
    }
    return OBS_PAPER;
}
