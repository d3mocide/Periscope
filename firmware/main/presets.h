// Frequency presets for the Tune screen: built-in channel plans (filtered to
// what this chip can tune), user groups from SD_MOUNT/presets.csv, and the
// last few frequencies tuned (NVS).
#pragma once

#include <stdint.h>

#define PRESET_MAX_ITEMS  16      // per group: one page of the Tune grid
#define PRESET_LABEL_LEN  6       // "A1", "CH6", "165"...
#define PRESET_NAME_LEN   12      // group name on the Tune screen
#define RECENT_MAX        6

typedef struct {
    char label[PRESET_LABEL_LEN];
    uint16_t mhz;
} preset_t;

typedef struct {
    char name[PRESET_NAME_LEN];   // "WIFI 2.4", "FPV R", user names
    char tag[6];                  // short form for the Live header ("WIFI", "FPV R")
    uint8_t n;
    preset_t item[PRESET_MAX_ITEMS];
} preset_group_t;

// Builds the built-in groups. Call once, before presets_load_sd().
void presets_init(void);
// Appends groups from SD_MOUNT "/presets.csv" (lines: group,label,mhz; '#'
// starts a comment). Takes the bus lock. Returns the number of entries read,
// or -1 if there is no file.
int presets_load_sd(void);
int presets_count(void);
const preset_group_t *presets_group(int g);

// Recent frequencies, newest first. Returns how many (0..RECENT_MAX).
int recent_get(uint16_t out[RECENT_MAX]);
void recent_push(uint32_t mhz);
