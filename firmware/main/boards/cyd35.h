// ESP32-32E 3.5" (E32R35T) board layer (Periscope Lite).
// Pins: LCDwiki "3.5inch ESP32-32E Display"
// (https://www.lcdwiki.com/3.5inch_ESP32-32E_Display, oldid 5645), the vendor
// page for this SKU. A pin is UNVERIFIED unless tagged "bench"; see the bench
// log in docs/hardware/esp32-lite-boards.md.
#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"

#define BOARD_NAME          "ESP32-32E 3.5 (E32R35T)"
#define BOARD_ID            "cyd35"
#define BOARD_PANEL_W       320
#define BOARD_PANEL_H       480
#define BOARD_LCD_NAME      "ST7796"
#define BOARD_LCD_PCLK_HZ   (80 * 1000 * 1000)   // bench 2026-12-24: clean (Live 16.5 -> 21 fps)
#define BOARD_LCD_INVERT    0            // bench 2026-12-24: 1 inverted every colour
#define BOARD_LCD_BGR       1            // check once inversion is right
#define BOARD_LCD_MIRROR_X  1            // bench 2026-12-24: unmirrored, the picture was mirrored
#define BOARD_SPI_SHARED    0
#define BOARD_HAS_PSRAM     0
#define BOARD_LED_RGB3      1            // common anode, low = on
#define BOARD_CONSOLE_UART  1            // CH340C on UART0 (vendor text conflicts; check)
#define BOARD_TOUCH_SPI     1            // XPT2046 shares the display bus

// Display + touch on HSPI's own pins. Reset is tied to EN.
#define PIN_LCD_HOST        SPI2_HOST
#define PIN_LCD_SCK         GPIO_NUM_14  // bench 2026-12-24
#define PIN_LCD_MOSI        GPIO_NUM_13  // bench 2026-12-24
#define PIN_LCD_MISO        GPIO_NUM_12  // bench 2026-12-24 (strapping pin)
#define PIN_LCD_CS          GPIO_NUM_15  // bench 2026-12-24
#define PIN_LCD_DC          GPIO_NUM_2   // bench 2026-12-24
#define PIN_LCD_BL          GPIO_NUM_27  // bench 2026-12-24, high = on
#define PIN_LCD_BL_ON       1
#define PIN_SPI_HOST        PIN_LCD_HOST // the touch device sits on this bus
#define PIN_TOUCH_CS        GPIO_NUM_33  // bench 2026-12-24 (calibrated)
#define PIN_TOUCH_IRQ       GPIO_NUM_36  // UNVERIFIED (input only), low = touched

// microSD on VSPI.
#define PIN_SD_HOST         SPI3_HOST
#define PIN_SD_SCK          GPIO_NUM_18  // bench 2026-12-24
#define PIN_SD_MOSI         GPIO_NUM_23  // bench 2026-12-24
#define PIN_SD_MISO         GPIO_NUM_19  // bench 2026-12-24
#define PIN_SD_CS           GPIO_NUM_5   // bench 2026-12-24

#define PIN_BOOT_BTN        GPIO_NUM_0   // UNVERIFIED

#define PIN_LED_R           GPIO_NUM_22  // UNVERIFIED
#define PIN_LED_G           GPIO_NUM_16  // UNVERIFIED
#define PIN_LED_B           GPIO_NUM_17  // UNVERIFIED

#define PIN_SPEAKER         GPIO_NUM_26  // UNVERIFIED, DAC out to an FM8002E amp
#define PIN_SPEAKER_EN      GPIO_NUM_4   // UNVERIFIED, low = enabled

#define PIN_BATT_ADC        GPIO_NUM_34  // UNVERIFIED
#define PIN_I2C_SCL         GPIO_NUM_25  // UNVERIFIED (I2C header)
#define PIN_I2C_SDA         GPIO_NUM_32  // UNVERIFIED
