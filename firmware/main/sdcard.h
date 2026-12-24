// microSD over SPI on the shared bus, FAT mounted at SD_MOUNT.
// Any file access under SD_MOUNT must hold the bus lock (bus_lock.h).
#pragma once

#include "esp_err.h"

#define SD_MOUNT "/sd"

// Requires the SPI bus to be initialised already.
esp_err_t sdcard_mount(void);
// Writes a test file, reads it back and compares. Takes the bus lock.
esp_err_t sdcard_selftest(void);
// Card size in MiB (0 if not mounted).
uint32_t sdcard_size_mb(void);
