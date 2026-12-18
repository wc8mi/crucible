// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Crucible's M17 code (core/m17, core/fec) against the M17 Project's conformance vectors (m17-conformance, vectors CC0),
// flattened to tests/vectors/m17-conformance.txt by tools/m17_conformance_extract.py. Layers 1 to 4: the building
// blocks, LSF and stream frames, and the decoders with errors. Ops with no Crucible code (packet mode, BERT, the
// data type specifier, PRBS9, the BERT preamble) are counted as not covered. Frames are decoded from hard decisions.
// m17_frame.c is included so the static building blocks (puncture patterns, interleaver, randomizer) are reachable.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../core/m17/m17_frame.c"

#define MAXB 4096
#define KV 24

typedef struct {
	char key[24];
	int nbits;		// bits for a hex value, else -1
	uint8_t b[MAXB / 8];	// hex value
	char s[96];		// string value
	long i;			// integer or bool
	char kind;		// 'x' bits, 's' string, 'i' integer, 'b' bool
} kv_t;

typedef struct {
	char id[96], op[32], mode[8], expect[24];
	kv_t in[KV], out[KV];
	int nin, nout;
	char req[96];
} vec_t;

static int unhex(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

static void parse_kv(const char *tok, kv_t *k)
{
	const char *eq = strchr(tok, '=');
	size_t kl = (size_t)(eq - tok);
	const char *v = eq + 1;

	memset(k, 0, sizeof *k);
	memcpy(k->key, tok, kl);
	k->nbits = -1;
	if (v[0] == 's' && v[1] == ':') {
		k->kind = 's';
		v += 2;
		size_t n = 0;
		if (*v != '-')
			for (; v[0] && v[1]; v += 2)
				k->s[n++] = (char)(unhex(v[0]) << 4 | unhex(v[1]));
		k->s[n] = 0;
	} else if (v[0] == 'b' && v[1] == ':') {
		k->kind = 'b';
		k->i = v[2] == '1';
	} else if (v[0] == 'i' && v[1] == ':') {
		k->kind = 'i';
		k->i = atol(v + 2);
	} else {
		k->kind = 'x';
		const char *sl = strchr(v, '/');
		k->nbits = atoi(sl + 1);
		if (*v != '-')
			for (size_t n = 0; v + 2 * n < sl; n++)
				k->b[n] = (uint8_t)(unhex(v[2 * n]) << 4 | unhex(v[2 * n + 1]));
	}
}

static const kv_t *get(const kv_t *a, int n, const char *key)
{
	for (int i = 0; i < n; i++)
		if (!strcmp(a[i].key, key))
			return &a[i];
	return NULL;
}

// First n bits of two byte strings (MSB first) equal
static int bits_eq(const uint8_t *a, const uint8_t *b, int n)
{
	for (int i = 0; i < n; i++)
		if (bit_get(a, (uint16_t)i) != bit_get(b, (uint16_t)i))
			return 0;
	return 1;
}

// What one vector found
enum { PASS, FAIL, INFO, NOCOV };
static char why[160], seen[256];	// seen: ",key," for each expected output the run compared

static void mark(const char *key)
{
	size_t n = strlen(seen);

	snprintf(seen + n, sizeof seen - n, "%s,", key);
}

static int was_seen(const char *key)
{
	char want[48];

	snprintf(want, sizeof want, ",%s,", key);
	char all[272];
	snprintf(all, sizeof all, ",%s", seen);
	return strstr(all, want) != NULL;
}

// Compares an output the vector expects against ours; a key the vector lists but does not require is compared when we
// have it. A required key that is never compared fails the vector (run)
#define EXPECT_BITS(key, mine, nb) do { const kv_t *x_ = get(v->out, v->nout, key); \
	if (x_ && x_->nbits >= 0) { \
		if (!bits_eq(x_->b, mine, x_->nbits) || x_->nbits != (nb)) { \
			snprintf(why, sizeof why, "%s differs (%d bits)", key, (int)x_->nbits); return FAIL; } \
		mark(key); } } while (0)

// An input the vector must give, with this many bits
#define NEED(call, bits) do { if ((call) != (bits)) { snprintf(why, sizeof why, "input is missing or the wrong size"); return FAIL; } } while (0)

static int in_bits(const vec_t *v, const char *key, uint8_t *dst, int max_bytes)
{
	const kv_t *k = get(v->in, v->nin, key);

	if (!k || k->nbits < 0 || (k->nbits + 7) / 8 > max_bytes)
		return -1;
	memcpy(dst, k->b, (size_t)(k->nbits + 7) / 8);
	return k->nbits;
}

static int keep_p(const char *pat, uint16_t i)
{
	if (!strcmp(pat, "P1"))
		return p1_keep(i);
	return p2_keep(i);
}

static int run1(const vec_t *v)
{
	uint8_t a[MAXB / 8] = { 0 }, o[MAXB / 8] = { 0 };

	why[0] = 0;
	if (!strcmp(v->op, "crc16")) {
		int n = in_bits(v, "data", a, sizeof a);
		NEED(n >= 0 && n % 8 == 0, 1);
		uint16_t c = m17_crc(a, (size_t)n / 8);
		uint8_t cb[2] = { (uint8_t)(c >> 8), (uint8_t)c };
		EXPECT_BITS("crc", cb, 16);
		return PASS;
	}
	if (!strcmp(v->op, "callsign_encode")) {
		const kv_t *s = get(v->in, v->nin, "callsign");
		uint64_t ad;
		NEED(s != NULL, 1);
		bool ok = m17_addr_encode(s->s, strlen(s->s), &ad);
		const kv_t *rej = get(v->out, v->nout, "rejected");
		if (rej) {
			snprintf(why, sizeof why, "accepted \"%s\" as %012llx", s->s, (unsigned long long)ad);
			mark("rejected");
			return ok ? FAIL : PASS;
		}
		if (!ok) {
			snprintf(why, sizeof why, "rejected \"%s\"", s->s);
			return FAIL;
		}
		m17_addr_put(o, ad);
		EXPECT_BITS("address", o, 48);
		return PASS;
	}
	if (!strcmp(v->op, "callsign_decode")) {
		char t[M17_CALL_TEXT + 1];
		uint64_t ad;
		NEED(in_bits(v, "address", a, 6), 48);
		ad = m17_addr_get(a);
		m17_addr_decode(ad, t);
		const kv_t *c = get(v->out, v->nout, "callsign");
		if (!strcmp(v->expect, "unspecified"))
			return INFO;
		if (c) {
			if (strcmp(c->s, t)) {
				snprintf(why, sizeof why, "text \"%s\", expected \"%s\"", t, c->s);
				return FAIL;
			}
			mark("callsign");
		}
		// The category is not a Crucible value; what the text says is: empty for reserved, "@ALL" for broadcast, a
		// leading # for a hash (the vectors call those extended), else a standard callsign
		const kv_t *cat = get(v->out, v->nout, "category");
		if (cat) {
			const char *mine = !t[0] ? "reserved" : !strcmp(t, "@ALL") ? "broadcast" : t[0] == '#' ? "extended" : "standard";
			if (strcmp(cat->s, mine)) {
				snprintf(why, sizeof why, "text \"%s\" reads as %s, expected %s", t, mine, cat->s);
				return FAIL;
			}
			mark("category");
		}
		return PASS;
	}
	if (!strcmp(v->op, "golay24_encode")) {
		NEED(in_bits(v, "data", a, 2), 12);
		uint32_t cw = fec_golay24_encode((uint16_t)(a[0] << 4 | a[1] >> 4));
		o[0] = (uint8_t)(cw >> 16), o[1] = (uint8_t)(cw >> 8), o[2] = (uint8_t)cw;
		EXPECT_BITS("codeword", o, 24);
		return PASS;
	}
	if (!strcmp(v->op, "golay24_decode")) {
		NEED(in_bits(v, "codeword", a, 3), 24);
		uint16_t d = 0;
		int e = fec_golay24_decode((uint32_t)a[0] << 16 | a[1] << 8 | a[2], &d);
		const kv_t *un = get(v->out, v->nout, "uncorrectable");
		if (un && un->i != (e < 0)) {
			snprintf(why, sizeof why, "uncorrectable=%d, expected %ld", e < 0, un->i);
			return FAIL;
		}
		if (un)
			mark("uncorrectable");
		if (e >= 0) {
			o[0] = (uint8_t)(d >> 4), o[1] = (uint8_t)(d << 4);
			EXPECT_BITS("data", o, 12);
		}
		return PASS;
	}
	if (!strcmp(v->op, "conv_encode")) {
		int n = in_bits(v, "type1", a, sizeof a);
		NEED(n > 0, 1);
		fec_conv_encode(&CODE, a, (uint16_t)(n + 4), o);
		EXPECT_BITS("type2", o, 2 * (n + 4));
		return PASS;
	}
	if (!strcmp(v->op, "puncture")) {
		const kv_t *p = get(v->in, v->nin, "pattern");
		int n = in_bits(v, "type2", a, sizeof a);
		NEED(n > 0, 1);
		if (!strcmp(p->s, "P3"))
			return NOCOV;
		uint16_t end = puncture(a, (uint16_t)n, p->s[1] == '1' ? p1_keep : p2_keep, o, 0);
		EXPECT_BITS("type3", o, end);
		return PASS;
	}
	if (!strcmp(v->op, "viterbi_decode")) {
		const kv_t *p = get(v->in, v->nin, "pattern"), *t1 = get(v->in, v->nin, "type1_bits");
		int n3 = in_bits(v, "type3", a, sizeof a), n1 = (int)t1->i, k = 0;
		NEED(n3 > 0 && n1 > 0, 1);
		if (!strcmp(p->s, "P3"))
			return NOCOV;
		static int8_t soft[1024];
		static uint16_t dec[512];
				for (int i = 0; i < 2 * (n1 + 4); i++)
			soft[i] = keep_p(p->s, (uint16_t)i) ? (bit_get(a, (uint16_t)k++) ? 32 : -32) : 0;
		fec_conv_decode(&CODE, soft, (uint16_t)(n1 + 4), dec, o);
		if (!strcmp(v->expect, "unspecified"))
			return INFO;
		EXPECT_BITS("type1", o, n1);
		return PASS;
	}
	if (!strcmp(v->op, "interleave") || !strcmp(v->op, "deinterleave") || !strcmp(v->op, "randomize") ||
	    !strcmp(v->op, "derandomize")) {
		NEED(in_bits(v, "bits", a, 46), 368);
		for (uint16_t k = 0; k < 368; k++) {
			uint8_t b = (v->op[0] == 'i' || (v->op[0] == 'd' && v->op[2] == 'i')) ? bit_get(a, qpp(k)) : (uint8_t)(bit_get(a, k) ^ bit_get(RAND, k));
			bit_put(o, k, b);
		}
		const char *key = !strcmp(v->op, "interleave") ? "interleaved" : !strcmp(v->op, "deinterleave") ? "deinterleaved" :
				  !strcmp(v->op, "randomize") ? "randomized" : "derandomized";
		EXPECT_BITS(key, o, 368);
		return PASS;
	}
	if (!strcmp(v->op, "preamble")) {
		const kv_t *ns = get(v->in, v->nin, "next_sync");
		if (!strcmp(ns->s, "bert"))
			return NOCOV;	// m17_preamble_put is the LSF's +3 -3 only
		m17_preamble_put(o);
		EXPECT_BITS("symbols", o, 384);
		return PASS;
	}
	if (!strcmp(v->op, "eot")) {
		m17_eot_put(o);
		EXPECT_BITS("symbols", o, 384);
		return PASS;
	}
	if (!strcmp(v->op, "lsf_encode")) {
		uint8_t lsf[M17_LSF_BYTES];
		NEED(in_bits(v, "dst", lsf, 6), 48);
		NEED(in_bits(v, "src", lsf + 6, 6), 48);
		NEED(in_bits(v, "type", lsf + 12, 2), 16);
		NEED(in_bits(v, "meta", lsf + 14, 14), 112);
		m17_lsf_crc_set(lsf);
		EXPECT_BITS("crc", lsf + 28, 16);
		m17_lsf_put(o, lsf);
		EXPECT_BITS("frame", o, 384);
		return PASS;
	}
	if (!strcmp(v->op, "lsf_decode")) {
		uint8_t lsf[M17_LSF_BYTES];
		m17_fec_work_t w;
		NEED(in_bits(v, "frame", a, 48), 384);
		int r = m17_lsf_get(a, NULL, &w, lsf);
		const kv_t *ok = get(v->out, v->nout, "crc_ok");
		NEED(ok != NULL, 1);
		if (!strcmp(v->expect, "unspecified"))
			return INFO;
		if (!strcmp(v->expect, "corrected_or_reject")) {
			// Either the right LSF back or a refusal by its CRC, never another one (lsf_ref: the LSF the errors went into)
			uint8_t ref[M17_LSF_BYTES];
			NEED(in_bits(v, "lsf_ref", ref, 30), 240);
			mark("crc_ok");
			if (r >= 0 && memcmp(ref, lsf, M17_LSF_BYTES)) {
				strcpy(why, "accepted a wrong LSF");
				return FAIL;
			}
			return PASS;
		}
		if (ok->i != (r >= 0)) {
			snprintf(why, sizeof why, "crc_ok=%d, expected %ld", r >= 0, ok->i);
			return FAIL;
		}
		mark("crc_ok");
		if (r >= 0) {
			EXPECT_BITS("dst", lsf, 48);
			EXPECT_BITS("src", lsf + 6, 48);
			EXPECT_BITS("type", lsf + 12, 16);
			EXPECT_BITS("meta", lsf + 14, 112);
			EXPECT_BITS("crc", lsf + 28, 16);
		} else {
			mark("dst"), mark("src"), mark("type"), mark("meta");	// a refused LSF has none to compare
		}
		return PASS;
	}
	if (!strcmp(v->op, "stream_encode")) {
		uint8_t lsf[M17_LSF_BYTES], lich[M17_LICH_BYTES], fnb[2], pl[16];
		NEED(in_bits(v, "lsf", lsf, 30), 240);
		NEED(in_bits(v, "fn", fnb, 2), 16);
		NEED(in_bits(v, "payload", pl, 16), 128);
		m17_lich_make(lsf, (uint8_t)get(v->in, v->nin, "lich_cnt")->i, lich);
		m17_stream_put(o, lich, (uint16_t)(fnb[0] << 8 | fnb[1]), pl);
		EXPECT_BITS("frame", o, 384);
		return PASS;
	}
	if (!strcmp(v->op, "stream_decode")) {
		uint8_t lich[M17_LICH_BYTES] = { 0 }, pl[16];
		m17_fec_work_t w;
		uint16_t fn;
		NEED(in_bits(v, "frame", a, 48), 384);
		int lr = m17_lich_get(a, NULL, lich);
		m17_stream_get(a, NULL, &w, &fn, pl);
		const kv_t *e;
		if ((e = get(v->out, v->nout, "lich_ok"))) {
			if (e->i != (lr >= 0)) {
				snprintf(why, sizeof why, "lich_ok=%d, expected %ld", lr >= 0, e->i);
				return FAIL;
			}
			mark("lich_ok");
		}
		uint8_t fnb[2] = { (uint8_t)(fn >> 8), (uint8_t)fn };
		EXPECT_BITS("fn", fnb, 16);
		EXPECT_BITS("payload", pl, 128);
		if (lr >= 0) {
			if ((e = get(v->out, v->nout, "lich_cnt"))) {
				if (e->i != m17_lich_count(lich)) {
					snprintf(why, sizeof why, "lich_cnt=%d, expected %ld", m17_lich_count(lich), e->i);
					return FAIL;
				}
				mark("lich_cnt");
			}
			EXPECT_BITS("lich_chunk", lich, 40);
		} else {
			mark("lich_cnt"), mark("lich_chunk");	// a LICH flagged uncorrectable has none to compare
		}
		return PASS;
	}
	return NOCOV;
}

// run1, then: a vector that passed must have compared every output it requires
static int run(const vec_t *v)
{
	seen[0] = 0;
	int r = run1(v);

	if (r != PASS)
		return r;
	char req[sizeof v->req], *k, *sv = NULL;
	strcpy(req, v->req);
	for (k = strtok_r(req, ",", &sv); k; k = strtok_r(NULL, ",", &sv))
		if (!was_seen(k)) {
			snprintf(why, sizeof why, "required output %s was not compared", k);
			return FAIL;
		}
	return PASS;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "../vectors/m17-conformance.txt";
	FILE *f = fopen(path, "r");
	static char line[1 << 14];
	static vec_t v;
	int cnt[4] = { 0 };
	int verbose = getenv("M17_CONF_VERBOSE") != NULL;

	if (!f) {
		printf("FAIL: cannot open %s\n", path);
		return 1;
	}
	while (fgets(line, sizeof line, f)) {
		if (line[0] == '#' || line[0] == '\n')
			continue;
		char *tok = strtok(line, " \n");
		memset(&v, 0, sizeof v);
		strncpy(v.id, tok, sizeof v.id - 1);
		strncpy(v.op, strtok(NULL, " \n"), sizeof v.op - 1);
		strncpy(v.mode, strtok(NULL, " \n"), sizeof v.mode - 1);
		strncpy(v.expect, strtok(NULL, " \n"), sizeof v.expect - 1);
		strncpy(v.req, strtok(NULL, " \n") + 4, sizeof v.req - 1);
		int out = 0;
		while ((tok = strtok(NULL, " \n"))) {
			if (!strcmp(tok, "->")) {
				out = 1;
				continue;
			}
			if (out)
				parse_kv(tok, &v.out[v.nout++]);
			else
				parse_kv(tok, &v.in[v.nin++]);
		}
		int r = run(&v);
		cnt[r]++;
		if (r == FAIL || (verbose && r != PASS))
			printf("%s %s: %s\n", r == FAIL ? "FAIL" : r == INFO ? "info" : "not covered", v.id, why);
	}
	fclose(f);
	printf("m17 conformance: %d pass, %d fail, %d unjudged (unspecified), %d not covered\n", cnt[PASS], cnt[FAIL], cnt[INFO],
	       cnt[NOCOV]);
	return cnt[FAIL] != 0;
}
