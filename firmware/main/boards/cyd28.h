// ESP32-2432S028R 2.8" CYD (Periscope Lite) board layer.
// Pins: LCDwiki "2.8inch ESP32-32E Display" (E32R28T), the nearest vendor page
// found (https://www.lcdwiki.com/2.8inch_ESP32-32E_Display, oldid 5639). It is
// not certainly the same board as Will's two-USB 2432S028R. Every pin here is
// UNVERIFIED unless tagged "bench"; see the bench log in
// docs/hardware/esp32-lite-boards.md.
#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"

#define BOARD_NAME          "CYD 2.8 (2432S028R)"
#define BOARD_ID            "cyd28"
#define BOARD_PANEL_W       240
#define BOARD_PANEL_H       320
#define BOARD_LCD_NAME      "ILI9341"    // vendor page: ILI9341V; the ID read returns zeros here
#define BOARD_LCD_PCLK_HZ   (40 * 1000 * 1000)   // bench 2026-12-24: 80 MHz showed artefacts
#define BOARD_LCD_INVERT    0            // bench 2026-12-24: colours right
#define BOARD_LCD_BGR       1            // bench 2026-12-24: colours right
#define BOARD_LCD_MIRROR_X  1            // bench 2026-12-24: unmirrored, the picture was mirrored
#define BOARD_SPI_SHARED    0
#define BOARD_HAS_PSRAM     0
#define BOARD_LED_RGB3      1            // common anode, low = on
#define BOARD_CONSOLE_UART  1            // CH340C on UART0
#define BOARD_TOUCH_BITBANG 1            // XPT2046 on its own pins
// Revisions differ (spec keeper's revisions guide, kept local): the values above are
// our stock board's and the first-boot check (variant.c) starts from them.
#define BOARD_VARIANT_CHECK 1
#define BOARD_LCD_ID_3WIRE  1            // 2USB boards may have no SDO on MISO; try MOSI

// Display: HSPI's own pins. Reset is tied to EN.
#define PIN_LCD_HOST        SPI2_HOST
#define PIN_LCD_SCK         GPIO_NUM_14  // bench 2026-12-24
#define PIN_LCD_MOSI        GPIO_NUM_13  // bench 2026-12-24
#define PIN_LCD_MISO        GPIO_NUM_12  // UNVERIFIED (strapping pin)
#define PIN_LCD_CS          GPIO_NUM_15  // bench 2026-12-24
#define PIN_LCD_DC          GPIO_NUM_2   // bench 2026-12-24
#define PIN_LCD_BL          GPIO_NUM_21  // bench 2026-12-24, high = on
#define PIN_LCD_BL_ON       1

// XPT2046 touch on a separate bus (bit-banged; both SPI hosts are taken).
#define PIN_TOUCH_CLK       GPIO_NUM_25  // bench 2026-12-24
#define PIN_TOUCH_MOSI      GPIO_NUM_32  // bench 2026-12-24
#define PIN_TOUCH_MISO      GPIO_NUM_39  // bench 2026-12-24 (input only)
#define PIN_TOUCH_CS        GPIO_NUM_33  // bench 2026-12-24
#define PIN_TOUCH_IRQ       GPIO_NUM_36  // UNVERIFIED (input only), low = touched

// microSD on VSPI.
#define PIN_SD_HOST         SPI3_HOST
#define PIN_SD_SCK          GPIO_NUM_18  // bench 2026-12-24
#define PIN_SD_MOSI         GPIO_NUM_23  // bench 2026-12-24
#define PIN_SD_MISO         GPIO_NUM_19  // bench 2026-12-24
#define PIN_SD_CS           GPIO_NUM_5   // bench 2026-12-24

#define PIN_BOOT_BTN        GPIO_NUM_0   // UNVERIFIED

// RGB LED, common anode (low = lit). Classic boards: red on 4. New-pattern
// (E32R28T) boards: red on 22 and 4 is the amp enable, low = on
// (revisions guide 4, 5). 22 is never driven until the LED check says so.
#define PIN_LED_R           GPIO_NUM_4   // bench 2026-12-24: red follows GPIO 4 (classic)
#define PIN_LED_R_ALT       GPIO_NUM_22  // new pattern only; UNVERIFIED (no such board here)
#define PIN_LED_G           GPIO_NUM_16  // bench 2026-12-24
#define PIN_LED_B           GPIO_NUM_17  // bench 2026-12-24

// Audio: GPIO 26 into the amp.
#define PIN_SPEAKER         GPIO_NUM_26  // bench 2026-12-24
// No amp enable pin on this board: the speaker chirps with GPIO 4 as the red LED.

// GPIO 34: the LDR on classic boards, a battery divider on new-pattern ones
// (revisions guide 6). Nothing reads it yet.
#define PIN_LDR             GPIO_NUM_34  // UNVERIFIED
#define PIN_I2C_SCL         GPIO_NUM_NC  // no I2C header on this board
#define PIN_I2C_SDA         GPIO_NUM_NC
