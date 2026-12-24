#include "sdcard.h"

#include <stdio.h>
#include <string.h>

#include "board_pins.h"
#include "bus_lock.h"

#include "driver/sdspi_host.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "sdcard";
static sdmmc_card_t *s_card;

esp_err_t sdcard_mount(void)
{
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = PIN_SPI_HOST;

    sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
    dev.host_id = PIN_SPI_HOST;
    dev.gpio_cs = PIN_SD_CS;

    esp_vfs_fat_sdmmc_mount_config_t mount = {
        .format_if_mount_failed = false,   // never wipe a card on its own
        .max_files = 4,
        .allocation_unit_size = 16 * 1024,
    };

    bus_lock();
    esp_err_t err = esp_vfs_fat_sdspi_mount(SD_MOUNT, &host, &dev, &mount, &s_card);
    bus_unlock();
    ESP_RETURN_ON_ERROR(err, TAG, "mount failed");
    sdmmc_card_print_info(stdout, s_card);
    return ESP_OK;
}

esp_err_t sdcard_selftest(void)
{
    static const char *path = SD_MOUNT "/p0test.txt";
    char want[96], got[96] = { 0 };
    snprintf(want, sizeof want, "periscope p0 sd test t=%lld r=%08lx\n",
             (long long)esp_timer_get_time(), (unsigned long)esp_random());

    esp_err_t err = ESP_OK;
    bus_lock();
    FILE *f = fopen(path, "w");
    if (!f) {
        err = ESP_FAIL;
    } else {
        if (fputs(want, f) < 0) err = ESP_FAIL;
        if (fclose(f) != 0) err = ESP_FAIL;
    }
    if (err == ESP_OK) {
        f = fopen(path, "r");
        if (!f || !fgets(got, sizeof got, f)) err = ESP_FAIL;
        if (f) fclose(f);
    }
    bus_unlock();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "write/read of %s failed", path);
        return err;
    }
    if (strcmp(want, got) != 0) {
        ESP_LOGE(TAG, "readback mismatch: wrote \"%s\" read \"%s\"", want, got);
        return ESP_ERR_INVALID_RESPONSE;
    }
    ESP_LOGI(TAG, "wrote and read back %s: %s", path, got);
    return ESP_OK;
}

uint32_t sdcard_size_mb(void)
{
    if (!s_card) return 0;
    return (uint32_t)((uint64_t)s_card->csd.capacity * s_card->csd.sector_size / (1024 * 1024));
}
