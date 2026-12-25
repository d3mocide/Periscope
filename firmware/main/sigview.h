// P5 Signals list: label, frequency, width, level and age of what the
// survey has classified. Opened from Home; the scanner keeps surveying while
// it is up. Tap a row to Find it.
#pragma once

#include <stdint.h>

typedef enum { SIGVIEW_STAY, SIGVIEW_BACK, SIGVIEW_FIND } sigview_tap_t;

void sigview_show(void);
// Redraws the list if due (about twice a second).
void sigview_tick(void);
sigview_tap_t sigview_tap(int x, int y, int32_t *find_khz);
