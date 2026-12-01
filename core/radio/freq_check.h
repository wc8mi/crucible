// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Frequency check (Tools > Frequency check; docs/spec/radio-features.md 6.3): how far a received station's carrier is
// from where this radio is tuned, in ppm of the band, from the modem's receive carrier samples (hal_rx_carrier.h).
// One reading calibrates a band, since a reference error is the same share of every frequency in it.
//
// The estimator is pure: it takes samples and a context (time, frequency, trim, transmitting) and keeps a short
// window. It drops stale, clipped, narrow and transmit-time samples, takes the mean of the samples near the window's
// median, and reports a confidence. When most recent bursts have an extreme at the source's limit, the clean ones that
// remain are a biased few: the result is out of range instead (which extreme says which way), with a coarse value from
// the free extreme where the board gives a typical span. freq_check_poll is the one call that reads the board (board.dmr / board.air
// rx_carrier, the radio's view); the UI task calls it on its refresh. While the screen is open the board's measuring
// set-up is on (hal_radio_t.rx_measure; freq_check_measure), switched by the radio task (freq_check_measure_poll).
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
#define FREQ_CHECK_RANGE_MIN	4		// out of range: at least this many bursts in the window, over half clipped
#define FREQ_CHECK_HOLDOFF_MS	200u		// bursts this soon after the measuring set-up changed are left out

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

// Where the window's bursts sit against the source's limit
typedef enum {
	FC_RANGE_IN,		// a reading: at most half the bursts clipped
	FC_RANGE_LOW,		// most bursts have the low extreme at the limit: the midpoint sits low (a positive slope:
				// the station below the radio)
	FC_RANGE_HIGH,		// the high extreme: the midpoint sits high
	FC_RANGE_BOTH,		// both extremes: the input is too strong to tell
} freq_check_range_t;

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
	freq_check_range_t range;	// not FC_RANGE_IN: out of range, and the values above don't count
	int8_t side;		// out of range, calibrated: the station -1 below this radio, +1 above; 0 not known
	bool coarse;		// out of range LOW or HIGH, calibrated, with a typical span: coarse_hz and coarse_ppb are valid
	int32_t coarse_hz;	// the free extreme less half the span: good to some 150 Hz (rx_carrier_cal_t.span_q4)
	int32_t coarse_ppb;
} freq_check_result_t;

typedef struct {
	uint32_t t_ms;		// when its burst was received
	int32_t mid_q4;
	int32_t span_q4;
} freq_check_sample_t;

enum { FC_BURST_CLEAN, FC_BURST_LOW, FC_BURST_HIGH, FC_BURST_BOTH };	// FC_BURST_LOW: the low extreme at the limit

// One burst for the range test: clean or which extreme at the limit, and the free extreme (counts x 16)
typedef struct {
	uint32_t t_ms;
	uint8_t kind;		// FC_BURST_*
	int32_t free_q4;
} freq_check_burst_t;

typedef struct {
	freq_check_sample_t s[FREQ_CHECK_WINDOW];
	freq_check_burst_t b[FREQ_CHECK_WINDOW];	// the last bursts, clean and clipped, oldest first
	uint8_t bn;
	uint32_t measure_epoch;	// freq_check_poll: the measuring set-up's change count last seen
	bool have_epoch;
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
// Empty the window (the screen opens, the channel, trim or measuring set-up changes)
void freq_check_reset(freq_check_t *fc);
// Offer one sample. A change of frequency, band, trim or source empties the window first
freq_check_reject_t freq_check_add(freq_check_t *fc, const rx_carrier_sample_t *s, const freq_check_ctx_t *ctx);
// The estimate at now_ms (samples older than FREQ_CHECK_WINDOW_MS leave the window). False when it is empty and not out
// of range
bool freq_check_result(freq_check_t *fc, uint32_t now_ms, freq_check_result_t *r);
// The trim Apply sets: the band's current trim plus the measured ppb, clamped and rounded to REF_TRIM_STEP_PPB
int16_t freq_check_apply_ppb(int16_t trim_ppb, int32_t measured_ppb);

#if CONFIG_FREQ_CHECK
// The board offers samples on this radio (board.dmr or board.air has rx_carrier) and has a trim: Tools shows the item
bool freq_check_available(void);
// Read the board's latest sample, if any, and offer it with the radio's state (UI task). True when one was taken.
// With a measuring set-up, only samples taken under it count, FREQ_CHECK_HOLDOFF_MS after it came on
bool freq_check_poll(freq_check_t *fc, uint32_t now_ms);
// The screen wants the board's measuring set-up (hal_radio_t.rx_measure) or no longer does. Any task
void freq_check_measure(bool on);
// Radio task, each poll: the set-up on while wanted and allowed (a DMR channel received, not transmitting nor a
// hotspot), else off. Switches the board only on a change
void freq_check_measure_poll(bool allowed, uint32_t now_ms);
#else
static inline bool freq_check_available(void) { return false; }
static inline bool freq_check_poll(freq_check_t *fc, uint32_t now_ms) { (void)fc; (void)now_ms; return false; }
static inline void freq_check_measure(bool on) { (void)on; }
static inline void freq_check_measure_poll(bool allowed, uint32_t now_ms) { (void)allowed; (void)now_ms; }
#endif

#endif
