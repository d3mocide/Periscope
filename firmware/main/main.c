// Periscope: boot self-test (display, PSRAM, touch, SD, extras, radio,
// capture, console) on the boot screen, then the scanner. Display, polled
// touch and SD sit behind one bus lock, on one SPI bus (C5) or two (Lite).
#include <stdio.h>

#include "board_pins.h"
#include "chip.h"
#include "boot.h"
#include "bus_lock.h"
#include "capture.h"
#include "console.h"
#include "display.h"
#include "dsp.h"
#include "orient.h"
#include "presets.h"
#include "extras.h"
#include "obs_theme.h"
#include "scanner.h"
#include "sdcard.h"
#include "settings.h"
#include "touch.h"
#include "touch_cal.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "variant.h"

static const char *TAG = "periscope";

// Section ends from the linker (see components/capture_guard).
extern int _iram_end, _data_end, _noinit_end, _bss_end;

static void log_section_ends(void)
{
    ESP_LOGI(TAG, "%s on %s: _iram_end=%p _data_end=%p _noinit_end=%p _bss_end=%p (limits: capture_guard)",
             BOARD_NAME, CHIP_NAME, &_iram_end, &_data_end, &_noinit_end, &_bss_end);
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
        .sclk_io_num = PIN_LCD_SCK,
        .mosi_io_num = PIN_LCD_MOSI,
        .miso_io_num = PIN_LCD_MISO,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = PANEL_W * 16 * 2 + 8,
    };
    esp_err_t err = spi_bus_initialize(PIN_LCD_HOST, &bus, SPI_DMA_CH_AUTO);
#if !BOARD_SPI_SHARED
    if (err == ESP_OK) {
        spi_bus_config_t sd = {
            .sclk_io_num = PIN_SD_SCK,
            .mosi_io_num = PIN_SD_MOSI,
            .miso_io_num = PIN_SD_MISO,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
            .max_transfer_sz = 4096,
        };
        err = spi_bus_initialize(PIN_SD_HOST, &sd, SPI_DMA_CH_AUTO);
    }
#endif
    return err;
}

#define LED_LEVEL 40   // WS2812 is very bright; 40/255 is plenty

static void nvs_up(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

// One quick check of the capture path: a 20 MS/s snapshot through the DSP.
static esp_err_t capture_check(char *detail, size_t n)
{
    if (dsp_init() != ESP_OK) return ESP_ERR_NO_MEM;
    int16_t *const db = dsp_work_db();
    const uint32_t count = dsp_samples_for(4);
    const uint32_t *words;
    cap_info_t info;
    capture_lock();
    esp_err_t err = capture_snapshot_fast(CHIP_SCAN_DIV, count, &words, &info);
    const int blocks = err == ESP_OK ? dsp_spectrum(words, count, db) : 0;
    capture_unlock();
    if (err != ESP_OK) return err;
    if (!blocks) return ESP_FAIL;
    uint8_t gmn, gmx;
    dsp_last_gain(&gmn, &gmx);
    snprintf(detail, n, "FLOOR %d G%u", dsp_noise_floor(db) / 10, gmn);
    return ESP_OK;
}

static esp_err_t psram_check(char *detail, size_t n)
{
    if (!BOARD_HAS_PSRAM) return ESP_ERR_NOT_SUPPORTED;
    const size_t total = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    if (!total) return ESP_ERR_NOT_FOUND;
    // write and read back a pattern through 64 KB
    const size_t words = 16384;
    uint32_t *p = heap_caps_malloc(words * 4, MALLOC_CAP_SPIRAM);
    if (!p) return ESP_ERR_NO_MEM;
    for (size_t i = 0; i < words; i++) p[i] = (uint32_t)i * 2654435761u;
    size_t bad = 0;
    for (size_t i = 0; i < words; i++) bad += p[i] != (uint32_t)i * 2654435761u;
    heap_caps_free(p);
    if (bad) return ESP_ERR_INVALID_CRC;
    snprintf(detail, n, "%u KB", (unsigned)(total / 1024));
    return ESP_OK;
}

#define BOOT_STEPS 12

void app_main(void)
{
    log_section_ends();
    ESP_LOGI(TAG, "heap at start: internal free %u, psram free %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    const int64_t t_start = esp_timer_get_time();
    char d[24];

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
    variant_load(boot_held);   // 2.8" revisions: panel fix and LED wiring from NVS

    esp_err_t disp_err = display_init();
    if (disp_err != ESP_OK) ESP_LOGE(TAG, "display init failed: %s", esp_err_to_name(disp_err));
    obs_theme_set(settings_get(SET_THEME, OBS_THEME_AMBER));
    orient_init();
    boot_begin(BOOT_STEPS);
#if BOARD_VARIANT_CHECK
    boot_message("HOLD BOOT AT RESET TO REDO SETUP", COLOR_GREY);
#else
    boot_message("HOLD BOOT AT RESET TO RECALIBRATE TOUCH", COLOR_GREY);
#endif
    boot_step("DISPLAY");
    if (disp_err == ESP_OK && display_idd3()) snprintf(d, sizeof d, "%s ID %06lX", BOARD_LCD_NAME, (unsigned long)(display_idd3() & 0xffffff));
    else snprintf(d, sizeof d, "%s %dX%d", BOARD_LCD_NAME, PANEL_W, PANEL_H);
    boot_done_err(disp_err, d);

    boot_step("PSRAM");
    esp_err_t err = psram_check(d, sizeof d);
    if (err == ESP_ERR_NOT_SUPPORTED) boot_done(BOOT_NONE, "NOT FITTED");
    else boot_done_err(err, d);

    boot_step("SETTINGS");
    boot_done(BOOT_OK, settings_get(SET_LAST_MODE, 0xff) == 0xff ? "FIRST BOOT" : "NVS LOADED");

    boot_step("TOUCH");
    esp_err_t touch_err = touch_init();
    touch_cal_t cal;
    const bool have_cal = touch_err == ESP_OK && touch_cal_load(&cal) == ESP_OK;
    boot_done_err(touch_err, boot_held ? "RECALIBRATE" : have_cal ? "CALIBRATED" : "NEEDS CAL");

    boot_step("SD CARD");
    esp_err_t sd_err = sdcard_mount();
    if (sd_err == ESP_OK) snprintf(d, sizeof d, "%lu MB", (unsigned long)sdcard_size_mb());
    if (sd_err == ESP_OK) boot_done(BOOT_OK, d);
    else boot_done(BOOT_NONE, "NO CARD");

    presets_init();
    if (sd_err == ESP_OK) presets_load_sd();

    boot_step("SD R/W");
    if (sd_err == ESP_OK) boot_done_err(sdcard_selftest(), "WRITE+READ");
    else boot_done(BOOT_SKIP, NULL);

    boot_step("SPEAKER");
    variant_apply_led();
    esp_err_t spk_err = speaker_init();
    if (spk_err == ESP_OK) {
        speaker_beep(880, 80);
        speaker_beep(1320, 80);
    }
    boot_done_err(spk_err, "CHIRP");

    boot_step("RGB LED");
    esp_err_t led_err = rgb_led_init();
    if (led_err == ESP_OK) {
        const uint8_t seq[3][3] = { { LED_LEVEL, 0, 0 }, { 0, LED_LEVEL, 0 }, { 0, 0, LED_LEVEL } };
        for (int i = 0; i < 3; i++) {
            rgb_led_set(seq[i][0], seq[i][1], seq[i][2]);
            vTaskDelay(pdMS_TO_TICKS(150));
        }
        rgb_led_set(0, 0, 0);
    }
    boot_done_err(led_err, "R G B");

    boot_step("I2C");
    uint8_t i2c_found[8];
    const int i2c_n = i2c_scan(i2c_found, 8);
    if (i2c_n < 0) {
        boot_done(BOOT_FAIL, "BUS ERROR");
    } else if (i2c_n == 0) {
        boot_done(BOOT_NONE, "NO DEVICES");
    } else {
        int len = snprintf(d, sizeof d, "%d:", i2c_n);
        for (int i = 0; i < i2c_n && i < 3; i++) len += snprintf(d + len, sizeof d - len, " %02X", i2c_found[i]);
        boot_done(BOOT_OK, d);
    }

    // P1: radio up for capture (boot calibration happens here, D-3).
    boot_step("RADIO");
    esp_err_t radio_err = capture_radio_init();
    if (radio_err == ESP_OK) radio_err = capture_tune(2437);
    boot_done_err(radio_err, "RX 2437 MHZ");

    boot_step("CAPTURE");
    if (radio_err == ESP_OK) boot_done_err(capture_check(d, sizeof d), d);
    else boot_done(BOOT_SKIP, NULL);

    boot_step("CONSOLE");
    esp_err_t con_err = console_start();
    boot_done_err(con_err, BOARD_CONSOLE_USJ ? "USB SERIAL" : "UART0");

    ESP_LOGI(TAG, "radio=%s console=%s, heap: internal free %u (largest %u), psram free %u",
             esp_err_to_name(radio_err), esp_err_to_name(con_err),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    // 2.8" revisions: colours and mirroring first, so calibration looks right.
    variant_panel_check();
    boot_redraw();
    // Touch calibration: stored in NVS; hold BOOT through reset to redo it.
    if (touch_err == ESP_OK && (boot_held || !have_cal)) {
        boot_message("TOUCH CALIBRATION NEXT", COLOR_YELLOW);
        vTaskDelay(pdMS_TO_TICKS(1200));
        ESP_ERROR_CHECK(touch_cal_run(&cal));
        esp_err_t cerr = touch_cal_save(&cal);
        ESP_LOGI(TAG, "touch calibration saved: %s", esp_err_to_name(cerr));
        boot_redraw();
    }
    // Portrait: settle once which panel variant is upright (USB at the bottom).
    if (touch_err == ESP_OK) {
        orient_check(&cal, 20000);   // draws its box only while the variant is unknown
        variant_led_check(&cal);      // 2.8" revisions: which pin is red
        boot_redraw();
    }

    char msg[96];
    snprintf(msg, sizeof msg, "READY / RAM %u.%u KB / %lld.%lldS",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) % 1024 * 10 / 1024),
             (esp_timer_get_time() - t_start) / 1000000, (esp_timer_get_time() - t_start) / 100000 % 10);
    boot_message(msg, COLOR_GREEN);
    vTaskDelay(pdMS_TO_TICKS(1200));   // leave the results up a moment
    scanner_run(touch_err == ESP_OK ? &cal : NULL);
}
