#include "settings.h"

#include <string.h>

#include "nvs.h"

#define NVS_NS "periscope"

// last written values, so repeated sets cost nothing
static struct { const char *key; uint8_t v; } s_cache[8];

uint8_t settings_get(const char *key, uint8_t dflt)
{
    nvs_handle_t h;
    uint8_t v = dflt;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, key, &v) != ESP_OK) v = dflt;
        nvs_close(h);
    }
    return v;
}

void settings_set(const char *key, uint8_t v)
{
    int slot = -1;
    for (int i = 0; i < 8; i++) {
        if (s_cache[i].key && !strcmp(s_cache[i].key, key)) {
            if (s_cache[i].v == v) return;
            slot = i;
            break;
        }
        if (!s_cache[i].key && slot < 0) slot = i;
    }
    if (settings_get(key, (uint8_t)~v) == v) {          // already stored
        if (slot >= 0) { s_cache[slot].key = key; s_cache[slot].v = v; }
        return;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, v);
        nvs_commit(h);
        nvs_close(h);
        if (slot >= 0) { s_cache[slot].key = key; s_cache[slot].v = v; }
    }
}
