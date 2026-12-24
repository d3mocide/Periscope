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
- [ ] Per-frequency DC calibration (spec §10) checked on our PHY library.
  (2026-12-23: runs per R-3, wrapper verified, but the spike isn't reduced: the
  PHY's DC tables barely change with frequency. A software DC blocker removes it:
  19–32 dB down to ≤ 0 dB over neighbouring bins.)
- [x] A check script that bans the transmit functions (spec §12) and fails
  the build if one appears.

**Gate:** a known signal at a known frequency shows up in a host plot of a
captured snapshot. Candidates: a Wi-Fi AP's channel; an 802.15.4 emitter on a
set channel (2405 + 5·(k − 11) MHz); a BLE advertiser on 2402/2426/2480 MHz.
DC spike reduced after calibration. Statics below `0x40820000`.

## P2 — Spectrum and waterfall on the device

- [ ] On-device FFT (256–1024 bins, windowed, averaged), DC handling, and an
  in-band noise-floor estimate.
- [ ] A spectrum line and a waterfall on the ST7789, using hardware vertical
  scroll if the panel supports it.
- [ ] Touch to set the frequency, span and rate. Manual or AGC gain.

**Gate:** live spectrum and waterfall at at least 10 frames/s on a known
signal, with the frame rate measured, not estimated.

## P3 — Panorama

- [ ] Step the LO across 2.4 GHz and 5 GHz and stitch the steps, skipping
  ranges the chip can't receive.

**Gate:** a full-band 2.4 GHz sweep rate measured on hardware, with known
emitters in the right places.

## P4 — Find

- [ ] Hot/cold power readout on one frequency, with an audio tone on the
  speaker.
- [ ] Optional GPS (P5 connector) heatmap, kept on the SD card only.

## P5 — What's that signal?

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
