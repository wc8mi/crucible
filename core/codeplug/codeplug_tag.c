// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Channel tags (codeplug_tag.h, docs/spec/channel-modes.md 2). No kind's fields here: the parameter block is bytes
// for the kind's mode module
#include <string.h>
#include "codeplug/codeplug_tag.h"
#include "codeplug/codeplug_kv.h"
#include "storage/storage.h"

#define TAG_VALUE_MAX	CODEPLUG_TAG_VALUE_MAX
#define TAG_PARAMS_MAX	(TAG_VALUE_MAX - CODEPLUG_TAG_HEAD_MAX)	// the longest parameter block this firmware writes (it reads and keeps any length)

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

cp_got_t codeplug_tag_read(uint16_t number, codeplug_tag_t *t)
{
	uint8_t v[CODEPLUG_TAG_HEAD_MAX];
	if (!number_ok(number)) {
		return cp_not_there();
	}
	cp_got_t len = codeplug_kv_get(tag_key(number), v, sizeof v);
	return !cp_good(len) ? len : parse(v, cp_value(len), t) ? cp_got(0) : cp_not_there();
}

bool codeplug_tag_live(const codeplug_tag_t *t, const char *name, uint8_t mode, bool rx_only)
{
	return t->check == codeplug_name_check(name) &&
	       ((t->flags & CODEPLUG_TAG_BASE_OWN) != 0 || (mode == RADIO_MODE_DMR && rx_only));
}

cp_got_t codeplug_tag_params(uint16_t number, const channel_t *ch, uint8_t *buf, uint16_t cap)
{
	codeplug_tag_t t;
	if (ch->kind == CODEPLUG_KIND_NONE || !number_ok(number)) {
		return cp_not_there();
	}
	cp_got_t len = codeplug_kv_get(tag_key(number), buf, (uint16_t)(cap + CODEPLUG_TAG_HEAD_MAX));
	if (!cp_good(len)) {
		return len;
	}
	if (!parse(buf, cp_value(len), &t) || t.kind != ch->kind || t.check != codeplug_name_check(ch->name)) {
		return cp_not_there();
	}
	uint16_t at = codeplug_tag_params_at(&t);
	int n = cp_value(len) - (int)at;
	if (n < 0) {
		return cp_not_there();	// parse rules this out; GCC 15 with LTO can't see that and warns on the memmove
	}
	memmove(buf, buf + at, (size_t)(n < (int)cap ? n : (int)cap));
	return cp_got(n);
}

// A whole value into v: its length, 0 when it can't be stored
static uint16_t build(uint8_t v[TAG_VALUE_MAX], const char *name, const codeplug_tag_t *t, const uint8_t *params, uint16_t len)
{
	if (t->kind == 0u || t->kind == 0xFFu || len > TAG_PARAMS_MAX) {
		return 0;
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
	return (uint16_t)(at + len);
}

cp_put_t codeplug_tag_write(uint16_t number, const char *name, const codeplug_tag_t *t, const uint8_t *params, uint16_t len)
{
	uint8_t v[TAG_VALUE_MAX];
	uint16_t n = number_ok(number) ? build(v, name, t, params, len) : 0;
	return n != 0 ? codeplug_kv_set(tag_key(number), v, n) : cp_put(CP_REFUSED);
}

// A stored tag's kind against the kind its channel reads as: the same, or another editor's tag read as unsupported
static bool kind_as(uint8_t stored, uint8_t read)
{
	return stored == read || read == CODEPLUG_KIND_OTHER;
}

cp_put_t codeplug_tag_remove(uint16_t number)
{
	// Nothing stored, nothing to write: a codeplug without tags (or an area a later firmware wrote, never ours to
	// rewrite) still deletes its channels
	uint8_t b;
	if (!number_ok(number)) {
		return cp_put(CP_DONE);
	}
	cp_got_t g = codeplug_kv_get(tag_key(number), &b, 1);
	return cp_good(g) ? codeplug_kv_remove(tag_key(number)) : cp_put(cp_is_unread(g) ? CP_UNREAD : CP_DONE);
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
// without tags pays no lookup per channel read. A walk that couldn't read the area to its end is walked again at the
// next use. Under storage_lock
static uint8_t seen_serial;
static uint8_t any_state;	// 0 not looked or not read, 1 none, 2 some
static uint16_t other_tags;	// tags of that editor's kinds (5 as other_value says, 6, 8, 9)

static cp_got_t any_tag(void)
{
	uint8_t s = codeplug_kv_serial();
	if (any_state == 0 || s != seen_serial) {
		codeplug_kv_cursor_t c;
		codeplug_tag_t t;
		uint16_t key;
		uint8_t v[OTHER_PEEK];
		cp_got_t g;
		bool some = false;
		any_state = 0;
		other_tags = 0;
		codeplug_kv_begin(&c, CODEPLUG_KEY_CH_TAG, (uint16_t)(CODEPLUG_KEY_CH_TAG + CODEPLUG_CHANNELS_MAX - 1u));
		while (cp_good(g = codeplug_kv_next(&c, &key, v, sizeof v))) {
			int n = cp_value(g);
			some = true;
			int got = n < (int)sizeof v ? n : (int)sizeof v;
			if (parse(v, n, &t) && other_value(&t, v, n, got, false) && other_tags < 0xFFFFu) {
				other_tags++;
			}
		}
		if (cp_is_unread(g)) {
			return g;
		}
		any_state = some ? 2u : 1u;
		seen_serial = s;
	}
	return cp_got(any_state == 2u);
}

cp_got_t codeplug_tag_any(void)
{
	return any_tag();
}

cp_got_t codeplug_tag_stored(uint16_t number)
{
	uint8_t b;
	cp_got_t any = any_tag();
	return !cp_good(any) ? any : cp_value(any) == 0 ? cp_not_there() : codeplug_kv_get(tag_key(number), &b, 1);
}

// Whether the codeplug shows that editor's signs. One sign found is enough, whatever else couldn't be read
static cp_got_t other_layout(void)
{
	cp_got_t any = any_tag();
	if (other_tags != 0) {
		return cp_got(1);
	}
	cp_got_t ring = codeplug_other_keyring();
	return cp_good(ring) && cp_value(ring) != 0 ? ring : cp_good(any) ? ring : any;
}

cp_got_t codeplug_tag_other_layout(uint16_t *tags)
{
	storage_lock();
	cp_got_t g = other_layout();
	if (tags != NULL) {
		*tags = other_tags;
	}
	storage_unlock();
	return g;
}

void codeplug_tag_apply(uint16_t number, channel_t *ch)
{
	uint8_t v[OTHER_PEEK];
	codeplug_tag_t t;
	cp_got_t any = any_tag();
	if (!number_ok(number) || (cp_good(any) && cp_value(any) == 0)) {
		return;
	}
	cp_got_t len = codeplug_kv_get(tag_key(number), v, sizeof v);
	if (!cp_good(len)) {
		ch->tag_unread = cp_is_unread(len);	// it may be of a kind: read as its record says, never written back
		return;
	}
	int n = cp_value(len);
	int got = n < (int)sizeof v ? n : (int)sizeof v;
	if (!parse(v, n, &t) || !codeplug_tag_live(&t, ch->name, ch->mode, ch->rx_only)) {
		return;
	}
	// That editor's channel reads as unsupported, never as the mode our id means: its AM is no AES channel, its NXDN
	// AES no scrambled one. Our "no key" block (00 00) stays AES without a key. Only a value both layouts have needs
	// the signs, and while they can't be read it is unsupported too
	bool other = other_value(&t, v, n, got, false);
	if (!other && other_value(&t, v, n, got, true)) {
		cp_got_t layout = other_layout();
		ch->tag_unread = cp_is_unread(layout);
		other = cp_is_unread(layout) || (cp_good(layout) && cp_value(layout) != 0);
	}
	ch->kind = other ? CODEPLUG_KIND_OTHER : t.kind;
	ch->system = t.system;
#if CONFIG_DMR_AES
	if (ch->kind == CODEPLUG_KIND_DMR_AES) {
		int at = (int)codeplug_tag_params_at(&t);
		ch->aes_ref = got >= at + 2 && v[at] == AES_ALG ? (uint16_t)(1u + v[at + 1]) : 0;
	}
#endif
	ch->rx_only = (t.flags & CODEPLUG_TAG_TX) == 0;
}

// The stored header takes ch's name, system and transmit allowed. Its other flags stay as found
static void follow(uint8_t *v, const codeplug_tag_t *t, const channel_t *ch, uint8_t system, bool tx)
{
	v[1] = system;
	wr16(&v[2], codeplug_name_check(ch->name));
	v[4] = (uint8_t)((t->flags & ~CODEPLUG_TAG_TX) | (tx ? CODEPLUG_TAG_TX : 0u));
}

// len bytes of params over the stored tag t, whose first bytes are in p->v: from the front, so a block longer than
// this firmware writes keeps its later bytes
static bool over_stored(codeplug_tag_plan_t *p, const codeplug_tag_t *t, const uint8_t *params, uint16_t len)
{
	uint16_t at = codeplug_tag_params_at(t);
	if (len > TAG_PARAMS_MAX) {
		return false;
	}
	if (len != 0) {
		memcpy(&p->v[at], params, len);
		p->len = (uint16_t)(at + len);
	} else {
		p->len = CODEPLUG_TAG_HDR;	// the header only: the fallback and the parameter block stay as stored
	}
	p->len |= CODEPLUG_KV_HEAD;
	return true;
}

cp_put_t codeplug_tag_plan(codeplug_tag_plan_t *p, uint16_t number, const channel_t *ch, const char *old_name,
			   const codeplug_tag_from_t *from)
{
	_Static_assert(sizeof p->v == TAG_VALUE_MAX, "a plan holds the longest value written");
	codeplug_tag_t t;
	const uint16_t now = codeplug_name_check(ch->name);
	const uint16_t was = old_name != NULL ? codeplug_name_check(old_name) : 0u;
	memset(p, 0, sizeof *p);
	cp_got_t any = any_tag();
	if (cp_is_unread(any)) {
		return cp_put(CP_UNREAD);
	}
	bool stored = false;
	if (cp_value(any) != 0) {
		cp_got_t len = codeplug_kv_get(tag_key(number), p->v, CODEPLUG_TAG_HEAD_MAX);
		if (cp_is_unread(len)) {
			return cp_put(CP_UNREAD);
		}
		stored = cp_good(len) && parse(p->v, cp_value(len), &t);
	}
	const bool live_name = stored && old_name != NULL && t.check == was;
	const bool was_own = live_name && (t.flags & CODEPLUG_TAG_BASE_OWN) != 0;
	// This channel's tag. One of the kind under the new name is it too: a cut between the tag and the record left it
	const bool ours = live_name || (stored && old_name != NULL && t.check == now);
	uint8_t flags = 0;
	if (from != NULL && from->number != 0) {
		// A copy: the source's tag, byte for byte but for what the channel gives. Its value must fit whole
		cp_got_t len = codeplug_kv_get(tag_key(from->number), p->v, sizeof p->v);
		codeplug_tag_t s;
		if (!cp_good(len)) {
			return cp_stop(len);
		}
		if (cp_value(len) > (int)sizeof p->v || !parse(p->v, cp_value(len), &s) || !kind_as(s.kind, ch->kind) ||
		    s.check != codeplug_name_check(from->name)) {
			return cp_put(CP_NOT_THERE);
		}
		follow(p->v, &s, ch, ch->system, !ch->rx_only);
		p->len = (uint16_t)cp_value(len);
		p->act = CODEPLUG_TAG_P_WRITE;
		flags = s.flags;
	} else if (from != NULL) {
		// A mode's own fields: over this channel's tag of that kind, else a new tag
		p->act = CODEPLUG_TAG_P_WRITE;
		if (ours && t.kind == from->tag->kind) {
			follow(p->v, &t, ch, from->tag->system, (from->tag->flags & CODEPLUG_TAG_TX) != 0);
			if (!over_stored(p, &t, from->params, from->len)) {
				return cp_put(CP_REFUSED);
			}
			flags = t.flags;
		} else {
			p->len = build(p->v, ch->name, from->tag, from->params, from->len);
			if (p->len == 0) {
				return cp_put(CP_REFUSED);
			}
			flags = from->tag->flags;
		}
	} else {
		const uint8_t *params = NULL;
		uint16_t len = 0;
#if CONFIG_DMR_AES
		const uint8_t aes[] = { AES_ALG, (uint8_t)(ch->aes_ref - 1u) };
		if (ch->kind == CODEPLUG_KIND_DMR_AES && ch->aes_ref >= 1u && ch->aes_ref <= 256u) {
			params = aes;
			len = sizeof aes;
		}
#endif
		if (ours && ch->kind != CODEPLUG_KIND_NONE && kind_as(t.kind, ch->kind)) {
			follow(p->v, &t, ch, ch->system, !ch->rx_only);
			(void)over_stored(p, &t, params, len);
			p->act = CODEPLUG_TAG_P_WRITE;
			flags = t.flags;
		} else if (len != 0) {
			codeplug_tag_t n = { .kind = ch->kind, .system = ch->system, .flags = ch->rx_only ? 0u : CODEPLUG_TAG_TX };
			p->len = build(p->v, ch->name, &n, params, len);
			p->act = CODEPLUG_TAG_P_WRITE;
		} else if (stored && (old_name == NULL || ours)) {
			// A free number's tag is no channel's: a new channel starts clean. This channel's, made plain, goes too, and
			// one that would go live on it. Any other is stale: kept as found, never made live
			p->act = CODEPLUG_TAG_P_REMOVE;
		}
	}
	p->base_own = p->act == CODEPLUG_TAG_P_WRITE && (flags & CODEPLUG_TAG_BASE_OWN) != 0;
	p->loses_own = was_own && !(p->base_own && now == was) && p->act != CODEPLUG_TAG_P_NONE;
	return cp_put(CP_DONE);
}

cp_put_t codeplug_tag_carry_out(const codeplug_tag_plan_t *p, uint16_t number)
{
	switch (p->act) {
	case CODEPLUG_TAG_P_REMOVE: return codeplug_kv_remove(tag_key(number));
	case CODEPLUG_TAG_P_WRITE: {
		codeplug_kv_op_t op = { tag_key(number), p->len, p->v };
		return codeplug_kv_write(&op, 1);
	}
	default: return cp_put(CP_DONE);
	}
}
