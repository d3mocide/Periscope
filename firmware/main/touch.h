// XPT2046 resistive touch on the shared SPI bus, polled (IRQ not wired).
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

typedef struct {
    bool pressed;
    uint16_t x;   // raw 12-bit, controller X channel
    uint16_t y;   // raw 12-bit, controller Y channel
    uint16_t z;   // pressure estimate, larger = harder
} touch_sample_t;

// Requires the SPI bus to be initialised already.
esp_err_t touch_init(void);
// One polled reading; takes the bus lock itself.
esp_err_t touch_read(touch_sample_t *out);
