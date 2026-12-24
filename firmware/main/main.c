// Periscope P0: board bring-up. Display, polled touch and SD on one SPI
// bus behind one lock. No radio is started in this image.
#include <stdio.h>

#include "board_pins.h"
#include "bus_lock.h"
#include "display.h"
#include "sdcard.h"
#include "touch.h"
#include "touch_cal.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

static const char *TAG = "periscope";

// Section ends from the linker (see components/bank1_guard).
extern int _iram_end, _data_end, _noinit_end, _bss_end;

static void log_section_ends(void)
{
    ESP_LOGI(TAG, "statics: _iram_end=%p _data_end=%p _noinit_end=%p _bss_end=%p (limit 0x40820000)",
             &_iram_end, &_data_end, &_noinit_end, &_bss_end);
}

static esp_err_t spi_bus_up(void)
{
    // Hold every chip select high before any device talks, so the SD card's
    // init clocks can't be seen by the panel or the touch controller.
    const gpio_num_t cs[] = { PIN_LCD_CS, PIN_TOUCH_CS, PIN_SD_CS };
    for (size_t i = 0; i < sizeof cs / sizeof cs[0]; i++) {
        gpio_set_level(cs[i], 1);
        gpio_set_direction(cs[i], GPIO_MODE_OUTPUT);
        gpio_set_level(cs[i], 1);
    }
    spi_bus_config_t bus = {
        .sclk_io_num = PIN_SPI_SCK,
        .mosi_io_num = PIN_SPI_MOSI,
        .miso_io_num = PIN_SPI_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = DISPLAY_W * 16 * 2 + 8,
    };
    return spi_bus_initialize(PIN_SPI_HOST, &bus, SPI_DMA_CH_AUTO);
}

static void status_line(int row, const char *label, esp_err_t err)
{
    char buf[40];
    snprintf(buf, sizeof buf, "%-6s %s", label, err == ESP_OK ? "OK" : esp_err_to_name(err));
    display_text(8, 60 + row * 18, buf, err == ESP_OK ? COLOR_GREEN : COLOR_RED, COLOR_BLACK, 2);
}

// Orientation and colour check: R/G/B bars and a corner mark top-left.
static void test_pattern(void)
{
    display_text(2, 2, "TL", COLOR_WHITE, COLOR_BLACK, 1);
    display_text(8, 16, "PERISCOPE P0", COLOR_YELLOW, COLOR_BLACK, 3);
    display_fill(8, 120, 40, 40, COLOR_RED);
    display_fill(56, 120, 40, 40, COLOR_GREEN);
    display_fill(104, 120, 40, 40, COLOR_BLUE);
    display_text(22, 164, "R", COLOR_WHITE, COLOR_BLACK, 2);
    display_text(70, 164, "G", COLOR_WHITE, COLOR_BLACK, 2);
    display_text(118, 164, "B", COLOR_WHITE, COLOR_BLACK, 2);
}

static void nvs_up(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void app_main(void)
{
    log_section_ends();
    ESP_LOGI(TAG, "heap: internal free %u, psram free %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    nvs_up();
    ESP_ERROR_CHECK(bus_lock_init());
    ESP_ERROR_CHECK(spi_bus_up());

    gpio_config_t btn = {
        .pin_bit_mask = (1ULL << PIN_BOOT_BTN) | (1ULL << PIN_BOOT_PROBE),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&btn);
    const bool boot_held = gpio_get_level(PIN_BOOT_BTN) == 0;
    ESP_LOGI(TAG, "BOOT button at start: %s", boot_held ? "held" : "released");

    esp_err_t disp_err = display_init();
    if (disp_err != ESP_OK) {
        ESP_LOGE(TAG, "display init failed: %s", esp_err_to_name(disp_err));
    }
    test_pattern();

    esp_err_t touch_err = touch_init();
    status_line(0, "TOUCH", touch_err);

    esp_err_t sd_err = sdcard_mount();
    status_line(1, "SD", sd_err);
    esp_err_t sdt_err = sd_err == ESP_OK ? sdcard_selftest() : sd_err;
    status_line(2, "SD R/W", sdt_err);
    ESP_LOGI(TAG, "P0 result: display=%s touch=%s sd_mount=%s sd_rw=%s",
             esp_err_to_name(disp_err), esp_err_to_name(touch_err),
             esp_err_to_name(sd_err), esp_err_to_name(sdt_err));

    // Touch calibration: stored in NVS; hold BOOT through reset to redo it.
    touch_cal_t cal;
    if (touch_err == ESP_OK && (boot_held || touch_cal_load(&cal) != ESP_OK)) {
        vTaskDelay(pdMS_TO_TICKS(1500));   // leave the status screen up a moment
        ESP_ERROR_CHECK(touch_cal_run(&cal));
        esp_err_t err = touch_cal_save(&cal);
        ESP_LOGI(TAG, "touch calibration saved: %s", esp_err_to_name(err));
        test_pattern();
        status_line(0, "TOUCH", touch_err);
        status_line(1, "SD", sd_err);
        status_line(2, "SD R/W", sdt_err);
    } else if (touch_err == ESP_OK) {
        ESP_LOGI(TAG, "touch calibration loaded from NVS");
    }

    display_text(8, 200, "TOUCH THE SCREEN", COLOR_GREY, COLOR_BLACK, 2);

    int last_btn = gpio_get_level(PIN_BOOT_BTN);
    int last_probe = gpio_get_level(PIN_BOOT_PROBE);
    int idle_polls = 0;
    while (true) {
        touch_sample_t t;
        if (touch_err == ESP_OK && touch_read(&t) == ESP_OK && t.pressed) {
            int sx, sy;
            char buf[40];
            touch_cal_map(&cal, &t, &sx, &sy);
            ESP_LOGI(TAG, "touch x=%d y=%d (raw x=%u y=%u z=%u)", sx, sy, t.x, t.y, t.z);
            snprintf(buf, sizeof buf, "X%3d Y%3d Z%4u ", sx, sy, t.z);
            display_text(8, 200, buf, COLOR_CYAN, COLOR_BLACK, 2);
            display_fill(sx - 1, sy - 1, 3, 3, COLOR_WHITE);
            idle_polls = 0;
        } else if (++idle_polls == 500) {
            ESP_LOGI(TAG, "no touch for 10 s");
        }

        int b = gpio_get_level(PIN_BOOT_BTN);
        if (b != last_btn) {
            ESP_LOGI(TAG, "BOOT button %s", b ? "released" : "pressed");
            last_btn = b;
        }
        int p = gpio_get_level(PIN_BOOT_PROBE);
        if (p != last_probe) {
            ESP_LOGI(TAG, "GPIO%d (BOOT probe) %s", PIN_BOOT_PROBE, p ? "high" : "low");
            last_probe = p;
        }
        // Bench check: backlight off while either BOOT candidate is held low.
        display_backlight(b && p);
        vTaskDelay(pdMS_TO_TICKS(20));   // single core: always yield
    }
}
