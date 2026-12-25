// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A codeplug the radio cannot read in part. Every edit runs once for each of its flash reads, with that one read
// failing, and once with every read from there on failing. The rule: the answer is no and the codeplug is as it was,
// or yes and it is as the edit without a fault leaves it, and the same edit works once reads work again. The same
// again with the fault while the codeplug is found at start, and with one place that stays unreadable.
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

// The storage layer's own reads around a write are its own subject (storageFaultTest.c): here a write that was asked
// for is made. A read of the sector before a small write can fail as any other
#define storage_write		real_write
#define storage_sector_write	real_sector_write
#include "storage/storage.c"
#undef storage_write
#undef storage_sector_write

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

bool storage_write(uint32_t addr, const void *buf, uint32_t len);
bool storage_write(uint32_t addr, const void *buf, uint32_t len)
{
	uint8_t b;

	if (len != 0 && !sim_flash.read(addr, &b, 1)) {
		return false;
	}
	sim_flash_hold_reads(true);
	bool ok = real_write(addr, buf, len);

	sim_flash_hold_reads(false);
	return ok;
}

static uint32_t bad_spot = UINT32_MAX;	// a byte that cannot be read until its sector is written again

bool storage_sector_write(uint32_t addr, const uint8_t *data);
bool storage_sector_write(uint32_t addr, const uint8_t *data)
{
	if (bad_spot >= addr && bad_spot < addr + STORAGE_SECTOR) {
		sim_flash_bad_read(0, 0);	// written new, the place reads again
	}
	sim_flash_hold_reads(true);
	bool ok = real_sector_write(addr, data);

	sim_flash_hold_reads(false);
	return ok;
}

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
const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 5, .flash = &sim_flash };

// The flash the edits work on ends here; what is past it is never written
#define USED		0x120000u
static uint8_t before[USED];
static settings_zs_import_t imports[SETTINGS_ZS_IMPORTS], imports0[SETTINGS_ZS_IMPORTS];
static uint8_t rec_zone[ZS_RECORD_MAX], rec_zone2[ZS_RECORD_MAX], rec_ch[ZS_RECORD_MAX];
static int len_zone, len_zone2, len_ch;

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
	sim_flash_create(FLASH_SIZE, &map);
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
		CHECK(codeplug_set_channel(i, &c));
	}
	c = make("Far bank", 446000000);
	CHECK(codeplug_set_channel(200, &c));
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_P25, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };
	CHECK(codeplug_tag_write(7, "Channel 7", &t, (const uint8_t *)"\x93\x02\x01", 3));
	t.flags |= CODEPLUG_TAG_BASE_OWN;
	CHECK(codeplug_tag_write(12, "Channel 12", &t, (const uint8_t *)"\x93\x02\x02", 3));
	for (uint16_t i = 0; i < 4; i++) {
		snprintf(name, sizeof(name), "Zone %u", (unsigned)i);
		zone_t z = zone_of(name, (const uint16_t[]){ (uint16_t)(1u + i), 7, (uint16_t)(8u + i), 200 }, 4);

		z.priority = i == 2 ? 7 : 0;
		CHECK(codeplug_set_zone(i, &z));
	}
	memset(&ct, 0, sizeof(ct));
	strcpy(ct.name, "Local");
	ct.id = 9;
	CHECK(codeplug_set_contact(1, &ct));
	strcpy(ct.name, "Bob");
	ct.id = 9997001;
	ct.type = CONTACT_PRIVATE;
	CHECK(codeplug_set_contact(2, &ct));
	CHECK(codeplug_set_radio_name("Tester") && codeplug_set_dmr_id(9997000) && codeplug_set_boot_text("One", "Two"));
	CHECK(codeplug_kv_set_u32(0x0101, 3) && codeplug_kv_set_u32(0x0102, 4));

	len_zone = record(rec_zone, 0, "Club", "Shared 2");
	len_zone2 = record(rec_zone2, 0, "Club", "Shared 3");
	len_ch = record(rec_ch, ZS_FLAG_CHANNEL, "", "");
	memset(imports, 0, sizeof(imports));
	CHECK(zone_import_zone(rec_zone, len_zone, 5, imports, &r) == ZI_OK && r.channels == 2 && r.zone == 4);
	zone_t z;
	CHECK(codeplug_zone(4, &z));
	CHECK(zone_edit_insert(1, 0, z.channels[1]) == ZONE_EDIT_OK);	// the user has it in a zone of their own too
	memcpy(imports0, imports, sizeof(imports));
	settings_flush();
	memcpy(before, sim_flash_data, USED);
}

// --- The edits: each answers whether it was done ---

static bool zone_op(zone_op_kind_t kind, uint16_t zone, uint16_t pos, uint16_t channel, int dir, const char *name,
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
	return zone_edit_apply(&op, &at) == ZONE_EDIT_OK;
}

static bool e_insert(void) { return zone_op(ZONE_OP_INSERT, 0, 1, 10, 0, NULL, 0, NULL); }
static bool e_insert_prio(void) { return zone_op(ZONE_OP_INSERT, 2, 0, 11, 0, NULL, 0, NULL); }
static bool e_remove(void) { return zone_op(ZONE_OP_REMOVE, 1, 1, 0, 0, NULL, 0, NULL); }
static bool e_move(void) { return zone_op(ZONE_OP_MOVE, 2, 0, 0, 1, NULL, 0, NULL); }
static bool e_rename(void) { return zone_op(ZONE_OP_RENAME, 3, 0, 0, 0, "Other", 0, NULL); }
static bool e_copy(void) { return zone_op(ZONE_OP_COPY, 2, 0, 0, 0, NULL, 0, NULL); }
static bool e_delete(void) { return zone_op(ZONE_OP_DELETE, 0, 0, 0, 0, NULL, 0, NULL); }
static bool e_delete_prio(void) { return zone_op(ZONE_OP_DELETE, 2, 0, 0, 0, NULL, 0, NULL); }
static bool e_new(void) { return zone_op(ZONE_OP_NEW, 0, 0, 0, 0, "Brand new", 0, NULL); }
static bool e_prio(void) { return zone_op(ZONE_OP_PRIORITY, 1, 0, 7, 1, NULL, 0, NULL); }
static bool e_prio_off(void) { return zone_op(ZONE_OP_PRIORITY, 2, 0, 7, 0, NULL, 0, NULL); }
static bool e_create(void)
{
	zone_t z = zone_of("Created", (const uint16_t[]){ 3, 200 }, 2);
	uint16_t at;

	return zone_edit_create(&z, &at) == ZONE_EDIT_OK;
}
// The number a new channel takes, as the form looks for one each time it opens
static uint16_t a_free_one(void) { return codeplug_channel_used(30) ? 31 : 30; }
static bool e_add_new(void)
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
static bool e_add_like(void)
{
	channel_t c = like(12, "Added P25");

	return zone_op(ZONE_OP_ADD_NEW, 0, 1, a_free_one(), 0, NULL, 12, &c);
}
static bool e_ch_plain(void)
{
	channel_t c = make("Renamed", 145600000);

	return codeplug_set_channel(3, &c);
}
static bool e_ch_far(void)
{
	channel_t c = make("Renamed far", 146600000);

	return codeplug_set_channel(200, &c);
}
static bool e_ch_new(void)
{
	channel_t c = make("New one", 145600000);

	return codeplug_set_channel(201, &c);
}
static bool e_ch_tag(void)
{
	channel_t c = like(7, "Renamed P25");

	return codeplug_set_channel(7, &c);
}
static bool e_ch_untag(void)
{
	channel_t c = make("Plain now", 145600000);

	return codeplug_set_channel(12, &c);
}
static bool e_ch_delete(void) { return codeplug_delete_channel(200); }
static bool e_ch_delete_tag(void) { return codeplug_delete_channel(7); }
static bool e_zone_set(void)
{
	zone_t z = zone_of("Set", (const uint16_t[]){ 7, 9 }, 2);

	z.priority = 7;
	return codeplug_set_zone(2, &z);
}
static bool e_zone_append(void)
{
	zone_t z = zone_of("Appended", (const uint16_t[]){ 7, 9 }, 2);

	return codeplug_set_zone(codeplug_zone_count(), &z);
}
static bool e_zone_delete(void) { return codeplug_delete_zone(1); }
static bool e_contact(void)
{
	contact_t c;

	memset(&c, 0, sizeof(c));
	strcpy(c.name, "Someone");
	c.id = 9997002;
	return codeplug_set_contact(3, &c);
}
static bool e_contact_edit(void)
{
	contact_t c;

	memset(&c, 0, sizeof(c));
	strcpy(c.name, "Robert");
	c.id = 9997001;
	c.type = CONTACT_PRIVATE;
	return codeplug_set_contact(2, &c);
}
static bool e_contact_delete(void) { return codeplug_delete_contact(1); }
static bool e_list(void)
{
	listen_list_t l;

	memset(&l, 0, sizeof(l));
	strcpy(l.name, "List");
	l.count = 1;
	l.contacts[0] = 1;
	return codeplug_set_listen_list(1, &l);
}
static bool e_quick(void)
{
	uint16_t k[CODEPLUG_QUICK_KEYS] = { 1, 2 };

	return codeplug_set_quick_keys(k);
}
static bool e_boot(void) { return codeplug_set_boot_text("Three", "Four"); }
static bool e_name(void) { return codeplug_set_radio_name("Renamed"); }
static bool e_id(void) { return codeplug_set_dmr_id(9997003); }
static bool e_tag_copy(void)
{
	channel_t c = like(7, "Channel 9");

	return codeplug_tag_copy(7, 9, &c);
}
static bool e_tag_copy_own(void)
{
	channel_t c = like(12, "Channel 9");

	return codeplug_tag_copy(12, 9, &c);
}
// Save as new, with the source's tag
static bool e_ch_copy(void)
{
	channel_t c = like(7, "Copy of 7");

	return codeplug_channel_copy(7, a_free_one(), &c) == 0;
}
// A mode's save, as its module writes the parameter block: the first bytes from the front, else a whole new tag
static bool e_tag_save(void)
{
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_P25, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };

	return codeplug_tag_rewrite(12, "Channel 12", &t, (const uint8_t *)"\x94", 1);
}
static bool e_tag_remove(void) { return codeplug_tag_remove(7); }

typedef struct {
	uint32_t a, b;
} pair_t;
static const codeplug_key_row_t rows[] = {
	CODEPLUG_KEY_ROW(0x0101, CODEPLUG_T_UINT, true, pair_t, a, 0, 100),
	CODEPLUG_KEY_ROW(0x0102, CODEPLUG_T_UINT, true, pair_t, b, 0, 100),
};
static bool e_keys(void) { return codeplug_keys_store(rows, 2, &(pair_t){ 3, 4 }, &(pair_t){ 9, 4 }); }
static bool e_key_record(void) { return codeplug_keys_store_record(0x0102, "\x04", "\x07", 1); }
static bool e_import(void)
{
	zone_import_result_t r;

	return zone_import_zone(rec_zone, len_zone, 6, imports, &r) == ZI_OK;
}
static bool e_import_update(void)
{
	zone_import_result_t r;

	return zone_import_zone(rec_zone2, len_zone2, 5, imports, &r) == ZI_OK;
}
static bool e_import_channel(void)
{
	zone_import_result_t r;

	return zone_import_channel(rec_ch, len_ch, 0, &r) == ZI_OK;
}

typedef struct {
	const char *name;
	bool (*run)(void);
} edit_t;
#define E(f)	{ #f, f }
static const edit_t edits[] = {
	E(e_insert), E(e_insert_prio), E(e_remove), E(e_move), E(e_rename), E(e_copy), E(e_delete), E(e_delete_prio),
	E(e_new), E(e_create), E(e_prio), E(e_prio_off), E(e_add_new), E(e_add_like), E(e_ch_plain), E(e_ch_far),
	E(e_ch_new), E(e_ch_tag), E(e_ch_untag), E(e_ch_delete), E(e_ch_delete_tag), E(e_zone_set), E(e_zone_append),
	E(e_zone_delete), E(e_contact), E(e_contact_edit), E(e_contact_delete), E(e_list), E(e_quick), E(e_boot),
	E(e_name), E(e_id), E(e_tag_copy), E(e_tag_copy_own), E(e_ch_copy), E(e_tag_save), E(e_tag_remove), E(e_keys),
	E(e_key_record), E(e_import), E(e_import_update), E(e_import_channel),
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
	uint32_t channel[CODEPLUG_CHANNELS_MAX + 1u];	// 0 none
	uint16_t zones, keys;
	struct {
		char name[CODEPLUG_NAME_LEN + 1];
		uint32_t is;
	} zone[CODEPLUG_ZONES_MAX];
	struct {
		uint16_t key;
		uint32_t is;
	} key[128];
	uint32_t rest;
} says_t;

static void channels_say(says_t *s)
{
	for (uint16_t i = 1; i <= CODEPLUG_CHANNELS_MAX; i++) {
		channel_t c;

		memset(&c, 0, sizeof(c));
		if (codeplug_channel_used(i) && codeplug_channel(i, &c)) {
			uint32_t h = mix(2166136261u, c.name, CODEPLUG_NAME_LEN);

			h = mix(h, &c.rx_hz, sizeof(c.rx_hz));
			h = mix(h, &c.tx_hz, sizeof(c.tx_hz));
			uint8_t b[] = { c.mode, c.bw, c.power, c.rx_only, c.kind, c.system, c.timeslot, c.color_code };

			h = mix(h, b, sizeof(b));
			h = mix(h, &c.contact, sizeof(c.contact));
			s->channel[i] = h | 1u;
		}
	}
}

static void zones_say(says_t *s)
{
	zone_t z;

	s->zones = codeplug_zone_count();
	for (uint16_t i = 0; i < s->zones && i < CODEPLUG_ZONES_MAX; i++) {
		memset(&z, 0, sizeof(z));
		if (codeplug_zone(i, &z)) {
			strcpy(s->zone[i].name, z.name);
			s->zone[i].is = mix(mix(2166136261u, z.channels, z.count * 2u), &z.priority, sizeof(z.priority));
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
		if (codeplug_contact(i, &c)) {
			s->rest = mix(s->rest, &i, 2);
			s->rest = mix(s->rest, c.name, CODEPLUG_NAME_LEN);
			s->rest = mix(s->rest, &c.id, sizeof(c.id));
		}
		memset(&l, 0, sizeof(l));
		if (codeplug_listen_list(i, &l)) {
			s->rest = mix(s->rest, l.name, CODEPLUG_NAME_LEN);
			s->rest = mix(s->rest, l.contacts, l.count * 2u);
		}
	}
	(void)codeplug_quick_keys(q);
	s->rest = mix(s->rest, q, sizeof(q));
	codeplug_boot_text(a, b);
	s->rest = mix(mix(s->rest, a, (unsigned)strlen(a)), b, (unsigned)strlen(b));
	codeplug_radio_name(a);
	s->rest = mix(s->rest, a, (unsigned)strlen(a));
	s->rest = mix(s->rest, &(uint32_t){ codeplug_dmr_id() }, 4);

	codeplug_kv_cursor_t cur;
	uint16_t key;
	uint8_t v[64];
	int n;

	codeplug_kv_begin(&cur, 1, 0xFFFE);
	while ((n = codeplug_kv_next(&cur, &key, v, sizeof(v))) >= 0) {
		// The zones say their priority themselves; the key of a slot with no zone is nobody's
		if ((key < CODEPLUG_KEY_ZONE_PRIO || key >= CODEPLUG_KEY_ZONE_PRIO + CODEPLUG_ZONES_MAX) && s->keys < 128u) {
			s->key[s->keys].key = key;
			s->key[s->keys++].is = mix(2166136261u, v, (unsigned)n);
		}
	}
	return s;
}

static uint32_t zone_is(const says_t *s, const char *name)
{
	for (uint16_t i = 0; i < s->zones; i++) {
		if (strcmp(s->zone[i].name, name) == 0) {
			return s->zone[i].is;
		}
	}
	return 0;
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
		    memcmp(a->zone, b->zone, sizeof(a->zone)) == 0 && a->rest == b->rest && a->keys == b->keys;

	for (uint16_t i = 0; same && i < a->keys; i++) {	// the order of the keys is no matter
		same = key_is(b, a->key[i].key) == a->key[i].is;
	}
	return same;
}

// Everything of s0 that the edit (which makes s1 of it) has no business with is still there, as it was
static bool all_there(const says_t *now, const says_t *s0, const says_t *s1)
{
	for (uint16_t i = 1; i <= CODEPLUG_CHANNELS_MAX; i++) {
		if (s0->channel[i] != 0 && s0->channel[i] == s1->channel[i] && now->channel[i] != s0->channel[i]) {
			return false;
		}
	}
	for (uint16_t i = 0; i < s0->zones; i++) {
		if (zone_is(s1, s0->zone[i].name) == s0->zone[i].is && zone_is(now, s0->zone[i].name) != s0->zone[i].is) {
			return false;
		}
	}
	for (uint16_t i = 0; i < s0->keys; i++) {
		if (key_is(s1, s0->key[i].key) == s0->key[i].is && key_is(now, s0->key[i].key) != s0->key[i].is) {
			return false;
		}
	}
	return s0->rest != s1->rest || now->rest == s0->rest;
}

// Only the codeplug: the settings, the journal and what they keep are not the edit's answer
static bool codeplug_as(const uint8_t *img)
{
	return memcmp(sim_flash_data, img, 0x10000u) == 0 &&
	       memcmp(sim_flash_data + FL, img + FL, USED - FL) == 0;
}

// --- The sweeps ---

// A start of the radio, for the caches too: the test puts other bytes in the flash behind the firmware's back
static void restart(void)
{
	codeplug_reload();
}


typedef enum { ONE_SHOT, FROM_THERE_ON, WAYS } way_t;
static const char *const when_name[] = { "in the edit", "at start" };
static const char *const way_name[] = { "one read", "every read from there on" };

static void arm(way_t way, uint32_t k)
{
	sim_flash_fail_reads(k, way == ONE_SHOT ? 1 : UINT32_MAX);
}

static void heal(void)
{
	sim_flash_fail_reads(0, 0);
	sim_flash_bad_read(0, 0);
	bad_spot = UINT32_MAX;
}

static void put_back(void)
{
	memcpy(sim_flash_data, before, USED);
	memcpy(imports, imports0, sizeof(imports));
}

static struct {
	int wrong_yes, wrong_no, no_retry;
} bad[EDITS];

static says_t s0, s1, now;

// The edit answered yes or no under a fault that is now gone. part: every read has failed since a point in the edit, so
// no write worked from there on either, not the ones that take its first steps back. What it added may be left, and
// what it was changing may be half done; nothing else has changed
static void judge(unsigned e, bool yes, way_t way, uint32_t k, bool at_start, bool part)
{
	const char *what = NULL;
	bool knows = !yes || part || at_start || alike(says(&now), &s1);	// before the next start already

	restart();		// what this start did not find, an edit that needs none of it doesn't tell
	says(&now);
	if (part && all_there(&now, &s0, &s1)) {
		return;
	}
	if (yes && !(knows && alike(&now, &s1))) {
		bad[e].wrong_yes++;
		what = "answered yes, and the codeplug is wrong";
	} else if (!yes && !alike(&now, &s0)) {
		bad[e].wrong_no++;
		what = "answered no, and the codeplug changed";
	}
	if (what != NULL && bad[e].wrong_yes + bad[e].wrong_no == 1) {
		printf("     %s, %s %u %s: %s\n", edits[e].name, way_name[way], (unsigned)k, when_name[at_start], what);
	}
}

static void again(unsigned e, int tries, way_t way, uint32_t k, bool at_start, bool part)
{
	bool yes = false;

	for (int i = 0; i < tries && !yes; i++) {
		yes = edits[e].run();
	}
	restart();
	says(&now);
	if (!yes || !(alike(&now, &s1) || (part && all_there(&now, &s0, &s1)))) {
		if (bad[e].no_retry++ == 0) {
			printf("     %s, %s %u %s: once reads work again, the edit %s\n", edits[e].name, way_name[way],
			       (unsigned)k, when_name[at_start], yes ? "leaves the codeplug wrong" : "is still refused");
		}
	}
}

static uint32_t runs;

static void sweep(bool at_start)
{
	memset(bad, 0, sizeof(bad));
	for (unsigned e = 0; e < EDITS; e++) {
		put_back();
		start();
		says(&s0);

		bool done = edits[e].run();

		if (!done) {
			printf("     %s fails without a fault\n", edits[e].name);
		}
		CHECK(done);
		says(&s1);

		CHECK(!alike(&s0, &s1));		// the edit does something the test can see
		for (way_t way = 0; way < WAYS; way++) {
			for (uint32_t k = 0; ; k++) {
				put_back();
				CHECK(storage_init());
				settings_init();
				if (at_start) {
					arm(way, k);
					restart();
				} else {
					restart();
					arm(way, k);
				}
				bool yes = false;
				bool hit;

				if (at_start) {
					hit = sim_flash_unread() != 0;
					heal();
					yes = hit && edits[e].run();
				} else {
					yes = edits[e].run();
					hit = sim_flash_unread() != 0;
					heal();
				}
				if (!hit) {
					break;
				}
				runs++;
				uint8_t *left = NULL;
				bool part = way == FROM_THERE_ON && !at_start;

				if (!yes && !codeplug_as(before)) {
					left = malloc(USED);
					memcpy(left, sim_flash_data, USED);
				}
				if (!yes) {
					// The same start, without a power cycle: refused once more at most where what the radio showed
					// was not the codeplug, so a zone's index can mean another zone
					again(e, at_start ? 2 : 1, way, k, at_start, part && left != NULL);
				}
				if (left != NULL) {
					memcpy(sim_flash_data, left, USED);
					free(left);
				}
				if (yes || left != NULL) {
					judge(e, yes, way, k, at_start, part);
				}
			}
		}
	}
	for (unsigned e = 0; e < EDITS; e++) {
		if (bad[e].wrong_yes + bad[e].wrong_no + bad[e].no_retry != 0) {
			printf("FAIL %s, a failed read %s: %d answered yes and wrong, %d answered no and changed, %d stuck\n",
			       edits[e].name, when_name[at_start], bad[e].wrong_yes, bad[e].wrong_no, bad[e].no_retry);
			failures++;
		}
		checks++;
	}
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
		restart();
		if (sim_flash_unread() == 0) {
			break;
		}
		heal();
		zone_t z = zone_of("Mine too", (const uint16_t[]){ 9 }, 1);

		(void)codeplug_set_zone(codeplug_zone_count(), &z);
		restart();
		for (uint16_t i = 0; i < 4; i++) {
			char name[CODEPLUG_NAME_LEN + 1];

			snprintf(name, sizeof(name), "Zone %u", (unsigned)i);
			lost = lost || !codeplug_zone(i, &z) || strcmp(z.name, name) != 0 || z.count < 4;
		}
	}
	CHECK(!lost);
	heal();
}

// A few damaged records in a codeplug of ours. When the good ones can't be read it is still not another firmware's:
// nothing offers to start a new one over it, and start new clears nothing
static void test_start_new(void)
{
	static uint8_t keep[USED];
	bool offered = false, cleared = false;

	memcpy(keep, before, sizeof(keep));
	for (unsigned i = 1; i <= 3; i++) {
		char name[CODEPLUG_NAME_LEN];
		uint32_t at = 0;

		memset(name, 0xFF, sizeof(name));
		memcpy(name, (char[]){ 'C', 'h', 'a', 'n', 'n', 'e', 'l', ' ', (char)('0' + i) }, 9);
		while (at < 0x10000u && memcmp(before + at, name, sizeof(name)) != 0) {
			at++;
		}
		CHECK(at < 0x10000u);
		memset(before + at + sizeof(name), 0xAA, 4);	// the receive frequency
	}
	put_back();
	start();
	CHECK(!codeplug_foreign() && codeplug_channel_count() == 200);
	for (uint32_t k = 0; k < 400; k++) {
		put_back();
		CHECK(storage_init());
		settings_init();
		arm(FROM_THERE_ON, k);
		restart();
		offered = offered || codeplug_foreign();
		heal();
		if (codeplug_foreign()) {
			(void)codeplug_start_new();
			cleared = cleared || !codeplug_as(before);
		}
	}
	CHECK(!offered);
	CHECK(!cleared);
	memcpy(before, keep, sizeof(keep));
	put_back();
}

// The keyed area has a byte that can't be read any more. A whole new codeplug, with the area or without, still goes in,
// and the radio works with it when the write made the place readable again
static uint32_t find_area(void)
{
	for (uint32_t a = 0; a < 0x10000u; a += STORAGE_SECTOR) {
		if (codeplug_kv_check(before + a) == CODEPLUG_KV_VALID) {
			return a;
		}
	}
	CHECK(!"no keyed area");
	return 0;
}

static void test_full_write(void)
{
	static uint8_t image[STORAGE_SECTOR];
	uint32_t area = find_area();
	uint32_t end = before[area + 5] + (before[area + 6] | ((uint32_t)before[area + 7] << 8));	// of what it holds

	CHECK(end > 21);
	for (int with = 0; with < 2; with++) {
		for (uint32_t at = 0; at < end; at += 21) {
			put_back();
			start();
			bad_spot = area + at;
			sim_flash_bad_read(bad_spot, 1);
			memcpy(image, before + area, sizeof(image));
			if (!with) {
				memset(image, 0xFF, sizeof(image));
			}
			CHECK(!codeplug_kv_keep(area, image));	// the sector goes to the flash, not around it
			CHECK(codeplug_kv_commit(area, image));
			heal();
			CHECK(memcmp(sim_flash_data + area, image, sizeof(image)) == 0);
		}
	}
	// One read that fails is not a lost area: a file without the area leaves the radio's keys
	put_back();
	start();
	memset(image, 0xFF, sizeof(image));
	for (uint32_t k = 0; k < 8; k++) {
		sim_flash_fail_reads(k, 1);
		CHECK(codeplug_kv_commit(area, image));
		heal();
		CHECK(codeplug_as(before));
		put_back();
		restart();
	}
}

int main(void)
{
	build();
	test_zone_overwritten();
	test_start_new();
	test_full_write();
	sweep(false);
	sweep(true);
	printf("codeplugUnreadTest: %d checks, %u runs, %d failures\n", checks, (unsigned)runs, failures);
	return failures != 0;
}
