// Small 5x7 bitmap font, drawn for Periscope. Covers ASCII 0x20-0x5F;
// lowercase letters are shown as capitals, other characters as '?'.
#pragma once

#include <stdbool.h>

#define FONT_W 5
#define FONT_H 7

// True if pixel (col, row) of character c is set.
bool font5x7_pixel(char c, int col, int row);
