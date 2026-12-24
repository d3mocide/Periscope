#!/usr/bin/env bash
# Build (and optionally flash) Periscope for one board.
#   tools/build.sh <board> [flash <port>]
# Boards: c5 (NM-CYD-C5, esp32c5), cyd28 (ESP32-2432S028R), cyd35 (E32R35T).
# Each board builds in firmware/build-<board> with its own sdkconfig, from
# sdkconfig.defaults + sdkconfig.defaults.<target> + boards/<board>.defaults.
# Run with ESP-IDF v5.5.6 exported (. ~/esp/esp-idf/export.sh).
set -euo pipefail
board="${1:?usage: tools/build.sh <c5|cyd28|cyd35> [flash <port>]}"
case "$board" in
    c5) target=esp32c5; baud=921600 ;;
    cyd28|cyd35) target=esp32; baud=460800 ;;   # CH340: 921600 corrupts reads
    *) echo "unknown board: $board" >&2; exit 2 ;;
esac
fw="$(cd "$(dirname "$0")/../firmware" && pwd)"
bdir="$fw/build-$board"
idf.py -C "$fw" -B "$bdir" -DIDF_TARGET="$target" -DSDKCONFIG="$bdir/sdkconfig" \
    -DSDKCONFIG_DEFAULTS="$fw/sdkconfig.defaults;$fw/boards/$board.defaults" build
( cd "$bdir" && esptool.py --chip "$target" merge_bin -o "periscope-$board.bin" @flash_args >/dev/null )
echo "image: $bdir/periscope-$board.bin"
if [ "${2:-}" = flash ]; then
    port="${3:?flash needs a port}"
    ( cd "$bdir" && esptool.py --chip "$target" -p "$port" -b "$baud" write_flash @flash_args )
fi
