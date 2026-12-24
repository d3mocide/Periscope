#include "dsp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"

#define LOG2N 9
#define DCB_SHIFT 7

// All buffers on the heap: statics must stay below bank 1 (11 KB headroom).
static int16_t *s_cos, *s_sin, *s_win, *s_tmp;
static uint8_t *s_log2frac;         // log2(1 + m/256) * 256
static uint16_t *s_rev;
static int32_t *s_re, *s_im;
static uint64_t *s_acc;
static uint8_t s_gmin, s_gmax;      // AGC gain index range of the last spectrum's samples

void dsp_last_gain(uint8_t *mn, uint8_t *mx)
{
    *mn = s_gmin;
    *mx = s_gmax;
}

static void *alloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
}

esp_err_t dsp_init(void)
{
    s_re = alloc(DSP_N * 4); s_im = alloc(DSP_N * 4); s_acc = alloc(DSP_N * 8);
    s_cos = alloc(DSP_N); s_sin = alloc(DSP_N); s_win = alloc(DSP_N * 2);
    s_rev = alloc(DSP_N * 2); s_tmp = alloc(DSP_N * 2); s_log2frac = alloc(256);
    if (!s_re || !s_im || !s_acc || !s_cos || !s_sin || !s_win || !s_rev || !s_tmp || !s_log2frac) {
        return ESP_ERR_NO_MEM;
    }
    for (int k = 0; k < DSP_N / 2; k++) {
        double a = 2.0 * M_PI * k / DSP_N;
        s_cos[k] = (int16_t)lround(32767.0 * cos(a));
        s_sin[k] = (int16_t)lround(32767.0 * sin(a));
    }
    for (int n = 0; n < DSP_N; n++) {
        s_win[n] = (int16_t)lround(32767.0 * 0.5 * (1.0 - cos(2.0 * M_PI * n / DSP_N)));
        unsigned r = 0;
        for (int b = 0; b < LOG2N; b++) r |= ((n >> b) & 1u) << (LOG2N - 1 - b);
        s_rev[n] = (uint16_t)r;
    }
    for (int m = 0; m < 256; m++) s_log2frac[m] = (uint8_t)lround(256.0 * log2(1.0 + m / 256.0)) & 0xff;
    return ESP_OK;
}

static inline int32_t sx10(uint32_t v)
{
    v &= 0x3ff;
    return (v & 0x200) ? (int32_t)v - 1024 : (int32_t)v;
}

// In-place radix-2 decimation-in-time FFT on s_re/s_im (input in bit-reversed order).
static void fft(void)
{
    for (int len = 2, step = DSP_N / 2; len <= DSP_N; len <<= 1, step >>= 1) {
        const int half = len >> 1;
        for (int i = 0; i < DSP_N; i += len) {
            for (int j = 0; j < half; j++) {
                const int32_t c = s_cos[j * step], s = s_sin[j * step];
                const int a = i + j, b = a + half;
                // w = cos - j sin (forward transform)
                const int32_t tr = (int32_t)(((int64_t)s_re[b] * c + (int64_t)s_im[b] * s) >> 15);
                const int32_t ti = (int32_t)(((int64_t)s_im[b] * c - (int64_t)s_re[b] * s) >> 15);
                s_re[b] = s_re[a] - tr;
                s_im[b] = s_im[a] - ti;
                s_re[a] += tr;
                s_im[a] += ti;
            }
        }
    }
}

static int16_t db10(uint64_t x)
{
    if (x == 0) return 0;
    const int e = 63 - __builtin_clzll(x);
    const unsigned m = (unsigned)(e >= 8 ? (x >> (e - 8)) : (x << (8 - e))) & 0xff;
    const int32_t l2q8 = e * 256 + s_log2frac[m];      // log2(x) * 256
    return (int16_t)((l2q8 * 30103) / 256000);         // 10*log10(x) * 10 = log2(x) * 30.103
}

int dsp_spectrum(const uint32_t *w, uint32_t count, int16_t *out)
{
    if (count < DSP_SKIP + DSP_N) return 0;
    int32_t si = 0, sq = 0;
    uint32_t gmin = 0xff, gmax = 0;
    for (uint32_t n = 0; n < count; n++) {
        si += sx10(w[n]);
        sq += sx10(w[n] >> 10);
        // spec section 5: gain index in bits 20-27. Bit 27 reads as a flag on the
        // bench (rare values 171-209 whose low 7 bits match the neighbours), so
        // the index is taken as 7 bits.
        const uint32_t g = (w[n] >> 20) & 0x7f;
        if (n >= DSP_SKIP) {
            if (g < gmin) gmin = g;
            if (g > gmax) gmax = g;
        }
    }
    s_gmin = (uint8_t)gmin;
    s_gmax = (uint8_t)gmax;
    const int32_t mi = si / (int32_t)count, mq = sq / (int32_t)count;
    // DC blocker in Q4 so the slow pole keeps its precision.
    int32_t xi1 = 0, xq1 = 0, yi = 0, yq = 0;
    memset(s_acc, 0, DSP_N * sizeof s_acc[0]);
    int blocks = 0;
    uint32_t n = 0;
    for (; n < DSP_SKIP; n++) {
        const int32_t xi = (sx10(w[n]) - mi) << 4, xq = (sx10(w[n] >> 10) - mq) << 4;
        yi = xi - xi1 + yi - (yi >> DCB_SHIFT); xi1 = xi;
        yq = xq - xq1 + yq - (yq >> DCB_SHIFT); xq1 = xq;
    }
    while (n + DSP_N <= count) {
        for (int k = 0; k < DSP_N; k++, n++) {
            const int32_t xi = (sx10(w[n]) - mi) << 4, xq = (sx10(w[n] >> 10) - mq) << 4;
            yi = xi - xi1 + yi - (yi >> DCB_SHIFT); xi1 = xi;
            yq = xq - xq1 + yq - (yq >> DCB_SHIFT); xq1 = xq;
            const int r = s_rev[k];
            s_re[r] = (yi * s_win[k]) >> 15;
            s_im[r] = (yq * s_win[k]) >> 15;
        }
        fft();
        for (int k = 0; k < DSP_N; k++) {
            s_acc[k] += (uint64_t)((int64_t)s_re[k] * s_re[k]) + (uint64_t)((int64_t)s_im[k] * s_im[k]);
        }
        blocks++;
    }
    for (int k = 0; k < DSP_N; k++) {
        out[k] = db10(s_acc[(k + DSP_N / 2) & (DSP_N - 1)] / (uint64_t)blocks);
    }
    return blocks;
}

static int cmp_i16(const void *a, const void *b)
{
    return *(const int16_t *)a - *(const int16_t *)b;
}

int16_t dsp_noise_floor(const int16_t *db)
{
    int16_t *tmp = s_tmp;
    const int lo = DSP_N * 15 / 100, hi = DSP_N * 85 / 100, c = DSP_N / 2;
    int n = 0;
    for (int k = lo; k < hi; k++) {
        if (k >= c - 2 && k <= c + 2) continue;
        tmp[n++] = db[k];
    }
    qsort(tmp, n, sizeof tmp[0], cmp_i16);
    return tmp[n / 2];
}
