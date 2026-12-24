# Worklog

Newest first. Record failed experiments too, with their evidence.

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
