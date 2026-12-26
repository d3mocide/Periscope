// P2: live spectrum and waterfall on the ST7789, with touch controls.
#pragma once

#include <stdbool.h>
#include "touch_cal.h"

// Runs forever on the calling task. cal may be NULL if touch failed.
void scanner_run(touch_cal_t *cal);

// Sets rate and averaging by table index (from the host console). Returns
// false if either index is out of range.
bool scanner_set(int rate_idx, int avg_idx);

// Switches to the panorama with a band and averaging index (from the host
// console). Returns false if either index is out of range.
bool scanner_pan(int band_idx, int avg_idx);

// Opens Find (P4) on a frequency in kHz (from the host console). Returns
// false outside 2200-5900 MHz.
bool scanner_find(int32_t khz);
// Console: open a screen by name (soak tests on any layout).
enum { SCANNER_GO_HOME, SCANNER_GO_SIGNALS };
bool scanner_goto(int where);
void scanner_touch_log(bool on);   // bench: log raw and mapped touch per press

// Bench: forces the panorama FFT size (2^log2n points, 5-9; 0 = automatic).
// Applies from the next plan (pan command or band change).
void scanner_pan_fft(int log2n);
// Panorama gain index (spec 9.1); -1 = hardware AGC. Default 55.
void scanner_set_pan_gain(int index);

// Bench: a tap at screen (x, y), handled like a touch press.
bool scanner_tap(int x, int y);
// Bench: a sideways drag of dx pixels on the traces.
bool scanner_drag(int dx);

// Host bench: prints the panorama columns and peak hold (@PAN/@COL/@HOLD).
void scanner_dump(void);
// Clears the peak-hold trace.
bool scanner_hold_reset(void);
