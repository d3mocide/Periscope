// Periscope P0: board bring-up. Display, polled touch and SD on one SPI
// bus behind one lock. No radio is started in this image.
#include <stdio.h>

#include "board_pins.h"
#include "bus_lock.h"
#include "capture.h"
#include "console.h"
#include "display.h"
#include "extras.h"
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
    display_fill(8, 134, 40, 38, COLOR_RED);
    display_fill(56, 134, 40, 38, COLOR_GREEN);
    display_fill(104, 134, 40, 38, COLOR_BLUE);
    display_text(22, 176, "R", COLOR_WHITE, COLOR_BLACK, 2);
    display_text(70, 176, "G", COLOR_WHITE, COLOR_BLACK, 2);
    display_text(118, 176, "B", COLOR_WHITE, COLOR_BLACK, 2);
}

#define LED_LEVEL 40   // WS2812 is very bright; 40/255 is plenty

static uint8_t s_i2c_found[8];
static int s_i2c_n;

static void show_i2c(const uint8_t *found, int n)
{
    char buf[40];
    if (found != s_i2c_found) {
        s_i2c_n = n;
        for (int i = 0; i < n && i < 8; i++) s_i2c_found[i] = found[i];
    }
    if (n < 0) {
        snprintf(buf, sizeof buf, "I2C    ERROR");
    } else if (n == 0) {
        snprintf(buf, sizeof buf, "I2C    NONE");
    } else {
        int len = snprintf(buf, sizeof buf, "I2C   ");
        for (int i = 0; i < n && i < 3; i++) len += snprintf(buf + len, sizeof buf - len, " %02X", found[i]);
        if (n > 3) snprintf(buf + len, sizeof buf - len, " +%d", n - 3);
    }
    display_text(8, 114, buf, n > 0 ? COLOR_GREEN : COLOR_GREY, COLOR_BLACK, 2);
}

// BOOT press cycles the RGB LED: off, red, green, blue, white, off ...
static void led_cycle(void)
{
    static int step;
    static const uint8_t c[5][3] = {
        { 0, 0, 0 }, { LED_LEVEL, 0, 0 }, { 0, LED_LEVEL, 0 }, { 0, 0, LED_LEVEL }, { LED_LEVEL, LED_LEVEL, LED_LEVEL },
    };
    static const char *name[5] = { "off", "red", "green", "blue", "white" };
    step = (step + 1) % 5;
    rgb_led_set(c[step][0], c[step][1], c[step][2]);
    speaker_beep(step == 0 ? 660 : 990, 40);
    ESP_LOGI(TAG, "RGB LED %s", name[step]);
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
        .pin_bit_mask = 1ULL << PIN_BOOT_BTN,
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
    // Extras: speaker chirp, RGB LED colour check, I2C scan on CN1.
    esp_err_t spk_err = speaker_init();
    if (spk_err == ESP_OK) {
        speaker_beep(880, 80);
        speaker_beep(1320, 80);
    }
    esp_err_t led_err = rgb_led_init();
    if (led_err == ESP_OK) {
        const uint8_t seq[3][3] = { { LED_LEVEL, 0, 0 }, { 0, LED_LEVEL, 0 }, { 0, 0, LED_LEVEL } };
        for (int i = 0; i < 3; i++) {
            rgb_led_set(seq[i][0], seq[i][1], seq[i][2]);
            vTaskDelay(pdMS_TO_TICKS(300));
        }
        rgb_led_set(0, 0, 0);
    }
    uint8_t i2c_found[8];
    int i2c_n = i2c_scan(i2c_found, 8);
    show_i2c(i2c_found, i2c_n);
    ESP_LOGI(TAG, "extras: speaker=%s led=%s i2c_devices=%d",
             esp_err_to_name(spk_err), esp_err_to_name(led_err), i2c_n);

    // P1: radio up for capture (boot calibration happens here, D-3), then host console.
    esp_err_t radio_err = capture_radio_init();
    if (radio_err == ESP_OK) radio_err = capture_tune(2437);
    display_text(160, 140, radio_err == ESP_OK ? "RADIO OK" : "RADIO ERR",
                 radio_err == ESP_OK ? COLOR_GREEN : COLOR_RED, COLOR_BLACK, 2);
    esp_err_t con_err = console_start();
    ESP_LOGI(TAG, "radio=%s console=%s, heap: internal free %u (largest %u), psram free %u",
             esp_err_to_name(radio_err), esp_err_to_name(con_err),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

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
        show_i2c(s_i2c_found, s_i2c_n);
    } else if (touch_err == ESP_OK) {
        ESP_LOGI(TAG, "touch calibration loaded from NVS");
    }

    display_text(8, 200, "TOUCH THE SCREEN", COLOR_GREY, COLOR_BLACK, 2);

    int last_btn = gpio_get_level(PIN_BOOT_BTN);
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
            if (!b) led_cycle();
        }
        vTaskDelay(pdMS_TO_TICKS(20));   // single core: always yield
    }
}
