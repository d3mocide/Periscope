#include "survey.h"

#include <string.h>

#include "board.h"
#include "capture.h"
#include "chip.h"
#include "dsp.h"
#include "signals.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "survey";

#define FS_KHZ      40000
#define HALF_KHZ    11000           // kept either side of the LO
#define CELL_KHZ    250
#define NCELL       (2 * HALF_KHZ / CELL_KHZ)
#define LOG2N       9               // 512 points: 78 kHz bins
#define BLOCKS      4
#define LEAK        2               // floors rise 0.2 dB per pass at most
#define WARM        3               // passes before a LO's floors are trusted

// LOs: the 20 MHz Wi-Fi channel centres (IEEE 802.11). The BLE advertising
// channels fall inside the first and last 2.4 GHz windows.
static const uint16_t LO24[] = { 2412, 2417, 2422, 2427, 2432, 2437, 2442, 2447, 2452, 2457, 2462, 2467, 2472, 2484 };
#if CHIP_HAS_5G
static const uint16_t LO5[] = { 5180, 5200, 5220, 5240, 5260, 5280, 5300, 5320, 5500, 5520, 5540, 5560, 5580,
                                5600, 5620, 5640, 5660, 5680, 5700, 5720, 5745, 5765, 5785, 5805, 5825 };
#define N_LO (sizeof LO24 / sizeof LO24[0] + sizeof LO5 / sizeof LO5[0])
#else
#define N_LO (sizeof LO24 / sizeof LO24[0])
#endif

// On the heap (PSRAM on the C5): as a static it pushes the C5 image into
// the capture bank, and the C5's internal heap is the tighter budget.
static int16_t (*s_floor)[NCELL];
static uint8_t s_warm[N_LO];
static uint16_t s_k0[NCELL], s_k1[NCELL];
static bool s_valid[NCELL];
static bool s_ready;

static bool setup(void)
{
    s_floor = heap_caps_malloc(N_LO * sizeof *s_floor, BOARD_BIG_CAPS);
    if (!s_floor) {
        ESP_LOGE(TAG, "no memory for the survey floors");
        return false;
    }
    const int N = 1 << LOG2N;
    for (int j = 0; j < NCELL; j++) {
        const int32_t f0 = -HALF_KHZ + j * CELL_KHZ, f1 = f0 + CELL_KHZ;
        int k0 = N / 2 + (int)((int64_t)f0 * N / FS_KHZ), k1 = N / 2 + (int)((int64_t)f1 * N / FS_KHZ);
        if (k1 <= k0) k1 = k0 + 1;
        s_k0[j] = (uint16_t)k0;
        s_k1[j] = (uint16_t)k1;
        s_valid[j] = !(f1 > -CELL_KHZ && f0 < CELL_KHZ);   // the DC notch
    }
    for (size_t i = 0; i < N_LO; i++) for (int j = 0; j < NCELL; j++) s_floor[i][j] = INT16_MAX;
    s_ready = true;
    return true;
}

static bool one(int idx, uint32_t mhz)
{
    int16_t *const db = dsp_work_db();
    const uint32_t count = dsp_samples_for_n(BLOCKS, LOG2N);
    const uint32_t *words;
    cap_info_t info;
    capture_lock();
    esp_err_t err = capture_tuned_mhz() == mhz ? ESP_OK : capture_tune(mhz);
    if (err == ESP_OK) err = capture_snapshot_fast(CHIP_SURVEY_DIV, count, &words, &info);
    const int blocks = err == ESP_OK ? dsp_spectrum_n(words, count, db, LOG2N) : 0;
    capture_unlock();
    if (!blocks) return false;
    int16_t over[NCELL];
    int16_t *fl = s_floor[idx];
    for (int j = 0; j < NCELL; j++) {
        int16_t m = db[s_k0[j]];
        for (int k = s_k0[j] + 1; k < s_k1[j]; k++) if (db[k] > m) m = db[k];
        if (fl[j] == INT16_MAX || m < fl[j]) fl[j] = m;
        else fl[j] += LEAK;
        over[j] = (int16_t)(m - fl[j]);
    }
    if (s_warm[idx] < WARM) {
        s_warm[idx]++;
        return true;
    }
    const int32_t lo = (int32_t)mhz * 1000;
    signals_frame(lo - HALF_KHZ, lo + HALF_KHZ, over, s_valid, NCELL, (uint32_t)(esp_timer_get_time() / 1000));
    return true;
}

static void band_los(bool five, const uint16_t **los, int *n, int *base)
{
    *los = LO24;
    *n = sizeof LO24 / sizeof LO24[0];
    *base = 0;
#if CHIP_HAS_5G
    if (five) {
        *los = LO5;
        *n = sizeof LO5 / sizeof LO5[0];
        *base = sizeof LO24 / sizeof LO24[0];
    }
#else
    (void)five;
#endif
}

bool survey_pass(bool five)
{
    if (!s_ready && !setup()) return false;
    const uint16_t *los;
    int n, base;
    band_los(five, &los, &n, &base);
    int ok = 0;
    for (int i = 0; i < n; i++) ok += one(base + i, los[i]);
    signals_pass_done((uint32_t)(esp_timer_get_time() / 1000));
    if (!ok) ESP_LOGW(TAG, "no capture in the pass");
    return ok > 0;
}

bool survey_step(bool five, int nlo)
{
    static int cur[2];
    if (!s_ready && !setup()) return false;
    const uint16_t *los;
    int n, base;
    band_los(five, &los, &n, &base);
    int *c = &cur[five ? 1 : 0], ok = 0, done = 0;
    for (int k = 0; k < nlo; k++) {
        if (*c >= n) *c = 0;
        ok += one(base + *c, los[*c]);
        if (++*c >= n) { done = 1; break; }
    }
    if (done) signals_pass_done((uint32_t)(esp_timer_get_time() / 1000));
    return ok > 0;
}
