idf_component_register(
    SRCS "main.c" "bus_lock.c" "display.c" "font5x7.c" "obs_fonts.c" "obs_theme.c" "obs_gfx.c" "touch.c" "sdcard.c" "touch_cal.c" "extras.c" "capture.c" "console.c" "dsp.c" "scanner.c" "orient.c" "find.c" "menu.c" "settings.c" "boot.c" "ui.c"
    INCLUDE_DIRS "."
    REQUIRES bank1_guard esp_lcd esp_driver_spi esp_driver_gpio esp_driver_sdspi fatfs sdmmc esp_timer nvs_flash esp_driver_rmt esp_driver_ledc esp_driver_i2c esp_wifi esp_event esp_driver_usb_serial_jtag esp_rom esp_app_format
)

# The spectrum is the hot path (about 1 ms per FFT block at -Os); build it for speed.
set_source_files_properties(dsp.c PROPERTIES COMPILE_OPTIONS "-O2")
