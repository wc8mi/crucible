// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Taken from RadioFoundry's tests/host/dtmfSynthTest.c (c803dcdad, #1872, MIT, Spencer Fowler N4NQV): the Hann-windowed
// level(), db() and the per-digit loop. The pwm_sample() arithmetic is RadioFoundry's pwm_fill() from
// boards/uv380_family/audio_uvf.c (MIT, Spencer Fowler N4NQV, first in boards/dm1701/audio_dm1701.c, ca83f3843): the
// duty interpolated over nine periods and the carried rounding error, kept as written. New here (Crucible,
// GPL-3.0-or-later): the model of the codec as the mean of those nine periods, the FFT peak search and its band
// checks, the limiter model and the failure handling.
// DTMF transmit quality on the UV380 family (u257, RadioFoundry #1872): the spectrum a software pair would put into
// the HR_C6000's microphone input, measured the way the radio would send it.
//
// SIMULATED, not hardware. Three stages, each printed with its worst line against the stronger tone:
//   1. the pair as 16-bit PCM (dtmf_synth_t, drivers/audio/tone_synth/tone_synth.h), all 16 digits;
//   2. the same PCM through a model of the PWM path (boards/uv380_family/audio_uvf.c pwm_fill: duty interpolated over
//      nine 72 kHz periods, rounding error carried; RadioFoundry's code) and an assumed codec that takes each 8 kHz
//      sample as the mean of those nine periods (Crucible's model; the codec's real filter is not known);
//   3. a model of a summing limiter on two equal tones, the shape of the fault RadioFoundry #1705 reports for the
//      AT1846S two-tone generator (about -11 dB third-order products on the SDR bench). The model's drive is not
//      calibrated to the chip; only the bench number is evidence about the chip.
// The checks assert stages 1 and 2. Stage 3 is informational. What the radio really transmits is for the SDR bench
// (docs/crucible/dtmf-tx-quality.md has the steps).
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hal_dtmf.h"
#include "audio/tone_synth/tone_synth.h"

#define RATE	8000u
#define N	4000u		// 0.5 s: 2 Hz bins

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static double pcm[N];

// Amplitude of the tone at hz (a Hann-windowed DFT bin, scaled to the sine's peak)
static double level(double hz)
{
	double re = 0, im = 0, wsum = 0;
	for (unsigned i = 0; i < N; i++) {
		double w = 0.5 - 0.5 * cos(2 * M_PI * i / N);
		re += w * pcm[i] * cos(2 * M_PI * hz * i / RATE);
		im -= w * pcm[i] * sin(2 * M_PI * hz * i / RATE);
		wsum += w;
	}
	return 2 * sqrt(re * re + im * im) / wsum;
}

static double db(double a, double ref)
{
	return 20 * log10(a / ref + 1e-12);
}

// In-place radix-2 FFT of n points, n a power of two up to NFINE; the twiddles are made once for NFINE
#define NFINE	(1u << 20)
#define FINE_TOL_DB	0.0001
static void fft(double *re, double *im, unsigned n)
{
	static double twr[NFINE / 2], twi[NFINE / 2];
	static bool have;
	if (!have) {
		for (unsigned k = 0; k < NFINE / 2; k++) {
			twr[k] = cos(-2 * M_PI * k / NFINE);
			twi[k] = sin(-2 * M_PI * k / NFINE);
		}
		have = true;
	}
	for (unsigned i = 1, j = 0; i < n; i++) {
		unsigned bit = n >> 1;
		for (; j & bit; bit >>= 1) {
			j ^= bit;
		}
		j ^= bit;
		if (i < j) {
			double t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for (unsigned len = 2; len <= n; len <<= 1) {
		unsigned stride = NFINE / len;
		for (unsigned i = 0; i < n; i += len) {
			for (unsigned k = 0; k < len / 2; k++) {
				double wr = twr[k * stride], wi = twi[k * stride];
				unsigned u = i + k, v = i + k + len / 2;
				double xr = re[v] * wr - im[v] * wi, xi = re[v] * wi + im[v] * wr;
				re[v] = re[u] - xr; im[v] = im[u] - xi;
				re[u] += xr; im[u] += xi;
			}
		}
	}
}

// --- The measurement: the strongest line in the band that is not the pair ---
//
// The band is 300 to 3400 Hz, both ends included. Bins within 30 Hz of either pair tone are excluded, and the exclusion
// is open: a line exactly 30 Hz away still counts. The eligible set is therefore a few closed intervals. The Hann
// window's spectrum is smooth (its main lobe is 8 Hz wide, first nulls at +-4 Hz), so the largest amplitude in an interval
// is at an end of it or at a peak inside it, anywhere between FFT bins. The search finds all of those:
//   1. the exact amplitude at each end of each interval (a direct DFT, not a bin);
//   2. every local maximum of the FFT's amplitude (NFFT points, 0.12 Hz apart) whose neighborhood of one bin either
//      side meets an interval, refined on the exact DFT inside that neighborhood and the interval. Only maxima within 3 dB
//      of the strongest candidate are refined (the FFT grid is 1/33 of the main lobe's half width, so a refined peak is
//      at most a fraction of a dB above its bin; the fine-grid check below tests this on every digit).
#define NFFT		65536u
#define BAND_LO_HZ	300.0
#define BAND_HI_HZ	3400.0
#define EXCL_HZ		30.0
#define REFINE_DB	3.0

typedef struct { double a, b; } span_t;

// The closed intervals of [BAND_LO_HZ, BAND_HI_HZ] outside the open exclusions (lo - 30, lo + 30) and (hi - 30, hi + 30).
// Returns how many (at most 3); a one-point interval is possible
static unsigned eligible(double lo, double hi, span_t out[3])
{
	double s[2] = { lo - EXCL_HZ, hi - EXCL_HZ }, e[2] = { lo + EXCL_HZ, hi + EXCL_HZ };
	if (s[0] > s[1]) {
		double t = s[0]; s[0] = s[1]; s[1] = t;
		t = e[0]; e[0] = e[1]; e[1] = t;
	}
	unsigned nx = 2;
	if (s[1] < e[0]) {		// the open exclusions overlap: one exclusion (a shared end point is eligible)
		e[0] = e[1] > e[0] ? e[1] : e[0];
		nx = 1;
	}
	unsigned n = 0;
	double cursor = BAND_LO_HZ;
	for (unsigned i = 0; i < nx; i++) {
		if (cursor > BAND_HI_HZ) {
			return n;
		}
		if (s[i] >= cursor) {
			out[n].a = cursor;
			out[n].b = s[i] < BAND_HI_HZ ? s[i] : BAND_HI_HZ;
			n++;
		}
		cursor = e[i] > cursor ? e[i] : cursor;
	}
	if (cursor <= BAND_HI_HZ) {
		out[n].a = cursor;
		out[n].b = BAND_HI_HZ;
		n++;
	}
	return n;
}

static double wx[N];		// the Hann-windowed block, set by worst_other

// Exact amplitude at hz of the block in wx (the same quantity as level(), from the precomputed window)
static double exact(double hz, double wsum)
{
	double re = 0, im = 0, step = 2 * M_PI * hz / RATE;
	for (unsigned i = 0; i < N; i++) {
		re += wx[i] * cos(step * i);
		im -= wx[i] * sin(step * i);
	}
	return 2 * sqrt(re * re + im * im) / wsum;
}

// The largest exact amplitude on [a, b], where it is unimodal (a window of 0.25 Hz or less): golden-section search
static double peak_in(double a, double b, double wsum, double *at)
{
	const double g = 0.6180339887498949;
	double x1 = b - g * (b - a), x2 = a + g * (b - a), f1 = exact(x1, wsum), f2 = exact(x2, wsum);
	for (int i = 0; i < 40 && b - a > 1e-7; i++) {
		if (f1 < f2) {
			a = x1; x1 = x2; f1 = f2; x2 = a + g * (b - a); f2 = exact(x2, wsum);
		} else {
			b = x2; x2 = x1; f2 = f1; x1 = b - g * (b - a); f1 = exact(x1, wsum);
		}
	}
	double fa = exact(a, wsum), fb = exact(b, wsum), best = f1 > f2 ? f1 : f2, x = f1 > f2 ? x1 : x2;
	if (fa > best) { best = fa; x = a; }
	if (fb > best) { best = fb; x = b; }
	*at = x;
	return best;
}

static double amp_grid[NFFT];

static double worst_in(const double *sig, double lo, double hi, double *at)
{
	static double re[NFFT], im[NFFT];
	const double df = (double)RATE / NFFT;
	double wsum = 0;
	for (unsigned i = 0; i < NFFT; i++) {
		double w = i < N ? 0.5 - 0.5 * cos(2 * M_PI * i / N) : 0;
		if (i < N) {
			wx[i] = w * sig[i];
		}
		re[i] = i < N ? wx[i] : 0;
		im[i] = 0;
		wsum += w;
	}
	fft(re, im, NFFT);
	for (unsigned k = 0; k < NFFT; k++) {
		amp_grid[k] = 2 * sqrt(re[k] * re[k] + im[k] * im[k]) / wsum;
	}
	span_t sp[3];
	unsigned ns = eligible(lo, hi, sp);
	double best = 0;
	*at = 0;
	// 1. the exact ends of each interval
	for (unsigned j = 0; j < ns; j++) {
		for (unsigned e = 0; e < 2; e++) {
			double f = e ? sp[j].b : sp[j].a, v = exact(f, wsum);
			if (v > best) {
				best = v;
				*at = f;
			}
		}
	}
	// 2. interior maxima: list the local maxima of the grid that meet an interval, keep the strong ones
	double gmax = best;
	unsigned cand[4096], nc = 0;
	for (unsigned k = 1; k + 1 < NFFT / 2; k++) {
		if (!(amp_grid[k] > amp_grid[k - 1] && amp_grid[k] >= amp_grid[k + 1])) {
			continue;
		}
		double f0 = (k - 1) * df, f1 = (k + 1) * df;
		bool meets = false;
		for (unsigned j = 0; j < ns; j++) {
			meets |= f1 >= sp[j].a && f0 <= sp[j].b;
		}
		if (!meets) {
			continue;
		}
		gmax = amp_grid[k] > gmax ? amp_grid[k] : gmax;
		if (nc < 4096) {
			cand[nc++] = k;
		}
	}
	const double floor_amp = gmax * pow(10, -REFINE_DB / 20);
	for (unsigned c = 0; c < nc; c++) {
		if (amp_grid[cand[c]] < floor_amp) {
			continue;
		}
		for (unsigned j = 0; j < ns; j++) {
			double a = (cand[c] - 1) * df > sp[j].a ? (cand[c] - 1) * df : sp[j].a;
			double b = (cand[c] + 1) * df < sp[j].b ? (cand[c] + 1) * df : sp[j].b;
			if (a > b) {
				continue;
			}
			double x, v = peak_in(a, b, wsum, &x);
			if (v > best) {
				best = v;
				*at = x;
			}
		}
	}
	// an interval too short to hold a grid neighborhood: search it whole
	for (unsigned j = 0; j < ns; j++) {
		if (sp[j].b - sp[j].a < 2 * df && sp[j].b > sp[j].a) {
			double x, v = peak_in(sp[j].a, sp[j].b, wsum, &x);
			if (v > best) {
				best = v;
				*at = x;
			}
		}
	}
	return best;
}

static double worst_other(double lo, double hi, double *at)
{
	return worst_in(pcm, lo, hi, at);
}

// pwm_fill's arithmetic (audio_uvf.c), one sample at a time, then the codec's average of the nine periods. Keep the
// constants in step with that file; the test cannot include it (timer and DMA registers)
#define PWM_TOP		999u
#define PWM_OVERSAMPLE	9u
#define PWM_AMP_STEPS	50
static int32_t pwm_prev_q8, pwm_err_q8;

static double pwm_sample(int16_t s)
{
	const int32_t mid_q8 = (int32_t)((PWM_TOP + 1u) / 2u) << 8;
	int32_t next_q8 = mid_q8 + (((int32_t)s * PWM_AMP_STEPS) >> 7);
	int32_t step_q8 = (next_q8 - pwm_prev_q8) / (int32_t)PWM_OVERSAMPLE;
	int32_t v_q8 = pwm_prev_q8;
	double sum = 0;
	for (uint32_t k = 0; k < PWM_OVERSAMPLE; k++) {
		v_q8 += step_q8;
		int32_t want = v_q8 + pwm_err_q8;
		int32_t duty = (want + 128) >> 8;
		pwm_err_q8 = want - (duty << 8);
		duty = duty < 0 ? 0 : duty > (int32_t)PWM_TOP ? (int32_t)PWM_TOP : duty;
		sum += duty;
	}
	pwm_prev_q8 = next_q8;
	// the average of the periods, back in PCM units (the duty's middle is 500, 50 steps are 32767 counts)
	return (sum / PWM_OVERSAMPLE - (PWM_TOP + 1u) / 2u) * 32767.0 / PWM_AMP_STEPS;
}

// The same measurement on a 2^20-point FFT (0.0076 Hz apart), taking the largest bin in the eligible intervals: an
// independent check of worst_in(): no refinement, and a different transform. The grid can miss two things, and the
// check covers each its own way. An interval is closed, so the largest value may be at an end that falls between two
// grid points, on a slope (a spur centered outside the interval); level(), the direct DFT, adds the exact amplitude at each
// end. An interior peak half a grid step (0.0038 Hz) off the grid reads low by the Hann scalloping at that offset,
// scallop_db() below, which the test measures; FINE_TOL_DB is a multiple of it
static double fine_worst(const double *sig, double lo, double hi)
{
	static double re[NFINE], im[NFINE];
	double wsum = 0;
	for (unsigned i = 0; i < NFINE; i++) {
		double w = i < N ? 0.5 - 0.5 * cos(2 * M_PI * i / N) : 0;
		re[i] = i < N ? w * sig[i] : 0;
		im[i] = 0;
		wsum += w;
	}
	fft(re, im, NFINE);
	span_t sp[3];
	unsigned ns = eligible(lo, hi, sp);
	double best = 0, dff = (double)RATE / NFINE;
	for (unsigned j = 0; j < ns; j++) {
		for (unsigned k = (unsigned)ceil(sp[j].a / dff); k * dff <= sp[j].b; k++) {
			double a = 2 * sqrt(re[k] * re[k] + im[k] * im[k]) / wsum;
			best = a > best ? a : best;
		}
		double ea = level(sp[j].a), eb = level(sp[j].b);
		best = ea > best ? ea : best;
		best = eb > best ? eb : best;
	}
	return best;
}

// The measurement against the fine grid; the difference in dB, reported amplitude over fine amplitude
static double fine_diff_db(const double *sig, double lo, double hi, double reported)
{
	return db(reported, fine_worst(sig, lo, hi));
}

static double scallop_db;
static double worst_fine_diff;	// the largest |difference| seen between the measurement and the fine grid, dB

// One digit through stages 1 and 2. false, with *r untouched, when the digit has no pair: no frequency is then used
typedef struct {
	uint16_t lo, hi;
	double a_lo, a_hi, o_pcm, f_pcm, o_pwm, f_pwm, twist, b_hi;
	int32_t peak;
} digit_t;

static int16_t src[N];

static bool measure_digit(char d, dtmf_synth_t *t, digit_t *r)
{
	uint16_t lo = 0, hi = 0;
	if (!dtmf_pair(d, &lo, &hi)) {
		return false;
	}
	digit_t m = { .lo = lo, .hi = hi };
	dtmf_synth_set(t, lo, hi, RATE);
	for (unsigned i = 0; i < N; i++) {
		src[i] = dtmf_synth_next(t);
		pcm[i] = src[i];
		int32_t a = src[i] < 0 ? -src[i] : src[i];
		m.peak = a > m.peak ? a : m.peak;
	}
	m.a_lo = level(lo);
	m.a_hi = level(hi);
	double w_pcm = worst_other(lo, hi, &m.f_pcm);
	m.o_pcm = db(w_pcm, m.a_hi);
	double fd = fine_diff_db(pcm, lo, hi, w_pcm);
	worst_fine_diff = fabs(fd) > worst_fine_diff ? fabs(fd) : worst_fine_diff;
	CHECK(fabs(fd) < FINE_TOL_DB, "digit %c, PCM: the search differs from the fine grid by %.6f dB", d, fd);

	// through the PWM model
	pwm_prev_q8 = (int32_t)((PWM_TOP + 1u) / 2u) << 8;
	pwm_err_q8 = 0;
	for (unsigned i = 0; i < N; i++) {
		pcm[i] = pwm_sample(src[i]);
	}
	double b_lo = level(lo);
	m.b_hi = level(hi);
	m.twist = db(m.b_hi / b_lo, m.a_hi / m.a_lo);
	double w_pwm = worst_other(lo, hi, &m.f_pwm);
	m.o_pwm = db(w_pwm, m.b_hi);
	fd = fine_diff_db(pcm, lo, hi, w_pwm);
	worst_fine_diff = fabs(fd) > worst_fine_diff ? fabs(fd) : worst_fine_diff;
	CHECK(fabs(fd) < FINE_TOL_DB, "digit %c, PWM: the search differs from the fine grid by %.6f dB", d, fd);
	*r = m;
	return true;
}

// One spur case. The signal is 697 Hz (1000) and 1209 Hz (1400) with a spur dbc under the 1209 Hz tone. The expected
// reading is built from the direct DFT, level(), which shares no code with the search: the exact amplitude at each end
// of each eligible interval, and the peak of level() within 0.3 Hz of the spur, kept inside each interval (golden-section
// on level(); the tones' own leakage, 0.1 % of the spur or so, moves the peak a little from the spur's frequency, and
// that is why the spur's own amplitude is not the reference). It returns the reading's error against that, in dB
static double worst_spur_err;	// the largest |reading - expected| over the cases that count, dB
static bool check_fine;		// also compare the reading with the 2^20-point grid

static double level_peak(double a, double b)
{
	const double g = 0.6180339887498949;
	double x1 = b - g * (b - a), x2 = a + g * (b - a), f1 = level(x1), f2 = level(x2);
	for (int i = 0; i < 40 && b - a > 1e-7; i++) {
		if (f1 < f2) {
			a = x1; x1 = x2; f1 = f2; x2 = a + g * (b - a); f2 = level(x2);
		} else {
			b = x2; x2 = x1; f2 = f1; x1 = b - g * (b - a); f1 = level(x1);
		}
	}
	return f1 > f2 ? f1 : f2;
}

#define A_LO	1000.0
#define A_HI	1400.0
static void build_spur(double spur_hz, double a_sp)
{
	for (unsigned i = 0; i < N; i++) {
		double ph = 2 * M_PI * i / RATE;
		pcm[i] = A_LO * sin(697 * ph) + A_HI * sin(1209 * ph) + a_sp * sin(spur_hz * ph);
	}
}

static double spur_amp_case(double spur_hz, double a_sp, double *reading_dbc, double *expected_dbc)
{
	build_spur(spur_hz, a_sp);
	double at, ref = level(1209), got = worst_other(697, 1209, &at);
	span_t sp[3];
	unsigned ns = eligible(697, 1209, sp);
	double want = 0;
	for (unsigned j = 0; j < ns; j++) {
		double ea = level(sp[j].a), eb = level(sp[j].b);
		want = ea > want ? ea : want;
		want = eb > want ? eb : want;
		double a = spur_hz - 0.3 > sp[j].a ? spur_hz - 0.3 : sp[j].a;
		double b = spur_hz + 0.3 < sp[j].b ? spur_hz + 0.3 : sp[j].b;
		if (a <= b) {
			double v = level_peak(a, b);
			want = v > want ? v : want;
		}
	}
	*reading_dbc = db(got, ref);
	*expected_dbc = db(want, ref);
	if (check_fine) {
		double fd = fine_diff_db(pcm, 697, 1209, got);
		worst_fine_diff = fabs(fd) > worst_fine_diff ? fabs(fd) : worst_fine_diff;
		CHECK(fabs(fd) < FINE_TOL_DB, "spur at %.4f Hz, read %.3f dBc: the search differs from the fine grid by %.6f dB", spur_hz, db(got, ref), fd);
	}
	return fabs(*reading_dbc - *expected_dbc);
}

static double spur_case(double spur_hz, double dbc, double *reading_dbc, double *expected_dbc)
{
	return spur_amp_case(spur_hz, A_HI * pow(10, dbc / 20), reading_dbc, expected_dbc);
}

#define SPUR_TOL_DB	0.0005		// the reading's allowed error against the exact amplitudes: 1/20 of the 0.010 dB test margin

static void spur_sweep(const char *what, double f)
{
	static const double side[2] = { -39.990, -40.010 };
	for (unsigned s = 0; s < 2; s++) {
		double got, want, err = spur_case(f, side[s], &got, &want);
		if (want > -60) {
			// the spur (or an end of an interval it leaks into) is the strongest line: the reading must match the exact
			// amplitude, and so must the side of -40 dBc it falls on
			worst_spur_err = err > worst_spur_err ? err : worst_spur_err;
			CHECK(err < SPUR_TOL_DB && (got < -40) == (want < -40),
			      "%s: spur at %.4f Hz, %.3f dBc: read %.5f dBc, exact %.5f dBc (error %.5f dB)", what, f, side[s], got,
			      want, err);
		} else {
			// the spur is out of reach (inside an exclusion, away from its edge): the strongest line is a sidelobe of
			// the tones far under -40 dBc, and the reading must not be below the exact ends
			CHECK(got >= want - SPUR_TOL_DB && got < -50, "%s: spur at %.4f Hz: read %.5f dBc, exact ends %.5f dBc", what, f,
			      got, want);
		}
	}
}

// A spur centered outside an interval, at a distance d from its end, with its amplitude set so that the exact level at the
// end, level(end), is dbc under the high tone (bisection on the spur's amplitude, which the level follows monotonically
// here, up to the Hann main lobe's first null, 4 Hz from the center, where the lobe is too small to reach -40 dBc). Only the slope of the spur's lobe is in the interval, so the largest value is at the end itself, between two
// points of any grid. The reading must match the exact amplitudes within SPUR_TOL_DB, fall on the same side of -40 dBc,
// and (on the fine grid, with its exact ends) agree within FINE_TOL_DB
static unsigned edge_cases;
static double worst_edge_cal;	// the largest |calibrated level - target|, dB

static void edge_spur(const char *what, double end, double center, double dbc, bool fine)
{
	double lo = 0, hi = 30 * A_HI;
	for (int i = 0; i < 60; i++) {
		double mid = 0.5 * (lo + hi);
		build_spur(center, mid);
		if (db(level(end), level(1209)) < dbc) {
			lo = mid;
		} else {
			hi = mid;
		}
	}
	double got, want, err = spur_amp_case(center, 0.5 * (lo + hi), &got, &want);
	check_fine = fine;
	if (fine) {
		double fd = fine_diff_db(pcm, 697, 1209, pow(10, got / 20) * level(1209));
		worst_fine_diff = fabs(fd) > worst_fine_diff ? fabs(fd) : worst_fine_diff;
		CHECK(fabs(fd) < FINE_TOL_DB, "%s: center %.4f Hz, end %.4f Hz, %.3f dBc: the search differs from the fine grid by %.6f dB",
		      what, center, end, dbc, fd);
	}
	check_fine = false;
	double cal = fabs(want - dbc);
	worst_edge_cal = cal > worst_edge_cal ? cal : worst_edge_cal;
	worst_spur_err = err > worst_spur_err ? err : worst_spur_err;
	edge_cases++;
	CHECK(cal < 1e-6 && err < SPUR_TOL_DB && (got < -40) == (dbc < -40),
	      "%s: center %.4f Hz, end %.4f Hz: target %.3f dBc, exact %.5f, read %.5f (error %.5f dB)", what, center, end, dbc, want,
	      got, err);
}

static void synthetic_checks(void)
{
	// the eligible intervals, by hand, for the pair and for the awkward ones: a swapped pair, a pair that covers a band
	// edge, overlapping and touching exclusions
	static const struct { double lo, hi; unsigned n; span_t sp[3]; } cases[] = {
		{ 697, 1209, 3, { { 300, 667 }, { 727, 1179 }, { 1239, 3400 } } },
		{ 1209, 697, 3, { { 300, 667 }, { 727, 1179 }, { 1239, 3400 } } },
		{ 300, 1209, 2, { { 330, 1179 }, { 1239, 3400 } } },
		{ 697, 3400, 2, { { 300, 667 }, { 727, 3370 } } },
		{ 700, 720, 2, { { 300, 670 }, { 750, 3400 } } },
		{ 700, 760, 3, { { 300, 670 }, { 730, 730 }, { 790, 3400 } } },
	};
	for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; c++) {
		span_t sp[3];
		unsigned n = eligible(cases[c].lo, cases[c].hi, sp);
		bool ok = n == cases[c].n;
		for (unsigned j = 0; ok && j < n; j++) {
			ok = sp[j].a == cases[c].sp[j].a && sp[j].b == cases[c].sp[j].b;
		}
		CHECK(ok, "eligible(%g, %g): %u spans, first [%g, %g]", cases[c].lo, cases[c].hi, n, sp[0].a, sp[0].b);
	}

	// a spur class swept across the eligible set, each at -39.990 dBc (over the -40 limit) and -40.010 dBc (under it)
	// 1. on the band ends and at offsets that are not bins (the bin step is 0.1221 Hz), inside and outside
	static const double off[] = { 0, 0.0001, 0.0137, 0.0611, 0.1221, 0.1832, 0.5, 1, 2.3, 4, 6, 9.7 };
	for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
		spur_sweep("band start, in", BAND_LO_HZ + off[i]);
		spur_sweep("band start, out", BAND_LO_HZ - off[i]);
		spur_sweep("band end, in", BAND_HI_HZ - off[i]);
		spur_sweep("band end, out", BAND_HI_HZ + off[i]);
	}
	// 2. on the exclusion boundaries (the 30 Hz limit is open: the boundary line counts) and either side of them
	static const double bnd[] = { 697 - 30, 697 + 30, 1209 - 30, 1209 + 30 };
	for (unsigned i = 0; i < 4; i++) {
		for (unsigned j = 0; j < sizeof off / sizeof off[0]; j++) {
			spur_sweep("exclusion edge, outside", bnd[i] + ((i & 1) ? off[j] : -off[j]));
			spur_sweep("exclusion edge, inside", bnd[i] - ((i & 1) ? off[j] : -off[j]));
		}
	}
	// 3. the interior, at both bin centers and half-bin offsets
	unsigned interior = 0;
	for (unsigned i = 0; i < 60; i++) {
		double f = 330.3 + i * 51.2137 + (i & 1 ? 0.0611 : 0.0);
		if (fabs(f - 697) > 40 && fabs(f - 1209) > 40) {
			spur_sweep("interior", f);
			interior++;
		}
	}
	CHECK(interior == 58, "%u interior frequencies swept, 58 expected", interior);
	printf("interior frequencies swept: %u of 60 (2 fall within 40 Hz of a tone)\n", interior);
	// 4. a spur centered outside each end of each interval, calibrated to -39.990 and -40.010 dBc at that end
	{
		static const double dist[] = { 0.0137, 0.0611, 0.5, 1, 2, 3 };
		span_t sp[3];
		unsigned ns = eligible(697, 1209, sp);
		for (unsigned j = 0; j < ns; j++) {
			for (unsigned k = 0; k < sizeof dist / sizeof dist[0]; k++) {
				bool fine = k == 0 || k == 3 || k == 5;
				for (unsigned s = 0; s < 2; s++) {
					double dbc = s ? -40.010 : -39.990;
					edge_spur("interval start, center outside", sp[j].a, sp[j].a - dist[k], dbc, fine);
					edge_spur("interval end, center outside", sp[j].b, sp[j].b + dist[k], dbc, fine);
				}
			}
		}
		printf("spur centered outside an interval end: %u cases, calibration within %.1e dB\n", edge_cases, worst_edge_cal);
	}
	// the same on the 2^20-point grid for the exact ends and a half-bin interior line, which cost a fine FFT each
	check_fine = true;
	spur_sweep("fine, band end", BAND_HI_HZ);
	spur_sweep("fine, band start", BAND_LO_HZ);
	spur_sweep("fine, exclusion edge", 727);
	spur_sweep("fine, interior half bin", 2000.0611);
	check_fine = false;
	// the fine grid's scalloping: a line half a grid step (0.0038 Hz) from the nearest bin, against the line on a bin. The
	// check's tolerance is a multiple of this, and the multiple is checked, not assumed
	{
		const double step = (double)RATE / NFINE;
		for (unsigned i = 0; i < N; i++) {
			pcm[i] = sin(2 * M_PI * 2001.2345 * i / RATE);
		}
		double on = level(2001.2345), half = level(2001.2345 + step / 2);
		scallop_db = fabs(db(half, on));
		printf("fine grid scalloping at half a step (%.4f Hz): %.2e dB; FINE_TOL_DB %.4f is %.0f times that\n", step / 2, scallop_db,
		       FINE_TOL_DB, FINE_TOL_DB / scallop_db);
		CHECK(scallop_db * 4 < FINE_TOL_DB, "scalloping %.2e dB is not far under FINE_TOL_DB", scallop_db);
	}
	// the numeric limit actually reached
	printf("spur sweep: largest error %.2e dB against exact amplitudes (limit %.4f dB)\n", worst_spur_err, SPUR_TOL_DB);

	// a digit with no pair is refused and leaves its result alone, so no frequency is used from it
	dtmf_synth_t t = { .amp_low = DTMF_SYNTH_PEAK_LOW, .amp_high = DTMF_SYNTH_PEAK_HIGH };
	digit_t r;
	memset(&r, 0xA5, sizeof r);
	digit_t before = r;
	const char bad[] = { 'X', 'e', ' ', '\0' };
	for (unsigned i = 0; i < sizeof bad; i++) {
		CHECK(!measure_digit(bad[i], &t, &r), "digit 0x%02x was accepted", (unsigned)bad[i]);
	}
	CHECK(memcmp(&r, &before, sizeof r) == 0, "a refused digit changed its result");
}

int main(void)
{
	const char *digits = "123A456B789C*0#D";
	dtmf_synth_t t = { .amp_low = DTMF_SYNTH_PEAK_LOW, .amp_high = DTMF_SYNTH_PEAK_HIGH };
	double w1 = -999, w2 = -999, f1 = 0, f2 = 0;	// worst line over every digit, stage 1 and 2
	double p1 = 0, worst_tw = 0, least_tw = -999;
	unsigned measured = 0;

	for (const char *d = digits; *d; d++) {
		digit_t r;
		if (!measure_digit(*d, &t, &r)) {
			CHECK(0, "digit %c has no pair", *d);
			continue;	// no result: nothing below may use its frequencies
		}
		measured++;
		p1 = r.peak > p1 ? r.peak : p1;
		CHECK(fabs(db(r.a_lo, t.amp_low)) < 0.3 && fabs(db(r.a_hi, t.amp_high)) < 0.3, "digit %c: levels", *d);
		CHECK(r.o_pcm < -40, "PCM digit %c: %.1f Hz at %.3f dB", *d, r.f_pcm, r.o_pcm);
		if (r.o_pcm > w1) {
			w1 = r.o_pcm;
			f1 = r.f_pcm;
		}
		// The model's roll-off (linear interpolation over the nine periods, then their mean, an assumption about the
		// codec) takes the high tone down against the low one: the more the higher the pair. A
		// guard on the model, not a measurement of the codec; the bench decides the real twist
		if (r.twist < worst_tw) {
			worst_tw = r.twist;
		}
		if (r.twist > least_tw) {
			least_tw = r.twist;
		}
		CHECK(r.twist < 0 && r.twist > -2.0, "PWM digit %c: twist moved %.2f dB", *d, r.twist);
		CHECK(r.o_pwm < -40, "PWM digit %c: %.1f Hz at %.3f dB", *d, r.f_pwm, r.o_pwm);
		if (r.o_pwm > w2) {
			w2 = r.o_pwm;
			f2 = r.f_pwm;
		}
	}
	CHECK(measured == 16, "%u of 16 digits measured", measured);
	CHECK(t.amp_low + t.amp_high <= 32767 && p1 <= t.amp_low + t.amp_high, "peak %.0f", p1);

	synthetic_checks();

	// stage 3, informational: two equal tones through a soft limiter at several drives; digit 1 (697 + 1209 Hz)
	printf("limiter model (not the chip): drive = peak of the sum over the knee\n");
	for (double drive = 1.0; drive <= 4.01; drive *= 2.0) {
		for (unsigned i = 0; i < N; i++) {
			double ph = 2 * M_PI * i / RATE;
			double x = 0.5 * (sin(697 * ph) + sin(1209 * ph)) * drive;
			pcm[i] = tanh(x);
		}
		double at, a = level(1209);
		double w = db(worst_other(697, 1209, &at), a);
		// the third-order products of the two tones (2 x 697 + 1209, 2 x 1209 + 697, 2 x 1209 - 697), each read at its
		// exact frequency, and the strongest line the search finds
		double p2603 = db(level(2603), a), p3115 = db(level(3115), a), p1721 = db(level(1721), a);
		printf("  drive %.1f: strongest other line %.0f Hz at %.5f dB; 2603 Hz %.5f, 3115 Hz %.5f, 1721 Hz %.5f dB\n", drive, at,
		       w, p2603, p3115, p1721);
		double top = p2603 > p3115 ? p2603 : p3115;
		top = p1721 > top ? p1721 : top;
		double bot = p2603 < p3115 ? p2603 : p3115;
		bot = p1721 < bot ? p1721 : bot;
		// two equal tones: the products 2603, 3115 and 1721 Hz (and 185 Hz, under the band) tie by symmetry, so the
		// strongest line is whichever the search meets first, not a property of the limiter
		CHECK(top - bot < 0.001, "drive %.1f: the products differ by %.5f dB", drive, top - bot);
		CHECK(w >= top - 0.05 && w < top + 0.05, "drive %.1f: strongest line %.2f dB, products %.2f dB", drive, w, top);
	}

	printf("PCM: strongest other line over 16 digits %.1f dB under the high tone, at %.1f Hz\n", w1, f1);
	printf("PWM path model: %.1f dB at %.1f Hz, high tone down %.3f to %.3f dB against the low one (simulated; the radio has not\n"
	       "been measured)\n", w2, f2, -least_tw, -worst_tw);
	printf("search against the 2^20-point grid: largest difference %.6f dB\n", worst_fine_diff);
	printf("dtmfTxSpectrumTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
