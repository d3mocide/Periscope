#include "extras.h"

#include <stdbool.h>

#include "board_pins.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_tx.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_gpio.h"
#include "esp_rom_sys.h"
#include "soc/gpio_sig_map.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "extras";

#if BOARD_LED_RGB3
// ---- Three-pin common-anode RGB LED (Lite): LEDC PWM, inverted output ----
#define LED_TIMER LEDC_TIMER_1
static int LED_PINS[3] = { PIN_LED_R, PIN_LED_G, PIN_LED_B };
static const ledc_channel_t LED_CH[3] = { LEDC_CHANNEL_1, LEDC_CHANNEL_2, LEDC_CHANNEL_3 };
static bool s_led_up;

static esp_err_t led_channel(int i)
{
    ledc_channel_config_t c = {
        .gpio_num = LED_PINS[i],
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LED_CH[i],
        .timer_sel = LED_TIMER,
        .duty = 0,
        .flags.output_invert = 1,   // common anode: low = lit
    };
    return ledc_channel_config(&c);
}

esp_err_t rgb_led_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LED_TIMER,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&t), TAG, "led timer");
    for (int i = 0; i < 3; i++) ESP_RETURN_ON_ERROR(led_channel(i), TAG, "led channel");
    s_led_up = true;
    return ESP_OK;
}

#ifdef PIN_LED_R_ALT
// New-pattern 2.8": red moves to PIN_LED_R_ALT and PIN_LED_R becomes the amp
// enable (low = on). Safe to call before or after rgb_led_init().
void rgb_led_use_alt(void)
{
    if (LED_PINS[0] == PIN_LED_R_ALT) return;
    if (s_led_up) {
        ledc_stop(LEDC_LOW_SPEED_MODE, LED_CH[0], 1);   // idle high = unlit
        esp_rom_gpio_connect_out_signal(PIN_LED_R, SIG_GPIO_OUT_IDX, false, false);
    }
    LED_PINS[0] = PIN_LED_R_ALT;
    if (s_led_up) led_channel(0);
    gpio_config_t en = { .pin_bit_mask = 1ULL << PIN_LED_R, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&en);
    gpio_set_level(PIN_LED_R, 0);   // amp on
    ESP_LOGI(TAG, "new-pattern LED: red on GPIO %d, GPIO %d is the amp enable (low)", PIN_LED_R_ALT, PIN_LED_R);
}
#endif

esp_err_t rgb_led_set(uint8_t r, uint8_t g, uint8_t b)
{
    const uint8_t v[3] = { r, g, b };
    for (int i = 0; i < 3; i++) {
        ledc_set_duty(LEDC_LOW_SPEED_MODE, LED_CH[i], v[i]);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, LED_CH[i]);
    }
    return ESP_OK;
}
#else
// ---- WS2812: RMT at 10 MHz (0.1 us ticks), GRB order, MSB first ----
#define LED_RES_HZ (10 * 1000 * 1000)

static rmt_channel_handle_t s_led_chan;
static rmt_encoder_handle_t s_led_enc;

esp_err_t rgb_led_init(void)
{
    rmt_tx_channel_config_t ch = {
        .gpio_num = PIN_RGB_LED,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = LED_RES_HZ,
        .mem_block_symbols = 48,
        .trans_queue_depth = 2,
    };
    ESP_RETURN_ON_ERROR(rmt_new_tx_channel(&ch, &s_led_chan), TAG, "rmt channel");
    // WS2812 bit timing: 0 = 0.3 us high + 0.9 us low, 1 = 0.9 us high + 0.3 us low.
    rmt_bytes_encoder_config_t enc = {
        .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },
        .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },
        .flags.msb_first = 1,
    };
    ESP_RETURN_ON_ERROR(rmt_new_bytes_encoder(&enc, &s_led_enc), TAG, "rmt encoder");
    ESP_RETURN_ON_ERROR(rmt_enable(s_led_chan), TAG, "rmt enable");
    return rgb_led_set(0, 0, 0);
}

esp_err_t rgb_led_set(uint8_t r, uint8_t g, uint8_t b)
{
    const uint8_t grb[3] = { g, r, b };
    rmt_transmit_config_t tx = { .loop_count = 0 };
    ESP_RETURN_ON_ERROR(rmt_transmit(s_led_chan, s_led_enc, grb, sizeof grb, &tx), TAG, "rmt tx");
    esp_err_t err = rmt_tx_wait_all_done(s_led_chan, 100);
    esp_rom_delay_us(80);   // latch: line low > 50 us
    return err;
}
#endif

// ---- Speaker: LEDC square wave into the amp (SC8002B on the C5, FM8002E on Lite) ----
#define SPK_TIMER   LEDC_TIMER_0
#define SPK_CHAN    LEDC_CHANNEL_0
#define SPK_RES     LEDC_TIMER_10_BIT
#define SPK_DUTY    (1 << 8)   // 25 %: a bit quieter than a 50 % square

esp_err_t speaker_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = SPK_RES,
        .timer_num = SPK_TIMER,
        .freq_hz = 1000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&t), TAG, "ledc timer");
#ifdef PIN_SPEAKER_EN
    gpio_config_t en = { .pin_bit_mask = 1ULL << PIN_SPEAKER_EN, .mode = GPIO_MODE_OUTPUT };
    ESP_RETURN_ON_ERROR(gpio_config(&en), TAG, "amp enable");
    gpio_set_level(PIN_SPEAKER_EN, 0);   // low = amp on
#endif
    ledc_channel_config_t c = {
        .gpio_num = PIN_SPEAKER,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = SPK_CHAN,
        .timer_sel = SPK_TIMER,
        .duty = 0,
    };
    return ledc_channel_config(&c);
}

void speaker_beep(uint32_t freq_hz, uint32_t ms)
{
    ledc_set_freq(LEDC_LOW_SPEED_MODE, SPK_TIMER, freq_hz);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, SPK_CHAN, SPK_DUTY);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, SPK_CHAN);
    vTaskDelay(pdMS_TO_TICKS(ms));
    ledc_set_duty(LEDC_LOW_SPEED_MODE, SPK_CHAN, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, SPK_CHAN);
}

void speaker_tone(uint32_t freq_hz)
{
    if (freq_hz) ledc_set_freq(LEDC_LOW_SPEED_MODE, SPK_TIMER, freq_hz);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, SPK_CHAN, freq_hz ? SPK_DUTY : 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, SPK_CHAN);
}

// ---- I2C scan on CN1 ----
int i2c_scan(uint8_t *found, int max)
{
    if (PIN_I2C_SCL == GPIO_NUM_NC || PIN_I2C_SDA == GPIO_NUM_NC) return 0;   // no I2C on this board
    i2c_master_bus_config_t cfg = {
        .i2c_port = -1,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = 1,
    };
    i2c_master_bus_handle_t bus;
    esp_err_t err = i2c_new_master_bus(&cfg, &bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c bus: %s", esp_err_to_name(err));
        return -1;
    }
    int n = 0;
    for (uint16_t a = 0x08; a <= 0x77; a++) {
        err = i2c_master_probe(bus, a, 20);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "i2c device at 0x%02x", a);
            if (n < max) found[n] = (uint8_t)a;
            n++;
        } else if (err != ESP_ERR_NOT_FOUND) {
            ESP_LOGW(TAG, "i2c probe 0x%02x: %s", a, esp_err_to_name(err));
        }
    }
    i2c_del_master_bus(bus);
    ESP_LOGI(TAG, "i2c scan on SCL=%d SDA=%d: %d device(s)", PIN_I2C_SCL, PIN_I2C_SDA, n);
    return n;
}
