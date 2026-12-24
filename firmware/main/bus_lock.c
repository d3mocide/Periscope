#include "bus_lock.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static SemaphoreHandle_t s_bus_mutex;

esp_err_t bus_lock_init(void)
{
    if (s_bus_mutex) {
        return ESP_OK;
    }
    s_bus_mutex = xSemaphoreCreateRecursiveMutex();
    return s_bus_mutex ? ESP_OK : ESP_ERR_NO_MEM;
}

void bus_lock(void)
{
    xSemaphoreTakeRecursive(s_bus_mutex, portMAX_DELAY);
}

void bus_unlock(void)
{
    xSemaphoreGiveRecursive(s_bus_mutex);
}
