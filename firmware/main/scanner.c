#include "scanner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_pins.h"
#include "chip.h"
#include "capture.h"
#include "display.h"
#include "dsp.h"
#include "orient.h"
#include "presets.h"
#include "tune.h"
#include "find.h"
#include "menu.h"
#include "obs_gfx.h"
#include "obs_theme.h"
#include "settings.h"
#include "touch.h"
#include "ui.h"

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "font5x7.h"
#include "signals.h"
#include "survey.h"
#include "sigview.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "scan";

// ---- Layout: portrait or landscape (ui.c) ----
#define COLS        (ui()->plot_w)         // trace columns
#define SPEC_Y      (ui()->spec.y)
#define SPEC_H      (ui()->spec.h)
#define WF_Y        (ui()->wf.y)           // scrolling
#define WF_H        (ui()->wf.h)
#define LONG_PRESS_US 1000000              // BOOT held this long turns the screen
#define HDR_PERIOD_US 100000               // 10 Hz numeric telemetry header refresh

// Spectrum scale: floor - 10 dB at the bottom, 60 dB span.
#define SPEC_BOTTOM_DB10  (-100)
#define SPEC_DB10_PER_PX  (600.0 / SPEC_H)
// Waterfall colour: floor + 1.5 dB .. floor + 43.5 dB over the Abyssal Plasma ramp.
// Keeping floor + 1.5 dB at index 0 keeps the noise floor pitch-black on the ST7789
// so real Wi-Fi/BLE/narrowband energy pops with maximum contrast.
#define WF_LO_DB10        15
#define WF_SPAN_DB10      420

// ---- Live mode tables ----
static const chip_rate_t RATES[] = CHIP_RATES;              // fastest first (chip.h)
#define N_RATES ((int)(sizeof RATES / sizeof RATES[0]))
#define RATE_MSPS(i) (RATES[i].msps)
static const uint8_t STEPS[] = { 1, 5, 20 };
static const uint8_t AVGS[] = { 4, 8, 16, 24 };

// ---- Panorama (P3) ----
typedef chip_band_t band_t;
static const band_t BANDS[] = CHIP_BANDS;
// Where the chip receives at all (chip.h). Columns outside are drawn as
// "no data" and no LO is spent on them.
static const chip_range_t RX_OK[] = CHIP_RX_OK;
static const uint8_t PAN_AVGS[] = { 1, 2, 4, 8 };
#define PAN_DIV        CHIP_SCAN_DIV
#define PAN_FS_KHZ     CHIP_SCAN_FS_KHZ
#define PAN_STEP_KHZ   CHIP_SCAN_STEP_KHZ   // LO spacing
#define PAN_USE_KHZ    CHIP_SCAN_USE_KHZ    // usable |offset| from the LO
#define PAN_GUARD_KHZ  250      // the DC blocker's notch around the LO

typedef enum { MODE_LIVE, MODE_PAN, MODE_FIND, MODE_MENU, MODE_SIGNALS } scan_mode_t;
#define FIND_PRESS_US 600000     // hold on the spectrum or waterfall this long to open Find
#define DRAG_PX       24         // a press that moves this far sideways is a drag

typedef struct {
    scan_mode_t mode;
    scan_mode_t find_from;        // where BACK in Find returns to
    uint32_t mhz;
    int rate, step, avg;          // live: indices into the tables above
    int band, pavg;               // pan: indices
    bool hold;                    // pan: peak hold trace
    int32_t vlo, vhi;             // pan: the view inside the band, kHz (zoom)
    bool paused;
} scan_state_t;

static scan_state_t st = { .mode = MODE_LIVE, .mhz = 2437, .rate = CHIP_RATE_DEFAULT, .step = 1, .avg = 1, .band = 0, .pavg = 2 };

// Heap, not statics (bank-1 limit): set up in scanner_run.
static int16_t *s_db;                       // spectrum, DSP_N (dsp_work_db)
static int16_t *s_col;                      // per-column value, dB*10, COLS
static int16_t *s_hold;                     // peak hold, dB*10, COLS
static bool *s_valid;                       // column has data this frame, COLS
static int16_t s_floor = 0;                 // smoothed floor, dB*10
static bool s_floor_init;
static uint16_t *s_pal;                     // waterfall palette, 256 big-endian RGB565 (heap)
static uint16_t *s_line;                    // one waterfall row, big-endian (DMA-safe copy is made)
static int16_t *s_sort;                     // pan: scratch for the floor median
static uint32_t s_retunes;                  // retunes since boot (each may emit, D-6)
// Live channel stepping: the preset group and item last tuned from the Tune
// screen (-1: none). st.step == STEP_CH steps through that group with < >.
#define STEP_CH (-1)
static int s_chan_g = -1, s_chan_i = -1;
static bool s_keep_chan;                    // set around a channel step's retune
static bool s_tuning;                       // the Tune screen is up (mode MENU)
static scan_mode_t s_tune_from;             // the mode Tune was opened from
static scan_mode_t s_tune_find_from;        // ... and, from Find, where Find's BACK goes

static uint8_t s_pal_theme = 0xff;          // theme id currently baked into s_pal
static int64_t s_hdr_drawn;                 // last header refresh, us (0 = force redraw)

static volatile int s_req_rate = -1, s_req_avg = -1;   // console requests (live)
static volatile int s_req_band = -1, s_req_pavg = -1;  // console requests (pan)
static volatile int32_t s_req_find;                    // console request (find), kHz
static volatile int s_req_tap = -1;                    // console tap, y * 1000 + x (bench)

static volatile int s_req_drag;                        // console drag, pixels (bench)

bool scanner_drag(int dx)
{
    if (!dx || dx < -COLS || dx > COLS) return false;
    s_req_drag = dx;
    return true;
}

static volatile int s_req_goto = -1;                   // console request (mode), SCANNER_GO_*
static volatile bool s_touch_log;                      // console: log each press (bench)

bool scanner_goto(int where)
{
    if (where < 0 || where > SCANNER_GO_SIGNALS) return false;
    s_req_goto = where;
    return true;
}

bool scanner_tap(int x, int y)
{
    if (x < 0 || x >= DISPLAY_W || y < 0 || y >= DISPLAY_H) return false;
    s_req_tap = y * 1000 + x;
    return true;
}

static void make_palette(void)
{
    for (int i = 0; i < 256; i++) {
        s_pal[i] = DISPLAY_BE(obs_thermal_color(i));
    }
    s_pal_theme = obs_theme_id();
}

static bool rx_ok_khz(int32_t khz)
{
    for (size_t i = 0; i < sizeof RX_OK / sizeof RX_OK[0]; i++) {
        if (khz >= RX_OK[i].lo * 1000 && khz <= RX_OK[i].hi * 1000) return true;
    }
    return false;
}

static void live_bins_to_columns(void)
{
    for (int c = 0; c < COLS; c++) {
        int b0 = c * DSP_N / COLS, b1 = (c + 1) * DSP_N / COLS;
        int16_t m = s_db[b0];
        for (int b = b0 + 1; b < b1; b++) if (s_db[b] > m) m = s_db[b];
        s_col[c] = m;
        s_valid[c] = true;
    }
}

// ---- Row renderers ----
// P5 label chips along the top of the plot: 5x7 text on a dark plate.
#define CHIP_MAX   6
#define CHIP_Y     3
#define CHIP_H     (FONT_H + 2)
typedef struct {
    int16_t x0, w;        // plate columns
    uint16_t ink_be;      // text colour
    char text[6];
} chip_t;

typedef struct {
    int pk_col;
    int pk_y;      // row of active peak diamond (-1 = hidden)
    int step_db10; // dB*10 per pixel row
    int nchip;
    chip_t chip[CHIP_MAX];
} spec_ctx_t;

// Single core: the idle task (task watchdog, 5 s) runs only when this loop
// blocks. Console and radio tasks sit above us and preempt anyway. A one-tick
// delay costs up to 10 ms (5 on average), so take one only every 100 ms
// rather than every few frames (bench: that was 6-8 % of frame time).
#define IDLE_EVERY_US 100000
static void idle_yield(void)
{
    static int64_t last;
    const int64_t now = esp_timer_get_time();
    if (now - last < IDLE_EVERY_US) return;
    vTaskDelay(1);
    last = esp_timer_get_time();
}

// Per column, the first spectrum row of each band, worked out once a frame
// (spec_prepare) so the row renderer does one compare per pixel: rows >= ye
// are trace edge, >= yf trace fill, hold pink in [hs, hf). ye < 0: no data.
typedef struct { int16_t ye, yf, hs, hf; } col_rows_t;
static col_rows_t *s_crow;          // COLS
static int16_t *s_rowL, *s_rowC;    // per row: level and crest-top thresholds, dB*10

// First row y in [0, sh) whose threshold t[y] <= v (t never rises with y), sh if none.
static int first_row_at_or_below(const int16_t *t, int sh, int v)
{
    int lo = 0, hi = sh;
    while (lo < hi) {
        const int mid = (lo + hi) >> 1;
        if (t[mid] <= v) hi = mid;
        else lo = mid + 1;
    }
    return lo;
}

static void spec_prepare(int step_db10)
{
    const int sh = SPEC_H, cols = COLS;
    for (int y = 0; y < sh; y++) {
        // dB*10 over the floor at this row's bottom edge, and the crest top
        // (the row above's bottom edge plus one row: a 2 px phosphor crest)
        const int level = SPEC_BOTTOM_DB10 + (sh - 1 - y) * 600 / sh;
        const int next  = SPEC_BOTTOM_DB10 + (sh - y) * 600 / sh;
        s_rowL[y] = (int16_t)level;
        s_rowC[y] = (int16_t)(next + step_db10);
    }
    const bool hold = st.hold;
    const int fl = s_floor;
    for (int c = 0; c < cols; c++) {
        col_rows_t *r = &s_crow[c];
        if (!s_valid[c]) { r->ye = -1; continue; }
        const int v = s_col[c] - fl;
        r->ye = (int16_t)first_row_at_or_below(s_rowL, sh, v);
        r->yf = (int16_t)first_row_at_or_below(s_rowC, sh, v);
        if (hold) {
            const int h = s_hold[c] - fl;
            r->hs = (int16_t)first_row_at_or_below(s_rowL, sh, h);
            r->hf = (int16_t)first_row_at_or_below(s_rowC, sh, h);
        } else {
            r->hs = r->hf = (int16_t)sh;
        }
    }
}

static void spec_row(int y, uint16_t *row, void *vctx)
{
    const spec_ctx_t *sc = (const spec_ctx_t *)vctx;
    const int cols = COLS, sh = SPEC_H;
    const bool live = st.mode == MODE_LIVE;
    const uint16_t fill = live ? OBS_BE_SPEC_FILL : OBS_BE_SPEC_FILL_PAN;
    const uint16_t edge = live ? OBS_BE_GREEN : OBS_BE_YELLOW;
    const uint16_t corner = live ? OBS_BE_GREEN : OBS_BE_YELLOW;

    const int level = s_rowL[y];
    const int next = y > 0 ? s_rowL[y - 1] : SPEC_BOTTOM_DB10 + 600;
    const bool grid = (level / 100) != (next / 100);
    const bool zero_line = (level <= 0 && next > 0);
    const bool vdot = ((y & 3) == 0);
    const bool top_or_bot = (y == 0 || y == sh - 1);
    const bool corner_y = (y < 6 || y >= sh - 6);
    const int q1 = cols / 4, q2 = cols / 2, q3 = (cols * 3) / 4;

    const uint16_t bg_be = OBS_BE_VOID_INK;
    const uint16_t panel_be = OBS_BE_PANEL_DARK;
    const uint16_t border_be = OBS_BE_BORDER;
    const uint16_t track_be = OBS_BE_TRACK_DARK;
    const uint16_t dim_be = OBS_BE_DIM_GREEN;
    const uint16_t pink_be = OBS_BE_PINK;
    const uint16_t paper_be = OBS_BE_PAPER;

    // 1. background: graticule pattern for this row
    // (quarter-column dots only where the row pattern leaves background)
    const int q[3] = { q1, q2, q3 };
    if (zero_line) {
        for (int c = 0; c < cols; c++) row[c] = ((c & 3) < 2) ? dim_be : bg_be;
        if (vdot) for (int i = 0; i < 3; i++) if ((q[i] & 3) >= 2) row[q[i]] = track_be;
    } else if (grid) {
        for (int c = 0; c < cols; c++) row[c] = ((c & 3) == 0) ? track_be : bg_be;
        if (vdot) for (int i = 0; i < 3; i++) if ((q[i] & 3) != 0) row[q[i]] = track_be;
    } else {
        for (int c = 0; c < cols; c++) row[c] = bg_be;
        if (vdot) for (int i = 0; i < 3; i++) row[q[i]] = track_be;
    }
    // left-edge 10 dB ticks and the live centre (LO) datum ticks
    if (grid || zero_line) for (int c = 0; c < 3 && c < cols; c++) row[c] = dim_be;
    if (live && (y < 4 || y >= sh - 4)) row[q2] = dim_be;

    // 2. trace, hold and no-data columns
    const col_rows_t *cr = s_crow;
    for (int c = 0; c < cols; c++) {
        const col_rows_t r = cr[c];
        if (r.ye < 0) { row[c] = ((c + y) & 3) ? panel_be : border_be; continue; }
        if (y >= r.ye) row[c] = y >= r.yf ? fill : edge;
        if (y >= r.hs && y < r.hf) row[c] = pink_be;
    }

    // 3. Observatory corner L-brackets (6 px arms), on columns with data
    if (top_or_bot) {
        for (int c = 0; c < 6 && c < cols; c++) if (cr[c].ye >= 0) row[c] = corner;
        for (int c = cols - 6; c < cols; c++) if (c >= 0 && cr[c].ye >= 0) row[c] = corner;
    } else if (corner_y) {
        if (cr[0].ye >= 0) row[0] = corner;
        if (cr[cols - 1].ye >= 0) row[cols - 1] = corner;
    }

    // Label chips
    if (y >= CHIP_Y && y < CHIP_Y + CHIP_H) {
        const int gy = y - CHIP_Y - 1;   // glyph row, -1 / FONT_H = plate margin
        for (int i = 0; i < sc->nchip; i++) {
            const chip_t *ch = &sc->chip[i];
            for (int c = ch->x0; c < ch->x0 + ch->w && c < cols; c++) {
                if (c < 0) continue;
                const int gx = c - ch->x0 - 1, k = gx / (FONT_W + 1), cx = gx % (FONT_W + 1);
                bool ink = false;
                if (gy >= 0 && gy < FONT_H && gx >= 0 && cx < FONT_W && ch->text[k] && k < (int)sizeof ch->text)
                    ink = font5x7_pixel(ch->text[k], cx, gy);
                row[c] = ink ? ch->ink_be : panel_be;
            }
        }
    }

    // Active peak diamond reticle (above the strongest column)
    if (sc->pk_y >= 0) {
        const int dy = abs(y - sc->pk_y);
        if (dy <= 2) {
            const int span = 2 - dy;
            for (int dx = -span; dx <= span; dx++) {
                const int cx = sc->pk_col + dx;
                if (cx > 0 && cx < cols - 1) {
                    row[cx] = (dy == 0 && dx == 0) ? paper_be : pink_be;
                }
            }
        }
    }
}

static void push_waterfall_line(void)
{
    if (s_pal_theme != obs_theme_id()) make_palette();
    const uint16_t nodata_be = OBS_BE_PANEL_DARK;
    uint16_t *line = s_line;
    for (int c = 0; c < COLS; c++) {
        if (!s_valid[c]) {
            line[c] = nodata_be;
            continue;
        }
        int idx = (s_col[c] - s_floor - WF_LO_DB10) * 256 / WF_SPAN_DB10;
        line[c] = s_pal[idx < 0 ? 0 : (idx > 255 ? 255 : idx)];
    }
    display_scroll_push(line);
}

static void clear_traces(void)
{
    display_fill(0, WF_Y, COLS, WF_H, OBS_VOID_INK);
    display_scroll_area(WF_Y, WF_H, COLS);
    for (int c = 0; c < COLS; c++) s_hold[c] = INT16_MIN;
    s_floor_init = false;
}

// ---- Text ----
static void fmt_mhz10(char *b, size_t n, int32_t mhz10)
{
    // tuning is clamped to CHIP_TUNE_MIN/MAX_MHZ, so this always fits
    snprintf(b, n, "%d.%d", (int)(mhz10 / 10) % 100000, (int)(mhz10 % 10 < 0 ? -(mhz10 % 10) : mhz10 % 10));
}

// ---- Panorama view (zoom) ----
#define PAN_MIN_SPAN_KHZ 20000      // deepest zoom: about one capture's width

static int32_t band_lo_khz(void) { return BANDS[st.band].lo * 1000; }
static int32_t band_hi_khz(void) { return BANDS[st.band].hi * 1000; }

static void view_reset(void)
{
    st.vlo = band_lo_khz();
    st.vhi = band_hi_khz();
}

// Zoom ladder: the whole band, then these spans (those under 80% of the band).
static const int32_t ZOOM_SPANS_KHZ[] = { 400000, 200000, 100000, 50000, PAN_MIN_SPAN_KHZ };
#define N_ZOOM ((int)(sizeof ZOOM_SPANS_KHZ / sizeof ZOOM_SPANS_KHZ[0]))

// Sets the view to `span` around `centre` (whole MHz), kept inside the band.
static void view_set(int32_t centre, int32_t span)
{
    const int32_t blo = band_lo_khz(), bhi = band_hi_khz();
    if (span >= bhi - blo) {
        view_reset();
        return;
    }
    if (span < PAN_MIN_SPAN_KHZ) span = PAN_MIN_SPAN_KHZ;
    centre = (centre + 500) / 1000 * 1000;
    int32_t lo = centre - span / 2;
    if (lo < blo) lo = blo;
    if (lo + span > bhi) lo = bhi - span;
    st.vlo = lo;
    st.vhi = lo + span;
}

static bool view_valid(void)
{
    return st.vhi > st.vlo && st.vlo >= band_lo_khz() && st.vhi <= band_hi_khz();
}

static int view_zoom(void)          // 1, 2, 4, ... (band span / view span, rounded)
{
    const int32_t span = st.vhi - st.vlo;
    return span > 0 ? (int)((band_hi_khz() - band_lo_khz() + span / 2) / span) : 1;
}

static void draw_axis(void)
{
    char l[16], m[16], r[16];
    if (st.mode == MODE_LIVE) {
        const int32_t half10 = RATE_MSPS(st.rate) * 5;   // rate/2 in 0.1 MHz
        fmt_mhz10(l, sizeof l, st.mhz * 10 - half10);
        fmt_mhz10(m, sizeof m, st.mhz * 10);
        fmt_mhz10(r, sizeof r, st.mhz * 10 + half10);
    } else {
        fmt_mhz10(l, sizeof l, st.vlo / 100);
        fmt_mhz10(m, sizeof m, (st.vlo + st.vhi) / 200);
        fmt_mhz10(r, sizeof r, st.vhi / 100);
    }
    ui_draw_axis(l, m, r, st.mode == MODE_LIVE);
}

// Nav group: < > move (live: retune by the step; pan: half a view), - +
// zoom (live: sample rate; pan: the zoom ladder). Options per mode, MENU.
static void draw_buttons(void)
{
    char o1[10], o2[10];
    const char *t1, *t2 = "AVG";
    if (st.mode == MODE_LIVE) {
        t1 = "STEP";
        if (st.step == STEP_CH) snprintf(o1, sizeof o1, "CH");
        else snprintf(o1, sizeof o1, "%uM", STEPS[st.step]);
        snprintf(o2, sizeof o2, "%u", AVGS[st.avg]);
    } else {
        t1 = "BAND";
        snprintf(o1, sizeof o1, "%s", BANDS[st.band].name);
        snprintf(o2, sizeof o2, "%u", PAN_AVGS[st.pavg]);
    }
    const ui_btn_t btns[UI_NBTN] = {
        [UI_LEFT]  = { NULL, "<" },
        [UI_MINUS] = { NULL, "-" },
        [UI_PLUS]  = { NULL, "+" },
        [UI_RIGHT] = { NULL, ">" },
        [UI_OPT1]  = { t1,   o1 },
        [UI_OPT2]  = { t2,   o2 },
        [UI_OPT3]  = { NULL, "HOLD" },
        [UI_MENU]  = { NULL, "MENU" },
    };
    ui_draw_buttons(btns, st.hold ? 1u << UI_OPT3 : 0);
}

static void draw_status_header(const char *pkf, int pkdb, int fps10)
{
    char pri[32], meta[24], sub_l[40], sub_r[24];
    ui_header_t h = { 0 };
    if (st.mode == MODE_LIVE) {
        h.sigil = OBS_SIGIL_WAVE;
        snprintf(pri, sizeof pri, "%lu MHZ", (unsigned long)st.mhz);
        const preset_group_t *pg = presets_group(s_chan_g);
        if (pg && s_chan_i >= 0 && s_chan_i < pg->n)
            snprintf(meta, sizeof meta, "%s %s %uM", pg->tag, pg->item[s_chan_i].label, RATE_MSPS(st.rate));
        else
            snprintf(meta, sizeof meta, "%uM A%u", RATE_MSPS(st.rate), AVGS[st.avg]);
        h.primary_color = OBS_YELLOW;
        h.accent_color = st.paused ? OBS_RED : OBS_GREEN;
        // The badge doubles as the TUNE button: the whole header opens Tune.
        h.badge = st.paused ? "PAUSE" : "TUNE >";
        h.badge_tone = st.paused ? OBS_BADGE_FAULT : OBS_BADGE_WARN;
        snprintf(sub_r, sizeof sub_r, "%d.%d FPS", fps10 / 10, fps10 % 10);
    } else {
        h.sigil = OBS_SIGIL_BARS;
        snprintf(pri, sizeof pri, "%ld-%ld", (long)(st.vlo / 1000), (long)((st.vhi + 999) / 1000));
        snprintf(meta, sizeof meta, "%s A%u", BANDS[st.band].name, PAN_AVGS[st.pavg]);
        h.primary_color = OBS_YELLOW;
        h.accent_color = st.paused ? OBS_RED : OBS_YELLOW;
        h.badge = st.paused ? "PAUSE" : "TUNE >";   // the whole header opens Tune (a view)
        h.badge_tone = st.paused ? OBS_BADGE_FAULT : OBS_BADGE_WARN;
        snprintf(sub_r, sizeof sub_r, "%d.%d SW/S", fps10 / 10, fps10 % 10);
    }
    if (st.paused) {
        snprintf(sub_l, sizeof sub_l, "PAUSED // PRESS BOOT");
        h.sub_left_color = OBS_RED;
        h.sub_left_dot = false;
    } else if (pkf) {
        snprintf(sub_l, sizeof sub_l, "PK %s %+dDB", pkf, pkdb);
        h.sub_left_color = pkdb >= 10 ? OBS_PINK : OBS_PAPER;
        h.sub_left_dot = true;
    } else {
        snprintf(sub_l, sizeof sub_l, "SCANNING...");
        h.sub_left_color = OBS_SLATE;
        h.sub_left_dot = false;
    }
    h.primary = pri;
    h.meta = meta;
    h.sub_left = sub_l;
    h.sub_right = sub_r;
    h.sub_right_color = OBS_SLATE;
    ui_draw_header(&h);
    s_hdr_drawn = esp_timer_get_time();
}

static void redraw_chrome(void)
{
    s_hdr_drawn = 0;
    draw_status_header(NULL, 0, 0);
    draw_axis();
    draw_buttons();
}

static esp_err_t tune(uint32_t mhz)
{
    esp_err_t err = capture_tune(mhz);
    if (err == ESP_OK) s_retunes++;
    return err;
}

static void retune(uint32_t mhz)
{
    if (mhz < CHIP_TUNE_MIN_MHZ) mhz = CHIP_TUNE_MIN_MHZ;
    if (mhz > CHIP_TUNE_MAX_MHZ) mhz = CHIP_TUNE_MAX_MHZ;
    st.mhz = mhz;
    if (!s_keep_chan) {
        s_chan_g = s_chan_i = -1;   // tuned by hand: no longer on a preset
        if (st.step == STEP_CH) st.step = 0;
    }
    esp_err_t err = tune(mhz);
    ESP_LOGI(TAG, "tune %lu MHz: %s", (unsigned long)mhz, esp_err_to_name(err));
    s_hdr_drawn = 0;
    draw_axis();
}

// Panorama runs at one forced gain (spec 9.1) so every LO is measured alike:
// with the AGC a nearby transmitter pulls the gain down across the sweep. Bench
// 2026-12-24, laptop AP on channel 165 at 1-2 m: +38 to +43 dB over "off" at
// forced 55 against +7 to +12 dB with the AGC; samples clip from about 50 up
// on that AP, and below about 45 the floor is ADC noise. Live and Find keep
// the AGC. -1 = AGC in the panorama too (console pangain).
static int s_pan_gain = 55;

static void mode_gain(void)
{
    // the survey (Signals, and between Panorama sweeps) shares the forced gain
    capture_set_gain(st.mode == MODE_PAN || st.mode == MODE_SIGNALS ? s_pan_gain : -1);
}

void scanner_set_pan_gain(int index)
{
    s_pan_gain = index < 0 ? -1 : index;
    if (st.mode == MODE_PAN || st.mode == MODE_SIGNALS) mode_gain();
}

static void enter_live(uint32_t mhz)
{
    st.mode = MODE_LIVE;
    mode_gain();
    settings_set(SET_LAST_MODE, 0);
    clear_traces();
    redraw_chrome();
    retune(mhz);
}

static void build_plan(void);

// Opens the panorama on the current view (the whole band if there is none yet).
static void enter_pan(void)
{
    st.mode = MODE_PAN;
    mode_gain();
    settings_set(SET_LAST_MODE, 1);
    settings_set(SET_LAST_BAND, (uint8_t)st.band);
    if (!view_valid()) view_reset();
    build_plan();
    for (int c = 0; c < COLS; c++) s_hold[c] = INT16_MIN;
    clear_traces();
    redraw_chrome();
    ESP_LOGI(TAG, "panorama %s view %ld-%ld kHz (x%d), avg %u", BANDS[st.band].name, (long)st.vlo, (long)st.vhi,
             view_zoom(), PAN_AVGS[st.pavg]);
}

// One step along the zoom ladder around centre (kHz): dir +1 in, -1 out.
static void pan_zoom(int dir, int32_t centre)
{
    const int32_t span = st.vhi - st.vlo, band = band_hi_khz() - band_lo_khz();
    int32_t next = span;
    if (dir > 0) {
        for (int i = 0; i < N_ZOOM; i++) {
            if (ZOOM_SPANS_KHZ[i] < span && ZOOM_SPANS_KHZ[i] * 5 < band * 4) { next = ZOOM_SPANS_KHZ[i]; break; }
        }
        if (next == span) return;                                   // deepest already
    } else {
        next = band;
        for (int i = N_ZOOM - 1; i >= 0; i--) {
            if (ZOOM_SPANS_KHZ[i] > span && ZOOM_SPANS_KHZ[i] * 5 < band * 4) { next = ZOOM_SPANS_KHZ[i]; break; }
        }
        if (span >= band) return;                                   // whole band already
    }
    view_set(centre, next);
    enter_pan();
}

static void enter_find(int32_t khz)
{
    if (st.mode != MODE_FIND) st.find_from = st.mode;
    st.mode = MODE_FIND;
    mode_gain();
    find_enter(khz);
}

static int32_t find_default_khz(void)
{
    const int32_t k = find_target_khz();
    return k ? k : 2437000;
}

static void enter_menu(menu_screen_t screen)
{
    if (st.mode == MODE_FIND) find_exit();
    st.mode = MODE_MENU;
    s_tuning = false;
    mode_gain();
    st.paused = false;
    menu_show(screen, find_default_khz());
}

// The Tune screen runs in menu mode: no capture while it is up. From
// Panorama it picks a view (range mode), otherwise one frequency.
static void enter_signals(void)
{
    if (st.mode == MODE_FIND) find_exit();
    st.mode = MODE_SIGNALS;
    s_tuning = false;
    st.paused = false;
    mode_gain();
    sigview_show();
}

static void enter_tune(void)
{
    s_tune_from = st.mode;
    s_tune_find_from = st.find_from;
    if (st.mode == MODE_FIND) find_exit();
    const bool pan = st.mode == MODE_PAN;
    st.mode = MODE_MENU;
    s_tuning = true;
    st.paused = false;
    if (pan) tune_show_range((uint32_t)(st.vlo / 1000), (uint32_t)((st.vhi + 999) / 1000));
    else if (s_tune_from == MODE_FIND) tune_show((uint32_t)((find_target_khz() + 500) / 1000));
    else tune_show(st.mhz);
}

// Back into Find from Tune, keeping where Find's own BACK goes.
static void find_resume(int32_t khz)
{
    st.mode = MODE_FIND;
    st.find_from = s_tune_find_from;
    mode_gain();
    find_enter(khz);
}

// Panorama on lo..hi kHz: the narrowest band that holds it, else the widest
// band holding its centre (the view is then clipped to that band).
static void pan_view(int32_t lo, int32_t hi)
{
    const int nb = (int)(sizeof BANDS / sizeof BANDS[0]);
    const int32_t c = (lo + hi) / 2;
    int best = -1;   // narrowest band that holds the whole span
    for (int i = 0; i < nb; i++) {
        const int32_t w = BANDS[i].hi - BANDS[i].lo;
        if (lo >= BANDS[i].lo * 1000 && hi <= BANDS[i].hi * 1000 && (best < 0 || w < BANDS[best].hi - BANDS[best].lo))
            best = i;
    }
    for (int j = 0; best < 0 && j < nb; j++) {   // else the widest band holding its centre
        if (c < BANDS[j].lo * 1000 || c > BANDS[j].hi * 1000) continue;
        int widest = j;
        for (int k = j + 1; k < nb; k++) {
            if (c >= BANDS[k].lo * 1000 && c <= BANDS[k].hi * 1000 &&
                BANDS[k].hi - BANDS[k].lo > BANDS[widest].hi - BANDS[widest].lo) widest = k;
        }
        best = widest;
    }
    if (best < 0) best = st.band;
    st.band = best;
    view_set(c, hi - lo);
    enter_pan();
}

static void leave_find(void)
{
    find_exit();
    if (st.find_from == MODE_MENU) {
        enter_menu(MENU_HOME);
    } else if (st.find_from == MODE_SIGNALS) {
        enter_signals();
    } else if (st.find_from == MODE_PAN) {
        enter_pan();
    } else {
        const int32_t khz = find_target_khz();
        enter_live((uint32_t)((khz + 500) / 1000));
    }
}

bool scanner_find(int32_t khz)
{
    if (khz < CHIP_TUNE_MIN_MHZ * 1000 || khz > CHIP_TUNE_MAX_MHZ * 1000) return false;
    s_req_find = khz;
    return true;
}

bool scanner_set(int rate_idx, int avg_idx)
{
    if (rate_idx < 0 || rate_idx >= N_RATES || avg_idx < 0 || avg_idx >= (int)sizeof AVGS) return false;
    s_req_avg = avg_idx;
    s_req_rate = rate_idx;
    return true;
}

bool scanner_pan(int band_idx, int avg_idx)
{
    if (band_idx < 0 || band_idx >= (int)(sizeof BANDS / sizeof BANDS[0]) || avg_idx < 0 ||
        avg_idx >= (int)sizeof PAN_AVGS) return false;
    s_req_pavg = avg_idx;
    s_req_band = band_idx;
    return true;
}

bool scanner_hold_reset(void)
{
    for (int c = 0; c < COLS; c++) s_hold[c] = INT16_MIN;
    return true;
}

// Frequency (kHz) under screen column x in the live or panorama view.
static int32_t x_to_khz(int x)
{
    if (st.mode == MODE_PAN) {
        return st.vlo + (int32_t)((int64_t)(2 * x + 1) * (st.vhi - st.vlo) / (2 * COLS));
    }
    return (int32_t)st.mhz * 1000 + (int32_t)((int64_t)(2 * x + 1 - COLS) * RATE_MSPS(st.rate) * 1000 / (2 * COLS));
}

static int peak_column(bool skip_centre);
static touch_cal_t *s_cal;

void scanner_touch_log(bool on)
{
    s_touch_log = on;
    if (on && s_cal) {
        ESP_LOGI(TAG, "touch cal sx=%.5f*x%+.5f*y%+.1f sy=%.5f*x%+.5f*y%+.1f",
                 s_cal->a, s_cal->b, s_cal->c, s_cal->d, s_cal->e, s_cal->f);
    }
}

static void on_menu_tap(int x, int y)
{
    if (s_tuning) {
        const tune_action_t a = tune_tap(x, y);
        if (a == TUNE_NONE) return;
        s_tuning = false;
        if (a == TUNE_BACK) {
            if (s_tune_from == MODE_PAN) enter_pan();
            else if (s_tune_from == MODE_FIND) find_resume(find_target_khz());
            else enter_live(st.mhz);
            return;
        }
        uint32_t mhz;
        int g, i;
        if (s_tune_from == MODE_PAN) {
            uint32_t hi;
            tune_result_range(&mhz, &hi, &g);
            if (hi == mhz) pan_view((int32_t)mhz * 1000 - (st.vhi - st.vlo) / 2, (int32_t)mhz * 1000 + (st.vhi - st.vlo) / 2);
            else pan_view((int32_t)mhz * 1000, (int32_t)hi * 1000);
            return;
        }
        tune_result(&mhz, &g, &i);
        if (s_tune_from == MODE_FIND) {
            const preset_group_t *pg = presets_group(g);
            char lab[14] = "";
            if (pg && i >= 0 && i < pg->n) snprintf(lab, sizeof lab, "%s %s", pg->tag, pg->item[i].label);
            find_resume((int32_t)mhz * 1000);
            find_set_label(lab);
            return;
        }
        enter_live(mhz);
        if (g >= 0) {
            s_chan_g = g;
            s_chan_i = i;
            st.step = STEP_CH;
            s_hdr_drawn = 0;
            draw_buttons();
        }
        return;
    }
    switch (menu_tap(x, y)) {
    case MENU_GO_LIVE: enter_live(st.mhz); break;
    case MENU_GO_PAN: enter_pan(); break;
    case MENU_GO_FIND: enter_find(find_default_khz()); break;
    case MENU_GO_SIGNALS: enter_signals(); break;
    case MENU_DO_ORIENT:
        orient_set_landscape(!orient_landscape());
        menu_show(MENU_SETTINGS, find_default_khz());
        break;
    case MENU_DO_FLIP:
        orient_toggle_flip();
        menu_show(MENU_SETTINGS, find_default_khz());
        break;
    case MENU_DO_CALIBRATE:
        if (s_cal && touch_cal_run(s_cal) == ESP_OK) {
            ESP_LOGI(TAG, "touch calibration saved: %s", esp_err_to_name(touch_cal_save(s_cal)));
        }
        menu_show(MENU_SETTINGS, find_default_khz());
        break;
    case MENU_NONE: break;
    }
}

static void on_tap(int x, int y)
{
    if (st.mode == MODE_MENU) {
        on_menu_tap(x, y);
        return;
    }
    if (st.mode == MODE_SIGNALS) {
        int32_t khz = 0;
        const sigview_tap_t r = sigview_tap(x, y, &khz);
        if (r == SIGVIEW_BACK) enter_menu(MENU_HOME);
        else if (r == SIGVIEW_FIND && rx_ok_khz(khz)) enter_find(khz);
        return;
    }
    if (st.mode == MODE_FIND) {
        const find_tap_t r = find_tap(x, y);
        if (r == FIND_BACK) leave_find();
        else if (r == FIND_MENU) enter_menu(MENU_HOME);
        else if (r == FIND_TUNE) enter_tune();
        return;
    }
    const ui_rect_t *hd = &ui()->header;
    if ((st.mode == MODE_LIVE || st.mode == MODE_PAN) && x >= hd->x && x < hd->x + hd->w && y >= hd->y && y < hd->y + hd->h) {
        enter_tune();
        return;
    }
    const int b = ui_button_at(x, y);
    if (b >= 0) {
        const bool live = st.mode == MODE_LIVE;
        const int32_t span = st.vhi - st.vlo, centre = (st.vlo + st.vhi) / 2;
        switch (b) {
        case UI_MENU: enter_menu(MENU_HOME); return;
        case UI_LEFT:
        case UI_RIGHT: {
            const int dir = b == UI_LEFT ? -1 : 1;
            const preset_group_t *pg = presets_group(s_chan_g);
            if (live && st.step == STEP_CH && pg && pg->n) {
                s_chan_i = (s_chan_i + dir + pg->n) % pg->n;   // wraps round the group
                s_keep_chan = true;
                retune(pg->item[s_chan_i].mhz);
                s_keep_chan = false;
            } else if (live) {
                retune((uint32_t)((int32_t)st.mhz + dir * STEPS[st.step < 0 ? 0 : st.step]));
            } else if (span < band_hi_khz() - band_lo_khz()) {
                view_set(centre + dir * span / 2, span);
                enter_pan();
                return;
            }
            break;
        }
        case UI_MINUS:
        case UI_PLUS: {
            const int dir = b == UI_PLUS ? 1 : -1;   // + zooms in
            if (live) {
                const int r = st.rate + dir;          // the rate table runs fastest -> slowest
                if (r >= 0 && r < N_RATES) {
                    st.rate = r;
                    s_hdr_drawn = 0;
                    draw_axis();
                }
            } else {
                pan_zoom(dir, centre);
                return;
            }
            break;
        }
        case UI_OPT1:
            if (live) {
                // CH (only while on a preset) -> 1M -> 5M -> 20M -> CH ...
                st.step = st.step + 1;
                if (st.step >= (int)sizeof STEPS) st.step = s_chan_g >= 0 ? STEP_CH : 0;
                s_hdr_drawn = 0;
            } else {
                st.band = (st.band + 1) % (int)(sizeof BANDS / sizeof BANDS[0]);
                view_reset();
                enter_pan();
                return;
            }
            break;
        case UI_OPT2:
            if (live) st.avg = (st.avg + 1) % (int)sizeof AVGS;
            else st.pavg = (st.pavg + 1) % (int)sizeof PAN_AVGS;
            s_hdr_drawn = 0;
            break;
        case UI_OPT3:
            st.hold = !st.hold;
            for (int c = 0; c < COLS; c++) s_hold[c] = INT16_MIN;
            break;
        }
        draw_buttons();
    } else if (ui_in_plot(x, y)) {
        if (st.mode == MODE_LIVE) {
            // centre on the tapped frequency (nearest MHz)
            const int32_t off10 = (x - COLS / 2) * RATE_MSPS(st.rate) * 10 / COLS;
            const int32_t mhz = (int32_t)st.mhz + (off10 >= 0 ? (off10 + 5) / 10 : (off10 - 5) / 10);
            if (mhz != (int32_t)st.mhz) retune((uint32_t)mhz);
        } else {
            // zoom in around the tap; at the deepest zoom, open it in live mode
            const int32_t khz = x_to_khz(x);
            if (st.vhi - st.vlo > PAN_MIN_SPAN_KHZ) pan_zoom(+1, khz);
            else if (rx_ok_khz(khz)) enter_live((uint32_t)((khz + 500) / 1000));
        }
    }
}

// A sideways drag on the traces by dx pixels: moves the view so the spectrum
// follows the finger (pan: the panorama view, live: the tuned frequency).
static void on_drag(int dx)
{
    if (st.mode == MODE_PAN) {
        const int32_t span = st.vhi - st.vlo;
        if (span >= band_hi_khz() - band_lo_khz()) return;   // whole band: nothing to move
        view_set((st.vlo + st.vhi) / 2 - (int32_t)((int64_t)dx * span / COLS), span);
        enter_pan();
    } else if (st.mode == MODE_LIVE) {
        const int32_t mhz = (int32_t)st.mhz - dx * RATE_MSPS(st.rate) / COLS;
        if (mhz != (int32_t)st.mhz) retune((uint32_t)mhz);
    }
}

// ---- Panorama sweep ----
typedef struct {
    int64_t tune, cap, dsp, stitch;
    int steps, fails, switches, busy;
} pan_times_t;

static inline int32_t ceil_div(int32_t a, int32_t b)   // b > 0
{
    return a >= 0 ? (a + b - 1) / b : -((-a) / b);
}

// Sweep plan. LOs sit every PAN_STEP_KHZ from half a step below the band to
// half a step above it, so every column falls inside the usable window of at
// least two LOs. Each LO has spurs at fixed offsets (bench, WORKLOG
// 2026-12-24: integer-boundary spurs of a 40 MHz and a 48 MHz reference, and
// a comb near DC at some 5 GHz LOs). So each column keeps a slow floor per
// candidate LO and takes its value from the candidate with the lowest floor.
// A spur raises the floor of one LO only; a real signal raises them all.
#define PAN_MAX_LO   112
#define PAN_CAND     3
#define PAN_LEAK     2      // floor tracker rises 0.2 dB per sweep at most
#define PAN_HYST     20     // switch candidate only for a 2 dB better score

typedef struct {
    uint8_t lo[PAN_CAND];         // LO index, 0xff = none
    uint8_t n, sel;               // candidates, chosen one
    uint16_t k0[PAN_CAND], k1[PAN_CAND];   // FFT bins [k0, k1) of the column
    int16_t pen[PAN_CAND];        // distance-from-centre penalty, dB*10
    int16_t fl[PAN_CAND];         // leaky-minimum floor, dB*10 (INT16_MAX = none yet)
    int16_t val[PAN_CAND];        // last value, dB*10
} pan_col_t;

static pan_col_t *s_plan;                   // COLS columns (PSRAM)
static int32_t *s_plan_lo;                  // PAN_MAX_LO LO frequencies, kHz
static int16_t *s_plan_c0, *s_plan_c1;      // per LO: first and last column it serves
static uint8_t *s_plan_idle;                // per LO: highest per-capture minimum AGC gain index (idle gain)
static int s_plan_n;
// FFT size per band (P3 speed-up): a column is 0.4-2.9 MHz wide, so the
// 39 kHz bins of a 512-point FFT were mostly wasted work. The plan picks the
// smallest FFT that still gives 4 or more bins per column.
static int s_pan_log2n = 9;
static int s_pan_blocks_mul = 1;            // blocks per averaging step, so each step keeps 256 samples
static int s_pan_force_log2n;               // bench override from the console (0 = automatic)

void scanner_pan_fft(int log2n)
{
    s_pan_force_log2n = log2n;
}

static void build_plan(void)
{
    const band_t *b = &BANDS[st.band];
    const int32_t f0 = st.vlo, f1 = st.vhi, span = f1 - f0;
    int32_t los[PAN_MAX_LO];
    int n = 0;
    for (int32_t lo = f0 - PAN_STEP_KHZ / 2; lo <= f1 + PAN_STEP_KHZ / 2 && n < PAN_MAX_LO; lo += PAN_STEP_KHZ) {
        los[n++] = lo;
    }
    s_pan_log2n = 5;
    const int32_t colw = span / COLS;
    while (s_pan_log2n < 9 && (PAN_FS_KHZ >> s_pan_log2n) * 4 > colw) s_pan_log2n++;
    if (s_pan_force_log2n) s_pan_log2n = s_pan_force_log2n;
    s_pan_blocks_mul = (1 << s_pan_log2n) >= 256 ? 1 : 256 >> s_pan_log2n;
    const int N = 1 << s_pan_log2n;
    bool used[PAN_MAX_LO] = { 0 };
    for (int c = 0; c < COLS; c++) {
        pan_col_t *p = &s_plan[c];
        memset(p, 0, sizeof *p);
        p->n = 0;
        const int32_t e0 = f0 + (int32_t)((int64_t)c * span / COLS);
        const int32_t e1 = f0 + (int32_t)((int64_t)(c + 1) * span / COLS);
        const int32_t fc = (e0 + e1) / 2;
        if (!rx_ok_khz(fc)) continue;
        int32_t dist[PAN_CAND];
        for (int i = 0; i < n; i++) {
            // Usable part of the column for this LO: inside the flat window,
            // and on one side of the DC guard (the bigger side if it straddles
            // it). Wide columns (5 GHz, 2.6 MHz) needn't fit one LO entirely.
            int32_t d0 = e0 - los[i], d1 = e1 - los[i];
            if (d0 < -PAN_USE_KHZ) d0 = -PAN_USE_KHZ;
            if (d1 > PAN_USE_KHZ) d1 = PAN_USE_KHZ;
            if (d1 > -PAN_GUARD_KHZ && d0 < PAN_GUARD_KHZ) {
                if (-PAN_GUARD_KHZ - d0 >= d1 - PAN_GUARD_KHZ) d1 = -PAN_GUARD_KHZ;
                else d0 = PAN_GUARD_KHZ;
            }
            if (2 * (d1 - d0) < e1 - e0) continue;                         // less than half the column
            const int32_t d = abs(fc - los[i]);
            int j = p->n;
            if (j == PAN_CAND) {                                           // keep the closest three
                j = 0;
                for (int q = 1; q < PAN_CAND; q++) if (dist[q] > dist[j]) j = q;
                if (dist[j] <= d) continue;
            } else {
                p->n++;
            }
            dist[j] = d;
            p->lo[j] = (uint8_t)i;
            // bins whose centres fall in [d0, d1): bin k sits at (k - N/2) * fs / N
            int k0 = N / 2 + ceil_div(d0 * N, PAN_FS_KHZ);
            int k1 = N / 2 + ceil_div(d1 * N, PAN_FS_KHZ);
            if (k0 < 0) k0 = 0;
            if (k1 > N) k1 = N;
            if (k1 <= k0) k1 = k0 + 1;
            p->k0[j] = (uint16_t)k0;
            p->k1[j] = (uint16_t)k1;
            p->pen[j] = (int16_t)(d / 500);                                // 0.2 dB per MHz off centre
            p->fl[j] = INT16_MAX;
        }
        p->sel = 0;
        for (int j = 1; j < p->n; j++) if (dist[j] < dist[p->sel]) p->sel = (uint8_t)j;
        for (int j = 0; j < p->n; j++) used[p->lo[j]] = true;
    }
    // drop LOs no column needs (outside the receivable ranges), renumber
    uint8_t remap[PAN_MAX_LO];
    s_plan_n = 0;
    for (int i = 0; i < n; i++) {
        remap[i] = 0xff;
        if (!used[i]) continue;
        remap[i] = (uint8_t)s_plan_n;
        s_plan_lo[s_plan_n] = los[i];
        s_plan_c0[s_plan_n] = COLS;
        s_plan_c1[s_plan_n] = -1;
        s_plan_idle[s_plan_n] = 0;
        s_plan_n++;
    }
    int single = 0;
    for (int c = 0; c < COLS; c++) {
        pan_col_t *p = &s_plan[c];
        if (p->n == 1) single++;
        for (int j = 0; j < p->n; j++) {
            const int i = p->lo[j] = remap[p->lo[j]];
            if (c < s_plan_c0[i]) s_plan_c0[i] = (int16_t)c;
            if (c > s_plan_c1[i]) s_plan_c1[i] = (int16_t)c;
        }
    }
    ESP_LOGI(TAG, "plan %s: %d LOs %ld..%ld MHz, %d columns with a single candidate, %d-point FFT x%d blocks",
             b->name, s_plan_n,
             (long)(s_plan_n ? s_plan_lo[0] / 1000 : 0), (long)(s_plan_n ? s_plan_lo[s_plan_n - 1] / 1000 : 0), single, N, s_pan_blocks_mul);
}

// One sweep across the band.
static void pan_sweep(pan_times_t *pt)
{
    const uint32_t count = dsp_samples_for_n(PAN_AVGS[st.pavg] * s_pan_blocks_mul, s_pan_log2n);
    for (int i = 0; i < s_plan_n; i++) {
        const int32_t lo = s_plan_lo[i];
        const uint32_t *words;
        cap_info_t info;
        const int64_t t0 = esp_timer_get_time();
        capture_lock();
        esp_err_t err = tune((uint32_t)(lo / 1000));
        const int64_t t1 = esp_timer_get_time();
        if (err == ESP_OK) err = capture_snapshot_fast(PAN_DIV, count, &words, &info);
        const int64_t t2 = esp_timer_get_time();
        const int blocks = err == ESP_OK ? dsp_spectrum_n(words, count, s_db, s_pan_log2n) : 0;
        capture_unlock();
        const int64_t t3 = esp_timer_get_time();
        pt->tune += t1 - t0; pt->cap += t2 - t1; pt->dsp += t3 - t2;
        pt->steps++;
        if (!blocks) {
            pt->fails++;
            continue;
        }
        // Floors only learn from captures at the LO's idle AGC gain: a capture
        // that caught a packet ran at lower gain, so its whole floor reads low
        // and would win the comparison for the wrong reason. The idle reference
        // is the highest per-capture minimum gain seen at this LO (some LOs
        // never hold one gain for a whole capture); when it rises, floors
        // learned at the lower gain are dropped.
        uint8_t gmn, gmx;
        dsp_last_gain(&gmn, &gmx);
        if (gmn > s_plan_idle[i]) {
            const bool reset = gmn > s_plan_idle[i] + 2;
            s_plan_idle[i] = gmn;
            if (reset) {
                for (int c = s_plan_c0[i]; c <= s_plan_c1[i]; c++) {
                    pan_col_t *p = &s_plan[c];
                    for (int j = 0; j < p->n; j++) if (p->lo[j] == i) p->fl[j] = INT16_MAX;
                }
            }
        }
        const bool idle = gmn + 2 >= s_plan_idle[i];
        if (!idle) pt->busy++;
        for (int c = s_plan_c0[i]; c <= s_plan_c1[i]; c++) {
            pan_col_t *p = &s_plan[c];
            for (int j = 0; j < p->n; j++) {
                if (p->lo[j] != i) continue;
                int16_t m = s_db[p->k0[j]];
                for (int k = p->k0[j] + 1; k < p->k1[j]; k++) if (s_db[k] > m) m = s_db[k];
                p->val[j] = m;
                if (!idle) continue;
                if (p->fl[j] == INT16_MAX || m < p->fl[j] + PAN_LEAK) p->fl[j] = m;
                else p->fl[j] += PAN_LEAK;
            }
        }
        pt->stitch += esp_timer_get_time() - t3;
        idle_yield();   // long bands must still let the idle task run
    }
    // choose a source per column
    for (int c = 0; c < COLS; c++) {
        pan_col_t *p = &s_plan[c];
        if (!p->n) {
            s_valid[c] = false;
            continue;
        }
        // compare the candidates whose floor is known (they had an idle-gain
        // capture); with none known, the nearest LO stays (the initial choice)
        int32_t score[PAN_CAND];
        int best = -1;
        for (int j = 0; j < p->n; j++) {
            score[j] = p->fl[j] == INT16_MAX ? INT32_MAX / 2 : p->fl[j] + p->pen[j];
            if (p->fl[j] != INT16_MAX && (best < 0 || score[j] < score[best])) best = j;
        }
        if (best < 0) best = p->sel;
        if (best != p->sel && score[best] + PAN_HYST < score[p->sel]) {
            p->sel = (uint8_t)best;
            pt->switches++;
        }
        s_col[c] = p->val[p->sel];
        s_valid[c] = true;
    }
}

static int cmp_i16(const void *a, const void *b)
{
    return *(const int16_t *)a - *(const int16_t *)b;
}

static int16_t columns_floor(void)
{
    int n = 0;
    for (int c = 0; c < COLS; c++) if (s_valid[c]) s_sort[n++] = s_col[c];
    if (!n) return s_floor;
    qsort(s_sort, n, sizeof s_sort[0], cmp_i16);
    return s_sort[n / 2];
}

static void update_floor(int16_t fl)
{
    if (!s_floor_init) {
        s_floor = fl;
        s_floor_init = true;
    } else {
        s_floor = (int16_t)(s_floor + (fl - s_floor) / 4);
    }
}

static int peak_column(bool skip_centre)
{
    int pk = -1;
    for (int c = 0; c < COLS; c++) {
        if (!s_valid[c]) continue;
        if (skip_centre && c >= COLS / 2 - 1 && c <= COLS / 2 + 1) continue;   // the DC column
        if (pk < 0 || s_col[c] > s_col[pk]) pk = c;
    }
    return pk < 0 ? 0 : pk;
}

static void draw_frame(int pk)
{
    push_waterfall_line();
    const int sh = SPEC_H;
    const int pk_v = s_col[pk] - s_floor;
    int pk_y = -1;
    if (pk_v >= 60) {   // show active Signal Pink peak diamond for peaks >= +6 dB
        int row = sh - 1 - (pk_v - SPEC_BOTTOM_DB10) * sh / 600;
        if (row < 6) row = 6;
        if (row > sh - 4) row = sh - 4;
        pk_y = row - 4;
        if (pk_y < 3) pk_y = 3;
    }
    spec_ctx_t ctx = { .pk_col = pk, .pk_y = pk_y, .step_db10 = 600 / sh };
    // chips for labelled signals in view, strongest first, never overlapping
    const sig_info_t *sl[12];
    const int ns = signals_list(sl, 12, (uint32_t)(esp_timer_get_time() / 1000), 3000);
    const int32_t vlo = st.mode == MODE_LIVE ? (int32_t)st.mhz * 1000 - RATE_MSPS(st.rate) * 500 : st.vlo;
    const int32_t vhi = st.mode == MODE_LIVE ? (int32_t)st.mhz * 1000 + RATE_MSPS(st.rate) * 500 : st.vhi;
    for (int i = 0; i < ns && ctx.nchip < CHIP_MAX; i++) {
        if (sl[i]->cls == SIG_UNKNOWN || sl[i]->centre_khz < vlo || sl[i]->centre_khz > vhi) continue;
        chip_t *ch = &ctx.chip[ctx.nchip];
        snprintf(ch->text, sizeof ch->text, "%s", signals_tag(sl[i]->cls));
        ch->w = (int16_t)(strlen(ch->text) * (FONT_W + 1) + 1);
        const int x = (int)((int64_t)(sl[i]->centre_khz - vlo) * COLS / (vhi - vlo));
        ch->x0 = (int16_t)(x - ch->w / 2);
        if (ch->x0 < 1) ch->x0 = 1;
        if (ch->x0 + ch->w > COLS - 1) ch->x0 = (int16_t)(COLS - 1 - ch->w);
        bool clash = false;
        for (int j = 0; j < ctx.nchip; j++) {
            if (ch->x0 < ctx.chip[j].x0 + ctx.chip[j].w + 2 && ctx.chip[j].x0 < ch->x0 + ch->w + 2) clash = true;
        }
        if (clash) continue;
        ch->ink_be = sl[i]->cls == SIG_INTERNAL ? DISPLAY_BE(OBS_SLATE)
                   : (sl[i]->cls == SIG_VIDEO_ANALOG || sl[i]->cls == SIG_VIDEO_DIGITAL) ? OBS_BE_PINK
                   : sl[i]->cls == SIG_MICROWAVE ? OBS_BE_YELLOW : OBS_BE_PAPER;
        ctx.nchip++;
    }
    spec_prepare(ctx.step_db10);
    display_render(0, SPEC_Y, COLS, sh, spec_row, &ctx);
}

void scanner_dump(void)
{
    // host bench: band edges, floor, then per-column current and peak-hold values (dB*10, 'x' = no data)
    printf("@PAN mode=%s lo=%ld hi=%ld lo_khz=%ld hi_khz=%ld zoom=%d cols=%d floor=%d retunes=%lu\n",
           st.mode == MODE_PAN ? "pan" : "live", (long)(st.vlo / 1000), (long)(st.vhi / 1000), (long)st.vlo,
           (long)st.vhi, view_zoom(), COLS, s_floor, (unsigned long)s_retunes);
    for (int pass = 0; pass < 2; pass++) {
        printf(pass ? "@HOLD" : "@COL");
        for (int c = 0; c < COLS; c++) {
            if (!s_valid[c]) printf(" x");
            else printf(" %d", pass ? s_hold[c] : s_col[c]);
        }
        printf("\n");
    }
    if (st.mode == MODE_PAN) {
        // per column: chosen LO (MHz) and the floor of each candidate as LO:floor
        printf("@SEL");
        for (int c = 0; c < COLS; c++) {
            const pan_col_t *p = &s_plan[c];
            if (!p->n) { printf(" x"); continue; }
            printf(" %ld", (long)(s_plan_lo[p->lo[p->sel]] / 1000));
            for (int j = 0; j < p->n; j++) printf("%c%ld:%d", j ? ',' : '/', (long)(s_plan_lo[p->lo[j]] / 1000), p->fl[j]);
        }
        printf("\n");
    }
    printf("@OK pandump\n");
}

void scanner_run(touch_cal_t *cal)
{
    s_cal = cal;
    if (dsp_init() != ESP_OK) ESP_LOGE(TAG, "dsp: no memory");
    s_line = heap_caps_calloc(DISPLAY_MAX_W, 2, MALLOC_CAP_DEFAULT);
    s_plan = heap_caps_calloc(DISPLAY_MAX_W, sizeof s_plan[0], BOARD_BIG_CAPS);
    s_plan_lo = heap_caps_calloc(PAN_MAX_LO, sizeof s_plan_lo[0], BOARD_BIG_CAPS);
    s_plan_c0 = heap_caps_calloc(PAN_MAX_LO, sizeof s_plan_c0[0], BOARD_BIG_CAPS);
    s_plan_c1 = heap_caps_calloc(PAN_MAX_LO, sizeof s_plan_c1[0], BOARD_BIG_CAPS);
    s_plan_idle = heap_caps_calloc(PAN_MAX_LO, 1, BOARD_BIG_CAPS);
    s_sort = heap_caps_malloc(DISPLAY_MAX_W * sizeof s_sort[0], MALLOC_CAP_DEFAULT);
    s_db = dsp_work_db();
    s_col = heap_caps_calloc(DISPLAY_MAX_W, sizeof s_col[0], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_hold = heap_caps_calloc(DISPLAY_MAX_W, sizeof s_hold[0], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_valid = heap_caps_calloc(DISPLAY_MAX_W, sizeof s_valid[0], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_pal = heap_caps_calloc(256, sizeof s_pal[0], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_crow = heap_caps_calloc(DISPLAY_MAX_W, sizeof s_crow[0], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_rowL = heap_caps_calloc(DISPLAY_MAX_W, sizeof s_rowL[0], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    s_rowC = heap_caps_calloc(DISPLAY_MAX_W, sizeof s_rowC[0], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_db || !s_col || !s_hold || !s_valid || !s_pal || !s_crow || !s_rowL || !s_rowC || !s_line || !s_plan || !s_plan_lo || !s_plan_c0 || !s_plan_c1 || !s_plan_idle || !s_sort) {
        ESP_LOGE(TAG, "scanner: no memory");
        return;
    }
    make_palette();
    // From here on the heap's "lowest free" is the run-time low, not the
    // radio's boot calibration (soak tests read it with `heap`).
    display_overlap_on();
    ESP_LOGI(TAG, "boot heap low-water: internal %u, now %u free",
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    heap_caps_monitor_local_minimum_free_size_start();
    display_fill(0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    st.mhz = capture_tuned_mhz() ? capture_tuned_mhz() : 2437;
    // First boot, or "start in menu": the menu. Otherwise resume the last mode.
    const uint8_t last = settings_get(SET_LAST_MODE, 0xff);
    if (settings_get(SET_START, 0) || last == 0xff) {
        enter_menu(MENU_HOME);
    } else if (last == 1) {
        const uint8_t b = settings_get(SET_LAST_BAND, 0);
        st.band = b < sizeof BANDS / sizeof BANDS[0] ? b : 0;
        enter_pan();
    } else {
        enter_live(st.mhz);
    }

    bool was_pressed = false, press_pending = false;
    int press_x = 0, press_y = 0, last_x = 0;
    bool dragging = false;
    int64_t t_press = 0;
    int last_btn = 1;
    int64_t t_btn = 0;
    bool long_done = true;
    int frames = 0;
    int64_t t_win = esp_timer_get_time(), t_cap = 0, t_dsp = 0, t_draw = 0;
    pan_times_t pt = { 0 };
    uint32_t retunes_win = s_retunes;
    int fps10 = 0;

    touch_sample_t tl_last = { 0 };   // touchlog: last pressed sample
    for (;;) {
        // ---- input ----
        touch_sample_t t;
        if (cal && touch_read(&t) == ESP_OK) {
            const int64_t tn = esp_timer_get_time();
            if (s_touch_log && t.pressed) {
                int sx, sy;
                touch_cal_map(cal, &t, &sx, &sy);
                if (!was_pressed) ESP_LOGI(TAG, "touch down raw %u,%u z=%u -> %d,%d", t.x, t.y, t.z, sx, sy);
                tl_last = t;
            } else if (s_touch_log && was_pressed) {
                int sx, sy;
                touch_cal_map(cal, &tl_last, &sx, &sy);
                ESP_LOGI(TAG, "touch up   raw %u,%u z=%u -> %d,%d", tl_last.x, tl_last.y, tl_last.z, sx, sy);
            }
            if (t.pressed && !was_pressed) {
                touch_cal_map(cal, &t, &press_x, &press_y);
                if (st.mode == MODE_FIND || st.mode == MODE_MENU || st.mode == MODE_SIGNALS || !ui_in_plot(press_x, press_y)) {
                    on_tap(press_x, press_y);
                    press_pending = false;
                } else {
                    press_pending = true;
                    dragging = false;
                    last_x = press_x;
                    t_press = tn;
                }
            } else if (t.pressed && press_pending) {
                int sx, sy;
                touch_cal_map(cal, &t, &sx, &sy);
                last_x = sx;
                if (abs(sx - press_x) >= DRAG_PX) dragging = true;   // a drag is never a long press
                if (!dragging && tn - t_press >= FIND_PRESS_US) {
                    press_pending = false;
                    const int32_t khz = x_to_khz(press_x);
                    if (rx_ok_khz(khz)) enter_find(khz);
                }
            } else if (!t.pressed && was_pressed && press_pending) {
                press_pending = false;
                if (dragging) on_drag(last_x - press_x);
                else on_tap(press_x, press_y);
            }
            was_pressed = t.pressed;
        }
        // BOOT: a short press pauses/resumes (on release); held for a second
        // it turns the screen 180 degrees (saved).
        const int b = gpio_get_level(PIN_BOOT_BTN);
        const int64_t tnow = esp_timer_get_time();
        if (b != last_btn) {
            if (!b) {
                t_btn = tnow;
                long_done = false;
            } else if (!long_done && st.mode != MODE_MENU && st.mode != MODE_SIGNALS) {
                st.paused = !st.paused;
                ESP_LOGI(TAG, "%s", st.paused ? "paused" : "running");
                if (st.mode == MODE_LIVE || st.mode == MODE_PAN) {
                    s_hdr_drawn = 0;
                    draw_status_header(NULL, 0, fps10);
                }
            }
            last_btn = b;
        } else if (!b && !long_done && tnow - t_btn >= LONG_PRESS_US) {
            long_done = true;
            orient_toggle_flip();
            if (st.mode == MODE_FIND) {
                find_redraw();
            } else if (st.mode == MODE_MENU) {
                if (s_tuning) tune_redraw();
                else menu_show(menu_screen(), find_default_khz());
            } else if (st.mode == MODE_SIGNALS) {
                sigview_show();
            } else {
                clear_traces();
                redraw_chrome();
            }
        }
        if (s_req_tap >= 0) {
            const int v = s_req_tap;
            s_req_tap = -1;
            on_tap(v % 1000, v / 1000);
            ESP_LOGI(TAG, "tap %d,%d -> mode %d screen %d", v % 1000, v / 1000, st.mode, (int)menu_screen());
        }
        if (s_req_drag) {
            const int dx = s_req_drag;
            s_req_drag = 0;
            on_drag(dx);
            ESP_LOGI(TAG, "drag %d -> view %ld-%ld kHz", dx, (long)st.vlo, (long)st.vhi);
        }
        if (s_req_goto >= 0) {
            const int g = s_req_goto;
            s_req_goto = -1;
            if (g == SCANNER_GO_SIGNALS) enter_signals();
            else enter_menu(MENU_HOME);
        }
        if (s_req_find > 0) {
            enter_find(s_req_find);
            s_req_find = 0;
        }
        if ((s_req_rate >= 0 || s_req_band >= 0) && st.mode == MODE_FIND) find_exit();
        if (s_req_rate >= 0) {
            st.rate = s_req_rate; st.avg = s_req_avg; s_req_rate = -1;
            if (st.mode == MODE_LIVE) redraw_chrome();
            else enter_live(st.mhz);
        }
        if (s_req_band >= 0) {
            st.band = s_req_band; st.pavg = s_req_pavg; s_req_band = -1;
            view_reset();
            enter_pan();
        }
        if (st.paused) {
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }

        if (st.mode == MODE_MENU) {
            if (!s_tuning) menu_tick();
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (st.mode == MODE_SIGNALS) {
            // a whole pass of one band, then the other on chips that tune 5 GHz
            static bool five;
            survey_pass(five);
            if (CHIP_HAS_5G) five = !five;
            sigview_tick();
            idle_yield();
            continue;
        }
        if (st.mode == MODE_FIND) {
            find_frame();
            idle_yield();
            frames = 0; t_cap = t_dsp = t_draw = 0; pt = (pan_times_t){ 0 };
            t_win = esp_timer_get_time();                // scanner stats restart on return
            retunes_win = s_retunes;
            continue;
        }

        const int64_t t0 = esp_timer_get_time();
        int64_t t2;
        if (st.mode == MODE_LIVE) {
            // ---- capture + DSP (bank 1 read in place, under the capture lock) ----
            const uint32_t count = dsp_samples_for(AVGS[st.avg]);
            const uint32_t *words;
            cap_info_t info;
            capture_lock();
            if (capture_tuned_mhz() != st.mhz) st.mhz = capture_tuned_mhz();   // host retuned us
            esp_err_t err = capture_snapshot_fast(RATES[st.rate].div, count, &words, &info);
            const int64_t t1 = esp_timer_get_time();
            const int blocks = err == ESP_OK ? dsp_spectrum(words, count, s_db) : 0;
            capture_unlock();
            t2 = esp_timer_get_time();
            if (!blocks) {
                ESP_LOGW(TAG, "capture %s", esp_err_to_name(err));
                vTaskDelay(pdMS_TO_TICKS(50));
                continue;
            }
            t_cap += t1 - t0; t_dsp += t2 - t1;
            update_floor(dsp_noise_floor(s_db));
            live_bins_to_columns();
        } else {
            pan_sweep(&pt);
            t2 = esp_timer_get_time();
            update_floor(columns_floor());
            // P5: a few survey LOs per sweep, round robin over the view's band
            survey_step(st.vlo >= 3000000, 2);
            t2 = esp_timer_get_time();
        }
        for (int c = 0; c < COLS; c++) if (s_valid[c] && s_col[c] > s_hold[c]) s_hold[c] = s_col[c];

        // ---- draw ----
        const int pk = peak_column(st.mode == MODE_LIVE);
        const int pkdb = (s_col[pk] - s_floor) / 10;
        draw_frame(pk);
        char pkf[16];
        if (st.mode == MODE_LIVE) {
            fmt_mhz10(pkf, sizeof pkf,
                      (int32_t)st.mhz * 10 + (pk - COLS / 2) * RATE_MSPS(st.rate) * 10 / COLS);
        } else {
            fmt_mhz10(pkf, sizeof pkf, x_to_khz(pk) / 100);
        }
        const int64_t t_now_hdr = esp_timer_get_time();
        if (!s_hdr_drawn || t_now_hdr - s_hdr_drawn >= HDR_PERIOD_US) {
            draw_status_header(pkf, pkdb, fps10);
        }
        const int64_t t3 = esp_timer_get_time();
        t_draw += t3 - t2;

        // ---- measured frame / sweep rate ----
        frames++;
        const int64_t now = esp_timer_get_time();
        if (now - t_win >= 2000000) {
            fps10 = (int)(frames * 10000000LL / (now - t_win));
            if (st.mode == MODE_LIVE) {
                ESP_LOGI(TAG, "%d.%d fps over %d frames | per frame: capture %lld us, dsp %lld us, draw %lld us | "
                         "%lu MHz %u MS/s avg %u floor %d.%d dB peak %s +%d dB",
                         fps10 / 10, fps10 % 10, frames, t_cap / frames, t_dsp / frames, t_draw / frames,
                         (unsigned long)st.mhz, RATE_MSPS(st.rate), AVGS[st.avg], s_floor / 10,
                         (s_floor < 0 ? -s_floor : s_floor) % 10, pkf, pkdb);
            } else {
                const int spf = pt.steps / frames;
                ESP_LOGI(TAG, "pan %s: %d.%d sweeps/s over %d | per sweep: %d steps, tune %lld us, capture %lld us, "
                         "dsp %lld us, stitch %lld us, draw %lld us | fails %d, busy-gain steps %d, source switches %d, retunes %lu (total %lu) | "
                         "avg %u floor %d.%d dB peak %s +%d dB",
                         BANDS[st.band].name, fps10 / 10, fps10 % 10, frames, spf, pt.tune / frames, pt.cap / frames,
                         pt.dsp / frames, pt.stitch / frames, t_draw / frames, pt.fails, pt.busy, pt.switches,
                         (unsigned long)(s_retunes - retunes_win), (unsigned long)s_retunes, PAN_AVGS[st.pavg],
                         s_floor / 10, (s_floor < 0 ? -s_floor : s_floor) % 10, pkf, pkdb);
            }
            frames = 0; t_cap = t_dsp = t_draw = 0; t_win = now;
            memset(&pt, 0, sizeof pt);
            retunes_win = s_retunes;
        }
        idle_yield();
    }
}
