// Keep the heap allocator out of the Lite capture window (SRAM1,
// 0x3ffe8000-0x3fff8000); the dump engine owns it.
#include "heap_memory_layout.h"

SOC_RESERVE_MEMORY_REGION(0x3ffe8000, 0x3fff8000, periscope_dump_window);
