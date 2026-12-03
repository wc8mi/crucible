// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Voice prompt packs (core/voice): the IMA ADPCM decoder, the key hash, the pack reader on a pack built here (header
// and body checks, layout refusals, binary search, block decoding), and, given a folder, the fixture tools/voice_pack.py
// wrote: each clip decoded here must equal the tool's decode, sample for sample (docs/spec/voice-prompts.md 6)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "voice/ima_adpcm.h"
#include "voice/voice_pack.h"
#include "storage/storage.h"

// storage.c is linked for storage_crc32 alone
void storage_lock(void) {}
void storage_unlock(void) {}
const board_t board = { .name = "test" };

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

typedef struct {
	const uint8_t *buf;
	uint32_t size;
	unsigned reads;
	uint32_t fail_at;	// a read touching this offset fails (UINT32_MAX for none)
} mem_t;

static bool mem_read(void *ctx, uint32_t off, void *out, uint32_t n)
{
	mem_t *m = ctx;
	m->reads++;
	if (off > m->size || n > m->size - off || (m->fail_at >= off && m->fail_at < off + n)) {
		return false;
	}
	memcpy(out, m->buf + off, n);
	return true;
}

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

// A pack of n clips, clip k named "K<k>" and holding k + 1 code bytes (all 0x77: the largest positive step) after a
// header of predictor -1000 + k, index k. Returns its size
static uint32_t make_pack(uint8_t *p, unsigned n)
{
	uint32_t hashes[16], sorted[16];
	char key[8];
	memset(p, 0, 4096);
	for (unsigned k = 0; k < n; k++) {
		snprintf(key, sizeof key, "K%u", k);
		hashes[k] = sorted[k] = voice_key_hash(key);
	}
	for (unsigned a = 0; a < n; a++) {		// sort the hashes
		for (unsigned b = a + 1; b < n; b++) {
			if (sorted[b] < sorted[a]) {
				uint32_t t = sorted[a]; sorted[a] = sorted[b]; sorted[b] = t;
			}
		}
	}
	uint32_t data_at = VOICE_PACK_INDEX_AT + n * VOICE_PACK_ENTRY, off = 0;
	for (unsigned s = 0; s < n; s++) {
		unsigned k = 0;
		while (hashes[k] != sorted[s]) {
			k++;
		}
		uint32_t len = VOICE_CLIP_HEADER + k + 1u;
		uint8_t *e = p + VOICE_PACK_INDEX_AT + s * VOICE_PACK_ENTRY;
		put32(e, sorted[s]);
		put32(e + 4, off);
		put32(e + 8, len);		// u24 and flags 0
		uint8_t *c = p + data_at + off;
		put16(c, (uint16_t)(int16_t)(-1000 + (int)k));
		c[2] = (uint8_t)k;
		memset(c + VOICE_CLIP_HEADER, 0x77, k + 1u);
		off += len;
	}
	uint32_t total = data_at + off;
	memcpy(p, "CVP1", 4);
	p[4] = 1;
	p[5] = 1;
	put16(p + 6, 8000);
	memcpy(p + 8, "en", 2);
	put32(p + 16, 202612031u);
	put32(p + 20, n);
	put32(p + 24, VOICE_PACK_INDEX_AT);
	put32(p + 28, n * VOICE_PACK_ENTRY);
	put32(p + 32, data_at);
	put32(p + 36, off);
	put32(p + 40, total);
	put16(p + 44, 70);
	memcpy(p + VOICE_PACK_HEADER, "test voice", 10);
	put32(p + 48, storage_crc32(0, p + VOICE_PACK_HEADER, total - VOICE_PACK_HEADER));
	put32(p + 60, storage_crc32(0, p, 60));
	return total;
}

static void reseal(uint8_t *p)
{
	put32(p + 60, storage_crc32(0, p, 60));
}

static void test_hash(void)
{
	// FNV-1a's published vectors, and the tool's (tools/voice_pack.py self_test)
	CHECK(voice_key_hash("") == 0x811C9DC5u);
	CHECK(voice_key_hash("a") == 0xE40C292Cu);
	CHECK(voice_key_hash("foobar") == 0xBF9CF968u);
}

static void test_decoder(void)
{
	ima_state_t s;
	ima_begin(&s, 0, 200);
	CHECK(s.index == IMA_INDEX_MAX);			// a bad header index is held, not read past the table
	ima_begin(&s, 32700, 88);
	CHECK(ima_decode(&s, 7) == 32767 && s.index == 88);	// clamp high
	ima_begin(&s, -32700, 88);
	CHECK(ima_decode(&s, 15) == -32768 && s.index == 88);	// clamp low
	ima_begin(&s, 0, 0);
	CHECK(ima_decode(&s, 0) == 0 && s.index == 0);		// 7 >> 3 is 0; the index floor
	ima_begin(&s, 100, 10);					// step 19: 2 + 19 + 9 + 4 = 34
	CHECK(ima_decode(&s, 7) == 134 && s.index == 18);
	CHECK(ima_decode(&s, 8 | 4) == 134 - (41 >> 3) - 41 && s.index == 20);	// step 41
	// Low nibble first
	int16_t out[4];
	ima_begin(&s, 0, 20);
	ima_decode_bytes(&s, (const uint8_t[]){ 0x80, 0x07 }, 2, out);
	ima_state_t r;
	ima_begin(&r, 0, 20);
	CHECK(out[0] == ima_decode(&r, 0) && out[1] == ima_decode(&r, 8) && out[2] == ima_decode(&r, 7) &&
	      out[3] == ima_decode(&r, 0));
}

static void test_reader(void)
{
	static uint8_t pack[4096];
	uint32_t size = make_pack(pack, 9);
	mem_t m = { pack, size, 0, UINT32_MAX };
	voice_pack_t p;
	char name[VOICE_PACK_NAME + 1];

	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_OK);
	CHECK(p.clips == 9 && p.total == size && p.gap_ms == 70 && p.version == 202612031u && strcmp(p.lang, "en") == 0);
	CHECK(voice_pack_verify(&p) == VOICE_PACK_OK);
	CHECK(voice_pack_name(&p, name) && strcmp(name, "test voice") == 0);

	// Every clip found, at its place; a key not there is not
	for (unsigned k = 0; k < 9; k++) {
		char key[8];
		voice_clip_t c;
		snprintf(key, sizeof key, "K%u", k);
		m.reads = 0;
		CHECK(voice_pack_find(&p, voice_key_hash(key), &c));
		CHECK(m.reads <= 4);					// a binary search: log2(9) rounded up
		CHECK(c.len == VOICE_CLIP_HEADER + k + 1u && voice_clip_samples(&c) == 2u * (k + 1u));
		voice_clip_reader_t r;
		CHECK(voice_clip_begin(&p, &c, &r));
		CHECK(r.ima.predictor == -1000 + (int)k && r.ima.index == k);
		// Decoded in blocks of 2 samples, it matches the decoder run on its bytes
		int16_t got[32], want[32];
		uint32_t n = 0, d;
		while ((d = voice_clip_read(&p, &r, got + n, 2)) > 0) {
			n += d;
		}
		ima_state_t s;
		ima_begin(&s, (int16_t)(-1000 + (int)k), (uint8_t)k);
		static const uint8_t codes[16] = { 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77,
						   0x77, 0x77, 0x77, 0x77 };
		ima_decode_bytes(&s, codes, k + 1u, want);
		CHECK(n == 2u * (k + 1u) && memcmp(got, want, n * sizeof got[0]) == 0);
		CHECK(voice_clip_read(&p, &r, got, 32) == 0);
	}
	voice_clip_t c;
	CHECK(!voice_pack_find(&p, voice_key_hash("K9"), &c));
	CHECK(!voice_pack_find(&p, 0, &c) && !voice_pack_find(&p, 0xFFFFFFFFu, &c));

	// An odd max decodes whole bytes only
	CHECK(voice_pack_find(&p, voice_key_hash("K3"), &c));
	voice_clip_reader_t r;
	int16_t pcm[16];
	CHECK(voice_clip_begin(&p, &c, &r) && voice_clip_read(&p, &r, pcm, 3) == 2 && voice_clip_read(&p, &r, pcm, 1) == 0);
	// A read error ends the clip
	m.fail_at = c.at + VOICE_CLIP_HEADER + 1u;
	CHECK(voice_clip_begin(&p, &c, &r) && voice_clip_read(&p, &r, pcm, 2) == 2);
	CHECK(voice_clip_read(&p, &r, pcm, 16) == 0 && r.left == 0 && voice_clip_read(&p, &r, pcm, 16) == 0);
	m.fail_at = 70;
	CHECK(voice_pack_verify(&p) == VOICE_PACK_READ);
	m.fail_at = UINT32_MAX;

	// A body byte changed: the header still opens, the body CRC fails
	pack[size - 1] ^= 1;
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_OK && voice_pack_verify(&p) == VOICE_PACK_BAD_BODY);
	pack[size - 1] ^= 1;
	// No magic (erased flash), a header byte changed, an unknown format
	static const uint8_t erased[VOICE_PACK_INDEX_AT] = { 0xFF, 0xFF, 0xFF, 0xFF };
	mem_t e = { erased, sizeof erased, 0, UINT32_MAX };
	CHECK(voice_pack_open(&p, mem_read, &e, sizeof erased) == VOICE_PACK_NONE);
	CHECK(p.read == NULL && voice_pack_verify(&p) == VOICE_PACK_NONE);
	pack[17] ^= 1;
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_BAD_HEADER);
	pack[17] ^= 1;
	pack[4] = 2;
	reseal(pack);
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_BAD_FORMAT);
	pack[4] = 1;
	put16(pack + 6, 16000);
	reseal(pack);
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_BAD_FORMAT);
	put16(pack + 6, 8000);
	reseal(pack);
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_OK);
	// Bigger than its area, an index that doesn't fit, a clip count that overflows the index size
	CHECK(voice_pack_open(&p, mem_read, &m, size - 1) == VOICE_PACK_BAD_LAYOUT);
	CHECK(voice_pack_open(&p, mem_read, &m, 10) == VOICE_PACK_NONE);
	put32(pack + 20, 10);
	reseal(pack);
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_BAD_LAYOUT);
	put32(pack + 20, 0x40000000u);
	put32(pack + 28, 0);			// 0x40000000 * 12 wraps to 0 in 32 bits
	reseal(pack);
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_BAD_LAYOUT);
	make_pack(pack, 9);
	put32(pack + 36, 0xFFFFFFF0u);		// data size: data_at + size wraps
	reseal(pack);
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_BAD_LAYOUT);
	make_pack(pack, 9);
	put32(pack + 40, size + 1);
	reseal(pack);
	CHECK(voice_pack_open(&p, mem_read, &m, 4096) == VOICE_PACK_BAD_LAYOUT);
	// An index entry pointing past the data, or shorter than a clip header, is not found
	make_pack(pack, 9);
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_OK);
	uint8_t *e0 = pack + VOICE_PACK_INDEX_AT;
	uint32_t h0 = (uint32_t)e0[0] | (uint32_t)e0[1] << 8 | (uint32_t)e0[2] << 16 | (uint32_t)e0[3] << 24;
	put32(e0 + 4, p.data_size);
	CHECK(!voice_pack_find(&p, h0, &c));
	put32(e0 + 4, 0);
	put32(e0 + 8, 3);
	CHECK(!voice_pack_find(&p, h0, &c));
	// An empty pack opens and finds nothing
	size = make_pack(pack, 0);
	m.size = size;
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_OK && voice_pack_verify(&p) == VOICE_PACK_OK);
	CHECK(!voice_pack_find(&p, voice_key_hash("K0"), &c));
}

static uint8_t *slurp(const char *path, uint32_t *n)
{
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *b = malloc(len > 0 ? (size_t)len : 1u);
	if (b != NULL && fread(b, 1, (size_t)len, f) != (size_t)len) {
		free(b);
		b = NULL;
	}
	fclose(f);
	*n = (uint32_t)len;
	return b;
}

// The pack tools/voice_pack.py built from synthesized WAVs, decoded here and compared with its own decode
static void test_fixture(const char *dir)
{
	char path[1024], key[64];
	uint32_t size, n;
	snprintf(path, sizeof path, "%s/fixture.cvp", dir);
	uint8_t *pack = slurp(path, &size);
	CHECK(pack != NULL);
	if (pack == NULL) {
		return;
	}
	mem_t m = { pack, size, 0, UINT32_MAX };
	voice_pack_t p;
	CHECK(voice_pack_open(&p, mem_read, &m, size) == VOICE_PACK_OK && voice_pack_verify(&p) == VOICE_PACK_OK);
	snprintf(path, sizeof path, "%s/keys.txt", dir);
	FILE *keys = fopen(path, "r");
	CHECK(keys != NULL);
	unsigned clips = 0;
	while (keys != NULL && fscanf(keys, "%63s", key) == 1) {
		voice_clip_t c;
		voice_clip_reader_t r;
		CHECK(voice_pack_find(&p, voice_key_hash(key), &c) && voice_clip_begin(&p, &c, &r));
		snprintf(path, sizeof path, "%s/%s.pcm", dir, key);
		uint8_t *want = slurp(path, &n);
		CHECK(want != NULL && n == 2u * voice_clip_samples(&c));
		int16_t *got = malloc(2u * voice_clip_samples(&c) + 2u);
		uint32_t at = 0, d;
		while (got != NULL && (d = voice_clip_read(&p, &r, got + at, 160)) > 0) {	// 20 ms blocks
			at += d;
		}
		CHECK(at == voice_clip_samples(&c));
		for (uint32_t k = 0; want != NULL && got != NULL && k < at && 2u * k + 1u < n; k++) {
			int16_t w = (int16_t)(want[2 * k] | want[2 * k + 1] << 8);
			if (got[k] != w) {
				printf("FAIL %s sample %u: C %d, tool %d\n", key, (unsigned)k, got[k], w);
				failures++;
				break;
			}
		}
		free(got);
		free(want);
		clips++;
	}
	if (keys != NULL) {
		fclose(keys);
	}
	CHECK(clips == p.clips && clips > 0);
	free(pack);
}

int main(int argc, char **argv)
{
	test_hash();
	test_decoder();
	test_reader();
	if (argc > 1) {
		test_fixture(argv[1]);
	}
	printf("# voicePackTest: %d checks, %d failures%s\n", checks, failures, argc > 1 ? " (with the tool's fixture)" : "");
	return failures ? 1 : 0;
}
