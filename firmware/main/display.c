#include "display.h"

#include <stdbool.h>
#include <string.h>

#include "board_pins.h"
#include "bus_lock.h"
#include "font5x7.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "display";

// Panel settings. Orientation, colour order and inversion are bench-tuned;
// see WORKLOG.md for what was observed.
#define LCD_PCLK_HZ     (40 * 1000 * 1000)
#define LCD_INVERT      false   // bench 2026-12-23: true inverted every colour
#define LCD_BGR         false
#define LCD_SWAP_XY     true
#define LCD_MIRROR_X    true
#define LCD_MIRROR_Y    false

// One strip of pixels per transfer: full width x 16 rows (10 KiB).
#define STRIP_ROWS      16
#define STRIP_PIXELS    (DISPLAY_W * STRIP_ROWS)

static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_done;
static uint16_t *s_strip;   // DMA-capable, internal RAM, on the heap

static bool on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_done, &woken);
    return woken == pdTRUE;
}

// The panel takes RGB565 big-endian over SPI.
static inline uint16_t swap16(uint16_t c)
{
    return (uint16_t)((c >> 8) | (c << 8));
}

// Caller holds the bus lock. Blocks until the transfer is finished, so the
// strip can be reused and the bus is idle when the lock is released.
static void blit(int x, int y, int w, int h, const uint16_t *px)
{
    esp_lcd_panel_draw_bitmap(s_panel, x, y, x + w, y + h, px);
    xSemaphoreTake(s_done, portMAX_DELAY);
}

void display_backlight(bool on)
{
    gpio_set_level(PIN_LCD_BL, on ? 1 : 0);
}

esp_err_t display_init(void)
{
    s_done = xSemaphoreCreateBinary();
    s_strip = heap_caps_malloc(STRIP_PIXELS * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ESP_RETURN_ON_FALSE(s_done && s_strip, ESP_ERR_NO_MEM, TAG, "no memory");

    gpio_config_t bl = {
        .pin_bit_mask = 1ULL << PIN_LCD_BL,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&bl), TAG, "backlight gpio");
    display_backlight(false);

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = PIN_LCD_CS,
        .dc_gpio_num = PIN_LCD_DC,
        .spi_mode = 0,
        .pclk_hz = LCD_PCLK_HZ,
        .trans_queue_depth = 4,
        .on_color_trans_done = on_color_done,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = -1,   // tied to board reset
        .rgb_ele_order = LCD_BGR ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };

    bus_lock();
    esp_err_t err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)PIN_SPI_HOST, &io_cfg, &s_io);
    if (err == ESP_OK) err = esp_lcd_new_panel_st7789(s_io, &panel_cfg, &s_panel);
    if (err == ESP_OK) err = esp_lcd_panel_reset(s_panel);   // software reset (no reset GPIO)
    if (err == ESP_OK) err = esp_lcd_panel_init(s_panel);
    if (err == ESP_OK) err = esp_lcd_panel_invert_color(s_panel, LCD_INVERT);
    if (err == ESP_OK) err = esp_lcd_panel_swap_xy(s_panel, LCD_SWAP_XY);
    if (err == ESP_OK) err = esp_lcd_panel_mirror(s_panel, LCD_MIRROR_X, LCD_MIRROR_Y);
    if (err == ESP_OK) err = esp_lcd_panel_disp_on_off(s_panel, true);
    bus_unlock();
    ESP_RETURN_ON_ERROR(err, TAG, "panel init");

    display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
    display_backlight(true);
    ESP_LOGI(TAG, "ST7789 up: %dx%d, pclk %d Hz", DISPLAY_W, DISPLAY_H, LCD_PCLK_HZ);
    return ESP_OK;
}

void display_fill(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    const uint16_t c = swap16(color);
    const int rows_per = STRIP_PIXELS / w;
    const int fill_px = (rows_per < h ? rows_per : h) * w;
    bus_lock();
    for (int i = 0; i < fill_px; i++) {
        s_strip[i] = c;
    }
    for (int row = 0; row < h; row += rows_per) {
        int n = (h - row < rows_per) ? h - row : rows_per;
        blit(x, y + row, w, n, s_strip);
    }
    bus_unlock();
}

int display_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale)
{
    if (scale < 1) scale = 1;
    const int cw = (FONT_W + 1) * scale;   // one blank column between glyphs
    const int ch = (FONT_H + 1) * scale;   // one blank row below
    if (cw * ch > STRIP_PIXELS) {
        return x;
    }
    const uint16_t f = swap16(fg), b = swap16(bg);
    bus_lock();
    for (; *s && x + cw <= DISPLAY_W; s++, x += cw) {
        for (int py = 0; py < ch; py++) {
            for (int px = 0; px < cw; px++) {
                bool on = font5x7_pixel(*s, px / scale, py / scale);
                s_strip[py * cw + px] = on ? f : b;
            }
        }
        blit(x, y, cw, ch, s_strip);
    }
    bus_unlock();
    return x;
}

void display_render(int x, int y, int w, int h, display_row_fn fn, void *ctx)
{
    if (w <= 0 || h <= 0 || w > DISPLAY_W) return;
    const int rows_per = STRIP_PIXELS / w;
    bus_lock();
    for (int row = 0; row < h; row += rows_per) {
        const int n = (h - row < rows_per) ? h - row : rows_per;
        for (int r = 0; r < n; r++) fn(row + r, s_strip + r * w, ctx);
        blit(x, y + row, w, n, s_strip);
    }
    bus_unlock();
}
