// P4 "Find": hot/cold strength of one frequency, for walking towards an
// emitter. Strength is the peak in a small band around the target over the
// noise floor of the same capture, so it stays meaningful while AGC moves the
// gain (absolute levels need spec R-4 or manual gain). Shown as a big number,
// a bar, and a scrolling history; also a beep rate/pitch and the RGB LED.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Takes over the whole screen. Beeps and LED start from the saved settings.
void find_enter(int32_t target_khz);
// Draws the Find screen again (after the screen was turned), keeping state.
void find_redraw(void);
// One measurement and redraw. Call repeatedly while in find mode.
void find_frame(void);
typedef enum { FIND_STAY, FIND_BACK, FIND_MENU, FIND_TUNE } find_tap_t;
// A tap at screen (x, y): stay, open Tune (the header), or leave by BACK (to
// where Find was opened from) or MENU. Leaving stops the tone and the LED.
find_tap_t find_tap(int x, int y);
// Stops the tone and the LED.
void find_exit(void);
// Last target, 0 before Find was first used.
int32_t find_target_khz(void);
// Preset name shown in the header ("WIFI CH6"); NULL clears it. Kept until
// the target moves.
void find_set_label(const char *label);
