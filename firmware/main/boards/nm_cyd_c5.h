// NM-CYD-C5 board layer: pin map copied from docs/hardware/nm-cyd-c5.md.
// That file is the authority. A pin is trusted only once the table there
// carries a bench tag for it. Status here mirrors the table.
#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"

#define BOARD_NAME          "NM-CYD-C5"
#define BOARD_ID            "c5"
#define BOARD_PANEL_W       240
#define BOARD_PANEL_H       320
#define BOARD_LCD_NAME      "ST7789"
#define BOARD_LCD_INVERT    0      // bench 2026-12-23: inverting flipped every colour
#define BOARD_LCD_BGR       0
#define BOARD_SPI_SHARED    1      // display, touch and SD on one bus
#define BOARD_HAS_PSRAM     1
#define BOARD_LED_WS2812    1
#define BOARD_CONSOLE_USJ   1      // USB Serial/JTAG
#define BOARD_TOUCH_SPI     1      // XPT2046 on the shared bus

// Shared SPI bus (display + touch + SD). SPI2 is the only general-purpose
// SPI host on the ESP32-C5.
#define PIN_SPI_HOST        SPI2_HOST
#define PIN_SPI_SCK         GPIO_NUM_6   // bench 2026-12-23 (strapping pin)
#define PIN_SPI_MOSI        GPIO_NUM_7   // bench 2026-12-23 (strapping pin)
#define PIN_SPI_MISO        GPIO_NUM_2   // bench 2026-12-23

// ST7789 display. Reset is tied to board reset (no GPIO).
#define PIN_LCD_CS          GPIO_NUM_23  // bench 2026-12-23
#define PIN_LCD_DC          GPIO_NUM_24  // bench 2026-12-23
#define PIN_LCD_BL          GPIO_NUM_25  // bench 2026-12-23 (strapping pin), high = on

// XPT2046 touch, IRQ not connected: polled.
#define PIN_TOUCH_CS        GPIO_NUM_1   // bench 2026-12-23

// microSD
#define PIN_SD_CS           GPIO_NUM_10  // bench 2026-12-23

// BOOT button, active low. It is GPIO28 (the C5 boot strap), not GPIO0 as
// the second-hand pin map said: GPIO0 never changed when it was pressed.
#define PIN_BOOT_BTN        GPIO_NUM_28  // bench 2026-12-23

// Extras (P0 follow-up)
#define PIN_RGB_LED         GPIO_NUM_27  // bench 2026-12-23 (strapping pin) WS2812, GRB
#define PIN_SPEAKER         GPIO_NUM_26  // bench 2026-12-23 (strapping pin) SC8002B amp input, P1-3
#define PIN_I2C_SCL         GPIO_NUM_8   // UNVERIFIED (nothing attached to scan) CN1, also P1-2 and FPC2
#define PIN_I2C_SDA         GPIO_NUM_9   // UNVERIFIED CN1, also FPC2

// The shared bus doubles as the display and SD bus.
#define PIN_LCD_HOST        PIN_SPI_HOST
#define PIN_LCD_SCK         PIN_SPI_SCK
#define PIN_LCD_MOSI        PIN_SPI_MOSI
#define PIN_LCD_MISO        PIN_SPI_MISO
#define PIN_LCD_BL_ON       1
#define PIN_SD_HOST         PIN_SPI_HOST
