# Decisions

✅ decided · 🔵 leaning · ⛔ blocking: needs Will before work that depends on it

| ID | Topic | Status | Decision / note |
|---|---|---|---|
| **D-1** | Hardware platform | ✅ Decided (Will, 2026-12-23) | **Start on one NM-CYD-C5 board**, everything on the device. A classic CYD (dual-core ESP32) as display/DSP host with a C5 radio backpack stays open as a later "more power" option. Design the capture and DSP code behind a small interface (frames in, results out) so it can be moved across a link later without a rewrite. |
| **D-2** | Licence and clean room | ✅ Decided (Will, 2026-12-23) | **MIT, clean-room** reimplementation from a facts-only spec ([CLEAN-ROOM.md](CLEAN-ROOM.md)). The GPL projects are credited in `NOTICE` and never copied. |
| **D-3** | Boot RF calibration is the one accepted emission | ✅ Decided (Will, 2026-12-23) | The C5's PHY start-up calibration (including loopback IQ calibration) transmits briefly on every boot. Every ESP32 Wi-Fi firmware does this, and Periscope cannot avoid it while using the Wi-Fi radio. **Accepted as the single known emission.** Never repeat IQ calibration after boot, and ban the cert-test transmit functions by name in a check script (spec §12). Any other transmit still needs Will. |
| **D-4** | Capture path | 🔵 Leaning | **Dump engine first** (bank 1, snapshots, 10-bit, up to 80 MS/s, no pins). The **PARLIO** gap-free path needs 8 clean pads. On this board that costs the GPS port or runs at 2+2 bits ([nm-cyd-c5.md](hardware/nm-cyd-c5.md)). Re-evaluate after P3. |
| **D-5** | ESP-IDF version | 🔵 Leaning | Use **v5.5.6**, already installed for Oscilla. Our PHY library (`5695f4f`) differs from ESP-SDR's C5 build (`e294ff0`), so the P1 spike checks the private PHY calls on ours. |
| **D-6** | PHY calibration emissions on retune | ✅ Decided (Will, 2026-12-23) | The ISM bands we tune are legal to transmit on at these power levels, so the PHY's own calibration emissions (brief low-power loopback tones) are **accepted on retune too**, not only at boot (extends D-3). Still be mindful: keep §10's TX-loopback skip flag, log every calibration call, and add no deliberate transmit feature (frames, tones, beacons). The `check_no_tx.py` bans stay. **2026-12-24:** Will confirmed this covers P3 sweeps too: they retune many times per second, about 13–80 retunes per sweep. The scanner counts retunes and logs them. |
