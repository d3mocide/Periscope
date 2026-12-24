// 2.8" CYD revisions (spec keeper's revisions guide, kept local): one image, the panel
// fix and LED wiring settled on first boot and kept in NVS, keyed by the MAC
// so another board flashed with the same NVS asks again. A no-op on boards
// without BOARD_VARIANT_CHECK.
#pragma once

#include <stdbool.h>

#include "touch_cal.h"

enum { VARIANT_LED_UNKNOWN = 0, VARIANT_LED_CLASSIC = 1, VARIANT_LED_NEW = 2 };

// After nvs_flash_init, before display_init: loads the record, presets the
// panel fix and logs the chip package and flash size. force (BOOT held at
// reset) asks both questions again.
void variant_load(bool force);
// Before speaker_init / rgb_led_init: moves red to the new-pattern pin and
// turns the amp on when the record says so.
void variant_apply_led(void);
// Test pattern: tap = next setting, hold 2 s (touch or BOOT) = keep. Runs
// only while the panel fix is unknown; needs display_init and touch_init.
void variant_panel_check(void);
// "Is the LED red?" with GPIO 4 low. Runs only while the LED family is
// unknown; needs a touch calibration.
void variant_led_check(const touch_cal_t *cal);
