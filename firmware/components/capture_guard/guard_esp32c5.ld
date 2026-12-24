/*
 * Periscope bank-1 guard.
 * HP SRAM bank 1 starts at 0x40820000 and is owned by the dump engine.
 * All static sections must end at or below that address.
 * Symbols come from ESP-IDF's esp32c5 sections.ld.
 */
PERISCOPE_BANK1_START = 0x40820000;

ASSERT(_iram_end   <= PERISCOPE_BANK1_START, "Periscope: IRAM (_iram_end) reaches SRAM bank 1 (0x40820000). Shrink the image; do not remove this assert.")
ASSERT(_data_end   <= PERISCOPE_BANK1_START, "Periscope: .data (_data_end) reaches SRAM bank 1 (0x40820000). Shrink the image; do not remove this assert.")
ASSERT(_noinit_end <= PERISCOPE_BANK1_START, "Periscope: .noinit (_noinit_end) reaches SRAM bank 1 (0x40820000). Shrink the image; do not remove this assert.")
ASSERT(_bss_end    <= PERISCOPE_BANK1_START, "Periscope: .bss (_bss_end) reaches SRAM bank 1 (0x40820000). Shrink the image; do not remove this assert.")
