// Small persistent settings (NVS namespace "periscope", one byte each).
#pragma once

#include <stdint.h>

#define SET_START       "start"        // 0: resume the last mode, 1: open the menu
#define SET_LAST_MODE   "last_mode"    // 0: live, 1: panorama (0xff: none yet)
#define SET_LAST_BAND   "last_band"    // panorama band index
#define SET_FIND_BEEP   "find_beep"    // Find opens with beeps on
#define SET_FIND_LED    "find_led"     // Find drives the RGB LED
#define SET_THEME       "theme"        // 0..4: AMBER, PHOSPHOR, COBALT, CRIMSON, MONO

uint8_t settings_get(const char *key, uint8_t dflt);
// Writes only when the value changes (cached), so mode switches don't wear flash.
void settings_set(const char *key, uint8_t v);
