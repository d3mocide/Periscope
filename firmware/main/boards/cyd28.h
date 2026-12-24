// ESP32-2432S028R 2.8" CYD (Periscope Lite) board layer.
// Pins: LCDwiki "2.8inch ESP32-32E Display" (E32R28T), the nearest vendor page
// found (https://www.lcdwiki.com/2.8inch_ESP32-32E_Display, oldid 5639). It is
// not certainly the same board as Will's two-USB 2432S028R. Every pin here is
// UNVERIFIED until docs/hardware/esp32-lite-boards.md carries a bench tag.
#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"

#define BOARD_NAME          "CYD 2.8 (2432S028R)"
#define BOARD_ID            "cyd28"
#define BOARD_PANEL_W       240
#define BOARD_PANEL_H       320
#define BOARD_LCD_NAME      "ILI9341"    // vendor page: ILI9341V; read the ID on the bench
#define BOARD_SPI_SHARED    0
#define BOARD_HAS_PSRAM     0
#define BOARD_LED_RGB3      1            // common anode, low = on
#define BOARD_CONSOLE_UART  1            // CH340C on UART0
#define BOARD_TOUCH_BITBANG 1            // XPT2046 on its own pins

// Display: HSPI's own pins. Reset is tied to EN.
#define PIN_LCD_HOST        SPI2_HOST
#define PIN_LCD_SCK         GPIO_NUM_14  // UNVERIFIED
#define PIN_LCD_MOSI        GPIO_NUM_13  // UNVERIFIED
#define PIN_LCD_MISO        GPIO_NUM_12  // UNVERIFIED (strapping pin)
#define PIN_LCD_CS          GPIO_NUM_15  // UNVERIFIED
#define PIN_LCD_DC          GPIO_NUM_2   // UNVERIFIED
#define PIN_LCD_BL          GPIO_NUM_21  // UNVERIFIED, high = on
#define PIN_LCD_BL_ON       1

// XPT2046 touch on a separate bus (bit-banged; both SPI hosts are taken).
#define PIN_TOUCH_CLK       GPIO_NUM_25  // UNVERIFIED
#define PIN_TOUCH_MOSI      GPIO_NUM_32  // UNVERIFIED
#define PIN_TOUCH_MISO      GPIO_NUM_39  // UNVERIFIED (input only)
#define PIN_TOUCH_CS        GPIO_NUM_33  // UNVERIFIED
#define PIN_TOUCH_IRQ       GPIO_NUM_36  // UNVERIFIED (input only), low = touched

// microSD on VSPI.
#define PIN_SD_HOST         SPI3_HOST
#define PIN_SD_SCK          GPIO_NUM_18  // UNVERIFIED
#define PIN_SD_MOSI         GPIO_NUM_23  // UNVERIFIED
#define PIN_SD_MISO         GPIO_NUM_19  // UNVERIFIED
#define PIN_SD_CS           GPIO_NUM_5   // UNVERIFIED

#define PIN_BOOT_BTN        GPIO_NUM_0   // UNVERIFIED

// RGB LED, common anode. The vendor page gives red = IO22; check on the bench,
// this board revision may differ.
#define PIN_LED_R           GPIO_NUM_22  // UNVERIFIED
#define PIN_LED_G           GPIO_NUM_16  // UNVERIFIED
#define PIN_LED_B           GPIO_NUM_17  // UNVERIFIED

// Audio: DAC output into an FM8002E amp, enable low = on.
#define PIN_SPEAKER         GPIO_NUM_26  // UNVERIFIED
#define PIN_SPEAKER_EN      GPIO_NUM_4   // UNVERIFIED, low = enabled

#define PIN_BATT_ADC        GPIO_NUM_34  // UNVERIFIED
#define PIN_I2C_SCL         GPIO_NUM_NC  // no I2C header on this board
#define PIN_I2C_SDA         GPIO_NUM_NC
