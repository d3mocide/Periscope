/*
 * Periscope Lite capture-window guard (docs/esp32-capture-mechanism.md section 2).
 * The dump engine writes the 64 KiB window 0x3ffe8000-0x3fff8000 in SRAM1;
 * its instruction-bus alias is 0x400a8000-0x400b8000.
 * Instruction RAM must end at or below 0x400a8000, and initialised data and
 * BSS at or below 0x3ffe8000. Symbols come from ESP-IDF's esp32 sections.ld.
 */
PERISCOPE_WINDOW_DRAM = 0x3ffe8000;
PERISCOPE_WINDOW_IRAM = 0x400a8000;

ASSERT(_iram_end   <= PERISCOPE_WINDOW_IRAM, "Periscope: IRAM (_iram_end) reaches the capture window alias (0x400a8000). Shrink the image; do not remove this assert.")
ASSERT(_data_end   <= PERISCOPE_WINDOW_DRAM, "Periscope: .data (_data_end) reaches the capture window (0x3ffe8000). Shrink the image; do not remove this assert.")
ASSERT(_noinit_end <= PERISCOPE_WINDOW_DRAM, "Periscope: .noinit (_noinit_end) reaches the capture window (0x3ffe8000). Shrink the image; do not remove this assert.")
ASSERT(_bss_end    <= PERISCOPE_WINDOW_DRAM, "Periscope: .bss (_bss_end) reaches the capture window (0x3ffe8000). Shrink the image; do not remove this assert.")
