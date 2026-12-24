// Dump-engine capture (docs/c5-capture-mechanism.md). Receive-only.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define CAP_HALF_WORDS   16384          // one 64 KiB write window
#define CAP_MAX_SAMPLES  16380          // spec section 2: keep 4 guard words

typedef struct {
    uint32_t mhz, divider, count;
    uint32_t owner_before, owner_during, owner_after;
    uint32_t ctrl_before, ctrl_after;
    uint32_t mode_before, mode_after;
    uint32_t lane_before, lane_after;
    uint32_t call_us;                   // trigger to done (or timeout)
    uint32_t pos_max;                   // highest live write position seen while polling
    uint32_t done_bits;                 // ctrl bit 18 (done) when the poll ended
    uint32_t clken, a0800;              // read back after arming
    // sentinel scan of each 64 KiB half of bank 1
    uint32_t changed[2], first[2], last[2];
    int half;                           // half that holds the capture (-1: none)
    uint64_t power;                     // sum of I^2 + Q^2 over the changed words
} cap_info_t;

// Wi-Fi start in mode NULL (no interface, nothing to send), PS off,
// promiscuous on with an empty filter. Runs the PHY boot calibration (D-3).
esp_err_t capture_radio_init(void);
// Tune the LO (spec section 7). mode 0 only for now (see WORKLOG).
esp_err_t capture_tune(uint32_t mhz);
uint32_t capture_tuned_mhz(void);
// The post-tune receive-on sequence alone (spec section 7, after tuning).
void capture_rx_on(void);
// One snapshot by the direct sequence (spec section 3.1), into the upper
// half of bank 1. half_out receives the whole 64 KiB half that holds the
// capture (CAP_HALF_WORDS words).
esp_err_t capture_snapshot(uint32_t divider, uint32_t count, uint32_t *half_out, cap_info_t *info);
// Read a 32-bit peripheral register (0x60000000-0x600FFFFF only).
typedef struct {
    uint32_t mhz;
    uint8_t band;
    uint32_t gain_reg_before, flags_before, flags_cal, flags_after, call_us;
    uint32_t rxdc_calls;
    uint32_t wrap_n, wrap_args[8];      // chan_ana calls redirected during the measurement
} cap_dccal_t;

// Per-frequency DC calibration, spec section 10 steps 0-7, at the tuned
// frequency, ending with a full retune. Calibration emissions are accepted
// (D-6); the TX loopback step is skipped by flag as the spec says.
esp_err_t capture_dc_cal(cap_dccal_t *out);
// Our calibration is for the tuned LO and the PHY hasn't re-measured since.
bool capture_dc_cal_fresh(void);
uint32_t capture_rxdc_calls(void);
// Bench knob: how long the trigger bit stays high (us, max 1000).
void capture_set_trigger_hold(uint32_t us);
// Fast path for live display: no 128 KiB sentinel fill and no copy. *data
// points at the samples in bank 1 (upper half). Hold capture_lock() across
// the call and while reading *data, so nothing re-arms the dump meanwhile.
esp_err_t capture_snapshot_fast(uint32_t divider, uint32_t count, const uint32_t **data, cap_info_t *info);
// One owner of the radio and the dump at a time (host console vs on-screen
// scanner). Recursive; every public capture_* call takes it itself.
void capture_lock(void);
void capture_unlock(void);
esp_err_t capture_read_reg(uint32_t addr, uint32_t *val);
