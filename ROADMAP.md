# Roadmap

Each phase has an exit gate. A phase is done only when its gate is shown, on
hardware where the gate says so.

## P0 — Board bring-up

- [x] Identify the exact board revision; photograph its markings.
- [x] Back up the factory flash (`esptool --chip esp32c5 read-flash 0 ALL`)
  before the first write.
- [x] A minimal ESP-IDF v5.5.6 app with the display, polled touch, SD and the
  backlight working, all on one SPI lock.
- [ ] Verify every pin in `docs/hardware/nm-cyd-c5.md` and tag each one
  bench-verified.
  (2026-12-23: the display, touch, SD, backlight, BOOT, speaker and WS2812 pins are done;
  GPIO0 is not BOOT. GPS 4/5 has no GPS fitted, and I²C 8/9 has no device attached.)

**Gate:** text on the display, touch coordinates logged, a file written to SD
and read back, and the pin table updated with bench tags. **Met 2026-12-23**
(see WORKLOG).

## P1 — Capture spike

- [x] Link-time reservation of bank 1, plus the static-section assert.
- [x] Radio bring-up and tuning (spec §7), and one snapshot through `adctrig`
  (spec §6). Sentinel fill to detect a short capture.
  (2026-12-23: done with the direct sequence, spec §3.1, instead of `adctrig`,
  which stays banned.)
- [x] Resolve spec open questions 1 and 2 on the bench. (Done = bit 18; lane =
  the formula value 0x006DA658.)
- [x] Per-frequency DC calibration (spec §10) checked on our PHY library.
  **Evaluated 2026-12-23: no measurable improvement.** It runs per R-3 (wrapper
  verified, receiver alive after the retune), but the spike stays at 23–28 dB.
  The code and the `dccal` command were removed on 2026-12-24 after the
  pre-publish audit: no benefit, and the code closest to prior work. **The fix is the
  software DC blocker** (19–32 dB down to ≤ 0 dB over neighbouring bins).
- [ ] Optional, later: hardware DC-DAC steering (spec §10.3). Needs manual gain
  (spec open question 3).

**Gate:** a known signal at a known frequency shows up in a host plot of a
captured snapshot. Candidates: a Wi-Fi AP's channel; an 802.15.4 emitter on a
set channel (2405 + 5·(k − 11) MHz); a BLE advertiser on 2402/2426/2480 MHz.
DC spike reduced after calibration. Statics below `0x40820000`.
**Met 2026-12-23** (Will): Wi-Fi OFDM at 2462 MHz in a host plot; DC spike
removed by the software DC blocker; statics end 0x4081d3e0.

## P2 — Spectrum and waterfall on the device

- [x] On-device FFT (256–1024 bins, windowed, averaged), DC handling, and an
  in-band noise-floor estimate. Uses 512 bins, Hann, 4–24 averages, the P1
  DC blocker, and a median floor.
- [x] A spectrum line and a waterfall on the ST7789. Portrait uses the panel's
  hardware scroll. Landscape keeps the rows in PSRAM and redraws them in
  software, at most every 80 ms, because the hardware scroll runs along the
  wrong axis there.
- [x] Touch to set the frequency, span and rate. AGC gain only; manual gain
  waits on spec open question 3.

**Gate:** live spectrum and waterfall at at least 10 frames/s on a known
signal, with the frame rate measured, not estimated.

*Status:* frame rate measured at 14.0–20.0 fps across all rate and averaging
settings on 2462 MHz Wi-Fi (WORKLOG 2026-12-23). Will checked the screen on
2026-12-24: it looks right and runs smoothly. **Gate met.**

## P3 — Panorama

- [x] Step the LO across 2.4 GHz and 5 GHz and stitch the steps, skipping
  ranges the chip can't receive. Uses 8 MHz LO steps. Each column comes from
  the LO with the lowest idle-gain floor, which routes around LO-tied spurs.

**Gate:** a full-band 2.4 GHz sweep rate measured on hardware, with known
emitters in the right places.

*Status:* measured 11.1–26.6 sweeps/s over 2400–2500 MHz (avg 8 to 1,
portrait build, WORKLOG 2026-12-24). The busy channels line up with the host's AP list at 2.4 and
5 GHz. **Controlled emitter check passed 2026-12-24:** a laptop AP on channel
165 showed +44 to +45 dB over "off" in two on/off cycles, all top columns at
5814–5843 MHz. That is with the panorama at a forced gain (spec §9.1), and
with the 5 GHz range widened to 5850 MHz (WORKLOG). **Gate met.**

## P4 — Find

- [x] Hot/cold power readout on one frequency, with an audio tone on the
  speaker. Status: implemented and bench-measured (AP channel +13 to +17 dB
  against +5 dB on a quiet channel); walk test passed (Will, 2026-12-24:
  the beeps rise and fall with distance).
- [ ] Optional GPS (P5 connector; no GPS is fitted on this board) heatmap, kept on the SD card only.

## Lite — Periscope on the original ESP32 (D-1)

- [x] Clean-room capture spec (`docs/esp32-capture-mechanism.md`), chip and
  board layers, one codebase, releases tagged `lite-v*`.
- [x] Stock 2.8" (ESP32-2432S028R) and 3.5" (E32R35T): Live, Panorama
  (2.4 and wide 2.4), Find and Tune; web flasher per board.
- [x] One 2.8" image for the resistive revisions: first-boot display check
  and LED question, kept in NVS by MAC. Bench: two 2.8" boards that differ
  in column order both settle.
- [ ] 3.5" LED and speaker pins checked on the bench.

**Gate:** Live, Panorama and Find each shown on both Lite boards, and a 2.8"
of another revision settles through the first-boot check alone.

## P5 — What's that signal? (classification)

Every signal on screen gets a label and a confidence. A wrong label is worse
than "unknown". Our captures cover under 1 % of airtime, so duty cycle and
burst behaviour are judged over many frames, never from one.

- [x] Find reads wide signals (gain-referred level over a slow quiet floor;
  WORKLOG 2026-12-24). A near AP went from +5-10 dB and 0-2 % hits to
  +55-75 dB and 35-78 %; quiet channels unchanged.
- [x] Signal tracker: per detected emitter, occupied bandwidth, centre
  against the channel grids, hit rate over frames, movement (hopping,
  drift), top flatness, level, last seen. Fed by a survey at 40 MS/s with
  the LO on each Wi-Fi channel centre (`survey.c`, `signals.c`).
- [ ] 2.4 GHz classes (C5 and Lite): Wi-Fi (20/40 MHz OFDM on the channel
  grid, bursty), BLE (2 MHz bursts, advertising on 2402/2426/2480), classic
  Bluetooth (1 MHz, hopping over 79 channels), microwave oven (wide,
  drifting, 2440-2470, on/off with the mains), narrow constant carrier,
  internal spur (our own LO-tied spurs, never an emitter), unknown.
  Status: implemented. Bench 2026-12-24 (C5 and 2.8"): Wi-Fi on channels
  1, 2 and 6/7 as nmcli lists them, BLE ADV at 2426, BT hopping; no false
  labels after the microwave duty floor. Microwave oven test pending.
- [ ] 5 GHz classes (C5): Wi-Fi 20/40/80, analog video (continuous 6-20 MHz
  FM with a strong carrier, on the FPV tables), digital video (continuous
  wide OFDM off the Wi-Fi grid or with no beacon gaps). No FPV transmitter on
  hand: these are built from the band plans and checked against Wi-Fi only
  (no false "FPV").
- [ ] UI: label chips on Live and Panorama traces, the label in Find's
  header, and a Signals list (label, frequency, width, level, last seen;
  tap opens Find). Status: implemented (Home tile 04 SIGNALS); visual
  check on each board pending.

**Gate:** on the bench, Wi-Fi, BLE and a microwave oven are each labelled
correctly at least 9 times in 10, and plain Wi-Fi never shows a video/FPV
label over a set time. An analog 5.8 GHz camera or VTX joins the gate when
one is available.

## P6 — Alerts

- [ ] Background watch: sweeps the chosen bands while the screen sleeps or
  sits on Home.
- [ ] Rules per class, e.g. video/FPV on 5.8 GHz, a new constant carrier, a
  channel's non-Wi-Fi occupancy over N %. Defaults on: video/FPV and
  "unknown strong wideband".
- [ ] Feedback: beep pattern, LED colour, a banner with label and frequency;
  tapping it opens Find on that signal. Hysteresis and a cooldown.
- [ ] Settings: rules, sensitivity, quiet mode.
- Receive-only: alerts are local (screen, speaker, LED).

**Gate:** with the screen asleep, a microwave oven switched on raises one
alert within 10 s and no repeat during its run; an hour on a desk with
ordinary Wi-Fi and Bluetooth raises no alert under the default rules.

## P7 — Survey logging to SD

- [ ] One CSV file per session on the SD card. The header records firmware
  version, board, gain mode and sample rate. Rows per sweep (or every N s):
  time, band, per-channel occupancy and level, and each classified signal
  (label, centre, width, level, confidence).
- [ ] Time from session start; GPS time and position columns when a GPS is
  fitted (empty when absent). Optionally set the clock from the web
  console.
- [ ] `tools/` report: occupancy heatmap per channel over time, and a table
  of emitters by class.
- Logs are field data: never committed. No MACs or SSIDs are captured.

**Gate:** a one-hour session logs without gaps or SD errors, and the report
tool turns it into a heatmap and an emitter table that match what the
screen showed (spot-checked against Panorama during the run).

## Later

- Link with Oscilla (waits until Oscilla is done).

- PARLIO gap-free path (D-4).
- CYD + C5 backpack (D-1).
- Periscope Lite on more ESP32 boards (the capacitive JC2432W328C needs its
  own image: its touch interrupt is the backlight pin on the others).
