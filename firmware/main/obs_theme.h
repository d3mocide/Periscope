// Runtime-selectable hardware instrument themes for Periscope.
//
// Each theme pairs a restrained, high-contrast solid-RGB565 UI palette (true
// #000000 black ground to eliminate ST7789 backlight wash) with a matching
// RF waterfall / Find thermal color wave. All theme tables live in Flash
// (.rodata); runtime state is a single byte.
#pragma once

#include <stdint.h>
#include "display.h"

#define OBS_HEX(h) ((uint16_t)((((h) >> 8) & 0xF800u) | (((h) >> 5) & 0x07E0u) | (((h) >> 3) & 0x001Fu)))

typedef enum {
    OBS_THEME_AMBER = 0,     // Avionics Graphite + Plasma Amber / Blackbody Inferno
    OBS_THEME_PHOSPHOR,      // Observatory Phosphor Green / CRT Thermal
    OBS_THEME_COBALT,        // Deep Sonar Cobalt-Ice / Viridis-Plasma
    OBS_THEME_CRIMSON,       // Night-Ops Cockpit Crimson / Dark-Adapted Magma
    OBS_THEME_MONO,          // Lab Monochrome Silver + Swiss Red Peak / Grayscale
    OBS_THEME_COUNT
} obs_theme_id_t;

typedef struct {
    uint8_t pos, r, g, b;
} obs_ramp_stop_t;

typedef struct {
    const char *name;
    // Surfaces
    uint16_t void_ink;
    uint16_t panel_dark;
    uint16_t panel_raised;
    uint16_t track_dark;
    uint16_t spec_fill;
    uint16_t spec_fill_pan;
    uint16_t sel_glow;
    uint16_t pink_dark;
    uint16_t red_dark;
    // Ink & Accents
    uint16_t paper;
    uint16_t accent;        // primary instrument phosphor (LIVE trace, primary highlights)
    uint16_t dim_accent;    // muted structural accent & 0 dB floor baseline
    uint16_t secondary;     // tuned MHz & PAN trace crest
    uint16_t peak;          // peak-hold trace, peak reticle, FIND target-lock
    uint16_t fault;         // FAIL / PAUSED
    uint16_t slate;         // secondary captions, indices, axis labels
    uint16_t border;        // hairline frames & dividers
    uint16_t ok;            // boot OK indicator
    // 7-stop waterfall / thermal color wave (positions 0..255)
    obs_ramp_stop_t ramp[7];
    uint8_t find_ramp_min;  // starting ramp index for Find meter (keeps low SNR legible)
} obs_theme_t;

void obs_theme_set(uint8_t id);
uint8_t obs_theme_id(void);
const obs_theme_t *obs_theme(void);
const char *obs_theme_name(uint8_t id);

// Semantic macros reading the active theme (zero SRAM, 1-cycle pointer read)
#define OBS_VOID_INK        (obs_theme()->void_ink)
#define OBS_PANEL_DARK      (obs_theme()->panel_dark)
#define OBS_PANEL_RAISED    (obs_theme()->panel_raised)
#define OBS_TRACK_DARK      (obs_theme()->track_dark)
#define OBS_SPEC_FILL       (obs_theme()->spec_fill)
#define OBS_SPEC_FILL_PAN   (obs_theme()->spec_fill_pan)
#define OBS_SEL_GLOW        (obs_theme()->sel_glow)
#define OBS_PINK_DARK       (obs_theme()->pink_dark)
#define OBS_RED_DARK        (obs_theme()->red_dark)

#define OBS_PAPER           (obs_theme()->paper)
#define OBS_GREEN           (obs_theme()->accent)
#define OBS_DIM_GREEN       (obs_theme()->dim_accent)
#define OBS_YELLOW          (obs_theme()->secondary)
#define OBS_PINK            (obs_theme()->peak)
#define OBS_RED             (obs_theme()->fault)
#define OBS_SLATE           (obs_theme()->slate)
#define OBS_BORDER          (obs_theme()->border)
#define OBS_OK_MINT         (obs_theme()->ok)

// Big-endian helpers for fast row renderers
#define OBS_BE_VOID_INK       DISPLAY_BE(OBS_VOID_INK)
#define OBS_BE_PANEL_DARK     DISPLAY_BE(OBS_PANEL_DARK)
#define OBS_BE_TRACK_DARK     DISPLAY_BE(OBS_TRACK_DARK)
#define OBS_BE_SPEC_FILL      DISPLAY_BE(OBS_SPEC_FILL)
#define OBS_BE_SPEC_FILL_PAN  DISPLAY_BE(OBS_SPEC_FILL_PAN)
#define OBS_BE_GREEN          DISPLAY_BE(OBS_GREEN)
#define OBS_BE_DIM_GREEN      DISPLAY_BE(OBS_DIM_GREEN)
#define OBS_BE_YELLOW         DISPLAY_BE(OBS_YELLOW)
#define OBS_BE_PINK           DISPLAY_BE(OBS_PINK)
#define OBS_BE_PAPER          DISPLAY_BE(OBS_PAPER)
#define OBS_BE_BORDER         DISPLAY_BE(OBS_BORDER)
