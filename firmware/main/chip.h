// Chip layer: what the radio can do, per target. The scanner, Find and the
// console take rates, bands and tuning limits from here, never from the board.
#pragma once

#include <stdint.h>
#include "sdkconfig.h"

typedef struct { uint16_t lo, hi; } chip_range_t;
typedef struct { uint8_t div, msps; } chip_rate_t;
typedef struct { uint16_t lo, hi; const char *name; } chip_band_t;

#if CONFIG_IDF_TARGET_ESP32C5

#define CHIP_NAME          "ESP32-C5"
#define CHIP_HAS_5G        1
#define CHIP_TUNE_MIN_MHZ  2200
#define CHIP_TUNE_MAX_MHZ  5900
// Live-mode rates: dump divider code and MS/s (docs/c5-capture-mechanism.md).
#define CHIP_RATES         { { 0, 80 }, { 1, 40 }, { 2, 20 }, { 3, 10 }, { 5, 4 } }
#define CHIP_RATE_DEFAULT  2
// Panorama and Find capture rate, and the usable |offset| from the LO.
#define CHIP_SCAN_DIV      2
#define CHIP_SCAN_FS_KHZ   20000
#define CHIP_SCAN_USE_KHZ  9000     // flat to +-2 dB (P3 bench), Nyquist spur beyond
#define CHIP_SCAN_STEP_KHZ 8000     // panorama LO spacing
#define CHIP_SURVEY_DIV    1        // P5 survey: 40 MS/s, flat to +-2 dB over +-8 MHz (bench 2026-12-24)
// Where the chip receives at all (spec section 7, measured on one C5 board).
// The 5 GHz top moved from 5800 to 5850 on 2026-12-24: a laptop AP on
// channel 165 (5815-5835 MHz) measured the same at forced gain 10-40 as below.
#define CHIP_RX_OK         { { 2200, 2650 }, { 5180, 5850 } }
#define CHIP_BANDS         { { 2400, 2500, "2.4" }, { 2200, 2650, "2.4W" }, { 5150, 5850, "5G" } }
#define CHIP_BANDS_TEXT    "2200-2650 / 5180-5850 MHZ"
#define CHIP_REG_RX_GAIN   0x600a702cu   // spec 9.1
#define CHIP_GAIN_DB100    97            // dB x100 per AGC gain index (bench 2026-12-24)

#elif CONFIG_IDF_TARGET_ESP32

#define CHIP_NAME          "ESP32"
#define CHIP_HAS_5G        0
// docs/esp32-capture-mechanism.md section 1: reception measured 1850-2850 MHz
// on one board. The 5/6 LO divider (section 6) covers 1842-2209 MHz; the UI
// starts at 2210 until that path is bench-checked here.
#define CHIP_TUNE_MIN_MHZ  2210
#define CHIP_TUNE_MAX_MHZ  2850
#define CHIP_RATES         { { 0, 80 }, { 1, 40 }, { 2, 16 } }   // section 1: 80, 40, 16 only
#define CHIP_RATE_DEFAULT  1
// 16 MS/s may alias (section 4: assume no digital filter). Provisional until
// the bench measures the passband; the analog filter (section 9) is not used yet.
#define CHIP_SCAN_DIV      2
#define CHIP_SCAN_FS_KHZ   16000
#define CHIP_SCAN_USE_KHZ  7000
#define CHIP_SCAN_STEP_KHZ 6000
#define CHIP_SURVEY_DIV    1        // P5 survey: 40 MS/s, flat to +-2 dB over +-8 MHz (bench 2026-12-24)
#define CHIP_RX_OK         { { 2210, 2850 } }
#define CHIP_BANDS         { { 2400, 2500, "2.4" }, { 2210, 2850, "2.4W" } }
#define CHIP_BANDS_TEXT    "2210-2850 MHZ"
#define CHIP_REG_RX_GAIN   0x3ff5c02cu   // spec section 10
#define CHIP_GAIN_DB100    93            // dB x100 per gain index, 52-72 (bench 2026-12-24; flat below ~48)

#else
#error "Periscope: no chip layer for this target"
#endif
