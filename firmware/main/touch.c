#include "touch.h"

#include <stdlib.h>

#include "board_pins.h"
#include "bus_lock.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"

static const char *TAG = "touch";

// XPT2046 control byte: start bit, 3-bit channel, 12-bit mode,
// differential reference, power-down between conversions (PD = 00).
#define XPT_CMD(ch)   (0x80 | ((ch) << 4))
#define XPT_CH_Y      1
#define XPT_CH_Z1     3
#define XPT_CH_Z2     4
#define XPT_CH_X      5

#define TOUCH_CLK_HZ      (2 * 1000 * 1000)   // XPT2046 max is ~2.5 MHz
#define TOUCH_Z_PRESSED   300                 // bench-tune
#define TOUCH_SAMPLES     5

#if BOARD_TOUCH_BITBANG
// XPT2046 on its own pins (cyd28): both SPI hosts are taken by the panel and
// the SD card. Mode 0, about 0.5 MHz; only a few bytes per read.
#include "esp_rom_sys.h"

esp_err_t touch_init(void)
{
    gpio_config_t out = {
        .pin_bit_mask = 1ULL << PIN_TOUCH_CLK | 1ULL << PIN_TOUCH_MOSI | 1ULL << PIN_TOUCH_CS,
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config_t in = {
        .pin_bit_mask = 1ULL << PIN_TOUCH_MISO | 1ULL << PIN_TOUCH_IRQ,
        .mode = GPIO_MODE_INPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&out), TAG, "touch out pins");
    ESP_RETURN_ON_ERROR(gpio_config(&in), TAG, "touch in pins");
    gpio_set_level(PIN_TOUCH_CS, 1);
    gpio_set_level(PIN_TOUCH_CLK, 0);
    return ESP_OK;
}

static uint8_t bb_byte(uint8_t out)
{
    uint8_t in = 0;
    for (int i = 7; i >= 0; i--) {
        gpio_set_level(PIN_TOUCH_MOSI, (out >> i) & 1);
        esp_rom_delay_us(1);
        gpio_set_level(PIN_TOUCH_CLK, 1);
        esp_rom_delay_us(1);
        in = (uint8_t)(in << 1 | gpio_get_level(PIN_TOUCH_MISO));
        gpio_set_level(PIN_TOUCH_CLK, 0);
    }
    return in;
}

static esp_err_t xpt_read(uint8_t ch, uint16_t *val)
{
    gpio_set_level(PIN_TOUCH_CS, 0);
    bb_byte(XPT_CMD(ch));
    const uint8_t hi = bb_byte(0), lo = bb_byte(0);
    gpio_set_level(PIN_TOUCH_CS, 1);
    *val = (uint16_t)((((hi << 8) | lo) >> 3) & 0x0fff);
    return ESP_OK;
}

#define touch_bus_lock()   ((void)0)   // own pins: nothing to share
#define touch_bus_unlock() ((void)0)

#else
static spi_device_handle_t s_dev;
#define touch_bus_lock()   bus_lock()
#define touch_bus_unlock() bus_unlock()

esp_err_t touch_init(void)
{
    spi_device_interface_config_t cfg = {
        .clock_speed_hz = TOUCH_CLK_HZ,
        .mode = 0,
        .spics_io_num = PIN_TOUCH_CS,
        .queue_size = 1,
    };
    bus_lock();
    esp_err_t err = spi_bus_add_device(PIN_SPI_HOST, &cfg, &s_dev);
    bus_unlock();
    return err;
}

// Caller holds the bus lock.
static esp_err_t xpt_read(uint8_t ch, uint16_t *val)
{
    spi_transaction_t t = {
        .flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA,
        .length = 24,
        .tx_data = { XPT_CMD(ch), 0, 0 },
    };
    esp_err_t err = spi_device_polling_transmit(s_dev, &t);
    *val = (uint16_t)((((t.rx_data[1] << 8) | t.rx_data[2]) >> 3) & 0x0fff);
    return err;
}
#endif

static int cmp_u16(const void *a, const void *b)
{
    return (int)*(const uint16_t *)a - (int)*(const uint16_t *)b;
}

esp_err_t touch_read(touch_sample_t *out)
{
    uint16_t z1 = 0, z2 = 0, xs[TOUCH_SAMPLES], ys[TOUCH_SAMPLES];
    esp_err_t err;

    touch_bus_lock();
    err = xpt_read(XPT_CH_Z1, &z1);
    if (err == ESP_OK) err = xpt_read(XPT_CH_Z2, &z2);
    for (int i = 0; err == ESP_OK && i < TOUCH_SAMPLES; i++) {
        err = xpt_read(XPT_CH_X, &xs[i]);
        if (err == ESP_OK) err = xpt_read(XPT_CH_Y, &ys[i]);
    }
    touch_bus_unlock();
    ESP_RETURN_ON_ERROR(err, TAG, "spi");

    // Pressure grows as Z1 rises and Z2 falls.
    int z = (int)z1 + 4095 - (int)z2;
    if (z < 0) z = 0;
    qsort(xs, TOUCH_SAMPLES, sizeof xs[0], cmp_u16);
    qsort(ys, TOUCH_SAMPLES, sizeof ys[0], cmp_u16);

    out->z = (uint16_t)z;
    out->x = xs[TOUCH_SAMPLES / 2];   // median rejects edge glitches
    out->y = ys[TOUCH_SAMPLES / 2];
    out->pressed = z > TOUCH_Z_PRESSED && z1 > 0;
    return ESP_OK;
}
