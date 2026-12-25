# Chip layer: capture_<target>.c (radio, tuning, gain, dump engine).
# Board layer: board.h + boards/<board>.h (pins, display, touch, LED, console).
idf_build_get_property(target IDF_TARGET)
set(chip_srcs "capture_${target}.c")
set(chip_reqs)
if(target STREQUAL "esp32c5")
    list(APPEND chip_reqs esp_driver_usb_serial_jtag)
else()
    list(APPEND chip_reqs esp_driver_uart)
endif()

idf_component_register(
    SRCS "main.c" "bus_lock.c" "display.c" "font5x7.c" "obs_fonts.c" "obs_theme.c" "obs_gfx.c" "touch.c" "sdcard.c" "touch_cal.c" "extras.c" ${chip_srcs} "console.c" "dsp.c" "scanner.c" "orient.c" "find.c" "menu.c" "settings.c" "boot.c" "ui.c" "presets.c" "tune.c" "variant.c" "signals.c" "survey.c" "sigview.c"
    INCLUDE_DIRS "."
    REQUIRES capture_guard esp_lcd esp_driver_spi esp_driver_gpio esp_driver_sdspi fatfs sdmmc esp_timer nvs_flash esp_driver_rmt esp_driver_ledc esp_driver_i2c esp_wifi esp_event esp_rom esp_app_format efuse spi_flash ${chip_reqs}
)

# The spectrum is the hot path (about 1 ms per FFT block at -Os); build it for speed.
set_source_files_properties(dsp.c PROPERTIES COMPILE_OPTIONS "-O2")
