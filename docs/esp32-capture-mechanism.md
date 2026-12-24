# Original ESP32 capture mechanism (Periscope Lite)

Facts for capturing raw I/Q on the **original ESP32** (ESP32-D0WD family, as on
the ESP32-2432S028R and ESP32-32E 3.5" boards). Same rules as
[`c5-capture-mechanism.md`](c5-capture-mechanism.md): facts only, each tagged
with where it came from, and in the spec author's own words. See
[`CLEAN-ROOM.md`](CLEAN-ROOM.md).

`[Espressif binary]` here means our own disassembly of ESP-IDF v5.5.6's ESP32
libraries (`components/esp_phy/lib/esp32`, esp-phy-lib `5695f4f`), or ESP-IDF's
public headers and ROM linker files. Nothing here has a `[bench]` tag yet:
treat every PHY-library fact as unverified until it does.

Written 2026-12-24 by the spec-author session.

## 1. What is different from the C5

| | C5 | Original ESP32 |
|---|---|---|
| Bands | 2.4 and 5 GHz | 2.4 GHz family only. Measured reception 1850–2850 MHz on one board (CW tone ≥ 15 dB over in-band noise); nothing at 2950 MHz `[esp-sdr docs]` |
| Rates | 80 … 4 MS/s | **80, 40, 16 MS/s** only `[esp-sdr source]` |
| Capture memory | SRAM bank 1, owner register | Fixed 64 KiB window at **`0x3ffe8000`**, switched by a DPORT field (§3) |
| PHY calls | `libphy.a` `phy_*` | Mostly **ROM** functions (`rom_*`) plus `libphy.a` (`set_chanfreq`, `ram_chip_i2c_*`) |
| DC calibration staleness | wrap the DC call, count calls | **can't wrap** the DC call; compare DC tables (§8) |
| CPU | 1 core | 2 cores; ESP-SDR builds it **single-core** (§2, open question 2) |

## 2. Build-time requirements

- **Reserve the capture window** `0x3ffe8000`–`0x3fff8000` (64 KiB) from the
  heap with ESP-IDF's `SOC_RESERVE_MEMORY_REGION`. `[esp-sdr source]` This is
  in SRAM1. Its instruction-bus alias is `0x400a8000`–`0x400b8000`. `[Espressif]`
  (ESP32 technical reference: SRAM1 is mapped at both `0x3ffe0000` and `0x400a0000`.)
- **Linker guards** `[esp-sdr source]`: instruction RAM must end at or below
  `0x400a8000`, and initialised data and BSS must end at or below
  `0x3ffe8000`. Fail the build otherwise, as Periscope's `bank1_guard` does on the C5.
- To keep IRAM below the guard, ESP-SDR turns **off** the Wi-Fi IRAM
  optimisations (`ESP_WIFI_IRAM_OPT`, `ESP_WIFI_RX_IRAM_OPT`) and
  `ESP_PHY_IRAM_OPT`, and AMPDU TX/RX. `[esp-sdr source]`
- ESP-SDR also sets `FREERTOS_UNICORE`, CPU 240 MHz, FreeRTOS tick 1000 Hz, and
  enables `ESP_PHY_ENABLE_CERT_TEST`. `[esp-sdr source]` Why single-core and
  why cert-test are not stated anywhere (open questions 2 and 3).
- Crystal: the boards in question use a 40 MHz crystal. The tuning call in §6
  takes a crystal selector: 40 MHz → 0, 26 MHz → 1, 24 MHz → 2.
  `[esp-sdr source]` Read the real value at run time with
  `rtc_clk_xtal_freq_get()`. `[Espressif]`

## 3. Registers

| Address | Name / role | Fields used | Source |
|---|---|---|---|
| `0x60033d90` | dump control | bits 0–14 = sample count *n*; bit 15 = 40 MS/s; bit 16 = 16 MS/s (neither = 80 MS/s); bits 20+ = data source (0 = I/Q); bit 18 = done (set by hardware); bit 19 = trigger (pulse 1 then 0); bit 31 = enable | `[esp-sdr source]` `[esp-sdr docs]`; address also used by our `librftest.a` `adctrig` `[Espressif binary]` |
| `0x60033d94` | dump status | low 15 bits = words written; must equal *n* after a good capture | `[esp-sdr source]`; used by our `adctrig` `[Espressif binary]` |
| `0x60033dc4` | byte/lane select | ESP-SDR writes **`0x03020100`** for capture and restores the old value after | `[esp-sdr source]` `[esp-sdr docs]`. Our `mac_init` contains the constant `0x07060504` near its use of this register `[Espressif binary]`; ESP-SDR's value is the bench-proven one. See open question 4 |
| DPORT `IRAM_DRAM_AHB_SEL` (`DR_REG_DPORT_BASE + 0xA8`) | field `MAC_DUMP_MODE`, bits 5–6 | **3** during capture hands the whole 64 KiB window to the dump engine. 2 exposes only 32 KiB. Restore the old value afterwards | field definition `[Espressif]` (`soc/dport_reg.h`); value `[esp-sdr source]` `[esp-sdr docs]` |
| `0x3ff460a0` | ADC control (DPORT space) | bits 8 and 9 set = force the ADC on. Without it the PHY's power gating inserts short runs of a fixed I/Q value into the capture. Save the two bits and restore them after | `[esp-sdr source]` |
| `0x3ff5c02c` | RX gain | bits 24–31 = forced gain index, bit 23 = force (manual gain), bits 8–14 = highest calibrated index | `[esp-sdr source]`; register used by our `adctrig` `[Espressif binary]` |

DPORT-space registers must be accessed with ESP-IDF's DPORT access helpers
(`DPORT_REG_READ` / `DPORT_REG_WRITE`). `[esp-sdr source]` `[Espressif]`

## 4. Capture sequence `[esp-sdr source]` unless noted

1. If calibration is stale (§8), redo the receive setup (§6, §7) first.
2. Clear the dump control register.
3. Fill the whole 64 KiB window (16,384 words) with a sentinel word.
4. Apply the analog filter setting if one is chosen (§9).
5. Force the ADC on (`0x3ff460a0` bits 8, 9), then wait 2 µs.
6. Save `MAC_DUMP_MODE` and the lane register. Set `MAC_DUMP_MODE` = 3 and the
   lane register to `0x03020100`.
7. Write the control register: *n*, the rate bits, source 0, and enable.
8. Pulse the trigger (bit 19 set, then clear).
9. Poll bit 18 with a 20 ms timeout.
10. Read control and status. Clear the control register and wait 10 µs.
11. Restore `MAC_DUMP_MODE`, the lane register and the two ADC bits. Undo the
    filter setting.
12. Check: bit 18 set, status low 15 bits = *n*, every word below *n* changed,
    and every word from *n* up still the sentinel. Anything else is a failed
    capture.

- *n* is at most **16,380**: the last four words stay as overrun sentinels.
  ESP-SDR rejects *n* < 256. `[esp-sdr source]`
- At 80 MS/s a full capture takes about 205 µs. `[esp-sdr docs]`
- ESP-SDR does this with interrupts **on**. It doesn't use a critical section on
  the ESP32 either. `[esp-sdr source]`
- The 40 and 16 MS/s modes are hardware rates. On the S2, lower rates simply
  drop samples with no digital filter, so out-of-band signals alias. Whether
  the ESP32 behaves the same is not stated. Assume it aliases and narrow the
  analog filter for lower rates. `[esp-sdr docs]`

## 5. Sample word

ESP-SDR documents one format for all its Wi-Fi chips: I in bits 0–9 and Q in
bits 10–19 (both 10-bit two's complement), gain index in bits 20–27.
`[esp-sdr docs]` Its ESP32 code uses the words as captured, with no repacking.
`[esp-sdr source]` Confirm on the bench that ESP32 words match (open question 5).

## 6. Radio start-up and tuning

- **Start-up** `[esp-sdr source]`: NVS init, event loop, Wi-Fi init, RAM
  storage, mode NULL, start, power-save off, promiscuous on, then
  `esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE)`. Then the receive setup
  (§7). Then read the gain maximum from `0x3ff5c02c` bits 8–14 and clear bit
  23 (hardware AGC as default).
- **Tuning** `[esp-sdr source]`:
  1. If the frequency is a standard 2.4 GHz channel centre (2412–2472 in 5 MHz
     steps, or 2484), call `set_chanfreq(mhz, 0)` and stop there.
  2. Otherwise call `set_chanfreq(2412, 0)` first (calibrate on a real
     channel). Then:
     - Release the channel's fixed PLL capacitor: read RF I2C block `0x62`,
       host 1, register 0, and write it back with bit 7 cleared. Without this,
       the PLL can stay unlocked even though the synthesiser value changed.
     - Call `rom_set_rf_freq_offset(crystal_selector, mhz, offset)`.
       **On the ESP32 the offset is in 1/1024 MHz units**, not kHz (newer
       chips use kHz). For a kHz offset *k*, pass (k × 1024 + 500) / 1000.
  - Always go through `set_chanfreq`, even for a repeat of the same channel.
    After a direct PLL retune, the Wi-Fi driver may still believe the old
    channel is set, and ignore a request for it.
  - Use the SDK's patched **`ram_chip_i2c_readReg` / `ram_chip_i2c_writeReg`**
    for RF I2C on the ESP32, not the ROM versions. `[esp-sdr docs]`
- **On our libraries** `[Espressif binary]`:
  - `set_chanfreq`, `set_rx_gain_table` and `chip7_sleep_params` are in
    `libphy.a` (`phy_chip_v7.o`).
  - `chip_v7_set_chan_ana`, `ram_chip_i2c_readReg` and `ram_chip_i2c_writeReg`
    are in `phy_chip_v7_ana.o`.
  - `rom_set_rf_freq_offset` (`0x40004ca8`), `rom_pbus_workmode`,
    `rom_pbus_xpd_rx_on`, `rom_pbus_xpd_tx_off` and `rom_set_rxclk_en` are
    ROM functions, from ESP-IDF's ESP32 ROM linker file.
- **Below 2210 MHz: the 5/6 LO divider** `[esp-sdr source]` `[esp-sdr docs]`:
  - For a requested 1842–2209 MHz, program the PLL at **1.2 ×** the request.
    Calibrate and set up the receiver with the normal divider.
  - Then set **CKGEN block `0x65`, host 4, register 0, bit 4** (mask `0x10`)
    to switch the LO to 5/6. Wait 3 ms if it changed.
  - Clear the bit again for any other frequency. The requested number always
    names the true receive frequency.
  - ESP-SDR measured the ratio as 5/6 with an external tone (not the 8/9 that
    older vendor code suggests).
- There is no reliable PLL lock indicator; ESP-SDR doesn't report one.
  `[esp-sdr docs]`

## 7. Receive setup after tuning `[esp-sdr source]`

In this order:
1. `rom_pbus_workmode()`.
2. `rom_pbus_xpd_tx_off()`.
3. `rom_pbus_xpd_rx_on(1)`.
4. `rom_set_rxclk_en(1)`.
5. **Re-apply the gain (§10).** The PBUS work-mode step releases a forced gain.
6. Select the LO divider (§6), then wait 3 ms if it changed.

## 8. DC calibration and staleness

- **Policy** (same as on the C5) `[esp-sdr docs]`: measure DC again at every new
  frequency. Keep the start-up IQ correction and never re-run it, because the
  IQ calibration transmits a test tone in loopback.
- **Sequence** `[esp-sdr source]`, under the PHY lock (`phy_get_lock()`,
  `_lock_acquire` / `_lock_release`):
  1. Note the target frequency as the "measurement frequency".
  2. Clear the manual-gain force (`0x3ff5c02c` bit 23).
  3. Tune the PLL directly to the target, using the off-channel steps of §6
     (capacitor release, then `rom_set_rf_freq_offset`). Then set the LO
     divider for the target.
  4. In `chip7_sleep_params[0]` (a `uint32_t`), clear the bits **`0x20320`**.
     This expires the Wi-Fi/BT DC and gain memory, and keeps the IQ-valid bit
     `0x400`.
  5. Call `set_rx_gain_table(pll_mhz, 0)`, where `pll_mhz` is the PLL frequency
     (1.2 × the request below 2210 MHz).
  6. Clear the measurement frequency.
- **The wrapper** `[esp-sdr source]`: link with
  `-Wl,--wrap=chip_v7_set_chan_ana`. The wrapper always calls the real
  function first. Then, *if* a measurement frequency is set, it repeats step 3
  (direct retune to the target).
  - This differs from the C5, where the wrapper *replaces* the frequency
    argument. Here the PHY tunes to its own reference channel and the wrapper
    immediately retunes to the target.
- **Why the wrapper works here** `[Espressif binary]`: our `libphy.a` call chain
  is `set_rx_gain_table` → `set_rx_gain_testchip_70` → `set_rx_gain_cal_dc` →
  `chip_v7_set_chan_ana`. The last call goes from `phy_chip_v7.o` to
  `phy_chip_v7_ana.o`, across object files, so `--wrap` redirects it.
- **Why staleness can't be counted** `[esp-sdr source]` `[Espressif binary]`:
  - `set_rx_gain_cal_dc` is called from inside the same object file, so a
    wrapper on it never runs. (On Xtensa these local calls resolve inside the
    object.)
  - Instead, after calibrating, copy the two exported DC tables. Before each
    capture, compare them under the PHY lock. Any difference means the PHY
    re-measured DC in the background: calibrate again.
  - The tables are `phy_rxbb_dc` (**16 bytes**) and `phy_rxrf_dc`
    (**136 bytes**). Both sizes match our `libphy.a` common-symbol sizes.
- **Transmit reachability** `[Espressif binary]`:
  - A call graph from relocations in our `libphy.a` shows `set_rx_gain_table`,
    `set_chanfreq`, `chip_v7_set_chan_ana` and `set_rx_gain_cal_dc` reach no
    tone, TX-calibration or IQ-loopback function directly.
  - But all four call through `g_phyFuns`, a table of function pointers into
    ROM, which a static graph can't follow. So this is weaker than the C5's
    §10.2. D-6 accepts calibration emissions anyway.
- The P1 bench result on the C5 (calibration didn't reduce the DC spike, and
  the software DC blocker did) may repeat here. Plan on the software blocker.

## 9. Analog filter `[esp-sdr source]` `[esp-sdr docs]`

- **Where:** RF I2C block `0x67`, host 1, registers 1 and 2. The low 7 bits of
  each are a capacitor code. Keep bit 7.
- **How ESP-SDR uses it:** writes both registers just before a capture, waits
  10 µs, and restores the PHY's values after. It must not be left set across a
  retune or calibration.
- **Approximate full width** (2472 MHz, gain 72, measured from noise FFTs):

  | Code | 8 | 12 | 16 | 24 | 32 | 48 | 64 | 80 | 96 | 112 | 127 |
  |---|---|---|---|---|---|---|---|---|---|---|---|
  | MHz | 67 | 55 | 48 | 38 | 32 | 25 | 20 | 17 | 15 | 14 | 12 |

  Code 0 is "wide open", wider than they could measure.

## 10. Gain `[esp-sdr source]`

- **Manual:** read `0x3ff5c02c`, keep bits 0–22, put the index in bits 24–31,
  set bit 23, and write it once. **Hardware AGC:** clear bit 23.
  - ESP-SDR's ESP32 code does a single write. The C5's low-then-high pulse
    isn't used here.
- Clamp the index to the calibrated maximum in bits 8–14. The minimum is 0.
- Re-apply after every receive setup (§7 step 5).
- Our `librftest.a` has a `force_rx_gain` (`wifi.o`) `[Espressif binary]`.
  Don't link it; the register write above is all that's needed.
- Same caveats as the C5 `[esp-sdr docs]`: the indices are not calibrated in
  dB, and the hardware AGC doesn't protect the ADC from strong continuous
  signals.

## 11. Open questions (for the spec author)

1. **Bench confirmation of everything above** on our libraries. Nothing has a
   `[bench]` tag yet.
2. **Single-core.** Why ESP-SDR builds with `FREERTOS_UNICORE`, and whether a
   dual-core build is safe with the capture window reserved. Not stated in any
   source. The second core would help Periscope (display or DSP on one core,
   radio on the other).
3. **Cert-test option.** Whether `ESP_PHY_ENABLE_CERT_TEST` is needed at all.
   Nothing in the sequence above calls into `librftest.a`.
4. **Lane value.** `0x03020100` (ESP-SDR) vs `0x07060504` (constant in our
   `mac_init`). Bench: capture with ESP-SDR's value first.
5. **Sample word layout** on the ESP32: confirm bits 0–9 = I, 10–19 = Q,
   20–27 = gain index with a known tone and a forced gain.
6. **Memory budget.** 64 KiB is reserved from about 300 KiB of DRAM, with no
   PSRAM on these boards. Measure free internal RAM after Wi-Fi and display
   init.
