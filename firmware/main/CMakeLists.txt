idf_component_register(
    SRCS "main.c" "bus_lock.c" "display.c" "font5x7.c" "touch.c" "sdcard.c" "touch_cal.c"
    INCLUDE_DIRS "."
    REQUIRES bank1_guard esp_lcd esp_driver_spi esp_driver_gpio esp_driver_sdspi fatfs sdmmc esp_timer nvs_flash
)
