// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Codec 2 3200 (M17 voice, codec2-fixed-point) against the reference coder, mutara-codecs' float Codec 2
// (docs/crucible/codec2-reference-match.md). The test voice set's frames from the reference encoder decode here at
// the reference decoder's level; our encoder writes the reference's frames for most of the speech, and its frames
// decode at the level of the reference pair. The reference data is in codec2_ref.h.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <codec2/codec2_fxp.h>

#include "codec2_ref.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define SAMPLES		160u		// one 20 ms frame at 8 kHz
#define LOUD_RMS	2000.0		// frames at least this loud in the reference decode are compared one by one

static c2fxp_encoder_t enc;
static c2fxp_decoder_t dec;

static int16_t *load_pcm(const char *path, size_t *frames)
{
	FILE *f = fopen(path, "rb");
	int16_t *p = NULL;
	long n;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	p = malloc((size_t)n);
	if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
		free(p);
		p = NULL;
	}
	fclose(f);
	*frames = (size_t)n / (SAMPLES * 2u);
	return p;
}

static double rms(const int16_t *s)
{
	double e = 0;

	for (unsigned i = 0; i < SAMPLES; i++)
		e += (double)s[i] * s[i];
	return sqrt(e / SAMPLES);
}

static double db(double ratio) { return 10.0 * log10(ratio); }

// The level of our decoder against the reference decoder's on the same frames: the whole set's energy within 0.3 dB,
// the loud frames within 0.3 dB on average and 1.5 dB at worst (measured 0.0, 0.0 and 0.2 dB)
static void check_decode(const char *name, const uint8_t (*bits)[8], const uint16_t *ref_rms, size_t n)
{
	int16_t pcm[SAMPLES];
	double ours = 0, ref = 0, loud_sum = 0, worst = 0;
	unsigned loud = 0;

	c2fxp_decoder_init(&dec);
	for (size_t i = 0; i < n; i++) {
		c2fxp_decode(&dec, pcm, bits[i]);
		double r = rms(pcm);

		ours += r * r;
		ref += (double)ref_rms[i] * ref_rms[i];
		if (ref_rms[i] >= LOUD_RMS) {
			double d = 2.0 * db(r / ref_rms[i]);

			loud_sum += d;
			loud++;
			if (fabs(d) > fabs(worst))
				worst = d;
		}
	}
	double all = db(ours / ref), mean = loud ? loud_sum / loud : 0;

	printf("%s: reference frames decode at %+.2f dB; %u loud frames %+.2f dB, worst %+.2f dB\n", name, all, loud, mean,
	       worst);
	CHECK(fabs(all) < 0.3, "%s: the reference frames' level here against the reference decoder: %+.2f dB", name, all);
	CHECK(loud > 20 && fabs(mean) < 0.3, "%s: loud frames on average: %+.2f dB over %u", name, mean, loud);
	CHECK(fabs(worst) < 1.5, "%s: the loudest frame furthest from the reference: %+.2f dB", name, worst);
}

// Our encoder against the reference encoder: at least 70% of the frames byte for byte (measured 76% and 82%; the
// rest differ by a step of an energy or LSP index, where the integer analysis breaks a near-tie the other way), and
// our frames through our decoder at the reference pair's level within 0.5 dB
static void check_encode(const char *name, const char *path, const uint8_t (*bits)[8], const uint16_t *ref_rms,
			 size_t n)
{
	size_t frames;
	int16_t *pcm = load_pcm(path, &frames);
	uint8_t out[8];
	int16_t back[SAMPLES];
	unsigned same = 0;
	double ours = 0, ref = 0;

	CHECK(pcm != NULL && frames == n, "%s: %s holds %zu frames, the reference %zu", name, path, pcm ? frames : 0, n);
	if (!pcm || frames != n) {
		free(pcm);
		return;
	}
	c2fxp_encoder_init(&enc);
	c2fxp_decoder_init(&dec);
	for (size_t i = 0; i < n; i++) {
		c2fxp_encode(&enc, out, pcm + i * SAMPLES);
		if (!memcmp(out, bits[i], sizeof out))
			same++;
		c2fxp_decode(&dec, back, out);
		double r = rms(back);

		ours += r * r;
		ref += (double)ref_rms[i] * ref_rms[i];
	}
	free(pcm);
	double pct = 100.0 * same / n, lvl = db(ours / ref);

	printf("%s: %u of %zu frames as the reference encoder's (%.1f%%); our pair %+.2f dB from the reference pair\n",
	       name, same, n, pct, lvl);
	CHECK(pct >= 70.0, "%s: frames as the reference encoder writes them: %.1f%%", name, pct);
	CHECK(fabs(lvl) < 0.5, "%s: our encoder and decoder against the reference pair: %+.2f dB", name, lvl);
}

int main(void)
{
	check_decode("test_transmission", ref_test_transmission_bits, ref_test_transmission_rms, REF_TRANSMISSION_FRAMES);
	check_decode("ten_second_countdown", ref_ten_second_countdown_bits, ref_ten_second_countdown_rms,
		     REF_COUNTDOWN_FRAMES);
	check_encode("test_transmission", "../data/voice/test_transmission.pcm", ref_test_transmission_bits,
		     ref_test_transmission_rms, REF_TRANSMISSION_FRAMES);
	check_encode("ten_second_countdown", "../data/voice/ten_second_countdown.pcm", ref_ten_second_countdown_bits,
		     ref_ten_second_countdown_rms, REF_COUNTDOWN_FRAMES);
	printf("codec2RefTest: %d of %d checks passed\n", checks - failures, checks);
	return failures != 0;
}
