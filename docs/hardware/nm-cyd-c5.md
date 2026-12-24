# NM-CYD-C5 hardware notes

**Status: partly bench-verified (2026-12-23).** Pins tagged `[bench 2026-12-23]`
were checked on our board with the P0 firmware; untagged pins are still
unverified. Still unverified: GPS 4/5 (no GPS fitted), I²C 8/9 (scanned 2026-12-23
with internal pull-ups, nothing attached, 0 devices, so no evidence either way),
GPIO0's use. Every pin below comes second-hand from the CYM
project's `NM-CYD-C5-pinmap.md`
(https://github.com/JimGat/CYM, read 2026-12-23). That file says it was
cross-checked against the vendor's `User_Setup-NM-CYD-C5.h`. The vendor repo it
cites (`github.com/RockBase-iot/NM-CYD-C5`) returned "not found" on 2026-12-23.
Each pin is promoted to "bench-verified" only after it is checked on our own
board; until then this file is not an authority for pin constants.

## Our board (bench 2026-12-23)

- Silkscreen: **NM-CYD-C5**, RockBase / NM logos, and an older
  **ESP32-2432S028** label on the PCB. Display flex marked **TPM408-2.8**.
- Module ESP32-C5-WROOM-1. esptool: **ESP32-C5HR8, revision v1.0**, 48 MHz
  crystal, 8 MB PSRAM in the chip package (AP_3v3), 16 MB flash
  (manufacturer 0x46, device 0x4018). MAC 38:44:be:28:52:14.
- USB-C **USB3** (upper, next to the P5 connector) is native USB-Serial/JTAG;
  USB-C **USB1** ("USB-UART") goes through the CH340 (U6). Bring-up used USB3:
  flashing and logs work there.
- Silkscreen pin labels: P5 = VIN / RX / TX / GND; CN1 = 3.3V / IO9 / IO8 /
  GND; P1 = IO4 / IO8 / IO26 / GND. These agree with the table below (labels
  only, not signal checks).
- Factory flash: OTA layout (nvs, otadata, app0 / app1 1280K each, spiffs
  1408K, coredump). Backup kept outside git, verified against the chip.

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
| 0 | — | **Not the BOOT button** `[bench 2026-12-23]`: no edge when BOOT was pressed. Use unknown; check before relying on it as free |
| 1 | Touch CS | `[bench 2026-12-23]` XPT2046 answers; 4-point calibration fit, worst residual 2.4 px |
| 2 | SPI MISO | shared. `[bench 2026-12-23]` SD read-back and touch readings |
| 3 | — | unassigned |
| 4 | GPS RX (P5), P1-1 | LP-UART |
| 5 | GPS TX (P5) | LP-UART |
| 6 | SPI SCK | shared; strapping pin. `[bench 2026-12-23]` display, touch, SD |
| 7 | SPI MOSI | shared; strapping pin. `[bench 2026-12-23]` display, touch, SD |
| 8 | I²C SCL (CN1), P1-2, FPC2 | |
| 9 | I²C SDA (CN1), FPC2 | |
| 10 | SD CS | `[bench 2026-12-23]` SDHC 14.9 GB mounted at 20 MHz, file written and read back |
| 11–14 | USB-JTAG / UART0 | keep free |
| 15 | — | unassigned |
| 16–20, 22 | flash / PSRAM | never use |
| 21 | — | unassigned |
| 23 | Display CS | `[bench 2026-12-23]` panel draws with SD and touch on the same bus |
| 24 | Display DC | `[bench 2026-12-23]` |
| 25 | Display backlight | strapping pin. `[bench 2026-12-23]` high = on, low = off |
| 26 | Speaker amp input, P1-3 | strapping pin. `[bench 2026-12-23]` LEDC square wave (25 % duty, 660–1320 Hz) audible from a speaker on the 2-pin "Speak" header |
| 27 | WS2812 LED | strapping pin. `[bench 2026-12-23]` RMT at 10 MHz, GRB order, single LED; red/green/blue/white/off all correct |
| 28 | **BOOT button** | strapping pin (C5 boot mode). `[bench 2026-12-23]` active low, clean edges |

Display reset is tied to the board reset, not a GPIO (unverified; P0 uses
the panel's software reset).

**Panel settings that work** `[bench 2026-12-23]`: ST7789, landscape 320×240
with swap-XY and mirror-X, RGB order, **colour inversion off** (inversion on
showed every colour as its complement), 40 MHz SPI.

**Orientation** (Will, 2026-12-24): in that landscape view the two USB-C ports
are on the **right** edge. The product UI is portrait, 240×320, with the USB
ports at the bottom. That is the panel's native address order (no swap) with
either no mirroring or mirroring in both axes. Which of the two is upright is
settled by a one-tap check on first boot and saved in NVS (`orient_up`). The
touch mapping is derived from the landscape calibration, so the tap is a fair
test. Not yet confirmed by eye.

**Touch** `[bench 2026-12-23]`: raw range about 430–3630 on both channels. The
axes are swapped against the landscape screen (screen X follows the
controller's Y channel); the affine calibration absorbs this.

## What this means for Periscope

- **Dump-engine capture (§2–§10 of the spec)** needs no pins. It works on this
  board as-is.
- **The PARLIO path** needs 8 pads that toggle at up to 40 MHz with nothing
  attached. The only clean candidates are 3, 15, 21 (unassigned), 4 and 5 (only
  without GPS), and 8 and 9 (only with CN1 empty). That is 7. GPIO26 drives the
  speaker amp and would put noise into it. So PARLIO either costs GPS, or runs
  4 lines wide (2+2 bits), or waits for the backpack design. Decision deferred
  ([D-4](../DECISIONS.md)).
  **Bench 2026-12-23:** GPIO0 is not the BOOT button (that is GPIO28). If
  GPIO0 turns out to be unconnected it would be an eighth candidate. Not
  checked yet: it needs a continuity check or a loopback test.
- **Waterfall drawing:** the ST7789 has hardware vertical scrolling, so a
  waterfall can scroll by updating a register and drawing one new line per
  frame instead of redrawing the screen. In use since 2026-12-24: the portrait
  UI scrolls rows 120–271 (VSCRDEF/VSCRSADD). The draw time went from 40 ms
  to 15 ms per frame. Whether it looks right on the panel isn't confirmed by
  eye yet.
- **The shared SPI bus** (display, touch, SD) needs one lock and a clear owner.
  Oscilla's deck learned this the hard way.
