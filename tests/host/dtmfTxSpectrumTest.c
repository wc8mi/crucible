// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Taken from RadioFoundry's tests/host/dtmfSynthTest.c (c803dcdad, #1872, MIT): the Hann-windowed level(), db() and the
// per-digit loop. The PWM-path model, the limiter model and the peak search are Crucible's (GPL-3.0-or-later).
// DTMF transmit quality on the UV380 family (u257, RadioFoundry #1872): the spectrum a software pair would put into
// the HR_C6000's microphone input, measured the way the radio would send it.
//
// SIMULATED, not hardware. Three stages, each printed with its worst line against the stronger tone:
//   1. the pair as 16-bit PCM (dtmf_synth_t, drivers/audio/tone_synth/tone_synth.h), all 16 digits;
//   2. the same PCM through a model of the PWM path (boards/uv380_family/audio_uvf.c pwm_fill: duty interpolated over
//      nine 72 kHz periods, rounding error carried) and the codec's 8 kHz average of those periods;
//   3. a model of a summing limiter on two equal tones, the shape of the fault RadioFoundry #1705 reports for the
//      AT1846S two-tone generator (about -11 dB third-order products on the SDR bench). The model's drive is not
//      calibrated to the chip; only the bench number is evidence about the chip.
// The checks assert stages 1 and 2. Stage 3 is informational. What the radio really transmits is for the SDR bench
// (docs/crucible/dtmf-tx-quality.md has the steps).
#include <math.h>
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

// The strongest line from 300 to 3400 Hz that is not the pair, and where: one FFT of the Hann-windowed block zero-padded
// to 65536 points (0.12 Hz apart), so a line between two bins is read within 0.01 dB. A coarse scan on a 10 Hz grid
// missed such lines by up to 1.5 dB. The pair's own main lobe (4 Hz) is skipped with 30 Hz either side
#define NFFT	65536u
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
	double worst = 0;
	*at = 0;
	for (unsigned k = (unsigned)(300.0 * NFFT / RATE); k < (unsigned)(3400.0 * NFFT / RATE); k++) {
		double f = (double)k * RATE / NFFT;
		if (fabs(f - lo) < 30 || fabs(f - hi) < 30) {
			continue;
		}
		double a = 2 * sqrt(re[k] * re[k] + im[k] * im[k]) / wsum;
		if (a > worst) {
			worst = a;
			*at = f;
		}
	}
	// the FFT agrees with the direct Hann DFT at the line it found
	CHECK(fabs(db(level(*at), worst)) < 0.02, "FFT %.3f vs DFT %.3f at %.2f Hz", worst, level(*at), *at);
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

int main(void)
{
	const char *digits = "123A456B789C*0#D";
	dtmf_synth_t t = { .amp_low = DTMF_SYNTH_PEAK_LOW, .amp_high = DTMF_SYNTH_PEAK_HIGH };
	double w1 = -999, w2 = -999, f1 = 0, f2 = 0;	// worst line over every digit, stage 1 and 2
	double p1 = 0, worst_tw = 0;

	for (const char *d = digits; *d; d++) {
		uint16_t lo, hi;
		CHECK(dtmf_pair(*d, &lo, &hi), "digit %c has no pair", *d);
		dtmf_synth_set(&t, lo, hi, RATE);
		static int16_t src[N];
		int32_t peak = 0;
		for (unsigned i = 0; i < N; i++) {
			src[i] = dtmf_synth_next(&t);
			pcm[i] = src[i];
			peak = src[i] > peak ? src[i] : -src[i] > peak ? -src[i] : peak;
		}
		if (peak > p1) {
			p1 = peak;
		}
		double a_lo = level(lo), a_hi = level(hi), at;
		CHECK(fabs(db(a_lo, t.amp_low)) < 0.3 && fabs(db(a_hi, t.amp_high)) < 0.3, "digit %c: levels", *d);
		double o = db(worst_other(lo, hi, &at), a_hi);
		CHECK(o < -40, "PCM digit %c: %.0f Hz at %.1f dB", *d, at, o);
		if (o > w1) {
			w1 = o;
			f1 = at;
		}

		// through the PWM model
		pwm_prev_q8 = (int32_t)((PWM_TOP + 1u) / 2u) << 8;
		pwm_err_q8 = 0;
		for (unsigned i = 0; i < N; i++) {
			pcm[i] = pwm_sample(src[i]);
		}
		double b_lo = level(lo), b_hi = level(hi);
		// The path's own roll-off (linear interpolation over the nine periods, then their average) takes the high
		// tone down against the low one: 0.5 to 1.6 dB in this model, the more the higher the pair. The pair's
		// 2.4 dB pre-emphasis tilt (DTMF_SYNTH_PEAK_*) was set on a bench without that, so the bench decides it
		double tw = db(b_hi / b_lo, a_hi / a_lo);
		if (tw < worst_tw) {
			worst_tw = tw;
		}
		CHECK(tw < 0 && tw > -2.0, "PWM digit %c: twist moved %.2f dB", *d, tw);
		o = db(worst_other(lo, hi, &at), b_hi);
		CHECK(o < -40, "PWM digit %c: %.0f Hz at %.1f dB", *d, at, o);
		if (o > w2) {
			w2 = o;
			f2 = at;
		}
	}
	CHECK(t.amp_low + t.amp_high <= 32767 && p1 <= t.amp_low + t.amp_high, "peak %.0f", p1);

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
