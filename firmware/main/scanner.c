#include "scanner.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_pins.h"
#include "capture.h"
#include "display.h"
#include "dsp.h"
#include "orient.h"
#include "find.h"
#include "menu.h"
#include "settings.h"
#include "touch.h"

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "scan";

// ---- Layout (portrait 240 x 320, USB ports at the bottom) ----
#define STATUS_Y    0                      // two text lines
#define SPEC_Y      16
#define SPEC_H      96
#define AXIS_Y      (SPEC_Y + SPEC_H)      // 112
#define WF_Y        (AXIS_Y + 8)           // 120: hardware-scrolled
#define WF_H        152
#define BTN_Y       (WF_Y + WF_H)          // 272
#define BTN_ROWS    2
#define BTN_COLS    4
#define BTN_N       (BTN_ROWS * BTN_COLS)
#define BTN_W       (DISPLAY_W / BTN_COLS) // 60
#define BTN_H       ((DISPLAY_H - BTN_Y) / BTN_ROWS)   // 24
#define LONG_PRESS_US 1000000              // BOOT held this long turns the screen

// Spectrum scale: floor - 10 dB at the bottom, 60 dB span.
#define SPEC_BOTTOM_DB10  (-100)
#define SPEC_DB10_PER_PX  (600.0 / SPEC_H)
// Waterfall colour: floor - 5 dB .. floor + 45 dB over the palette.
#define WF_LO_DB10        (-50)
#define WF_SPAN_DB10      500

// ---- Live mode tables ----
static const uint8_t RATE_DIV[] = { 0, 1, 2, 3, 5 };          // 80, 40, 20, 10, 4 MS/s
static const uint8_t RATE_MSPS[] = { 80, 40, 20, 10, 4 };
static const uint8_t STEPS[] = { 1, 5, 20 };
static const uint8_t AVGS[] = { 4, 8, 16, 24 };

// ---- Panorama (P3) ----
typedef struct {
    uint16_t lo, hi;
    const char *name;
} band_t;
static const band_t BANDS[] = {
    { 2400, 2500, "2.4" },
    { 2200, 2650, "2.4W" },
    { 5150, 5850, "5G" },
};
// Where the chip receives at all (spec section 7, measured on one C5 board).
// Columns outside are drawn as "no data" and no LO is spent on them.
static const struct { uint16_t lo, hi; } RX_OK[] = { { 2200, 2650 }, { 5180, 5800 } };
static const uint8_t PAN_AVGS[] = { 1, 2, 4, 8 };
#define PAN_DIV        2        // 20 MS/s
#define PAN_FS_KHZ     20000
#define PAN_STEP_KHZ   8000     // LO spacing
#define PAN_USE_KHZ    9000     // usable |offset| from the LO: flat to +-2 dB (bench), Nyquist spur beyond
#define PAN_GUARD_KHZ  250      // the DC blocker's notch around the LO

typedef enum { MODE_LIVE, MODE_PAN, MODE_FIND, MODE_MENU } scan_mode_t;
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

static scan_state_t st = { .mode = MODE_LIVE, .mhz = 2437, .rate = 2, .step = 1, .avg = 1, .band = 0, .pavg = 2 };

// Heap, not statics (bank-1 limit): set up in scanner_run.
static int16_t *s_db;                       // spectrum, DSP_N (dsp_work_db)
static int16_t *s_col;                      // per-column value, dB*10, DISPLAY_W
static int16_t *s_hold;                     // peak hold, dB*10, DISPLAY_W
static bool *s_valid;                       // column has data this frame, DISPLAY_W
static int16_t s_floor = 0;                 // smoothed floor, dB*10
static bool s_floor_init;
static uint16_t *s_pal;                     // waterfall palette, 256 big-endian RGB565 (heap)
static uint16_t *s_line;                    // one waterfall row, big-endian (DMA-safe copy is made)
static int16_t *s_sort;                     // pan: scratch for the floor median
static uint32_t s_retunes;                  // retunes since boot (each may emit, D-6)

static const uint16_t NODATA_SPEC = DISPLAY_BE(RGB565(24, 24, 24));
static const uint16_t NODATA_WF = DISPLAY_BE(RGB565(36, 20, 20));

static volatile int s_req_rate = -1, s_req_avg = -1;   // console requests (live)
static volatile int s_req_band = -1, s_req_pavg = -1;  // console requests (pan)
static volatile int32_t s_req_find;                    // console request (find), kHz
static volatile int s_req_tap = -1;                    // console tap, y * 1000 + x (bench)

static volatile int s_req_drag;                        // console drag, pixels (bench)

bool scanner_drag(int dx)
{
    if (!dx || dx < -DISPLAY_W || dx > DISPLAY_W) return false;
    s_req_drag = dx;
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
        int r, g, b;
        if (i < 64)       { r = 0;              g = 0;              b = i * 4; }
        else if (i < 128) { r = 0;              g = (i - 64) * 4;   b = 255; }
        else if (i < 192) { r = (i - 128) * 4;  g = 255;            b = 255 - (i - 128) * 4; }
        else              { r = 255;            g = 255 - (i - 192) * 3; b = (i - 192) * 2; }
        s_pal[i] = DISPLAY_BE(RGB565(r, g, b));
    }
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
    for (int c = 0; c < DISPLAY_W; c++) {
        int b0 = c * DSP_N / DISPLAY_W, b1 = (c + 1) * DSP_N / DISPLAY_W;
        int16_t m = s_db[b0];
        for (int b = b0 + 1; b < b1; b++) if (s_db[b] > m) m = s_db[b];
        s_col[c] = m;
        s_valid[c] = true;
    }
}

// ---- Row renderers ----
static void spec_row(int y, uint16_t *row, void *ctx)
{
    static const uint16_t BG = DISPLAY_BE(RGB565(0, 0, 0));
    static const uint16_t GRID = DISPLAY_BE(RGB565(40, 40, 40));
    static const uint16_t FILL = DISPLAY_BE(RGB565(0, 90, 120));
    static const uint16_t EDGE = DISPLAY_BE(RGB565(80, 255, 255));
    static const uint16_t CTR = DISPLAY_BE(RGB565(90, 40, 40));
    static const uint16_t HOLD = DISPLAY_BE(RGB565(255, 200, 0));
    // dB*10 relative to floor at this row's bottom and top edges
    const int level = SPEC_BOTTOM_DB10 + (int)((SPEC_H - 1 - y) * SPEC_DB10_PER_PX);
    const int next = SPEC_BOTTOM_DB10 + (int)((SPEC_H - y) * SPEC_DB10_PER_PX);
    const bool grid = (level / 100) != (next / 100);   // every 10 dB
    const bool live = st.mode == MODE_LIVE, hold = !live && st.hold;
    for (int c = 0; c < DISPLAY_W; c++) {
        if (!s_valid[c]) {
            row[c] = ((c + y) & 3) ? BG : NODATA_SPEC;   // hatched: the chip can't receive here
            continue;
        }
        const int v = s_col[c] - s_floor;
        uint16_t px = grid ? GRID : BG;
        if (live && c == DISPLAY_W / 2) px = CTR;
        if (v >= next) px = FILL;
        else if (v >= level) px = EDGE;
        if (hold) {
            const int h = s_hold[c] - s_floor;
            if (h >= level && h < next) px = HOLD;
        }
        row[c] = px;
    }
}

static void push_waterfall_line(void)
{
    uint16_t *line = s_line;
    for (int c = 0; c < DISPLAY_W; c++) {
        if (!s_valid[c]) {
            line[c] = NODATA_WF;
            continue;
        }
        int idx = (s_col[c] - s_floor - WF_LO_DB10) * 256 / WF_SPAN_DB10;
        line[c] = s_pal[idx < 0 ? 0 : (idx > 255 ? 255 : idx)];
    }
    display_scroll_push(line);
}

static void clear_traces(void)
{
    display_fill(0, WF_Y, DISPLAY_W, WF_H, COLOR_BLACK);
    display_scroll_area(WF_Y, WF_H);
    for (int c = 0; c < DISPLAY_W; c++) s_hold[c] = INT16_MIN;
    s_floor_init = false;
}

// ---- Text ----
static void fmt_mhz10(char *b, size_t n, int32_t mhz10)
{
    // tuning is clamped to 2200..5900 MHz, so this always fits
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
    char l[16], m[16], r[16], line[80];
    if (st.mode == MODE_LIVE) {
        const int32_t half10 = RATE_MSPS[st.rate] * 5;   // rate/2 in 0.1 MHz
        fmt_mhz10(l, sizeof l, st.mhz * 10 - half10);
        fmt_mhz10(m, sizeof m, st.mhz * 10);
        fmt_mhz10(r, sizeof r, st.mhz * 10 + half10);
    } else {
        fmt_mhz10(l, sizeof l, st.vlo / 100);
        fmt_mhz10(m, sizeof m, (st.vlo + st.vhi) / 200);
        fmt_mhz10(r, sizeof r, st.vhi / 100);
    }
    // 40 characters: left edge, centre, right edge
    snprintf(line, sizeof line, "%-15.15s%-10.10s%15.15s", l, m, r);
    display_text(0, AXIS_Y, line, COLOR_GREY, COLOR_BLACK, 1);
}

static void draw_buttons(void)
{
    char lab[BTN_N][10] = { { 0 } };
    if (st.mode == MODE_LIVE) {
        snprintf(lab[0], sizeof lab[0], "F-");
        snprintf(lab[1], sizeof lab[1], "F+");
        snprintf(lab[2], sizeof lab[2], "S%u", STEPS[st.step]);
        snprintf(lab[3], sizeof lab[3], "R%u", RATE_MSPS[st.rate]);
        snprintf(lab[4], sizeof lab[4], "A%u", AVGS[st.avg]);
        snprintf(lab[5], sizeof lab[5], "PAN");
    } else {
        snprintf(lab[0], sizeof lab[0], "%s", BANDS[st.band].name);
        snprintf(lab[1], sizeof lab[1], "A%u", PAN_AVGS[st.pavg]);
        snprintf(lab[2], sizeof lab[2], "%s", st.hold ? "HOLD" : "hold");
        snprintf(lab[3], sizeof lab[3], "OUT");
        snprintf(lab[4], sizeof lab[4], "IN");
        snprintf(lab[5], sizeof lab[5], "LIVE");
    }
    snprintf(lab[6], sizeof lab[6], "FIND");   // Find on the strongest signal shown
    snprintf(lab[7], sizeof lab[7], "MENU");
    for (int i = 0; i < BTN_N; i++) {
        const int x = (i % BTN_COLS) * BTN_W, y = BTN_Y + (i / BTN_COLS) * BTN_H;
        const bool on = lab[i][0] != 0;
        display_fill(x, y, BTN_W, BTN_H, on ? COLOR_GREY : COLOR_BLACK);
        display_fill(x + 2, y + 2, BTN_W - 4, BTN_H - 4, COLOR_BLACK);
        if (!on) continue;
        const int tw = (int)strlen(lab[i]) * 12;
        const uint16_t fg = (st.mode == MODE_PAN && i == 2 && st.hold) ? COLOR_YELLOW : COLOR_WHITE;
        display_text(x + (BTN_W - tw) / 2, y + (BTN_H - 16) / 2, lab[i], fg, COLOR_BLACK, 2);
    }
}

static void redraw_chrome(void)
{
    display_fill(0, STATUS_Y, DISPLAY_W, 16, COLOR_BLACK);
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
    if (mhz < 2200) mhz = 2200;
    if (mhz > 5900) mhz = 5900;
    st.mhz = mhz;
    esp_err_t err = tune(mhz);
    ESP_LOGI(TAG, "tune %lu MHz: %s", (unsigned long)mhz, esp_err_to_name(err));
    draw_axis();
}

static void enter_live(uint32_t mhz)
{
    st.mode = MODE_LIVE;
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
    settings_set(SET_LAST_MODE, 1);
    settings_set(SET_LAST_BAND, (uint8_t)st.band);
    if (!view_valid()) view_reset();
    build_plan();
    for (int c = 0; c < DISPLAY_W; c++) s_hold[c] = INT16_MIN;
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
    st.paused = false;
    menu_show(screen, find_default_khz());
}

static void leave_find(void)
{
    find_exit();
    if (st.find_from == MODE_MENU) {
        enter_menu(MENU_HOME);
    } else if (st.find_from == MODE_PAN) {
        enter_pan();
    } else {
        const int32_t khz = find_target_khz();
        enter_live((uint32_t)((khz + 500) / 1000));
    }
}

bool scanner_find(int32_t khz)
{
    if (khz < 2200000 || khz > 5900000) return false;
    s_req_find = khz;
    return true;
}

bool scanner_set(int rate_idx, int avg_idx)
{
    if (rate_idx < 0 || rate_idx >= (int)sizeof RATE_DIV || avg_idx < 0 || avg_idx >= (int)sizeof AVGS) return false;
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
    for (int c = 0; c < DISPLAY_W; c++) s_hold[c] = INT16_MIN;
    return true;
}

// Frequency (kHz) under screen column x in the live or panorama view.
static int32_t x_to_khz(int x)
{
    if (st.mode == MODE_PAN) {
        return st.vlo + (int32_t)((int64_t)(2 * x + 1) * (st.vhi - st.vlo) / (2 * DISPLAY_W));
    }
    return (int32_t)st.mhz * 1000 + (int32_t)((int64_t)(2 * x + 1 - DISPLAY_W) * RATE_MSPS[st.rate] * 1000 / (2 * DISPLAY_W));
}

static int peak_column(bool skip_centre);
static touch_cal_t *s_cal;

static void on_menu_tap(int x, int y)
{
    switch (menu_tap(x, y)) {
    case MENU_GO_LIVE: enter_live(st.mhz); break;
    case MENU_GO_PAN: enter_pan(); break;
    case MENU_GO_FIND: enter_find(find_default_khz()); break;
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
    if (st.mode == MODE_FIND) {
        if (!find_tap(x, y)) leave_find();
        return;
    }
    if (y >= BTN_Y) {
        int col = x / BTN_W, row = (y - BTN_Y) / BTN_H;
        if (col >= BTN_COLS) col = BTN_COLS - 1;
        if (row >= BTN_ROWS) row = BTN_ROWS - 1;
        const int i = row * BTN_COLS + col;
        if (i == 6) {
            const int32_t khz = x_to_khz(peak_column(st.mode == MODE_LIVE));
            enter_find(rx_ok_khz(khz) ? khz : find_default_khz());
            return;
        }
        if (i == 7) {
            enter_menu(MENU_HOME);
            return;
        }
        if (st.mode == MODE_LIVE) {
            switch (i) {
            case 0: retune(st.mhz - STEPS[st.step]); break;
            case 1: retune(st.mhz + STEPS[st.step]); break;
            case 2: st.step = (st.step + 1) % (int)sizeof STEPS; break;
            case 3: st.rate = (st.rate + 1) % (int)sizeof RATE_DIV; draw_axis(); break;
            case 4: st.avg = (st.avg + 1) % (int)sizeof AVGS; break;
            case 5: enter_pan(); return;
            }
        } else {
            switch (i) {
            case 0:
                st.band = (st.band + 1) % (int)(sizeof BANDS / sizeof BANDS[0]);
                view_reset();
                enter_pan();
                return;
            case 3: pan_zoom(-1, (st.vlo + st.vhi) / 2); return;
            case 4: pan_zoom(+1, (st.vlo + st.vhi) / 2); return;
            case 1: st.pavg = (st.pavg + 1) % (int)sizeof PAN_AVGS; break;
            case 2:
                st.hold = !st.hold;
                for (int c = 0; c < DISPLAY_W; c++) s_hold[c] = INT16_MIN;
                break;
            case 5: enter_live(st.mhz); return;
            default: return;
            }
        }
        draw_buttons();
    } else if (y >= SPEC_Y) {
        if (st.mode == MODE_LIVE) {
            // centre on the tapped frequency (nearest MHz)
            const int32_t off10 = (x - DISPLAY_W / 2) * RATE_MSPS[st.rate] * 10 / DISPLAY_W;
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
        view_set((st.vlo + st.vhi) / 2 - (int32_t)((int64_t)dx * span / DISPLAY_W), span);
        enter_pan();
    } else if (st.mode == MODE_LIVE) {
        const int32_t mhz = (int32_t)st.mhz - dx * RATE_MSPS[st.rate] / DISPLAY_W;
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

static pan_col_t *s_plan;                   // DISPLAY_W columns (PSRAM)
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
    const int32_t colw = span / DISPLAY_W;
    while (s_pan_log2n < 9 && (PAN_FS_KHZ >> s_pan_log2n) * 4 > colw) s_pan_log2n++;
    if (s_pan_force_log2n) s_pan_log2n = s_pan_force_log2n;
    s_pan_blocks_mul = (1 << s_pan_log2n) >= 256 ? 1 : 256 >> s_pan_log2n;
    const int N = 1 << s_pan_log2n;
    bool used[PAN_MAX_LO] = { 0 };
    for (int c = 0; c < DISPLAY_W; c++) {
        pan_col_t *p = &s_plan[c];
        memset(p, 0, sizeof *p);
        p->n = 0;
        const int32_t e0 = f0 + (int32_t)((int64_t)c * span / DISPLAY_W);
        const int32_t e1 = f0 + (int32_t)((int64_t)(c + 1) * span / DISPLAY_W);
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
        s_plan_c0[s_plan_n] = DISPLAY_W;
        s_plan_c1[s_plan_n] = -1;
        s_plan_idle[s_plan_n] = 0;
        s_plan_n++;
    }
    int single = 0;
    for (int c = 0; c < DISPLAY_W; c++) {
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
        if (((i + 1) & 15) == 0) vTaskDelay(1);   // single core: long bands must still yield
    }
    // choose a source per column
    for (int c = 0; c < DISPLAY_W; c++) {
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
    for (int c = 0; c < DISPLAY_W; c++) if (s_valid[c]) s_sort[n++] = s_col[c];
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
    for (int c = 0; c < DISPLAY_W; c++) {
        if (!s_valid[c]) continue;
        if (skip_centre && c >= DISPLAY_W / 2 - 1 && c <= DISPLAY_W / 2 + 1) continue;   // the DC column
        if (pk < 0 || s_col[c] > s_col[pk]) pk = c;
    }
    return pk < 0 ? 0 : pk;
}

static void draw_frame(void)
{
    push_waterfall_line();
    display_render(0, SPEC_Y, DISPLAY_W, SPEC_H, spec_row, NULL);
}

void scanner_dump(void)
{
    // host bench: band edges, floor, then per-column current and peak-hold values (dB*10, 'x' = no data)
    printf("@PAN mode=%s lo=%ld hi=%ld lo_khz=%ld hi_khz=%ld zoom=%d cols=%d floor=%d retunes=%lu\n",
           st.mode == MODE_PAN ? "pan" : "live", (long)(st.vlo / 1000), (long)(st.vhi / 1000), (long)st.vlo,
           (long)st.vhi, view_zoom(), DISPLAY_W, s_floor, (unsigned long)s_retunes);
    for (int pass = 0; pass < 2; pass++) {
        printf(pass ? "@HOLD" : "@COL");
        for (int c = 0; c < DISPLAY_W; c++) {
            if (!s_valid[c]) printf(" x");
            else printf(" %d", pass ? s_hold[c] : s_col[c]);
        }
        printf("\n");
    }
    if (st.mode == MODE_PAN) {
        // per column: chosen LO (MHz) and the floor of each candidate as LO:floor
        printf("@SEL");
        for (int c = 0; c < DISPLAY_W; c++) {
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
    s_line = heap_caps_calloc(DISPLAY_W, 2, MALLOC_CAP_DEFAULT);
    s_plan = heap_caps_calloc(DISPLAY_W, sizeof s_plan[0], MALLOC_CAP_SPIRAM);
    s_plan_lo = heap_caps_calloc(PAN_MAX_LO, sizeof s_plan_lo[0], MALLOC_CAP_SPIRAM);
    s_plan_c0 = heap_caps_calloc(PAN_MAX_LO, sizeof s_plan_c0[0], MALLOC_CAP_SPIRAM);
    s_plan_c1 = heap_caps_calloc(PAN_MAX_LO, sizeof s_plan_c1[0], MALLOC_CAP_SPIRAM);
    s_plan_idle = heap_caps_calloc(PAN_MAX_LO, 1, MALLOC_CAP_SPIRAM);
    s_sort = heap_caps_malloc(DISPLAY_W * sizeof s_sort[0], MALLOC_CAP_DEFAULT);
    s_db = dsp_work_db();
    s_col = heap_caps_calloc(DISPLAY_W, sizeof s_col[0], MALLOC_CAP_INTERNAL);
    s_hold = heap_caps_calloc(DISPLAY_W, sizeof s_hold[0], MALLOC_CAP_INTERNAL);
    s_valid = heap_caps_calloc(DISPLAY_W, sizeof s_valid[0], MALLOC_CAP_INTERNAL);
    s_pal = heap_caps_calloc(256, sizeof s_pal[0], MALLOC_CAP_INTERNAL);
    if (!s_db || !s_col || !s_hold || !s_valid || !s_pal || !s_line || !s_plan || !s_plan_lo || !s_plan_c0 || !s_plan_c1 || !s_plan_idle || !s_sort) {
        ESP_LOGE(TAG, "scanner: no memory");
        return;
    }
    make_palette();
    display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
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
    char status[96];
    int fps10 = 0;

    for (;;) {
        // ---- input ----
        touch_sample_t t;
        if (cal && touch_read(&t) == ESP_OK) {
            const int64_t tn = esp_timer_get_time();
            if (t.pressed && !was_pressed) {
                touch_cal_map(cal, &t, &press_x, &press_y);
                if (st.mode == MODE_FIND || st.mode == MODE_MENU || press_y >= BTN_Y || press_y < SPEC_Y) {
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
            } else if (!long_done && st.mode != MODE_MENU) {
                st.paused = !st.paused;
                ESP_LOGI(TAG, "%s", st.paused ? "paused" : "running");
                if (st.paused) {
                    display_text(0, STATUS_Y + 8, "PAUSED: PRESS BOOT TO RESUME            ", COLOR_RED, COLOR_BLACK, 1);
                }
            }
            last_btn = b;
        } else if (!b && !long_done && tnow - t_btn >= LONG_PRESS_US) {
            long_done = true;
            orient_toggle_flip();
            if (st.mode == MODE_FIND) {
                find_redraw();
            } else if (st.mode == MODE_MENU) {
                menu_show(menu_screen(), find_default_khz());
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
            menu_tick();
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (st.mode == MODE_FIND) {
            find_frame();
            static unsigned find_n;
            if ((++find_n & 3) == 0) vTaskDelay(1);   // single core: let the console and idle run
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
            esp_err_t err = capture_snapshot_fast(RATE_DIV[st.rate], count, &words, &info);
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
            for (int c = 0; c < DISPLAY_W; c++) if (s_valid[c] && s_col[c] > s_hold[c]) s_hold[c] = s_col[c];
        }

        // ---- draw ----
        draw_frame();
        const int pk = peak_column(st.mode == MODE_LIVE);
        const int pkdb = (s_col[pk] - s_floor) / 10;
        char pkf[16], status2[64];
        // two 40-character lines
        if (st.mode == MODE_LIVE) {
            fmt_mhz10(pkf, sizeof pkf,
                      (int32_t)st.mhz * 10 + (pk - DISPLAY_W / 2) * RATE_MSPS[st.rate] * 10 / DISPLAY_W);
            snprintf(status, sizeof status, "LIVE %4lu MHZ %2u MS/S A%-2u %4d.%d FPS",
                     (unsigned long)st.mhz, RATE_MSPS[st.rate], AVGS[st.avg], fps10 / 10, fps10 % 10);
        } else {
            fmt_mhz10(pkf, sizeof pkf, x_to_khz(pk) / 100);
            snprintf(status, sizeof status, "PAN %ld-%ld %ldM %dLO A%u %d.%d SW/S", (long)(st.vlo / 1000),
                     (long)((st.vhi + 999) / 1000), (long)((st.vhi - st.vlo) / 1000), s_plan_n, PAN_AVGS[st.pavg],
                     fps10 / 10, fps10 % 10);
        }
        snprintf(status2, sizeof status2, "PEAK %s MHZ %+3d DB%s", pkf, pkdb,
                 st.paused ? "   PAUSED" : "         ");
        display_text(0, STATUS_Y, status, COLOR_YELLOW, COLOR_BLACK, 1);
        display_text(0, STATUS_Y + 8, status2, COLOR_CYAN, COLOR_BLACK, 1);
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
                         (unsigned long)st.mhz, RATE_MSPS[st.rate], AVGS[st.avg], s_floor / 10,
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
        // Single core: each frame already blocks on the display DMA; a tick
        // delay every few frames also lets lower-priority tasks run.
        if ((frames & 3) == 0) vTaskDelay(1);
    }
}
