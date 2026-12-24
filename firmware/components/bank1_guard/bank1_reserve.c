// Keep the heap allocator out of HP SRAM bank 1; the dump engine owns it.
#include "heap_memory_layout.h"

SOC_RESERVE_MEMORY_REGION(0x40820000, 0x40840000, periscope_dump_bank1);
