#include "ui.h"

#include <string.h>

#include "display.h"
#include "obs_gfx.h"
#include "obs_theme.h"

// Portrait (240 x 320, the 2.8" panels):
//   header    0..29  (30 px)
//   spectrum 30..117 (88 px)
//   axis    118..131 (14 px)
//   wf      132..263 (132 px, hardware vertical scroll)
//   deck    264..319 (56 px: two rows of four tactile buttons)
static const ui_layout_t PORTRAIT = {
    .plot_w = 240,
    .header = { 0, 0, 240, 30 },
    .spec   = { 0, 30, 240, 88 },
    .axis   = { 0, 118, 240, 14 },
    .wf     = { 0, 132, 240, 132 },
    .deck   = { 0, 264, 240, 56 },
    .btn = {
        [UI_LEFT]  = {   0, 292, 60, 28 },
        [UI_MINUS] = {  60, 292, 60, 28 },
        [UI_PLUS]  = { 120, 292, 60, 28 },
        [UI_RIGHT] = { 180, 292, 60, 28 },
        [UI_OPT1]  = {   0, 264, 60, 28 },
        [UI_OPT2]  = {  60, 264, 60, 28 },
        [UI_OPT3]  = { 120, 264, 60, 28 },
        [UI_MENU]  = { 180, 264, 60, 28 },
    },
};

// Landscape (320 x 240):
//   plot_w  256 on left: header 0..27 (28), spec 28..107 (80), axis 108..121 (14), wf 122..239 (118)
//   deck    x 256..319 (64 px wide): < >, - +, three options, MENU
static const ui_layout_t LANDSCAPE = {
    .plot_w = 256,
    .header = { 0, 0, 256, 28 },
    .spec   = { 0, 28, 256, 80 },
    .axis   = { 0, 108, 256, 14 },
    .wf     = { 0, 122, 256, 118 },
    .deck   = { 256, 0, 64, 240 },
    .btn = {
        [UI_LEFT]  = { 256,   0, 32, 40 },
        [UI_RIGHT] = { 288,   0, 32, 40 },
        [UI_MINUS] = { 256,  40, 32, 40 },
        [UI_PLUS]  = { 288,  40, 32, 40 },
        [UI_OPT1]  = { 256,  80, 64, 40 },
        [UI_OPT2]  = { 256, 120, 64, 40 },
        [UI_OPT3]  = { 256, 160, 64, 40 },
        [UI_MENU]  = { 256, 200, 64, 40 },
    },
};

// Tall portrait (320 x 480, the 3.5" ST7796; no landscape on Lite):
//   header    0..33  (34 px)
//   spectrum 34..213 (180 px)
//   axis    214..229 (16 px)
//   wf      230..403 (174 px, hardware vertical scroll)
//   deck    404..479 (76 px: two rows of four 80 x 38 buttons)
static const ui_layout_t TALL = {
    .plot_w = 320,
    .header = { 0, 0, 320, 34 },
    .spec   = { 0, 34, 320, 180 },
    .axis   = { 0, 214, 320, 16 },
    .wf     = { 0, 230, 320, 174 },
    .deck   = { 0, 404, 320, 76 },
    .btn = {
        [UI_LEFT]  = {   0, 442, 80, 38 },
        [UI_MINUS] = {  80, 442, 80, 38 },
        [UI_PLUS]  = { 160, 442, 80, 38 },
        [UI_RIGHT] = { 240, 442, 80, 38 },
        [UI_OPT1]  = {   0, 404, 80, 38 },
        [UI_OPT2]  = {  80, 404, 80, 38 },
        [UI_OPT3]  = { 160, 404, 80, 38 },
        [UI_MENU]  = { 240, 404, 80, 38 },
    },
};

const ui_layout_t *ui(void)
{
    if (display_landscape()) return &LANDSCAPE;
    return PANEL_W >= 320 ? &TALL : &PORTRAIT;
}

static bool in_rect(const ui_rect_t *r, int x, int y)
{
    return x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

int ui_button_at(int x, int y)
{
    const ui_layout_t *l = ui();
    for (int i = 0; i < UI_NBTN; i++) {
        if (in_rect(&l->btn[i], x, y)) return i;
    }
    return -1;
}

bool ui_in_plot(int x, int y)
{
    const ui_layout_t *l = ui();
    return x < l->plot_w && y >= l->spec.y && y < l->wf.y + l->wf.h;
}

static void draw_header_cb(obs_canvas_t *c, void *vctx)
{
    const ui_header_t *h = (const ui_header_t *)vctx;
    const ui_layout_t *l = ui();
    const int w = l->header.w, hh = l->header.h;

    obs_fill(c, 0, 0, w, hh, OBS_PANEL_DARK);
    // Clean hairline structural bottom rail
    obs_hline(c, 0, w - 1, hh - 1, OBS_BORDER);
    const uint16_t ac = h->accent_color ? h->accent_color : OBS_GREEN;
    obs_hline(c, 0, 10, hh - 1, ac);
    obs_hline(c, w - 11, w - 1, hh - 1, ac);

    // Mode sigil (top-left)
    obs_sigil(c, 6, 3, h->sigil);

    // Right diamond-rectangle status tag
    int pill_w = 0;
    if (h->badge && h->badge[0]) {
        const int bw = (int)strlen(h->badge) * 6 + 18;
        pill_w = bw < 44 ? 44 : bw;
        obs_pill(c, w - 4 - pill_w, 2, pill_w, 13, h->badge, h->badge_tone);
    }

    // Primary readout in Chakra Petch Head (12 px)
    const int avail = w - 20 - (pill_w ? pill_w + 8 : 6);
    const int pw = obs_text(c, 20, 4, h->primary, OBS_FONT_HEAD,
                            h->primary_color ? h->primary_color : OBS_YELLOW, avail, OBS_ALIGN_LEFT);

    // Optional compact meta next to primary if room permits
    if (h->meta && h->meta[0]) {
        const int mx = 20 + pw + 6;
        const int mw = (int)strlen(h->meta) * 6;
        if (mx + mw <= w - 8 - pill_w) {
            obs_micro(c, mx, 6, h->meta, OBS_SLATE, OBS_ALIGN_LEFT);
        }
    }

    // Second telemetry row (1x crisp micro)
    const int y2 = hh - 10;
    int lx = 6;
    if (h->sub_left_dot) {
        obs_fill(c, lx, y2 + 2, 3, 3, OBS_PINK);
        lx += 6;
    }
    if (h->sub_left && h->sub_left[0]) {
        obs_micro(c, lx, y2, h->sub_left, h->sub_left_color ? h->sub_left_color : OBS_PAPER, OBS_ALIGN_LEFT);
    }
    if (h->sub_right && h->sub_right[0]) {
        obs_micro(c, w - 5, y2, h->sub_right, h->sub_right_color ? h->sub_right_color : OBS_SLATE, OBS_ALIGN_RIGHT);
    }
}

void ui_draw_header(const ui_header_t *hdr)
{
    const ui_rect_t *r = &ui()->header;
    obs_render(r->x, r->y, r->w, r->h, draw_header_cb, (void *)hdr);
}

typedef struct {
    const char *left, *center, *right;
    bool highlight_center;
} axis_ctx_t;

static void draw_axis_cb(obs_canvas_t *c, void *vctx)
{
    const axis_ctx_t *a = (const axis_ctx_t *)vctx;
    const ui_rect_t *r = &ui()->axis;
    const int x0 = r->x, y0 = r->y, w = r->w, h = r->h;

    obs_fill(c, x0, y0, w, h, OBS_PANEL_DARK);
    obs_hline(c, x0, x0 + w - 1, y0, OBS_BORDER);
    obs_hline(c, x0, x0 + w - 1, y0 + h - 1, OBS_BORDER);

    // Calibrated tick marks at 0%, 25%, 50%, 75%, 100% (2 px tall so labels have clean 2 px clearance)
    for (int i = 0; i <= 4; i++) {
        const int tx = x0 + (i == 4 ? w - 1 : i * w / 4);
        const bool mid = (i == 2);
        obs_vline(c, tx, y0, y0 + 1, mid ? OBS_YELLOW : OBS_DIM_GREEN);
        obs_vline(c, tx, y0 + h - 2, y0 + h - 1, mid ? OBS_YELLOW : OBS_DIM_GREEN);
    }

    const int ty = y0 + 4;
    if (a->left && a->left[0]) {
        obs_micro(c, x0 + 4, ty, a->left, OBS_SLATE, OBS_ALIGN_LEFT);
    }
    if (a->center && a->center[0]) {
        obs_micro(c, x0 + w / 2, ty, a->center, a->highlight_center ? OBS_YELLOW : OBS_PAPER, OBS_ALIGN_CENTER);
    }
    if (a->right && a->right[0]) {
        obs_micro(c, x0 + w - 4, ty, a->right, OBS_SLATE, OBS_ALIGN_RIGHT);
    }
}

void ui_draw_axis(const char *left, const char *center, const char *right, bool highlight_center)
{
    const ui_rect_t *r = &ui()->axis;
    axis_ctx_t ctx = { left, center, right, highlight_center };
    obs_render(r->x, r->y, r->w, r->h, draw_axis_cb, &ctx);
}

typedef struct {
    const ui_btn_t *btns;
    unsigned lit;
} deck_ctx_t;

static void draw_deck_cb(obs_canvas_t *c, void *vctx)
{
    const deck_ctx_t *d = (const deck_ctx_t *)vctx;
    const ui_layout_t *l = ui();
    const bool land = display_landscape();

    obs_fill(c, l->deck.x, l->deck.y, l->deck.w, l->deck.h, OBS_VOID_INK);
    if (land) {
        obs_vline(c, l->deck.x, l->deck.y, l->deck.y + l->deck.h - 1, OBS_DIM_GREEN);
    } else {
        obs_hline(c, l->deck.x, l->deck.x + l->deck.w - 1, l->deck.y, OBS_DIM_GREEN);
    }

    for (int i = 0; i < UI_NBTN; i++) {
        const ui_rect_t *r = &l->btn[i];
        const char *tag = d->btns[i].tag;
        const char *val = d->btns[i].val;
        const bool on = val && val[0];
        const bool nav = i <= UI_RIGHT;
        const bool is_menu = i == UI_MENU;
        const bool active = ((d->lit >> i) & 1u) != 0;

        // Inset button card inside its touch cell for crisp gutters
        const int bx = r->x + (land && (i == UI_LEFT || i == UI_MINUS || i >= UI_OPT1) ? 3 : 2);
        const int by = r->y + (!land && i >= UI_OPT1 ? 3 : 2);
        const int bw = r->w - (bx - r->x) - 1;
        const int bh = r->h - (by - r->y) - 1;

        if (!on) {
            obs_card(c, bx, by, bw, bh, OBS_VOID_INK, OBS_TRACK_DARK, 0);
            continue;
        }

        const uint16_t fill = active ? OBS_SEL_GLOW : OBS_PANEL_DARK;
        const uint16_t border = active ? OBS_GREEN
                              : is_menu ? OBS_DIM_GREEN
                              : OBS_BORDER;
        const uint16_t corner = active ? OBS_GREEN
                              : is_menu ? OBS_GREEN : 0;

        obs_card(c, bx, by, bw, bh, fill, border, corner);

        // Active diamond indicator on lit toggle buttons
        if (active) {
            obs_diamond_fill(c, bx + 7, by + 7, 2, OBS_GREEN);
        }

        const uint16_t fg = active ? OBS_YELLOW : (is_menu ? OBS_GREEN : OBS_PAPER);

        if (nav) {
            // Crisp Chakra Petch Title/Head navigation glyph (<, -, +, >)
            const obs_font_id_t fid = (bw >= 34 && bh >= 24) ? OBS_FONT_TITLE : OBS_FONT_HEAD;
            const int fh = (fid == OBS_FONT_TITLE) ? 11 : 9;
            obs_text(c, bx + bw / 2, by + (bh - fh) / 2, val, fid, fg, bw - 4, OBS_ALIGN_CENTER);
        } else if (tag && tag[0]) {
            // Two-line key / value control card (both portrait and landscape!)
            const int top_y = by + (bh >= 34 ? 6 : 4);
            const int bot_y = by + (bh >= 34 ? 19 : 13);
            obs_micro(c, bx + bw / 2, top_y, tag, active ? OBS_YELLOW : OBS_SLATE, OBS_ALIGN_CENTER);
            const int hw = obs_text_width(val, OBS_FONT_HEAD);
            const obs_font_id_t fid = (hw <= bw - 6 && bh >= 32) ? OBS_FONT_HEAD : OBS_FONT_MONO;
            obs_text(c, bx + bw / 2, bot_y, val, fid, fg, bw - 6, OBS_ALIGN_CENTER);
        } else {
            // Single centered label (e.g. HOLD, BACK, MENU, TONE, PKCLR)
            const int hw = obs_text_width(val, OBS_FONT_HEAD);
            if (hw <= bw - 8) {
                obs_text(c, bx + bw / 2, by + (bh - 9) / 2, val, OBS_FONT_HEAD, fg, bw - 6, OBS_ALIGN_CENTER);
            } else {
                const int mw = obs_text_width(val, OBS_FONT_MONO);
                if (mw <= bw - 6) {
                    obs_text(c, bx + bw / 2, by + (bh - 8) / 2, val, OBS_FONT_MONO, fg, bw - 4, OBS_ALIGN_CENTER);
                } else {
                    obs_micro(c, bx + bw / 2, by + (bh - 7) / 2, val, fg, OBS_ALIGN_CENTER);
                }
            }
        }
    }
}

void ui_draw_buttons(const ui_btn_t btns[UI_NBTN], unsigned lit)
{
    const ui_rect_t *r = &ui()->deck;
    deck_ctx_t ctx = { btns, lit };
    obs_render(r->x, r->y, r->w, r->h, draw_deck_cb, &ctx);
}
