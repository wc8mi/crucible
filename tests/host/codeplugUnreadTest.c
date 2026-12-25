// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A codeplug the radio cannot read in part. Every edit runs once for each of its flash reads, with that one read
// failing, and once with every read from there on failing, the reads inside a save too. The rule: yes means the codeplug
// is as the edit without a fault leaves it; "nothing changed" means it is as it was; "not saved" means one of the two, or
// the one half done state the edit is allowed, by name. The same edit works once reads work again, with a restart and
// without one. The same again with the fault while the codeplug is found at start. "./codeplugUnreadTest all" runs every
// fault, without it every STEP-th
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_keys.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_tag.h"
#include "codeplug/zone_edit.h"
#include "codeplug/zone_import.h"
#include "settings/settings.h"
#include "sim/sim_flash.h"

#include "storage/storage.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define FLASH_SIZE	0x200000u
#define EE		0x000000u
#define FL		0x020000u
#define ZONE_SLOT(s)	(EE + 0x8030u + (s) * 0xB0u)

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = 0x19000u,
	.openfw_eeprom = EE, .openfw_flash = FL, .openfw_end = FLASH_SIZE,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
};
static band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };
static hal_flash_t flash;
const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 5, .flash = &flash };

static bool t_replace(uint32_t addr, const void *data)
{
	memcpy(&sim_flash_data[addr], data, STORAGE_SECTOR);
	return true;
}

// The flash the edits work on ends here; what is past it is never written
#define USED		0x120000u
static uint8_t before[USED];
static settings_zs_import_t imports[SETTINGS_ZS_IMPORTS], imports0[SETTINGS_ZS_IMPORTS];
static uint8_t rec_zone[ZS_RECORD_MAX];
static int len_zone;

static channel_t make(const char *name, uint32_t hz)
{
	channel_t c;

	memset(&c, 0, sizeof(c));
	strncpy(c.name, name, CODEPLUG_NAME_LEN);
	c.rx_hz = c.tx_hz = hz;
	c.mode = RADIO_MODE_FM;
	c.bw = RADIO_BW_12K5;
	c.power = CODEPLUG_POWER_DEFAULT;
	c.color_code = 1;
	c.timeslot = 1;
	return c;
}

static zone_t zone_of(const char *name, const uint16_t *ch, uint16_t n)
{
	zone_t z;

	memset(&z, 0, sizeof(z));
	strncpy(z.name, name, CODEPLUG_NAME_LEN);
	for (uint16_t i = 0; i < n; i++) {
		z.channels[z.count++] = ch[i];
	}
	return z;
}

static int record(uint8_t *out, uint8_t flags, const char *name, const char *second)
{
	zsWriter_t w;
	zsContact_t c;
	zsChannel_t z;

	memset(&c, 0, sizeof(c));
	zsWriterBegin(&w, out, ZS_RECORD_MAX, 77, flags, name);
	strcpy(c.name, "World");
	c.id = 91;
	c.type = ZS_CONTACT_GROUP;
	zsWriterContact(&w, &c);
	for (int i = 0; i < ((flags & ZS_FLAG_CHANNEL) ? 1 : 2); i++) {
		memset(&z, 0, sizeof(z));
		strcpy(z.name, i == 0 ? "Shared 1" : second);
		z.rxHz = 441000000u + (uint32_t)i * 1000000u;
		z.dmr = i == 0;
		z.colorCode = 1;
		z.timeslot = 1;
		z.contact = i == 0;
		z.power = ZS_POWER_HIGH;
		zsWriterChannel(&w, &z);
	}
	int n = zsWriterEnd(&w);

	CHECK(n > 0);
	return n;
}

static void start(void)
{
	CHECK(storage_init());
	settings_init();
	codeplug_reload();
}

// Channels 1-12 and 200 (another bitmap bank), 7 and 12 with a tag, four zones, a priority channel, contacts, a list,
// keys, and a zone taken from another radio whose second channel zone 1 also holds
static void build(void)
{
	start();
	zone_import_result_t r;
	channel_t c;
	contact_t ct;
	char name[CODEPLUG_NAME_LEN + 1];

	for (uint16_t i = 1; i <= 12; i++) {
		snprintf(name, sizeof(name), "Channel %u", (unsigned)i);
		c = make(name, 145000000u + i * 25000u);
		if (i == 7 || i == 12) {
			c.mode = RADIO_MODE_DMR;
			c.rx_only = true;
		}
		CHECK(cp_done(codeplug_set_channel(i, &c)));
	}
	c = make("Far bank", 446000000);
	CHECK(cp_done(codeplug_set_channel(200, &c)));
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_P25, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };
	CHECK(cp_done(codeplug_tag_write(7, "Channel 7", &t, (const uint8_t *)"\x93\x02\x01", 3)));
	t.flags |= CODEPLUG_TAG_BASE_OWN;
	CHECK(cp_done(codeplug_tag_write(12, "Channel 12", &t, (const uint8_t *)"\x93\x02\x02", 3)));
	for (uint16_t i = 0; i < 4; i++) {
		snprintf(name, sizeof(name), "Zone %u", (unsigned)i);
		zone_t z = zone_of(name, (const uint16_t[]){ (uint16_t)(1u + i), 7, (uint16_t)(8u + i), 200 }, 4);

		z.priority = i == 2 ? 7 : 0;
		CHECK(cp_done(codeplug_set_zone(i, &z)));
	}
	memset(&ct, 0, sizeof(ct));
	strcpy(ct.name, "Local");
	ct.id = 9;
	CHECK(cp_done(codeplug_set_contact(1, &ct)));
	strcpy(ct.name, "Bob");
	ct.id = 9997001;
	ct.type = CONTACT_PRIVATE;
	CHECK(cp_done(codeplug_set_contact(2, &ct)));
	CHECK(cp_done(codeplug_set_radio_name("Tester")));
	CHECK(cp_done(codeplug_set_dmr_id(9997000)));
	CHECK(cp_done(codeplug_set_boot_text("One", "Two")));
	CHECK(cp_done(codeplug_kv_set_u32(0x0101, 3)));
	CHECK(cp_done(codeplug_kv_set_u32(0x0102, 4)));

	len_zone = record(rec_zone, 0, "Club", "Shared 2");
	memset(imports, 0, sizeof(imports));
	CHECK(zone_import_zone(rec_zone, len_zone, 5, imports, &r) == ZI_OK && r.channels == 2 && r.zone == 4);
	zone_t z;
	CHECK(cp_good(codeplug_zone(4, &z)));
	CHECK(zone_edit_insert(1, 0, z.channels[1]) == ZONE_EDIT_OK);	// the user has it in a zone of their own too
	memcpy(imports0, imports, sizeof(imports));
	settings_flush();
	memcpy(before, sim_flash_data, USED);
}

// --- The edits: each answers yes, no with nothing changed, or not saved ---

typedef enum { YES, NOTHING, NOT_SAVED } said_t;

static said_t put(cp_put_t p)
{
	return cp_done(p) ? YES : cp_code(p) == CP_NOT_SAVED ? NOT_SAVED : NOTHING;
}

static said_t zone_said(zone_edit_result_t r)
{
	return r == ZONE_EDIT_OK ? YES : r == ZONE_EDIT_FAILED ? NOT_SAVED : NOTHING;
}

static said_t zone_op(zone_op_kind_t kind, uint16_t zone, uint16_t pos, uint16_t channel, int dir, const char *name,
		    uint16_t from, const channel_t *ch)
{
	zone_op_t op;
	uint16_t at;

	memset(&op, 0, sizeof(op));
	op.kind = (uint8_t)kind;
	op.zone = zone;
	op.pos = pos;
	op.channel = channel;
	op.dir = (int8_t)dir;
	op.from = from;
	if (name != NULL) {
		strcpy(op.name, name);
	}
	if (ch != NULL) {
		op.ch = *ch;
	}
	return zone_said(zone_edit_apply(&op, &at));
}

static said_t e_insert(void) { return zone_op(ZONE_OP_INSERT, 0, 1, 10, 0, NULL, 0, NULL); }
static said_t e_insert_prio(void) { return zone_op(ZONE_OP_INSERT, 2, 0, 11, 0, NULL, 0, NULL); }
static said_t e_remove(void) { return zone_op(ZONE_OP_REMOVE, 1, 1, 0, 0, NULL, 0, NULL); }
static said_t e_move(void) { return zone_op(ZONE_OP_MOVE, 2, 0, 0, 1, NULL, 0, NULL); }
static said_t e_rename(void) { return zone_op(ZONE_OP_RENAME, 3, 0, 0, 0, "Other", 0, NULL); }
static said_t e_copy(void) { return zone_op(ZONE_OP_COPY, 2, 0, 0, 0, NULL, 0, NULL); }
static said_t e_delete(void) { return zone_op(ZONE_OP_DELETE, 0, 0, 0, 0, NULL, 0, NULL); }
static said_t e_delete_prio(void) { return zone_op(ZONE_OP_DELETE, 2, 0, 0, 0, NULL, 0, NULL); }
static said_t e_new(void) { return zone_op(ZONE_OP_NEW, 0, 0, 0, 0, "Brand new", 0, NULL); }
static said_t e_prio(void) { return zone_op(ZONE_OP_PRIORITY, 1, 0, 7, 1, NULL, 0, NULL); }
static said_t e_prio_off(void) { return zone_op(ZONE_OP_PRIORITY, 2, 0, 7, 0, NULL, 0, NULL); }
static said_t e_create(void)
{
	zone_t z = zone_of("Created", (const uint16_t[]){ 3, 200 }, 2);
	uint16_t at;

	return zone_said(zone_edit_create(&z, &at));
}
// The number a new channel takes, as the form looks for one each time it opens
static uint16_t a_free_one(void) { return codeplug_channel_used(30) ? 31 : 30; }
static said_t e_add_new(void)
{
	channel_t c = make("Added", 446500000);

	return zone_op(ZONE_OP_ADD_NEW, 0, 1, a_free_one(), 0, NULL, 0, &c);
}
// A copy of a channel with a tag, as the channel form writes it
static channel_t like(uint16_t from, const char *name)
{
	channel_t c = make(name, 145000000u + from * 25000u);

	c.mode = RADIO_MODE_DMR;
	c.kind = CODEPLUG_KIND_P25;
	c.system = CODEPLUG_SYSTEM_NONE;
	return c;
}
static said_t e_add_like(void)
{
	channel_t c = like(12, "Added P25");

	return zone_op(ZONE_OP_ADD_NEW, 0, 1, a_free_one(), 0, NULL, 12, &c);
}
static said_t e_ch_plain(void)
{
	channel_t c = make("Renamed", 145600000);

	return put(codeplug_set_channel(3, &c));
}
static said_t e_ch_far(void)
{
	channel_t c = make("Renamed far", 146600000);

	return put(codeplug_set_channel(200, &c));
}
static said_t e_ch_new(void)
{
	channel_t c = make("New one", 145600000);

	return put(codeplug_set_channel(201, &c));
}
static said_t e_ch_tag(void)
{
	channel_t c = like(7, "Renamed P25");

	return put(codeplug_set_channel(7, &c));
}
static said_t e_ch_untag(void)
{
	channel_t c = make("Plain now", 145600000);

	return put(codeplug_set_channel(12, &c));
}
static said_t e_ch_delete(void) { return put(codeplug_delete_channel(200)); }
static said_t e_ch_delete_tag(void) { return put(codeplug_delete_channel(7)); }
static said_t e_zone_set(void)
{
	zone_t z = zone_of("Set", (const uint16_t[]){ 7, 9 }, 2);

	z.priority = 9;	// not in the zone before
	return put(codeplug_set_zone(2, &z));
}
static said_t e_zone_append(void)
{
	zone_t z = zone_of("Appended", (const uint16_t[]){ 7, 9 }, 2);

	cp_got_t n = codeplug_zones_known();	// as every editor asks before it adds one

	return cp_good(n) ? put(codeplug_set_zone((uint16_t)cp_value(n), &z)) : NOTHING;
}
static said_t e_zone_delete(void) { return put(codeplug_delete_zone(1)); }
static said_t e_contact(void)
{
	contact_t c;

	memset(&c, 0, sizeof(c));
	strcpy(c.name, "Someone");
	c.id = 9997002;
	return put(codeplug_set_contact(3, &c));
}
static said_t e_contact_edit(void)
{
	contact_t c;

	memset(&c, 0, sizeof(c));
	strcpy(c.name, "Robert");
	c.id = 9997001;
	c.type = CONTACT_PRIVATE;
	return put(codeplug_set_contact(2, &c));
}
static said_t e_contact_delete(void) { return put(codeplug_delete_contact(1)); }
static said_t e_list(void)
{
	listen_list_t l;

	memset(&l, 0, sizeof(l));
	strcpy(l.name, "List");
	l.count = 1;
	l.contacts[0] = 1;
	return put(codeplug_set_listen_list(1, &l));
}
static said_t e_quick(void)
{
	uint16_t k[CODEPLUG_QUICK_KEYS] = { 1, 2 };

	return put(codeplug_set_quick_keys(k));
}
static said_t e_boot(void) { return put(codeplug_set_boot_text("Three", "Four")); }
static said_t e_name(void) { return put(codeplug_set_radio_name("Renamed")); }
static said_t e_id(void) { return put(codeplug_set_dmr_id(9997003)); }
// Channel 9 takes the mode of a channel with a tag, whose base record is or is not its own
static said_t e_tag_copy(void)
{
	channel_t c = like(7, "Channel 9");

	return put(codeplug_set_channel_copy(9, &c, 7));
}
static said_t e_tag_copy_own(void)
{
	channel_t c = like(12, "Channel 9");

	return put(codeplug_set_channel_copy(9, &c, 12));
}
// Save as new, with the source's tag
static said_t e_ch_copy(void)
{
	channel_t c = like(7, "Copy of 7");

	return put(codeplug_set_channel_copy(a_free_one(), &c, 7));
}
// A mode's save, as its module writes the parameter block
static said_t e_tag_save(void)
{
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_P25, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };
	channel_t c = like(12, "Channel 12");

	return put(codeplug_set_channel_tag(12, &c, &t, (const uint8_t *)"\x94", 1));
}
static said_t e_tag_remove(void) { return put(codeplug_tag_remove(7)); }

typedef struct {
	uint32_t a, b;
} pair_t;
static const codeplug_key_row_t rows[] = {
	CODEPLUG_KEY_ROW(0x0101, CODEPLUG_T_UINT, true, pair_t, a, 0, 100),
	CODEPLUG_KEY_ROW(0x0102, CODEPLUG_T_UINT, true, pair_t, b, 0, 100),
};
static said_t e_keys(void) { return put(codeplug_keys_store(rows, 2, &(pair_t){ 3, 4 }, &(pair_t){ 9, 4 })); }
static said_t e_key_record(void) { return put(codeplug_keys_store_record(0x0102, "\x04", "\x07", 1)); }

// What "not saved" may leave besides the codeplug as it was and the edit done (docs/spec/codeplug-settings.md 4.1)
typedef enum {
	WHOLE,		// nothing else
	STAND_IN,	// the channel edited can't transmit until it is saved again
	NEW_MODE,	// the channel edited, its name kept, has the new mode with its old frequencies
	COMPLETE,	// the new channel is whole, in All channels and in no zone
	PRIORITY,	// the zone's new priority channel with the old list, or none
} half_t;

typedef struct {
	const char *name;
	said_t (*run)(void);
	half_t half;
	uint16_t of;	// the channel or the zone
} edit_t;
#define E(f)		{ #f, f, WHOLE, 0 }
#define H(f, h, n)	{ #f, f, h, n }
static const edit_t edits[] = {
	E(e_insert), E(e_insert_prio), E(e_remove), E(e_move), E(e_rename), E(e_copy), E(e_delete), E(e_delete_prio),
	E(e_new), E(e_create), E(e_prio), E(e_prio_off), H(e_add_new, COMPLETE, 30), H(e_add_like, COMPLETE, 30), E(e_ch_plain), E(e_ch_far),
	E(e_ch_new), H(e_ch_tag, STAND_IN, 7), H(e_ch_untag, STAND_IN, 12), E(e_ch_delete), E(e_ch_delete_tag), H(e_zone_set, PRIORITY, 2), E(e_zone_append),
	E(e_zone_delete), E(e_contact), E(e_contact_edit), E(e_contact_delete), E(e_list), E(e_quick), E(e_boot),
	E(e_name), E(e_id), E(e_tag_copy), H(e_tag_copy_own, NEW_MODE, 9), E(e_ch_copy), E(e_tag_save), E(e_tag_remove), E(e_keys),
	E(e_key_record), 
};
#define EDITS	(sizeof(edits) / sizeof(edits[0]))

// --- What the codeplug says ---

static uint32_t mix(uint32_t h, const void *p, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
	}
	return h;
}

// Each thing the codeplug has, by itself: what an edit leaves behind is told from what it lost
typedef struct {
	uint32_t channel[CODEPLUG_CHANNELS_MAX + 1u];	// its name, frequencies and the rest of its record, 0 none
	uint32_t mode[CODEPLUG_CHANNELS_MAX + 1u];	// the kind, the system and the mode's block
	bool transmits[CODEPLUG_CHANNELS_MAX + 1u];
	uint16_t zones, keys;
	struct {
		char name[CODEPLUG_NAME_LEN + 1];
		uint32_t is;
		uint16_t prio;
	} zone[CODEPLUG_ZONES_MAX];
	struct {
		uint16_t key;
		uint32_t is;
	} key[128];
	uint32_t rest;
	uint32_t unread;	// answers short of what is stored
} says_t;

static void channels_say(says_t *s)
{
	for (uint16_t i = 1; i <= CODEPLUG_CHANNELS_MAX; i++) {
		channel_t c;

		memset(&c, 0, sizeof(c));
		if (cp_good(codeplug_channel(i, &c))) {
			uint32_t h = mix(2166136261u, c.name, CODEPLUG_NAME_LEN);

			h = mix(h, &c.rx_hz, sizeof(c.rx_hz));
			h = mix(h, &c.tx_hz, sizeof(c.tx_hz));
			uint8_t b[] = { c.mode, c.bw, c.power, c.timeslot, c.color_code };

			h = mix(h, b, sizeof(b));
			h = mix(h, &c.contact, sizeof(c.contact));
			uint32_t m = mix(2166136261u, (uint8_t[]){ c.kind, c.system }, 2);

			if (c.kind != CODEPLUG_KIND_NONE) {
				uint8_t block[16 + CODEPLUG_TAG_HEAD_MAX];
				cp_got_t len = codeplug_tag_params(i, &c, block, 16);

				CHECK(cp_good(len));
				m = mix(m, block, cp_good(len) ? (unsigned)cp_value(len) : 0);
			}
			s->channel[i] = h | 1u;
			s->mode[i] = m;
			s->transmits[i] = !c.rx_only;
		}
	}
}

static void zones_say(says_t *s)
{
	zone_t z;

	s->zones = codeplug_zone_count();
	for (uint16_t i = 0; i < s->zones && i < CODEPLUG_ZONES_MAX; i++) {
		memset(&z, 0, sizeof(z));
		if (cp_good(codeplug_zone(i, &z))) {
			strcpy(s->zone[i].name, z.name);
			s->zone[i].is = mix(2166136261u, z.channels, z.count * 2u);
			s->zone[i].prio = z.priority;
		}
	}
}

static const says_t *says(says_t *s)
{
	contact_t c;
	listen_list_t l;
	uint16_t q[CODEPLUG_QUICK_KEYS] = { 0 };
	char a[CODEPLUG_NAME_LEN + 1] = "", b[CODEPLUG_NAME_LEN + 1] = "";

	memset(s, 0, sizeof(*s));
	channels_say(s);
	zones_say(s);
	s->rest = 2166136261u;
	for (uint16_t i = 1; i <= 8; i++) {
		if (cp_good(codeplug_contact(i, &c))) {
			s->rest = mix(s->rest, &i, 2);
			s->rest = mix(s->rest, c.name, CODEPLUG_NAME_LEN);
			s->rest = mix(s->rest, &c.id, sizeof(c.id));
		}
		memset(&l, 0, sizeof(l));
		if (cp_good(codeplug_listen_list(i, &l))) {
			s->rest = mix(s->rest, l.name, CODEPLUG_NAME_LEN);
			s->rest = mix(s->rest, l.contacts, l.count * 2u);
		}
	}
	s->unread += cp_is_unread(codeplug_quick_keys(q));
	s->rest = mix(s->rest, q, sizeof(q));
	s->unread += cp_is_unread(codeplug_boot_text(a, b));
	s->rest = mix(mix(s->rest, a, (unsigned)strlen(a)), b, (unsigned)strlen(b));
	s->unread += cp_is_unread(codeplug_radio_name(a));
	s->rest = mix(s->rest, a, (unsigned)strlen(a));
	s->rest = mix(s->rest, &(uint32_t){ (uint32_t)unread_as_none(codeplug_dmr_id()) }, 4);

	codeplug_kv_cursor_t cur;
	uint16_t key;
	uint8_t v[64];
	cp_got_t n;

	codeplug_kv_begin(&cur, 1, 0xFFFE);
	while (cp_good(n = codeplug_kv_next(&cur, &key, v, sizeof(v)))) {
		// The zones say their priority themselves; the key of a slot with no zone is nobody's
		// So do the channels with a tag; one at a number with no channel is removed by the next channel there
		if ((key < CODEPLUG_KEY_ZONE_PRIO || key >= CODEPLUG_KEY_ZONE_PRIO + CODEPLUG_ZONES_MAX) &&
		    (key < CODEPLUG_KEY_CH_TAG || key >= CODEPLUG_KEY_CH_TAG + CODEPLUG_CHANNELS_MAX) &&
		    s->keys < 128u) {
			s->key[s->keys].key = key;
			s->key[s->keys++].is = mix(2166136261u, v, (unsigned)cp_value(n));
		}
	}
	return s;
}

static uint32_t key_is(const says_t *s, uint16_t key)
{
	for (uint16_t i = 0; i < s->keys; i++) {
		if (s->key[i].key == key) {
			return s->key[i].is;
		}
	}
	return 0;
}

static bool alike(const says_t *a, const says_t *b)
{
	bool same = memcmp(a->channel, b->channel, sizeof(a->channel)) == 0 && a->zones == b->zones &&
		    memcmp(a->mode, b->mode, sizeof(a->mode)) == 0 &&
		    memcmp(a->transmits, b->transmits, sizeof(a->transmits)) == 0 &&
		    memcmp(a->zone, b->zone, sizeof(a->zone)) == 0 && a->rest == b->rest && a->keys == b->keys;

	for (uint16_t i = 0; same && i < a->keys; i++) {	// the order of the keys is no matter
		same = key_is(b, a->key[i].key) == a->key[i].is;
	}
	return same;
}

static says_t s0, s1, now, part;

// now is the one state between s0 and s1 this edit may leave, and everything else is as it was
static bool half_done(const edit_t *e)
{
	uint16_t n = e->of;

	part = now;
	switch (e->half) {
	case STAND_IN:
		if (now.channel[n] == 0 || now.transmits[n]) {
			return false;
		}
		part.channel[n] = s0.channel[n];
		part.mode[n] = s0.mode[n];
		part.transmits[n] = s0.transmits[n];
		break;
	case NEW_MODE:
		if (now.mode[n] != s1.mode[n] || now.transmits[n] != s0.transmits[n]) {
			return false;
		}
		part.mode[n] = s0.mode[n];
		break;
	case COMPLETE:
		if (now.channel[n] != s1.channel[n] || now.mode[n] != s1.mode[n] || now.transmits[n] != s1.transmits[n]) {
			return false;
		}
		part.channel[n] = 0;
		part.mode[n] = 0;
		part.transmits[n] = false;
		break;
	case PRIORITY:
		if (now.zone[n].prio != 0 && now.zone[n].prio != s0.zone[n].prio && now.zone[n].prio != s1.zone[n].prio) {
			return false;
		}
		part.zone[n].prio = s0.zone[n].prio;
		break;
	default:
		return false;
	}
	return alike(&part, &s0);
}

// Only the codeplug: the settings, the journal and what they keep are not the edit's answer
static bool codeplug_as(const uint8_t *img)
{
	return memcmp(sim_flash_data, img, 0x10000u) == 0 &&
	       memcmp(sim_flash_data + FL, img + FL, USED - FL) == 0;
}

// --- The sweeps ---

typedef enum { ONE_SHOT, FROM_THERE_ON, WAYS } way_t;
static const char *const when_name[] = { "a failed read in the edit", "a failed read at start" };
static const char *const way_name[] = { "one read", "every read from there on", "a cut after unit", "a bad byte for good, at" };
static const char *const said_name[] = { "yes", "nothing changed", "not saved" };

static void arm(way_t way, uint32_t k)
{
	sim_flash_fail_reads(k, way == ONE_SHOT ? 1 : UINT32_MAX);
}

static void heal(void)
{
	sim_flash_fail_reads(0, 0);
}

static void put_back(void)
{
	memcpy(sim_flash_data, before, USED);
	memcpy(imports, imports0, sizeof(imports));
}

typedef enum { WRONG_YES, WRONG_NOTHING, WRONG_NOT_SAVED, LEAKS, STUCK, FAULTS } fault_t;
static const char *const fault_name[] = {
	"answered yes, and the codeplug is wrong", "answered nothing changed, and it did",
	"answered not saved, and left a state nobody named", "a channel transmits that did not and should not",
	"is refused, or wrong, once reads work again",
};
static int bad[EDITS][FAULTS];
static uint32_t runs, halves[EDITS];

static struct {
	unsigned e;
	way_t way;
	uint32_t k;
	bool at_start;
} at;

static void wrong(fault_t f, const char *when)
{
	if (bad[at.e][f]++ == 0) {
		printf("     %s, %s %u %s: %s (%s)\n", edits[at.e].name, way_name[at.way], (unsigned)at.k, when_name[at.at_start],
		       fault_name[f], when);
	}
}

// What the edit said against what the codeplug says now, reads working. A yes is checked first and in full: no half
// done state goes with it
static void judge(said_t said, const char *when)
{
	const edit_t *e = &edits[at.e];

	says(&now);
	CHECK(now.unread == 0);
	for (uint16_t i = 1; i <= CODEPLUG_CHANNELS_MAX; i++) {
		if (now.transmits[i] && !s0.transmits[i] && !s1.transmits[i]) {
			wrong(LEAKS, when);
			break;
		}
	}
	if (said == YES) {
		if (!alike(&now, &s1)) {
			wrong(WRONG_YES, when);
		}
	} else if (said == NOTHING) {
		if (!alike(&now, &s0)) {
			wrong(WRONG_NOTHING, when);
		}
	} else if (!alike(&now, &s0) && !alike(&now, &s1)) {
		if (half_done(e)) {
			halves[at.e]++;
		} else {
			wrong(WRONG_NOT_SAVED, when);
		}
	}
}

static bool finished;	// after a restart the edit was done, whatever it answered

// The same edit once reads work. Done twice it may find its work done already: a new thing is then added a second time,
// which is the operator's, so only the first go from a state other than the finished one is compared
static void again(said_t said, int tries, const char *when)
{
	said_t r = NOT_SAVED;

	if (finished) {
		return;
	}
	for (int i = 0; i < tries && r != YES; i++) {
		r = edits[at.e].run();
	}
	says(&now);
	if (r != YES || now.unread != 0 || !(alike(&now, &s1) || (edits[at.e].half == COMPLETE && said == NOT_SAVED))) {
		wrong(STUCK, when);
	}
}

static void report(const char *when)
{
	for (unsigned e = 0; e < EDITS; e++) {
		for (int f = 0; f < FAULTS; f++) {
			checks++;
			if (bad[e][f] != 0) {
				printf("FAIL %s, %s: %d times: %s\n", edits[e].name, when, bad[e][f], fault_name[f]);
				failures++;
			}
		}
	}
}

static void sweep(bool at_start, uint32_t step)
{
	static uint8_t left[USED];

	memset(bad, 0, sizeof(bad));
	for (unsigned e = 0; e < EDITS; e++) {
		put_back();
		start();
		says(&s0);
		said_t done = edits[e].run();

		if (done != YES) {
			printf("     %s fails without a fault: %s\n", edits[e].name, said_name[done]);
		}
		CHECK(done == YES);
		says(&s1);
		CHECK(!alike(&s0, &s1));		// the edit does something the test can see
		for (way_t way = 0; way < WAYS; way++) {
			for (uint32_t k = e % step; ; k += step) {
				said_t said;
				bool hit;

				at.e = e;
				at.way = way;
				at.k = k;
				at.at_start = at_start;
				put_back();
				CHECK(storage_init());
				settings_init();
				if (at_start) {
					arm(way, k);
					codeplug_reload();
					hit = sim_flash_unread() != 0;
					heal();
					if (!hit) {
						break;
					}
					said = edits[e].run();
				} else {
					codeplug_reload();
					arm(way, k);
					said = edits[e].run();
					hit = sim_flash_unread() != 0;
					heal();
					if (!hit) {
						break;
					}
				}
				runs++;
				memcpy(left, sim_flash_data, USED);
				// (A new channel taken back leaves its bytes at a number that is free again)
				if (said == NOTHING && edits[e].half != COMPLETE && !codeplug_as(before)) {
					wrong(WRONG_NOTHING, "flash");
				}
				start();
				judge(said, "after a restart");
				finished = said == YES || alike(&now, &s1);
				again(said, 1, "after a restart");
				// The same with the radio left running
				put_back();
				CHECK(storage_init());
				settings_init();
				if (at_start) {
					arm(way, k);
					codeplug_reload();
					heal();
					said = edits[e].run();
				} else {
					codeplug_reload();
					arm(way, k);
					said = edits[e].run();
					heal();
				}
				CHECK(memcmp(left, sim_flash_data, USED) == 0);
				// Refused once more at most, where what the radio showed was not the codeplug: a zone's index can
				// mean another zone then
				again(said, 2, "with the radio left running");
			}
		}
	}
	report(when_name[at_start]);
}

// The power fails in each save: on the next start the codeplug is the old one, the new one, or half done as named
static void sweep_cuts(uint32_t step)
{
	memset(bad, 0, sizeof(bad));
	for (unsigned e = 0; e < EDITS; e++) {
		put_back();
		start();
		says(&s0);
		uint32_t first = sim_flash_units();

		CHECK(edits[e].run() == YES);
		uint32_t units = sim_flash_units() - first;

		says(&s1);
		// The units of a sector are alike: every one of the first 40, then steps no smaller save falls between
		for (uint32_t k = 1 + e % step; k < units; k += k < 40 ? step : 29 * step) {
			at.e = e;
			at.way = WAYS;
			at.k = k;
			put_back();
			start();
			sim_flash_cut_after(k);
			(void)edits[e].run();
			CHECK(sim_flash_is_cut());
			sim_flash_cut_after(0);
			sim_flash_power_on();
			runs++;
			start();
			judge(NOT_SAVED, "after a power cut");
			finished = alike(&now, &s1);
			again(NOT_SAVED, 1, "after a power cut");
		}
	}
	report("a power cut");
}

// One byte that can never be read, from the start on: what needs it is refused, and nothing is lost. Once it reads again
// (the operator has written the radio) the codeplug is whole
static void sweep_spots(uint32_t step)
{
	uint32_t refused = 0, done = 0;

	memset(bad, 0, sizeof(bad));
	for (unsigned e = 0; e < EDITS; e++) {
		uint32_t n = e;

		put_back();
		start();
		says(&s0);
		CHECK(edits[e].run() == YES);
		says(&s1);
		for (uint32_t a = 0; a < USED; a++) {
			// What the codeplug has stored, not the empty places, nor the settings area and the journal
			if (before[a] == 0xFF || (a >= 0x10000u && a < FL) || n++ % step != 0) {
				continue;
			}
			at.e = e;
			at.way = WAYS + 1;
			at.k = a;
			put_back();
			sim_flash_bad_read(a, 1);
			start();
			said_t said = edits[e].run();

			// Tried again on the bad byte: still nothing lost
			if (said != YES) {
				said_t second = edits[e].run();

				said = second == YES || said == NOTHING ? second : said;
			}
			refused += said != YES;
			done += said == YES;
			sim_flash_bad_read(0, 0);
			runs++;
			start();
			judge(said, "after a restart, the byte read again");
			finished = said == YES || alike(&now, &s1);
			again(said, 1, "after a restart, the byte read again");
		}
	}
	report("a bad byte");
	CHECK(refused != 0 && done > refused);
	printf("     a bad byte: %u edits done, %u refused\n", (unsigned)done, (unsigned)refused);
}

// --- Fixed cases ---

// A zone whose first byte can't be read at start is not a free place: a zone added later must not go over it
static void test_zone_overwritten(void)
{
	bool lost = false;

	for (uint32_t k = 0; !lost; k++) {
		put_back();
		CHECK(storage_init());
		settings_init();
		arm(ONE_SHOT, k);
		codeplug_reload();
		if (sim_flash_unread() == 0) {
			break;
		}
		heal();
		zone_t z = zone_of("Mine too", (const uint16_t[]){ 9 }, 1);

		cp_got_t n = codeplug_zones_known();
		(void)(cp_good(n) && cp_done(codeplug_set_zone((uint16_t)cp_value(n), &z)));
		start();
		for (uint16_t i = 0; i < 4; i++) {
			char name[CODEPLUG_NAME_LEN + 1];

			snprintf(name, sizeof(name), "Zone %u", (unsigned)i);
			lost = lost || !cp_good(codeplug_zone(i, &z)) || strcmp(z.name, name) != 0 || z.count < 4;
		}
	}
	CHECK(!lost);
	heal();
}

// A few damaged records in a codeplug of ours. When the good ones can't be read it is still not another firmware's:
// start new clears nothing
static void test_start_new(void)
{
	static uint8_t keep[USED];
	bool cleared = false;

	memcpy(keep, before, sizeof(keep));
	for (unsigned i = 1; i <= 3; i++) {
		char name[CODEPLUG_NAME_LEN];
		uint32_t a = 0;

		memset(name, 0xFF, sizeof(name));
		memcpy(name, (char[]){ 'C', 'h', 'a', 'n', 'n', 'e', 'l', ' ', (char)('0' + i) }, 9);
		while (a < 0x10000u && memcmp(before + a, name, sizeof(name)) != 0) {
			a++;
		}
		CHECK(a < 0x10000u);
		memset(before + a + sizeof(name), 0xAA, 4);	// the receive frequency
	}
	put_back();
	start();
	CHECK(!codeplug_foreign() && codeplug_channel_count() == 200);
	for (uint32_t k = 0; k < 400; k++) {
		for (way_t way = 0; way < WAYS; way++) {
			put_back();
			CHECK(storage_init());
			settings_init();
			arm(way, k);
			codeplug_reload();
			(void)cp_done(codeplug_start_new());	// while the reads still fail, and after
			heal();
			(void)cp_done(codeplug_start_new());
			cleared = cleared || !codeplug_as(before);
		}
	}
	CHECK(!cleared);
	memcpy(before, keep, sizeof(keep));
	put_back();
}

int main(int argc, char **argv)
{
	bool all = argc > 1 && strcmp(argv[1], "all") == 0;

	sim_flash_create(FLASH_SIZE, &map);
	flash = sim_flash;
	build();
	test_zone_overwritten();
	test_start_new();
	sweep(false, all ? 1 : 7);
	sweep(true, all ? 1 : 7);
	sweep_cuts(all ? 1 : 7);
	sweep_spots(all ? 3 : 29);
	// A flash that replaces a sector in one step: no save is ever left half made, so only the failed reads are new
	flash.replace = t_replace;
	memset(sim_flash_data, 0xFF, FLASH_SIZE);
	build();
	sweep(false, all ? 1 : 11);
	for (unsigned e = 0; e < EDITS; e++) {	// a half done state nobody sees doesn't belong in the list
		CHECK((edits[e].half == WHOLE) == (halves[e] == 0));
		if (halves[e] != 0) {
			printf("     %s: %u times half done as named\n", edits[e].name, (unsigned)halves[e]);
		}
	}
	printf("codeplugUnreadTest: %d checks, %u runs, %d failures\n", checks, (unsigned)runs, failures);
	return failures != 0;
}
