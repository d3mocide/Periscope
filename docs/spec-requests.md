# Spec requests (implementer → spec author)

The implementer may not read the GPL sources ([CLEAN-ROOM.md](CLEAN-ROOM.md)).
When the spec is missing a fact, the question goes here. The spec author answers
by adding the fact to [`c5-capture-mechanism.md`](c5-capture-mechanism.md) with a
provenance tag, then marks the request answered.

## R-1 — Does `adctrig()` transmit with ESP-SDR's arguments? (answered 2026-12-23)

Bench / host facts, 2026-12-23, esp-phy-lib `5695f4f`:

- `.text.adctrig` in `librftest.a` calls (relocation table, in layout order):
  `phy_pbus_xpd_dpd_path`, `phy_pbus_force_test` ×4, **`phy_start_tx_tone_step`**,
  `ets_delay_us`, `ble_rx_start`, `phy_disable_cca`, **`trig_tx_frame`**,
  `phy_enable_cca`, `phy_printf`, `phy_stop_tx_tone`, `phy_pbus_xpd_rx_off`,
  `phy_pbus_clear_reg`, `ets_delay_us`.
- It also calls `phy_printf`, which takes a newlib lock: calling `adctrig()`
  inside a critical section aborts (`lock_acquire_generic`). It crashed twice
  that way here.

Questions:
1. With `(count − 1, 0, 0, divider × 2, 0, 0, 0, 0, 0)`, which of those calls
   run? Which argument selects the tone / TX-frame / BLE paths?
2. Did ESP-SDR call it inside a critical section, and if so how did it avoid
   the `phy_printf` lock?

Until this is answered `adctrig`, `trig_tx_frame` are banned in
`tools/check_no_tx.py` and the cert-test option is off.

**Answer (spec author, 2026-12-23):** spec §6.1 maps every argument from a
disassembly of our own `librftest.a`.
1. With `(n − 1, 0, 0, divider × 2, 0, 0, 0, 0, 0)` none of the tone,
   `trig_tx_frame` or `ble_rx_start` calls run. The tone needs argument 3 = 1;
   `trig_tx_frame` needs argument 2 = 5 or 6, or argument 3 = 2; `ble_rx_start`
   needs argument 2 = 12. If the two crashed runs used exactly those arguments,
   they did not transmit. Please confirm the arguments your removed call used.
2. ESP-SDR's C5 path calls it with interrupts **on**. The spec's
   "critical section" line was wrong for the C5 and has been corrected (§3).
   The print at the end is unconditional, so keep `adctrig` banned and use
   the direct sequence (§3.1).

## R-2 — What else must be set for the dump engine to run? (answered 2026-12-23)

Direct register path from spec §3, interrupts off, Wi-Fi up in mode NULL,
promiscuous, tuned to 2437 MHz with the §7 post-tune sequence:

| Register | Before | Written |
|---|---|---|
| `0x60095004` owner | `0x00000000` | `0x00010200` (bank 1, upper half) |
| `0x600a9008` mode | `0x00000000` | `0x005e0000` (div 2, source 15); read back identical |
| `0x600a9018` lane | `0x00000000` | left as is |
| `0x600a9004` ctrl | `0x00000000` | `0x800003e8` (enable, count 1000), then `\| 1<<19` and back |

Result: live write position (mode bits 0–16) stays 0, neither bit 18 nor bit 22
sets within 20 ms, and no word of bank 1 changes from the sentinel. Same with
the trigger held 1, 10, 300 µs, and with divider 0 and 5.

Questions:
1. Is there a clock gate, reset or enable for the dump block outside these
   four registers? (Is it one of the `phy_pbus_force_test` / `xpd_dpd_path`
   calls in `adctrig`, and with what values?)
2. Open question 2: the lane-select value for plain I/Q.
3. Order of writes: owner / mode / ctrl / trigger. Is the count `n` or `n − 1`?
4. Open question 1 (done bit) is still open.

**Answer (spec author, 2026-12-23):** spec §3 and the new §3.1, from the
vendor function's own register writes.
1. Yes, two writes outside the four registers: `0x600a9c04 = 0xFFFFFFFF`
   (dump clocks) and `0x600a0800 |= 0x4`. Both come before arming. Neither
   is one of the `phy_pbus_*` calls; those belong to the tone path only. Also
   check that bit 0 of `0x600a20b4` is clear.
2. Lanes 24, 25, 26, 27 in the four 6-bit fields of `0x600a9018`
   (`0x006DA658` in the low 24 bits; this answer first printed `0x006C1658`, a slip), then set bit 24.
3. Order: divider → clocks → `0x600a0800` → count → packing → owner →
   source 15 → enable → trigger pulse. The count register takes **n**
   (`adctrig` adds 1 to its argument). Enable (bit 31) goes on only after the
   source is set, just before the trigger.
4. Done is **bit 18**.

Your attempt skipped the clocks, `0x600a0800` and the packing register; the
clocks are the likeliest cause. That's an inference; please verify on the
bench.

## Implementer bench results on R-1 / R-2 (2026-12-23)

- **R-1, arguments actually used.** The removed code called
  `adctrig(count - 1, 0, 0, divider * 2, 0, 0, 0, 0, 0)` with `a2` and `a3`
  hard-coded to 0. The two runs were `cap 2 16380` and `cap 2 1000`, i.e.
  `(16379, 0, 0, 4, 0, 0, 0, 0, 0)` and `(999, 0, 0, 4, 0, 0, 0, 0, 0)`. By §6.1
  neither reaches a transmit-capable call. `adctrig` stays banned.
- **R-2, §3.1 works first time** (interrupts on, no critical section):
  `cap 2 1000` wrote exactly 1000 words at indices 0–999 of the upper half
  (`0x40830000`), none in the lower half; control read `0x800403e8`, so
  **bit 18 = done** (open question 1); final position 999; 52 µs for
  1000 samples at 20 MS/s. 16,380 samples took 820 µs (expected 819 µs).
- **Lane value (open question 2): the formula is right, the hex is not.**
  `24 | 25<<6 | 26<<12 | 27<<18` is `0x006DA658`, not `0x006C1658` as §3 and
  §3.1 print. We wrote the formula value; lane read back `0x016DA658` and the
  captures are clean I/Q. Spec author: please fix the hex.
  *Spec author (2026-12-24): fixed in §3.1 and in the R-2 answer above.*
- Read-backs after arming: `0x600a9c04` = `0xffe01fff` (bits 13–20 don't stick
  when writing all ones), `0x600a0800` = `0x00000007`, `0x600a20b4` =
  `0x00000000` at first capture.

## R-3 — §10 DC calibration on our PHY library (answered 2026-12-23)

Will wants the PHY's own DC calibration as well as the software DC blocker,
and accepted its calibration emissions (D-6). So the safety questions below
are now informational; **question 3 blocks**.

The implementer has **not** run §10, because its receive-only safety rests on
facts the spec marks unverified for esp-phy-lib `5695f4f`:

1. Step 4: is the flags word still the `uint32_t` at `phy_param + 148` in
   `5695f4f`, and does clearing `0x280` still skip every transmit / loopback
   step inside `phy_set_rx_gain_cal_dc` and `phy_adc_rate_cal_rxdc`? (Our link
   map shows `phy_rx_cal.o` references `phy_start_tx_tone_step`.) Is `+148` a
   byte offset? Is `phy_param[42]` a byte?
2. Does `phy_set_rx_gain_table(mhz, 0)` transmit?
3. Step 1: the signature of `phy_chip_set_chan_ana` and what the link-time
   wrapper changes (which argument it forces, to what).
4. Does `phy_set_chanfreq(mhz, 1)` (the mode change in §7, "reruns the full
   channel calibration") include the loopback tone?

**Bench, 2026-12-23 (steps 2–6 run, step 1 skipped).** `phy_param` is 0x438
bytes, so the offsets were taken as bytes. At 2350, 2380, 2412, 2437, 2462 and
2484 MHz: band byte 0 (2.4 GHz path), flags word `0x008094b8` → cleared to
`0x00809438` → `0x008094b8` after step 6, manual-gain register `0x324052e0`
(bit 23 already clear), calls took 5.6–7.5 ms.

**Result: the receiver goes dead.** Every snapshot after the call has I and Q
constant (std 0; e.g. I = −17, Q = −22 at 2380 MHz), gain index 81. Rerunning
the §7 post-tune sequence (`phy_stop_tx_tone(1)` … `phy_set_rxclk_en(1)`) does
not bring it back. A full retune (`phy_set_chanfreq` + post-tune) does, but
the DC spike is then back to its uncalibrated size (2380: 25.1 → dead → 26.7 dB;
2484: 25.8 → dead → 32.4 dB).

Most likely cause: step 1 is missing. Both `phy_set_rx_gain_cal_dc` and
`phy_adc_rate_cal_rxdc` call `phy_chip_set_chan_ana` (link map). Please give:

3a. `phy_chip_set_chan_ana`'s arguments, and exactly what the ESP-SDR wrapper
    changes (which argument, forced to what value, and when it's active).
3b. Anything ESP-SDR does after step 6 to put the receiver back into normal
    receive (a retune? which call?), and whether a retune overwrites the
    calibrated DC values.

**Answer (spec author, 2026-12-23):** spec §10 (new steps 0 and 7), §10.1 and
§10.2, from a disassembly of our own `libphy.a` (`5695f4f`) plus ESP-SDR's
source.

- **3a.** `phy_chip_set_chan_ana(uint32_t mhz)`: one argument, the frequency in
  MHz. It only reprograms the RF PLL. `phy_set_rx_gain_cal_dc` calls it itself
  with fixed reference frequencies: 2432 MHz for 2.4 GHz, and 5210, 5290,
  5530, 5610, 5690, 5775 and 5855 MHz for 5 GHz. So without step 1 you
  calibrated at 2432 MHz, not at your LO. ESP-SDR's wrapper
  (`-Wl,--wrap=phy_chip_set_chan_ana`) substitutes the target frequency for
  whatever it's given while a measurement-frequency variable is non-zero. That
  variable is set at step 1 and cleared after step 6; otherwise the wrapper
  passes the argument through unchanged. Also call the real function once with
  the target frequency at the start.
- **3b.** Each measurement pass leaves the receive front end off
  (`phy_pbus_xpd_rx_off` + `phy_pbus_workmode`, after forcing PBUS test states),
  so `rxon` can't revive it. ESP-SDR calibrates *before* tuning: calibrate,
  then `phy_set_chanfreq(mhz, mode)`, then the §7 post-tune sequence, then
  filter and gain (new step 7). That retune rebuilds the gain/DC memory from
  the freshly measured tables (`phy_chip_set_chan` → `phy_set_rx_gain_table`),
  so it doesn't wipe them. Your spike came back after the retune because the
  measurement was taken at 2432 MHz. Hold the PHY lock (`phy_get_lock()`) for
  the whole calibration, with interrupts on.
- **1.** Offsets are bytes; `phy_param[42]` is a byte, read by
  `phy_set_rx_gain_cal_dc` itself. The +148 flags word isn't read by these
  functions, so its meaning isn't confirmed statically; your bench values fit.
  `phy_set_rx_gain_cal_dc` and `phy_adc_rate_cal_rxdc` reach no tone function
  at all (§10.2), whatever the flags are.
- **2.** `phy_set_rx_gain_table` reaches no transmit function (it builds and
  writes gain memory).
- **4.** `phy_set_chanfreq` (either mode) reaches no tone or TX-calibration
  function in the static graph. Limits are in §10.2.

Bench check to close this: with the wrapper and step 7, the DC spike at
2380 MHz should drop well below 25 dB, and stay down across a few snapshots.

**Implementer bench result on the R-3 answer (2026-12-23): calibration runs,
the bench check fails.**

- Steps 0–7 implemented: PHY lock, `-Wl,--wrap=phy_chip_set_chan_ana` (and a
  counting wrap of `phy_set_rx_gain_cal_dc`), full retune at the end.
- **Wrapper confirmed:** during one calibration at 2380 MHz the PHY called
  `phy_chip_set_chan_ana` twice, both with **2432**, and both were redirected
  to 2380. Matches §10.1.
- **Step 7 confirmed:** the receiver is alive after the retune (RMS 16–22, as
  before). No background re-measurement: the DC call counter moved only by
  our own two calls.
- **Tables change only slightly:** 2.4 GHz tables at `phy_param` +312 and
  +896 change by ±1–2 counts (18 and 6 bytes changed for a calibration at
  2380 after boot; 2 and 5 more for 2350). The 5 GHz table at +384 doesn't change.
- **DC spike not reduced** (centre bin vs bins 4–40 away, 16,380 samples at
  20 MS/s, gain index 81):

  | MHz | before (3 snapshots) | after (6 snapshots over ~6 s) |
  |---|---|---|
  | 2380 | 23.2 dB | 27.5 dB (max 28.8) |
  | 2350 | 25.1 dB | 24.3 dB (max 25.6) |
  | 2484 | 29.6 dB | 22.9 dB (max 28.1; AGC busy, Wi-Fi present) |

Reading: the PHY's RX DC correction barely depends on frequency here, and the
15–25-code offset we see at gain index 81 isn't what it corrects. A software
DC blocker removes it (WORKLOG 2026-12-23). If the spec author wants to
pursue it: is the residual something ESPsoup's hardware DC method (open
question 5) addresses, and does gain index 81 fall inside the 7/9 gain steps
the calibration measures?

**Spec author on the follow-up (2026-12-23):**
- *Is the residual what ESPsoup's hardware DC method addresses?* Probably.
  That method is now spec §10.3. It steers the two baseband DC DACs (PBUS
  blocks 2/3, bank 2) directly with a short measured Newton search, and
  reported 9–18 dB at 2.4 GHz on offsets of 1.4–3.5 (8-bit) counts. Ours is
  about 4–6. It needs manual gain and must be redone after every retune or gain
  change. It doesn't touch any transmit path.
- *Does gain index 81 fall inside the measured gain steps?* Not analysed yet;
  it's open question 7 in the spec.
- Spec author's view: §10 alone isn't worth running automatically. It emits
  (D-6) and measurably does nothing here.


## R-4 — AGC gain index: dB per step, and bit 27 (answered in part, 2026-12-24)

**Why it matters (P3 panorama):** with hardware AGC, every capture runs at
whatever gain the AGC chose. A capture that catches a packet runs at a lower
gain for its whole length, so levels from different LOs (and different
moments) can't be compared. Without a gain index → dB mapping, the panorama
and the live view can only show levels relative to the floor of the same
capture. Spec open question 3 (manual gain) would solve the same problem the
other way.

**Questions:**
1. How many dB is one gain-index step, and is the scale linear across the
   range we see (26–81 at 2.4 GHz)? Is there a table in the PHY we can read?
2. Spec §5 gives the gain index as bits 20–27. On the bench, rare samples have
   values 171–209 (0xAB–0xD1). Their low 7 bits (43, 55, 71, 81) match the
   gain of the neighbouring samples. Is bit 27 a flag (gain change in
   progress?) rather than part of the index? The firmware masks the index to 7
   bits for now.

**Bench evidence so far** (one board, 20 MS/s, no controlled source):
- Idle gain index is 80/81 at 2.4 GHz. During Wi-Fi traffic, whole 150 µs
  captures sit at a single lower index (26, 34, 39, 41, 50, 58, 60 seen).
- A measurement from power just before and after an index change gave
  0.4–0.6 dB per index. It isn't trustworthy: most changes happen when a
  packet starts or ends, so the input isn't constant across them.
- At one LO, the noise floor at index 50–60 was 18–20 dB below the floor at
  80. It isn't usable as a gain measure, because at low gain the floor can be
  set by ADC noise rather than by front-end noise.

**Spec author (2026-12-24):**
- **Manual gain is now in the spec (§9.1).** It's the real fix for comparable
  levels: force one index for a whole panorama sweep and every LO is measured
  at the same gain. It also stops the "whole band reads 8 dB lower when a
  hotspot is close" effect from P5, because the AGC is out of the loop. The
  cost: pick an index too high and a strong nearby transmitter clips the ADC.
  A sensible default is around 60 at 2.4 GHz and lower (40–60) at 5 GHz. Keep
  the AGC as an option.
- **Q1, dB per index:** no source has it. ESP-SDR says the indices aren't
  calibrated in dB. Suggested bench method, now that the gain can be forced:
  1. Pick one LO and a fixed access point at a fixed distance (beacons are sent
     at a constant power).
  2. Force each index in turn (for example 20–80 in steps of 5), and take the
     median beacon power over many beacons at each index.
  3. The slope of median power against index is dB per index. Curvature shows
     where it stops being linear.
  4. Discard any index where samples reach ±511 (clipping), and any where the
     beacon falls below the floor.
  - A table may exist inside the PHY. Reading it isn't analysed; ask if the
    bench curve isn't good enough.
- **Q2, bit 27:** undocumented in every source (§9.1). Keep the 7-bit mask.

## Implementer bench results for §7.1, §9.1 and R-4 (2026-12-24)

Not a request. Our measurements against the 1dcb58d spec update, one board.
- **§9.1 manual gain works as written.** The forced index shows up in every
  sample's gain field (bits 20-26), and one write with manual = 0 returns to
  the AGC (82). Calibrated max (bits 8-14): 81 at 2.4 GHz, 83 at 5 GHz.
- **R-4 Q1, dB per index.** A laptop AP on channel 165 at 1-2 m, broadcast at
  the basic rate, `pwr` = mean power of 2048-sample captures, 90th percentile
  of 200: index 10/20/30/40/50 → 11.1/20.1/28.5/39.1/49.8 dB, so about
  **0.97 dB per index, linear over 10-50**. Above 50, that signal clips (|I| or
  |Q| ≥ 500). With no signal, the floor sits at ADC noise up to about index
  45 (2.4-2.7 dB). Above that it rises about 0.93 dB per index (index 60/80 →
  10.3/28.8 dB).
- **§7.1 not reproduced at 5825 MHz.** Same AP, forced index 20 and 40, driver
  on channel 1 vs channel 140: 19.7 vs 19.8-20.1 dB and 38.9 vs 39.0-39.1 dB.
  So no loss at 5825 on our build either way. Nothing above 5835 could be
  checked with a signal (no legal source). The noise floor at forced 75 was
  flat from 5600 to 5950 either way, but that doesn't prove the sensitivity.
  The step stays in the firmware (channel 140 accepted, back to 1 for
  2.4 GHz).

## Implementer bench notes for the spec (2026-12-24): LO-tied spurs

Not a request, recorded because it's chip behaviour the spec doesn't cover yet.
Measured at 20 MS/s (mode 0) with `tcap` (tune, then capture at once).
- **Integer-boundary spurs.** Let d = LO − nearest multiple of R, for
  **R = 40 MHz** and also **R = 48 MHz**. A spur sits at baseband offset +d:
  - 2.4 GHz, R = 40: about +24 dB over the floor for |d| ≤ 9. For |d| =
    11–15 it shows aliased at d ∓ 20, fading 16 → 5 dB. At d = 0 it lands on
    DC.
  - R = 48 (for example LO 2300–2310, boundary 2304): about +14–17 dB.
  - 5 GHz, R = 40: weaker, about +6–9 dB.
- The "±10 MHz Nyquist spur" seen in P1/P2 is this spur for |d| = 10.
- **5 GHz comb near DC:** LOs from 5322 to 5394 MHz (not 5318) show a comb of
  tones within ±0.2–4.3 MHz of the LO, up to +27 dB, at the same offsets for
  every LO in that range.
- Retune (`phy_set_chanfreq` + §7 post-tune) takes 1.09–1.36 ms. On quiet
  frequencies, level and gain are steady from the first captured sample.
- The 20 MS/s noise floor is flat to about ±2 dB across ±9.5 MHz.

## Implementer bench results for `esp32-capture-mechanism.md` (2026-12-24)

First runs on the stock 2.8" 2432S028R. The 3.5" E32R35T booted the same way.
The modded 2.8" was not used. The board notes are in
`docs/hardware/esp32-lite-boards.md`.

- **§4 capture sequence, as written, works first time.**
  - Interrupts stayed on and no critical section was used.
  - At 4096 words: exactly 4096 changed, the guard words stayed sentinel, and
    status read 4096. MAC_DUMP_MODE read 0, then 3, then 0 again. Done set.
  - Trigger to done: 53 µs at 80 MS/s, 108 µs at 40 MS/s, 257 µs at 16 MS/s.
    These match n / rate, so bits 15 and 16 select the rates as stated.
- **Open question 4 (lane value):** `0x03020100` works. The lane register
  reads `0x00000000` before capture (not `0x07060504`) and is restored to that.
- **Open question 5 (sample word):** confirmed, with one addition.
  - I is bits 0–9 and Q is bits 10–19.
  - Forcing gain 10, 40 and 70 put exactly 10, 40 and 70 in bits 20–26.
  - Bit 27 is an occasional flag, as on the C5 (R-4).
  - **Bits 28–31 are not zero.** They carry a 4-bit field that changes
    within one capture (seen values 0–11) and that the spec doesn't mention.
    Periscope ignores it. Is it documented anywhere?
- **§10 gain:** the calibrated maximum (bits 8–14) reads 72 on both boards.
  - A single write forces the index. It holds across tunes, because we
    re-apply it after every receive setup.
  - At 40 MS/s, gain 10 and 40 both sit at the ADC floor (I/Q sd about 2).
    Gain 70 gives sd about 280 on the same input.
- **§6 tuning:** the standard-channel path and the off-channel path (capacitor
  release, then `rom_set_rf_freq_offset`) both run.
  - Panorama retunes 108 LOs per 2.4W sweep at about 0.42 ms per tune, with
    no capture failures.
  - Not yet checked against a known tone, so the frequency accuracy off a
    channel centre is unmeasured. The 5/6 divider path (1842–2209 MHz) is
    implemented but not used.
- **Open question 6 (memory):** free internal RAM after Wi-Fi, display, SD,
  DSP and console init is 224,992 B on the 2.8" (largest block 73,728 B) and
  221,228 B on the 3.5". The 64 KiB window is already reserved out of this.
- **Not done yet:**
  - §8 DC staleness check. The software DC blocker runs, as planned.
  - §9 analog filter.
  - Dual-core (open question 2). The build is unicore.


## R-7 — Receiver spurs on the original ESP32 (open, 2026-12-24)

P5 must label our own spurs "internal", never as emitters. On the C5 the
bench model in WORKLOG (2026-12-24) works: for a reference R of 40 or 48 MHz,
a spur sits at baseband offset d = LO - nearest multiple of R, aliased by
20 MHz when |d| > 10 MHz.

Questions:
1. Does the original ESP32's 2.4 GHz synthesizer have the same kind of
   reference-tied spurs, and which reference frequencies (40 MHz crystal;
   anything else) should they track?
2. Does the 5/6 LO divider path (1842-2209 MHz) add its own spur family?

Until answered, the Lite build maps its spurs on the bench (a quiet sweep at
forced gain, persistent narrow peaks that move with the LO) and uses that
table.

## R-8 — GPS on the boards (open, 2026-12-24)

P7 takes NMEA from a GPS when one is fitted. Board facts needed, all
unverified so far:
1. NM-CYD-C5 P5 connector: our board doc lists GPS RX on GPIO 4 and TX on
   GPIO 5 (LP-UART) from second-hand notes. Which pin is the ESP's receive
   line, what baud does a typical module on that connector use, and is
   VIN 5 V or 3.3 V?
2. Classic 2.8": NMEA in on GPIO 35 (the local revisions guide, §7). Is that
   on the CN1 or P3 header, and at what voltage?
