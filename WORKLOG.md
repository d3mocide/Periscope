# Worklog

Newest first. Record failed experiments too, with their evidence.

---

## 2026-12-25 — Bottom-edge taps; release 0.2.0

Will found the 3.5" Signals footer (BACK/CLEAR) hard to hit with a finger.
Its buttons stopped 4 px above the bottom edge and the hit test had no
slack; the bottom calibration target is 24 px in, so the panel's lowest
strip is extrapolated. Stored 3.5" calibration looked sane.

- `ui_hit()` (ui.h): 2 px slack round every button (gaps are >= 4 px), and
  a button within 12 px of the bottom takes taps down to the edge. Used by
  the menu, Signals and Tune hit tests. The Live/Panorama deck already
  reached the edge.
- `touchlog <0|1>` console command: logs the stored calibration, then raw
  x/y/z and screen position of each press and release (bench only).

Bench 2026-12-25, finger, 3.5" and C5: Will reports every footer button
easy to hit. 3.5" log: lowest taps y 441..458 (inside BACK/CLEAR 442..476);
lowest press pressure z 317 against the 300 threshold, so a finger is close
to the floor; watch for missed light taps.

Release c5-v0.2.0 / lite-v0.2.0: everything since 0.1.0 (Tune from Find and
Panorama, Find wide signals, 2.8" revisions, P5 classifier and Signals,
the optimization pass, this fix). P5 gate still open: the microwave test.

## 2026-12-24 — Optimization pass and soak test

Baseline, then changes, measured with `heap`, `tasks` and the 2 s rate logs
on the stock 2.8", the 3.5" and the C5:

| | 2.8" | 3.5" | C5 |
|---|---|---|---|
| Live, before | 36 fps (draw 21.2 ms) | 21 fps (41.9 ms) | 52 fps (14.5 ms) |
| Live, after | **63 fps** (11.6 ms) | **50 fps** (15.5 ms) | **72 fps** (10.8 ms) |
| Panorama 2.4, before | 18.1 sweeps/s | 13.2 | 24.9 |
| Panorama 2.4, after | **22.6** | **21.5** | **27.3** |
| Internal heap free, settled | 203 → 192 KB | 199 → 181 KB | 55.9 → 50.5 KB |

- **Ping-pong display strips** (`display.c`): one strip was filled, then
  sent while the CPU waited. A second strip lets the next one render
  while the last is on the wire. The semaphore counts transfers, and a strip
  is refilled only after the transfer that last used it (two back) is done.
  This alone took Live to 52 / 28 / 66 fps. The second strip (7.5 KB, 10 KB
  on the 3.5") is taken after boot by `display_overlap_on()`.
- **Spectrum renderer** (`spec_row`): after the strips, both Lite boards
  were render-bound at about 130 cycles a pixel, since every pixel re-tested
  every rule. `spec_prepare` now finds, once a frame and per column, the
  first row of the trace edge, fill and hold bands (binary search over
  per-row thresholds). A row then lays down its graticule pattern and
  overlays the trace with one compare per pixel. Host check, old against
  new on random spectra over the 240x88, 256x80 and 320x180 layouts:
  99.2 million pixels, 0 different. Cost: 3.8 KB of heap for the tables.
- **Idle yield**: the main loop took a one-tick `vTaskDelay` every 4 frames
  (and every 16 Panorama steps, every Find frame / 4). At 100 Hz that waits
  5 ms on average, 6-8 % of frame time. The console and radio tasks are above
  us and preempt anyway; only the idle task (watchdog, 5 s) needs the
  delay, so `idle_yield()` now takes one only after 100 ms without one.
- **-O2 on scanner, signals and survey** (dsp.c already is): 3.5" A/B with
  the new renderer gave Live 50.1 against 49.8 fps and Panorama 21.5 against
  20.4 sweeps/s, for +3-4 KB of flash. Not taken: the C5 image is 85 % of
  its 1 MB partition.
- **Survey floors** (6.9 KB) moved to PSRAM on the C5 (`BOARD_BIG_CAPS`).
- **C5 heap reading:** "min" was 23 KB, but that was not a real dip. The
  boot log now prints the low after each step, and it sits a constant 32 KB
  under "free" from the first step on. That is the PSRAM driver's 32 KB
  internal reserve (`SPIRAM_MALLOC_RESERVE_INTERNAL`), taken and handed
  back at start-up. The 33-34 KB "radio calibration" low of the 2026-12-25
  entry is the same artifact. `heap` now reports `runmin`, the low since
  the scanner started (`heap_caps_monitor_local_minimum_free_size_start`),
  and the scanner logs the boot low once.
- **Console `go home|signals`** opens a screen without taps, so a soak can
  drive any layout.
- **Soak harness** (`tools/soak.py`, `tools/soaksum.py`): random mode
  changes, Panorama drags, Find on random frequencies (5 GHz too on the
  C5), Signals and Home, for hours. Heap is sampled every 15 s, tasks every
  10 steps; panics, aborts, watchdog and resets are flagged.
  - 25-minute shakedown on all three boards (before the renderer and
    yield changes): no faults. Heap flat after a one-time drop of about
    650 B. Lowest stack headroom: main 1468 B (3.5"), IDLE 1028 B,
    esp_timer 2020 B, console 1936 B.
  - **1.9-hour soak, final build, all three boards at once:** 168 random
    steps each, about 490 heap samples each. 0 faults, 0 resets (uptime
    6860-6880 s at the end).
    - Heap steps once to its working level and then stays flat. It drops
      644 B the first time Find opens (its history row, allocated once), and
      132 B once between 40 and 75 minutes in. Nothing moves in the last
      hour.
    - Settled free: 2.8" 192.3 KB, 3.5" 181.4 KB, C5 50.5 KB. Run-time
      lows: 190.6 / 179.6 / 49.9 KB. The largest block never fell
      (53.2 / 53.2 / 31.7 KB).
    - Lowest stack headroom on any board: main 1460 B, IDLE 1036 B,
      Tmr Svc 1700 B, console 1940 B, esp_timer 2020 B, sys_evt 2344 B,
      wifi 4532 B.
  - Known and left: `sigs` (console task) reads tracks the scanner may be
    updating, so a dump line can be torn. It is a bench print only; the
    screens read them from the scanner's own task.

## 2026-12-24 — P5 classifier, Signals list and label chips

- **Survey (`survey.c`):** Panorama's sweep is incoherent in time across
  LOs, and each column keeps only a 4-7 MHz slice, so a 20 MHz channel can't
  be measured from it. The survey puts the LO on each 20 MHz Wi-Fi channel
  centre instead: 2412-2472 by 5, plus 2484. On the C5 it adds the 25
  channels from 5180 to 5825. Each capture is at 40 MS/s and keeps +-11 MHz
  as 88 cells of 250 kHz (512-point FFT, 4 blocks). The floor is a leaky
  minimum per LO and cell, which absorbs the receiver's edge droop. A LO's
  frames count after 3 passes. Gain is Panorama's forced 55.
  - The floor table (6.9 KB) is on the heap: as a static it pushed the C5's
    .bss 3.3 KB into the capture bank (linker assert).
  - On the ESP32, `MALLOC_CAP_INTERNAL` alone can return IRAM, which takes
    32-bit access only. int16 floors there gave a LoadStoreError panic on
    the 2.8". `| MALLOC_CAP_8BIT` fixed it.
- **Tracker and classes (`signals.c`):** detections are grown from cells
  over 10 dB, bridging the DC notch and 2-cell gaps. A detection is dropped
  if it is within 2 MHz of a window edge, or if it is wide and centred more
  than 3 MHz off the LO; this cut the partial channels. Tracks hold an EMA
  of centre, width and flatness, and a duty of hits per chance. A chance
  counts only when the track fitted the window. Classes as in ROADMAP P5;
  a spur seen from one LO only is INTERNAL.
- **Failed first tries:**
  - v1 fed per-frame Panorama detections: Wi-Fi split into ~1 MHz pieces
    and gave a false BT hop.
  - v2 used per-bin occupancy from Panorama: the whole band merged into one
    74 MHz region labelled microwave.
- **Bench (`sigs`, Signals screen, C5 and stock 2.8"):**
  - Wi-Fi was labelled at 2411-2412, 2417-2418, 2435-2438 and 2441-2443
    (nmcli: channels 1, 2, 6, 7, 8). The C5 also labelled one 5785 network.
  - BLE ADV at 2425-2426 and a BT hop span (55-83 MHz) were seen in every
    `sigs` dump.
  - One false MICROWAVE showed up on the C5 at 2459.5 (7 MHz wide, 13 %
    duty; probably channel 11 Wi-Fi, seen partially). Microwave now needs
    25-85 % duty, since a magnetron runs on one half of each mains cycle.
    It has not come back in 10 dumps since.
  - Ages were shown as 2^32 when the console read a track the scanner had
    just updated. `signals_age_ms` now clamps them; before, a row could
    drop out of the list for one read.
- **UI:**
  - Home tile 04 SIGNALS opens the list. It surveys continuously, and on
    the C5 it alternates 2.4 and 5 GHz passes. Tapping a row opens Find;
    BACK from Find returns to the list.
  - Panorama runs 2 survey LOs per sweep, round robin. It is back to 18.1
    sweeps/s on the 2.8" (8.6 with a whole pass per sweep) and 13.2 on the
    3.5". Panorama draws class chips over the trace.
  - Find's header shows the class of a signal seen within 60 s at its
    target.
- **Still open for the P5 gate:** the microwave oven test, a visual check of
  the list and chips on each board, and a look at the C5's 5 GHz labels.

## 2026-12-24 — Find sees wide signals (P5 step 1)

- **Problem (P3 note):** Find's floor is the median of the capture, so a
  Wi-Fi burst that fills the capture lifts its own floor. On the stock 2.8"
  at the nearest AP (2462 MHz) the AGC dropped to gain 34-36 and the floor
  jumped to 91-93 dB, but the reading stayed at +2 dB.
- **Gain scale on the ESP32** (`gain <idx>` forced, `pwr 2300 60`, menu
  screen): median power rises 0.93 dB per index from 52 to 72 (C5: 0.97).
  Below about 48 it is flat at 3-6 dB: ADC quantization, not gain.
  `CHIP_GAIN_DB100` = 97 (C5) / 93 (ESP32).
- **Fix:** a second reading, `wide` = narrow + the part of
  (floor - gain(gmax) - quiet + gain(gmax) - gain(gmin)) past 3 dB.
  - `quiet` tracks the gain-referred floor: it falls a quarter of the way
    to a lower value and rises 0.1 dB every 8 frames. The bare minimum sat a
    few dB low, because the C5's floor wanders +-2.5 dB at a fixed gain.
    That gave 2-10 % hits on quiet channels; the margin and tracker fixed it.
  - Find shows max(narrow, wide). It resets on retarget.
- **Bench, hits per 2 s window (shown reading):**

  | Board, target | Before | After |
  |---|---|---|
  | 2.8", 2462 AP | 0-2 % (+5 to +10 dB) | 26-78 % (+52 to +69 dB) |
  | 2.8", 2412 | 1-5 % (+5 to +8 dB) | 39-57 % (+35 to +61 dB) |
  | 2.8", 2300 / 2280 / 2250 quiet | 0 % (+5 dB) | 0-3 % (+5 to +11 dB) |
  | C5, 2462 AP | — | 41-51 % (+71 to +76 dB) |
  | C5, 2300 quiet | — | 0-1.5 % (+4 to +7 dB) |
  | C5, 2280 quiet | — | 4-8 % (+10 to +17 dB), narrow alone 0 |

  The C5's 2280 hits remain unexplained (the 2.8" shows none there).
- **Meter:** full scale is now 80 dB (axis 0 / 40 / 80), beeps rescaled to
  match, so a room's worth of distance still shows a gradient near an AP.
- Find's 2 s log adds `wide`, `quiet` and narrow-only hits.
- Console `cap` on Lite fails on Live now: the largest free block is 59 KB,
  under the 64 KiB copy. Not fixed; `pwr` and `find` don't need it.
- `ROADMAP.md`: Lite has its own section and gate; P5 lists the Find fix and
  a 2.4 GHz classifier (no FPV transmitter on hand).

---

## 2026-12-24 — Tune from Find and Panorama

- **Find:** the header badge reads "TUNE >" and the header opens Tune. GO
  sets the target and returns to Find (its own BACK still goes where it
  did); a preset's tag and label show in the header meta until `<` `>`
  move the target.
- **Panorama:** the header badge reads "TUNE >" (PAUSE when paused). Tune
  opens in range mode ("VIEW"):
  - Keypad: START, NEXT, STOP, GO; at least 20 MHz; DEL on an empty STOP
    goes back to START.
  - Presets: a group button shows its span; a tap opens Panorama on the
    whole group, 10 MHz past its outer channels.
  - Recent: centres the view on that frequency at the current width.
  - The band is the narrowest that holds the span, else the widest that
    holds its centre (view clipped to it).
- **Bench (stock 2.8", console taps):** Find → WIFI 2.4 ch 6 → 2437 MHz,
  back in Find. Panorama → BLE ADV → 2392–2490 MHz on 2.4W (x7). Typed
  2420–2460 → 2.4, 8 LOs, 19 sweeps/s. BACK from Tune returns to the mode it
  came from (from an open preset group, the first BACK goes to the groups,
  as in Live).

---

## 2026-12-24 — 2.8" revisions: first-boot display check and LED question

- One `cyd28` image for the resistive 2.8" revisions (`variant.c`):
  - **Display check:** red, green and blue bars labelled with their names, a
    white and a black patch, and "<- LEFT / RIGHT ->" text. Tap = the next
    of 8 settings (invert x RGB/BGR x mirror X), hold 2 s (screen or BOOT) =
    keep. Needs no touch calibration; runs before it.
  - **LED question** (after calibration): GPIO 4 low, "is it lit red?". NO
    moves red to GPIO 22 and makes 4 the amp enable (new-pattern boards).
    22 is never driven before the answer.
  - Answers go in NVS (`cyd_var`) with the MAC; another board asks again.
    BOOT held at reset redoes the check, the LED question and calibration.
  - Panel ID is also tried over MOSI in 3-wire mode (`BOARD_LCD_ID_3WIRE`).
    Chip revision, cores and flash size are logged.
  - `display_set_fix()` changes inversion and mirror at run time; a colour
    order change recreates the panel.
- **Bench:** the modded 2.8" came up mirrored on lite-v0.1.0; Will picked an
  unmirrored setting and it is right. The stock 2.8" kept the default
  (invert 0, BGR, mirror X). Both are classic LED wiring. The stock board's
  ID reads are all zero, MOSI included; the modded one's 04h on MISO reads
  `40c0d9c0`. Details in `docs/hardware/esp32-lite-boards.md`.
- `cyd28.h`: GPIO 34 is the LDR on classic boards (was `PIN_BATT_ADC`).
- The spec keeper's revisions guide stays local (git-ignored).

---

## 2026-12-24 — First releases: c5-v0.1.0 and lite-v0.1.0

- Both tags are on a236b65. The GitHub releases carry `periscope-c5.bin`
  (C5) and `periscope-cyd28.bin` + `periscope-cyd35.bin` (Lite).
- The tag runs' Pages deploy was refused: the `github-pages` environment
  only accepts `main`. A `workflow_dispatch` on main (same commit)
  redeployed the flasher, now stamped `c5-v0.1.0` / `lite-v0.1.0`. Pages
  now deploys only from main.
- The flasher URL is case-sensitive: https://d3frag.net/Periscope/ (the
  repo name). The README's lowercase links were 404s; fixed.

---

## 2026-12-24 — TUNE button; per-board web flasher

- **Live:** the header badge reads "TUNE >" (yellow), and the whole header
  strip opens Tune. Will found the bare header tap undiscoverable. HOLD
  keeps its deck button.
- **Web flasher:** a board picker (NM-CYD-C5, CYD 2.8", 3.5"), with one
  manifest per board (`web/manifest-<board>.json`, image
  `periscope-<board>.bin`).
  - CI stamps the C5 manifests from `c5-v*` tags and the Lite ones from
    `lite-v*`.
  - `manifest.json` and `periscope-merged.bin` stay as C5 aliases for old
    links.

---

## 2026-12-24 — Tune screen and presets; 2.8" red LED is GPIO 4

**Why:** Will found Live hard to move around in. `<` `>` only step 1, 5 or
20 MHz.

**What:**
- **`tune.c`:** the Tune screen, opened by tapping the Live header. It has
  three tabs, sized from the screen:
  - KEYPAD: type MHz, checked against the chip's range.
  - PRESETS: groups, then channels.
  - RECENT: the last six, kept in NVS.
- **`presets.c`:** the built-in groups, with entries this chip can't tune
  dropped (Lite keeps Wi-Fi 2.4 and BLE):
  - Wi-Fi 2.4 GHz channels 1–14.
  - BLE advertising (37, 38, 39).
  - Wi-Fi 5 GHz, in three groups.
  - 5.8 GHz FPV bands A, B, E, F and R.

  User groups come from `/sd/presets.csv` (`group,label,MHz`).
- **Live:** after a preset, STEP reads CH and `<` `>` step round that
  group's channels. The header shows the channel, e.g. "WIFI 6 40M". Any
  other retune drops the preset.
- **Console:** `pin <gpio> <0|1>` for pin identification.
- **2.8" board file:** red LED moved 22 -> 4; there is no amp enable.

**Bench:** Will checked all three boards. The keypad, presets, recent list
and CH stepping all work. The 2.8" LED runs R, G, B, then off, and the
speaker still chirps.

---

## 2026-12-24 — Lite step 3: 320x480 layout for the 3.5"

**What:**
- `ui.c` has a third layout, TALL (320x480 portrait), picked when the panel
  is 320 wide. The spectrum is 180 px, the waterfall 174 px, and the deck
  two rows of four 80x38 buttons.
- The menu, settings and system screens scale their 240x320 portrait
  rects to the panel (`fit()` in `menu.c`). Text stays the same size.
- The system screen shows the chip, panel and size from the board layer.
  The home masthead drops "5.8 GHZ" on chips without 5 GHz.
- The panel clock is set per board: 80 MHz on the 3.5" (clean), 40 MHz on
  the 2.8" (80 showed artefacts).

**Bench:** Will calibrated the 3.5" touch, and the layout "looks good".
Live runs at 20.9 fps. Rendering is now most of the 40 ms frame.

---

## 2026-12-24 — Lite step 1b/2: ESP32 capture, Lite drivers, both Lite boards running

**Why:** this follows the spec author's step order: the stock 2.8" first
(display ID, pins, then a raw capture with lane `0x03020100`), then the 3.5".

**What:**
- **`capture_esp32.c`:** written from `docs/esp32-capture-mechanism.md` §3–§7
  and §10.
  - Dump registers, MAC_DUMP_MODE and ADC force.
  - Tuning: standard-channel `set_chanfreq`, and the off-channel path
    (capacitor release, `rom_set_rf_freq_offset` in 1/1024 MHz). The 5/6
    divider below 2210 MHz is in place.
  - The ROM receive setup, then a single-write gain.
  - The full sentinel check in `capture_snapshot`, and the guard-word check in
    the fast path.
- **`chip.h`:** rates, scan rate, receive range, bands and the gain register,
  per chip. The ESP32 gets 80, 40 and 16 MS/s, and scans at 16 MS/s
  (±7 MHz used, 6 MHz LO step: provisional). Its range is 2210–2850 MHz with
  no 5 GHz. The scanner, Find, menu and console now read these instead of
  hard-coded C5 values.
- **Board drivers:**
  - Panel size, backlight polarity, inversion, BGR and X mirror come from the
    board header.
  - A slow-clock ID read (04h and D3h) before panel init.
  - The SD card on its own SPI host.
  - Bit-banged XPT2046 touch on the 2.8".
  - A three-pin common-anode LED on LEDC, and the speaker amp enable.
  - I2C is skipped when the board has no I2C pins.
  - UART0 console.
  - Without PSRAM: no landscape, big buffers on the heap, and the console's
    64 KiB capture copies allocated per command.
- **Fix:** buffers allocated with `MALLOC_CAP_INTERNAL` alone can land in the
  ESP32's 32-bit-only IRAM heap. The palette did, and its 16-bit stores
  panicked (LoadStoreError). Internal buffers now also ask for
  `MALLOC_CAP_8BIT`.
- **CI:** builds c5, cyd28 and cyd35.

**Board mix-up:** the first identification had the two Lite boards' MACs
swapped. Will saw the "2.8"" build land on the 3.5" (black screen). The 3.5"
panel's D3h ID read (`00 3b cb 00`, which is 0x7796 shifted one bit) confirms
it. The docs and the factory backup names are corrected.

**Bench (stock 2.8"; all results in `docs/hardware/esp32-lite-boards.md` and
`docs/spec-requests.md`):**
- The capture works as specified. The word layout is confirmed, and bits
  28–31 hold an extra field. The calibrated gain max is 72.
- Display, touch, SD, LED and speaker work. Pins are tagged in
  `boards/cyd28.h`.
- Live runs at 36 fps, Panorama 2.4 at 18.9 sweeps/s, 2.4W at 5.8 sweeps/s
  and Find at 45 fps.
- Free RAM after init is 224,992 B.
- The 3.5" boots and draws correctly (ST7796, inversion off). The UI is still
  the 240x320 layout (step 3).
- C5 regression: Live 49.9 fps, Panorama 5G 5.7 sweeps/s, unchanged.

---

## 2026-12-24 — Lite step 1: chip and board layers, per-board builds

**Why:** Will started Periscope Lite (D-1 updated), from
`docs/esp32-capture-mechanism.md` and `docs/hardware/esp32-lite-boards.md`.

**What:**
- **Board layer:** `board.h` picks `boards/<board>.h` from a Kconfig choice
  (`main/Kconfig.projbuild`: NM-CYD-C5, CYD28, CYD35).
  - The C5 header is the old `board_pins.h` plus capability flags.
  - The Lite headers carry LCDwiki pins, all UNVERIFIED.
- **Chip layer:** `capture.c` → `capture_esp32c5.c`, and the CMake file
  picks `capture_<target>.c`. `components/bank1_guard` → `capture_guard`, with
  one reserve + linker guard per target. The ESP32 pair protects the window
  0x3ffe8000-0x3fff8000 and its IRAM alias at 0x400a8000.
- **Config:** `sdkconfig.defaults` (shared) + `sdkconfig.defaults.<target>`
  + `boards/<board>.defaults`. `tools/build.sh <board> [flash <port>]` builds
  in `firmware/build-<board>/` and writes a merged `periscope-<board>.bin`.
- **CI:** a board matrix (C5 only until Lite compiles). The flasher takes the
  C5 image. Release tags per family: `c5-v*`, `lite-v*`.
- **Boards:** identified and factory flash backed up; see the bench log in
  `docs/hardware/esp32-lite-boards.md`.

**Check:** a fresh `tools/build.sh c5` gives an sdkconfig identical to the old
local one (apart from the new board option), `_bss_end` 0x4081e360. Flashed:
live 49.9 fps, pan 5G 5.5 sweeps/s, Find 65 fps.

---

## 2026-12-24 — Spec 1dcb58d: 5 GHz driver step, manual gain, panorama to 5850

**Why:** the spec author answered open questions 3 and 4 and R-4.

**What:**
- **Driver band step (§7.1)**, in `tune_impl`: on a band change,
  `esp_wifi_set_channel(140)` (36, then 149 if refused) before 5 GHz tunes,
  and channel 1 before 2.4 GHz tunes. Bench switch: `drvfix <0|1>`.
- **Manual gain (§9.1):** `capture_set_gain()`, with the index in bits 24-31
  and two writes for the manual bit 23, 2 µs apart. It is clamped to the
  calibrated maximum (bits 8-14, trusted below 90) and re-applied after every
  tune. Console `gain <idx|-1>`.
- **Panorama uses a forced gain of 55**; Live and Find keep the AGC. Console
  `pangain <idx|-1>`. The display scale follows the floor, so nothing else
  changed.
- **Panorama 5 GHz range** goes up to 5850 MHz (was 5800). That's 85 LOs, so
  5.5 sweeps/s instead of 5.8.
- New bench command `pwr <MHz> <n>`: capture power percentiles and a clip
  count at one frequency.

**Bench:**
- Gain scale and the §7.1 A/B: see docs/spec-requests.md (0.97 dB per index;
  no driver-step effect at 5825).
- **Find has a blind spot for wide signals.** Its floor is the median across
  the capture, so a 20 MHz signal that fills the capture raises its own floor
  and the SNR collapses. A Wi-Fi AP at 1 m scored ~1% hits. Fix in P5:
  measure the floor outside the target band, or at a fixed gain.
- **Controlled emitter, channel 165, per-column 90th percentile, on minus
  off, two cycles:**

  | Panorama gain | Near 5825 | Elsewhere | Top six columns |
  |---|---|---|---|
  | forced 55 (default) | +45.1 / +44.1 dB | +0.4 / +0.9 dB | all 5814-5843 |
  | AGC | +7.2 / +12.3 dB | +0.6 / +0.4 dB | mixed with 5329/5356 artefacts |

  (Medians per column hardly moved, because the AP transmits about 28% of the
  time.) **P3 gate met.**
- **2.4 GHz panorama at forced 55 vs AGC:** busy channels are +6 to +9 dB over
  the band median, against +0.6 to +2 dB with the AGC.
- **Clipping at 2462 MHz** (nearest home AP): forced 55 clips 17% of captures,
  60 clips 35%, and the AGC clips 37%. At 2412 MHz none clip at 55.
- Live 49.9 fps, Find 65 fps, pan 2.4 22.5-23 sweeps/s. check_no_tx OK,
  `_bss_end` 0x4081e360.

---

## 2026-12-24 — Controlled-emitter test with a laptop AP

**Why:** the P3 controlled-emitter check, run without a phone. The laptop's
second Wi-Fi card (RTL8821AU, USB) ran a 20 MHz WPA2 AP through
NetworkManager; the internal card joined it and sent UDP broadcast. The two
cards were on different subnets so the traffic went over the air (the AP's rx
counter confirmed it). No root needed. Board about 1–2 m away; 30 s per phase.

**Find, channel 165 (5825 MHz, no other networks), 5 MHz window:**

| Phase | Hits (≥ 10 dB) | Max SNR |
|---|---|---|
| off / beacons only | 0.0 / 0.0 % | +6.1 / +6.2 dB |
| traffic (1400 B at ~1 kHz) | 5.5 % | +9.3 dB |
| off | 1.1 % | +5.6 dB |
| traffic | 9.7 % | +14.2 dB |
| off | 1.2 % | +7.3 dB |

A lighter load (500 B at 200 Hz) gave 1.9–3.0 % against 0–0.2 %. Both runs
show repeatable on/off contrast. **Pass for Find.**

**Panorama: inconclusive.**
- The panorama covers 5180–5800 MHz (`RX_OK`, spec §7), so channel 165 is
  outside it, even though Find received at 5825. Is 5800 really the upper
  limit? That belongs with spec open question 4.
- Every non-DFS channel inside the range is shared with a neighbour's 80 MHz
  network. On channel 40 the channel showed 14 % hits with our AP off.
- AP-side broadcast at the basic rate (150 Hz) on channel 40: in one of two
  cycles, the six largest on-minus-off column medians were all at
  5181–5213 MHz (+3 to +6 dB). In the other, a +20 dB jump at 5329 MHz, also
  seen between the two "off" runs, swamped it.
- With our AP on at 1–2 m, the whole 5 GHz sweep read about 8 dB lower
  (median of per-column maxima 91–93 → 84 dB). A strong nearby transmitter
  pulls the gain down everywhere. That matters for P5.

**Next:** rerun the panorama check on a quiet channel, either inside
5180–5800 or after the upper limit is settled, with the AP further away.

---

## 2026-12-24 — Web flasher overhaul (`web/index.html`)

**Why:** Will asked to overhaul the plain GitHub Pages web flasher
(`web/index.html`) so it matches the new Periscope handheld UI.

**What:**
- Rebuilt `web/index.html` in the same Avionics Graphite & Plasma Amber
  language as the device:
  - Full-width matte masthead with inline SVG Lens Core mark, Chakra Petch
    wordmark, and `2.4 GHz / 5.8 GHz / 80 MHz` spec stack.
  - 45° chamfered octagonal cards and flat-tipped elongated octagon tags (`FW`,
    `USB3 PORT`, `5 THEMES`), thermal color-wave accent strip, and 3-bay target
    hardware spec grid (`NM-CYD-C5`, `ESP32-C5`, `USB-C JTAG`).
  - Custom-styled `esp-web-tools@10.5.2` `slot="activate"` chamfered action
    button, crisp `unsupported` / `not-allowed` alert cards, FOUC guard before
    custom-element upgrade, and direct `periscope-merged.bin` download link.
  - `02 FLASH PROCEDURE` numbered steps, `03 ON-DEVICE MODES` strip using the
    same 3 geometric hardware glyphs (`LIVE`, `PANORAMA`, `FIND`), and an
    interactive **5-theme preview bar** (`AMBER`, `PHOSPHOR`, `COBALT`,
    `CRIMSON`, `MONO`, persisted in `localStorage`).
- Compatible with `.github/workflows/firmware.yml` and `web/manifest.json`
  unchanged.

**Verification:**
- Visually verified desktop (`760 px`) and mobile (`390 px`) renders via
  headless browser preview (`html_preview`).

---

## 2026-12-24 — Public repo; audit fixes

**Why:** Will made the repo public (github.com/d3mocide/periscope). The spec
author's pre-publish audit (docs/CLEAN-ROOM.md, "Audits") found no copied
expression and asked for three fixes.

**What:**
- **Publishing:**
  - The commit emails were rewritten to the GitHub noreply address before the
    first push, so hashes from before 2026-12-24 in this log no longer match.
  - Pages serves the flasher at https://d3frag.net/periscope/ (the account's
    custom domain). The first CI run built and deployed it; the live
    manifest, image and ESP Web Tools 10.5.2 load over https.
- **Fonts:** `LICENSES/OFL-1.1.txt` has the OFL text and both copyright lines
  (taken from the Google Fonts `OFL.txt` files). NOTICE points to it and says
  the bitmap tables stay under the OFL. "Plex" appears only in source comments
  that credit the font, never on screen.
- **check_no_tx.py** now fails if `app_main` is missing from the symbols or
  `firmware/main` has no sources, so a wrong path can't pass. Tested: the
  firmware ELF passes; the bootloader ELF and a missing file fail.
- **DC calibration removed:** `dc_cal_impl`, `capture_dc_cal`, the two
  `--wrap` linker hooks, the `dccal` command and the `dccal_fresh` /
  `rxdc_calls` fields in `@CAP`. It never helped (ROADMAP P1), and it was the
  code closest to prior work. The stock PHY calibration is untouched.

**Bench after the removal:** no `__wrap_phy` symbols in the ELF, check_no_tx OK,
`_bss_end` 0x4081e360. Live 49.9 fps, pan 5G 5.8 and 2.4 22.8 sweeps/s, Find
65 fps. dsptest floors are equal; the only gap is the known 80 MS/s
out-of-band quantization bins.

---

## 2026-12-25 — Diamond-rectangle tags, 5 selectable themes with color waves, dropped RX-only clutter

**Why:** Will liked the Avionics Graphite + Plasma Amber direction, and asked
to: (1) drop the repetitive `RX ONLY` badges/banners, (2) turn the folder-tab
pills into symmetric diamond-rectangles, and (3) add selectable themes with
different waterfall color waves in Settings.

**What:**
- **5 runtime themes (`obs_theme.h`, `obs_theme.c`, `settings.h`, `main.c`):**
  all theme palettes and 7-stop waterfall ramps live in flash `.rodata` (1 byte
  runtime state, persisted in NVS key `theme`, loaded before Boot POST):
  - `AMBER` — Avionics Graphite + Plasma Amber / Blackbody Inferno waterfall
  - `PHOSPHOR` — Observatory Field Green / CRT Phosphor thermal wave
  - `COBALT` — Sonar Cobalt-Ice / Viridis-Plasma wave
  - `CRIMSON` — Night-Ops Cockpit Red / Dark-Adapted Magma wave
  - `MONO` — Lab Monochrome Silver + Swiss Red peak / Grayscale wave
- **Settings → `THEME` (`menu.c`):** top row of Settings (7 rows portrait;
  full-width top row + 2×3 grid landscape) with a live 6-chip preview swatch of
  the theme's waterfall ramp. Tapping cycles themes and redraws immediately;
  `scanner.c` automatically rebuilds its 256-entry waterfall LUT (`s_pal`) on
  theme change and `find.c` tracks `obs_theme()->find_ramp_min`.
- **Elongated octagon tags & cards (`obs_gfx.c`):** `obs_pill()` now renders
  symmetric flat-tipped elongated octagons (4 px 45° chamfers on all four
  corners, matching `obs_card()` and `obs_aperture()`) instead of top-chamfered
  folder tabs, and `obs_card()` clips all four corners symmetrically.
- **Unified Option C Home & machined hardware glyphs (`menu.c`):** aligned
  Portrait and Landscape Home to one shared grammar — full-width masthead
  (shared Lens Core mark, `PERISCOPE`, `RF SPECTRUM SCANNER`, hairline divider,
  `2.4 / 5.8 GHZ` and `80 MHZ` spec stack), three equal RF mode cards (`01 LIVE`,
  `02 PANORAMA`, `03 FIND`) with bold geometric hardware glyphs and zero filler
  subtitles, plus a centered two-button `SETTINGS` | `SYSTEM` dock along the
  bottom.

**Verification:**
- Visually inspected Portrait, Landscape, and all 5 themes side-by-side in host
  renders.
- Clean ESP-IDF v5.5.6 build (`periscope.bin` `0xd2090`, 18% free);
  `check_no_tx.py` OK; `bank1_guard.ld` OK (`_bss_end = 0x4081e418`, 7.0 KB
  headroom).
- Flashed to NM-CYD-C5; cycled all 5 themes via Settings tap (`120, 55`),
  verified Pan 2.4G at `22.2–22.3 sweeps/s` (`15.2 ms` draw) and `66,347 B`
  internal heap free. Needs Will's eyes on hardware.

---

## 2026-12-25 — Avionics Graphite & Plasma Amber palette, Blackbody Inferno waterfall, typographic Home grid

**Why:** Will liked the layout direction and contrast jump of v2, but called out
two remaining issues: the neon cyan + amber + coral palette still felt
"vibe-coded", and the fake mini-SVG waveforms/bars on the Home menu tiles felt
cheesy.

**What:**
- **Restrained hardware palette (`obs_theme.h`, `ui.c`):** dropped all blue/cyan
  surface tinting in favor of ~90% achromatic matte graphite (`#111110`), true
  black (`#000000`), gunmetal hairlines (`#363430`), warm alabaster white
  (`#EDEBE6`), and tungsten grey (`#8F8C84`), accented by one primary **Plasma
  Amber (`#F5A623`)** phosphor and surgical **Swiss Signal Vermilion
  (`#E8452C`)** for peak-hold and FIND lock (plus subtle sage `#6FD688` strictly
  for `OK` / `PASSIVE RX` verification dots).
- **Scientific Blackbody Inferno waterfall (`obs_gfx.c`, `find.c`):** replaced
  the cyan/amber ramp with a true blackbody thermal ramp (`#000000` → obsidian
  → violet-plum `#4A1066` → vermilion `#B82646` → molten orange `#F06E1A` →
  plasma gold `#FBC236` → white-hot `#FFFCE8`).
- **Pure typographic Home grid (`menu.c`):** removed all decorative clipart
  mini-graphics (`draw_mini_scope`, `draw_mini_pan`, `draw_mini_find`) and small
  card icons. Replaced with monospace channel indices (`01`–`05`), bold Chakra
  Petch hierarchy, precision `+` registration crosshairs on the masthead rule,
  and real device state (`80 MS/S`, `2.4 / 5 GHZ`, target MHz, live free RAM).

**Verification:**
- Visually verified all 14 host-rendered screens (Portrait + Landscape).
- Clean ESP-IDF v5.5.6 build (`periscope.bin` `0xd17e0`, 18% free);
  `check_no_tx.py` OK; `bank1_guard.ld` OK (`_bss_end = 0x4081e410`).
- Flashed to NM-CYD-C5; verified all 5 Home tile hitboxes (`01`–`05`) + `BACK`,
  Pan 2.4G at `23.0–23.1 sweeps/s` (`14.7 ms` draw), and `65,723 B` internal
  RAM free. Needs Will's eyes on hardware.

---

## 2026-12-25 — Abyssal Optics palette, Optical Deck home, and plasma waterfall

**Why:** Will checked the first Observatory UI on the physical ST7789 panel
(`IMG_2407`, `IMG_2408`) and gave three pieces of hardware-grounded feedback:
1. The purple-tinted Void Ink (`#0B090D`) and Panel Dark (`#151018`) picked up
   blue-violet backlight wash on the 2.8" panel, and the green/yellow waterfall
   blended real Wi-Fi energy into greenish static.
2. The top-left/side accent "fingernail" bars on cards and buttons felt too
   busy/Oscilla-specific; Periscope needed its own identity within the mystic
   techno language.
3. The five-row stacked Home menu was too generic.

**What:**
- **Abyssal Optics palette (`obs_theme.h`, `display.c`):** switched primary
  ground and waterfall floor to true black (`#000000`) to eliminate ST7789
  purple backlight bleed; elevated cards to deep Hull Slate (`#0B141A`) with
  Sonar Steel (`#244254`) borders; replaced Oscilla's green/pink pair with
  Periscope's own **Electric Cyan (`#32E6FF`)**, **Solar Amber (`#FFB830`)**,
  **Plasma Coral (`#FF4D5A`)**, **Ice Phosphor (`#EAF4F8`)**, and **Phosphor
  Mint (`#46F2A1`)** for verified OK / passive-RX states.
- **Abyssal Plasma waterfall (`obs_gfx.c`, `scanner.c`, `find.c`):** new
  high-contrast RF ramp (`#000000` → midnight abyss → deep cobalt `#0A3A94` →
  Electric Cyan `#00DCFF` → Solar Amber `#FFB830` → Plasma Coral `#FF3358` →
  white-hot `#FFF8EC`), with waterfall floor threshold raised from `−5.0 dB` to
  `+1.5 dB` (`WF_LO_DB10 = 15`, `WF_SPAN_DB10 = 420`) so median thermal noise
  stays pitch-black and real signals pop cleanly off the display.
- **No bar fingernails (`obs_gfx.c`, `ui.c`, `boot.c`):** replaced top/side
  accent bars on cards, headers, and buttons with symmetric top-right +
  bottom-left chamfers, precision corner L-reticles, subtle split header rails,
  and a small diamond LED indicator on active toggles (`HOLD`, `TONE`).
- **Asymmetric Optical Deck Home (`menu.c`):** replaced the 5-row generic list
  with an asymmetric launcher featuring a Hero Periscope Prism crest and
  bespoke vector mini-visualizations inside the three RF cards:
  - **Portrait:** Hero Crest → full-width `LIVE SCOPE` card (mini FFT spectrum
    curve + peak diamond) → twin `PANORAMA` (wideband channel bars + lock
    brackets) & `SIGNAL FIND` (sacred hex target-lock reticle) cards → twin
    `SETTINGS` & `SYSTEM` utility cards.
  - **Landscape:** tall left `LIVE SCOPE` hero card, stacked `PANORAMA` and
    `SIGNAL FIND` cards on the right, and a 3-bay bottom utility strip
    (`SETTINGS`, `SYSTEM`, `NO TX` status).

**Verification:**
- Visually inspected all 14 updated host-rendered screens (Portrait + Landscape).
- Clean ESP-IDF v5.5.6 build (`periscope.bin` `0xd1a30`, 18% free);
  `check_no_tx.py` OK; `bank1_guard.ld` OK (`_bss_end = 0x4081e410`).
- Flashed to NM-CYD-C5 and verified every Optical Deck Home hitbox (`LIVE`,
  `PAN`, `FIND`, `SETTINGS`, `SYSTEM`, `BACK`) via console `tap` plus Pan 2.4G
  at `23.0–23.1 sweeps/s` (`14.4 ms` draw) and `65,723 B` internal heap free.
- Needs Will's eyes on the physical ST7789 panel.

---

## 2026-12-25 — Observatory UI redesign (both portrait and landscape)

**Why:** Will wanted the basic 5×7 blocky-box UI upgraded with the Observatory
visual language developed for sibling project Oscilla (solid 16-bit phosphor
palette, flash bitmap typography, chamfered apertures/cards, pill badges,
segmented meters, and mode sigils) across every screen in both orientations.

**What:**
- **Palette & fonts:** new `obs_theme.h` (Void Ink `#0B090D`, Panel Dark
  `#151018`, Track Dark `#263528`, Selection Glow `#241F0D`, Paper Phosphor
  `#F4ECD9`, Field Green `#A8DF65`, Calibration Yellow `#F5D658`, Signal Pink
  `#F05D9D`, Fault Red `#EF514C`, Muted Slate `#9DAF96`, Line Border `#4B3C49`)
  and `obs_fonts.c/h` (1-bit flash bitmap tables in `.rodata` for Chakra Petch
  Bold 12/16/20 px and IBM Plex Mono 11 px, shared from Oscilla under SIL OFL
  1.1 with attribution added to `NOTICE`). No integer-scaled 5×7 font remains;
  5×7 is used strictly at 1× micro.
- **Flicker-free strip canvas (`obs_gfx.c/h`, `display.c/h`):**
  `display_draw_strips()` exposes `display.c`'s existing DMA strip buffer
  (`s_strip`, 0 extra SRAM) to a strip-clipped 2D canvas (`obs_render`). All
  headers, axes, tactile buttons, cards, apertures, segmented bars, mode sigils,
  and the Periscope prism/hex emblem composite in RAM before SPI DMA.
- **Shared chrome (`ui.c/h`):** Observatory telemetry header dock (sigil,
  Chakra Petch tuned frequency, meta tag, chamfered status pill, Signal Pink
  peak readout, FPS/SW rate), calibrated axis strip with tick marks, and
  chamfered two-line key/value tactile control buttons (`STEP`/`BAND`, `AVG`,
  `HOLD`, `MENU`, and `< - + >`).
- **Live Scope & Panorama (`scanner.c`):** Observatory Phosphor thermal
  waterfall palette (`obs_thermal_color`: Void Ink → deep emerald → Field Green
  → Calibration Yellow → Signal Pink → Paper Phosphor), dotted 10 dB / quarter
  graticules, 2 px luminous trace crest (Field Green live, Calibration Yellow
  pan), Signal Pink peak-hold trace and active peak diamond marker, subtle
  corner L-brackets, and 10 Hz header refresh (immediate on tune/mode/pause).
- **Signal Find (`find.c`):** octagonal pink-accented readout aperture, Chakra
  Petch Hero dB figure, horizontally centered 24-segment thermal meter with
  vertical peak-hold needle, calibrated dB axis, and thermal scrolling history.
- **Boot, Menu, Settings, About, Calibration, Orientation (`boot.c`, `menu.c`,
  `touch_cal.c`, `orient.c`):** full Observatory treatment in both portrait
  (240×320) and landscape (320×240, 2-column control deck on Home and 2×3 grid
  on Settings), with shared rect helpers for drawing and touch hit-testing,
  segmented boot/RAM/PSRAM bars, and target-lock calibration reticles.

**Verification:**
- **Host pixel proof:** compiled the real C UI modules into a native preview
  harness and visually inspected all 14 screens (portrait + landscape) for text
  fit, tick clearance, and alignment.
- **Build:** clean ESP-IDF v5.5.6 build (`periscope.bin` 0xd1210, 18% free);
  `check_no_tx.py` OK (0 of 19 banned symbols); `bank1_guard.ld` OK
  (`_iram_end` 0x40814980, `_data_end` 0x40818cd4, `_bss_end` 0x4081e410,
  7.0 KB headroom under `0x40820000`).
- **Hardware bench** (flashed to NM-CYD-C5, exercised all modes + Portrait ↔
  Landscape toggle via console `scan`/`pan`/`find`/`tap`):

| Mode | Portrait | Landscape |
|---|---:|---:|
| Live 20 MS/s avg 8 | 49.9 fps (14.0 ms draw) | 40.6 fps (18.1 ms draw) |
| Pan 2.4G avg 4 | 23.1 sweeps/s (14.8 ms draw) | — |
| Pan 5G whole band | 5.8 sweeps/s (17.1 ms draw) | — |
| Find 2437 MHz | 65.2 fps | 50.3 fps |

- Internal heap after full cycle: **65,535 B free** (min 33,432 B, largest
  31,744 B); `main` stack high-water mark 1,688 B free.
- Needs Will's eyes on the physical ST7789 panel.

---

## 2026-12-25 — Web flasher and CI build

**Why:** Will wants a browser flasher on GitHub for when the repo goes up.

**What:**
- `web/`: an ESP Web Tools page (`esp-web-tools` 10.5.2, pinned; its
  package lists `ESP32-C5` and ships a C5 flasher module) and `manifest.json`
  with one merged image at offset 0.
- `.github/workflows/firmware.yml`: builds in `espressif/idf:v5.5.6`, merges
  the images, stamps `git describe` into the manifest, uploads the binaries,
  deploys `web/` to GitHub Pages on pushes to main, and attaches the image to
  a release on `v*` tags. Not run yet (nothing is pushed).
- **Bug found:** a fresh clone built for the original ESP32 and failed
  (`GPIO_NUM_24` undeclared), because the target lived only in the untracked
  `sdkconfig`. `sdkconfig.defaults` now sets `CONFIG_IDF_TARGET="esp32c5"`.

**Bench:** a clean worktree of bbb9fe9 built from defaults only gave a
`sdkconfig` identical to the local one, check_no_tx OK, `_bss_end` 0x4081e3e0.
The merged image (901 616 B) flashed at 0x0, hash verified, and booted through
every self-test. Not yet tried: the page itself in Chrome (needs Pages or a
local https/localhost server and a person to click Connect).

---

## 2026-12-25 — Portrait and landscape; nav buttons

**Why:** Will asked for both orientations, and for the mode buttons to go:
modes are switched from MENU, and the controls become a universal `< - + >`.

**What:**
- New `ui.c/h`: one layout table per orientation (plot width, status,
  spectrum, axis and waterfall rects, 8 buttons). Scanner, Find, menu and boot
  screens size themselves from it; `DISPLAY_W/H` are now runtime values.
  - Portrait: plot 240 wide; options + MENU row at y 272, nav row at y 296.
  - Landscape: plot 256 wide; a 64 px button column on the right
    (`< >`, `- +`, three options, MENU).
- Buttons, all modes: `<` `-` `+` `>`, three options, MENU.
  - Live: `< >` retune by the step, `- +` change the rate (+ = narrower);
    options STEP / AVG / HOLD (hold now works in live too).
  - Pan: `< >` move the view by half a span, `- +` zoom; options BAND / AVG /
    HOLD.
  - Find: `< >` move the target by half the BW, `- +` widen/narrow the BW;
    options TONE / PKCLR / BACK.
  - The PAN/LIVE/FIND buttons are gone. Find is opened by a long press or the
    menu.
- Settings → SCREEN switches PORTRAIT / LANDSCAPE (saved, NVS `orient_land`);
  TURN 180 still works in both. Landscape is swap-XY + mirror, USB on the
  right. Touch maps through the same calibration (landscape x = portrait y,
  y = 239 − portrait x). The calibration run always fits upright portrait.
- Landscape waterfall: the panel's hardware scroll runs along the wrong axis
  there, so rows go into a PSRAM ring (150 KB) and the area is redrawn in
  software. The first version redrew every frame and cost about 19 ms per
  frame (live 40 → 22 fps, Find 66 → 28). Now every row is still stored, but
  the redraw runs at most every 80 ms.

**Bench** (injected taps; every button checked in both orientations):

| | Portrait | Landscape (every-frame redraw) | Landscape (80 ms) |
|---|---|---|---|
| Live 20 MS/s fps | 39.9 | 22.1 | 31.6 |
| Find fps | 66 | 28 | 51 |
| Pan 5G whole band, sweeps/s | 5.8 | 5.2 | 5.2 |
| Pan 5G 400 MHz | 8.1–8.6 | 7.0–7.5 | — |
| Pan 2.4W whole band | — | — | 6.5 |

Internal heap free after boot unchanged at 65.6 KB; `_bss_end` 0x4081e3d8.
Still needs Will's eye: how both layouts look, and touch accuracy in
landscape on real presses (only injected taps tested).

---

## 2026-12-25 — Panorama zoom and drag

**Why:** Will: the whole band at once is a good overview but hard to use.

**What:**
- The panorama shows a *view* inside the band. Zoom steps along a fixed
  ladder: the whole band, then 400 / 200 / 100 / 50 / 20 MHz (spans of 80% of
  the band or more are skipped). The view is centred on whole MHz and kept
  inside the band.
- Controls:
  - **OUT / IN** buttons (slots 3 and 4) zoom around the centre.
  - **Tap the trace** to zoom in around the tap; at 20 MHz a tap opens live
    mode there, as before.
  - **Drag sideways** (24 px or more) moves the view; in live mode a drag
    retunes.
  - **Long press** still opens Find (a drag cancels it).
  - **Band button** resets to the whole band.
- The sweep plans tunings and the FFT size for the view only, so zooming in
  also speeds it up. The peak hold clears on every view change.
- Status line shows the view edges and span ("PAN 5490-5510 20M ...").
  `pandump` reports lo_khz/hi_khz/zoom. New bench `drag <dx>` command.

**Bench** (injected taps and drags, avg 4, sweeps/s):

| Span | 5G | 2.4W | 2.4 |
|---|---|---|---|
| Whole band | 5.8 | 8.1 | 22.1 |
| 400 MHz | 7.4 | – | – |
| 200 MHz | 13.7 | – | – |
| 100 MHz | 21.0 | – | – |
| 50 MHz | 22.2 | – | 23.4 |
| 20 MHz (4 LOs) | 33.1 | 33.3 | 33.3 |

- IN then OUT retraces the same views. A drag of 60 / −120 px at 20 MHz moved
  the view by −5 / +10 MHz.
- At 20 MHz the view is stitched from 4 tunings with spur choice, against a
  single tuning in live mode.

---

## 2026-12-25 — Boot self-test screen; internal RAM 16.8 → 66 KB free

**Boot screen** (`boot.c`, replaces the P0 test pattern):
- Layout: title and version, one row per check with a detail and
  OK/FAIL/NONE/SKIP, a progress bar, and a bottom line that ends
  "READY  RAM x KB FREE  t S". Boot takes about 1.5 s plus a 1.2 s hold.
- Checks:

  | Check | What it does |
  |---|---|
  | DISPLAY | panel up |
  | PSRAM | size, 64 KB write/read pattern |
  | SETTINGS | first boot or loaded |
  | TOUCH | controller, calibration state |
  | SD CARD | size |
  | SD R/W | write and read back |
  | SPEAKER | chirp |
  | RGB LED | R/G/B |
  | I2C | device scan |
  | RADIO | init, tune 2437 |
  | CAPTURE | one 20 MS/s snapshot through the DSP: floor and gain |
  | CONSOLE | USB serial up |

- Each row logs its internal-heap cost (`boot:` lines). That is how the
  budget below was measured.
- Not seen yet: the look on the panel (Will).

**Where internal RAM went** (free 129 KB at app start):

| Step | Cost |
|---|---|
| Display | 10.9 KB |
| **Radio (Wi-Fi driver init)** | **73.7 KB** |
| DSP | 12.6 KB |
| Console | 11.8 KB |
| Rest | ~3.5 KB |

That left 16.8 KB free (largest block 15 KB).

**Fix 1: Wi-Fi driver buffers to their minimum** (sdkconfig.defaults):
- Static RX 16→2, static TX 16→2, RX management buffers 5→2, management
  short buffers 32→6. AMPDU TX/RX off, Wi-Fi NVS off.
- The driver only powers and tunes the receiver: mode NULL, no association,
  no data frames.
- Lead from Oscilla's notes (IDF forces 16 static TX buffers with
  SPIRAM_TRY_ALLOCATE_WIFI_LWIP). Measured here, not taken as authority.
- **Radio step: 73.7 → 24.9 KB.**
- Unchanged afterwards, A/B against the earlier runs:
  - capture check floor 75–80 dB, gain 76–81;
  - live 44–47 fps;
  - 5G pan 5.9 and 2.4W pan 8.1 sweeps/s;
  - Find 66 fps (AP +10 to +12 dB, quiet +5 dB);
  - stitched floors 2.4 5.9 dB and 5G 6.1 dB spread;
  - dsptest floors equal.

**Fix 2: statics, the tighter limit:**
- `_bss_end` was 0x4081fd48, only 0.7 KB under bank 1; enabling the
  FreeRTOS trace facility tripped the linker assert.
- Changes:
  - Spectrum buffers duplicated in scanner, Find and the boot check became
    one heap buffer (`dsp_work_db`).
  - The scanner's column, hold, valid and palette arrays and Find's history
    row moved to the heap.
  - `dsptest` buffers and the `tasks` list are taken from the heap only
    while those commands run.
  - Ring-buffer API in flash (`RINGBUF_PLACE_FUNCTIONS_INTO_FLASH`; its ISR
    functions stay in IRAM).
- `_bss_end` 0x4081e3a8: **7.1 KB headroom**, with the trace facility on.

**Fix 3: stacks from measurement** (new `tasks` command, after every mode
and the heaviest console commands):
- main had **584 B** left of 3584, now 4608 (1608 B left).
- console used 2.3 KB of 6144, now 4608 (2016 B left after tcap, dsptest
  and pandump).
- Unchanged: wifi 4.7 KB left, esp_timer 3.7 KB, sys_evt 2.4 KB, Tmr Svc
  1.8 KB, IDLE 1.3 KB. esp_timer stays as it is: the 5-minute heapmon
  printf runs there and wasn't caught in the window.

**Result:**
- Internal free after boot: **66.3 KB**, against 16.8 KB before; largest
  block 31.7 KB.
- No growth after cycling every mode.
- The lowest-ever mark, 33–34 KB, is set once during the radio's boot
  calibration and never again at run time.

---

## 2026-12-25 — Main menu, settings and about screens

**Why:** Will asked for a main menu. Before this, the device booted straight
into live mode and the controls were hidden (long presses, BOOT).

**Screens** (`menu.c`, own portrait layout):
- **Home:** five full-width tiles: LIVE, PANORAMA, FIND (on the last target),
  SETTINGS, ABOUT.
- **Settings:**
  - start in LAST mode or the MENU;
  - Find beeps on/off (the default for TONE);
  - Find LED on/off;
  - flip the screen;
  - recalibrate touch (the four-target routine, saved).
- **About:** version, build date, board and radio range, then uptime and
  internal RAM free/lowest and PSRAM free, refreshed every second.
  Receive-only notice.

**Buttons** in live and pan are now 4×2 (60 px wide). Slot 6 is FIND (Find on
the strongest column shown) and slot 7 is MENU, in both modes. Find's BACK
returns to wherever Find was opened from, the menu included.

**Start-up:** the menu on first boot, or always if START is set to MENU.
Otherwise the last of live/pan (and the pan band) is resumed.
- `settings.c` keeps these as one-byte NVS keys and writes only on change, so
  mode switches don't wear the flash.
- The live frequency isn't saved; it starts at 2437 MHz.

**Bench** (no touch here: new `tap <x> <y>` console command injects a press):
- Menu → Live → Menu → Pan → FIND → BACK (pan) → Menu → Settings, toggle,
  toggle → BACK → About → BACK → Find tile → BACK (menu): every step landed in
  the right mode and screen.
- After a reset the board resumed the panorama, 2.4 band.
- Internal heap after the run: 18043 free (224 bytes less than before, NVS
  entry bookkeeping for the new keys), lowest 15924, unchanged.
- The orientation is now known on the board ("upright variant 0"), so boot
  no longer waits 20 s.

**Not checked:** how the screens look. The layout, text fit and colours need
Will's eyes.

---

## 2026-12-25 — Faster wide-band panorama (smaller FFT per band)

**Why:** Will found 2.4W and 5G "slow as all heck" (4.9 and 3.3 sweeps/s at
avg 4).

**Where the time went** (5G, avg 4, per sweep of 79 LOs):

| Stage | Time |
|---|---|
| DSP | 181 ms |
| Tuning | 62 ms (0.79 ms per LO) |
| Capture | 13 ms |
| Draw | 15 ms |

A panorama column is 0.42 MHz (2.4), 1.9 MHz (2.4W) or 2.9 MHz (5G) wide,
but the 512-point FFT gives 39 kHz bins: 50–75 bins per column, of which the
column keeps only the maximum.

**Change:**
- `dsp_spectrum_n(..., log2n)` runs any size from 8 to 512 points from the
  same tables. The window and bit reversal are subsampled; the twiddle step
  is DSP_N/len.
- Levels are scaled by DSP_N/N, so the noise per bin reads as it does at 512
  points.
- The panorama picks the smallest FFT that gives at least 4 bins per column:
  256 points for 2.4, 64 for 2.4W, 32 for 5G.
- Each averaging step keeps 256 samples (×1, ×4 and ×8 blocks).
- The live view and Find still use 512 points. The `dsptest` A/B against the
  reference is unchanged (floors equal, max difference 0.7 dB).
- New `panfft <0|5-9>` console command forces the size for bench A/B.

**Profile** (512 points, cycles per sample): input 49, FFT 151, accumulate
33. The 1024-sample DC-blocker skip costs 33k cycles per capture; output is
77 cycles per bin.

**Result (sweeps/s):**

| Band | avg 1 before | avg 1 after | avg 4 before | avg 4 after |
|---|---|---|---|---|
| 2.4 | — | — | 16.5 | 23.1 |
| 2.4W | 8.2 | 11.1 | 4.9 | 8.1 |
| 5G | 6.1 | 8.3 | 3.3 | 5.8 |

At avg 1, tuning is now about half of each sweep (5G: 62 of 120 ms). It is a
fixed cost per LO, so the next lever would be fewer LOs, which costs
spur-avoidance candidates.

**Floor check** (selected learned floors, p95 − p5, after 20 s):

| Band | Spread |
|---|---|
| 2.4 | 5.1 dB (was 4.6 at 512 points) |
| 2.4W | 6.4 dB |
| 5G | 7.7–8.8 dB automatic, 8.2–8.3 dB at 512 points |

5G was alternated 512/auto/512/auto in the same session. Both sizes show the
same raised floors at 5262–5320 MHz (+5 to +6 dB), so that is in the room or
in the receiver, not an artefact of the smaller FFT. Columns read about
4.6 dB lower in absolute terms (maximum of 5 bins rather than 75). The
display is relative to the measured floor, so this doesn't show.

**Trade-off:** a narrowband (CW) signal reads 10·log10(512/N) lower against
the noise: 9 dB at 2.4W, 12 dB at 5G. Wide signals (Wi-Fi, video) read the
same. Live mode keeps the full resolution for narrow ones.

---

## 2026-12-25 — Heap monitor; overnight soak

- The board ran 5 h 57 min overnight in live mode (20 MS/s, avg 8) with no
  reset. Frame rate was 44.5 fps at the end against 44.7–45.9 fps at the
  start. Per-frame timings were unchanged.
- New `heap` console command: free, lowest-ever free (`min`) and largest
  block, for internal RAM and PSRAM, plus uptime. The same line is logged
  every 5 minutes (`heapmon:`, from the esp_timer task, so no new stack).
- Every allocation happens once at startup; nothing allocates per frame or per
  mode switch.
- Bench: six cycles through 2.4W pan, 2.4 pan, Find at 2437 and 5785, and live
  at 4 and 20 MS/s. Internal free was 18267 bytes before and after
  (min 15924, largest 15360). PSRAM free was 8157032 before and after; its
  minimum dipped transiently by 1.9 KB and recovered.

---

## 2026-12-24 — P4 Find mode (hot/cold on one frequency)

**What:** `find.c`. Hold a finger on the spectrum or waterfall for 0.6 s, in
live or pan mode, to open Find on the frequency under it. The console command
is `find <khz>`. BACK returns to the mode Find was opened from.
- **LO choice:** an integer-MHz LO 3–7 MHz away from the target, which keeps
  the target off the DC notch and inside the flat ±9 MHz passband. LOs whose
  predicted LO-tied spur (40/48 MHz model, P3 notes) falls within the band are
  skipped.
- **Capture:** 20 MS/s, 4 blocks per frame.
- **Reading:** the peak in the target band (BW 0.2/1/5 MHz) over the noise
  floor of the same capture. It is relative, so it holds while AGC moves the
  gain. Absolute levels need R-4 or manual gain.
- **Screen:** a big dB number, a heat-coloured bar with a peak marker, and a
  strength history in the hardware-scrolled area.
- **Beeps and LED:** Geiger-style beeps (off by default; TONE button), faster
  and higher with signal. The RGB LED goes blue → red. Both are off when Find
  is left.

**First attempt failed:** the readout was the smoothed per-frame reading.
Wi-Fi is bursty and a 150 µs capture usually misses the packet, so the
nearest AP (channel 6) read +2 to +7 dB, barely above a quiet channel. Fixed:
the readout is now the peak over the last 16 frames (about 250 ms), rising at
once and falling back slowly. The log also counts "hits", meaning frames 10 dB
or more over the floor.

**Bench (BW 1 MHz, about 66 fps, readout after 2 s):**

| Target | Shown | Hits per 2 s |
|---|---|---|
| 2437 (AP ch 6) | +13.0 to +16.6 dB | 12–15 / 134 |
| 2412 (ch 1) | +6 to +12 dB | 1–6 |
| 2495 (quiet) | +5 to +8 dB | 1–7 |
| 5785 (AP) | +6 to +12.5 dB | 1–4 |
| 5600 (quiet) | +4.9 to +5.6 dB | 0 |

The quiet baseline is about +5 dB, because the readout takes the maximum of
about 25 noise bins over 16 frames. On return the scanner restarts its stats
window. Its frame rate is unchanged (48 fps at 20 MS/s, avg 8).

**Still to do (with Will):** walk test towards a known emitter; check the
long-press feel; hear the beeps (speaker currently disconnected).

---

## 2026-12-24 — Portrait UI with hardware-scrolled waterfall; faster DSP

**Why:** Will expects most use in portrait (pocket, external antenna), with
the USB ports at the bottom. In the landscape view they are on the right edge.

**Display:**
- 240×320 portrait in the panel's native address order. Variant 0 has no
  mirroring; variant 1 is mirrored in both axes, the same picture turned 180°.
- The waterfall uses ST7789 hardware vertical scroll (VSCRDEF/VSCRSADD) over
  rows 120–271. Each frame writes one 240-pixel row and moves the scroll
  pointer, instead of redrawing 112 rows. The frame-memory row maths covers
  both variants (`display.c`).
- `display_text` now sends a whole line per transfer, not one per glyph; that
  alone took about 6 ms off each frame.
- Per-frame draw time went from 40 ms (landscape) to 21 ms with scroll, then
  15 ms with whole-line text.

**Orientation:**
- The touch calibration is converted mathematically from the landscape one
  (portrait x = 239 − landscape y, portrait y = landscape x) and saved under a
  new key. It isn't recalibrated.
- Which panel variant is upright depends on how the controller's mirror bits
  act. A one-tap check on first boot settles it: a yellow box shows on
  variant 0, and a tap near it or near its mirror picks the variant, saved in
  NVS. If nobody taps within 20 s, boot continues with variant 0 and asks
  again next time.
- Holding BOOT for 1 s turns the screen 180° (saved); a short press still
  pauses.

**Layout, top to bottom:**
- two status lines (mode, MHz, rate, avg, fps / peak);
- a 96 px spectrum;
- a frequency axis;
- the 152-row waterfall;
- six buttons in a 2×3 grid, 80×24 each.

**Panorama columns:** columns are now 0.42–2.9 MHz wide. A candidate LO may
use the usable part of a column (at least half of it), so no column in the
wide or 5 GHz bands is left with a single candidate. Before this change, 59
and 67 columns were.

**DSP (`dsp.c`):**
- The FFT uses 32-bit products. A per-block shift count from the input peak
  and a worst-case growth bound keeps every product inside int32 even for a
  full-scale tone.
- The first two stages run without multiplies.
- The separate mean pass is gone: the DC blocker starts from the first
  sample, and the 1024-sample skip is 8 time constants.
- dB of the mean is computed as dB of the sum minus dB of the block count, so
  there is no 64-bit divide per bin.
- `dsp.c` is built at `-O2`, with the hot loops in IRAM. `_iram_end` is
  0x40814580 and `_bss_end` 0x4081ee48, under 0x40820000.
- An 8-block spectrum takes **4.3 ms instead of 7.6 ms**. The profile (CPU
  cycles, console `dsptest`) is now FFT 48%, input 19%, accumulate 10%.
- **A/B against the P2 reference FFT** on the same captures (console
  `dsptest`):
  - in-band floors identical;
  - bins within about 1 dB, except up to 1.4 dB next to DC;
  - at 80 MS/s, bins far outside the analog filter (about 25 dB below the
    floor) read up to 8.7 dB high, a quantization floor. Spec §13 already
    says not to use those bins.

**Measured rates** (device log, 2 s windows):

| mode | setting | rate |
|---|---|---|
| live | 20 MS/s, avg 4 / 8 | 49.8 / 49.5 fps |
| live | 80 MS/s, avg 4 / 24 | 49.9 / 33.3 fps |
| live | 4 MS/s, avg 24 | 30.7 fps |
| pan 2400–2500 (14 LOs) | avg 1 / 2 / 4 / 8 | **26.6 / 22.1 / 16.5 / 11.1 sweeps/s** |
| pan 2200–2650 (58 LOs) | avg 4 | 4.9 sweeps/s |
| pan 5 GHz (79 LOs) | avg 2 / 4 | 4.7 / 3.3 sweeps/s |

Live mode tops out at about 50 fps: 15 ms of draw plus a tick yield every
fourth frame.

**Needs Will:**
- one tap on the orientation box after the next boot;
- a look at whether the picture is upright with the USB ports at the bottom
  (hold BOOT 1 s if it isn't);
- whether the waterfall scrolls cleanly.

---

## 2026-12-24 — P3: panorama sweep with LO-spur-aware stitching (in progress)

**Bench facts first** (all at 20 MS/s, mode 0; details in
`docs/spec-requests.md`, "LO-tied spurs", and R-4):
- Retune takes 1.09–1.36 ms. On quiet frequencies the level and gain are
  steady from the first sample, so no settle time is added beyond the
  1024-sample skip.
- The noise floor is flat to about ±2 dB across ±9.5 MHz.
- **Spurs move with the LO.** They are integer-boundary spurs of a 40 MHz and
  a 48 MHz reference, at offset d = LO − nearest multiple. They reach about
  +24 dB at 2.4 GHz. The old "Nyquist spur" is the d = 10 case.
- At 5 GHz, LOs from 5322 to 5394 MHz carry a comb within ±4.3 MHz of DC, up
  to +27 dB.
- The AGC gain index is 7 bits. Bit 27 reads as a flag: rare values 171–209
  appear, and their low 7 bits match the neighbouring samples. Until it was
  masked, it broke the idle-gain tracking. Spec request R-4 asks about this.
- AGC makes levels from different LOs incomparable whenever a capture catches
  a packet. There is no gain → dB table yet; R-4 asks for one.

**Panorama** (`scanner.c`; the PAN button, or `pan <band> <avg>` on the
console):
- Bands: 2400–2500, 2200–2650, and 5150–5850 MHz.
- Columns outside the receivable ranges (spec §7) are hatched, and no LO is
  spent on them.
- LOs sit every 8 MHz, from half a step below the band to half a step above.
  Each column has up to 3 candidate LOs inside their flat ±9 MHz window and
  outside the ±0.25 MHz DC guard.
- Per candidate, the column keeps a leaky-minimum floor (it rises at most
  0.2 dB per sweep). The floor is learned only from captures at that LO's idle
  gain, which is the highest per-capture minimum gain index; floors reset when
  that reference rises.
- Each column shows the candidate with the lowest floor, with a 2 dB
  hysteresis. A spur raises one LO's floor; a real signal raises all of them.
  This needs no spur model, so it also handles the 5 GHz comb.
- The display has a peak-hold trace (the HOLD button). Tapping a frequency
  opens it in live mode.

**Result, 2400–2500 MHz** (`pansel.py`, 25 s): 5 of 320 columns took a
non-nearest LO, each at a predicted spur:
- 2408 MHz (LO 2404, +26 dB);
- 2432 MHz (LO 2436);
- 2448 MHz (LO 2444).

The stitched floor is flat to 4.6 dB (p95–p5), with the worst column 3.8 dB
above the median. Before the gain-mask fix the same test picked 110 columns
for the wrong reason (AGC).

**Sweep rate, measured** (device log, 2 s windows, 2400–2500 MHz, 14 LOs):

| avg | sweeps/s | per sweep: tune / capture / DSP / draw (ms) |
|---|---|---|
| 1 | 12.4 | 8.4 / 1.1 / 19 / 40 (13 LOs, before edge LOs) |
| 2 | 11.1 | 8.4 / 1.5 / 30 / 40 (13 LOs) |
| 4 | 8.3 | 9.2 / 2.3 / 56 / 41 (14 LOs) |
| 8 | 6.2 | 8.5 / 3.5 / 96 / 40 (13 LOs) |

The 2200–2650 band (57 LOs) runs at 2.9 sweeps/s at avg 4. The 5 GHz band
(79 LOs) runs at 2.0 sweeps/s at avg 4 and 2.9 at avg 2. DSP takes about 1 ms
per FFT block and dominates, followed by the 40 ms landscape redraw.

**Known emitters** (60 averaged sweeps, `panavg.py`; AP list from the host's
cached scan, BSSIDs not recorded):
- **2.4 GHz:** activity covers 2412–2472 MHz, where the channel 1, 6, 7 and 11
  APs are, plus Bluetooth. 2489–2500 MHz is at the floor. A 15 s peak hold
  fills most of 2402–2488, which fits Bluetooth hopping.
- **5 GHz:** activity covers 5180–5256 (the channel 44 AP, probably 80 MHz
  wide) and 5730–5800 (channels 149/157). 5400–5700 (DFS, no APs) is at the
  floor.
- Remaining artifacts: two 5 GHz comb columns (5328, 5333 MHz) were still
  showing in one 30-sweep run while floors converged. Some wide 5 GHz columns
  (2.2 MHz) have only one candidate.

**Not done:**
- The gate wants known emitters in the right places. The AP channels are
  consistent with what the sweep shows, but a controlled emitter (a phone
  hotspot on a chosen channel) would be cleaner. That needs Will.
- Gain compensation waits on R-4 or manual gain.
- Next: the portrait UI. Will says most use will be portrait, with the USB
  ports at the bottom; in the current landscape view the USB ports are on the
  right edge.

---

## 2026-12-24 — P2 gate met

Will checked the device screen: the spectrum and waterfall look right and run
smoothly. Combined with the measured 14–20 fps (previous entry), the P2 gate
is met.

---

## 2026-12-23 — P2: on-device spectrum and waterfall, frame rate measured

**What runs:** after boot, `scanner_run()` (`main/scanner.c`) replaces the P0
touch/LED loop. Each frame does four things:

1. `capture_snapshot_fast()` captures into bank 1. Sentinels are written only
   around the end, and the samples are read in place under `capture_lock`.
2. `dsp_spectrum()` (`main/dsp.c`) processes the samples, all in fixed point:
   - mean removal, the P1 software DC blocker (Q4, shift 7);
   - a Hann window and a 512-point radix-2 FFT;
   - |X|² averaged over 4/8/16/24 blocks after a 1024-sample settle skip;
   - output in dB×10.
3. The noise floor is the median of the central 70% of bins excluding DC ±2,
   smoothed exponentially.
4. The display is redrawn:
   - status line with MHz, rate, peak and fps;
   - frequency axis;
   - 80 px spectrum, 60 dB tall, with a 10 dB grid;
   - 112-row waterfall: a ring buffer of pre-swapped RGB565 in PSRAM, painted
     through the new `display_render()` row callback;
   - five buttons: F−, F+, step (1/5/20 MHz), rate (80/40/20/10/4 MS/s),
     averaging (4/8/16/24).

Controls:
- Tap the spectrum or waterfall to tune there (nearest MHz).
- BOOT pauses and resumes.
- The host console keeps working. `tune` is followed by the scanner. A new
  `scan <rate> <avg>` command sets the table indices for bench sweeps.

**Bug found on the bench:** `db10()` divided by 25600 instead of 256000, so
levels were 10× too large and the 60 dB display was really showing 6 dB. It
printed a floor of 788.8 "dB". Fixed; the floor now reads 63–84 dB
(uncalibrated, and it moves with AGC).

**Frame rate, measured** at 2462 MHz (Wi-Fi ch 11, the P1 known signal). These
are 2 s windows from the `scan:` log, taken with `fpssweep.py` (scratch):

| rate MS/s | avg 4 | avg 24 |
|---|---|---|
| 80 | 19.8–20.0 | 14.2–14.8 |
| 40 | 19.6 | 14.3–17.3 |
| 20 | 19.8–20.0 (avg 8: 17.6–19.4) | 14.2 |
| 10 | 19.9 | 14.2–16.7 |
| 4  | 20.0 | 14.0–14.2 |

Per frame:
- capture 0.1–3.4 ms (3.4 ms is the 4 MS/s, 24-block worst case);
- DSP about 0.9 ms per FFT block, so 22 ms at 24 blocks;
- **draw about 40 ms**, the 192 redrawn rows at 40 MHz SPI.

Draw is the bottleneck and caps the rate at about 20 fps. Every setting stays
above the 10 fps gate.

**Memory:**
- statics end at `_bss_end` 0x4081dcd0 (limit 0x40820000);
- DSP buffers are on the heap;
- the waterfall ring is in PSRAM.

**Not done / notes:**
- Gain is AGC only; manual gain waits on spec open question 3.
- The waterfall scrolls in software. Panel hardware scroll (VSCRSADD) runs
  along the panel's native 320-line axis, which is horizontal in this
  landscape layout. Using it would mean a portrait UI or a sideways waterfall,
  so it is left as a later option. It would cut most of the draw time.
- Peak levels on Wi-Fi swing from +2 to +50 dB between windows, which is
  expected for bursty traffic.
- The on-screen result still needs Will's visual check (photo).

---

## 2026-12-23 — P1 closed

Will called P1 done with the software DC blocker as the DC fix. Chip DC
calibration (spec §10) was evaluated and gave **no measurable improvement**
(previous entry). `dccal` stays as a console command and is never run
automatically, since each run is a D-6 emission for no benefit. Hardware
DC-DAC steering (spec §10.3) is noted as an optional later improvement; it
needs manual gain, which is still spec open question 3.

---

## 2026-12-23 — P1: chip DC calibration per R-3 runs, but doesn't reduce the spike

- Spec §10 steps 0–7 in `capture_dc_cal()`: PHY lock, link-time wrap of
  `phy_chip_set_chan_ana` (IRAM, passes through unless calibrating), counting
  wrap of `phy_set_rx_gain_cal_dc` (staleness: `dccal_fresh` in each `@CAP`),
  full retune at the end. Statics: `_iram_end` 0x40813e80, `_bss_end`
  0x4081d3e0.
- Verified: the PHY asked for 2432 MHz twice per calibration and both calls
  were redirected to our LO; the receiver is alive after the retune; no
  background DC re-measurement during the tests.
- **Failed bench check:** spike at 2380 MHz 23.2 dB before → 27.5 dB after
  (6 snapshots); 2350 25.1 → 24.3; 2484 29.6 → 22.9 (AGC busy, noisy). The
  2.4 GHz DC tables in `phy_param` move by only ±1–2 counts between the boot
  calibration (2432), 2380 and 2350. The offset we see isn't the one this
  calibration corrects. Reported in `docs/spec-requests.md` (R-3, bench result).
- Added a read-only `pp <off> <len>` console dump of `phy_param`.
- The software DC blocker (−2 dB or lower at every test frequency) remains the
  working fix.

---

## 2026-12-23 — P1: chip DC calibration (spec §10) tried; receiver goes dead

- **D-6 decided** (Will): PHY calibration emissions on retune are accepted
  (ISM bands, legal), extending D-3. AGENTS.md invariant 2 updated. Keep the
  TX-skip flag and log each calibration call; no deliberate transmit features.
- `dccal` console command = spec §10 steps 2–6. Step 1 (the
  `phy_chip_set_chan_ana` wrapper) is not in the spec, so it was skipped.
  `phy_param` is 0x438 bytes, so the offsets were read as bytes; band byte = 0 at
  2.4 GHz; flags `0x008094b8` → `0x00809438` (0x280 cleared) → `0x008094b8`.
  The calls take 5.6–7.5 ms.
- **Failed:** after the call the receiver outputs a constant (I/Q std 0) at all
  six test frequencies. The §7 post-tune sequence (new `rxon` command) doesn't
  restore it; a full retune does, but the DC spike is back to uncalibrated
  (2380 MHz: 25.1 → dead → 26.7 dB; 2484: 25.8 → dead → 32.4 dB).
- Blocked on R-3 question 3 (`docs/spec-requests.md`). The software DC blocker
  still works in the meantime.
- Will unplugged the speaker; nothing depends on it.

---

## 2026-12-23 — P1: DC spike measured and removed in software

**Baseline** (no calibration, 3 snapshots each, 20 MS/s, centre FFT bin vs the
median of bins 4–40 either side, `tools/periscope_cap.py` `dc_spike_db`):
quiet frequencies at gain index 80 show **19–32 dB** spikes (mean offset 10–30
codes, noise ~20 RMS): 2350 26.6, 2380 21.7, 2484 29.6 dB. Busy Wi-Fi
channels, where AGC lowers the gain: 2412 13.3, 2437 5.4, 2462 6.4 dB.

**Software removal, on the same captures:**

| MHz | raw | mean removed | per-gain mean | DC blocker a=0.99 |
|---|---|---|---|---|
| 2350 | 26.6 | 12.8 | 12.8 | −2.3 |
| 2380 | 21.7 | 11.2 | 11.2 | −2.2 |
| 2412 | 13.3 | 7.6 | 7.1 | −6.6 |
| 2437 | 5.4 | −1.4 | −4.2 | −14.1 |
| 2462 | 6.4 | 1.5 | −2.2 | −9.5 |
| 2484 | 29.6 | 14.3 | 9.8 | −0.5 |

Mean removal leaves 10–14 dB: the offset drifts within a snapshot. A
one-pole DC blocker, y[n] = x[n] − x[n−1] + 0.99·y[n−1] (corner ≈ 32 kHz at
20 MS/s), after mean removal, puts the centre bin at or below its neighbours
everywhere. Cost: a notch about ±32 kHz wide at the LO. It's pure DSP on
received samples: no radio call.

**Spec §10 not run.** Its no-transmit guarantee (clear `0x280` at
`phy_param + 148`) is unverified on our `5695f4f` library, and `phy_rx_cal.o`
links the tone function. Questions in `docs/spec-requests.md` R-3, marked
not blocking.

---

## 2026-12-23 — P1: first direct captures, Wi-Fi OFDM seen at 2462 MHz

- **`adctrig` arguments confirmed** from the backup of the removed code:
  `(count − 1, 0, 0, divider × 2, 0, 0, 0, 0, 0)`; the two runs were
  `(16379, 0, 0, 4, …)` and `(999, 0, 0, 4, …)`. Spec §6.1: no transmit path
  with these. The earlier "could not rule out an emission" is resolved: it
  did not transmit. `adctrig` stays banned; we don't need it.
- **Direct capture per spec §3.1 works**, interrupts on (the critical section
  is gone, per the spec correction). Done = bit 18. Lane value: the spec's
  formula (`0x006DA658`), not its printed hex `0x006C1658`; reported in
  `docs/spec-requests.md`. 16,380 samples at 20 MS/s in 820 µs, contiguous at
  `0x40830000`, sentinel untouched elsewhere.
- **Gate signal:** 2462 MHz (Wi-Fi ch 11, host sees an AP at signal 92), best
  of 40 snapshots: a ~585 µs packet plus shorter bursts; spectrum flat
  2453.2–2470.8 MHz (17.6 MHz, centred on 2462) with a notch exactly at
  2462.0 (the OFDM DC null). Gain index (bits 20–27) changes across the
  packets as the AGC follows them. 50 of 16,380 samples clipped.
- 2437 MHz (ch 6) best-of-40 was busy for the whole 819 µs with an
  asymmetric ramp up to a sharp edge at 2440.8 MHz, gain index fixed at 80.
  Not a clean OFDM shape; not explained yet.
- Captures are in `captures/` (gitignored), not committed.

**P1 still open:** per-frequency DC calibration (spec §10) not done, so the
gate's "DC spike reduced after calibration" is unshown. Tuning mode 1 still
unused.

---

## 2026-12-23 — P1 capture spike: infrastructure done, capture blocked on the spec

**Done (bench-verified where noted):**
- **Bank 1 reserved from the heap** (`components/bank1_guard/bank1_reserve.c`,
  linked `WHOLE_ARCHIVE` so the table entry can't be dropped). `heap_init`
  now lists internal RAM at `0x4081D360` (11 KiB) then `0x40840000`: nothing
  in `0x40820000`–`0x4083FFFF`. `[bench]`
- **Transmit ban** (`tools/check_no_tx.py`, POST_BUILD): fails the build if
  any of 19 banned symbols is in the ELF, or if our sources call a tone /
  `esp_phy_*` function. Negative test: a live call to `esp_phy_tx_contin_en`
  failed the build. (A first negative test with an unreferenced pointer
  proved nothing: gc dropped it before the check.) `phy_start_tx_tone_step`
  can't be banned by presence: stock `phy_tx_cal`, `phy_rx_cal`, `phy_pwdet`
  (the D-3 boot calibration) link it.
- **Radio up** per spec §7: Wi-Fi mode NULL (no interface), RAM storage, PS
  off, promiscuous with filter 0. Boot log: `mode : null`, sniffer on. First
  boot did a full calibration (no saved data). `[bench]`
- **Console** on native USB (`tune`, `cap`, `best`, `rd`, `hold`, `ping`) and
  host tool `tools/periscope_cap.py` (CRC-checked hex transfer, saves to
  `captures/`, decodes I/Q, plots).
- Wi-Fi IRAM options off. Statics: `_iram_end` 0x40813e00, `_data_end`
  0x408180fc, `_bss_end` 0x4081d340 (11.4 KB headroom; Wi-Fi .bss is most of
  it). Internal heap after radio start: 37 KB free, largest block 20 KB.

**Failed / stopped:**
- **`adctrig()` crashed and is now banned.** Inside the critical section it
  aborted in `lock_acquire_generic`: it prints through `phy_printf`. Looking
  at why, its relocations show it calls `phy_start_tx_tone_step`,
  `trig_tx_frame` and `ble_rx_start`. Whether those run with ESP-SDR's
  arguments is not in the spec. **It ran twice** (`cap 2 16380`, `cap 2
  1000`), each time up to its print and then the board rebooted; I cannot
  rule out that those two calls emitted a tone or frame. Cert-test option
  removed; `adctrig` and `trig_tx_frame` banned. Spec request R-1.
- **Direct register capture does not start.** Engine position stays 0, no
  done bit, no data, across trigger holds 0–300 µs and dividers 0/2/5.
  Something outside spec §3 is needed. Spec request R-2
  (`docs/spec-requests.md`).
- Open: `phy_set_chanfreq` mode 1 not used (spec: changing mode reruns the
  full channel calibration; not known whether that includes the loopback
  tone, so mode 0 only).

---

## 2026-12-23 — Board extras: RGB LED, speaker, I²C scan; D-3 decided

- **D-3 decided** (Will): boot calibration is the one accepted emission.
- **WS2812 (GPIO27):** RMT TX at 10 MHz with the IDF bytes encoder
  (0 = 0.3/0.9 µs, 1 = 0.9/0.3 µs), GRB, latch > 50 µs. Brightness 40/255.
  Boot blinks R, G, B; each BOOT press steps off → red → green → blue →
  white → off. Will confirmed every colour and that it turns off. Bench-tagged.
- **Speaker (GPIO26 → SC8002B):** LEDC square wave, 25 % duty. Two-note
  chirp at boot and a click per BOOT press. Will heard both, speaker on the
  2-pin "Speak" header. Bench-tagged.
- **I²C (CN1, SCL 8 / SDA 9):** probe of 0x08–0x77 with internal pull-ups:
  0 devices. Nothing is attached (Will: the "I2C speaker" was the 2-pin
  speaker), so 8/9 stay unverified.
- No GPS fitted; the other Grove connector and FPC2 have nothing attached.
- One USB drop right after an LED cycle: Will had pressed RST. Not a
  brown-out. The serial logger now survives reconnects.
- Statics now: `_iram_end` 0x4080f900, `_data_end` 0x40811aa4,
  `_bss_end` 0x40812bf0 (limit 0x40820000, headroom 54,288 bytes).

---

## 2026-12-23 — P0 bring-up on hardware

**Board:** NM-CYD-C5 (PCB also says ESP32-2432S028, display TPM408-2.8),
ESP32-C5HR8 rev v1.0, 8 MB in-package PSRAM, 16 MB flash, MAC
38:44:be:28:52:14. Connected on native USB (USB3), `/dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_38:44:BE:28:52:14-if00`.
Details in `docs/hardware/nm-cyd-c5.md`.

**Factory backup:** `esptool --chip esp32c5 read_flash 0 ALL` → 16 MiB in
`~/periscope-backups/` (outside git), SHA-256 `6bb9d866…fa2f2b`, then
`verify_flash` against the chip: digest matched. The IDF venv's esptool is
v4.14, which uses `read_flash` (underscore) rather than `read-flash`.
No Write-timeout / ROM-park problem flashing over USB-Serial/JTAG.

**Results:**
- Display: text and test pattern drawn. First flash had inversion on and
  every colour came out as its complement (black→white, red→cyan); inversion
  off fixed it. Orientation (swap-XY + mirror-X) was right first time.
- Touch: responds; raw ~430–3630. 4-point affine calibration stored in NVS
  (worst residual 2.4 px); axes are swapped against the screen. 256 mapped
  touches logged; Will confirmed the dots track the finger.
- SD: first boot `sdmmc_card_init failed (0x107)` because no card was in.
  With a card: SDHC 14,910 MB at 20 MHz, `/sd/p0test.txt` written and read
  back identical. The test file stays on the card.
- **BOOT button is GPIO28, not GPIO0.** With a logger on both pins, four
  presses gave clean low/high pairs on GPIO28 and nothing on GPIO0. (The C5
  boot strap is GPIO28; the second-hand map's GPIO0 looks carried over from
  the classic-ESP32 CYD.) A first round of presses was lost because the board
  was being reflashed with no logger attached.
- **Backlight GPIO25:** firmware blanked it while BOOT was held; Will saw the
  screen go dark. High = on.
- Pins bench-tagged in total: 1, 2, 6, 7, 10, 23, 24, 25, 28; GPIO0 marked
  "not BOOT".
- Section ends with calibration code: `_iram_end` 0x4080ec00, `_data_end`
  0x40810c9c, `_bss_end` 0x40811d80 (limit 0x40820000).

**P0 gate met** (text on display, touch logged, SD write/read-back, pin
table tagged).

**Not checked yet:** display reset wiring, whether GPIO0 is free, GPS (4/5), I²C (8/9), speaker (26), WS2812 (27).

---

## 2026-12-23 — P0 bring-up: firmware scaffold (host only, not yet on hardware)

**Done (host):**
- `firmware/`: ESP-IDF v5.5.6 app, target esp32c5, 16 MB flash, PSRAM on
  (quad), `-Os`. No radio is started in this image.
- Shared SPI2 bus with one recursive app-level lock (`main/bus_lock.c`) held
  for every display draw, touch sample and SD file operation. All chip
  selects are driven high before the bus comes up so SD init clocks can't
  reach the panel or touch controller.
- ST7789 via `esp_lcd` (landscape 320x240, 40 MHz, invert on, RGB; all
  guesses until seen on the panel). Test pattern: "TL" corner mark, R/G/B
  bars, status lines. Our own 5x7 font (`main/font5x7.c`).
- XPT2046 polled at 2 MHz: Z1/Z2 pressure, median of 5 X/Y reads, raw
  coordinates logged and shown. Press threshold z > 300 is a guess.
- SD via `esp_vfs_fat_sdspi_mount` at `/sd` (never formats), write/read-back
  self-test of `/sd/p0test.txt`. BOOT button (GPIO0) presses logged.
- Pins in `main/board_pins.h`, all marked UNVERIFIED like the table.
- **Bank-1 guard** (`components/bank1_guard/bank1_guard.ld`, linked with
  `target_linker_script`): asserts `_iram_end`, `_data_end`, `_noinit_end`,
  `_bss_end` <= `0x40820000`.

**Evidence:**
- `idf.py build`: OK, 0 warnings. App 0x4b570 bytes.
- Section ends (`nm build/periscope.elf`): `_iram_end` 0x4080e480,
  `_data_end` 0x4081043c, `_noinit_end` 0x4081043c, `_bss_end` /
  `_heap_start` 0x40811500. Headroom to bank 1: 0xeb00 (60,160 bytes).
  `idf.py size`: HP SRAM .text 58,412, .data 8,124, .bss 4,288.
- Assert negative test: a temporary 64 KiB `.bss` array failed the link with
  `Periscope: .bss (_bss_end) reaches SRAM bank 1 (0x40820000)`. Reverted;
  rebuild back to `_bss_end` 0x40811500.

**Failed / fixed on the way:** first build missed `<stdbool.h>` in
`display.h` and `esp_timer` in `main` REQUIRES.

**Not done:** factory flash backup, flashing, every bench check. No board on
USB yet (`/dev/serial/by-id` absent). Bank 1 is not yet reserved from the
heap (P1), so heap buffers may still land in it for now.

---

## 2026-12-23 — Project started

**Why a separate project.** I checked whether Oscilla's probe could host the
C5 capture as an extra mode. It can't without slowing its main firmware down.
The dump engine needs all static sections below `0x40820000`. The probe image
ends at `0x40831020`. With every supported IRAM option moved to flash (Wi-Fi
and PHY fast paths, BLE controller in flash, code run from PSRAM) it still ends
at `0x40825a68`, 23 KB too high. FreeRTOS, the PHY library's own IRAM and
logging can't be moved with supported options. The probe also has no 8 free
pads for the PARLIO path. So the capture gets its own device.

**Hardware chosen:** an NM-CYD-C5 that Will already has (D-1).

**Done:**
- Repo scaffold: README, AGENTS/CLAUDE, MIT licence, NOTICE, decisions,
  roadmap.
- Clean-room process (`docs/CLEAN-ROOM.md`) and the first facts-only spec
  (`docs/c5-capture-mechanism.md`). Its author session read ESP-SDR and ESPsoup
  source, so that session must not write firmware.
- Checked on the host: all 14 private PHY symbols the spec relies on are
  exported by our ESP-IDF v5.5.6 libraries.
- Board notes from a second-hand pin map. They are unverified; the vendor repo
  was unreachable.

**Not done / open:** no firmware yet. D-3 (boot-calibration emission) needs
Will. Spec open questions 1–6.
