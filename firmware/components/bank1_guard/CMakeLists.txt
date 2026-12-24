# Bank-1 guard: fails the link if any static section reaches 0x40820000.
# HP SRAM bank 1 (0x40820000-0x4083FFFF) belongs to the dump engine
# (docs/c5-capture-mechanism.md section 2, AGENTS.md invariant 3).
# Never remove this; make the image smaller instead.
idf_component_register()
target_linker_script(${COMPONENT_LIB} INTERFACE "${CMAKE_CURRENT_LIST_DIR}/bank1_guard.ld")
