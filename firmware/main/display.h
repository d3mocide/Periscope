// SPI panel (ST7789 on the C5, ILI9341 / ST7796 on Lite; board.h). Portrait
// (USB ports at the bottom) or, with PSRAM, landscape (USB on the right), each
// in two variants turned 180 degrees from each other. All calls take the bus
// lock themselves.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#include "board.h"

#define PANEL_W       BOARD_PANEL_W   // native (portrait) width
#define PANEL_H       BOARD_PANEL_H
// widest screen row in any orientation
#if BOARD_HAS_LANDSCAPE
#define DISPLAY_MAX_W (PANEL_H > PANEL_W ? PANEL_H : PANEL_W)
#else
#define DISPLAY_MAX_W PANEL_W
#endif

// Screen size in the current orientation.
int display_w(void);
int display_h(void);
#define DISPLAY_W display_w()
#define DISPLAY_H display_h()

// RGB565 helpers
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xf8) << 8) | (((g) & 0xfc) << 3) | ((b) >> 3)))
#define COLOR_BLACK   RGB565(0, 0, 0)
#define COLOR_WHITE   RGB565(255, 255, 255)
#define COLOR_RED     RGB565(255, 0, 0)
#define COLOR_GREEN   RGB565(0, 255, 0)
#define COLOR_BLUE    RGB565(0, 0, 255)
#define COLOR_YELLOW  RGB565(255, 255, 0)
#define COLOR_CYAN    RGB565(0, 255, 255)
#define COLOR_GREY    RGB565(96, 96, 96)

// Requires the SPI bus to be initialised already.
esp_err_t display_init(void);
// Controller ID read at init (RDDID 0x04 and RDID4 0xD3, raw bytes; 0 = none).
uint32_t display_id04(void);
uint32_t display_idd3(void);
// The same two reads over MOSI in 3-wire mode (BOARD_LCD_ID_3WIRE; 0 = none).
uint32_t display_id3w04(void);
uint32_t display_id3wd3(void);
// 0x9341 (ILI9341), 0x7796 (ST7796), 0x8552 (ST7789V) found in a raw read, or 0.
uint16_t display_id_decode(uint32_t raw);
// The first controller code found in any of the four reads, or 0.
uint16_t display_controller(void);
// Panel fix (inversion, BGR colour order, column mirror). preset: before
// display_init(). set: at run time (a colour-order change recreates the panel).
void display_fix_preset(bool invert, bool bgr, bool mirror_x);
void display_fix_get(bool *invert, bool *bgr, bool *mirror_x);
esp_err_t display_set_fix(bool invert, bool bgr, bool mirror_x);
// Address mode. Portrait: variant 0 = no mirroring, 1 = mirrored in both axes
// (the same picture turned 180 degrees); which one is upright with the USB
// ports at the bottom is settled on the bench (orient.c). Landscape: axes
// swapped; variant 0 = mirror X (P0-P3, USB on the right), 1 = mirror Y.
// Clears the screen and turns scrolling off.
void display_set_mode(bool landscape, int variant);
bool display_landscape(void);
int display_variant(void);
// Scrolling area: rows [top, top + height), columns [0, width). Newest row at
// the top, older rows move down. Portrait uses the panel's hardware vertical
// scroll (width must be the full 240); landscape keeps the rows in PSRAM and
// redraws the area on each push.
void display_scroll_area(int top, int height, int width);
// Writes one row (width big-endian pixels) as the new top row.
void display_scroll_push(const uint16_t *row_be);
void display_scroll_off(void);
void display_backlight(bool on);
void display_fill(int x, int y, int w, int h, uint16_t color);
// Byte-swapped RGB565, the order the panel takes over SPI (for row callbacks).
#define DISPLAY_BE(c) ((uint16_t)(((c) >> 8) | ((c) << 8)))
// Fills a w x h region row by row: fn writes w big-endian RGB565 pixels for
// row y (0 = top of the region). Takes the bus lock; rows go out in strips.
typedef void (*display_row_fn)(int y, uint16_t *row_be, void *ctx);
void display_render(int x, int y, int w, int h, display_row_fn fn, void *ctx);
// Strip-level canvas callback: renders a whole strip [y0, y0 + strip_h) x w
// into buf_be (big-endian RGB565, stride w) before DMAing to the panel.
// Second strip so rendering overlaps the SPI transfers (+1 strip of DMA RAM).
// Called after boot: the radio's boot calibration is the C5's tightest heap.
void display_overlap_on(void);
typedef void (*display_strip_fn)(uint16_t *buf_be, int y0, int w, int strip_h, void *ctx);
void display_draw_strips(int x, int y, int w, int h, display_strip_fn fn, void *ctx);
// Draws text with the 5x7 font, each pixel scaled to scale x scale.
// Returns the x just past the last character.
int display_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale);
