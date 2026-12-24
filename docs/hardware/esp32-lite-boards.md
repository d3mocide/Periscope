# Periscope Lite boards (original ESP32)

Will's boards for the Lite target, as seen in photos on 2026-12-24
(`[photos 2026-12-24]`). Only what is printed on the label or the board is
recorded here. **Pin maps are not here yet.** Take them from the vendors'
published schematics (not from the projects listed in `NOTICE`), then confirm
on the bench and tag `[bench YYYY-MM-DD]`, as was done in
[`nm-cyd-c5.md`](nm-cyd-c5.md).

The radio side for both boards is
[`../esp32-capture-mechanism.md`](../esp32-capture-mechanism.md).

## ESP32-2432S028R, 2.8" (two boards)

- **Label:** "ESP32-2.8-inch Resistor Touch", model ESP32-2432S028R,
  240×320.
- **Board:** ESP32-2432S028 silkscreen, ESP32 module, CH340C USB-serial chip,
  **two USB sockets** (micro-USB "USB1" and USB-C "USB2"), microSD slot, RGB
  LED, speaker connector P4, RST and BOOT buttons.
- **Connectors:**
  - P3: GND, IO35, IO22, IO21.
  - CN1: GND, IO22, IO27, 3.3V.
  - Serial: VIN, TX, RX, GND.
- **Display controller:** check on the bench. Boards of this model have shipped
  with different controllers (ILI9341 or ST7789), and the two-USB revision is
  one of the variants. Read the controller ID before assuming either, and
  expect colour inversion and orientation to differ.
- **One of the two is modified:**
  - It's in a printed case with a LiPo battery wired to the serial connector.
  - It has an external antenna lead soldered at the module's antenna end.
  - Levels measured on it won't match the stock board. Record which board each
    bench result came from.

## ESP32-32E 3.5" (E32R35T)

- **Label:** ESP32E_3.5inch, SKU E32R35T, driver ST7796, 320×480, TN panel,
  resistive touch (RTP).
- **Board:** "3.5" LCD Display, ESP32-32E 320x480, Resistance Touch". USB-C,
  microSD slot, RGB LED, speaker connector, RESET and BOOT buttons, and a
  **battery connector (BAT)**.
- **Connectors:**
  - SPI: IO23 (MOSI), IO19 (MISO), IO18 (SCK), IO21 (CS).
  - I2C: 3.3V, IO32 (SDA), IO25 (SCL), GND.
  - Inputs: IO35, IO39.
  - UART: RXD, TXD, GND, 5V.
- **Display:** 480×320, twice the pixels of the 2.8". It needs its own layout,
  not a scaled one.

## Bench log

- **2026-12-24, identification** `[bench 2026-12-24]` (esptool, read-only):
  - **3.5" E32R35T:** ESP32-D0WD-V3 rev 3.1, 40 MHz crystal, 4 MB flash
    (manufacturer 0xc4, device 0x6016). MAC ends `85:bc:04`. Factory app:
    ESP-IDF v4.3 "lvgl-demo". Its strings mention an ILI9341 driver, but the
    label says ST7796, so read the ID on the bench.
  - **Stock 2.8" 2432S028R:** ESP32-D0WD-V3 rev 3.1, 40 MHz crystal, 4 MB
    flash (same flash ID). MAC ends `08:7f:bc`. Factory app: an LVGL v8 build
    with no boot log.
  - The modded 2.8" was not connected.
  - Both CH340 ports corrupted `read_flash` at 921600 and at 460800 with two
    reads at once. 230400, one at a time, worked.
- **Factory backups:** `read_flash 0 ALL`, then `verify_flash`, into
  `~/periscope-backups/` (outside git):
  - `cyd35-e32r35t_68094785bc04_factory_2026-12-24.bin`, SHA-256 `df3c63fe…126eb53`
  - `cyd28-stock_d4e9f4087fbc_factory_2026-12-24.bin`, SHA-256 `c7cd0931…5125b6c6b`
- **Pin sources:** LCDwiki
  [3.5inch ESP32-32E](https://www.lcdwiki.com/3.5inch_ESP32-32E_Display)
  (oldid 5645) for the E32R35T. For the 2.8", LCDwiki has no 2432S028R page;
  the nearest vendor page is the
  [2.8inch ESP32-32E](https://www.lcdwiki.com/2.8inch_ESP32-32E_Display)
  (E32R28T, oldid 5639). Its pins are in `firmware/main/boards/cyd28.h` and
  are UNVERIFIED for the 2432S028R until bench-tagged.

## Both boards

- Original ESP32, no PSRAM on either (check at boot). The capture window
  takes 64 KiB of internal RAM.
- 2.4 GHz only (about 1.85–2.85 GHz).
