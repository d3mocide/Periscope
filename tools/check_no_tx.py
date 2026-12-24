#!/usr/bin/env python3
"""Fail if a transmit function is linked into the firmware image.

Periscope is receive-only (AGENTS.md invariant 2, spec section 12). This checks the
final ELF, after the linker has dropped everything nothing calls. Usage: check_no_tx.py <nm> <elf>
"""
import re
import subprocess
import sys
from pathlib import Path

BANNED = {
    # esp_phy_cert_test.h transmit / test-control functions (spec section 12)
    "esp_phy_wifi_tx", "esp_phy_tx_contin_en", "esp_phy_wifi_tx_tone",
    "esp_phy_ble_tx", "esp_phy_bt_tx_tone", "esp_phy_test_start_stop",
    "esp_phy_cbw40m_en", "esp_phy_11ax_tx_set", "esp_phy_rftest_init",
    "esp_phy_rftest_config",
    # Wi-Fi / ESP-NOW frames we never send (AGENTS.md invariant 2)
    "esp_wifi_80211_tx", "esp_wifi_connect", "esp_wifi_scan_start",
    "esp_now_init", "esp_now_send",
    # adctrig() and the PHY transmit helpers it calls (bench 2026-12-23:
    # relocations in librftest.a .text.adctrig). Banned until the spec
    # author says which of its paths transmit.
    # phy_start_tx_tone_step is NOT here: the stock PHY calibration uses it
    # (phy_tx_cal, phy_rx_cal, phy_pwdet), i.e. the D-3 boot emission. Our own
    # code must never call it; see CALL_BANNED below.
    "adctrig", "trig_tx_frame",
    # 802.15.4 transmit
    "esp_ieee802154_transmit", "esp_ieee802154_transmit_at",
}


# Functions our own sources must never call, even though stock libraries link them.
CALL_BANNED = ("phy_start_tx_tone", "phy_start_tx_tone_step", "phy_wifi_tx", "esp_phy_")


def check_sources(src_dir: Path) -> list:
    bad = []
    for f in sorted(src_dir.rglob("*.[ch]")):
        for n, line in enumerate(f.read_text(errors="replace").splitlines(), 1):
            code = line.split("//")[0]
            for name in CALL_BANNED:
                if re.search(r"\b" + name + (r"\w*" if name.endswith("_") else r"\b"), code):
                    bad.append(f"{f}:{n}: {name}")
    return bad


def main() -> int:
    nm, elf = sys.argv[1], sys.argv[2]
    src = Path(__file__).resolve().parent.parent / "firmware"
    if not any((src / "main").glob("*.c")):
        print(f"check_no_tx: FAIL, no sources found in {src / 'main'}", file=sys.stderr)
        return 1
    bad = [b for d in ("main", "components") for b in check_sources(src / d)]
    if bad:
        print("check_no_tx: FAIL, banned call in our sources:\n  " + "\n  ".join(bad), file=sys.stderr)
        return 1
    out = subprocess.run([nm, "--defined-only", elf], capture_output=True, text=True, check=True).stdout
    symbols = {line.split()[-1] for line in out.splitlines() if line.split()}
    # A wrong ELF or nm path must not pass as "nothing banned found".
    if "app_main" not in symbols:
        print(f"check_no_tx: FAIL, app_main not in the symbols of {elf}; wrong file or nm?", file=sys.stderr)
        return 1
    found = sorted(symbols & BANNED)
    if found:
        print("check_no_tx: FAIL, transmit functions linked: " + ", ".join(found), file=sys.stderr)
        return 1
    print(f"check_no_tx: OK, none of {len(BANNED)} banned transmit symbols in {elf}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
