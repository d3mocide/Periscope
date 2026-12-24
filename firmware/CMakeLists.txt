# Periscope firmware (ESP-IDF v5.5.6). Targets: esp32c5 (NM-CYD-C5), esp32 (Periscope Lite). Build with tools/build.sh <board>.
cmake_minimum_required(VERSION 3.16)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(periscope)

# Receive-only: fail the build if any transmit function made it into the image.
idf_build_get_property(elf EXECUTABLE)
add_custom_command(TARGET ${elf} POST_BUILD
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/../tools/check_no_tx.py ${CMAKE_NM} $<TARGET_FILE:${elf}>
    VERBATIM)
