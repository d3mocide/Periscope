// ST7789 2.8" 240x320 panel on the shared SPI bus, used in landscape
// (320 wide x 240 high). All calls take the bus lock themselves.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define DISPLAY_W 320
#define DISPLAY_H 240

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
void display_backlight(bool on);
void display_fill(int x, int y, int w, int h, uint16_t color);
// Draws text with the 5x7 font, each pixel scaled to scale x scale.
// Returns the x just past the last character.
int display_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale);
