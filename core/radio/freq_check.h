// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Frequency check (Tools > Frequency check; docs/spec/radio-features.md 6.3): how far a received station's carrier is
// from where this radio is tuned, in ppm of the band, from the modem's receive carrier samples (hal_rx_carrier.h).
// One reading calibrates a band, since a reference error is the same share of every frequency in it.
//
// The estimator is pure: it takes samples and a context (time, frequency, trim, transmitting) and keeps a short
// window. It drops stale, clipped, narrow and transmit-time samples, takes the mean of the samples near the window's
// median, and reports a confidence. freq_check_poll is the one call that reads the board (board.dmr / board.air
// rx_carrier, the radio's view); the UI task calls it on its refresh.
//
// Sign: offset_hz and ppb are the station minus this radio. A station 500 Hz above where the radio listens reads
// +500 Hz, and the trim goes up by that share (freq_check_apply_ppb). TODO(u52 bench): the sign of the slope is
// confirmed by tests/hil/test_freq_check_sweep.py on each radio; until then a board has no calibration.
//
// Threading: one task owns a freq_check_t (the UI task).
#ifndef RADIO_FREQ_CHECK_H
#define RADIO_FREQ_CHECK_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "hal_rx_carrier.h"

#define FREQ_CHECK_WINDOW	16		// samples kept
#define FREQ_CHECK_WINDOW_MS	10000u		// a sample older than this leaves the window
#define FREQ_CHECK_STALE_US	60000u		// a sample read more than this after its burst is stale
#define FREQ_CHECK_STEADY_MIN	4		// steady: at least this many samples ...
#define FREQ_CHECK_STEADY_MS	2000u		// ... within the last 2 s ...
#define FREQ_CHECK_STEADY_PPB	100		// ... each within +-0.1 ppm of the result
#define FREQ_CHECK_STEADY_Q4	(8 * 16)	// uncalibrated: each within +-8 counts of the raw midpoint
#define FREQ_CHECK_CLIP_MARGIN	16		// phase extrema: within this many counts of the limit is clipped
#define FREQ_CHECK_MIN_SPAN_HZ	1500		// calibrated: a span under this is narrow (DMR and P25 outer symbols are
						// +-1.8 to +-1.9 kHz, so a burst spans over 3.6 kHz)
#define FREQ_CHECK_MIN_SPAN_Q4	(64 * 16)	// not calibrated: a span under 64 counts is narrow

// Why freq_check_add dropped a sample (FC_OK: taken)
typedef enum {
	FC_OK,
	FC_DUP,		// the same burst as the last sample taken
	FC_TX,		// the radio was transmitting
	FC_STALE,	// read more than FREQ_CHECK_STALE_US after its burst
	FC_CLIPPED,	// an extreme at the source's limit (rx_carrier_sample_t.limit): the midpoint is not the carrier's
	FC_NARROW,	// a span too small for a DMR or P25 burst: noise or a carrier without modulation
	FC_INVALID,	// low above high, or an unknown source
} freq_check_reject_t;

typedef enum {
	FC_CONF_NONE,		// too few samples to show a value
	FC_CONF_UNSTEADY,	// a value, but the samples disagree or are few
	FC_CONF_STEADY,		// FREQ_CHECK_STEADY_MIN samples in FREQ_CHECK_STEADY_MS, each within the steady band
} freq_check_conf_t;

// What the radio was doing when a sample was read
typedef struct {
	uint32_t now_ms;	// a free-running millisecond clock
	uint32_t hz;		// the receive frequency
	int16_t trim_ppb;	// the Freq trim in force (radio_ref_trim_board): a change restarts the window
	bool tx;		// transmitting (or about to): the sample is dropped
} freq_check_ctx_t;

typedef struct {
	uint32_t hz;		// the receive frequency of the window
	bool vhf;		// its band: the trim it applies to (ref_trim_vhf)
	bool calibrated;	// the board gives a slope for this band and source: offset_hz and ppb are valid
	freq_check_conf_t conf;
	uint8_t count;		// samples in the window ("number of signals" on the screen)
	int32_t mid_q4;		// the raw midpoint in counts x 16, after the robust average ("raw" when not calibrated)
	int32_t span_q4;	// the mean span in counts x 16
	int32_t offset_hz;	// the station minus this radio, Hz at hz
	int32_t ppb;		// the same in parts per billion (ppm x 1000)
} freq_check_result_t;

typedef struct {
	uint32_t t_ms;		// when its burst was received
	int32_t mid_q4;
	int32_t span_q4;
} freq_check_sample_t;

typedef struct {
	freq_check_sample_t s[FREQ_CHECK_WINDOW];
	uint8_t n;		// oldest first
	uint8_t source;		// rx_carrier_source_t of the window
	uint32_t hz;
	int16_t trim_ppb;
	bool have_ctx;
	uint32_t last_burst_ms;
	bool have_last;
	const rx_carrier_cal_t *cal;	// [0] UHF, [1] VHF; NULL: not calibrated
	uint32_t rejects[FC_INVALID + 1];
} freq_check_t;

// Start empty, with the board's calibration (board.rx_carrier_cal; NULL: none)
void freq_check_init(freq_check_t *fc, const rx_carrier_cal_t *cal);
// Empty the window (the screen opens, the channel or trim changes)
void freq_check_reset(freq_check_t *fc);
// Offer one sample. A change of frequency, band, trim or source empties the window first
freq_check_reject_t freq_check_add(freq_check_t *fc, const rx_carrier_sample_t *s, const freq_check_ctx_t *ctx);
// The estimate at now_ms (samples older than FREQ_CHECK_WINDOW_MS leave the window). False when it is empty
bool freq_check_result(freq_check_t *fc, uint32_t now_ms, freq_check_result_t *r);
// The trim Apply sets: the band's current trim plus the measured ppb, clamped and rounded to REF_TRIM_STEP_PPB
int16_t freq_check_apply_ppb(int16_t trim_ppb, int32_t measured_ppb);

#if CONFIG_FREQ_CHECK
// The board offers samples on this radio (board.dmr or board.air has rx_carrier) and has a trim: Tools shows the item
bool freq_check_available(void);
// Read the board's latest sample, if any, and offer it with the radio's state (UI task). True when one was taken
bool freq_check_poll(freq_check_t *fc, uint32_t now_ms);
#else
static inline bool freq_check_available(void) { return false; }
static inline bool freq_check_poll(freq_check_t *fc, uint32_t now_ms) { (void)fc; (void)now_ms; return false; }
#endif

#endif
