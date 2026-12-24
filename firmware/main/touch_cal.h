// Touch calibration: an affine map from raw XPT2046 readings to screen
// pixels, fitted from four touched targets. Handles swapped or mirrored
// axes without special cases. Kept in NVS.
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "touch.h"

// Stored in "upright portrait" coordinates: 240 x 320 with the USB ports at
// the bottom. touch_cal_map() turns them 180 degrees when the user has flipped
// the screen (touch_cal_set_rot180).
typedef struct {
    float a, b, c;   // sx = a*x + b*y + c
    float d, e, f;   // sy = d*x + e*y + f
} touch_cal_t;

// Loads the portrait calibration. If there is only the landscape one from
// P0-P3, converts it (landscape left edge = portrait top) and saves that.
esp_err_t touch_cal_load(touch_cal_t *cal);
esp_err_t touch_cal_save(const touch_cal_t *cal);
// Runs the on-screen four-target routine (blocks until done).
esp_err_t touch_cal_run(touch_cal_t *cal);
void touch_cal_map(const touch_cal_t *cal, const touch_sample_t *t, int *sx, int *sy);
// How the screen is shown: portrait or landscape (USB on the right), and
// turned 180 degrees from that.
void touch_cal_set_orientation(bool landscape, bool rot180);
