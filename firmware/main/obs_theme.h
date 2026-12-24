// Observatory visual language palette for Periscope.
//
// Solid 16-bit RGB565 colors: retro sci-fi mystic observatory with lab
// discipline. High contrast, zero alpha, zero gradients, color augments text.
#pragma once

#include <stdint.h>
#include "display.h"

#define OBS_HEX(h) ((uint16_t)((((h) >> 8) & 0xF800u) | (((h) >> 5) & 0x07E0u) | (((h) >> 3) & 0x001Fu)))

// ---- Surfaces ----
#define OBS_VOID_INK        OBS_HEX(0x0B090D)   // primary screen & aperture ground
#define OBS_PANEL_DARK      OBS_HEX(0x151018)   // reading dock, cards, buttons, headers
#define OBS_PANEL_RAISED    OBS_HEX(0x1F1824)   // subtle raised surface / hover accent
#define OBS_TRACK_DARK      OBS_HEX(0x263528)   // dotted grids, empty bar segments, LIVE pill fill
#define OBS_SPEC_FILL       OBS_HEX(0x1B2D1E)   // solid phosphor fill under live spectrum curve
#define OBS_SPEC_FILL_PAN   OBS_HEX(0x242616)   // subtle warm olive fill under panorama curve
#define OBS_SEL_GLOW        OBS_HEX(0x241F0D)   // warm amber surface for active/toggled controls & WARN pills
#define OBS_PINK_DARK       OBS_HEX(0x2B1220)   // deep rose surface for FIND/PEAK callout pills
#define OBS_RED_DARK        OBS_HEX(0x2C1112)   // deep fault surface for PAUSED / FAIL pills

// ---- Ink & Accents ----
#define OBS_PAPER           OBS_HEX(0xF4ECD9)   // Paper Phosphor: primary text & bright ticks
#define OBS_GREEN           OBS_HEX(0xA8DF65)   // Field Green: live trace, ready, corner accents
#define OBS_DIM_GREEN       OBS_HEX(0x51763D)   // structural aperture borders, dividers, subtle ticks
#define OBS_YELLOW          OBS_HEX(0xF5D658)   // Calibration Yellow: focal tuned freq, readings, cursor
#define OBS_PINK            OBS_HEX(0xF05D9D)   // Signal Pink: peak-hold, target-lock, FIND punctuation
#define OBS_RED             OBS_HEX(0xEF514C)   // Fault Red: faults, PAUSED, warnings
#define OBS_SLATE           OBS_HEX(0x9DAF96)   // Muted Slate: axis labels, bay captions, secondary text
#define OBS_BORDER          OBS_HEX(0x4B3C49)   // Line Border: card edges, button frames, metric dividers

// Pre-swapped big-endian constants for fast row renderers (spectrum / waterfall).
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
