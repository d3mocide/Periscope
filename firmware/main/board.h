// Board layer: pins and capabilities of the selected board (menuconfig
// "Periscope board", or tools/build.sh <board>). Chip-specific radio code is
// in capture_<target>.c and chip.h.
#pragma once

#include "sdkconfig.h"

#if CONFIG_PERISCOPE_BOARD_NM_CYD_C5
#include "boards/nm_cyd_c5.h"
#elif CONFIG_PERISCOPE_BOARD_CYD28
#include "boards/cyd28.h"
#elif CONFIG_PERISCOPE_BOARD_CYD35
#include "boards/cyd35.h"
#else
#error "No Periscope board selected"
#endif

#ifndef BOARD_SPI_SHARED
#define BOARD_SPI_SHARED 0
#endif
#ifndef BOARD_CONSOLE_USJ
#define BOARD_CONSOLE_USJ 0
#endif
#ifndef BOARD_TOUCH_BITBANG
#define BOARD_TOUCH_BITBANG 0
#endif
#ifndef BOARD_LED_RGB3
#define BOARD_LED_RGB3 0
#endif
#ifndef BOARD_LCD_INVERT
#define BOARD_LCD_INVERT 0
#endif
#ifndef BOARD_LCD_PCLK_HZ
#define BOARD_LCD_PCLK_HZ (40 * 1000 * 1000)
#endif
#ifndef BOARD_LCD_MIRROR_X
#define BOARD_LCD_MIRROR_X 0
#endif
#ifndef BOARD_LCD_ID_3WIRE
#define BOARD_LCD_ID_3WIRE 0     // also try the panel ID over MOSI (no SDO wired)
#endif
#ifndef BOARD_VARIANT_CHECK
#define BOARD_VARIANT_CHECK 0    // first-boot panel and LED check (2.8" revisions)
#endif
#ifndef BOARD_LCD_BGR
#define BOARD_LCD_BGR 0
#endif
// Landscape keeps the waterfall rows in PSRAM (display.c), so it needs PSRAM.
#define BOARD_HAS_LANDSCAPE BOARD_HAS_PSRAM
// Large, rarely touched buffers: PSRAM where there is some, else the heap.
#if BOARD_HAS_PSRAM
#define BOARD_BIG_CAPS MALLOC_CAP_SPIRAM
#else
#define BOARD_BIG_CAPS MALLOC_CAP_DEFAULT
#endif
