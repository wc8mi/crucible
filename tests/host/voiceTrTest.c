// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A screen text's clip hash (voice_tr.h) against the tool's (tools/voice_pack.py tr-fixture): the same in an
// English-only build, where a tr_id_t is the text itself, and in a translated one, where it is a number
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "voice/voice_tr.h"

// voice_pack.c's CRC (the pack checks): not reached here, so not linked from the storage layer
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len) { (void)buf; (void)len; return crc; }

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const struct {
	const char *key;
	tr_id_t id;
} phrases[] = {
	{ "SET_LABEL_VOICE_PROMPTS", TRN(SET_LABEL_VOICE_PROMPTS, "Voice prompts") },
	{ "VALUE_OFF", TRN(VALUE_OFF, "Off") },
	{ "SET_LABEL_CALLSIGNS", TRN(SET_LABEL_CALLSIGNS, "Callsigns") },
	{ "KEYFN_VALUE_SAY_STATUS", TRN(KEYFN_VALUE_SAY_STATUS, "Say status") },
};

int main(int argc, char **argv)
{
	unsigned n = sizeof phrases / sizeof phrases[0];
	// The hash is of the English whatever the language shown
	CHECK(voice_tr_hash(phrases[1].id) == voice_key_hash("Off"));
	if (argc > 1) {
		FILE *f = fopen(argv[1], "r");
		CHECK(f != NULL);
		char key[64];
		unsigned hash, seen = 0;
		while (f != NULL && fscanf(f, "%63s %x", key, &hash) == 2) {
			for (unsigned i = 0; i < n; i++) {
				if (strcmp(key, phrases[i].key) == 0) {
					CHECK(voice_tr_hash(phrases[i].id) == (uint32_t)hash);
					seen++;
				}
			}
		}
		CHECK(seen == n);
		if (f != NULL) {
			fclose(f);
		}
	}
	printf("# voiceTrTest (%s): %d checks, %d failures%s\n", CONFIG_LANG_ANY ? "translated" : "English only", checks,
	       failures, argc > 1 ? " (with the tool's fixture)" : "");
	return failures != 0;
}
