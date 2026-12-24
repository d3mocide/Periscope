# NM-CYD-C5 hardware notes

**Status: UNVERIFIED.** Every pin below comes second-hand from the CYM
project's `NM-CYD-C5-pinmap.md`
(https://github.com/JimGat/CYM, read 2026-12-23). That file says it was
cross-checked against the vendor's `User_Setup-NM-CYD-C5.h`. The vendor repo it
cites (`github.com/RockBase-iot/NM-CYD-C5`) returned "not found" on 2026-12-23.
Each pin is promoted to "bench-verified" only after it is checked on our own
board; until then this file is not an authority for pin constants.

## Board

| Part | Spec |
|---|---|
| Module | ESP32-C5-WROOM-1 (single RISC-V core, 240 MHz) |
| Memory | 16 MB flash, 8 MB PSRAM, 384 KB SRAM |
| Display | 2.8" ST7789, 240×320, SPI |
| Touch | XPT2046 resistive, SPI, IRQ not connected (poll) |
| Storage | microSD, SPI |
| USB | two USB-C: CH340 UART and native USB |
| Other | WS2812 LED, SC8002B mono amp + speaker header, GPS connector (P5), I²C connector (CN1), P1 header, FPC2 12-pin |

The display, touch and SD **share one SPI bus**.

## Pins (unverified)

| GPIO | Use | Notes |
|---|---|---|
| 0 | BOOT button | |
| 1 | Touch CS | |
| 2 | SPI MISO | shared |
| 3 | — | unassigned |
| 4 | GPS RX (P5), P1-1 | LP-UART |
| 5 | GPS TX (P5) | LP-UART |
| 6 | SPI SCK | shared; strapping pin |
| 7 | SPI MOSI | shared; strapping pin |
| 8 | I²C SCL (CN1), P1-2, FPC2 | |
| 9 | I²C SDA (CN1), FPC2 | |
| 10 | SD CS | |
| 11–14 | USB-JTAG / UART0 | keep free |
| 15 | — | unassigned |
| 16–20, 22 | flash / PSRAM | never use |
| 21 | — | unassigned |
| 23 | Display CS | |
| 24 | Display DC | |
| 25 | Display backlight | strapping pin |
| 26 | Speaker amp input, P1-3 | strapping pin |
| 27 | WS2812 LED | strapping pin |
| 28 | — | strapping pin |

Display reset is tied to the board reset, not a GPIO.

## What this means for Periscope

- **Dump-engine capture (§2–§10 of the spec)** needs no pins. It works on this
  board as-is.
- **The PARLIO path** needs 8 pads that toggle at up to 40 MHz with nothing
  attached. The only clean candidates are 3, 15, 21 (unassigned), 4 and 5 (only
  without GPS), and 8 and 9 (only with CN1 empty). That is 7. GPIO26 drives the
  speaker amp and would put noise into it. So PARLIO either costs GPS, or runs
  4 lines wide (2+2 bits), or waits for the backpack design. Decision deferred
  ([D-4](../DECISIONS.md)).
- **Waterfall drawing:** the ST7789 has hardware vertical scrolling, so a
  waterfall can scroll by updating a register and drawing one new line per
  frame instead of redrawing the screen. Verify on the panel.
- **The shared SPI bus** (display, touch, SD) needs one lock and a clear owner.
  Oscilla's deck learned this the hard way.
