# ESP32-2432S028R ("CYD 2.8") revisions

Answers the implementer's spec request of 2026-12-24 for one `cyd28` image
that works out the board revision at run time. Written by the spec-author
session. Nothing here comes from ESP-SDR, ESPsoup, C5VRX or CYM. Every source
below is public board documentation, a controller datasheet, or our bench.

**The rule for this file:** only rows tagged `[bench …]` were measured on a
board we own. Everything else is second-hand, so treat it as **UNVERIFIED**
until a bench result says otherwise. Where sources disagree, both sides are
given.

## Source tags

| Tag | Source |
|---|---|
| `[bench 2026-12-24]` | Our stock two-USB 2432S028R, MAC `…85:bc:04`. See [`esp32-lite-boards.md`](esp32-lite-boards.md). |
| `[CYD repo]` | witnessmenow/ESP32-Cheap-Yellow-Display (MIT): `PINS.md`, `cyd.md`, `ADDONS.md`, `TROUBLESHOOTING.md`, `DisplayConfig/User_Setup.h`, `DisplayConfig/CYD2USB/User_Setup.h` |
| `[sunton defs]` | rzeldent/platformio-espressif32-sunton: README board table, and board files `esp32-2432S028R.json` (v1), `esp32-2432S028Rv2.json`, `esp32-2432S028Rv3.json`, `JC2432W328C.json` |
| `[atomic14]` | atomic14.com board page for the ESP32-2432S028R |
| `[mischianti]` | mischianti.org "ESP32-2432S028 (Cheap Yellow Display)" pinout article |
| `[LCDwiki E32R28T]` | lcdwiki.com "2.8inch ESP32-32E Display" (ILI9341V) and "2.8inch ESP32-32E-7789" (ST7789P3), both edited December 2025 |
| `[forum 2025-12]` | Arduino Forum "New pattern of the Cheap Yellow Display (CYD)", 22 Dec 2025 |
| `[GFX #414]` | moononournation/Arduino_GFX discussion 414, "Colour issues with ESP32-2432S028R (2USB variant)" |
| `[ILI9341 ds]` | Ilitek ILI9341 datasheet V1.11 |
| `[ST7789V ds]` | Sitronix ST7789V datasheet V1.3 |
| `[Espressif]` | ESP32 datasheet / technical reference (strapping and input-only pins) |

## 1. The revisions and how to tell them apart by eye

The name "ESP32-2432S028R" is printed on several different boards. The USB
sockets are a hint, but they don't settle which display controller is fitted
(see 2.1).

| Revision | By eye | Display controller (claimed) |
|---|---|---|
| **v1, micro-USB only** | One micro-USB socket. `[CYD repo]` `[sunton defs]` | ILI9341 `[CYD repo]` `[sunton defs]` `[atomic14]` |
| **v2, USB-C only** | One USB-C socket. `[sunton defs]` | ILI9341 with a different vendor init sequence `[sunton defs]`. No second source. |
| **v3, "2USB" / "CYD2USB"** | Micro-USB "USB1" and USB-C "USB2". `[CYD repo]` `[photos 2026-12-24]` | ST7789 `[CYD repo]` `[sunton defs]` `[atomic14]` `[GFX #414]`, **but ours behaves like an ILI9341** (2.1). Some boxes are marked "7789". `[sunton defs]` `[GFX #414]` |
| **"New pattern" 2.8" ESP32-32E** (LCDwiki SKUs E32R28T and the -7789 version) | Parts moved around compared with the classic board. BOOT and RESET are in new places, so cases for the classic board don't fit. No light sensor. Has a battery connector and a PWM-dimmable backlight. Black and red PCBs have also been seen. `[forum 2025-12]` | ILI9341V or ST7789P3, sold as two versions. `[LCDwiki E32R28T]` |
| **Capacitive 2.8"** | No "2432S028C" was found in any source except one passing mention in `[atomic14]`. The capacitive 2.8" that is documented is a different product: Guition **JC2432W328C** ("W", not "S"). `[sunton defs]` | ST7789, CST816S touch `[sunton defs]` |

Where to look on the board:
- The model number is printed in gold on the back of the display, next to the
  speaker connector. `[CYD repo]`
- On the two-USB board, the USB-C socket has no CC resistors, so a USB-C to
  USB-C cable won't power it. Use a USB-A to USB-C cable. `[CYD repo]` `[atomic14]`
- Our two-USB board: CH340C USB-serial chip, connectors P3, CN1, the serial
  connector, and P4 for the speaker. `[photos 2026-12-24]`

## 2. Display

### 2.1 Controller

- **Claimed:** v1 and v2 use ILI9341; v3 (2USB) uses ST7789 (table above).
- **Our two-USB board `[bench 2026-12-24]`:**
  - The factory app's driver string was ILI9341.
  - Colours are right on the ILI9341 path with BGR, no inversion and X
    mirrored.
  - Every ID read came back as zeros, so the controller has not been confirmed
    by register.
  - So "two USB sockets" does **not** mean ST7789. Don't use the USB layout to
    choose the controller.
- **Not proof either way:** both controllers accept the same basic commands
  (2.4), so a panel that "looks right" on one path could still be the other
  chip. An ST7789 usually shows up as colours inverted on a non-inverted init.
  `[CYD repo]` `[atomic14]`
- **Settings each source gives for v3:**
  - `[CYD repo]`: ST7789, BGR, inversion off. Its notes also say "the colours
    are inverted", fixed with `invertDisplay(1)`.
  - `[sunton defs]` v3: ST7789, RGB, no mirroring, no inversion setting.
  - `[atomic14]`: inversion needed.
  - The sources disagree, so the first-boot check you planned is the right
    tool here.

### 2.2 Pins

| Signal | v1 | v2 | v3 (2USB) | New pattern | Ours `[bench 2026-12-24]` |
|---|---|---|---|---|---|
| SCK | 14 | 14 | 14 | 14 | 14 |
| MOSI | 13 | 13 | 13 | 13 | 13 |
| MISO | 12 | 12 | **not connected** `[sunton defs]` | 12 | 12 in firmware; reads return zeros |
| CS | 15 | 15 | 15 | 15 | 15 |
| DC | 2 | 2 | 2 | 2 | 2 |
| Reset | none: tied high or to EN | | | EN | none |
| Backlight | 21, high = on | 21 | 21 | 21, high = on, PWM-dimmable | 21, high = on |

Sources: v1 from `[CYD repo]` `[sunton defs]` `[mischianti]`; v2 and v3 from
`[sunton defs]`, plus `[CYD repo]` for v3 (CYD2USB, same pins as v1); new
pattern from `[LCDwiki E32R28T]`.

- **Bus:** display, touch and SD are on three separate buses. `[CYD repo]`
  `[atomic14]` `[bench 2026-12-24]`
- **SPI mode:** ILI9341 in mode 0 and ST7789 in mode 3. `[sunton defs]`
- **MISO on the two-USB board:** our zero reads agree with `[sunton defs]`
  marking it not connected. Plan for **no readable ID on the 2USB board**.
  - Another possibility (UNVERIFIED): read back over MOSI as a 3-wire bus, see 9.2.

### 2.3 Panel defaults (orientation)

| Source | Order | Mirror X | Mirror Y | Swap XY |
|---|---|---|---|---|
| `[sunton defs]` v1, v2 | BGR | true | false | false |
| `[sunton defs]` v3 | RGB | false | false | false |
| `[bench 2026-12-24]` ours | BGR | true | (firmware setting) | (firmware setting) |

- **Native size:** 240 wide × 320 tall (portrait). `[CYD repo]`
- **Which edge the USB sits on:** no source says which native orientation
  puts the USB at the bottom. Record it from the bench as the implementer's
  current MADCTL value, then derive the other revisions from it. Changing
  mirror or swap is a MADCTL change; the bits are listed in 2.4.

### 2.4 Commands and ID reads (datasheets)

**Commands both chips share** `[ILI9341 ds]` `[ST7789V ds]`:

| Command | Code |
|---|---|
| Sleep Out | 11h |
| Inversion Off / On | 20h / 21h |
| Display On | 29h |
| Memory Access Control (MADCTL) | 36h |
| Pixel Format (COLMOD) | 3Ah |

MADCTL bits are the same in both: MY = D7, MX = D6, MV = D5, ML = D4,
BGR = D3. One minimal init using only these commands can therefore drive the
first-boot test pattern on either chip, with no init sequence specific to
either chip. (The ST7789's own power settings are still needed for the best
image.)

**Expected ID-read results:**

| Read | ILI9341 `[ILI9341 ds]` | ST7789V `[ST7789V ds]` | ST7796 `[bench 2026-12-24]` (3.5") |
|---|---|---|---|
| **04h, RDDID** | Dummy, then ID1, ID2, ID3. The values are set by the module maker; the datasheet gives none. | Dummy, then ID1, ID2, ID3. | — |
| **DAh / DBh / DCh** (read ID1, ID2, ID3) | — | Defaults **85h / 85h / 52h**. Each read has a dummy first. | — |
| **D3h, RDID4** | Dummy, then **00h, 93h, 41h** (version, then model "9341"). Needs EXTC high. | No such command in the datasheet. | `00 3b cb 00`, which is `00 77 96` shifted by one dummy clock |
| **09h** | Status read. Not an ID; don't use it for detection. | Status read. | — |

- In a serial read, the "dummy" is a single clock, not a whole byte. That is
  why our 3.5" ID came back shifted by one bit. `[bench 2026-12-24]`
- **ST7789P3** (the new-pattern -7789 board) is a different part from
  ST7789V. Its ID values are not in the datasheet above. UNVERIFIED.

## 3. Touch

| Variant | Controller | Pins |
|---|---|---|
| All resistive revisions (v1, v2, v3, new pattern) | XPT2046 on its own SPI bus | CLK 25, MOSI (DIN) 32, MISO (DOUT) 39, CS 33, IRQ 36 |
| Capacitive JC2432W328C (a different product) | CST816S over I2C | SDA 33, SCL 32, INT 21, RST 25. I2C address not given; probably 0x15, UNVERIFIED. |

Sources:
- Resistive pins: `[CYD repo]` `[sunton defs]` `[LCDwiki E32R28T]`. CLK,
  MOSI, MISO and CS are confirmed on our board `[bench 2026-12-24]`.
- IRQ 36 is not yet checked on our board.
- Capacitive: `[sunton defs]` (its README table says "SPI", but the board file
  configures I2C).

## 4. RGB LED

| Variant | Red | Green | Blue | Polarity |
|---|---|---|---|---|
| Classic 2432S028R (v1–v3) | **4** | 16 | 17 | Active low (common anode) |
| New pattern E32R28T | **22** | 16 | 17 | Active low |

Sources:
- Classic: `[CYD repo]` `[sunton defs]` `[mischianti]`. Confirmed on our board
  `[bench 2026-12-24]`: GPIO 4 low turns red on.
- New pattern: `[LCDwiki E32R28T]`.

The "vendor page" that gave IO22 is the **new-pattern board's** page, which is
why it doesn't match ours. That is the main pin difference between the two
families (see 10).

## 5. Speaker

| Variant | Pin | Amp | Amp enable |
|---|---|---|---|
| Classic 2432S028R | 26 (DAC) | 8002-class: PAM8002A `[mischianti]` or FM8002A `[sunton defs]` | **None** `[bench 2026-12-24]` |
| New pattern E32R28T | 26 (DAC) | — | **GPIO 4, low = on** `[LCDwiki E32R28T]` |

The speaker plugs into P4 (26 and GND). `[mischianti]`

## 6. SD card, light sensor and battery

**SD card**, the same on every revision:
- Pins: CS 5, MOSI 23, SCK 18, MISO 19. `[CYD repo]` `[sunton defs]`
  `[LCDwiki E32R28T]`
- Our board uses VSPI (SPI3), mounted and checked. `[bench 2026-12-24]`
- On the new-pattern board, the SD bus is shared with its SPI expansion
  connector. `[LCDwiki E32R28T]`

**GPIO 34 means a different thing on each family:**
- **Classic:** light sensor (LDR) on GPIO 34. `[CYD repo]` `[sunton defs]`
  `[mischianti]`
- **New pattern:** battery-voltage ADC on GPIO 34, and no LDR.
  `[LCDwiki E32R28T]` `[forum 2025-12]`
- **Fix needed:** `cyd28.h` currently labels 34 as `PIN_BATT_ADC`. On the
  classic board it is the LDR.

**Battery:**
- **Classic:** no battery circuit. `[atomic14]` says "Battery: No";
  `[sunton defs]` lists a 2-pin battery JST, unexplained.
- **Our modded board:** its LiPo is wired to the serial connector's VIN
  `[photos 2026-12-24]`, so there is no battery reading on that board.
- **New pattern:** 1.25 mm 2-pin connector for a 3.7 V cell, with an onboard
  charger (290 mA). `[LCDwiki E32R28T]`

## 7. Exposed connector pins (classic 2432S028R)

| Connector | Pins | Notes |
|---|---|---|
| P3 | GND, 35, 22, 21 | 35 is input only, with no internal pull-up. 21 is the backlight, so don't use it. `[CYD repo]` `[Espressif]` |
| CN1 | GND, 22, 27, 3V3 | The I2C header. 22 is on both P3 and CN1 (the same net). `[CYD repo]` `[mischianti]` |
| Serial (P1) | VIN, TX (1), RX (3), GND | UART0: the console and the flasher. `[CYD repo]` `[mischianti]` |
| P4 | 26, GND | Speaker |

- **Free I2C:** 22 and 27 on CN1.
  - Which one is SDA: `[CYD repo]` ADDONS used 22 = SDA and 27 = SCL;
    `[mischianti]` says 22 = SCL and 27 = SDA.
  - It's our choice, but pick one and write it down.
  - `[CYD repo]` says no external pull-ups were needed for its add-on.
    UNVERIFIED for others.
- **GPS:**
  - A GPS that only sends NMEA needs one ESP input: use **35** (input only
    suits it).
  - That leaves 22 and 27 free for I2C at the same time.
  - If the GPS needs configuring, its RX needs a free output, and there isn't
    one beyond 22 and 27.
- **Freeing pins:** with the SD card unused, 5, 18, 19 and 23 become free.
  `[CYD repo]`
- **New pattern board:** it has a separate I2C connector and an SPI expansion
  connector. Its pins are on the LCDwiki page and not reproduced here. Confirm
  them on the bench if one turns up.

## 8. Radio side

- **Ours `[bench 2026-12-24]`:** ESP32-D0WD-V3 rev 3.1, 40 MHz crystal,
  4 MB flash (manufacturer 0xc4, device 0x6016).
- **Sources:** an ESP32-WROOM-32 module with 4 MB flash `[atomic14]`
  `[mischianti]` `[sunton defs]`. No source lists another chip, another
  crystal, or PSRAM.
- **Antenna:**
  - The PCB trace antenna on the module is stock.
  - No source here describes a standard IPEX version or the usual antenna mod.
  - Our modded board has an external lead soldered at the antenna end
    `[photos 2026-12-24]`. Its levels won't compare with the stock board.
- **What the image should check at boot** (both are register reads, so safe):
  - chip package and revision from eFuse;
  - flash size from the flash ID.
  - Warn on anything other than D0WD with 4 MB.
- **The capture mechanism:** the same on every revision. It depends on the
  chip, not the board.

## 9. Run-time detection

### 9.1 What can be read without driving a contested pin

All of these are inputs or plain register reads.

1. **eFuse chip ID and flash ID.** Rules out wrong-chip boards.
2. **Panel ID over MISO (GPIO 12).** On our boards 12 is always an input on
   the ESP side, so this is safe.
   - A real `00 93 41` on D3h means ILI9341. `85 85 52` on DAh/DBh/DCh means
     ST7789V.
   - All zeros or all ones means MISO isn't connected, as expected on 2USB
     boards. Fall through to the test pattern.
   - Caution: 12 is the flash-voltage strap `[Espressif]`. Never enable a
     pull-**up** on it before reset, and never leave anything driving it high
     at reset.
3. **GPIO 34 behaviour:**
   - LDR (classic): the reading moves when the screen is covered.
   - Battery divider (new pattern): steady, or near zero with no cell.
   - Weak evidence. Only use it to confirm a choice.
4. **XPT2046 present:** it answers a conversion on CLK 25, MOSI 32, CS 33,
   MISO 39. Every resistive revision has it, so this confirms resistive but
   doesn't separate v1, v2 and v3.

### 9.2 Probes worth one bench try (UNVERIFIED)

- **3-wire ID read over MOSI (13).**
  - Both datasheets describe a serial mode in which the panel drives the data
    line for reads. `[ILI9341 ds]` `[ST7789V ds]`
  - Whether these panels are strapped for that mode is unknown.
  - If they aren't, the line simply floats. The ESP must release 13 (input)
    before the read clocks.
  - This might give an ID on 2USB boards where MISO is missing.
- **New pattern versus classic, by eye:**
  1. Drive GPIO 4 low and ask "is the LED red?". GPIO 4 is safe to drive on
     both (5).
  2. Yes: classic board. No (no red, the amp is enabled and silent): new
     pattern.
  3. Only then touch GPIO 22.

### 9.3 Suggested order for the first-boot check

1. Read the eFuse and flash ID.
2. Bring up the backlight on 21.
   - Every resistive revision uses 21 for the backlight.
   - Only the capacitive product doesn't (see 10). Leave it out of this image.
3. Try the panel ID on 12, then on 13 in 3-wire mode.
4. If the ID is found, set the controller from it. Then show the test pattern
   for inversion, BGR and mirroring only.
5. If there is no ID, use the minimal shared init (2.4) and show the test
   pattern.
   - Suggested pattern: red, green and blue bars, plus a white and a black
     patch, plus an arrow pointing to the USB edge.
     - Inverted colours swap black and white.
     - BGR swaps red and blue.
     - The arrow shows mirroring.
   - Cycle "next" through the four settings: inversion × RGB/BGR.
6. Do the LED question (9.2) before using GPIO 22.
7. Save the answers in NVS, keyed by the MAC, so a different board in the
   same image asks again.

## 10. Pin conflicts between revisions

| GPIO | Classic 2432S028R | New pattern E32R28T | Capacitive JC2432W328C | Risk if guessed wrong |
|---|---|---|---|---|
| **21** | Backlight out | Backlight out | **Touch INT: the CST816S drives it** | Driving 21 on the capacitive board fights its touch chip's output. **This is why the capacitive board can't share the `cyd28` image.** It needs its own image or flasher choice. |
| **27** | Free on CN1 (user I2C or GPS) | — | Backlight out | Driving 27 as a backlight on a classic board can fight whatever the user wired to CN1. |
| **22** | Free on P3 and CN1 | Red LED out | — | Driving 22 on a classic board can fight a user's I2C or GPS. Don't drive it until the board is known (9.2). |
| **4** | Red LED, low = on | Amp enable, low = on | — | Both are high-impedance loads, so no damage. The wrong guess only gives a lit LED or a muted speaker. |
| **34** | LDR (input) | Battery ADC (input) | — | Input only `[Espressif]`. Safe, but the reading means something else. |
| **25, 32, 33** | XPT2046 CLK, DIN, CS (inputs on the XPT side) | Same | Touch RST, SCL, SDA | Driving SDA push-pull on the capacitive board can briefly fight an ACK. It is another reason to keep that board out of this image. |
| **12** | Panel MISO (input) | Panel MISO | Panel MISO | It's the flash-voltage strap `[Espressif]`. If anything holds it high at reset, the board won't boot. Keep it an input. |
| **2, 15, 5, 0** | DC, LCD CS, SD CS, BOOT | Same | DC and CS the same | Strapping pins `[Espressif]`. Their roles are the same on every revision, so there is no revision conflict, but keep them out of user headers. |
| **35, 36, 39** | P3 input, touch IRQ, touch MISO | Same | — | Input only `[Espressif]`. They can't be driven, so they're safe. |

**Bottom line:**
- Within the resistive family, the display, touch and SD pins are the same.
  The only differences are GPIO 4/22 (LED or amp enable), GPIO 34 (LDR or
  battery), and MISO being present or not.
- None of them can do damage if driven, as long as **22 is left alone until
  the board is known**.
- The capacitive JC2432W328C is the only board where a wrong guess drives an
  output against another output (GPIO 21). Keep it out of the auto-detecting
  image.

## Open items for the bench

1. MADCTL for portrait with the USB at the bottom on our stock board. Record
   the value.
2. IRQ 36 idle level (should be high, going low on touch).
3. A 3-wire ID read over MOSI 13 on the stock 2.8". If it returns
   `00 93 41`, the 2USB question is settled for our board.
4. CN1 SDA and SCL: pick one and record it. Check the pull-ups with a scope or
   a scan.
5. If a v1, v2 or new-pattern board turns up, record its ID read and LED
   behaviour here with a bench tag.
