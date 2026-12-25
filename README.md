# Periscope

A receive-only handheld spectrum scanner for 2.4 GHz and 5 GHz, built on the
ESP32-C5's own radio.

The ESP32-C5 has an undocumented debug path that lets software read the
receiver's raw I/Q samples before the Wi-Fi modem sees them. Periscope uses
that path to show the bands as they really are, not just the packets the
Wi-Fi and Bluetooth stacks can decode: microwave ovens, video links, hopping
remotes and plain carriers show up too. Everything runs on the handheld
itself; no PC or phone is needed.

**[Flash it from your browser →](https://d3frag.net/Periscope/)**
(Chrome or Edge on a desktop)

![Periscope portrait screens: Home, Live, Panorama, Find](docs/screenshots/hero-portrait.png)
*Home, Live scope, 2.4 GHz Panorama and Find in portrait (240×320). Rendered directly from the firmware UI code with simulated traces.*

## Status

Working on the NM-CYD-C5: live spectrum and waterfall, the wide-band
panorama, Find, the Tune screen, the boot self-test, settings, portrait and
landscape. **Periscope Lite** (2.4 GHz only) runs on the original-ESP32
ESP32-2432S028R 2.8" CYD and the ESP32-32E 3.5" board. It is in bring-up;
see [Hardware](#hardware). Next is
signal classification and FPV drone detection (P5). See
[ROADMAP.md](ROADMAP.md) for each phase and its exit gate, and
[WORKLOG.md](WORKLOG.md) for the bench record.

## Features

- **Live:** spectrum and waterfall around one frequency at 4, 10, 20, 40 or
  80 MS/s (up to 80 MHz wide), 512-bin FFT with averaging and peak hold. Tap
  a point to tune there; drag sideways to retune.
- **Tune:** the **TUNE** button at the top right of Live, Find and Panorama
  (the whole header strip opens it).
  - Type a frequency on the keypad, or pick a preset channel:
    - Wi-Fi 2.4 GHz.
    - Bluetooth LE advertising.
    - Wi-Fi 5 GHz.
    - 5.8 GHz FPV bands A, B, E, F and R.
  - Or pick one of the last six frequencies.
  - After a preset, STEP reads **CH** and `<` `>` step through that group's
    channels.
  - Groups this chip can't tune are hidden.
  - From Find it sets the target; a preset's name shows in the header.
  - From Panorama it picks the view instead: type START, NEXT, STOP, GO
    (at least 20 MHz), tap a preset group for its whole span (plus 10 MHz
    each side), or a recent frequency to centre on. The narrowest band that
    holds the span is used.
  - Your own groups load from `presets.csv` on the SD card, one
    `group,label,MHz` line per channel (up to 16 per group). For example:
    `Drones,DJI1,5745`.
- **Panorama:** sweeps a whole band and stitches it into one picture.
  - Bands: 2.4 GHz (2400–2500 MHz), wide 2.4 GHz (2200–2650 MHz) and 5 GHz
    (5150–5850 MHz).
  - Zoom from the whole band down to 400, 200, 100, 50 and 20 MHz; a tap
    zooms in around that point, a drag pans, and a tap at 20 MHz opens Live
    there.
  - Each column comes from the tuning with the cleanest floor, which routes
    around the receiver's own spurs.
- **Find:** a hot/cold readout on one frequency for tracking a transmitter
  down, with a 0.2, 1 or 5 MHz window, a history strip, optional beeps and
  LED. Open it with a long press on any trace, or from the menu. The meter
  runs 0-80 dB over the receiver's own noise, and wide signals such as Wi-Fi
  read at full strength (the AGC's gain drop is counted in).
- **Boot self-test:** display, PSRAM, settings, touch, SD card (size and
  read/write), speaker, RGB LED, I²C, radio, capture and console, each with
  OK/FAIL and timing.
- **Settings:** five colour themes, start in the menu or resume the last mode,
  Find beeps and LED, portrait or landscape, rotate 180°, touch calibration.
  Settings are kept across power cycles.
- **System screen:** uptime, free memory, firmware version.

### Screenshots

![Periscope landscape screens: Home, Live, Panorama](docs/screenshots/landscape.png)
*Landscape layout (320×240) with the control column along the right edge.*

![Periscope five colour themes and waterfall waves](docs/screenshots/themes.png)
*All five built-in themes and matching waterfall ramps: Amber, Phosphor, Cobalt, Crimson and Mono.*

![Periscope boot self-test, settings and system screens](docs/screenshots/system.png)
*Boot self-test, Settings (with live theme colour-wave swatch) and System info.*

### Controls

Every mode uses the same buttons:

| Button | Live | Panorama | Find |
|---|---|---|---|
| `<` `>` | retune by the step (CH: next preset channel) | move the view by half its width | move the target by half the window |
| `−` `+` | wider / narrower rate | zoom out / in | wider / narrower window |
| options | step, averaging, hold | band, averaging, hold | tone, peak clear, back |
| MENU | modes and settings | | |

Portrait puts the buttons along the bottom; landscape puts them in a column
on the right. A short press of **BOOT** pauses or resumes the display;
holding it for a second turns the screen 180°.

### Measured speed

On the NM-CYD-C5, portrait, averaging 4 unless noted:

| Mode | Rate |
|---|---|
| Live, 20 MS/s | 50 frames/s |
| Panorama 2.4 GHz | 22 sweeps/s |
| Panorama 5 GHz, whole band | 5.8 sweeps/s |
| Panorama 5 GHz, 400 MHz view | 8.1 sweeps/s |
| Panorama, 20 MHz view | 33 sweeps/s |
| Find | 66 frames/s |

## Hardware

**NM-CYD-C5**, a Cheap-Yellow-Display-format board:

- ESP32-C5-WROOM-1, 16 MB flash, 8 MB PSRAM
- 2.8" 240×320 ST7789 display with XPT2046 resistive touch
- microSD, a small speaker amp, an RGB LED and a GPS port

One board, no wiring. Pin notes: [docs/hardware/nm-cyd-c5.md](docs/hardware/nm-cyd-c5.md).

**Periscope Lite** (original ESP32, 2.4 GHz only, no PSRAM, portrait only),
from [docs/esp32-capture-mechanism.md](docs/esp32-capture-mechanism.md):

- **ESP32-2432S028R** 2.8" CYD (ILI9341, 240×320).
- **ESP32-32E 3.5"** E32R35T (ST7796, 320×480, its own layout).

Live, Panorama, Find and Tune run on both. Pin notes and bench results:
[docs/hardware/esp32-lite-boards.md](docs/hardware/esp32-lite-boards.md).
Lite releases are tagged `lite-v*`.

## Install

### From the browser

1. Open the [web flasher](https://d3frag.net/Periscope/) in Chrome or
   Edge.
2. Pick your board (NM-CYD-C5, CYD 2.8" or ESP32-32E 3.5"). Plug it in
   with a USB data cable and click **Connect**. Lite boards show up as a
   CH340 serial port.
3. Choose **Install**. On first boot the board asks for a touch calibration.

If the port doesn't show up, hold **BOOT**, tap **RESET**, release **BOOT**,
and try again.

### From source

Needs [ESP-IDF v5.5.6](https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32c5/get-started/index.html).

```sh
. ~/esp/esp-idf/export.sh
tools/build.sh c5                       # NM-CYD-C5
tools/build.sh c5 flash /dev/ttyACM0    # build and flash
```

Each board builds in `firmware/build-<board>/` with its own config. The boards
are `c5`, plus `cyd28` and `cyd35` for Periscope Lite, which is in bring-up.
Releases are tagged per firmware family: `c5-v*` and `lite-v*`.

The build fails on purpose if any transmit function is linked in
(`tools/check_no_tx.py`), or if static data reaches the memory bank that
capture needs.

Each push to `main` builds the firmware in CI and updates the web flasher.
Version tags (`v*`) also attach the merged image to a GitHub release.

## Serial console

The USB port also carries a text console at 115200 baud for bench work
(UART0 through the CH340 on Lite boards). Replies start with `@`. Lite rates
are `0` 80, `1` 40 and `2` 16 MS/s; Lite panorama bands are `0` 2.4 and `1`
2.4W.

| Command | What it does |
|---|---|
| `scan <rate 0-4> <avg 0-3>` | Live mode settings |
| `pan <band 0-2> <avg 0-3>` | Panorama on a band |
| `find <kHz>` | Find on one frequency |
| `tune <MHz>`, `cap`, `best`, `tcap` | Tune and take raw captures |
| `pandump`, `hold`, `holdclr` | Dump panorama columns; peak hold |
| `tap <x> <y>`, `drag <dx>` | Inject touch for testing |
| `gain <idx\|-1>`, `pangain <idx\|-1>` | Force the receive gain (or AGC); panorama gain |
| `pwr <MHz> <n>` | Capture power percentiles and clip count at one frequency |
| `heap`, `tasks` | Memory and task stack use |
| `pin <gpio> <0\|1>` | Drive a GPIO (pin identification on a new board) |
| `dsptest`, `panfft`, `rd`, `pp`, `rxon`, `ping` | Diagnostics |

`tools/periscope_cap.py` pulls a raw capture to the PC for plotting. Captures
stay on your machine; they never go in the repo.

## Ground rules

- **Receive-only.** No build contains a transmit command, and the build
  checks for it. The one exception is the radio chip's own calibration, a
  brief emission it makes at boot and when it retunes. Periscope never sends
  data.
- **Clean room.** Periscope reimplements a publicly described mechanism from
  a facts-only spec. It contains no code from the GPL projects that found it;
  see [docs/CLEAN-ROOM.md](docs/CLEAN-ROOM.md) and
  [docs/c5-capture-mechanism.md](docs/c5-capture-mechanism.md).
- **Know your local rules.** Listening to these bands is legal in most
  places, but check where you are.

Coding agents: read [AGENTS.md](AGENTS.md) first.

## Credits

- **[ESPARGOS ESP-SDR](https://github.com/ESPARGOS/esp-sdr)** discovered and
  documented the RF "dump" capture path on the ESP32 family, which is what
  makes Periscope possible. Periscope uses their findings as facts only and
  copies none of their code.
- **[ESPsoup](https://github.com/pit711/espsoup-firmware)** reported register
  behaviour and measurements on the ESP32-C5 that the spec cites.
- **Fonts:** Chakra Petch (Cadson Demak) and IBM Plex Mono (IBM), SIL Open
  Font License 1.1, rasterised into bitmap tables.
- **Tools:** [ESP-IDF](https://github.com/espressif/esp-idf) by Espressif and
  [ESP Web Tools](https://github.com/esphome/esp-web-tools) by ESPHome.

Full licence details: [NOTICE](NOTICE).

## Licence

MIT, see [LICENSE](LICENSE). The font bitmap tables in
`firmware/main/obs_fonts.c` stay under the SIL Open Font License 1.1, see
[LICENSES/OFL-1.1.txt](LICENSES/OFL-1.1.txt).
