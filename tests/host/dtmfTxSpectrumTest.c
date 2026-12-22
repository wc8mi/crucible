// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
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

// The strongest line from 300 to 3400 Hz that is not the pair, in dB under the stronger tone, and where
static double worst_other(double lo, double hi, double *at)
{
	double worst = 0;
	*at = 0;
	for (double f = 300; f < 3400; f += 10) {
		if (fabs(f - lo) < 30 || fabs(f - hi) < 30) {
			continue;
		}
		double a = level(f);
		if (a > worst) {
			worst = a;
			*at = f;
		}
	}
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
	double w1 = -999, w2 = -999;	// worst line over every digit, stage 1 and 2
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
		w1 = o > w1 ? o : w1;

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
		w2 = o > w2 ? o : w2;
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

	printf("PCM: strongest other line over 16 digits %.1f dB under the high tone\n", w1);
	printf("PWM path model: %.1f dB, high tone down %.2f dB at most against the low one (simulated; the radio has not\n"
	       "been measured)\n", w2, -worst_tw);
	printf("dtmfTxSpectrumTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
