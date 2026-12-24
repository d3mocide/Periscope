// Board extras: WS2812 RGB LED, speaker amp tone, I2C bus scan (CN1).
#pragma once

#include <stdint.h>
#include "esp_err.h"

esp_err_t rgb_led_init(void);
esp_err_t rgb_led_set(uint8_t r, uint8_t g, uint8_t b);
// 2.8" new-pattern boards: red on the alternate pin, amp enable on the classic red pin.
void rgb_led_use_alt(void);

esp_err_t speaker_init(void);
// Square-wave tone; blocks for ms (yields while it plays).
void speaker_beep(uint32_t freq_hz, uint32_t ms);
// Starts a square-wave tone and returns at once; 0 stops it.
void speaker_tone(uint32_t freq_hz);

// Probes 0x08-0x77 on CN1. Fills found[] (up to max), returns the count, or -1 on error.
int i2c_scan(uint8_t *found, int max);
