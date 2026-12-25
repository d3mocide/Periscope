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
  against +5 dB on a quiet channel); walk test with Will pending.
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

## P5 — What's that signal?

- [x] Find reads wide signals (gain-referred level over a slow quiet floor;
  WORKLOG 2026-12-24). A near AP went from +5-10 dB and 0-2 % hits to
  +55-75 dB and 35-78 %; quiet channels unchanged.

- [ ] Classify 2.4 GHz emitters by their shape: Wi-Fi, BLE, microwave
  ovens, CW/FM carriers, hopping control links. Test sources here: APs,
  phones, Bluetooth, a microwave (no FPV transmitter on hand).
- [ ] Classify emitters that aren't Wi-Fi or BLE by their shape: analog video
  carriers, frequency-hopping remote links, microwave ovens, CW/FM carriers.
- [ ] **FPV drone detection** from spectrum snapshots, with no video decode
  needed: analog video (a steady, wide FM carrier on a known FPV channel
  table), digital video links (wide, steady OFDM blocks), and 2.4 GHz
  control links (short hopping bursts). Upper 5.8 GHz channels need the
  better 5 GHz tuning path (spec open question 4).

**Gate:** a known analog FPV transmitter is flagged on its channel, and nothing
is flagged when it's off (count the false alarms over a set time).

## Later

- PARLIO gap-free path (D-4).
- CYD + C5 backpack (D-1).
- Periscope Lite on more ESP32 boards (the capacitive JC2432W328C needs its
  own image: its touch interrupt is the backlight pin on the others).
