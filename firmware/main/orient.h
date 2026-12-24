// Screen orientation for the portrait UI.
//
// "Upright" is portrait with the USB ports at the bottom. Which panel address
// variant (display_set_variant) is upright depends on how the controller's
// mirror bits act, so it is settled once on the board with a one-tap check and
// kept in NVS. On top of that the user can turn the screen 180 degrees (long
// BOOT press in the scanner), also kept in NVS.
#pragma once

#include <stdbool.h>
#include "touch_cal.h"

// Reads NVS and applies the orientation to the display and touch mapping.
void orient_init(void);
// If the upright variant isn't known yet, shows a box and waits up to
// timeout_ms for a tap on it. Returns true if the variant is known afterwards.
bool orient_check(const touch_cal_t *cal, int timeout_ms);
// Turns the screen 180 degrees and saves the choice.
void orient_toggle_flip(void);
bool orient_flipped(void);
// Portrait (USB at the bottom) or landscape (USB on the right), saved.
void orient_set_landscape(bool on);
bool orient_landscape(void);
