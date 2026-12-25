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
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "display";

// Panel settings. Colour order and inversion are bench-tuned; see WORKLOG.md.
// Landscape (P0-P3) was swap-XY + mirror-X. Portrait is the panel's native
// address order (variant 0) or the same mirrored in both axes (variant 1).
#define LCD_PCLK_HZ     BOARD_LCD_PCLK_HZ
#define LCD_INVERT      BOARD_LCD_INVERT
#define LCD_BGR         BOARD_LCD_BGR
#define LCD_ROWS        PANEL_H // frame memory rows in portrait
#define LCD_ID_HZ       (4 * 1000 * 1000)   // register reads need a slow clock

// ST7789 commands not wrapped by esp_lcd
#define CMD_NORON       0x13    // normal display mode (scroll off)
#define CMD_VSCRDEF     0x33    // vertical scroll definition: TFA, VSA, BFA
#define CMD_VSCRSADD    0x37    // vertical scroll start address

// One strip of pixels per transfer: full width x 16 rows (10 KiB).
#define STRIP_ROWS      16
#define STRIP_PIXELS    (PANEL_W * STRIP_ROWS)

static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_done;
static uint16_t *s_strip;   // DMA-capable, internal RAM, on the heap
static uint16_t *s_strip2;  // second strip: render one while the other is sent
static int s_variant;
static bool s_land;
// Panel fix: inversion, colour order and column mirror. Board defaults, or the
// 2.8" variant record (variant.c) set before display_init().
static bool s_inv = LCD_INVERT, s_bgr = LCD_BGR, s_mx = BOARD_LCD_MIRROR_X;
static int s_w = PANEL_W, s_h = PANEL_H;
static int s_sc_m0, s_sc_h, s_sc_vsp;   // scroll area in frame-memory rows, start pointer
// software scroll (landscape): rows in PSRAM, newest at s_sw_head
static uint16_t *s_sw;
static int s_sw_top, s_sw_h, s_sw_w, s_sw_head;
static int64_t s_sw_drawn;   // last full redraw, us

// A full software redraw is ~70 KB over SPI (~19 ms), so it runs at most
// every SW_REDRAW_US; rows pushed in between are kept and appear together.
#define SW_REDRAW_US 80000

int display_w(void) { return s_w; }
int display_h(void) { return s_h; }
bool display_landscape(void) { return s_land; }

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
    gpio_set_level(PIN_LCD_BL, on ? PIN_LCD_BL_ON : !PIN_LCD_BL_ON);
}

static uint32_t s_id04, s_idd3;
uint32_t display_id04(void) { return s_id04; }
uint32_t display_idd3(void) { return s_idd3; }

// Reads the controller ID registers through a slow, temporary IO handle.
// Caller holds the bus lock. Needs MISO wired to the panel's SDO.
static void read_ids(void)
{
    esp_lcd_panel_io_handle_t io;
    esp_lcd_panel_io_spi_config_t cfg = {
        .cs_gpio_num = PIN_LCD_CS,
        .dc_gpio_num = PIN_LCD_DC,
        .spi_mode = 0,
        .pclk_hz = LCD_ID_HZ,
        .trans_queue_depth = 1,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)PIN_LCD_HOST, &cfg, &io) != ESP_OK) return;
    uint8_t b[4] = { 0 };
    if (esp_lcd_panel_io_rx_param(io, 0x04, b, 4) == ESP_OK) s_id04 = (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3];
    memset(b, 0, sizeof b);
    if (esp_lcd_panel_io_rx_param(io, 0xd3, b, 4) == ESP_OK) s_idd3 = (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3];
    esp_lcd_panel_io_del(io);
    ESP_LOGI(TAG, "panel ID: 04h -> %08lx, D3h -> %08lx (raw, first byte may be a dummy)",
             (unsigned long)s_id04, (unsigned long)s_idd3);
}

#if BOARD_LCD_ID_3WIRE
#include "driver/spi_master.h"
static uint32_t s_id3w04, s_id3wd3;
uint32_t display_id3w04(void) { return s_id3w04; }
uint32_t display_id3wd3(void) { return s_id3wd3; }

// Some panels have no SDO wired and answer reads on SDA (MOSI) instead
// (serial interface I). Command with DC low, then 4 bytes read on MOSI with
// DC high, CS held low throughout. Caller holds the bus lock; no esp_lcd IO
// may own CS/DC while this runs.
static uint32_t read_3wire(spi_device_handle_t dev, uint8_t cmd)
{
    gpio_set_level(PIN_LCD_CS, 0);
    gpio_set_level(PIN_LCD_DC, 0);
    spi_transaction_t t = { .flags = SPI_TRANS_USE_TXDATA, .length = 8, .tx_data = { cmd } };
    spi_device_polling_transmit(dev, &t);
    gpio_set_level(PIN_LCD_DC, 1);
    spi_transaction_t r = { .flags = SPI_TRANS_USE_RXDATA, .rxlength = 32 };
    esp_err_t err = spi_device_polling_transmit(dev, &r);
    gpio_set_level(PIN_LCD_CS, 1);
    if (err != ESP_OK) return 0;
    return (uint32_t)r.rx_data[0] << 24 | r.rx_data[1] << 16 | r.rx_data[2] << 8 | r.rx_data[3];
}

static void read_ids_3wire(void)
{
    gpio_config_t o = { .pin_bit_mask = 1ULL << PIN_LCD_CS | 1ULL << PIN_LCD_DC, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&o);
    gpio_set_level(PIN_LCD_CS, 1);
    spi_device_interface_config_t dc = {
        .mode = 0,
        .clock_speed_hz = 1 * 1000 * 1000,
        .spics_io_num = -1,
        .queue_size = 1,
        .flags = SPI_DEVICE_3WIRE | SPI_DEVICE_HALFDUPLEX,
    };
    spi_device_handle_t dev;
    if (spi_bus_add_device(PIN_LCD_HOST, &dc, &dev) != ESP_OK) return;
    s_id3w04 = read_3wire(dev, 0x04);
    s_id3wd3 = read_3wire(dev, 0xd3);
    spi_bus_remove_device(dev);
    ESP_LOGI(TAG, "panel ID over MOSI (3-wire): 04h -> %08lx, D3h -> %08lx (raw)",
             (unsigned long)s_id3w04, (unsigned long)s_id3wd3);
}
#else
uint32_t display_id3w04(void) { return 0; }
uint32_t display_id3wd3(void) { return 0; }
#endif

// Finds a 16-bit controller code anywhere in a raw read (reads carry a dummy
// bit or byte). Returns 0x9341, 0x7796, 0x8552 (ST7789V 04h) or 0.
uint16_t display_id_decode(uint32_t raw)
{
    static const uint16_t known[] = { 0x9341, 0x7796, 0x8552 };
    if (raw == 0 || raw == 0xffffffff) return 0;
    for (int sh = 0; sh <= 16; sh++)
        for (int k = 0; k < 3; k++)
            if (((raw >> sh) & 0xffff) == known[k]) return known[k];
    return 0;
}

uint16_t display_controller(void)
{
    const uint32_t r[4] = { s_idd3, s_id04, display_id3wd3(), display_id3w04() };
    for (int i = 0; i < 4; i++) {
        uint16_t c = display_id_decode(r[i]);
        if (c) return c;
    }
    return 0;
}

// Creates and initialises the panel with the current fix and mode. Caller
// holds the bus lock.
static esp_err_t panel_up(void)
{
    esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = -1,   // tied to board reset
        .rgb_ele_order = s_bgr ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
    };
    esp_err_t err = esp_lcd_new_panel_st7789(s_io, &panel_cfg, &s_panel);
    if (err == ESP_OK) err = esp_lcd_panel_reset(s_panel);   // software reset (no reset GPIO)
    if (err == ESP_OK) err = esp_lcd_panel_init(s_panel);
    if (err == ESP_OK) err = esp_lcd_panel_invert_color(s_panel, s_inv);
    if (err == ESP_OK) err = esp_lcd_panel_swap_xy(s_panel, s_land);
    if (err == ESP_OK) err = esp_lcd_panel_mirror(s_panel, (s_land ? s_variant == 0 : s_variant != 0) ^ s_mx, s_variant != 0);
    if (err == ESP_OK) err = esp_lcd_panel_disp_on_off(s_panel, true);
    return err;
}

void display_fix_preset(bool invert, bool bgr, bool mirror_x)
{
    s_inv = invert;
    s_bgr = bgr;
    s_mx = mirror_x;
}

void display_fix_get(bool *invert, bool *bgr, bool *mirror_x)
{
    *invert = s_inv;
    *bgr = s_bgr;
    *mirror_x = s_mx;
}

esp_err_t display_set_fix(bool invert, bool bgr, bool mirror_x)
{
    display_scroll_off();
    bus_lock();
    esp_err_t err = ESP_OK;
    const bool rebuild = bgr != s_bgr;   // colour order is fixed when the panel is created
    s_inv = invert;
    s_bgr = bgr;
    s_mx = mirror_x;
    if (rebuild) {
        esp_lcd_panel_del(s_panel);
        s_panel = NULL;
        err = panel_up();
    } else {
        esp_lcd_panel_invert_color(s_panel, s_inv);
        esp_lcd_panel_mirror(s_panel, (s_land ? s_variant == 0 : s_variant != 0) ^ s_mx, s_variant != 0);
    }
    bus_unlock();
    ESP_LOGI(TAG, "panel fix: invert %d, %s, mirror X %d", s_inv, s_bgr ? "BGR" : "RGB", s_mx);
    return err;
}

esp_err_t display_init(void)
{
    // counting: one give per finished colour transfer, two may be in flight
    s_done = xSemaphoreCreateCounting(8, 0);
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

    bus_lock();
    read_ids();
#if BOARD_LCD_ID_3WIRE
    read_ids_3wire();
#endif
    esp_err_t err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)PIN_LCD_HOST, &io_cfg, &s_io);
    if (err == ESP_OK) err = panel_up();
    bus_unlock();
    ESP_RETURN_ON_ERROR(err, TAG, "panel init");

    display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
    display_backlight(true);
    ESP_LOGI(TAG, "%s up: %dx%d, pclk %d Hz, invert %d, %s, mirror X %d", BOARD_LCD_NAME, DISPLAY_W, DISPLAY_H,
             LCD_PCLK_HZ, s_inv, s_bgr ? "BGR" : "RGB", s_mx);
    return ESP_OK;
}

static void tx_param(int cmd, const uint8_t *data, int len)
{
    esp_lcd_panel_io_tx_param(s_io, cmd, data, len);
}

void display_scroll_off(void)
{
    bus_lock();
    const uint8_t def[6] = { 0, 0, LCD_ROWS >> 8, LCD_ROWS & 0xff, 0, 0 };
    tx_param(CMD_VSCRDEF, def, 6);
    const uint8_t sa[2] = { 0, 0 };
    tx_param(CMD_VSCRSADD, sa, 2);
    tx_param(CMD_NORON, NULL, 0);
    s_sc_h = 0;
    s_sw_h = 0;
    bus_unlock();
}

void display_set_mode(bool landscape, int v)
{
    display_scroll_off();
    bus_lock();
    s_variant = v ? 1 : 0;
    s_land = landscape && BOARD_HAS_LANDSCAPE;
    s_w = landscape ? PANEL_H : PANEL_W;
    s_h = landscape ? PANEL_W : PANEL_H;
    esp_lcd_panel_swap_xy(s_panel, s_land);
    esp_lcd_panel_mirror(s_panel, (s_land ? s_variant == 0 : s_variant != 0) ^ s_mx, s_variant != 0);
    bus_unlock();
    display_fill(0, 0, DISPLAY_W, DISPLAY_H, COLOR_BLACK);
}

int display_variant(void)
{
    return s_variant;
}

// Screen row <-> frame-memory row. Variant 1 mirrors rows.
static inline int mem_row(int y)
{
    return s_variant ? LCD_ROWS - 1 - y : y;
}

static void sw_row(int y, uint16_t *row, void *ctx)
{
    const int r = (s_sw_head - y + s_sw_h) % s_sw_h;   // y = 0: newest
    memcpy(row, s_sw + r * s_sw_w, s_sw_w * 2);
}

void display_scroll_area(int top, int height, int width)
{
    if (s_land) {
        if (height <= 0 || width <= 0 || width > DISPLAY_MAX_W || top < 0 || top + height > s_h) return;
        if (!s_sw) s_sw = heap_caps_malloc(PANEL_W * DISPLAY_MAX_W * 2, BOARD_BIG_CAPS);
        if (!s_sw) return;
        memset(s_sw, 0, (size_t)height * width * 2);
        s_sw_top = top;
        s_sw_h = height;
        s_sw_w = width;
        s_sw_head = 0;
        return;
    }
    if (height <= 0 || top < 0 || top + height > LCD_ROWS) return;
    // in frame-memory rows: variant 0 keeps the screen order, variant 1 flips it
    s_sc_m0 = s_variant ? LCD_ROWS - top - height : top;
    s_sc_h = height;
    s_sc_vsp = s_sc_m0;
    const int tfa = s_sc_m0, bfa = LCD_ROWS - s_sc_m0 - height;
    const uint8_t def[6] = { tfa >> 8, tfa & 0xff, height >> 8, height & 0xff, bfa >> 8, bfa & 0xff };
    const uint8_t sa[2] = { s_sc_vsp >> 8, s_sc_vsp & 0xff };
    bus_lock();
    tx_param(CMD_VSCRDEF, def, 6);
    tx_param(CMD_VSCRSADD, sa, 2);
    bus_unlock();
}

// The panel shows frame-memory row m0 + ((L - m0) + (vsp - m0)) mod h at scan
// line L of the area. Variant 0: the screen's top row of the area is scan line
// m0, so a new row goes into the row before vsp and vsp steps back. Variant 1:
// the screen's top is scan line m0 + h - 1, so the new row goes into vsp (the
// oldest row) and vsp steps forward.
void display_scroll_push(const uint16_t *row_be)
{
    if (s_land) {
        if (!s_sw_h) return;
        s_sw_head = (s_sw_head + 1) % s_sw_h;
        memcpy(s_sw + s_sw_head * s_sw_w, row_be, s_sw_w * 2);
        const int64_t now = esp_timer_get_time();
        if (now - s_sw_drawn < SW_REDRAW_US) return;
        s_sw_drawn = now;
        display_render(0, s_sw_top, s_sw_w, s_sw_h, sw_row, NULL);
        return;
    }
    if (!s_sc_h) return;
    int m;
    if (s_variant == 0) {
        s_sc_vsp = s_sc_m0 + (s_sc_vsp - s_sc_m0 + s_sc_h - 1) % s_sc_h;
        m = s_sc_vsp;
    } else {
        m = s_sc_vsp;
        s_sc_vsp = s_sc_m0 + (s_sc_vsp - s_sc_m0 + 1) % s_sc_h;
    }
    const int y = mem_row(m);   // the screen row that addresses frame-memory row m
    bus_lock();
    memcpy(s_strip, row_be, DISPLAY_W * 2);
    blit(0, y, DISPLAY_W, 1, s_strip);
    const uint8_t sa[2] = { s_sc_vsp >> 8, s_sc_vsp & 0xff };
    tx_param(CMD_VSCRSADD, sa, 2);
    bus_unlock();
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
    int n = 0;
    while (s[n] && x + (n + 1) * cw <= DISPLAY_W) n++;   // glyphs that fit on the line
    if (n == 0 || cw * ch > STRIP_PIXELS) {
        return x;
    }
    const uint16_t f = swap16(fg), b = swap16(bg);
    // as many glyphs per transfer as fit in the strip (a whole line, usually)
    const int per = STRIP_PIXELS / (cw * ch);
    bus_lock();
    for (int i = 0; i < n; i += per) {
        const int k = (n - i < per) ? n - i : per, w = k * cw;
        for (int py = 0; py < ch; py++) {
            uint16_t *row = s_strip + py * w;
            for (int g = 0; g < k; g++) {
                const char c = s[i + g];
                for (int px = 0; px < cw; px++) {
                    row[g * cw + px] = font5x7_pixel(c, px / scale, py / scale) ? f : b;
                }
            }
        }
        blit(x + i * cw, y, w, ch, s_strip);
    }
    bus_unlock();
    return x + n * cw;
}

// Ping-pong strips: strip k is filled while strip k-1 is on the wire. Before
// a strip is refilled, the transfer that last used it (k-2) must be done.
typedef struct { int issued, done; } pp_t;

static uint16_t *pp_next(pp_t *p)
{
    if (!s_strip2) {
        if (p->issued > p->done) { xSemaphoreTake(s_done, portMAX_DELAY); p->done++; }
        return s_strip;
    }
    if (p->issued - p->done >= 2) { xSemaphoreTake(s_done, portMAX_DELAY); p->done++; }
    return (p->issued & 1) ? s_strip2 : s_strip;
}

static void pp_send(pp_t *p, int x, int y, int w, int h, const uint16_t *px)
{
    esp_lcd_panel_draw_bitmap(s_panel, x, y, x + w, y + h, px);
    p->issued++;
}

static void pp_drain(pp_t *p)
{
    while (p->done < p->issued) { xSemaphoreTake(s_done, portMAX_DELAY); p->done++; }
}

void display_overlap_on(void)
{
    if (s_strip2) return;
    s_strip2 = heap_caps_malloc(STRIP_PIXELS * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!s_strip2) ESP_LOGW(TAG, "one strip only: drawing will not overlap the transfers");
}

void display_render(int x, int y, int w, int h, display_row_fn fn, void *ctx)
{
    if (w <= 0 || h <= 0 || w > DISPLAY_W) return;
    const int rows_per = STRIP_PIXELS / w;
    pp_t pp = { 0 };
    bus_lock();
    for (int row = 0; row < h; row += rows_per) {
        const int n = (h - row < rows_per) ? h - row : rows_per;
        uint16_t *buf = pp_next(&pp);
        for (int r = 0; r < n; r++) fn(row + r, buf + r * w, ctx);
        pp_send(&pp, x, y + row, w, n, buf);
    }
    pp_drain(&pp);
    bus_unlock();
}

void display_draw_strips(int x, int y, int w, int h, display_strip_fn fn, void *ctx)
{
    if (w <= 0 || h <= 0 || w > DISPLAY_W) return;
    const int rows_per = STRIP_PIXELS / w;
    if (rows_per <= 0) return;
    pp_t pp = { 0 };
    bus_lock();
    for (int row = 0; row < h; row += rows_per) {
        const int n = (h - row < rows_per) ? h - row : rows_per;
        uint16_t *buf = pp_next(&pp);
        fn(buf, y + row, w, n, ctx);
        pp_send(&pp, x, y + row, w, n, buf);
    }
    pp_drain(&pp);
    bus_unlock();
}
