// Touch calibration: an affine map from raw XPT2046 readings to screen
// pixels, fitted from four touched targets. Handles swapped or mirrored
// axes without special cases. Kept in NVS.
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "touch.h"

typedef struct {
    float a, b, c;   // sx = a*x + b*y + c
    float d, e, f;   // sy = d*x + e*y + f
} touch_cal_t;

esp_err_t touch_cal_load(touch_cal_t *cal);
esp_err_t touch_cal_save(const touch_cal_t *cal);
// Runs the on-screen four-target routine (blocks until done).
esp_err_t touch_cal_run(touch_cal_t *cal);
void touch_cal_map(const touch_cal_t *cal, const touch_sample_t *t, int *sx, int *sy);
