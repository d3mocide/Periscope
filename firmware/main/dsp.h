// Fixed-point spectrum for live display (the C5 has no FPU).
// Pipeline per snapshot: sign-extend I/Q (spec section 5), remove the mean,
// one-pole DC blocker (y = x - x' + (1 - 2^-7) y', corner ~25 kHz at 20 MS/s;
// the P1 fix), Hann window, 512-point FFT, average |X|^2 over blocks, dB.
#pragma once

#include <stdbool.h>

#include <stdint.h>
#include "esp_err.h"

#define DSP_N      512
#define DSP_SKIP   1024    // samples dropped while the DC blocker settles

esp_err_t dsp_init(void);
// One DSP_N spectrum buffer on the heap for the main task (scanner, Find,
// boot check take turns; statics must stay below bank 1). NULL before init.
int16_t *dsp_work_db(void);
// Samples needed for `blocks` averaged FFTs.
static inline uint32_t dsp_samples_for(int blocks) { return DSP_SKIP + (uint32_t)blocks * DSP_N; }
// Spectrum in tenths of a dB (arbitrary reference), FFT-shifted: out[0] is
// -fs/2, out[DSP_N/2] is the LO. Returns the number of blocks averaged.
int dsp_spectrum(const uint32_t *words, uint32_t count, int16_t *out_db10);
// The same with a 2^log2n-point FFT (3 <= log2n <= 9): wider bins for less
// work. out[0..N-1], FFT-shifted like dsp_spectrum, noise levels scaled
// so floors match dsp_spectrum's.
int dsp_spectrum_n(const uint32_t *words, uint32_t count, int16_t *out_db10, int log2n);
static inline uint32_t dsp_samples_for_n(int blocks, int log2n) { return DSP_SKIP + ((uint32_t)blocks << log2n); }
// Median of the bins inside the analog passband (central 70 %, DC excluded),
// in tenths of a dB: the in-band noise floor (spec section 13).
int16_t dsp_noise_floor(const int16_t *db10);
// AGC gain index range (spec section 5, bits 20-26; bit 27 masked) over the samples the last
// dsp_spectrum() used.
void dsp_last_gain(uint8_t *mn, uint8_t *mx);

// Bench A/B: use the P2 reference FFT (64-bit products) instead of the fast one.
void dsp_use_reference(bool on);
// Bench: CPU cycles of the last dsp_spectrum(): mean pass, input + window,
// FFT, accumulate, output.
void dsp_last_profile(uint32_t *cyc5);
