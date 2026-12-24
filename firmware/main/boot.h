// Boot screen: one row per self-test with its result, a progress bar, and the
// internal RAM each step cost (logged as "boot:" lines for the heap budget).
#pragma once

#include <stdint.h>
#include "esp_err.h"

typedef enum { BOOT_OK, BOOT_FAIL, BOOT_NONE, BOOT_SKIP } boot_result_t;

// Draws the frame. n_steps sizes the progress bar.
void boot_begin(int n_steps);
// Shows a row as running and remembers the free internal heap.
void boot_step(const char *name);
// Finishes the current row: result, a short detail (may be NULL).
void boot_done(boot_result_t r, const char *detail);
// The same from an esp_err_t (ESP_OK -> OK, else FAIL with the error name).
void boot_done_err(esp_err_t err, const char *detail_ok);
// Bottom line message.
void boot_message(const char *msg, uint16_t color);
// Redraws everything (after the touch calibration screen took over).
void boot_redraw(void);
