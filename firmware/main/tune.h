// Tune screen: type a frequency, pick a preset channel, or a recent one.
// Opened by tapping the header in Live, Find (one frequency) or Panorama
// (a span: START-STOP on the keypad, a whole preset group, or a recent
// frequency to centre on). Geometry follows the screen size,
// so one layout serves 240x320, 320x240 and 320x480.
#pragma once

#include <stdint.h>

typedef enum { TUNE_NONE, TUNE_BACK, TUNE_GO } tune_action_t;

// Draws the screen; cur_mhz is shown and pre-fills nothing.
void tune_show(uint32_t cur_mhz);
// Range mode, for Panorama: the current view is shown.
void tune_show_range(uint32_t lo_mhz, uint32_t hi_mhz);
void tune_redraw(void);
tune_action_t tune_tap(int x, int y);
// After TUNE_GO: the frequency, and the preset it came from (group -1: typed
// or recent).
void tune_result(uint32_t *mhz, int *group, int *index);
// After TUNE_GO in range mode: the span (lo == hi: a recent frequency to
// centre on, keeping the view's width) and its preset group (-1: none).
void tune_result_range(uint32_t *lo_mhz, uint32_t *hi_mhz, int *group);
