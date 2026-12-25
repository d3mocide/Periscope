#include "signals.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chip.h"

// ---- Tuning (bench-set; see WORKLOG) ----
#define MAX_TRACKS   24
#define MAX_DET      12
#define MAX_CELLS    128
#define DET_DB10     100     // a cell 10 dB over its floor starts a detection
#define NARROW_DB10  140     // narrow detections (<= 3 cells) need 14 dB: noise peaks are narrow
#define REL_DB10     150     // a signal's extent: cells within 15 dB of its (smoothed) peak
#define SMOOTH       2       // extents from a +-2 cell average
#define EDGE_KHZ     2000    // the window's outer 2 MHz droop: a signal reaching it is cut off
#define NARROW_MAX   3000    // up to this wide is "narrow"
#define CENTRED_KHZ  3000    // a wide signal is only measured from the LO it is centred on
#define FLAT_DB10    60      // "flat top": within 6 dB of the peak (OFDM sparkles)
#define WIN_OPPS     200     // presence is counted over about this many frames in view
#define MIN_OPPS     20      // frames in view before a label is given
#define STALE_MS     30000   // a signal not seen for this long is dropped
#define BLIP_MS      5000    // ... or this long, if it was seen fewer than 3 times
#define HOP_WIN_MS   5000    // hop evidence window
#define HOP_MAX      64
#define HOP_SLOTS    10      // distinct 2 MHz slots in the window before "hopping"

typedef struct {
    sig_info_t s;
    bool used;
    bool hit;               // matched a detection this frame
    int32_t flat_acc;       // flat EMA, x10
    uint32_t lo_mask;       // which LOs (by index mod 32) saw it: one only = our own spur
} track_t;

static track_t s_trk[MAX_TRACKS];
static sig_info_t s_hop;
static struct { int32_t khz, width; int16_t level; uint32_t ms; } s_hops[HOP_MAX];
static int s_hop_i;
static int s_trace;

typedef struct { int32_t centre, width; int16_t level; uint8_t flat; } det_t;

static int32_t iabs(int32_t v) { return v < 0 ? -v : v; }

const char *signals_name(sig_class_t c)
{
    static const char *const N[SIG_N] = { "UNKNOWN", "WI-FI", "BLE ADV", "BLUETOOTH", "MICROWAVE", "CARRIER",
                                          "INTERNAL", "ANALOG VIDEO", "DIGITAL VIDEO" };
    return c < SIG_N ? N[c] : "?";
}

const char *signals_tag(sig_class_t c)
{
    static const char *const T[SIG_N] = { "?", "WIFI", "BLE", "BT", "MW", "CW", "INT", "AV", "DV" };
    return c < SIG_N ? T[c] : "?";
}

// ---- Band plans (IEEE 802.11, Bluetooth Core) ----
static bool wifi_on_grid(int32_t c)
{
    if (c < 3000000) {
        if (iabs(c - 2484000) <= 1500) return true;                       // channel 14
        const int32_t k = (c - 2412000 + 2500) / 5000;
        return c >= 2400000 && k >= 0 && k <= 12 && iabs(c - (2412000 + 5000 * k)) <= 1500;
    }
    static const uint8_t ch20[] = { 36, 40, 44, 48, 52, 56, 60, 64, 100, 104, 108, 112, 116, 120, 124, 128,
                                    132, 136, 140, 144, 149, 153, 157, 161, 165 };
    for (size_t i = 0; i < sizeof ch20; i++) if (iabs(c - (5000000 + 5000 * ch20[i])) <= 1500) return true;
    return false;
}

static bool ble_adv_freq(int32_t c)
{
    return iabs(c - 2402000) <= 1000 || iabs(c - 2426000) <= 1000 || iabs(c - 2480000) <= 1000;
}

// ---- Detection: strongest cell first, grown to 12 dB below its peak.
// Detections that reach the window edge are cut off: they are dropped. ----
static int detect(const int16_t *in, const bool *valid, int n, int32_t lo, int32_t hi, det_t *out)
{
    static int16_t raw[MAX_CELLS], v[MAX_CELLS];
    static uint8_t used[MAX_CELLS];
    if (n > MAX_CELLS) n = MAX_CELLS;
    for (int c = 0; c < n; c++) {   // bridge invalid cells (DC) with their neighbours' lower value
        raw[c] = in[c];
        if (valid && !valid[c]) {
            int16_t l = c > 0 ? in[c - 1] : in[c + 1], r = c < n - 1 ? in[c + 1] : in[c - 1];
            raw[c] = l < r ? l : r;
        }
        used[c] = 0;
    }
    // Extents come from a 5-cell average: at 78 kHz bins an OFDM or DSSS
    // spectrum is grainy enough to split one signal into several.
    for (int c = 0; c < n; c++) {
        int sum = 0, k = 0;
        for (int d = -SMOOTH; d <= SMOOTH; d++) if (c + d >= 0 && c + d < n) { sum += raw[c + d]; k++; }
        v[c] = (int16_t)(sum / k);
    }
    const int32_t cw = (hi - lo) / n;
    const int EDGE_CELLS = (int)(EDGE_KHZ / cw);
    int nd = 0;
    while (nd < MAX_DET) {
        int pk = -1;
        for (int c = 0; c < n; c++) if (!used[c] && v[c] >= DET_DB10 && (pk < 0 || v[c] > v[pk])) pk = c;
        if (pk < 0) break;
        const int edge = v[pk] - REL_DB10 > DET_DB10 ? v[pk] - REL_DB10 : DET_DB10;
        int r0 = pk, r1 = pk;
        // grow, stepping over up to 2 cells below the edge
        for (int c = r0, gap = 0; c > 0 && !used[c - 1] && gap <= 2;) {
            c--;
            if (v[c] >= edge) { r0 = c; gap = 0; } else gap++;
        }
        for (int c = r1, gap = 0; c < n - 1 && !used[c + 1] && gap <= 2;) {
            c++;
            if (v[c] >= edge) { r1 = c; gap = 0; } else gap++;
        }
        int flat = 0;
        int16_t top = v[pk];
        for (int c = r0; c <= r1; c++) if (raw[c] > top) top = raw[c];
        for (int c = r0; c <= r1; c++) {
            used[c] = 1;
            if (v[c] >= v[pk] - FLAT_DB10) flat++;
        }
        const int w = r1 - r0 + 1;
        if (r0 < EDGE_CELLS || r1 > n - 1 - EDGE_CELLS) continue;      // reaches the drooping edge: cut off
        const int32_t centre = lo + (int32_t)(((int64_t)(r0 + r1 + 1) * (hi - lo)) / (2 * n));
        if (w * cw > NARROW_MAX && iabs(centre - (lo + hi) / 2) > CENTRED_KHZ) continue;   // seen off-centre
        if (w <= 3 && top < NARROW_DB10) continue;                     // a noise peak, most likely
        out[nd].centre = centre;
        out[nd].width = w * cw;
        out[nd].level = top;
        out[nd].flat = (uint8_t)(flat * 100 / w);
        nd++;
    }
    return nd;
}

// ---- Classification ----
static void classify(track_t *t)
{
    sig_info_t *s = &t->s;
    s->cls = SIG_UNKNOWN;
    s->conf = 0;
    if (s->opps < MIN_OPPS || s->seen < 3) return;
    const int duty = s->seen * 100 / s->opps;   // %
    const int32_t w = s->width_khz, c = s->centre_khz;
    const bool stable = s->dev_khz <= (w / 5 > 800 ? w / 5 : 800);
    const bool grid = wifi_on_grid(c);
    const int ev = s->opps >= 100 ? 100 : s->opps;   // evidence, 0-100
    int conf = 0;
    sig_class_t k = SIG_UNKNOWN;

    if (w <= 700) {                                       // narrow
        if (duty >= 80 && stable) {
            const bool one_lo = t->lo_mask && !(t->lo_mask & (t->lo_mask - 1));
            k = one_lo ? SIG_INTERNAL : SIG_CARRIER;
            conf = 50 + ev / 2;
        }
    } else if (w <= 3000 && ble_adv_freq(c) && duty < 80) {
        k = SIG_BLE_ADV; conf = 40 + ev / 2;
    } else if (w >= 5000 && duty >= 95 && stable && s->opps >= 60) {
        // continuous wide: video. Wi-Fi pauses; only a never-pausing block on the grid is video.
        if (s->flat < 40 && w <= 22000) { k = SIG_VIDEO_ANALOG; conf = 40 + ev / 3; }
        else if (s->flat >= 50 && w >= 8000 && (!grid || duty >= 99)) { k = SIG_VIDEO_DIGITAL; conf = 30 + ev / 3; }
    } else if (grid && w >= 8000 && w <= 22000 && stable) {
        // OFDM (flat, ~17 MHz) or a DSSS beacon (sloped, narrower at our threshold)
        k = SIG_WIFI; conf = 45 + ev / 2;
    } else if (c >= 2430000 && c <= 2480000 && duty >= 25 && duty <= 85 && s->opps >= 40 &&
               ((!stable && w >= 5000) || (!grid && w >= 8000))) {
        // a magnetron runs on one half of each mains cycle: about half duty.
        // Wi-Fi bursts off the grid run far less (bench 2026-12-24: 13 %).
        k = SIG_MICROWAVE; conf = 30 + ev / 3;
    }
    s->cls = k;
    s->conf = (uint8_t)(conf > 99 ? 99 : conf);
}

// ---- Hopping evidence: narrow one-off detections all over the band ----
static void hop_note(const det_t *d, uint32_t now)
{
    s_hops[s_hop_i].khz = d->centre;
    s_hops[s_hop_i].width = d->width;
    s_hops[s_hop_i].level = d->level;
    s_hops[s_hop_i].ms = now;
    s_hop_i = (s_hop_i + 1) % HOP_MAX;
}

void signals_pass_done(uint32_t now)
{
    uint8_t slot[64];   // 2 MHz slots, 2360-2488 MHz
    memset(slot, 0, sizeof slot);
    int n = 0, distinct = 0;
    int32_t lo = INT32_MAX, hi = 0;
    int16_t lvl = 0;
    for (int i = 0; i < HOP_MAX; i++) {
        if (!s_hops[i].ms || now - s_hops[i].ms > HOP_WIN_MS) continue;
        const int k = (s_hops[i].khz - 2360000) / 2000;
        if (k < 0 || k >= 64) continue;
        if (!slot[k]) { slot[k] = 1; distinct++; }
        n++;
        if (s_hops[i].khz < lo) lo = s_hops[i].khz;
        if (s_hops[i].khz > hi) hi = s_hops[i].khz;
        if (s_hops[i].level > lvl) lvl = s_hops[i].level;
    }
    if (distinct >= HOP_SLOTS && hi - lo >= 30000) {
        if (!s_hop.first_ms) s_hop.first_ms = now;
        s_hop.hop = true;
        s_hop.centre_khz = (lo + hi) / 2;
        s_hop.width_khz = hi - lo;
        s_hop.level = lvl;
        s_hop.cls = SIG_BT_HOP;
        s_hop.conf = (uint8_t)(distinct >= 2 * HOP_SLOTS ? 75 : 45);
        s_hop.seen = (uint16_t)n;
        s_hop.opps = (uint16_t)distinct;
        s_hop.last_ms = now;
    } else if (s_hop.last_ms && now - s_hop.last_ms > HOP_WIN_MS) {
        memset(&s_hop, 0, sizeof s_hop);
    }
}

// ---- Tracking ----
static track_t *track_new(uint32_t now)
{
    track_t *slot = NULL;
    for (int i = 0; i < MAX_TRACKS; i++) if (!s_trk[i].used) { slot = &s_trk[i]; break; }
    if (!slot) {   // full: replace the one with the least evidence, oldest first
        for (int i = 0; i < MAX_TRACKS; i++) {
            if (!slot || s_trk[i].s.seen < slot->s.seen ||
                (s_trk[i].s.seen == slot->s.seen && s_trk[i].s.last_ms < slot->s.last_ms)) slot = &s_trk[i];
        }
    }
    memset(slot, 0, sizeof *slot);
    slot->used = true;
    slot->s.first_ms = now;
    return slot;
}

void signals_frame(int32_t lo, int32_t hi, const int16_t *over, const bool *valid, int n, uint32_t now)
{
    if (hi <= lo || n < 8) return;
    det_t d[MAX_DET];
    const int nd = detect(over, valid, n, lo, hi, d);
    const int32_t mid = (lo + hi) / 2;
    const uint32_t lo_bit = 1u << ((mid / 1000) % 32);
    for (int i = 0; i < MAX_TRACKS; i++) s_trk[i].hit = false;
    if (s_trace > 0) {
        s_trace--;
        bool strong = false;
        for (int j = 0; j < nd; j++) if (d[j].level >= 300) strong = true;
        if (strong) {
            printf("@CELLS lo=%ld", (long)(mid / 1000));
            for (int c = 0; c < n; c++) printf(" %d", over[c]);
            printf("\n");
        }
        for (int j = 0; j < nd; j++)
            printf("@DET lo=%ld centre=%ld width=%ld level=%d flat=%u\n", (long)(mid / 1000), (long)d[j].centre,
                   (long)d[j].width, d[j].level, d[j].flat);
    }

    for (int j = 0; j < nd; j++) {
        track_t *best = NULL;
        int32_t bd = 0;
        for (int i = 0; i < MAX_TRACKS; i++) {
            track_t *t = &s_trk[i];
            if (!t->used || t->hit) continue;
            const int32_t dc = iabs(d[j].centre - t->s.centre_khz);
            int32_t tol = (t->s.width_khz > d[j].width ? t->s.width_khz : d[j].width) / 4;
            if (tol < 1200) tol = 1200;
            const bool narrow_d = d[j].width <= 3000, narrow_t = t->s.width_khz <= 3000;
            if (dc > tol || narrow_d != narrow_t) continue;
            if (!best || dc < bd) { best = t; bd = dc; }
        }
        if (!best) {
            if (d[j].width <= 3000 && !ble_adv_freq(d[j].centre)) hop_note(&d[j], now);
            best = track_new(now);
            best->s.centre_khz = d[j].centre;
            best->s.width_khz = d[j].width;
            best->flat_acc = d[j].flat * 10;
            best->s.level = d[j].level;
        } else {
            const int32_t dc = d[j].centre - best->s.centre_khz;
            best->s.dev_khz += (iabs(dc) - best->s.dev_khz) / 4;
            best->s.centre_khz += dc / 4;
            best->s.width_khz += (d[j].width - best->s.width_khz) / 4;
            best->flat_acc += (d[j].flat * 10 - best->flat_acc) / 4;
            if (d[j].level > best->s.level) best->s.level = d[j].level;
            else best->s.level = (int16_t)(best->s.level - (best->s.level - d[j].level) / 8);
        }
        best->hit = true;
        best->lo_mask |= lo_bit;
        best->s.seen++;
        best->s.last_ms = now;
        best->s.flat = (uint8_t)(best->flat_acc / 10);
    }

    // presence: every signal that fitted inside this window had a chance to be seen
    for (int i = 0; i < MAX_TRACKS; i++) {
        track_t *t = &s_trk[i];
        if (!t->used) continue;
        const uint32_t age = now - t->s.last_ms;
        if (age > STALE_MS || (t->s.seen < 3 && age > BLIP_MS)) {
            t->used = false;
            continue;
        }
        const int32_t half = t->s.width_khz / 2;
        if (t->s.centre_khz - half <= lo + EDGE_KHZ || t->s.centre_khz + half >= hi - EDGE_KHZ) continue;
        if (t->s.width_khz > NARROW_MAX && iabs(t->s.centre_khz - mid) > CENTRED_KHZ) continue;
        t->s.opps++;
        if (t->s.opps > WIN_OPPS) {
            t->s.opps /= 2;
            t->s.seen /= 2;
        }
        if (t->s.seen > t->s.opps) t->s.seen = t->s.opps;
        classify(t);
    }
}

static int cmp_level(const void *a, const void *b)
{
    return (*(const sig_info_t *const *)b)->level - (*(const sig_info_t *const *)a)->level;
}

int signals_list(const sig_info_t **out, int max, uint32_t now, uint32_t max_age)
{
    int n = 0;
    for (int i = 0; i < MAX_TRACKS && n < max; i++) {
        const track_t *t = &s_trk[i];
        if (t->used && t->s.seen >= 3 && signals_age_ms(&t->s, now) <= max_age) out[n++] = &t->s;
    }
    if (s_hop.hop && n < max && signals_age_ms(&s_hop, now) <= max_age) out[n++] = &s_hop;
    qsort(out, n, sizeof out[0], cmp_level);
    return n;
}

const sig_info_t *signals_at(int32_t khz, uint32_t now, uint32_t max_age)
{
    const sig_info_t *best = NULL;
    for (int i = 0; i < MAX_TRACKS; i++) {
        const track_t *t = &s_trk[i];
        if (!t->used || t->s.seen < 3 || signals_age_ms(&t->s, now) > max_age) continue;
        int32_t half = t->s.width_khz / 2;
        if (half < 500) half = 500;
        if (iabs(khz - t->s.centre_khz) > half) continue;
        if (!best || (t->s.cls != SIG_UNKNOWN && (best->cls == SIG_UNKNOWN || t->s.level > best->level))) best = &t->s;
    }
    return best;
}

void signals_clear(void)
{
    memset(s_trk, 0, sizeof s_trk);
    memset(&s_hop, 0, sizeof s_hop);
    memset(s_hops, 0, sizeof s_hops);
}

void signals_trace(int n)
{
    s_trace = n;
}

void signals_log(uint32_t now)
{
    const sig_info_t *l[MAX_TRACKS + 1];
    const int n = signals_list(l, MAX_TRACKS + 1, now, 10000);
    for (int i = 0; i < n; i++) {
        const sig_info_t *s = l[i];
        printf("@SIG %s conf=%u centre=%ld width=%ld level=%d duty=%u/%u dev=%ld flat=%u age=%lu%s\n",
               signals_tag(s->cls), s->conf, (long)s->centre_khz, (long)s->width_khz, s->level, s->seen, s->opps,
               (long)s->dev_khz, s->flat, (unsigned long)signals_age_ms(s, now), s->hop ? " hop" : "");
    }
    printf("@OK sigs %d\n", n);
}
