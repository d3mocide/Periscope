# ESP32-C5 receive capture: facts-only spec

**Spec-author document** ([CLEAN-ROOM.md](CLEAN-ROOM.md)). Facts in our own
words, each tagged with where it came from. A fact with no `[bench]` tag has not
been checked on our hardware or our PHY library.

Tags: `[esp-sdr docs]` · `[esp-sdr source]` · `[ESPsoup docs]` ·
`[ESPsoup source]` · `[Espressif binary]` (our own disassembly of
`librftest.a` from ESP-IDF v5.5.6, esp-phy-lib `5695f4f`; Espressif code, not
GPL) · `[host check]` (checked on this machine without hardware) · `[bench …]`.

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
| `0x60095004` | SRAM owner | bits 8–11 pick the bank the dump writes (value 2 = bank 1); bit 16 picks the 64 KiB half. Save before a capture and restore after. | `[ESPsoup docs]` `[esp-sdr docs]` `[Espressif binary]` |
| `0x600a9004` | dump control | bits 0–16 sample count, **written as n** (17 bits; a count above 65,535 never finishes); bit 17 kept clear; bits 20–21 cleared before arming; bit 31 enable; bit 19 software trigger, written 1 then 0 as a pulse; **bit 18 = done**, set by hardware | `[Espressif binary]` `[ESPsoup docs]` |
| `0x600a9008` | dump mode | bits 21–23 clock divider; bits 17–20 data source (15 = the normal I/Q source); bits 0–16 read back the live write position | `[ESPsoup docs]` `[Espressif binary]` |
| `0x600a9018` | packing / lane select | four 6-bit lane fields at bits 0, 6, 12, 18, plus an enable at bit 24. **For plain I/Q: lanes 24, 25, 26, 27, and bit 24 set.** | `[Espressif binary]` `[ESPsoup source]` |
| `0x600a9c04` | dump clock enables | **write `0xFFFFFFFF`** before arming. Without it the engine doesn't run (see §3.1) | `[Espressif binary]` `[ESPsoup source]` |
| `0x600a0800` | (unnamed) | **OR in `0x00000004`** (bit 2) before arming. Meaning unknown; the vendor sequence always does it | `[Espressif binary]` `[ESPsoup source]` |
| `0x600a20b4` | "source-15 gate" (BT block) | bit 0 must be clear for source 15. Every access stalls the bus for about 0.82 ms unless the BT modem clock is on. Bench and ESPsoup both find it clear at boot and never set later, so one check per boot is enough. | `[ESPsoup docs]` `[esp-sdr source]` `[Espressif binary]` |

- **Correction (2026-12-23):** an earlier version of this spec said to do the
  whole capture inside a critical section. That came from ESP-SDR's C3
  description and is **wrong for the C5**. ESP-SDR's C5 path calls `adctrig()`
  with interrupts on, and `adctrig()` prints, which takes a lock and aborts in
  a critical section (bench crash, R-1). ESPsoup's direct engine also runs with
  interrupts on; it masks them only for a short spin when switching halves
  mid-capture. What matters is that **nothing touches bank 1** while the dump
  owns it, and the heap reservation (§2) already ensures that.
  `[esp-sdr source]` `[ESPsoup source]` `[Espressif binary]`
- After a capture finishes, the engine re-arms in about 4 µs, so back-to-back
  snapshots run at about 99.9% duty. `[ESPsoup docs]`

### 3.1 Direct capture sequence (one snapshot, no vendor call)

This is the order `adctrig()` itself uses with selector 0 `[Espressif binary]`.
ESPsoup's direct engine does the same writes in nearly the same order
`[ESPsoup source]`. No step touches a transmit path, and none needs
`librftest.a` or the cert-test option.

**Arm**

1. Save the owner register (`0x60095004`). Write `0` to control (`0x600a9004`).
2. Mode (`0x600a9008`): set bits 21–23 to the divider, keeping the other bits.
3. Write `0xFFFFFFFF` to `0x600a9c04` (dump clocks).
4. OR `0x4` into `0x600a0800`.
5. Control: bits 0–16 = **n** (the number of samples), with enable (bit 31),
   bit 17 and bits 20–21 all clear.
6. Packing (`0x600a9018`): set the low 24 bits to
   `24 | 25<<6 | 26<<12 | 27<<18` (= `0x006DA658`; an earlier version of this spec printed `0x006C1658`, which was a slip), then set bit 24.
7. Owner: clear bits 8–11 and bit 16, then set `0x200` (bank 1), plus
   `0x10000` for the upper half (`0x40830000`). The vendor call always uses
   the upper half. Follow with a memory fence and a read-back of the owner
   register.
8. Make sure bit 0 of `0x600a20b4` is clear (once per boot is enough; §3).
9. Mode: set bits 17–20 to 15 (source).

**Go**

10. Control: set bit 31 (enable), then write bit 19 = 1 and then bit 19 = 0
    (the trigger pulse).

**Wait and stop**

11. Poll control bit 18 (done), with a timeout. The vendor call uses its own
    tick counter at `0x600ad800` and gives up after 1,000,000 ticks.
12. Optional: read the final write position from mode bits 0–16.
13. Control: clear bit 31, then write 0. Restore the saved owner value, then
    fence and read back. (The vendor call doesn't restore the owner. It just
    clears bits 8–11 and 16. Restoring the saved value is the safer choice.)

The R-2 bench attempt (`docs/spec-requests.md`) skipped steps 3, 4, 6 and 8.
Step 3 (dump clocks) is the likeliest reason the position stayed at 0; that's
an inference, not yet verified on the bench.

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

### 6.1 What `adctrig()` does with each argument `[Espressif binary]`

Arguments are `a1`…`a9` in call order. `a5` is never read. Branches that can
transmit are in **bold**.

| Argument | Effect |
|---|---|
| `a1` | sample count − 1 (the register gets `a1 + 1`) |
| `a2` | **selector.** 0 = source 15 plus a software trigger pulse (the only value that pulses the trigger). 1–7 and 11–12 pick other sources or trigger modes via a jump table. 8–10 and values above 12 write `a2` straight into the source field. 11 and 12 also change the lane fields. **12 calls `ble_rx_start(0, 0)`** (a receive start, not a transmit). **5 and 6 call `trig_tx_frame()` once per wait-loop pass.** |
| `a3` | **1 = start a test tone** before the capture: `phy_pbus_xpd_dpd_path`, four `phy_pbus_force_test` calls, `phy_start_tx_tone_step(1, 25, a9, …)`, a 10 ms delay, and `phy_stop_tx_tone` afterwards. **2 = call `trig_tx_frame()` every wait-loop pass.** 0 does neither. |
| `a4` | divider × 2 (≤ 1 means divider 0) |
| `a6` | 1 or 3 = force a manual gain in `0x600a702c` (top byte from `a7` or `a8`, then bit 23 set). 2 = wait `a9` µs per loop pass. 3 also flips between the two gains each loop pass. 0 = none. |
| `a7`, `a8` | gain bytes for `a6`; also arguments to the tone setup when `a3 = 1` |
| `a9` | tone parameter (`a3 = 1`) or loop delay in µs (`a6 = 2`) |

- **With ESP-SDR's arguments `(n − 1, 0, 0, divider × 2, 0, 0, 0, 0, 0)` none
  of the transmit-capable calls are reached.** The tone path needs `a3 = 1`;
  `trig_tx_frame` needs `a2` = 5 or 6 or `a3 = 2`; `ble_rx_start` needs
  `a2 = 12`. The function's only other external calls with these arguments
  are `phy_printf` at the end (it prints position, done flag, `0x40830000`
  and `0x10000`) and nothing else. So **if the two crashed bench runs used
  exactly these arguments, they did not transmit.** They also crashed at
  `phy_printf`, which comes after every guarded branch.
- The print is unconditional, so `adctrig()` cannot be called with interrupts
  masked. Use the direct sequence (§3.1) instead and keep `adctrig` banned.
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
  Wi-Fi driver instead (§7.1). `[ESPsoup docs]`

### 7.1 Tuning above 5.75 GHz: put the Wi-Fi driver on a 5 GHz channel

- **What ESPsoup measured** `[ESPsoup docs]` (CW generator, 10 MHz steps):
  - With tuning by `phy_set_chanfreq` alone, reception is normal up to about
    5745 MHz and roughly 20 dB worse above it. At 5900 MHz it is nearly deaf.
    It still hears a strong nearby transmitter, which fits Find working at
    5825 MHz.
  - With the "Wi-Fi driver path" it was sensitive from 4790 to 5990 MHz (5990
    was the generator's limit, not the chip's), including UNII-3 and the
    5.85–5.925 GHz band. Results at 2.4 GHz and below 5.75 GHz, and the
    passband shape, were the same as the stock path.
- **The sequence** `[ESPsoup source]`, for LOs above 3000 MHz:
  1. `esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE)` with a 5 GHz channel.
     ESPsoup uses **140** whatever the LO is. A variant that picks the nearest
     5 GHz channel instead measured the same. `[ESPsoup docs]`
  2. Then `phy_change_channel(mhz, 1, 0, 0)`.
  3. Then the normal post-tune sequence above.
- **On our PHY library** (`5695f4f`) `[Espressif binary]`:
  - `phy_change_channel(a0, a1, a2, a3)` only calls
    `phy_set_chanfreq(a0, a3)` and returns 0. So step 2 is exactly
    `phy_set_chanfreq(mhz, 0)`, the call Periscope already makes.
  - So the ingredient that matters on our build is **step 1**. Our start-up
    (§7) leaves the driver on its default 2.4 GHz channel, and nothing moves
    it.
  - `phy_set_chanfreq` itself only sets the band byte (`phy_param[42]` = 1
    when MHz ≥ 3001) and calls `phy_chip_set_chan`. The driver-level 5 GHz
    setup must come from the Wi-Fi channel change. That is an inference;
    which settings it changes is not analysed.
- **Practical rules:**
  - Do step 1 only on a band change (2.4 → 5 GHz, or back to a 2.4 GHz channel
    such as 1). It isn't needed on every retune within the band.
  - When going back to 2.4 GHz, set a 2.4 GHz channel first, so the driver
    doesn't keep 5 GHz settings. ESPsoup always sets a channel for the band it
    tunes in. `[ESPsoup source]`
  - Check `esp_wifi_set_channel`'s return value. The driver refuses channels
    that the current country setting doesn't allow. If 140 is refused, try
    another 5 GHz channel (for example 36 or 149). Which channel works best
    hasn't been measured.
  - In mode NULL with promiscuous receive, a channel change makes the driver
    send no frames. It can trigger the PHY's channel calibration, which D-6
    already accepts. `[Espressif binary]` call graph: `phy_change_channel`,
    `phy_chip_set_chan` and `phy_set_chanfreq` reach no tone or TX-calibration
    function (direct calls in `libphy.a` only, as in §10.2). The driver's own
    code in `libpp`/`libnet80211` is not covered.
- **ESPsoup's dead ends** `[ESPsoup docs]`: running the baseband in 802.11p mode
  (`phy_11p_set`) was worse everywhere. Raising the PLL bias locked the LO up to
  6.4 GHz, but the receiver was deaf above 5.6 GHz. No path tunes below
  about 2.1 GHz.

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
  measurement. `[esp-sdr source]`

### 9.1 Manual gain on the C5

- **Register** `0x600a702c` `[Espressif binary]`, from our `libphy.a`
  `phy_rx_gain_force` (`phy_reg.o`) and `librftest.a` `force_rx_gain`
  (Wi-Fi branch). Both do the same three writes:
  1. Put the gain index in **bits 24–31**, keeping bits 0–23.
  2. Clear **bit 23**.
  3. Set bit 23 to the manual flag (1 = forced, 0 = hardware AGC).
  - Bits 8–14 of the same register hold the **highest calibrated gain index**.
    The PHY fills them in when it tunes. `[esp-sdr source]` ESP-SDR accepts a
    value only if it is below 90, and otherwise treats the maximum as unknown.
    The lowest manual index it accepts on the C5 is 0. `[esp-sdr source]`
  - `phy_rx_gain_force(sel, index)`: `sel` bit 0 is the manual flag. If
    `sel >> 16` is non-zero it writes the Bluetooth register `0x600a2840`
    instead. Keep `sel` at 0 or 1. `rx_gain_force` (`phy_api.o`) just calls
    it. They're plain register writes, so doing them directly is equivalent.
  - Avoid `force_rx_gain` itself: it lives in the cert-test library, and its
    non-zero third argument takes a Bluetooth path.
- **Sequence ESP-SDR uses on the C5** `[esp-sdr source]`:
  - **To force index *g*:** stop capture. Write with manual = 0 and index *g*.
    Wait 2 µs. Write with manual = 1 and index *g*. Wait 2 µs.
  - The forced signal crosses into the receiver's clock domain. Two writes
    straight after each other are not a reliable low/high edge, especially
    when you re-apply the same index.
  - **To return to the AGC:** one write with manual = 0.
  - **Re-apply the gain after every tune.** It is done after the post-tune
    sequence and after any filter change. Clamp *g* to the calibrated maximum
    first.
- **Measured effects of a fixed gain** `[ESPsoup docs]` (2.4 GHz):
  - Bluetooth GFSK packets decoded about 5× better at a fixed index 60 than
    with the hardware AGC. The AGC changes gain *inside* packets.
  - The §10.3 DC method needs manual gain, and a gain change undoes it.
  - Indices used in their bench work: 40–70. At 5 GHz, index 70 puts the ADC
    at its limit.
- **No dB-per-step figure exists in any source.** ESP-SDR states that the
  indices are not calibrated in dB. `[esp-sdr docs]` A bench method is
  suggested in R-4.
- **Bit 27 of the sample word** (R-4 Q2) is not documented anywhere. ESP-SDR
  calls bits 20–27 an 8-bit gain index. `[esp-sdr docs]` Calibrated indices on
  the C5 are below 90, so 7 bits are enough. Masking to 7 bits is consistent
  with that, but the meaning of bit 27 is unknown.

## 10. DC calibration per frequency (PHY-version-specific)

Remeasure DC offsets at every new frequency. Keep the start-up IQ-imbalance
correction and never re-run it: the IQ calibration works by **transmitting a test
tone** and measuring it in loopback, so re-running it emits. `[esp-sdr source]`

C5 sequence `[esp-sdr source]`, against esp-phy-lib `e294ff0` (**unverified on
`5695f4f`**):

0. Take the PHY lock for the whole calibration: `phy_get_lock()` from
   ESP-IDF's `esp_private/phy.h`, then `_lock_acquire` / `_lock_release`. This
   stops the PHY's own background tracking from running at the same time.
   `[esp-sdr source]` Interrupts must stay **on**: step 6 prints internally
   (`phy_gen_rx_gain_table` calls `phy_printf`). `[Espressif binary]`
1. While measuring, force the analog channel to the requested frequency (see
   §10.1). Call the real `phy_chip_set_chan_ana(mhz)` once yourself at the
   start, then keep the wrapper active until step 6 is done.
2. Clear the manual-gain force bit (§9).
3. `band = phy_param[42]` (non-zero means 5 GHz).
4. The flags word is the `uint32_t` at `phy_param + 148`. Clear `0x280`; this
   skips the TX loopback step.
5. 5 GHz: `phy_set_rx_gain_cal_dc(0, 1, phy_param + 384, phy_param + 912)`.
   2.4 GHz: `phy_set_rx_gain_cal_dc(0, 1, phy_param + 312, phy_param + 896)`,
   then `phy_adc_rate_cal_rxdc()`, then
   `phy_set_rx_gain_cal_dc(1, 1, phy_param + 348, phy_param + 904)`.
6. Set `0x480` in the flags word, then call `phy_set_rx_gain_table(mhz, 0)`.
   Turn the wrapper off (step 1) and release the lock (step 0).
7. **Retune fully**: `phy_set_chanfreq(mhz, mode)`, then the §7 post-tune
   sequence, then re-apply your filter and gain settings. ESP-SDR always
   calibrates *first* and tunes *after*; it never captures straight after
   calibrating. `[esp-sdr source]`

`phy_param` is a byte array, and all the offsets above are **byte** offsets.
`phy_set_rx_gain_cal_dc` reads the band byte at offset 42 itself.
`[Espressif binary]` The flags word at +148 isn't read by any of the functions
below, so its meaning can't be confirmed from them. The bench values
(`0x008094b8` → `0x00809438` → `0x008094b8`) follow the pattern expected.

### 10.1 Why step 1 matters, and the wrapper `[Espressif binary]` unless noted

- `phy_chip_set_chan_ana` takes **one argument: the frequency in MHz**. It
  only reprograms the RF PLL, calling
  `phy_set_channel_rfpll_freq_new(mhz, phy_param[49], 0)`.
- `phy_set_rx_gain_cal_dc` **retunes the radio itself** to fixed reference
  frequencies before each measurement:
  - **2.4 GHz** (band byte 0): one pass at **2432 MHz**.
  - **5 GHz** (band byte ≠ 0): seven passes, at **5210, 5290, 5530, 5610, 5690,
    5775 and 5855 MHz**.
  - Each pass measures 7 gain steps (second argument 0) or 9 (second argument
    ≠ 0), through `phy_rfrx_rxdc_cal_new`.

  So without step 1 the DC offsets are measured at 2432 MHz (or the 5 GHz
  reference points), not at your frequency. The calibration then fixes
  nothing at your LO. That matches the bench result: no improvement after a
  retune.
- ESP-SDR's wrapper `[esp-sdr source]`: link with
  `-Wl,--wrap=phy_chip_set_chan_ana`. While a "measurement frequency" variable
  is non-zero, the wrapper calls the real function with **that** frequency
  instead of the one it was given. When the variable is 0 it passes the
  argument through unchanged. The variable is set to the target frequency at
  the start of step 1 and cleared after step 6. Effect: every reference pass,
  and all seven 5 GHz bins, are measured at the requested LO.
- `--wrap` only redirects calls made from *other* object files.
  `phy_set_rx_gain_cal_dc` lives in `phy_rx_cal.o` and
  `phy_chip_set_chan_ana` in `phy_rfpll.o`, so the call is redirected.
- **Why the receiver goes dead:** every measurement pass forces PBUS test and
  debug states (`phy_pbus_debugmode`, `phy_pbus_force_test`), and ends with
  `phy_pbus_xpd_rx_off()` and `phy_pbus_workmode()`. The receive front end is
  left powered off in a forced state. `phy_pbus_xpd_rx_on` alone doesn't undo
  that; the full retune in step 7 does.
- **A retune doesn't wipe the calibration:** `phy_set_chanfreq` →
  `phy_chip_set_chan` → `phy_set_rx_gain_table`, which rebuilds the gain/DC
  memory from the tables in `phy_param` that the calibration just filled. This
  is read from the call graph only; the bench check is that the DC spike stays
  small after step 7.
- **Staleness** `[esp-sdr source]`: the PHY can re-measure DC in the
  background and replace the tables. ESP-SDR detects this by also wrapping
  `phy_set_rx_gain_cal_dc`, counting calls, and re-calibrating before the next
  capture if the count changed since its own calibration.

### 10.2 Transmit reachability `[Espressif binary]`

- A static call graph of `libphy.a` (direct calls only) from
  `phy_set_rx_gain_cal_dc`, `phy_adc_rate_cal_rxdc`, `phy_set_rx_gain_table`,
  `phy_chip_set_chan_ana` and `phy_set_chanfreq` reaches **no** call to
  `phy_start_tx_tone_step` or any other tone or TX-calibration function.
- `phy_start_tx_tone_step` is called only by `phy_get_loop_snr`,
  `phy_get_power_atten`, `phy_meas_tone_pwr_db`, `phy_pwdet_ref_code`,
  `phy_rfcal_pwrctrl`, `phy_rfcal_rxiq`, `phy_rfcal_txcap`, `phy_rfrx_gain_cal`,
  `phy_set_rx_gain_cal_iq`, `phy_txdc_cal`, `phy_txdc_cal_pwdet_init` and
  `phy_xtal_duty_cal`. None of them is reachable from the five functions
  above. That's why `phy_rx_cal.o` references the tone without this path
  using it.
- Limits: this covers direct calls inside `libphy.a` only. Calls into ROM,
  other libraries, or through function pointers aren't covered. D-6 accepts
  calibration emissions anyway.

ESPsoup also has a hardware DC-calibration method that runs before long runs,
with 5 GHz DC at −27 to −47 dB. It needs manual gain. `[ESPsoup docs]` It is
described in §10.3.

**Bench 2026-12-23:** steps 0–7 run correctly (the wrapper redirects both
2432 MHz requests, and the receiver is alive after step 7), but the DC spike at
gain index 81 doesn't drop. The 2.4 GHz tables change by only 1–2 counts.
`[bench 2026-12-23]`

### 10.3 Hardware DC method: steer the baseband DC DACs directly

`[ESPsoup source]` `[ESPsoup docs]`. ESPsoup ported this from ESP-SDR's
ESP32-S31 streaming firmware. It does not use the PHY's calibration routines
at all, and touches no transmit path.

- **What it adjusts:** two DC-offset DACs in the receive baseband, reached
  through the PBUS. **Block 2 = I, block 3 = Q, both in bank 2.** Codes are
  9-bit (0–511). The C5 libphy's own `phy_pbus_set_dco` writes these same
  fields.
- **Calls:**
  - `phy_pbus_rd(block, bank)` returns a field's live value.
  - `phy_pbus_debugmode()` hands the PBUS to software.
  - `phy_pbus_force_test(block, bank, value)` forces a field.
  - `phy_pbus_workmode()` hands it back to the PHY tables.
- **Procedure:**
  1. **Manual gain first.** In debug mode the PBUS stops following the AGC.
  2. Measure the mean I and Q from one snapshot (20 MS/s, 16,380 samples).
     Work in 8-bit units (the 10-bit mean ÷ 4). Cost = I² + Q². Stop if the
     cost is below 0.25.
  3. Read the live value of blocks 0–3 × banks 1–2. Enter debug mode, then
     force all eight fields to the values just read, so nothing changes at the
     switch. The starting codes are block 2 / bank 2 (I) and block 3 / bank 2
     (Q).
  4. Measure the response: step the I code by ±16 (away from the end it's
     near), measure the mean; put it back; do the same for Q. That gives a 2×2
     sensitivity matrix. Give up and restore the start codes if its
     determinant is tiny (< 0.002) or any entry is above 4.
  5. Do up to 5 Newton steps toward zero mean. Clamp each step to ±32 codes
     and keep every code within ±96 of its start. If a step doesn't improve
     the cost, retry it at half size, up to 3 times. Wait about 10 ms after
     every write before measuring.
  6. Leave the best measured pair applied. It takes 50–100 ms in total.
- **Results reported:** 2.2–2.7 GHz: 1.4–3.5 → 0.2–0.6 counts (9–18 dB).
  5.2–5.8 GHz at gain 40/60: 4–43 → 0.07–0.44 counts (27–47 dB). At gain 70
  on 5 GHz it barely works, because the ADC is at its limit.
- **Limits:** the correction lasts only while the PBUS stays in debug mode.
  Any retune, filter change or gain change puts it back in work mode, and it
  must be redone. It can't be combined with the hardware AGC.
- **Relation to our bench result:** your 15–25-code offset (10-bit) is about
  4–6 counts in these 8-bit units. That's in the range this method corrected
  at 2.4 GHz. That's an inference; whether it actually closes the gap at
  index 81 needs the bench.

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

1. ~~Done flag bit.~~ **Answered 2026-12-23:** bit 18. `adctrig()` polls
   exactly that bit `[Espressif binary]`, and so does ESPsoup's direct engine
   `[ESPsoup source]`. The bit-22 poll in ESP-SDR was in an alternate
   raw-source diagnostic path only.
2. ~~Lane-select value.~~ **Answered 2026-12-23:** see §3 and §3.1 step 6.
3. ~~Manual-gain sequence.~~ **Answered 2026-12-24:** §9.1.
4. ~~ESPsoup's 5 GHz tuning path.~~ **Answered 2026-12-24:** §7.1. On our
   PHY the part that matters is `esp_wifi_set_channel` onto a 5 GHz channel.
5. ~~Hardware DC calibration~~ **Answered 2026-12-23:** §10.3.
7. **Gain coverage of §10:** which receiver gain indices the 7 or 9 measured
   steps cover, and whether index 81 is among them. Not yet analysed.
6. **PARLIO path**: the GPIO-matrix signal indices and how to enable the
   diagnostic bus output.
