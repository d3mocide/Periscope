#include "find.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "capture.h"
#include "display.h"
#include "dsp.h"
#include "extras.h"
#include "settings.h"
#include "ui.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "find";

// The scanner's screen grid (ui.c): the readout and bar in the spectrum area,
// the strength history in the waterfall area.
#define COLS        (ui()->plot_w)
#define STATUS_Y    (ui()->status_y)
#define BIG_Y       (ui()->spec.y + 8)
#define BAR_H       24
#define BAR_Y       (ui()->spec.y + ui()->spec.h - BAR_H - 8)
#define AXIS_Y      (ui()->axis_y)
#define HIST_Y      (ui()->wf.y)
#define HIST_H      (ui()->wf.h)

#define F_DIV       2           // 20 MS/s
#define F_FS_KHZ    20000
#define F_BLOCKS    4
#define F_USE_KHZ   9000        // flat passband (P3 bench)
#define F_DB10_FULL 500         // bar and history span: 0..50 dB over the floor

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
    int64_t t_win, t_beep_on, t_beep_off;
    bool beeping;
    int16_t ring[F_WIN];        // recent raw readings, for the window peak
    int ring_i;
    int hits;                   // frames over F_HIT_DB10 in the log window
} f;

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

// Blue -> cyan -> green -> yellow -> red over 0..F_DB10_FULL.
static uint16_t heat(int v)
{
    if (v < 0) v = 0;
    if (v > F_DB10_FULL) v = F_DB10_FULL;
    const int q = v * 1024 / F_DB10_FULL;   // 0..1024, four segments of 256
    int r, g, b;
    if (q < 256)      { r = 0;           g = q;           b = 255; }
    else if (q < 512) { r = 0;           g = 255;         b = 255 - (q - 256); }
    else if (q < 768) { r = q - 512;     g = 255;         b = 0; }
    else              { r = 255;         g = 255 - (q - 768 > 255 ? 255 : q - 768); b = 0; }
    return RGB565(r, g, b);
}

static void bar_row(int y, uint16_t *row, void *ctx)
{
    static const uint16_t TICK = DISPLAY_BE(RGB565(48, 48, 48));
    static const uint16_t PEAK = DISPLAY_BE(RGB565(255, 255, 255));
    const int w = COLS;
    const int len = f.disp <= 0 ? 0 : f.disp * w / F_DB10_FULL;
    const int pk = f.peak * w / F_DB10_FULL;
    for (int c = 0; c < w; c++) {
        uint16_t px = 0;
        if (c < len) px = DISPLAY_BE(heat(c * F_DB10_FULL / w));
        else if (c % (w / 5) == 0) px = TICK;   // every 10 dB
        if (c == pk || c == pk - 1) px = PEAK;
        row[c] = px;
    }
}

// < > move the target by half the bandwidth, - + widen / narrow the band.
static void draw_buttons(void)
{
    const char *lab[UI_NBTN] = { "<", "-", "+", ">", "TONE", "PKCLR", "BACK", "MENU" };
    ui_draw_buttons(lab, f.tone ? 1u << UI_OPT1 : 0);
}

static void retarget(int32_t khz)
{
    if (khz < 2200000) khz = 2200000;
    if (khz > 5900000) khz = 5900000;
    f.target = khz;
    f.peak = 0;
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
    for (int i = 0; i < F_WIN; i++) f.ring[i] = 0;
    f.t_win = esp_timer_get_time();
    f.tone = settings_get(SET_FIND_BEEP, 0) != 0;
    f.led = settings_get(SET_FIND_LED, 1) != 0;
    retarget(target_khz);
    find_redraw();
}

void find_redraw(void)
{
    display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
    display_scroll_area(HIST_Y, HIST_H, COLS);
    // a label every 10 dB, under the bar's ticks
    for (int k = 0; k < 5; k++) {
        char lab[4];
        snprintf(lab, sizeof lab, "%d", k * 10);
        display_text(k * COLS / 5, AXIS_Y, lab, COLOR_GREY, COLOR_BLACK, 1);
    }
    display_text(COLS - 12, AXIS_Y, "DB", COLOR_GREY, COLOR_BLACK, 1);
    draw_buttons();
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
    switch (ui_button_at(x, y)) {
    case UI_LEFT: retarget(f.target - step); break;
    case UI_RIGHT: retarget(f.target + step); break;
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
    case UI_OPT2: f.peak = 0; break;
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
        speaker_tone(400 + v * 3);                       // 400..1900 Hz
        f.beeping = true;
        f.t_beep_off = now + 25000;
        const int period_ms = 1000 - v * 18 / 10;        // 1000..100 ms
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
    f.snr = (int16_t)(lvl - f.floor);
    f.ring[f.ring_i] = f.snr;
    f.ring_i = (f.ring_i + 1) % F_WIN;
    if (f.snr >= F_HIT_DB10) f.hits++;
    int16_t win = INT16_MIN;
    for (int i = 0; i < F_WIN; i++) if (f.ring[i] > win) win = f.ring[i];
    if (win > f.disp) f.disp = win;
    else f.disp = (int16_t)(f.disp + (win - f.disp) / 4);
    if (f.disp > f.peak) f.peak = f.disp;

    // ---- draw ----
    char line[80];
    char t[24];
    snprintf(t, sizeof t, "%ld.%01ld", (long)(f.target / 1000), (long)(f.target % 1000 / 100));
    const uint16_t bw = BW_KHZ[f.bw];
    snprintf(line, sizeof line, "FIND %s MHZ BW %u.%u LO %ld %d.%d FPS ", t, bw / 1000, bw % 1000 / 100,
             (long)(f.lo / 1000), f.fps10 / 10, f.fps10 % 10);
    display_text(0, STATUS_Y, line, COLOR_YELLOW, COLOR_BLACK, 1);
    snprintf(line, sizeof line, "PEAK %+5.1f DB  GAIN %2u-%-2u  FL %d.%d   ", f.peak / 10.0, f.gmin, f.gmax,
             f.floor / 10, abs(f.floor) % 10);
    display_text(0, STATUS_Y + 8, line, COLOR_CYAN, COLOR_BLACK, 1);
    snprintf(line, sizeof line, "%+5.1f DB", f.disp / 10.0);
    display_text((COLS - 8 * 24) / 2, BIG_Y, line, heat(f.disp), COLOR_BLACK, 4);
    display_render(0, BAR_Y, COLS, BAR_H, bar_row, NULL);
    static uint16_t *hist;
    if (!hist) hist = heap_caps_malloc(DISPLAY_MAX_W * sizeof hist[0], MALLOC_CAP_INTERNAL);
    if (hist) {
        bar_row(0, hist, NULL);
        display_scroll_push(hist);
    }
    const int64_t now = esp_timer_get_time();
    audio_led(now);

    f.frames++;
    if (now - f.t_win >= 2000000) {
        f.fps10 = (int)(f.frames * 10000000LL / (now - f.t_win));
        ESP_LOGI(TAG, "%d.%d fps | target %ld kHz LO %ld MHz | snr %+d.%d dB (shown %+d.%d, peak %+d.%d) "
                 "floor %d.%d dB gain %u..%u hits %d/%d",
                 f.fps10 / 10, f.fps10 % 10, (long)f.target, (long)(f.lo / 1000), f.snr / 10, abs(f.snr) % 10,
                 f.disp / 10, abs(f.disp) % 10, f.peak / 10, abs(f.peak) % 10, f.floor / 10, abs(f.floor) % 10,
                 f.gmin, f.gmax, f.hits, f.frames);
        f.frames = 0;
        f.hits = 0;
        f.t_win = now;
    }
}
