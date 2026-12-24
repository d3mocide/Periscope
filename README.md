# Periscope

A receive-only handheld spectrum scanner built on the ESP32-C5's own radio.

The ESP32-C5 has an undocumented debug path that lets software read the
receiver's raw I/Q samples before the Wi-Fi modem sees them. Periscope uses
that path to show the 2.4 GHz and 5 GHz bands as they really are (spectrum,
waterfall, panorama, signal finding), not just the packets the Wi-Fi and BLE
stacks can decode. Everything runs on the handheld itself.

**Status: nothing built yet.** See [ROADMAP.md](ROADMAP.md) for what comes
first and what "done" means.

## Hardware

- **Now:** NM-CYD-C5, a Cheap-Yellow-Display-format board with an
  ESP32-C5-WROOM-1 (16 MB flash, 8 MB PSRAM), a 2.8" ST7789 display, XPT2046
  resistive touch, microSD, a GPS port and a small speaker amp. One board, no
  wiring. See [docs/hardware/nm-cyd-c5.md](docs/hardware/nm-cyd-c5.md).
- **Later, maybe:** a classic CYD (dual-core ESP32) as display and DSP host with
  a C5 "backpack" as the radio, if the single C5 runs out of CPU
  ([D-1](docs/DECISIONS.md)).

## Ground rules

- **Receive-only.** No transmit command exists in any build.
- **Clean room.** Periscope reimplements a publicly described mechanism from a
  facts-only spec. It contains no code from the GPL projects that found it; see
  [docs/CLEAN-ROOM.md](docs/CLEAN-ROOM.md).
- **Separate from Oscilla.** It's a sibling project with its own notes.

Coding agents: read [AGENTS.md](AGENTS.md) first.

## Licence

MIT, see [LICENSE](LICENSE). Credit for discovering the capture mechanism goes
to the ESPARGOS ESP-SDR authors; see [NOTICE](NOTICE).
