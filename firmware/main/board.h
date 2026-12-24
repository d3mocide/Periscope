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
