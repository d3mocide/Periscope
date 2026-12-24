// P2: live spectrum and waterfall on the ST7789, with touch controls.
#pragma once

#include <stdbool.h>
#include "touch_cal.h"

// Runs forever on the calling task. cal may be NULL if touch failed.
void scanner_run(const touch_cal_t *cal);

// Sets rate and averaging by table index (from the host console). Returns
// false if either index is out of range.
bool scanner_set(int rate_idx, int avg_idx);
