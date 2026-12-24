# Capture-memory guard, one per chip. The dump engine owns a fixed piece of
# internal RAM; nothing else may use it.
#  - NM-CYD-C5 (esp32c5): HP SRAM bank 1, 0x40820000-0x4083FFFF
#    (docs/c5-capture-mechanism.md section 2, AGENTS.md invariant 3).
#  - Lite boards (esp32): the 64 KiB window 0x3ffe8000-0x3fff8000
#    (docs/esp32-capture-mechanism.md section 2).
# guard_<target>.ld fails the link if a static section reaches the region;
# reserve_<target>.c keeps the heap out of it. Never remove either; make the
# image smaller instead.
# WHOLE_ARCHIVE: the reservation is only a table entry, nothing references it,
# so without this the linker would drop it silently.
idf_build_get_property(target IDF_TARGET)
idf_component_register(SRCS "reserve_${target}.c"
                       PRIV_REQUIRES heap
                       WHOLE_ARCHIVE)
target_linker_script(${COMPONENT_LIB} INTERFACE "${CMAKE_CURRENT_LIST_DIR}/guard_${target}.ld")
