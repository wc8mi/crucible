// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The D-STAR codec bake-off's codec runner (docs/crucible/dstar-codec-comparison.md, tools/dstar_bakeoff/run.py): 8 kHz
// 16-bit PCM to 72-bit voice frames and back, through the codec named on the command line. Host only.
//
// Frames on disk are 9 bytes each, back to back, in core/mbe's order: frame bit a is bit a % 8 of byte a / 8
// (mbe2400.h). ambe_dstar's 9 bytes are the same bytes (its header numbers the bits from each byte's top, but the
// bytes match: mbe2400's Golay decoders find no errors in its frames), so one bit error pattern hits every encoder
// alike.
//
// Codecs: rf, this tree's mbe2400 (always built). mutara, an ambe_dstar library built outside this tree, when
// compiled with -DHAVE_MUTARA (its lib/ambe_dstar.h, and libambe_dstar.a linked with only its dstar_* symbols
// exported: its fec_golay23_decode has the same name as core/fec's). mbelib (ISC), decode only, with
// -DHAVE_MBELIB and its sources: it is given the 49 bits mbe_processAmbe2400Data takes, built from the fields
// mbe2400's FEC recovers, so mbelib's own dequantizer and synthesis decode them.
//
//	bakeoff enc rf|mutara in.pcm out.dv
//	bakeoff dec rf|mutara|mutara-q|mbelib in.dv out.pcm [fec.txt]
//
// mutara-q is ambe_dstar acting on the quality it reports, as a caller would: a frame it calls repeat (1) is decoded
// as erased, mute (3) as lost. fec.txt gets one line a frame: what mbe2400's FEC found (c0 c1, 4 = a failed word).
// The time a frame takes goes to stderr.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "mbe/mbe.h"
#include "mbe/mbe_est.h"
#include "mbe/mbe2400.h"

#ifdef HAVE_MUTARA
#include "ambe_dstar.h"
#endif
#ifdef HAVE_MBELIB
#include "mbelib.h"
#endif

#define FB	MBE2400_BYTES
#define FL	MBE_FRAME_LEN

static uint8_t *read_all(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	uint8_t *b;
	long n;

	if (!f || fseek(f, 0, SEEK_END) || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET)) {
		fprintf(stderr, "bakeoff: cannot read %s\n", path);
		exit(2);
	}
	b = malloc((size_t)n + 1);
	if (!b || fread(b, 1, (size_t)n, f) != (size_t)n)
		exit(2);
	fclose(f);
	*len = (size_t)n;
	return b;
}

static double now_us(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

#ifdef HAVE_MBELIB
// mbelib's ambe_d[49] from the fields (mbe_decodeAmbe2400Parms reads b0 from 0..5 and 48, b1 38..41, b2 6..9 and
// 42..43, b3 10..16 and 44..45, b4 17..21 and 46..47, b5 22..23 and 25..26, b6 27..30, b7 31..34, b8 35..37; 24 it
// does not read)
static void mbelib_bits(const uint16_t b[MBE2400_FIELDS], char d[49])
{
	static const struct { uint8_t field, bit, pos; } MAP[] = {
		{ 0, 6, 0 }, { 0, 5, 1 }, { 0, 4, 2 }, { 0, 3, 3 }, { 0, 2, 4 }, { 0, 1, 5 }, { 0, 0, 48 },
		{ 1, 3, 38 }, { 1, 2, 39 }, { 1, 1, 40 }, { 1, 0, 41 },
		{ 2, 5, 6 }, { 2, 4, 7 }, { 2, 3, 8 }, { 2, 2, 9 }, { 2, 1, 42 }, { 2, 0, 43 },
		{ 3, 8, 10 }, { 3, 7, 11 }, { 3, 6, 12 }, { 3, 5, 13 }, { 3, 4, 14 }, { 3, 3, 15 }, { 3, 2, 16 },
		{ 3, 1, 44 }, { 3, 0, 45 },
		{ 4, 6, 17 }, { 4, 5, 18 }, { 4, 4, 19 }, { 4, 3, 20 }, { 4, 2, 21 }, { 4, 1, 46 }, { 4, 0, 47 },
		{ 5, 3, 22 }, { 5, 2, 23 }, { 5, 1, 25 }, { 5, 0, 26 },
		{ 6, 3, 27 }, { 6, 2, 28 }, { 6, 1, 29 }, { 6, 0, 30 },
		{ 7, 3, 31 }, { 7, 2, 32 }, { 7, 1, 33 }, { 7, 0, 34 },
		{ 8, 3, 35 }, { 8, 2, 36 }, { 8, 1, 37 },
	};

	memset(d, 0, 49);
	for (size_t i = 0; i < sizeof MAP / sizeof MAP[0]; i++)
		d[MAP[i].pos] = (char)((b[MAP[i].field] >> MAP[i].bit) & 1);
}
#endif

typedef struct {
	mbe2400_state_t es, ds;
	mbe_est_state_t est;
	mbe_params_t ep, dp;
	int32_t ebuf[MBE_BUF_WORDS], dbuf[MBE_BUF_WORDS];
	mbe_state_t ms;
	mbe_frame_t prev, cur;
	mbe2400_enc_mem_t e;
	mbe2400_mem_t d;
} rf_t;

static rf_t *rf_new(void)
{
	rf_t *r = calloc(1, sizeof *r);

	r->e = (mbe2400_enc_mem_t){ &r->es, &r->est, &r->ep, r->ebuf };
	r->d = (mbe2400_mem_t){ &r->ds, &r->dp, { &r->ms, &r->prev, &r->cur, r->dbuf } };
	mbe2400_enc_init(&r->e);
	mbe2400_dec_init(&r->d);
	return r;
}

static int encode(const char *codec, const int16_t *pcm, size_t frames, uint8_t *out)
{
	double t0 = now_us();

	if (!strcmp(codec, "rf")) {
		rf_t *r = rf_new();

		for (size_t f = 0; f < frames; f++)
			mbe2400_enc_frame(&r->e, pcm + f * FL, out + f * FB);
		free(r);
#ifdef HAVE_MUTARA
	} else if (!strcmp(codec, "mutara")) {
		dstar_encoder *e = dstar_encoder_new();

		for (size_t f = 0; f < frames; f++)
			if (dstar_encode(e, pcm + f * FL, out + f * FB) != DSTAR_OK)
				return -1;
		dstar_encoder_free(e);
#endif
	} else {
		return -1;
	}
	fprintf(stderr, "enc %s: %.1f us a frame\n", codec, (now_us() - t0) / (double)frames);
	return 0;
}

static int decode(const char *codec, const uint8_t *in, size_t frames, int16_t *pcm, FILE *fec)
{
	double t0 = now_us();
	uint16_t b[MBE2400_FIELDS];

	// what the frame's FEC found, the same for every decoder: mbe2400's Golay decoders
	if (fec)
		for (size_t f = 0; f < frames; f++) {
			uint8_t e = mbe2400_frame_unpack(in + f * FB, b);

			fprintf(fec, "%d %d\n", MBE2400_ERRS_C0(e), MBE2400_ERRS_C1(e));
		}
	t0 = now_us();
	if (!strcmp(codec, "rf")) {
		rf_t *r = rf_new();

		for (size_t f = 0; f < frames; f++)
			mbe2400_dec_frame(&r->d, in + f * FB, NULL, pcm + f * FL);
		free(r);
#ifdef HAVE_MUTARA
	} else if (!strcmp(codec, "mutara") || !strcmp(codec, "mutara-q")) {
		int q = !strcmp(codec, "mutara-q");
		dstar_decoder *d = dstar_decoder_new();
		size_t sz = dstar_decoder_size();
		void *snap = malloc(sz);
		const uint8_t *m;

		for (size_t f = 0; f < frames; f++) {
			m = in + f * FB;
			memcpy(snap, d, sz);
			if (dstar_decode(d, m, pcm + f * FL) != DSTAR_OK)
				return -1;
			if (q) {
				struct dstar_fec_stats st;

				dstar_decoder_fec_stats(d, &st);
				if (st.flags == 1 || st.flags == 3) {
					memcpy(d, snap, sz);
					dstar_decoder_set_cmode(d, st.flags == 1 ? DSTAR_DEC_ERASED : DSTAR_DEC_LOST);
					if (dstar_decode(d, m, pcm + f * FL) != DSTAR_OK)
						return -1;
					dstar_decoder_set_cmode(d, DSTAR_DEC_CMODE_DEFAULT);
				}
			}
		}
		free(snap);
		dstar_decoder_free(d);
#endif
#ifdef HAVE_MBELIB
	} else if (!strcmp(codec, "mbelib")) {
		mbe_parms cur, prev, enh;
		char d[49], es[64];

		mbe_initMbeParms(&cur, &prev, &enh);
		for (size_t f = 0; f < frames; f++) {
			uint8_t e = mbe2400_frame_unpack(in + f * FB, b);
			int errs = MBE2400_ERRS_C0(e), errs2 = errs + MBE2400_ERRS_C1(e);

			mbelib_bits(b, d);
			mbe_processAmbe2400Data(pcm + f * FL, &errs, &errs2, es, d, &cur, &prev, &enh, 3);
		}
#endif
	} else {
		return -1;
	}
	fprintf(stderr, "dec %s: %.1f us a frame\n", codec, (now_us() - t0) / (double)frames);
	return 0;
}

int main(int argc, char **argv)
{
	size_t len, frames;
	uint8_t *in;

	if (argc < 5 || (strcmp(argv[1], "enc") && strcmp(argv[1], "dec"))) {
		fprintf(stderr, "usage: bakeoff enc rf|mutara in.pcm out.dv\n"
				"       bakeoff dec rf|mutara|mutara-q|mbelib in.dv out.pcm [fec.txt]\n");
		return 2;
	}
	in = read_all(argv[3], &len);
	FILE *out = fopen(argv[4], "wb");

	if (!out)
		return 2;
	if (!strcmp(argv[1], "enc")) {
		frames = len / (2 * FL);
		uint8_t *dv = calloc(frames ? frames : 1, FB);

		if (encode(argv[2], (const int16_t *)in, frames, dv)) {
			fprintf(stderr, "bakeoff: codec %s not built in\n", argv[2]);
			return 2;
		}
		fwrite(dv, FB, frames, out);
	} else {
		FILE *fec = argc > 5 ? fopen(argv[5], "w") : NULL;
		frames = len / FB;
		int16_t *pcm = calloc(frames ? frames : 1, 2 * FL);

		if (decode(argv[2], in, frames, pcm, fec)) {
			fprintf(stderr, "bakeoff: codec %s not built in\n", argv[2]);
			return 2;
		}
		fwrite(pcm, 2 * FL, frames, out);
		if (fec)
			fclose(fec);
	}
	fclose(out);
	return 0;
}
