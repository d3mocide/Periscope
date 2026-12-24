# Bank-1 guard. HP SRAM bank 1 (0x40820000-0x4083FFFF) belongs to the dump
# engine (docs/c5-capture-mechanism.md section 2, AGENTS.md invariant 3).
#  - bank1_guard.ld fails the link if any static section reaches 0x40820000.
#  - bank1_reserve.c keeps the heap out of bank 1.
# Never remove either; make the image smaller instead.
# WHOLE_ARCHIVE: the reservation is only a table entry, nothing references it,
# so without this the linker would drop it silently.
idf_component_register(SRCS "bank1_reserve.c"
                       PRIV_REQUIRES heap
                       WHOLE_ARCHIVE)
target_linker_script(${COMPONENT_LIB} INTERFACE "${CMAKE_CURRENT_LIST_DIR}/bank1_guard.ld")
