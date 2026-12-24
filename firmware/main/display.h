// ST7789 2.8" 240x320 panel on the shared SPI bus, used in portrait
// (240 wide x 320 high, USB ports at the bottom). All calls take the bus lock
// themselves.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define DISPLAY_W 240
#define DISPLAY_H 320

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
// Portrait address mode: 0 = no mirroring, 1 = mirrored in both axes (the same
// picture turned 180 degrees). Which one is upright with the USB ports at the
// bottom is settled on the bench (main.c orientation check). Clears the screen
// and turns scrolling off.
void display_set_variant(int v);
int display_variant(void);
// Hardware vertical scroll over rows [top, top + height) of the screen. The
// rest of the screen stays fixed. Newest row at the top, older rows move down.
void display_scroll_area(int top, int height);
// Writes one row (DISPLAY_W big-endian pixels) as the new top row.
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
// Draws text with the 5x7 font, each pixel scaled to scale x scale.
// Returns the x just past the last character.
int display_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale);
