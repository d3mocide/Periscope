// 1-bit flash bitmap fonts for Periscope Observatory UI.
//
// Pre-rasterized ASCII tables (0x20-0x7E) from Chakra Petch Bold and
// IBM Plex Mono Medium (SIL Open Font License 1.1; see NOTICE).
// All tables are const and live in flash (.rodata), using zero SRAM/BSS.
#pragma once

#include <stdint.h>

typedef enum {
    OBS_FONT_HEAD = 0,   // Chakra Petch Bold 12 px — headers, nav, labels
    OBS_FONT_TITLE = 1,  // Chakra Petch Bold 16 px — card titles, primary identity
    OBS_FONT_HERO = 2,   // Chakra Petch Bold 20 px — big focal readings, splash
    OBS_FONT_MONO = 3,   // IBM Plex Mono Medium 11 px — numeric telemetry, values
} obs_font_id_t;

typedef struct {
    uint16_t offset;
    uint8_t width;
    uint8_t height;
    uint8_t x_advance;
    int8_t x_offset;
    int8_t y_offset;
} obs_glyph_t;

typedef struct {
    const uint8_t *bitmap;
    const obs_glyph_t *glyphs;
    uint8_t first_char;
    uint8_t last_char;
    uint8_t cap_height;
    uint8_t line_height;
} obs_font_t;

const obs_font_t *obs_font_get(obs_font_id_t id);
