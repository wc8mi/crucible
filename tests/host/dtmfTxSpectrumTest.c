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

// In-place radix-2 FFT
static void fft(double *re, double *im, unsigned n)
{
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
		double ang = -2 * M_PI / len;
		for (unsigned i = 0; i < n; i += len) {
			for (unsigned k = 0; k < len / 2; k++) {
				double wr = cos(ang * k), wi = sin(ang * k);
				unsigned u = i + k, v = i + k + len / 2;
				double xr = re[v] * wr - im[v] * wi, xi = re[v] * wi + im[v] * wr;
				re[v] = re[u] - xr; im[v] = im[u] - xi;
				re[u] += xr; im[u] += xi;
			}
		}
	}
}

// The scan band, 300 to 3400 Hz inclusive, as FFT bins: the first bin whose center is at or above 300 Hz and the last
// whose center is at or below 3400 Hz, so no bin outside the band is read and none inside is dropped. Integer
// arithmetic, since 300 x NFFT / RATE is not a whole number
#define NFFT	65536u
#define BAND_LO_HZ	300u
#define BAND_HI_HZ	3400u
static unsigned band_first(void)
{
	return (BAND_LO_HZ * NFFT + RATE - 1u) / RATE;
}

static unsigned band_last(void)
{
	return BAND_HI_HZ * NFFT / RATE;
}

// The strongest bin in the band, other than within 30 Hz of either pair tone (the Hann main lobe is 4 Hz wide), and
// its frequency, from amplitudes by bin
static double scan_amp(const double *amp, double lo, double hi, double *at)
{
	double worst = 0;
	*at = 0;
	for (unsigned k = band_first(); k <= band_last(); k++) {
		double f = (double)k * RATE / NFFT;
		if (fabs(f - lo) < 30 || fabs(f - hi) < 30) {
			continue;
		}
		if (amp[k] > worst) {
			worst = amp[k];
			*at = f;
		}
	}
	return worst;
}

// The strongest line in the band that is not the pair, and where: one FFT of the Hann-windowed block zero-padded to
// NFFT points (0.12 Hz apart), so a line between two bins is read within 0.01 dB. The FFT's amplitude at the line it found is checked against a direct
// Hann DFT there; that validates the selected line, not that no larger one exists. A coarse scan on a 10 Hz grid
// missed lines between grid points by up to 1.5 dB
static double worst_other(double lo, double hi, double *at)
{
	static double re[NFFT], im[NFFT];
	double wsum = 0;
	for (unsigned i = 0; i < NFFT; i++) {
		double w = i < N ? 0.5 - 0.5 * cos(2 * M_PI * i / N) : 0;
		re[i] = w * (i < N ? pcm[i] : 0);
		im[i] = 0;
		wsum += w;
	}
	fft(re, im, NFFT);
	static double amp[NFFT];
	for (unsigned k = 0; k < NFFT; k++) {
		amp[k] = 2 * sqrt(re[k] * re[k] + im[k] * im[k]) / wsum;
	}
	double worst = scan_amp(amp, lo, hi, at);
	CHECK(worst == 0 || fabs(db(level(*at), worst)) < 0.02, "FFT %.3f vs DFT %.3f at %.2f Hz", worst, level(*at), *at);
	return worst;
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
	m.o_pcm = db(worst_other(lo, hi, &m.f_pcm), m.a_hi);

	// through the PWM model
	pwm_prev_q8 = (int32_t)((PWM_TOP + 1u) / 2u) << 8;
	pwm_err_q8 = 0;
	for (unsigned i = 0; i < N; i++) {
		pcm[i] = pwm_sample(src[i]);
	}
	double b_lo = level(lo);
	m.b_hi = level(hi);
	m.twist = db(m.b_hi / b_lo, m.a_hi / m.a_lo);
	m.o_pwm = db(worst_other(lo, hi, &m.f_pwm), m.b_hi);
	*r = m;
	return true;
}

// Two synthetic tones at the pair's levels (697 Hz and 1209 Hz, 1000 and 1400) and one spur at spur_hz, dbc under the
// high tone, measured the way the digits are; the result is the reported level of the strongest other line in dBc
static double spur_dbc(double spur_hz, double dbc)
{
	const double a_hi = 1400, a_sp = a_hi * pow(10, dbc / 20);
	for (unsigned i = 0; i < N; i++) {
		double ph = 2 * M_PI * i / RATE;
		pcm[i] = 1000 * sin(697 * ph) + a_hi * sin(1209 * ph) + a_sp * sin(spur_hz * ph);
	}
	double at;
	return db(worst_other(697, 1209, &at), level(1209));
}

static void synthetic_checks(void)
{
	const double df = (double)RATE / NFFT;
	// the band's edge bins by their centers, found by walking the bins: the first at or above 300 Hz and the last at or
	// below 3400 Hz
	unsigned k0 = 0, k1 = 0;
	while (k0 * df < BAND_LO_HZ) {
		k0++;
	}
	while ((k1 + 1) * df <= BAND_HI_HZ) {
		k1++;
	}
	CHECK(band_first() == k0, "first band bin %u, want %u (%.4f Hz)", band_first(), k0, k0 * df);
	CHECK(band_last() == k1, "last band bin %u, want %u (%.4f Hz)", band_last(), k1, k1 * df);
	// the scan reads the first and last band bins and nothing outside them. A spur on the bin next to an edge leaks into
	// the edge bin (the Hann main lobe), so this is checked on a made-up spectrum, one spike at a time
	static double amp[NFFT];
	const unsigned spikes[] = { k0 - 1, k0, k1, k1 + 1 };
	const bool read_it[] = { false, true, true, false };
	for (unsigned i = 0; i < 4; i++) {
		memset(amp, 0, sizeof amp);
		amp[spikes[i]] = 1;
		double at, w = scan_amp(amp, 697, 1209, &at);
		CHECK(read_it[i] ? (w == 1 && at == spikes[i] * df) : (w == 0), "spike at bin %u (%.3f Hz): read %g at %.3f Hz",
		      spikes[i], spikes[i] * df, w, at);
	}
	// and the pair's own 30 Hz is left out
	memset(amp, 0, sizeof amp);
	amp[(unsigned)(1209 / df)] = 1;
	double at0;
	CHECK(scan_amp(amp, 697, 1209, &at0) == 0, "the high tone's own bin was read");
	// the limit is -40 dBc: an in-band spur at -39.990 dBc is over it, one at -40.010 dBc is under it; 1534.5 Hz is
	// between bins and on no 10 Hz grid line
	double over = spur_dbc(1534.5, -39.990), under = spur_dbc(1534.5, -40.010);
	CHECK(fabs(over + 39.990) < 0.005 && !(over < -40), "spur at -39.990 dBc read %.4f dBc", over);
	CHECK(fabs(under + 40.010) < 0.005 && under < -40, "spur at -40.010 dBc read %.4f dBc", under);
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
	double p1 = 0, worst_tw = 0;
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
		// codec) takes the high tone down against the low one: 0.5 to 1.6 dB, the more the higher the pair. A
		// guard on the model, not a measurement of the codec; the bench decides the real twist
		if (r.twist < worst_tw) {
			worst_tw = r.twist;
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
		printf("  drive %.1f: strongest other line %.0f Hz at %.1f dB\n", drive, at, w);
	}

	printf("PCM: strongest other line over 16 digits %.1f dB under the high tone, at %.1f Hz\n", w1, f1);
	printf("PWM path model: %.1f dB at %.1f Hz, high tone down %.2f dB at most against the low one (simulated; the radio has not\n"
	       "been measured)\n", w2, f2, -worst_tw);
	printf("dtmfTxSpectrumTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
