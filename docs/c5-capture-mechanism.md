# ESP32-C5 receive capture: facts-only spec

**Spec-author document** ([CLEAN-ROOM.md](CLEAN-ROOM.md)). Facts in our own
words, each tagged with where it came from. A fact with no `[bench]` tag has not
been checked on our hardware or our PHY library.

Tags: `[esp-sdr docs]` · `[esp-sdr source]` · `[ESPsoup docs]` ·
`[host check]` (checked on this machine without hardware) · `[bench …]`.

Written 2026-12-23. Sources read: ESP-SDR at `3ab3b65` (2026-11-16) and
ESPsoup firmware at its 2026-10-14 head.

---

## 1. What the mechanism is

- The C5 has a factory-test block (call it the **dump engine**) that copies the
  receiver's baseband samples, taken after the ADC and before the Wi-Fi modem,
  into on-chip SRAM, one 32-bit word per sample. The CPU reads them afterwards
  like an ordinary array. `[esp-sdr docs]`
- The radio is powered up and tuned through the normal Wi-Fi start-up plus
  private PHY-library calls. The modem is then ignored. `[esp-sdr docs]`

## 2. Memory

- HP SRAM is 384 KiB in three 128 KiB banks. **Bank 1 is
  `0x40820000`–`0x4083FFFF`**, and the dump can only write into it. `[ESPsoup docs]`
- Ownership is per whole bank. While the dump owns bank 1, CPU **and GDMA**
  reads of *either* 64 KiB half return wrong data, so a ping-pong ring inside
  the bank is impossible. `[ESPsoup docs]`
- So the firmware must keep **all** static sections (IRAM, `.data`, `.bss`)
  below `0x40820000`, and reserve the bank from the heap at link time.
  `[esp-sdr source]` (They use a linker assert on `_iram_end`, `_data_end`
  and `_bss_end`, plus a reserved-region declaration for
  `0x40820000`–`0x40840000`.)
- The write window is 64 KiB (16,384 words). Word address =
  `0x40820000 + 0x10000 × (owner bit 16) + 4 × (position mod 16384)`. `[ESPsoup docs]`
- ESP-SDR uses the upper half (`0x40830000`), capturing 16,380 samples and
  keeping 4 guard words above them. `[esp-sdr source]`
- For scale: Oscilla's probe image (BLE, Wi-Fi, 802.15.4, two SPI radios) has
  201 KB of statics ending at `0x40831020`. Moving every supported option to
  flash only got it down to `0x40825a68`. `[host check 2026-12-23]` A
  dedicated image has to be designed lean from the start.

## 3. Registers

| Address | Name (ours) | Fields | Source |
|---|---|---|---|
| `0x60095004` | SRAM owner | bits 8–11 pick the bank the dump writes (value 2 = bank 1); bit 16 picks the 64 KiB half. Save before a capture and restore after. | `[ESPsoup docs]` `[esp-sdr docs]` |
| `0x600a9004` | dump control | bits 0–16 sample count (17 bits; a count above 65,535 never finishes); bit 31 enable; bit 19 software trigger, written 1 then 0 as a pulse; a **done** flag set by hardware (see open question 1) | `[ESPsoup docs]` `[esp-sdr docs]` |
| `0x600a9008` | dump mode | bits 21–23 clock divider; bits 17–20 data source (15 = the normal I/Q source); bits 0–16 read back the live write position | `[ESPsoup docs]` |
| `0x600a9018` | packing / lane select | chooses which internal signals are recorded and how they are packed | `[ESPsoup docs]` `[esp-sdr docs]` |
| `0x600a20b4` | "source-15 gate" (BT block) | every access stalls the bus for about 0.82 ms unless the BT modem clock is on. The bit is clear after boot and stays clear. | `[ESPsoup docs]` `[esp-sdr source]` |

- Do the whole capture inside a critical section: the CPU must not touch bank 1
  while the dump owns it. `[esp-sdr docs]`
- After a capture finishes, the engine re-arms in about 4 µs, so back-to-back
  snapshots run at about 99.9% duty. `[ESPsoup docs]`

## 4. Sample rates

- Divider 0–5 = 80 / 40 / 20 / 10 / 8 / 4 MS/s. Values 6 and 7 give 80 MS/s again.
  There is no hardware rate below 4 MS/s. `[ESPsoup docs]`
- Lower rates **drop samples with no anti-alias filter**. Anything the analog
  filter passes folds into the band. `[ESPsoup docs]`
- A full 16,380-sample capture at 80 MS/s takes about 205 µs. `[esp-sdr docs]`

## 5. Sample word format

| Bits | Content |
|---|---|
| 0–9 | I, 10-bit two's complement |
| 10–19 | Q, 10-bit two's complement |
| 20–27 | receiver gain index active for that sample |
| 28–31 | unused / changing status bits |

`[esp-sdr docs]` `[ESPsoup docs]`

## 6. The vendor capture call (simplest first step)

- `adctrig()` in Espressif's `librftest.a` sets up and runs one capture. The
  library is linked only with `CONFIG_ESP_PHY_ENABLE_CERT_TEST=y`. ESP-SDR also
  sets `CONFIG_ESP_PHY_DEBUG=y`. `[esp-sdr source]`
- It takes nine `uint32_t` arguments. ESP-SDR passes `(count − 1, 0, 0,
  divider × 2, 0, 0, 0, 0, 0)`. `[esp-sdr source]`
- It adds about 1.68 ms per call (80 MS/s: 1,886 µs instead of 205 µs) because
  it read-modify-writes `0x600a20b4`. Turning on the BT modem clock
  (`modem_clock_module_enable(PERIPH_BT_MODULE)`) removes most of that stall.
  Driving the registers in §3 directly avoids it entirely. `[esp-sdr source]` `[ESPsoup docs]`
- `librftest.a` expects the application to define a `cmd_parse` symbol (its
  test-shell hook). Define it as a stub that always fails, so no RF test shell
  can be reached. `[esp-sdr source]`
- Present in our ESP-IDF v5.5.6 PHY libraries (esp-phy-lib `5695f4f`):
  `adctrig`, `phy_set_chanfreq`, `phy_set_rx_gain_cal_dc`,
  `phy_adc_rate_cal_rxdc`, `phy_set_rx_gain_table`, `phy_chip_set_chan_ana`,
  `phy_stop_tx_tone`, `phy_pbus_xpd_tx_off`, `phy_pbus_xpd_rx_on`,
  `phy_set_rxclk_en`, `phy_rx_filter_mode`, `phy_i2c_writeReg`,
  `phy_chip_i2c_readReg`, `phy_param`. `[host check 2026-12-23]` ESP-SDR's C5
  build uses esp-phy-lib `e294ff0`, so the *behaviour* behind these names may
  differ.

## 7. Radio bring-up and tuning

- Start-up: NVS, Wi-Fi init with RAM storage, mode NULL, start, power-save off,
  promiscuous on, then tune. `[esp-sdr source]` ESPsoup sets the promiscuous
  filter to 0 during long runs, so no frames reach the driver task. `[ESPsoup docs]`
- Tuning: `phy_set_chanfreq(mhz, mode)` takes MHz directly on the C5. Use the
  requested frequency; don't round it to a Wi-Fi channel. `[esp-sdr source]`
- `mode` is 0 for analog bandwidths 11–23 MHz and 1 for 24–48 MHz or wide open.
  Changing mode reruns the full channel calibration. `[esp-sdr docs]`
- After tuning, in this order: `phy_stop_tx_tone(1)`, `phy_pbus_workmode()`,
  `phy_pbus_xpd_tx_off()`, `phy_pbus_xpd_rx_on(1)`, `phy_set_rxclk_en(1)`.
  `[esp-sdr source]`
- Measured reception on one C5 board (CW tone 2 MHz above the LO, at least
  15 dB above in-band noise): 2200–2650 MHz and 5180–5800 MHz. `[esp-sdr docs]`
  ESPsoup reports 2.13–2.73 GHz and 4.79–5.99 GHz, but the stock tuning path
  loses about 20 dB above ~5.75 GHz. Their exact 5 GHz tuning goes through the
  Wi-Fi driver instead (open question 4). `[ESPsoup docs]`

## 8. Analog and digital filtering

- Analog bandwidth: BBTOP block `0x67`, I²C host 1, registers 6 and 7. The low
  6 bits are a capacitor code, giving roughly 11–48 MHz. Read with
  `phy_chip_i2c_readReg(0x67, 1, reg)` and write with
  `phy_i2c_writeReg(0x67, 1, reg, val)`. Keep the other bits, and restore the
  calibrated values after each capture. Code 0 is the widest setting, not a
  bypass. `[esp-sdr docs]` `[esp-sdr source]`
- Digital low-pass: `phy_rx_filter_mode(n)` with n ∈ {0, 4, 8, 12}. The active
  value reads back from `0x600a0430` bits 18–21. `[esp-sdr source]`

## 9. Gain

- Hardware AGC is the default. It settles on packet preambles and does **not**
  protect the ADC from a strong continuous signal. Near a strong tone it
  clipped every time. Use manual gain for strong signals. `[esp-sdr docs]`
- A manual-gain force bit is at `0x600a702c` bit 23. Clear it before a DC
  measurement. `[esp-sdr source]` The rest of the manual-gain write sequence
  is not in this spec yet (open question 3).

## 10. DC calibration per frequency (PHY-version-specific)

Remeasure DC offsets at every new frequency. Keep the start-up IQ-imbalance
correction and never re-run it, because **loopback IQ calibration emits a tone
through the antenna**. `[esp-sdr docs]`

C5 sequence `[esp-sdr source]`, against esp-phy-lib `e294ff0` (**unverified on
`5695f4f`**):

1. While measuring, force the analog channel to the requested frequency.
   ESP-SDR wraps `phy_chip_set_chan_ana` at link time for this.
2. Clear the manual-gain force bit (§9).
3. `band = phy_param[42]` (non-zero means 5 GHz).
4. The flags word is the `uint32_t` at `phy_param + 148`. Clear `0x280`; this
   skips the TX loopback step.
5. 5 GHz: `phy_set_rx_gain_cal_dc(0, 1, phy_param + 384, phy_param + 912)`.
   2.4 GHz: `phy_set_rx_gain_cal_dc(0, 1, phy_param + 312, phy_param + 896)`,
   then `phy_adc_rate_cal_rxdc()`, then
   `phy_set_rx_gain_cal_dc(1, 1, phy_param + 348, phy_param + 904)`.
6. Set `0x480` in the flags word, then call `phy_set_rx_gain_table(mhz, 0)`.

ESPsoup also has a hardware DC-calibration method that runs before long runs,
with 5 GHz DC at −27 to −47 dB. It needs manual gain. `[ESPsoup docs]` The
method itself is not in this spec (open question 5).

## 11. The gap-free PARLIO path (later; needs 8 free pads)

`[ESPsoup docs]` unless noted:

- The modem's diagnostic bus carries the same sample: `MODEM_DIAG[0:9]` = I and
  `MODEM_DIAG[10:19]` = Q.
- It is routed through the GPIO matrix to pads with **both output and input
  enabled**, and PARLIO RX samples those pads internally, with no external
  wires.
- The C5's PARLIO RX has 8 data lines and tops out at 40 MB/s, so the path
  carries **40 MS/s as 4-bit I + 4-bit Q**: `byte = I[lsb+3:lsb] | Q[lsb+3:lsb] << 4`.
  The window `lsb` is picked from a short 8-bit snapshot so the signal doesn't
  wrap. With a good window, tone SNR is within about 1 dB of the 10-bit dump.
- Those 8 pads toggle at up to 40 MHz while it runs. Nothing else may be
  connected to them.
- Pads that carried the signal cleanly: GPIO 0–10, 23, 24 (100%), 25 (98.2%),
  26 (94.8%).
- It runs as an endless transaction into a DMA ring and doesn't need bank 1.
  62 s with 0 overruns was reported.
- **Not in this spec:** the GPIO-matrix signal indices for `MODEM_DIAG`, and
  how to turn on the diagnostic bus output (open question 6).

## 12. Transmit facts (for the receive-only rule)

- Normal PHY start-up calibration, including loopback IQ calibration, transmits
  briefly. This happens on **every** boot of **any** ESP32 Wi-Fi firmware, and
  removing per-retune IQ calibration does not make the firmware RF-silent.
  `[esp-sdr docs]`
- With the cert-test option on, `esp_phy_cert_test.h` adds transmit functions:
  `esp_phy_wifi_tx`, `esp_phy_tx_contin_en`, `esp_phy_wifi_tx_tone`,
  `esp_phy_ble_tx`, `esp_phy_bt_tx_tone`, `esp_phy_test_start_stop`,
  `esp_phy_cbw40m_en`, `esp_phy_11ax_tx_set`. `[host check 2026-12-23]` These
  must be unreachable from firmware (a check script bans them by name).

## 13. Practical numbers

- USB Serial/JTAG is full-speed only: 930–940 kB/s measured. UART at 2 Mbaud
  carries about 200 kB/s. `[ESPsoup docs]`
- Free heap after boot with bank 1 reserved, in their build: about 86 KB, with
  a largest block of 51–59 KB. `[ESPsoup docs]`
- Measure SNR against the noise *inside* the analog filter. At 80 MS/s most FFT
  bins are outside it, and their median is about 25 dB lower, which makes noise
  look like signal. `[esp-sdr docs]`

## Open questions (for the spec author)

1. **Done flag bit.** ESP-SDR's generic description says bit 18 of the control
   register. A C5 diagnostic path in its source polls bit 22 instead. Resolve on
   the bench.
2. **Lane-select value** to write at `0x600a9018` for plain I/Q on the C5.
3. **Manual-gain sequence** beyond the bit-23 force.
4. **ESPsoup's 5 GHz tuning path** (their "TUNEM"): the call sequence.
5. **Hardware DC calibration**: the method.
6. **PARLIO path**: the GPIO-matrix signal indices and how to enable the
   diagnostic bus output.
