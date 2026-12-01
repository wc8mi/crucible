// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Frequency check: the estimator (freq_check.h). Pure: no board, no RTOS, so the host tests drive it with simulated
// samples. freq_check_poll.c reads the board.
#include "config.h"
#include "radio/freq_check.h"
#include "radio/ref_trim.h"

#if CONFIG_FREQ_CHECK

static const rx_carrier_cal_t *band_cal(const freq_check_t *fc, bool vhf)
{
	if (fc->cal == NULL || fc->cal[vhf ? 1 : 0].mhz_per_count == 0) {
		return NULL;
	}
	return &fc->cal[vhf ? 1 : 0];
}

void freq_check_reset(freq_check_t *fc)
{
	fc->n = 0;
	fc->bn = 0;
	fc->have_ctx = false;
	fc->have_last = false;
}

void freq_check_init(freq_check_t *fc, const rx_carrier_cal_t *cal)
{
	*fc = (freq_check_t){ .cal = cal };
}

// A midpoint in counts x 16 as Hz of carrier offset, rounded
static int32_t q4_to_hz(const rx_carrier_cal_t *c, int32_t q4)
{
	int64_t n = (int64_t)q4 * c->mhz_per_count;
	return (int32_t)((n + (n < 0 ? -8000 : 8000)) / 16000);
}

// Station minus radio in ppb at hz for a midpoint offset in counts x 16: q4 / 16 x mhz_per_count / 1000 x 1e9 / hz
static int32_t q4_to_ppb(const rx_carrier_cal_t *c, int32_t q4, uint32_t hz)
{
	int64_t n = (int64_t)q4 * c->mhz_per_count * 62500;
	int64_t den = (int64_t)hz;
	return hz == 0 ? 0 : (int32_t)((n + (n < 0 ? -den / 2 : den / 2)) / den);
}

// Which extreme of a clipped sample is at the limit (check said FC_CLIPPED, so one is)
static uint8_t clip_kind(const rx_carrier_sample_t *s)
{
	int32_t lim = s->limit > 0 ? s->limit : 8192;
	bool lo = s->low <= -lim + FREQ_CHECK_CLIP_MARGIN, hi = s->high >= lim - 1 - FREQ_CHECK_CLIP_MARGIN;
	return lo && hi ? FC_BURST_BOTH : lo ? FC_BURST_LOW : FC_BURST_HIGH;
}

static void burst_add(freq_check_t *fc, uint32_t t_ms, uint8_t kind, int32_t free_q4)
{
	if (fc->bn == FREQ_CHECK_WINDOW) {
		for (uint8_t i = 1; i < FREQ_CHECK_WINDOW; i++) {
			fc->b[i - 1] = fc->b[i];
		}
		fc->bn--;
	}
	fc->b[fc->bn++] = (freq_check_burst_t){ .t_ms = t_ms, .kind = kind, .free_q4 = free_q4 };
}

static freq_check_reject_t check(const freq_check_t *fc, const rx_carrier_sample_t *s, const freq_check_ctx_t *ctx)
{
	if (ctx->tx) {
		return FC_TX;
	}
	if (s->high <= s->low || (s->source != RX_CARRIER_PHASE_EXTREMA && s->source != RX_CARRIER_SYNC_LEVELS_Q4)) {
		return FC_INVALID;
	}
	if (s->age_us > FREQ_CHECK_STALE_US) {
		return FC_STALE;
	}
	// An extreme at the source's limit (the 14-bit full scale, or where the board's input saturates) is where the
	// reading stopped, not the signal's peak: the midpoint then moves by half the offset or not at all
	if (s->source == RX_CARRIER_PHASE_EXTREMA) {
		int32_t lim = s->limit > 0 ? s->limit : 8192;
		if (s->low <= -lim + FREQ_CHECK_CLIP_MARGIN || s->high >= lim - 1 - FREQ_CHECK_CLIP_MARGIN) {
			return FC_CLIPPED;
		}
	}
	int32_t span_q4 = s->source == RX_CARRIER_PHASE_EXTREMA ? ((int32_t)s->high - s->low) * 16
								  : (int32_t)s->high - s->low;
	const rx_carrier_cal_t *c = band_cal(fc, ref_trim_vhf(ctx->hz));
	if (c != NULL) {
		int32_t hz = q4_to_hz(c, span_q4);
		if ((hz < 0 ? -hz : hz) < FREQ_CHECK_MIN_SPAN_HZ) {
			return FC_NARROW;
		}
	} else if (span_q4 < FREQ_CHECK_MIN_SPAN_Q4) {
		return FC_NARROW;
	}
	return FC_OK;
}

freq_check_reject_t freq_check_add(freq_check_t *fc, const rx_carrier_sample_t *s, const freq_check_ctx_t *ctx)
{
	if (!fc->have_ctx || fc->hz != ctx->hz || fc->trim_ppb != ctx->trim_ppb ||
	    (fc->n > 0 && fc->source != (uint8_t)s->source)) {
		freq_check_reset(fc);
		fc->have_ctx = true;
		fc->hz = ctx->hz;
		fc->trim_ppb = ctx->trim_ppb;
	}
	freq_check_reject_t r = check(fc, s, ctx);
	if (r == FC_OK || r == FC_CLIPPED) {
		// The board keeps the last burst's reading until the next one: the same burst polled twice is one sample
		uint32_t burst_ms = ctx->now_ms - s->age_us / 1000u;
		if (fc->have_last) {
			int32_t d = (int32_t)(burst_ms - fc->last_burst_ms);
			if (d >= -5 && d <= 5) {
				r = FC_DUP;
			}
		}
		if (r == FC_CLIPPED) {
			fc->have_last = true;
			fc->last_burst_ms = burst_ms;
			uint8_t kind = clip_kind(s);
			burst_add(fc, burst_ms, kind, kind == FC_BURST_LOW ? (int32_t)s->high * 16 : (int32_t)s->low * 16);
		}
		if (r == FC_OK) {
			fc->have_last = true;
			fc->last_burst_ms = burst_ms;
			burst_add(fc, burst_ms, FC_BURST_CLEAN, 0);
			if (fc->n == FREQ_CHECK_WINDOW) {
				for (uint8_t i = 1; i < FREQ_CHECK_WINDOW; i++) {
					fc->s[i - 1] = fc->s[i];
				}
				fc->n--;
			}
			fc->source = (uint8_t)s->source;
			fc->s[fc->n++] = (freq_check_sample_t){
				.t_ms = burst_ms,
				.mid_q4 = s->source == RX_CARRIER_PHASE_EXTREMA ? ((int32_t)s->low + s->high) * 8
										 : ((int32_t)s->low + s->high) / 2,
				.span_q4 = s->source == RX_CARRIER_PHASE_EXTREMA ? ((int32_t)s->high - s->low) * 16
										  : (int32_t)s->high - s->low,
			};
			return FC_OK;
		}
	}
	fc->rejects[r]++;
	return r;
}

static void sort(int32_t *v, uint8_t n)
{
	for (uint8_t i = 1; i < n; i++) {
		int32_t x = v[i];
		uint8_t j = i;
		while (j > 0 && v[j - 1] > x) {
			v[j] = v[j - 1];
			j--;
		}
		v[j] = x;
	}
}

static int32_t median(int32_t *v, uint8_t n)
{
	sort(v, n);
	return n % 2 ? v[n / 2] : (int32_t)(((int64_t)v[n / 2 - 1] + v[n / 2]) / 2);
}

bool freq_check_result(freq_check_t *fc, uint32_t now_ms, freq_check_result_t *r)
{
	// Samples older than the window leave it (oldest first)
	uint8_t drop = 0;
	while (drop < fc->n && now_ms - fc->s[drop].t_ms > FREQ_CHECK_WINDOW_MS) {
		drop++;
	}
	if (drop > 0) {
		for (uint8_t i = drop; i < fc->n; i++) {
			fc->s[i - drop] = fc->s[i];
		}
		fc->n -= drop;
	}
	drop = 0;
	while (drop < fc->bn && now_ms - fc->b[drop].t_ms > FREQ_CHECK_WINDOW_MS) {
		drop++;
	}
	if (drop > 0) {
		for (uint8_t i = drop; i < fc->bn; i++) {
			fc->b[i - drop] = fc->b[i];
		}
		fc->bn -= drop;
	}

	// Out of range: over half the recent bursts clipped. The clean ones left are those whose swing happened to be
	// small on the clipped side, a biased few (6a: 48 counts off where 4 of 30 were clean), so they make no reading
	uint8_t kinds[FC_BURST_BOTH + 1] = { 0 };
	for (uint8_t i = 0; i < fc->bn; i++) {
		kinds[fc->b[i].kind]++;
	}
	uint8_t clipped = (uint8_t)(kinds[FC_BURST_LOW] + kinds[FC_BURST_HIGH] + kinds[FC_BURST_BOTH]);
	freq_check_range_t range = FC_RANGE_IN;
	if (fc->bn >= FREQ_CHECK_RANGE_MIN && clipped * 2 > fc->bn) {
		range = kinds[FC_BURST_BOTH] * 2 >= clipped ? FC_RANGE_BOTH :
			kinds[FC_BURST_LOW] >= kinds[FC_BURST_HIGH] ? FC_RANGE_LOW : FC_RANGE_HIGH;
	}
	bool vhf = ref_trim_vhf(fc->hz);
	const rx_carrier_cal_t *c = band_cal(fc, vhf);
	if (range != FC_RANGE_IN) {
		*r = (freq_check_result_t){ .hz = fc->hz, .vhf = vhf, .calibrated = c != NULL, .count = fc->n,
					    .conf = FC_CONF_NONE, .range = range };
		if (c != NULL && range != FC_RANGE_BOTH) {
			// The midpoint low with a positive slope is a carrier low: the station below
			r->side = (int8_t)((range == FC_RANGE_LOW) == (c->mhz_per_count > 0) ? -1 : 1);
		}
		// Coarse: the free extreme's median, less half a typical span, where the board gives one
		uint8_t want = range == FC_RANGE_LOW ? FC_BURST_LOW : FC_BURST_HIGH, k = 0;
		int32_t v[FREQ_CHECK_WINDOW];
		for (uint8_t i = 0; i < fc->bn; i++) {
			if (range != FC_RANGE_BOTH && fc->b[i].kind == want) {
				v[k++] = fc->b[i].free_q4;
			}
		}
		if (c != NULL && c->span_q4 > 0 && k >= FREQ_CHECK_STEADY_MIN) {
			int32_t f = median(v, k);
			int32_t mid = range == FC_RANGE_LOW ? f - c->span_q4 / 2 : f + c->span_q4 / 2;
			r->coarse = true;
			r->coarse_hz = q4_to_hz(c, mid - c->zero_q4);
			r->coarse_ppb = q4_to_ppb(c, mid - c->zero_q4, fc->hz);
		}
		return true;
	}
	if (fc->n == 0) {
		return false;
	}

	// Robust average: the median, then the mean of the samples within 3 scaled MADs of it (at least 2 counts), so
	// one burst caught in a fade or a retune can't pull the value
	int32_t v[FREQ_CHECK_WINDOW];
	for (uint8_t i = 0; i < fc->n; i++) {
		v[i] = fc->s[i].mid_q4;
	}
	int32_t med = median(v, fc->n);
	for (uint8_t i = 0; i < fc->n; i++) {
		int32_t d = fc->s[i].mid_q4 - med;
		v[i] = d < 0 ? -d : d;
	}
	int32_t mad = median(v, fc->n);
	int32_t lim = mad * 3 * 3 / 2;	// 3 x 1.4826 x MAD, rounded down to 4.5 x MAD
	if (lim < 2 * 16) {
		lim = 2 * 16;
	}
	int64_t sum = 0, span = 0;
	uint8_t kept = 0;
	for (uint8_t i = 0; i < fc->n; i++) {
		int32_t d = fc->s[i].mid_q4 - med;
		if ((d < 0 ? -d : d) <= lim) {
			sum += fc->s[i].mid_q4;
			span += fc->s[i].span_q4;
			kept++;
		}
	}
	int32_t mid = (int32_t)((sum + (sum < 0 ? -(kept / 2) : kept / 2)) / kept);

	*r = (freq_check_result_t){
		.hz = fc->hz, .vhf = vhf, .calibrated = c != NULL, .count = fc->n,
		.mid_q4 = mid, .span_q4 = (int32_t)(span / kept),
	};
	// The steady band in counts x 16: +-0.1 ppm of the frequency through the slope, or a raw band without one
	int32_t band = FREQ_CHECK_STEADY_Q4;
	if (c != NULL) {
		r->offset_hz = q4_to_hz(c, mid - c->zero_q4);
		r->ppb = q4_to_ppb(c, mid - c->zero_q4, fc->hz);
		int64_t mpc = c->mhz_per_count < 0 ? -(int64_t)c->mhz_per_count : c->mhz_per_count;
		band = (int32_t)((int64_t)fc->hz * FREQ_CHECK_STEADY_PPB * 16 / 1000000 / mpc);
	}
	uint8_t recent = 0;
	bool within = true;
	for (uint8_t i = 0; i < fc->n; i++) {
		if (now_ms - fc->s[i].t_ms <= FREQ_CHECK_STEADY_MS) {
			recent++;
			int32_t d = fc->s[i].mid_q4 - mid;
			within = within && (d < 0 ? -d : d) <= band;
		}
	}
	if (fc->n < 2) {
		r->conf = FC_CONF_NONE;
	} else if (recent >= FREQ_CHECK_STEADY_MIN && within) {
		r->conf = FC_CONF_STEADY;
	} else {
		r->conf = FC_CONF_UNSTEADY;
	}
	return true;
}

int16_t freq_check_apply_ppb(int16_t trim_ppb, int32_t measured_ppb)
{
	// The station is measured_ppb above where the radio listens: a reference that runs low by that share. Raising the
	// trim by it moves receive and transmit onto the station (ref_trim.h: the trim adds to the reference's error).
	// TODO(u52 bench): the sign rests on the slope's, which the bench sweep confirms per radio
	return ref_trim_clamp((int32_t)trim_ppb + measured_ppb);
}

#endif
