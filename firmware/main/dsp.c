#include "dsp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "esp_memory_utils.h"

#define LOG2N 9
#define DCB_SHIFT 7

// All buffers on the heap: statics must stay below bank 1 (11 KB headroom).
static int16_t *s_cos, *s_sin, *s_win, *s_tmp;
static uint8_t *s_log2frac;         // log2(1 + m/256) * 256
static uint16_t *s_rev;
static int32_t *s_re, *s_im;
static uint64_t *s_acc;
static int16_t *s_work;              // shared spectrum output (dsp_work_db)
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
    if (s_re) return ESP_OK;   // already set up (boot self-test, then the scanner)
    s_re = alloc(DSP_N * 4); s_im = alloc(DSP_N * 4); s_acc = alloc(DSP_N * 8);
    s_cos = alloc(DSP_N); s_sin = alloc(DSP_N); s_win = alloc(DSP_N * 2);
    s_rev = alloc(DSP_N * 2); s_tmp = alloc(DSP_N * 2); s_log2frac = alloc(256); s_work = alloc(DSP_N * 2);
    if (!s_re || !s_im || !s_acc || !s_cos || !s_sin || !s_win || !s_rev || !s_tmp || !s_log2frac || !s_work) {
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
    ESP_LOGI("dsp", "buffers: re %s, im %s, acc %s, twiddles %s, window %s (internal free %u, largest %u)",
             esp_ptr_external_ram(s_re) ? "PSRAM" : "internal", esp_ptr_external_ram(s_im) ? "PSRAM" : "internal",
             esp_ptr_external_ram(s_acc) ? "PSRAM" : "internal", esp_ptr_external_ram(s_cos) ? "PSRAM" : "internal",
             esp_ptr_external_ram(s_win) ? "PSRAM" : "internal",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    return ESP_OK;
}

int16_t *dsp_work_db(void)
{
    return s_work;
}

static inline int32_t sx10(uint32_t v)
{
    v &= 0x3ff;
    return (v & 0x200) ? (int32_t)v - 1024 : (int32_t)v;
}

// Reference FFT (P2): in-place radix-2 DIT on s_re/s_im, 64-bit products.
static void fft64(void)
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

// Fast FFT: the same radix-2 DIT with 32-bit products. The first `shifts`
// stages halve their outputs (rounded), so for an input whose components are
// below 2^b the result stays below 2^(b + 9.5 - shifts) in magnitude; the
// caller picks shifts so that is at most 2^15.5. Then every product
// (|value| * 2^15) and every butterfly sum fits in int32.
static IRAM_ATTR void fft32(int n, int shifts)
{
    // Stages 0 and 1 together: twiddles are 1 and -j, so no multiplies.
    {
        const int sh0 = shifts > 0 ? 1 : 0, sh1 = shifts > 1 ? 1 : 0;
        for (int i = 0; i < n; i += 4) {
            int32_t *re = s_re + i, *im = s_im + i;
            // stage 0: (0,1) and (2,3)
            const int32_t a0r = (re[0] + re[1] + sh0) >> sh0, a0i = (im[0] + im[1] + sh0) >> sh0;
            const int32_t b0r = (re[0] - re[1] + sh0) >> sh0, b0i = (im[0] - im[1] + sh0) >> sh0;
            const int32_t a1r = (re[2] + re[3] + sh0) >> sh0, a1i = (im[2] + im[3] + sh0) >> sh0;
            const int32_t b1r = (re[2] - re[3] + sh0) >> sh0, b1i = (im[2] - im[3] + sh0) >> sh0;
            // stage 1: (0,2) with w = 1, (1,3) with w = -j: t = (b1i, -b1r)
            re[0] = (a0r + a1r + sh1) >> sh1; im[0] = (a0i + a1i + sh1) >> sh1;
            re[2] = (a0r - a1r + sh1) >> sh1; im[2] = (a0i - a1i + sh1) >> sh1;
            re[1] = (b0r + b1i + sh1) >> sh1; im[1] = (b0i - b1r + sh1) >> sh1;
            re[3] = (b0r - b1i + sh1) >> sh1; im[3] = (b0i + b1r + sh1) >> sh1;
        }
    }
    int stage = 2;
    // twiddle tables are for DSP_N points: a len-point stage steps DSP_N/len
    for (int len = 8, step = DSP_N / 8; len <= n; len <<= 1, step >>= 1, stage++) {
        const int half = len >> 1;
        const int sh = stage < shifts ? 1 : 0;
        const int32_t rnd = sh;   // +1 then >> 1 rounds half up
        for (int i = 0; i < n; i += len) {
            for (int j = 0; j < half; j++) {
                const int32_t c = s_cos[j * step], s = s_sin[j * step];
                const int a = i + j, b = a + half;
                const int32_t br = s_re[b], bi = s_im[b];
                const int32_t tr = (br * c + bi * s) >> 15;
                const int32_t ti = (bi * c - br * s) >> 15;
                const int32_t ar = s_re[a], ai = s_im[a];
                s_re[b] = (ar - tr + rnd) >> sh;
                s_im[b] = (ai - ti + rnd) >> sh;
                s_re[a] = (ar + tr + rnd) >> sh;
                s_im[a] = (ai + ti + rnd) >> sh;
            }
        }
    }
}

static bool s_use_ref;
static uint32_t s_prof[5];   // cycles: mean pass, input+window, fft, accumulate, output

void dsp_last_profile(uint32_t *cyc5)
{
    for (int i = 0; i < 5; i++) cyc5[i] = s_prof[i];
}

void dsp_use_reference(bool on)
{
    s_use_ref = on;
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
    return dsp_spectrum_n(w, count, out, LOG2N);
}

IRAM_ATTR int dsp_spectrum_n(const uint32_t *w, uint32_t count, int16_t *out, int log2n)
{
    if (log2n < 3 || log2n > LOG2N) return 0;
    const int N = 1 << log2n, wstep = DSP_N >> log2n, rsh = LOG2N - log2n;
    const bool ref = s_use_ref && log2n == LOG2N;
    if (count < DSP_SKIP + (uint32_t)N) return 0;
    uint32_t c0 = esp_cpu_get_cycle_count(), c1;
    for (int i = 0; i < 5; i++) s_prof[i] = 0;
    uint32_t gmin = 0x7f, gmax = 0;
    c1 = esp_cpu_get_cycle_count(); s_prof[0] += c1 - c0; c0 = c1;
    // No separate mean pass: the blocker starts from the first sample (no
    // step), and DSP_SKIP samples (8 time constants) let it settle.
    const int32_t mi = sx10(w[0]), mq = sx10(w[0] >> 10);
    // DC blocker in Q4 so the slow pole keeps its precision.
    int32_t xi1 = 0, xq1 = 0, yi = 0, yq = 0;
    memset(s_acc, 0, N * sizeof s_acc[0]);
    int blocks = 0;
    uint32_t n = 0;
    for (; n < DSP_SKIP; n++) {
        const int32_t xi = (sx10(w[n]) - mi) << 4, xq = (sx10(w[n] >> 10) - mq) << 4;
        yi = xi - xi1 + yi - (yi >> DCB_SHIFT); xi1 = xi;
        yq = xq - xq1 + yq - (yq >> DCB_SHIFT); xq1 = xq;
    }
    while (n + N <= count) {
        uint32_t peak = 0;
        for (int k = 0; k < N; k++, n++) {
            const int32_t xi = (sx10(w[n]) - mi) << 4, xq = (sx10(w[n] >> 10) - mq) << 4;
            yi = xi - xi1 + yi - (yi >> DCB_SHIFT); xi1 = xi;
            yq = xq - xq1 + yq - (yq >> DCB_SHIFT); xq1 = xq;
            // spec section 5: gain index in bits 20-27. Bit 27 reads as a flag
            // on the bench (rare values 171-209 whose low 7 bits match the
            // neighbours), so the index is taken as 7 bits.
            const uint32_t g = (w[n] >> 20) & 0x7f;
            if (g < gmin) gmin = g;
            if (g > gmax) gmax = g;
            // the DSP_N tables serve smaller N: Hann(N)[k] = Hann(DSP_N)[k * DSP_N / N],
            // and the N-point bit reversal of k < N is the DSP_N one shifted down
            const int r = s_rev[k] >> rsh;
            const int32_t wk = s_win[k * wstep];
            const int32_t vr = (yi * wk) >> 15, vi = (yq * wk) >> 15;
            s_re[r] = vr;
            s_im[r] = vi;
            peak |= (uint32_t)(vr < 0 ? -vr : vr) | (uint32_t)(vi < 0 ? -vi : vi);
        }
        c1 = esp_cpu_get_cycle_count(); s_prof[1] += c1 - c0; c0 = c1;
        if (ref) {
            fft64();
            for (int k = 0; k < DSP_N; k++) {
                s_acc[k] += (uint64_t)((int64_t)s_re[k] * s_re[k]) + (uint64_t)((int64_t)s_im[k] * s_im[k]);
            }
        } else {
            // components < 2^bits; growth over log2n stages is at most 2^(log2n + 0.5)
            const int bits = peak ? 32 - __builtin_clz(peak) : 0;
            int shifts = bits + log2n - 15;
            if (shifts < 0) shifts = 0;
            if (shifts > log2n) {
                // more than the stages can absorb (not reachable with 10-bit
                // samples, kept for safety): pre-scale the input
                const int pre = shifts - log2n;
                for (int k = 0; k < N; k++) { s_re[k] >>= pre; s_im[k] >>= pre; }
                shifts = log2n;
            }
            const int up = 2 * (bits + log2n - 15 > 0 ? bits + log2n - 15 : 0);   // power scale back
            fft32(N, shifts);
            c1 = esp_cpu_get_cycle_count(); s_prof[2] += c1 - c0; c0 = c1;
            for (int k = 0; k < N; k++) {
                const uint32_t ar = (uint32_t)(s_re[k] < 0 ? -s_re[k] : s_re[k]);
                const uint32_t ai = (uint32_t)(s_im[k] < 0 ? -s_im[k] : s_im[k]);
                const uint64_t p = (uint64_t)(ar * ar) + (ai * ai);   // each < 2^31.0, unsigned
                s_acc[k] += p << up;
            }
        }
        blocks++;
        c1 = esp_cpu_get_cycle_count(); s_prof[3] += c1 - c0; c0 = c1;
    }
    s_gmin = (uint8_t)gmin;
    s_gmax = (uint8_t)gmax;
    // dB of the mean = dB of the sum - dB of the block count (no 64-bit divide)
    const int16_t dbn = db10((uint64_t)blocks);
    // Unnormalised FFT: white noise gives N * sigma^2 per bin. Scale a smaller
    // N up by DSP_N / N so its noise floor reads where dsp_spectrum's does.
    const int16_t dbw = db10((uint64_t)wstep);
    for (int k = 0; k < N; k++) {
        out[k] = (int16_t)(db10(s_acc[(k + N / 2) & (N - 1)]) - dbn + dbw);
    }
    c1 = esp_cpu_get_cycle_count(); s_prof[4] += c1 - c0;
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
