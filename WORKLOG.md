# Worklog

Newest first. Record failed experiments too, with their evidence.

---

## 2026-12-23 — P0 bring-up: firmware scaffold (host only, not yet on hardware)

**Done (host):**
- `firmware/`: ESP-IDF v5.5.6 app, target esp32c5, 16 MB flash, PSRAM on
  (quad), `-Os`. No radio is started in this image.
- Shared SPI2 bus with one recursive app-level lock (`main/bus_lock.c`) held
  for every display draw, touch sample and SD file operation. All chip
  selects are driven high before the bus comes up so SD init clocks can't
  reach the panel or touch controller.
- ST7789 via `esp_lcd` (landscape 320x240, 40 MHz, invert on, RGB; all
  guesses until seen on the panel). Test pattern: "TL" corner mark, R/G/B
  bars, status lines. Our own 5x7 font (`main/font5x7.c`).
- XPT2046 polled at 2 MHz: Z1/Z2 pressure, median of 5 X/Y reads, raw
  coordinates logged and shown. Press threshold z > 300 is a guess.
- SD via `esp_vfs_fat_sdspi_mount` at `/sd` (never formats), write/read-back
  self-test of `/sd/p0test.txt`. BOOT button (GPIO0) presses logged.
- Pins in `main/board_pins.h`, all marked UNVERIFIED like the table.
- **Bank-1 guard** (`components/bank1_guard/bank1_guard.ld`, linked with
  `target_linker_script`): asserts `_iram_end`, `_data_end`, `_noinit_end`,
  `_bss_end` <= `0x40820000`.

**Evidence:**
- `idf.py build`: OK, 0 warnings. App 0x4b570 bytes.
- Section ends (`nm build/periscope.elf`): `_iram_end` 0x4080e480,
  `_data_end` 0x4081043c, `_noinit_end` 0x4081043c, `_bss_end` /
  `_heap_start` 0x40811500. Headroom to bank 1: 0xeb00 (60,160 bytes).
  `idf.py size`: HP SRAM .text 58,412, .data 8,124, .bss 4,288.
- Assert negative test: a temporary 64 KiB `.bss` array failed the link with
  `Periscope: .bss (_bss_end) reaches SRAM bank 1 (0x40820000)`. Reverted;
  rebuild back to `_bss_end` 0x40811500.

**Failed / fixed on the way:** first build missed `<stdbool.h>` in
`display.h` and `esp_timer` in `main` REQUIRES.

**Not done:** factory flash backup, flashing, every bench check. No board on
USB yet (`/dev/serial/by-id` absent). Bank 1 is not yet reserved from the
heap (P1), so heap buffers may still land in it for now.

---

## 2026-12-23 — Project started

**Why a separate project.** I checked whether Oscilla's probe could host the
C5 capture as an extra mode. It can't without slowing its main firmware down.
The dump engine needs all static sections below `0x40820000`. The probe image
ends at `0x40831020`. With every supported IRAM option moved to flash (Wi-Fi
and PHY fast paths, BLE controller in flash, code run from PSRAM) it still ends
at `0x40825a68`, 23 KB too high. FreeRTOS, the PHY library's own IRAM and
logging can't be moved with supported options. The probe also has no 8 free
pads for the PARLIO path. So the capture gets its own device.

**Hardware chosen:** an NM-CYD-C5 that Will already has (D-1).

**Done:**
- Repo scaffold: README, AGENTS/CLAUDE, MIT licence, NOTICE, decisions,
  roadmap.
- Clean-room process (`docs/CLEAN-ROOM.md`) and the first facts-only spec
  (`docs/c5-capture-mechanism.md`). Its author session read ESP-SDR and ESPsoup
  source, so that session must not write firmware.
- Checked on the host: all 14 private PHY symbols the spec relies on are
  exported by our ESP-IDF v5.5.6 libraries.
- Board notes from a second-hand pin map. They are unverified; the vendor repo
  was unreachable.

**Not done / open:** no firmware yet. D-3 (boot-calibration emission) needs
Will. Spec open questions 1–6.
