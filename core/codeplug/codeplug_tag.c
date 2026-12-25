// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Channel tags (codeplug_tag.h, docs/spec/channel-modes.md 2). No kind's fields here: the parameter block is bytes
// for the kind's mode module
#include <string.h>
#include "codeplug/codeplug_tag.h"
#include "codeplug/codeplug_kv.h"
#include "storage/storage.h"

#define TAG_PARAMS_MAX	64u	// the longest parameter block this firmware writes (it reads and keeps any length)

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint16_t tag_key(uint16_t number) { return (uint16_t)(CODEPLUG_KEY_CH_TAG + number - 1u); }
static bool number_ok(uint16_t number) { return number >= 1u && number <= CODEPLUG_CHANNELS_MAX; }

uint16_t codeplug_name_check(const char *name)
{
	uint32_t h = 2166136261u;
	bool end = false;
	for (unsigned i = 0; i < CODEPLUG_NAME_LEN; i++) {
		uint8_t c = end ? 0u : (uint8_t)name[i];
		if (c == 0xFFu) {
			c = 0u;		// a record's padding: the name ends there
		}
		end = end || c == 0u;
		h = (h ^ c) * 16777619u;
	}
	return (uint16_t)(h ^ (h >> 16));
}

// A value's header into t: false when it is no tag (too short, kind 0 or 0xFF, a fallback field cut off)
static bool parse(const uint8_t *v, int len, codeplug_tag_t *t)
{
	if (len < (int)CODEPLUG_TAG_HDR || v[0] == 0u || v[0] == 0xFFu ||
	    ((v[4] & CODEPLUG_TAG_FALLBACK) != 0 && len < (int)CODEPLUG_TAG_HEAD_MAX)) {
		return false;
	}
	t->kind = v[0];
	t->system = v[1];
	t->check = rd16(&v[2]);
	t->flags = v[4];
	t->fb_chan = (t->flags & CODEPLUG_TAG_FALLBACK) != 0 ? rd16(&v[5]) : 0u;
	t->fb_check = (t->flags & CODEPLUG_TAG_FALLBACK) != 0 ? rd16(&v[7]) : 0u;
	t->len = (uint16_t)len;
	return true;
}

bool codeplug_tag_read(uint16_t number, codeplug_tag_t *t)
{
	uint8_t v[CODEPLUG_TAG_HEAD_MAX];
	return number_ok(number) && parse(v, codeplug_kv_get(tag_key(number), v, sizeof v), t);
}

bool codeplug_tag_live(const codeplug_tag_t *t, const char *name, uint8_t mode, bool rx_only)
{
	return t->check == codeplug_name_check(name) &&
	       ((t->flags & CODEPLUG_TAG_BASE_OWN) != 0 || (mode == RADIO_MODE_DMR && rx_only));
}

int codeplug_tag_params(uint16_t number, const channel_t *ch, uint8_t *buf, uint16_t cap)
{
	codeplug_tag_t t;
	if (ch->kind == CODEPLUG_KIND_NONE || !number_ok(number)) {
		return -1;
	}
	int len = codeplug_kv_get(tag_key(number), buf, (uint16_t)(cap + CODEPLUG_TAG_HEAD_MAX));
	if (!parse(buf, len, &t) || t.kind != ch->kind || t.check != codeplug_name_check(ch->name)) {
		return -1;
	}
	uint16_t at = codeplug_tag_params_at(&t);
	int n = len - (int)at;
	if (n < 0) {
		return -1;	// parse rules this out; GCC 15 with LTO can't see that and warns on the memmove
	}
	memmove(buf, buf + at, (size_t)(n < (int)cap ? n : (int)cap));
	return n;
}

bool codeplug_tag_write(uint16_t number, const char *name, const codeplug_tag_t *t, const uint8_t *params, uint16_t len)
{
	uint8_t v[CODEPLUG_TAG_HEAD_MAX + TAG_PARAMS_MAX];
	if (!number_ok(number) || t->kind == 0u || t->kind == 0xFFu || len > TAG_PARAMS_MAX) {
		return false;
	}
	v[0] = t->kind;
	v[1] = t->system;
	wr16(&v[2], codeplug_name_check(name));
	v[4] = t->flags;
	uint16_t at = CODEPLUG_TAG_HDR;
	if ((t->flags & CODEPLUG_TAG_FALLBACK) != 0) {
		wr16(&v[5], t->fb_chan);
		wr16(&v[7], t->fb_chan != 0 ? t->fb_check : 0u);
		at = CODEPLUG_TAG_HEAD_MAX;
	}
	if (len != 0) {
		memcpy(&v[at], params, len);
	}
	return codeplug_kv_set(tag_key(number), v, (uint16_t)(at + len));
}

static bool rewrite_checked(uint16_t number, uint16_t check, const char *name, const codeplug_tag_t *t, const uint8_t *params, uint16_t len)
{
	uint8_t v[CODEPLUG_TAG_HEAD_MAX + TAG_PARAMS_MAX];
	codeplug_tag_t old;
	if (!number_ok(number) || len > TAG_PARAMS_MAX ||
	    !parse(v, codeplug_kv_get(tag_key(number), v, CODEPLUG_TAG_HEAD_MAX), &old) || old.kind != t->kind ||
	    old.check != check) {
		return false;
	}
	uint16_t at = codeplug_tag_params_at(&old);
	v[1] = t->system;
	wr16(&v[2], codeplug_name_check(name));
	v[4] = (uint8_t)((old.flags & ~CODEPLUG_TAG_TX) | (t->flags & CODEPLUG_TAG_TX));
	if (len != 0) {
		memcpy(&v[at], params, len);
	}
	// From the front: a block longer than this firmware writes keeps its later bytes
	codeplug_kv_op_t op = { tag_key(number), (uint16_t)((at + len) | CODEPLUG_KV_HEAD), v };
	return codeplug_kv_write(&op, 1);
}

bool codeplug_tag_rewrite(uint16_t number, const char *name, const codeplug_tag_t *t, const uint8_t *params, uint16_t len)
{
	return rewrite_checked(number, codeplug_name_check(name), name, t, params, len);
}

// A stored tag's kind against the kind its channel reads as: the same, or another editor's tag read as unsupported
static bool kind_as(uint8_t stored, uint8_t read)
{
	return stored == read || read == CODEPLUG_KIND_OTHER;
}

bool codeplug_tag_put(uint16_t number, const char *name, const codeplug_tag_t *t, const uint8_t *params, uint16_t len)
{
	for (uint8_t i = 0; i < 2u; i++) {
		uint32_t faults = codeplug_read_faults();
		if (codeplug_tag_rewrite(number, name, t, params, len)) {
			return true;
		}
		if (codeplug_read_faults() == faults) {
			return codeplug_tag_write(number, name, t, params, len);
		}
	}
	return false;	// the tag there can't be read: a new one would drop its fallback and flags
}

bool codeplug_tag_copy(uint16_t from, uint16_t to, const channel_t *ch)
{
	uint8_t v[CODEPLUG_TAG_HEAD_MAX + TAG_PARAMS_MAX];
	char name[CODEPLUG_NAME_LEN + 1];
	codeplug_tag_t t;
	if (ch->kind == CODEPLUG_KIND_NONE || !number_ok(from) || !number_ok(to) || from == to || !codeplug_refresh() ||
	    !codeplug_channel_name(from, name)) {
		return false;
	}
	int len = codeplug_kv_get(tag_key(from), v, sizeof v);
	if (len > (int)sizeof v || !parse(v, len, &t) || !kind_as(t.kind, ch->kind) || t.check != codeplug_name_check(name)) {
		return false;
	}
	// A source whose record is a channel of its own: the copy was written as a stand-in (no tag followed it), so it
	// takes that record's mode, receive-only bit and bandwidth before the tag says so. Where that fails the copy's
	// tag says what its record is, a stand-in
	// (tried twice, for a read that failed once in the write; not one that fails on its own reads, which say nothing
	// about the record)
	uint32_t faults = codeplug_read_faults();
	if ((t.flags & CODEPLUG_TAG_BASE_OWN) != 0 && !codeplug_base_copy(from, to) && !codeplug_base_copy(from, to)) {
		if (codeplug_read_faults() != faults) {
			return false;
		}
		t.flags &= (uint8_t)~CODEPLUG_TAG_BASE_OWN;
	}
	v[1] = ch->system;
	wr16(&v[2], codeplug_name_check(ch->name));
	v[4] = (uint8_t)((t.flags & ~CODEPLUG_TAG_TX) | (ch->rx_only ? 0u : CODEPLUG_TAG_TX));
	// Twice at most, as after every record written: a read that failed once mustn't leave the copy without its tag
	return codeplug_kv_set(tag_key(to), v, (uint16_t)len) || codeplug_kv_set(tag_key(to), v, (uint16_t)len);
}

bool codeplug_tag_remove(uint16_t number)
{
	// Nothing stored, nothing to write: a codeplug without tags (or an area a later firmware wrote, never ours to
	// rewrite) still deletes its channels
	uint8_t b;
	bool gone = !number_ok(number);
	// Twice at most: the channel is written or gone by now, and a read that failed once mustn't leave its tag behind
	for (uint8_t i = 0; i < 2u && !gone; i++) {
		gone = codeplug_kv_get(tag_key(number), &b, 1) == CODEPLUG_ABSENT || codeplug_kv_remove(tag_key(number));
	}
	return gone;
}

// Another editor's layout (docs/spec/channel-modes.md 2.5). The Open25 web editor writes tags in this area with
// kind ids of its own: 5 AM receive (ours: DMR AES, whose block always starts with its algorithm 0x25), 6 YSF, 8 NXDN
// scrambler, 9 D-STAR, and on kind 4 its AES in byte 3 bit 0 (ours: the cipher, 1 the scrambler)
#define AES_ALG		0x25u
#define OTHER_PEEK	(CODEPLUG_TAG_HEAD_MAX + 4u)	// a tag's head and the first four bytes of its block

// An id that editor claims and our registry doesn't: a merge that gives one a row of ours drops it from the signs
static bool other_id(uint8_t kind)
{
	return (kind == 6u || kind == 8u || kind == 9u) && strcmp(codeplug_kind_name(kind), "?") == 0;
}

// Whether a stored value (v its first got bytes, n its length, t its header) is that editor's: a kind 5 whose block is
// shorter than ours or starts with neither our algorithm nor 0 (our editors' "no key", 00 00), one of its ids; with
// layout (its signs found) a kind 4 with byte 3 bit 0, its AES
static bool other_value(const codeplug_tag_t *t, const uint8_t *v, int n, int got, bool layout)
{
	int at = (int)codeplug_tag_params_at(t);
	if (t->kind == CODEPLUG_KIND_DMR_AES) {
		return n < at + 2 || got < at + 1 || (v[at] != AES_ALG && v[at] != 0u);
	}
	if (t->kind == CODEPLUG_KIND_NXDN) {
		return layout && n >= at + 4 && got >= at + 4 && (v[at + 3] & 1u) != 0;
	}
	return other_id(t->kind);
}

// Whether the area holds any tag, and that editor's signs, found once per change of codeplug_kv_serial(): a codeplug
// without tags pays no lookup per channel read. Under storage_lock
static uint8_t seen_serial;
static uint8_t any_state;	// 0 not looked, 1 none, 2 some, TAGS_UNREAD
#define TAGS_UNREAD	3u	// the walk failed: channels read as untagged, and a writer looks again
static uint16_t other_tags;	// tags of that editor's kinds (5 as other_value says, 6, 8, 9)
static bool other_keyring;	// its keyring header, found at the last index

void codeplug_tag_keyring(bool found)
{
	other_keyring = found;
}

static bool any_tag(void)
{
	uint8_t s = codeplug_kv_serial();
	if (any_state == TAGS_UNREAD && s == seen_serial) {
		codeplug_read_failed();		// what the caller reads now may lack a tag
	}
	if (any_state == 0 || s != seen_serial) {
		codeplug_kv_cursor_t c;
		codeplug_tag_t t;
		uint16_t key;
		uint8_t v[OTHER_PEEK];
		int n;
		any_state = 1u;
		other_tags = 0;
		codeplug_kv_begin(&c, CODEPLUG_KEY_CH_TAG, (uint16_t)(CODEPLUG_KEY_CH_TAG + CODEPLUG_CHANNELS_MAX - 1u));
		while ((n = codeplug_kv_next(&c, &key, v, sizeof v)) >= 0) {
			any_state = 2u;
			int got = n < (int)sizeof v ? n : (int)sizeof v;
			if (parse(v, n, &t) && other_value(&t, v, n, got, false) && other_tags < 0xFFFFu) {
				other_tags++;
			}
		}
		if (n == CODEPLUG_UNREAD) {
			any_state = TAGS_UNREAD;
		}
		seen_serial = s;
	}
	return any_state == 2u;
}

int codeplug_tag_look(uint16_t number)
{
	uint8_t b;
	int n = CODEPLUG_ABSENT;
	storage_lock();
	if (any_state == TAGS_UNREAD) {
		any_state = 0;
	}
	if (any_tag()) {
		n = number_ok(number) ? codeplug_kv_get(tag_key(number), &b, 1) : CODEPLUG_ABSENT;
	} else if (any_state == TAGS_UNREAD) {
		n = CODEPLUG_UNREAD;
	}
	storage_unlock();
	return n;
}

bool codeplug_tag_other_layout(uint16_t *tags)
{
	storage_lock();
	(void)any_tag();
	uint16_t n = other_tags;
	storage_unlock();
	if (tags != NULL) {
		*tags = n;
	}
	return n != 0 || other_keyring;
}

void codeplug_tag_apply(uint16_t number, channel_t *ch)
{
	uint8_t v[OTHER_PEEK];
	codeplug_tag_t t;
	if (!any_tag() || !number_ok(number)) {
		if (any_state == TAGS_UNREAD) {
			codeplug_read_failed();		// it may have one: who writes must not take it for a plain channel
		}
		return;
	}
	int n = codeplug_kv_get(tag_key(number), v, sizeof v);
	int got = n < (int)sizeof v ? n : (int)sizeof v;
	if (!parse(v, n, &t) || !codeplug_tag_live(&t, ch->name, ch->mode, ch->rx_only)) {
		return;
	}
	// That editor's channel reads as unsupported, never as the mode our id means: its AM is no AES channel, its NXDN
	// AES no scrambled one. Our "no key" block (00 00) stays AES without a key
	ch->kind = other_value(&t, v, n, got, other_tags != 0 || other_keyring) ? CODEPLUG_KIND_OTHER : t.kind;
	ch->system = t.system;
#if CONFIG_DMR_AES
	if (ch->kind == CODEPLUG_KIND_DMR_AES) {
		int at = (int)codeplug_tag_params_at(&t);
		ch->aes_ref = got >= at + 2 && v[at] == AES_ALG ? (uint16_t)(1u + v[at + 1]) : 0;
	}
#endif
	ch->rx_only = (t.flags & CODEPLUG_TAG_TX) == 0;
}

uint8_t codeplug_tag_before_write(uint16_t number, const channel_t *ch, bool in_use, const char *old_name,
				  codeplug_tag_t *t, bool *safe_shape)
{
	uint8_t action = CODEPLUG_TAG_W_NONE;
	uint32_t faults = codeplug_read_faults();
	bool tagged = codeplug_tag_look(number) >= 0 && codeplug_tag_read(number, t);
	*safe_shape = false;
	if (codeplug_read_faults() != faults) {
		return CODEPLUG_TAG_W_UNREAD;
	}
	if (tagged) {
		if (!in_use) {
			action = CODEPLUG_TAG_W_REMOVE;		// a free number's tag is no channel's: a new channel starts clean
		} else if (ch->kind != CODEPLUG_KIND_NONE && kind_as(t->kind, ch->kind) &&
			   t->check == codeplug_name_check(old_name)) {
			action = CODEPLUG_TAG_W_FOLLOW;
		} else if (t->check == codeplug_name_check(old_name) || t->check == codeplug_name_check(ch->name)) {
			action = CODEPLUG_TAG_W_REMOVE;		// this channel's, made plain, or one that would go live on it
		} else {
			action = CODEPLUG_TAG_W_KEEP;		// a stale tag: kept as found, never made live
		}
	}
	// A channel of a tagged kind keeps the base record every reader takes as harmless, also where its tag isn't (a
	// copy at another number): DMR, receive only
	*safe_shape = ch->kind != CODEPLUG_KIND_NONE &&
		      !(action == CODEPLUG_TAG_W_FOLLOW && (t->flags & CODEPLUG_TAG_BASE_OWN) != 0);
	return action;
}

static bool after_write(uint16_t number, const channel_t *ch, uint8_t action, const codeplug_tag_t *t)
{
#if CONFIG_DMR_AES
	if (ch->kind == CODEPLUG_KIND_DMR_AES && ch->aes_ref >= 1 && ch->aes_ref <= 256) {
		codeplug_tag_t aes = { .kind = ch->kind, .system = ch->system, .flags = ch->rx_only ? 0 : CODEPLUG_TAG_TX };
		uint8_t params[] = { 0x25, (uint8_t)(ch->aes_ref - 1) };
		if (action == CODEPLUG_TAG_W_FOLLOW)
			return rewrite_checked(number, t->check, ch->name, &aes, params, sizeof params);
		return codeplug_tag_write(number, ch->name, &aes, params, sizeof params);
	}
#endif
	if (action == CODEPLUG_TAG_W_REMOVE) {
		return codeplug_tag_remove(number);
	}
	if (action != CODEPLUG_TAG_W_FOLLOW) {
		return true;
	}
	// The header only, from the front: the fallback and the parameter block stay as stored
	uint8_t v[CODEPLUG_TAG_HDR];
	v[0] = t->kind;
	v[1] = ch->system;
	wr16(&v[2], codeplug_name_check(ch->name));
	v[4] = (uint8_t)((t->flags & ~CODEPLUG_TAG_TX) | (ch->rx_only ? 0u : CODEPLUG_TAG_TX));
	codeplug_kv_op_t op = { tag_key(number), (uint16_t)(CODEPLUG_TAG_HDR | CODEPLUG_KV_HEAD), v };
	return codeplug_kv_write(&op, 1);
}

bool codeplug_tag_after_write(uint16_t number, const channel_t *ch, uint8_t action, const codeplug_tag_t *t)
{
	// Twice at most: the record is written, and a read that failed once mustn't leave its tag as it was
	return after_write(number, ch, action, t) || after_write(number, ch, action, t);
}
