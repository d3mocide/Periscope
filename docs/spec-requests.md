# Spec requests (implementer → spec author)

The implementer may not read the GPL sources ([CLEAN-ROOM.md](CLEAN-ROOM.md)).
When the spec is missing a fact, the question goes here. The spec author answers
by adding the fact to [`c5-capture-mechanism.md`](c5-capture-mechanism.md) with a
provenance tag, then marks the request answered.

## R-1 — Does `adctrig()` transmit with ESP-SDR's arguments? (open, blocking)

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

## R-2 — What else must be set for the dump engine to run? (open, blocking)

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
