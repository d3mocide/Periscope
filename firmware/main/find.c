#include "find.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chip.h"
#include "signals.h"
#include "capture.h"
#include "display.h"
#include "dsp.h"
#include "extras.h"
#include "obs_gfx.h"
#include "obs_theme.h"
#include "settings.h"
#include "ui.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "find";

// Uses the shared Observatory grid (ui.c): readout + segmented thermal meter
// inside ui()->spec, calibrated dB axis in ui()->axis, strength history in ui()->wf.
#define COLS        (ui()->plot_w)
#define HIST_Y      (ui()->wf.y)
#define HIST_H      (ui()->wf.h)

#define F_DIV         CHIP_SCAN_DIV
#define F_FS_KHZ      CHIP_SCAN_FS_KHZ
#define F_BLOCKS      4
#define F_USE_KHZ     CHIP_SCAN_USE_KHZ   // flat passband (chip.h)
#define F_DB10_FULL   800         // bar and history span: 0..80 dB over the floor (a near AP reads +70)
#define F_HDR_US      100000      // 10 Hz header refresh

// Wi-Fi and most digital links are bursty: one 150 us capture usually misses
// the packet. The readout is the peak over the last F_WIN frames (about
// 250 ms at 66 fps), rising at once and falling back slowly.
#define F_WIN       16
#define F_HIT_DB10  100         // a frame counts as a "hit" 10 dB over the floor

static const uint16_t BW_KHZ[] = { 200, 1000, 5000 };

static struct {
    int32_t target, lo;         // kHz
    int bw;                     // index into BW_KHZ
    bool tone, led;
    int16_t snr, disp, peak;    // dB*10 over the floor (raw, smoothed, held)
    int16_t floor;
    uint8_t gmin, gmax;
    int frames, fps10;
    int64_t t_win, t_hdr, t_beep_on, t_beep_off;
    bool beeping;
    int16_t ring[F_WIN];        // recent raw readings, for the window peak
    int ring_i;
    int hits;                   // frames over F_HIT_DB10 in the log window
    char label[14];             // preset the target came from, or empty
    // Gain-referred levels (dB*10 minus the AGC gain in dB*10), so a wide
    // signal that pulls the gain down still reads strong. quiet = slow
    // minimum of the gain-referred floor: the receiver's own noise.
    int16_t quiet, wide;
    int nhits;                  // frames where the narrow reading alone is a hit (log)
    bool quiet_ok;
    uint8_t quiet_n;
} f;

#define GAIN_DB10(g)   ((int)(g) * CHIP_GAIN_DB100 / 10)
#define QUIET_RISE_N   8      // the quiet floor rises 0.1 dB every N frames (about 0.6 dB/s)
#define QUIET_MARGIN   30     // dB*10 of floor wander ignored (bench: +-2.5 dB at a fixed gain)

static int32_t abs32(int32_t v) { return v < 0 ? -v : v; }

// Bench model of the LO-tied spurs (WORKLOG 2026-12-24): for a reference R of
// 40 or 48 MHz, d = LO - nearest multiple of R; a spur sits at baseband
// offset d, aliased by 20 MHz when |d| > 10 MHz, fading out by |d| = 16 MHz.
static bool spur_near(int32_t lo, int32_t off, int32_t half)
{
    static const int32_t R[] = { 40000, 48000 };
    for (int i = 0; i < 2; i++) {
        const int32_t n = (lo + R[i] / 2) / R[i];
        const int32_t d = lo - n * R[i];
        int32_t s;
        if (abs32(d) <= 10000) s = d;
        else if (abs32(d) < 16000) s = d > 0 ? d - 20000 : d + 20000;
        else continue;
        if (abs32(s - off) < half + 300) return true;
    }
    return false;
}

// LO a few MHz away from the target (off the DC notch, inside the flat
// passband, away from predicted spurs). Integer MHz: that is what we tune.
static void choose_lo(void)
{
    static const int32_t OFFS[] = { -3000, 3000, -4000, 4000, -5000, 5000, -2000, 2000, -6000, 6000, -7000, 7000 };
    const int32_t half = BW_KHZ[f.bw] / 2;
    int32_t pick = 0;
    for (size_t i = 0; i < sizeof OFFS / sizeof OFFS[0]; i++) {
        const int32_t lo = ((f.target - OFFS[i]) + 500) / 1000 * 1000;
        const int32_t off = f.target - lo;
        if (abs32(off) - half < 500 || abs32(off) + half > F_USE_KHZ) continue;
        if (!pick) pick = lo;
        if (!spur_near(lo, off, half)) {
            pick = lo;
            break;
        }
    }
    if (!pick) pick = ((f.target - 3000) + 500) / 1000 * 1000;
    f.lo = pick;
}

// Active theme's thermal progression for Find readout, meter, and history.
static uint16_t heat(int v)
{
    if (v <= 0) return OBS_SLATE;
    if (v > F_DB10_FULL) v = F_DB10_FULL;
    const int lo = obs_theme()->find_ramp_min;
    return obs_thermal_color(lo + v * (255 - lo) / F_DB10_FULL);
}

static void draw_header(void)
{
    char pri[28], meta[24], sub_l[32], sub_r[32];
    const uint16_t bw = BW_KHZ[f.bw];
    snprintf(pri, sizeof pri, "%ld.%01ld MHZ", (long)(f.target / 1000), (long)(f.target % 1000 / 100));
    // P5: what the target is, from Live / Panorama (Find itself only watches the window)
    const sig_info_t *sg = signals_at(f.target, (uint32_t)(esp_timer_get_time() / 1000), 60000);
    if (f.label[0]) snprintf(meta, sizeof meta, "%s %u.%uM", f.label, bw / 1000, bw % 1000 / 100);
    else if (sg && sg->cls != SIG_UNKNOWN) snprintf(meta, sizeof meta, "%s %u.%uM", signals_tag(sg->cls), bw / 1000, bw % 1000 / 100);
    else snprintf(meta, sizeof meta, "BW %u.%uM", bw / 1000, bw % 1000 / 100);
    snprintf(sub_l, sizeof sub_l, "PK %+5.1fDB", f.peak / 10.0);
    snprintf(sub_r, sizeof sub_r, "G%u FL%d %dFPS", f.gmin, f.floor / 10, f.fps10 / 10);

    ui_header_t h = {
        .sigil = OBS_SIGIL_RETICLE,
        .primary = pri,
        .primary_color = OBS_YELLOW,
        .meta = meta,
        .badge = "TUNE >",   // the whole header opens Tune
        .badge_tone = OBS_BADGE_PINK,
        .accent_color = OBS_PINK,
        .sub_left = sub_l,
        .sub_left_color = OBS_PINK,
        .sub_left_dot = true,
        .sub_right = sub_r,
        .sub_right_color = OBS_SLATE,
    };
    ui_draw_header(&h);
    f.t_hdr = esp_timer_get_time();
}

static void draw_readout_cb(obs_canvas_t *c, void *ctx)
{
    (void)ctx;
    const ui_rect_t *r = &ui()->spec;
    const int x0 = r->x, y0 = r->y, w = r->w, h = r->h;

    obs_fill(c, x0, y0, w, h, OBS_VOID_INK);
    obs_aperture(c, x0 + 4, y0 + 3, w - 8, h - 6, OBS_DIM_GREEN, OBS_PINK);

    // Big Chakra Petch Hero SNR readout (top half)
    char num[16];
    snprintf(num, sizeof num, "%+5.1f", f.disp / 10.0);
    const uint16_t hc = heat(f.disp);
    const int ny = y0 + (h >= 84 ? 14 : 11);
    const int nw = obs_text(c, x0 + 14, ny, num, OBS_FONT_HERO, hc, 128, OBS_ALIGN_LEFT);
    obs_text(c, x0 + 14 + nw + 4, ny + 8, "dB", OBS_FONT_MONO, OBS_SLATE, 28, OBS_ALIGN_LEFT);

    // Right-aligned LO + peak status readout inside the aperture
    char pk_s[20], lo_s[20];
    snprintf(pk_s, sizeof pk_s, "MAX %+4.1f", f.peak / 10.0);
    snprintf(lo_s, sizeof lo_s, "LO %ldM", (long)(f.lo / 1000));
    obs_micro(c, x0 + w - 12, ny + 2, pk_s, OBS_PINK, OBS_ALIGN_RIGHT);
    obs_micro(c, x0 + w - 12, ny + 13, lo_s, OBS_SLATE, OBS_ALIGN_RIGHT);

    // Calibrated 24-segment Observatory thermal meter (horizontally centered inside aperture)
    const int mw_avail = w - 24;
    const int mh = h >= 84 ? 20 : 17;
    const int my = y0 + h - mh - 11;
    const int segs = 24;
    const int gap = 2;
    const int step = (mw_avail + gap) / segs;
    const int sw = step - gap;
    const int total_w = segs * step - gap;
    const int mx = x0 + (w - total_w) / 2;
    const int active = f.disp <= 0 ? 0 : (f.disp * segs + F_DB10_FULL / 2) / F_DB10_FULL;
    for (int i = 0; i < segs; i++) {
        const uint16_t col = (i < active) ? heat((i + 1) * F_DB10_FULL / segs) : OBS_TRACK_DARK;
        obs_fill(c, mx + i * step, my, sw, mh, col);
    }

    // Crisp peak-hold cursor needle
    if (f.peak > 0) {
        int px = mx + f.peak * total_w / F_DB10_FULL;
        if (px < mx) px = mx;
        if (px > mx + total_w - 2) px = mx + total_w - 2;
        obs_fill(c, px, my - 3, 2, mh + 6, OBS_PAPER);
        obs_fill(c, px - 1, my - 4, 4, 2, OBS_PINK);
    }
}

static void history_row(uint16_t *row)
{
    const int w = COLS;
    const int len = f.disp <= 0 ? 0 : (f.disp > F_DB10_FULL ? w : f.disp * w / F_DB10_FULL);
    const int pk = f.peak <= 0 ? -1 : (f.peak >= F_DB10_FULL ? w - 1 : f.peak * w / F_DB10_FULL);
    const int tick = w / 5;
    for (int c = 0; c < w; c++) {
        uint16_t px = OBS_BE_VOID_INK;
        if (c < len) px = DISPLAY_BE(heat(c * F_DB10_FULL / w));
        else if (c > 0 && c % tick == 0) px = OBS_BE_TRACK_DARK;
        if (pk >= 0 && (c == pk || c == pk - 1)) px = OBS_BE_PINK;
        row[c] = px;
    }
}

// < > move the target by half the bandwidth, - + widen / narrow the band.
static void draw_buttons(void)
{
    const ui_btn_t btns[UI_NBTN] = {
        [UI_LEFT]  = { NULL, "<" },
        [UI_MINUS] = { NULL, "-" },
        [UI_PLUS]  = { NULL, "+" },
        [UI_RIGHT] = { NULL, ">" },
        [UI_OPT1]  = { "TONE", f.tone ? "ON" : "OFF" },
        [UI_OPT2]  = { "PEAK", "CLR" },
        [UI_OPT3]  = { NULL, "BACK" },
        [UI_MENU]  = { NULL, "MENU" },
    };
    ui_draw_buttons(btns, f.tone ? 1u << UI_OPT1 : 0);
}

static void retarget(int32_t khz)
{
    if (khz < CHIP_TUNE_MIN_MHZ * 1000) khz = CHIP_TUNE_MIN_MHZ * 1000;
    if (khz > CHIP_TUNE_MAX_MHZ * 1000) khz = CHIP_TUNE_MAX_MHZ * 1000;
    f.target = khz;
    f.peak = 0;
    f.quiet_ok = false;   // the floor can differ at another LO
    f.t_hdr = 0;
    choose_lo();
    ESP_LOGI(TAG, "target %ld kHz, LO %ld MHz (offset %+ld kHz), bw %u kHz", (long)f.target,
             (long)(f.lo / 1000), (long)(f.target - f.lo), BW_KHZ[f.bw]);
}

void find_enter(int32_t target_khz)
{
    if (!f.t_win) f.bw = 1;
    f.disp = 0;
    f.frames = 0;
    f.hits = 0;
    f.t_hdr = 0;
    for (int i = 0; i < F_WIN; i++) f.ring[i] = 0;
    f.t_win = esp_timer_get_time();
    f.tone = settings_get(SET_FIND_BEEP, 0) != 0;
    f.led = settings_get(SET_FIND_LED, 1) != 0;
    f.label[0] = 0;
    retarget(target_khz);
    find_redraw();
}

void find_redraw(void)
{
    display_fill(0, 0, DISPLAY_W, DISPLAY_H, OBS_VOID_INK);
    display_scroll_area(HIST_Y, HIST_H, COLS);
    draw_header();
    const ui_rect_t *r = &ui()->spec;
    obs_render(r->x, r->y, r->w, r->h, draw_readout_cb, NULL);
    ui_draw_axis("0 DB", "40 DB", "80 DB", false);
    draw_buttons();
}

void find_set_label(const char *label)
{
    snprintf(f.label, sizeof f.label, "%s", label ? label : "");
    f.t_hdr = 0;
}

int32_t find_target_khz(void)
{
    return f.target;
}

void find_exit(void)
{
    speaker_tone(0);
    f.beeping = false;
    rgb_led_set(0, 0, 0);
}

find_tap_t find_tap(int x, int y)
{
    const int nbw = (int)(sizeof BW_KHZ / sizeof BW_KHZ[0]);
    const int32_t step = BW_KHZ[f.bw] / 2;
    const ui_rect_t *hd = &ui()->header;
    if (x >= hd->x && x < hd->x + hd->w && y >= hd->y && y < hd->y + hd->h) return FIND_TUNE;
    switch (ui_button_at(x, y)) {
    case UI_LEFT: f.label[0] = 0; retarget(f.target - step); break;
    case UI_RIGHT: f.label[0] = 0; retarget(f.target + step); break;
    case UI_PLUS:                                   // zoom in: narrower band
        if (f.bw > 0) { f.bw--; retarget(f.target); }
        break;
    case UI_MINUS:
        if (f.bw < nbw - 1) { f.bw++; retarget(f.target); }
        break;
    case UI_OPT1:
        f.tone = !f.tone;
        if (!f.tone) { speaker_tone(0); f.beeping = false; }
        break;
    case UI_OPT2: f.peak = 0; f.t_hdr = 0; break;
    case UI_OPT3: find_exit(); return FIND_BACK;
    case UI_MENU: find_exit(); return FIND_MENU;
    default: return FIND_STAY;
    }
    draw_buttons();
    return FIND_STAY;
}

static void audio_led(int64_t now)
{
    const int v = f.disp < 0 ? 0 : (f.disp > F_DB10_FULL ? F_DB10_FULL : f.disp);
    const uint16_t c = heat(v);
    // RGB565 -> 8-bit, dimmed (the WS2812 is very bright)
    if (f.led) rgb_led_set(((c >> 11) & 0x1f) * 40 / 31, ((c >> 5) & 0x3f) * 40 / 63, (c & 0x1f) * 40 / 31);
    if (!f.tone) return;
    // Geiger-style: a 25 ms beep, faster and higher as the signal gets stronger.
    if (f.beeping && now >= f.t_beep_off) {
        speaker_tone(0);
        f.beeping = false;
    }
    if (!f.beeping && now >= f.t_beep_on) {
        speaker_tone(400 + v * 1500 / F_DB10_FULL);      // 400..1900 Hz
        f.beeping = true;
        f.t_beep_off = now + 25000;
        const int period_ms = 1000 - v * 900 / F_DB10_FULL;   // 1000..100 ms
        f.t_beep_on = now + (int64_t)(period_ms < 100 ? 100 : period_ms) * 1000;
    }
}

void find_frame(void)
{
    const uint32_t count = dsp_samples_for(F_BLOCKS);
    int16_t *const db = dsp_work_db();
    const uint32_t *words;
    cap_info_t info;
    capture_lock();
    esp_err_t err = ESP_OK;
    if (capture_tuned_mhz() != (uint32_t)(f.lo / 1000)) err = capture_tune((uint32_t)(f.lo / 1000));
    if (err == ESP_OK) err = capture_snapshot_fast(F_DIV, count, &words, &info);
    const int blocks = err == ESP_OK ? dsp_spectrum(words, count, db) : 0;
    capture_unlock();
    if (!blocks) {
        ESP_LOGW(TAG, "capture %s", esp_err_to_name(err));
        return;
    }
    dsp_last_gain(&f.gmin, &f.gmax);
    // band around the target: bin k sits at (k - N/2) * fs / N
    const int32_t off = f.target - f.lo;
    const int kc = DSP_N / 2 + (int)(off * DSP_N / F_FS_KHZ);
    int half = (int)(BW_KHZ[f.bw] / 2 * DSP_N / F_FS_KHZ);
    if (half < 1) half = 1;
    int16_t lvl = INT16_MIN;
    for (int k = kc - half; k <= kc + half; k++) {
        if (k >= 0 && k < DSP_N && db[k] > lvl) lvl = db[k];
    }
    f.floor = dsp_noise_floor(db);
    // Narrow: the band's peak over this capture's own median. A signal that
    // fills the capture raises that median and hides itself; the AGC then
    // drops the gain, so the gain-referred level still shows it.
    const int16_t narrow = (int16_t)(lvl - f.floor);
    const int floor_r = f.floor - GAIN_DB10(f.gmax);
    if (!f.quiet_ok) {
        f.quiet = (int16_t)floor_r;
        f.quiet_ok = true;
        f.quiet_n = 0;
    } else if (floor_r < f.quiet) {             // fall a quarter of the way: a low quantile, not the minimum
        f.quiet = (int16_t)(f.quiet - (f.quiet - floor_r + 3) / 4);
        f.quiet_n = 0;
    } else if (++f.quiet_n >= QUIET_RISE_N) {   // rise slowly, so bursts don't lift it
        f.quiet++;
        f.quiet_n = 0;
    }
    // How far this capture sits over the receiver's own noise once the gain
    // is taken out (plus any gain drop inside the capture). On a quiet
    // channel that is the floor's own wander (about +-2.5 dB), so only the
    // part past QUIET_MARGIN counts.
    const int excess = floor_r - f.quiet + GAIN_DB10(f.gmax) - GAIN_DB10(f.gmin);
    f.wide = (int16_t)(narrow + (excess > QUIET_MARGIN ? excess - QUIET_MARGIN : 0));
    f.snr = narrow > f.wide ? narrow : f.wide;
    f.ring[f.ring_i] = f.snr;
    f.ring_i = (f.ring_i + 1) % F_WIN;
    if (f.snr >= F_HIT_DB10) f.hits++;
    if (narrow >= F_HIT_DB10) f.nhits++;
    int16_t win = INT16_MIN;
    for (int i = 0; i < F_WIN; i++) if (f.ring[i] > win) win = f.ring[i];
    if (win > f.disp) f.disp = win;
    else f.disp = (int16_t)(f.disp + (win - f.disp) / 4);
    if (f.disp > f.peak) f.peak = f.disp;

    // ---- draw ----
    const int64_t now = esp_timer_get_time();
    if (!f.t_hdr || now - f.t_hdr >= F_HDR_US) {
        draw_header();
    }
    const ui_rect_t *r = &ui()->spec;
    obs_render(r->x, r->y, r->w, r->h, draw_readout_cb, NULL);
    static uint16_t *hist;
    if (!hist) hist = heap_caps_malloc(DISPLAY_MAX_W * sizeof hist[0], MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (hist) {
        history_row(hist);
        display_scroll_push(hist);
    }
    audio_led(now);

    f.frames++;
    if (now - f.t_win >= 2000000) {
        f.fps10 = (int)(f.frames * 10000000LL / (now - f.t_win));
        ESP_LOGI(TAG, "%d.%d fps | target %ld kHz LO %ld MHz | snr %+d.%d dB (shown %+d.%d, peak %+d.%d, wide %+d.%d) "
                 "floor %d.%d dB quiet %d.%d gain %u..%u hits %d (narrow %d)/%d",
                 f.fps10 / 10, f.fps10 % 10, (long)f.target, (long)(f.lo / 1000), f.snr / 10, abs(f.snr) % 10,
                 f.disp / 10, abs(f.disp) % 10, f.peak / 10, abs(f.peak) % 10, f.wide / 10, abs(f.wide) % 10,
                 f.floor / 10, abs(f.floor) % 10, f.quiet / 10, abs(f.quiet) % 10, f.gmin, f.gmax, f.hits, f.nhits, f.frames);
        f.frames = 0;
        f.hits = 0;
        f.nhits = 0;
        f.t_win = now;
    }
}
