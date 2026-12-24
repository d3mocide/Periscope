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

Other revisions of this model differ in panel wiring, LED pins and GPIO 34;
the firmware settles them on first boot (`firmware/main/variant.c`).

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

- **2026-12-24, revision check** `[bench 2026-12-24]` (first-boot display
  check and LED question, `variant.c`):
  - **Modded 2.8"** (antenna mod, MAC `8c:94:df:92:35:28`): the lite-v0.1.0
    image came up mirrored. Panel ID: 04h on MISO reads `40c0d9c0` (raw,
    not decoded); D3h and both MOSI (3-wire) reads are zero. Will picked an
    unmirrored setting in the check; the screen is right and the LED is
    the classic wiring.
  - **Stock 2.8"** (MAC `68:09:47:85:bc:04`): all four ID reads are zero, so
    the 3-wire MOSI read doesn't help here. Kept setting 7 (invert 0, BGR,
    mirror X), the board default. Upright variant 0. LED: classic, red on
    GPIO 4.
  - So two boards sold as the same 2432S028R differ in column order. The
    check settles it per board; the image stays one.

- **2026-12-24, identification** `[bench 2026-12-24]` (esptool read-only,
  then the panel ID read and Will's eyes on the screens):
  - **Stock 2.8" 2432S028R:** ESP32-D0WD-V3 rev 3.1, 40 MHz crystal, 4 MB
    flash (manufacturer 0xc4, device 0x6016). MAC ends `85:bc:04`. Factory
    app: ESP-IDF v4.3 "lvgl-demo" with an ILI9341 driver string.
  - **3.5" E32R35T:** same chip, crystal and flash ID. MAC ends `08:7f:bc`.
    Factory app: an LVGL v8 build with no boot log.
  - **Correction:** the first log of this entry had these two MACs the wrong
    way round. Flashing the "2.8"" build onto `08:7f:bc` lit nothing (wrong
    backlight pin), and its panel answered RDID4 (D3h) with `00 3b cb 00`.
    That is `00 77 96` shifted one bit by the read's dummy clock, an ST7796.
    So `08:7f:bc` is the 3.5". The backups are renamed to match (below).
  - The modded 2.8" was not connected. Every result here is from the stock 2.8".
  - Both CH340 ports corrupted `read_flash` at 921600 and at 460800 with two
    reads at once. 230400, one at a time, worked. 460800 writes are fine.
  - Opening the 2.8"'s port resets the board, even with DTR and RTS held
    low. The 3.5"'s port usually doesn't.
- **Factory backups:** `read_flash 0 ALL`, then `verify_flash`, into
  `~/periscope-backups/` (outside git), named by MAC:
  - `cyd28-stock_68094785bc04_factory_2026-12-24.bin`, SHA-256 `df3c63fe…126eb53`
  - `cyd35-e32r35t_d4e9f4087fbc_factory_2026-12-24.bin`, SHA-256 `c7cd0931…5125b6c6b`
- **Pin sources:** LCDwiki
  [3.5inch ESP32-32E](https://www.lcdwiki.com/3.5inch_ESP32-32E_Display)
  (oldid 5645) for the E32R35T. For the 2.8", LCDwiki has no 2432S028R page;
  the nearest vendor page is the
  [2.8inch ESP32-32E](https://www.lcdwiki.com/2.8inch_ESP32-32E_Display)
  (E32R28T, oldid 5639). Pins carry a bench tag in
  `firmware/main/boards/<board>.h` once checked.
- **2026-12-24, first Periscope Lite bring-up** `[bench 2026-12-24]`:
  - **2.8", working by eye or by log:**
    - Display: SCK 14, MOSI 13, CS 15, DC 2 and backlight 21 (high = on).
      Settings: ILI9341 path, BGR, no inversion, X mirrored.
    - Bit-banged touch: CLK 25, MOSI 32, MISO 39, CS 33. Calibration
      completed.
    - SD on VSPI: SCK 18, MOSI 23, MISO 19, CS 5. A 16 GB card mounted, with
      a write and read-back.
    - LED: red 22, green 16, blue 17 lit in order.
    - Speaker: GPIO 26 with the amp enable on GPIO 4 low. It chirped.
  - **2.8" LED correction (same day):**
    - Red is **GPIO 4**, not the vendor page's IO22.
    - Symptom: red stayed lit, because the firmware drove GPIO 4 low as an
      "amp enable".
    - `pin 4 1` turned it off.
    - Afterwards: R, G, B lit in order, then off. The speaker still chirps
      with no enable pin, so the board has none.
  - **2.8", not checked yet:**
    - Display MISO (GPIO 12): the ID reads were all zeros.
    - The IRQ pin (36), BOOT (0) and battery ADC (34).
  - **3.5", working:**
    - Display on the same pins as the 2.8", with backlight 27. Settings:
      ST7796, no inversion (1 inverted every colour), BGR, X mirrored.
    - Display MISO (12): the ID read returned the ST7796 ID.
    - SD mounted, with a write and read-back.
  - **3.5", touch:** on the display bus with CS 33. Calibration completed
    and the 320x480 layout hits its buttons.
  - **3.5", not checked yet:** LED and speaker (not watched), the IRQ pin,
    BOOT and battery.
  - **Panel clock:** the ESP32 only offers 80, 40 or 26.7 MHz here.
    - 3.5" at 80 MHz is clean: Live 16.5 -> 20.9 fps, draw 54 -> 40 ms.
    - 2.8" at 80 MHz showed artefacts, so it stays at 40.
  - **3.5" with the 320x480 layout:** Live 20.9 fps at 40 MS/s (draw 40 ms
    per frame, now mostly rendering), Panorama 2.4 11.7 sweeps/s (before the
    clock change), Find 25 fps.
  - Free internal RAM after Wi-Fi, display, SD, DSP and console init
    (open question 6): **2.8" 224,992 B** (largest block 73,728 B);
    **3.5" 221,228 B**. The capture window is reserved out of this.
  - Scanner on the 2.8", all modes running with no capture failures:
    - Live: 36 fps at 40 and 80 MS/s, avg 8. Each frame is 98 µs capture,
      5.4 ms DSP, 20.7 ms draw.
    - Panorama 2.4: 18.9 sweeps/s (18 LOs at 16 MS/s).
    - Panorama 2.4W: 5.8 sweeps/s (108 LOs, 2210–2850 MHz).
    - Find: 45 fps.
    - An off-channel tune is about 0.42 ms.

## Both boards

- Original ESP32, no PSRAM on either (check at boot). The capture window
  takes 64 KiB of internal RAM.
- 2.4 GHz only (about 1.85–2.85 GHz).
