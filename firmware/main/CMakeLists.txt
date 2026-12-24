idf_component_register(
    SRCS "main.c" "bus_lock.c" "display.c" "font5x7.c" "touch.c" "sdcard.c" "touch_cal.c" "extras.c" "capture.c" "console.c"
    INCLUDE_DIRS "."
    REQUIRES bank1_guard esp_lcd esp_driver_spi esp_driver_gpio esp_driver_sdspi fatfs sdmmc esp_timer nvs_flash esp_driver_rmt esp_driver_ledc esp_driver_i2c esp_wifi esp_event esp_driver_usb_serial_jtag esp_rom
)
