// One lock for the shared SPI bus (display, touch, SD).
//
// The ESP-IDF SPI master already arbitrates single transactions between
// devices. This lock is coarser: whoever holds it owns the bus for a whole
// operation (a screen region, a touch sample, a file open/read/write/close),
// so nothing interleaves with an SD card command sequence or a half-drawn
// frame. Every access to the display, touch or SD must hold it.
// It is recursive, so a holder may call helpers that also take it.
#pragma once

#include "esp_err.h"

esp_err_t bus_lock_init(void);
void bus_lock(void);
void bus_unlock(void);
