#include "presets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bus_lock.h"
#include "chip.h"
#include "sdcard.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "presets";

#define MAX_GROUPS 14
#define NVS_NS     "periscope"
#define KEY_RECENT "recent"

static preset_group_t *s_groups;   // heap, MAX_GROUPS
static int s_n;

static preset_group_t *new_group(const char *name, const char *tag)
{
    if (s_n >= MAX_GROUPS) return NULL;
    preset_group_t *g = &s_groups[s_n];
    memset(g, 0, sizeof *g);
    snprintf(g->name, sizeof g->name, "%s", name);
    snprintf(g->tag, sizeof g->tag, "%s", tag);
    return g;
}

static bool tunable(uint32_t mhz)
{
    return mhz >= CHIP_TUNE_MIN_MHZ && mhz <= CHIP_TUNE_MAX_MHZ;
}

static void add(preset_group_t *g, const char *label, uint32_t mhz)
{
    if (!g || g->n >= PRESET_MAX_ITEMS || !tunable(mhz)) return;
    snprintf(g->item[g->n].label, PRESET_LABEL_LEN, "%s", label);
    g->item[g->n].mhz = (uint16_t)mhz;
    g->n++;
}

// Keeps a group only if something in it is tunable here.
static void close_group(void)
{
    if (s_n < MAX_GROUPS && s_groups[s_n].n) s_n++;
}

static void wifi5(const char *name, const uint8_t *ch, int n)
{
    preset_group_t *g = new_group(name, "W5");
    char l[PRESET_LABEL_LEN];
    for (int i = 0; i < n; i++) {
        snprintf(l, sizeof l, "%u", ch[i]);
        add(g, l, 5000 + 5u * ch[i]);
    }
    close_group();
}

// 5.8 GHz analog FPV video channel plans (the common public band tables).
static const struct { char band; uint16_t mhz[8]; } FPV[] = {
    { 'A', { 5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725 } },
    { 'B', { 5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866 } },
    { 'E', { 5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945 } },
    { 'F', { 5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880 } },
    { 'R', { 5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917 } },
};

void presets_init(void)
{
    if (!s_groups) s_groups = heap_caps_calloc(MAX_GROUPS, sizeof *s_groups, MALLOC_CAP_DEFAULT);
    if (!s_groups) return;
    s_n = 0;
    char l[PRESET_LABEL_LEN];

    preset_group_t *g = new_group("WIFI 2.4", "WIFI");
    for (int ch = 1; ch <= 13; ch++) {
        snprintf(l, sizeof l, "%d", ch);
        add(g, l, 2407 + 5u * ch);
    }
    add(g, "14", 2484);
    close_group();

    g = new_group("BLE ADV", "BLE");   // advertising channels 37, 38, 39
    add(g, "37", 2402);
    add(g, "38", 2426);
    add(g, "39", 2480);
    close_group();

    static const uint8_t LOW[] = { 36, 40, 44, 48, 52, 56, 60, 64 };
    static const uint8_t MID[] = { 100, 104, 108, 112, 116, 120, 124, 128, 132, 136, 140, 144 };
    static const uint8_t HIGH[] = { 149, 153, 157, 161, 165 };
    wifi5("WIFI 5 LOW", LOW, sizeof LOW);
    wifi5("WIFI 5 MID", MID, sizeof MID);
    wifi5("WIFI 5 HIGH", HIGH, sizeof HIGH);

    for (size_t b = 0; b < sizeof FPV / sizeof FPV[0]; b++) {
        char name[PRESET_NAME_LEN], tag[6];
        snprintf(name, sizeof name, "FPV %c", FPV[b].band);
        snprintf(tag, sizeof tag, "FPV%c", FPV[b].band);
        g = new_group(name, tag);
        for (int i = 0; i < 8; i++) {
            snprintf(l, sizeof l, "%c%d", FPV[b].band, i + 1);
            add(g, l, FPV[b].mhz[i]);
        }
        close_group();
    }
    ESP_LOGI(TAG, "%d built-in groups for %s", s_n, CHIP_NAME);
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

int presets_load_sd(void)
{
    if (!s_groups) return -1;
    bus_lock();
    FILE *f = fopen(SD_MOUNT "/presets.csv", "r");
    if (!f) {
        bus_unlock();
        return -1;
    }
    char line[80];
    int read = 0, skipped = 0;
    preset_group_t *cur = NULL;
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == '#') continue;
        char *c1 = strchr(s, ','), *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        if (!c2) { skipped++; continue; }
        *c1 = *c2 = 0;
        const char *gname = trim(s), *label = trim(c1 + 1);
        const long mhz = strtol(trim(c2 + 1), NULL, 10);
        if (!*gname || !*label || !tunable((uint32_t)mhz)) { skipped++; continue; }
        if (!cur || strncmp(cur->name, gname, PRESET_NAME_LEN - 1) != 0) {
            // a new group starts (lines of one group must be together)
            if (cur && cur->n) s_n++;
            cur = new_group(gname, gname);
            if (!cur) break;   // out of group slots
        }
        if (cur->n >= PRESET_MAX_ITEMS) { skipped++; continue; }
        add(cur, label, (uint32_t)mhz);
        read++;
    }
    if (cur && cur->n && s_n < MAX_GROUPS && cur == &s_groups[s_n]) s_n++;
    fclose(f);
    bus_unlock();
    ESP_LOGI(TAG, "presets.csv: %d entries, %d lines skipped, %d groups in all", read, skipped, s_n);
    return read;
}

int presets_count(void) { return s_n; }

const preset_group_t *presets_group(int g)
{
    return (g >= 0 && g < s_n) ? &s_groups[g] : NULL;
}

int recent_get(uint16_t out[RECENT_MAX])
{
    memset(out, 0, RECENT_MAX * sizeof out[0]);
    nvs_handle_t h;
    size_t len = RECENT_MAX * sizeof out[0];
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, KEY_RECENT, out, &len) != ESP_OK) memset(out, 0, RECENT_MAX * sizeof out[0]);
        nvs_close(h);
    }
    int n = 0;
    while (n < RECENT_MAX && out[n]) n++;
    return n;
}

void recent_push(uint32_t mhz)
{
    uint16_t r[RECENT_MAX], w[RECENT_MAX] = { 0 };
    const int n = recent_get(r);
    if (n && r[0] == mhz) return;   // already newest: no flash write
    w[0] = (uint16_t)mhz;
    int k = 1;
    for (int i = 0; i < n && k < RECENT_MAX; i++) {
        if (r[i] != mhz) w[k++] = r[i];
    }
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, KEY_RECENT, w, sizeof w);
        nvs_commit(h);
        nvs_close(h);
    }
}
