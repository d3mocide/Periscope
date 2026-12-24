# AGENTS.md — rules for coding agents

Read this before touching the repo.

## 1. What this is

Periscope is a receive-only handheld spectrum scanner. It runs on one
NM-CYD-C5 board (ESP32-C5 plus display, touch, SD and a GPS port) and uses the
C5's undocumented dump-engine capture to read raw I/Q. See [README.md](README.md).

It is a **sibling of Oscilla, not part of it.** Don't write notes, decisions or
worklog entries into the Oscilla repo, and don't import Oscilla's documents as
authority. Code may be shared later on purpose (both are MIT).

## 2. Authority

| Question | Authority |
|---|---|
| How the capture mechanism works | [`docs/c5-capture-mechanism.md`](docs/c5-capture-mechanism.md), the facts-only spec |
| Pins and board facts | [`docs/hardware/nm-cyd-c5.md`](docs/hardware/nm-cyd-c5.md). It is **unverified** until each pin has a bench tag |
| Contested or deferred choices | [`docs/DECISIONS.md`](docs/DECISIONS.md) (`D-n`) |
| What to do next, and what "done" means | [`ROADMAP.md`](ROADMAP.md) |
| History | [`WORKLOG.md`](WORKLOG.md), newest first |

## 3. Invariants

1. **Clean room.** Never open, fetch, search or quote the source or docs of
   the projects in [`NOTICE`](NOTICE) (ESP-SDR, ESPsoup), or of C5VRX or CYM.
   Work from the spec, Espressif's public docs and headers, and our own bench
   results. If the spec is missing a fact, **stop and ask**; a spec author adds
   it. See [`docs/CLEAN-ROOM.md`](docs/CLEAN-ROOM.md).
2. **Receive-only.** No command, path or build option transmits. In particular:
   - never call the `esp_phy_cert_test.h` transmit functions (spec §12);
   - never re-run loopback IQ calibration after boot (spec §10);
   - never use active scans, AP/APSTA mode, association, ESP-NOW, BLE
     advertising or connections, or raw 802.11 transmit.

   Accepted emissions: the PHY's own boot calibration, which every ESP32
   Wi-Fi firmware does ([D-3](docs/DECISIONS.md)), and PHY calibration on
   retune, e.g. spec §10 DC calibration ([D-6](docs/DECISIONS.md)). Keep
   their TX-skip flags and log each call. If a task seems to need any other
   transmit, stop and ask.
3. **Statics stay below `0x40820000`.** Bank 1 belongs to the dump engine.
   Keep the linker assert. If a change makes the build fail on it, make the
   image smaller; never remove the assert.
4. **Pins only from `docs/hardware/nm-cyd-c5.md`**, and only once bench-verified.
5. **Never commit field data.** Captures, I/Q files and GPS tracks stay out of
   git (`.gitignore` covers the usual names).

## 4. Toolchain

ESP-IDF **v5.5.6** at `~/esp/esp-idf` (shared with Oscilla). The PHY library
is version-sensitive (spec §6), so changing the IDF version is a decision, not
an upgrade.

## 5. Workflow

- Verify before claiming. "It should work" is not a result; give the build,
  test or bench output.
- A phase is done when its exit gate is shown, on hardware where the gate says
  hardware. Say which part is unverified.
- Record real work in `WORKLOG.md`, newest first, and failed experiments too.
- Stage only what you changed. Commit when asked or at a natural end of a
  task; never push unless Will asks.
