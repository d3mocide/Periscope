// P5 "What's that signal?". The survey (survey.c) makes time-coherent
// captures with the LO on each Wi-Fi channel centre, about 22 MHz wide (the
// receiver's flat passband), at a fixed gain. Each capture is one frame here:
// signals are detected in it, followed across frames, and labelled from
// their shape and behaviour (width, place on the channel grids, how often
// they're there, whether they move, how flat their top is). Our captures see
// under 1 % of airtime, so presence ("duty") is a count over many frames,
// never one. A label needs enough frames behind it; until then, and whenever
// the rules disagree, the answer is UNKNOWN.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SIG_UNKNOWN,
    SIG_WIFI,          // OFDM about 17 MHz wide on the Wi-Fi grid, bursty
    SIG_BLE_ADV,       // ~2 MHz bursts on 2402 / 2426 / 2480
    SIG_BT_HOP,        // narrow bursts landing all over the band (Bluetooth hopping)
    SIG_MICROWAVE,     // wide, uneven, moving, 2430-2480, on part of the time
    SIG_CARRIER,       // narrow and nearly always there
    SIG_INTERNAL,      // narrow, always there, seen from one LO only (our own spur)
    SIG_VIDEO_ANALOG,  // continuous wide FM with a strong peak
    SIG_VIDEO_DIGITAL, // continuous wide flat block off the Wi-Fi grid / never pausing
    SIG_N
} sig_class_t;

typedef struct {
    int32_t centre_khz, width_khz;
    int16_t level;          // dB*10 over the floor, recent peak
    sig_class_t cls;
    uint8_t conf;           // 0-100
    uint16_t seen, opps;    // frames it was detected / frames it fitted in view (windowed)
    int32_t dev_khz;        // mean centre movement between detections
    uint8_t flat;           // 0-100: share of its width within 6 dB of its peak
    uint32_t first_ms, last_ms;
    bool hop;               // the hopping pseudo-signal (centre/width: where the hops landed)
} sig_info_t;

// ms since s was last seen; 0 if another task saw it after now was taken.
static inline uint32_t signals_age_ms(const sig_info_t *s, uint32_t now)
{
    const int32_t d = (int32_t)(now - s->last_ms);
    return d < 0 ? 0 : (uint32_t)d;
}


// One coherent frame: n cells spanning lo_khz..hi_khz, each its level over
// that cell's own floor (dB*10). Cells with valid[c] false (the DC notch)
// are bridged. lo_mhz: the LO, for the log.
void signals_frame(int32_t lo_khz, int32_t hi_khz, const int16_t *over, const bool *valid, int n, uint32_t now_ms);
// After each survey pass: hopping evidence, ageing.
void signals_pass_done(uint32_t now_ms);
// Labelled view: signals seen in the last max_age_ms, strongest first.
int signals_list(const sig_info_t **out, int max, uint32_t now_ms, uint32_t max_age_ms);
// The signal covering khz (seen within max_age_ms), or NULL.
const sig_info_t *signals_at(int32_t khz, uint32_t now_ms, uint32_t max_age_ms);
void signals_clear(void);
const char *signals_name(sig_class_t c);   // "WI-FI", "BLE ADV", ...
const char *signals_tag(sig_class_t c);    // short chip text: "WIFI", "BLE", ...
// One @SIG line per signal, then @OK sigs (console / bench).
void signals_log(uint32_t now_ms);
// Bench: log every detection of the next n frames (@DET lines).
void signals_trace(int n);
