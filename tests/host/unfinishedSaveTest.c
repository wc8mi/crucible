// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A codeplug edit whose save fails at any flash call, and the radio goes on: the codeplug's readers never give bytes a
// save left half done as the codeplug's own, the next edits lose nothing else, and after a restart every object is its
// old self or its new one. A channel with a key never becomes one that transmits in clear. The settings area, a channel
// record, an in-use bitmap and a zone, on a plain NOR flash and on one that replaces a sector in one step.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_tag.h"
#include "codeplug/zone_edit.h"
#include "nxdn/nxdn_codeplug.h"
#include "p25/p25_codeplug.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures, checks;
static char where[120] = "";

#define CHECK(cond) do { checks++; if (!(cond)) { \
	if (failures++ < 25) printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, where); } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define FLASH_SIZE	0x100000u
#define EE		0x000000u
#define FL		0x020000u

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

#define P25_CH	5u	// with block bytes after what this firmware writes
#define NXDN_CH	6u	// with a cipher and a key
#define FAR_CH	100u	// a record in another sector than the bitmap
#define GONE_CH	3u
#define NEXT_CH	2u

static const uint16_t numbers[] = { 1, NEXT_CH, GONE_CH, 4, P25_CH, NXDN_CH, FAR_CH };
#define CHANNELS	(sizeof numbers / sizeof numbers[0])
#define ZONES		3u

typedef enum { READ, NONE, UNREAD } answer_t;
typedef struct {
	answer_t a;
	channel_t ch;
	int len;	// of the kind's block, -1: none or not known
	uint8_t block[8 + CODEPLUG_TAG_HEAD_MAX];
} chan_t;
typedef struct {
	answer_t a;
	char name[CODEPLUG_NAME_LEN + 1];
	uint16_t count, first, last;
} zn_t;
typedef struct {
	answer_t a;
	uint8_t v[4];
} val_t;
typedef struct {
	chan_t ch[CHANNELS];
	zn_t z[ZONES];
	val_t keys, late;	// the key an edit sets, and one no edit touches
} world_t;

static answer_t answer(cp_got_t g) { return cp_good(g) ? READ : cp_is_unread(g) ? UNREAD : NONE; }

static val_t value(uint16_t key)
{
	val_t v;

	memset(&v, 0, sizeof(v));
	v.a = answer(codeplug_kv_get(key, v.v, sizeof(v.v)));
	return v;
}

static void look(world_t *w)
{
	memset(w, 0, sizeof(*w));
	for (unsigned i = 0; i < CHANNELS; i++) {
		chan_t *c = &w->ch[i];

		c->len = -1;
		c->a = answer(codeplug_channel(numbers[i], &c->ch));
		if (c->a == READ && c->ch.kind != 0) {
			cp_got_t g = codeplug_tag_params(numbers[i], &c->ch, c->block, 8);

			c->len = cp_good(g) ? cp_value(g) : -1;
			c->a = cp_is_unread(g) ? UNREAD : c->a;
		}
	}
	for (unsigned i = 0; i < ZONES; i++) {
		zone_t z;

		w->z[i].a = answer(codeplug_zone((uint16_t)i, &z));
		if (w->z[i].a == READ) {
			strcpy(w->z[i].name, z.name);
			w->z[i].count = z.count;
			w->z[i].first = z.channels[0];
			w->z[i].last = z.count != 0 ? z.channels[z.count - 1u] : 0;
			w->z[i].a = z.members_unread ? UNREAD : READ;
		}
	}
	w->keys = value(CODEPLUG_KEY_HOME_FN);
	w->late = value(CODEPLUG_KEY_ARS_SERVER);
}

static bool chan_same(const chan_t *a, const chan_t *b)
{
	return a->a == b->a && (a->a != READ || (strcmp(a->ch.name, b->ch.name) == 0 && a->ch.rx_hz == b->ch.rx_hz &&
		a->ch.tx_hz == b->ch.tx_hz && a->ch.mode == b->ch.mode && a->ch.kind == b->ch.kind &&
		a->ch.rx_only == b->ch.rx_only && a->len == b->len && memcmp(a->block, b->block, sizeof(a->block)) == 0));
}

static bool zone_same(const zn_t *a, const zn_t *b)
{
	return a->a == b->a && (a->a != READ || (strcmp(a->name, b->name) == 0 && a->count == b->count &&
						 a->first == b->first && a->last == b->last));
}

static bool val_same(const val_t *a, const val_t *b)
{
	return a->a == b->a && (a->a != READ || memcmp(a->v, b->v, sizeof(a->v)) == 0);
}

// Every object of w is what it was or what the edit makes of it, or (may) can't be read
static void judge(const world_t *w, const world_t *old, const world_t *neu, bool may, bool halfway)
{
	for (unsigned i = 0; i < CHANNELS; i++) {
		const chan_t *c = &w->ch[i];
		// A tag and its record are two writes: between them the channel is the bare record, which never transmits
		bool half = halfway && c->a == READ && c->ch.kind == 0 && c->ch.rx_only && old->ch[i].ch.kind != 0 &&
			    c->ch.rx_hz == old->ch[i].ch.rx_hz;

		CHECK((may && c->a == UNREAD) || chan_same(c, &old->ch[i]) || chan_same(c, &neu->ch[i]) || half);
		if (numbers[i] == P25_CH || numbers[i] == NXDN_CH) {
			CHECK(c->a != READ || c->ch.rx_only || c->ch.tag_unread ||
			      (c->ch.kind != 0 && (memcmp(c->block, old->ch[i].block, sizeof(c->block)) == 0 ||
						 memcmp(c->block, neu->ch[i].block, sizeof(c->block)) == 0)));
		}
	}
	for (unsigned i = 0; i < ZONES; i++) {
		CHECK((may && w->z[i].a == UNREAD) || zone_same(&w->z[i], &old->z[i]) || zone_same(&w->z[i], &neu->z[i]));
	}
	CHECK((may && w->keys.a == UNREAD) || val_same(&w->keys, &old->keys) || val_same(&w->keys, &neu->keys));
	CHECK((may && w->late.a == UNREAD) || val_same(&w->late, &old->late) || val_same(&w->late, &neu->late));
}

static uint8_t before[FLASH_SIZE];

static void start(void)
{
	CHECK(storage_init());
	settings_init();
	codeplug_reload();
}

static void well(void)
{
	sim_flash_fault(SIM_NO_FAULT, 0);
	sim_flash_fail_reads(0, 0);
}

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
	c.system = 0xFFu;
	return c;
}

static void base(void)
{
	static const uint8_t p25[] = { 0x93, 0x82, 0x93, 0x82, 0, 0x81, 0x12 }, nxdn[] = { 0, 5, 0, 1, 0x12 };

	sim_flash_create(FLASH_SIZE, &map);
	flash = sim_flash;
	start();
	for (unsigned i = 0; i < CHANNELS; i++) {
		char name[CODEPLUG_NAME_LEN + 1];
		uint16_t n = numbers[i];

		snprintf(name, sizeof(name), "Channel %u", (unsigned)n);
		channel_t c = make(name, 145000000u + n * 25000u);

		if (n == P25_CH || n == NXDN_CH) {
			c.mode = RADIO_MODE_DMR;	// the record another firmware sees: it never transmits
			c.rx_only = true;
		}
		CHECK(cp_done(codeplug_set_channel(n, &c)));
		if (n == P25_CH || n == NXDN_CH) {
			codeplug_tag_t t = { .kind = n == P25_CH ? CODEPLUG_KIND_P25 : CODEPLUG_KIND_NXDN,
					     .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };

			CHECK(cp_done(codeplug_tag_write(n, name, &t, n == P25_CH ? p25 : nxdn,
							 n == P25_CH ? sizeof(p25) : sizeof(nxdn))));
			CHECK(cp_good(codeplug_channel(n, &c)) && c.kind == t.kind && !c.rx_only);
		}
	}
	for (uint16_t i = 0; i < 2; i++) {
		zone_t z;

		memset(&z, 0, sizeof(z));
		strcpy(z.name, i != 0 ? "Away" : "Local");
		z.count = 3;
		z.channels[0] = (uint16_t)(1u + i);
		z.channels[1] = 4;
		z.channels[2] = i != 0 ? FAR_CH : P25_CH;
		CHECK(cp_done(codeplug_set_zone(i, &z)));
	}
	CHECK(cp_done(codeplug_kv_set(CODEPLUG_KEY_HOME_FN, "old", 4)));
	CHECK(cp_done(codeplug_kv_set(CODEPLUG_KEY_ARS_SERVER, "ars", 4)));
	settings_flush();
	memcpy(before, sim_flash_data, FLASH_SIZE);
}

typedef enum { KEY, NAME_P25, NAME_NXDN, NAME_FAR, NAME_NEAR, DELETE, ZONE_NAME, ZONE_NEW, ZONE_DELETE, EDITS } edit_t;

static bool edit(edit_t e)
{
	channel_t c;
	zone_t z;
	uint16_t n = e == NAME_P25 ? P25_CH : e == NAME_NXDN ? NXDN_CH : e == NAME_FAR ? FAR_CH : 4u;

	switch (e) {
	case KEY:
		return cp_done(codeplug_kv_set(CODEPLUG_KEY_HOME_FN, "new", 4));
	case NAME_P25:
	case NAME_NXDN:
	case NAME_FAR:
	case NAME_NEAR: {
		if (!cp_good(codeplug_channel(n, &c))) {
			return false;
		}
		p25_conv_t p;
		nxdn_conv_cfg_t x;	// read under the name the tag has

		if ((e == NAME_P25 && !p25_conv_params(n, &c, &p)) || (e == NAME_NXDN && !nxdn_conv_load(n, &c, &x))) {
			return false;
		}
		strcpy(c.name, "Renamed");
		if (e == NAME_P25) {
			return cp_done(p25_conv_save(n, &c, &p));
		}
		if (e == NAME_NXDN) {
			return cp_done(nxdn_conv_save(n, &c, &x.conv));
		}
		return cp_done(codeplug_set_channel(n, &c));
	}
	case DELETE:
		return cp_done(codeplug_delete_channel(GONE_CH));
	case ZONE_NAME:
		if (!cp_good(codeplug_zone(1, &z)) || z.members_unread) {
			return false;
		}
		strcpy(z.name, "Trip");
		return cp_done(codeplug_set_zone(1, &z));
	case ZONE_NEW:
		memset(&z, 0, sizeof(z));
		strcpy(z.name, "Third");
		z.count = 2;
		z.channels[0] = 1;
		z.channels[1] = 4;
		return cp_done(codeplug_set_zone(2, &z));
	case ZONE_DELETE:
		return cp_done(codeplug_delete_zone(1));
	case EDITS:
		break;
	}
	return false;
}

// Edits elsewhere: a channel, whose record shares a sector with others, and a key
static bool next_channel(void)
{
	channel_t c = make("Next", 446000000u);

	return cp_done(codeplug_set_channel(NEXT_CH, &c));
}

static bool next_key(void) { return cp_done(codeplug_kv_set(CODEPLUG_KEY_ARS_SERVER, "nxt", 4)); }

static void put_back(void)
{
	well();
	memcpy(sim_flash_data, before, FLASH_SIZE);
	start();
}

typedef enum { ONE_CALL, READS_FROM, FAULTS } fault_t;
static unsigned refused, unread;	// next edits refused, and looks that found something unread

// False once the fault comes after the edit's last call
static bool one(edit_t e, fault_t f, uint32_t k, bool restart, const world_t *old, const world_t *neu)
{
	static world_t w, next_old, next_neu;

	snprintf(where, sizeof where, "replace %d edit %d fault %d at %u restart %d", flash.replace != NULL, e, f,
		 (unsigned)k, restart);
	put_back();
	if (f == ONE_CALL) {
		sim_flash_fault(SIM_FAIL, k);
	} else {
		sim_flash_fail_reads(k, UINT32_MAX);
	}
	bool ok = edit(e);
	bool hit = f == ONE_CALL ? sim_flash_faulted() : sim_flash_unread() != 0;

	if (!hit) {
		CHECK(ok);
		return false;
	}
	look(&w);	// the fault still on: what reads is right
	judge(&w, old, neu, true, true);
	well();
	look(&w);	// and with the flash well again, before anything else is saved
	judge(&w, old, neu, true, true);
	for (unsigned i = 0; i < CHANNELS; i++) {
		unread += w.ch[i].a == UNREAD;
	}
	if (restart) {
		start();
		look(&w);
		judge(&w, old, neu, false, true);
	}
	bool done = next_channel();

	refused += !done;
	next_old = *old;
	next_neu = *neu;
	next_old.ch[1].ch = next_neu.ch[1].ch = make("Next", 446000000u);
	if (!done) {
		look(&w);
		judge(&w, old, neu, true, true);
		CHECK(next_channel());
	}
	if (!next_key()) {
		refused++;
		CHECK(next_key());
	}
	memcpy(next_old.late.v, "nxt", 4);
	memcpy(next_neu.late.v, "nxt", 4);
	look(&w);
	judge(&w, &next_old, &next_neu, false, true);
	start();
	look(&w);
	judge(&w, &next_old, &next_neu, false, true);
	return true;
}

int main(void)
{
	static world_t old, neu[EDITS];

	for (int r = 0; r < 2; r++) {
		base();
		flash.replace = r != 0 ? t_replace : NULL;
		look(&old);
		for (unsigned e = 0; e < EDITS; e++) {
			put_back();
			CHECK(edit((edit_t)e));
			look(&neu[e]);
			CHECK(neu[e].ch[4].len == 7 && memcmp(&neu[e].ch[4].block[5], "\x81\x12", 2) == 0);
			CHECK(neu[e].ch[5].len == 5 && memcmp(&neu[e].ch[5].block[3], "\x01\x12", 2) == 0);
		}
		for (unsigned e = 0; e < EDITS; e++) {
			for (int f = 0; f < FAULTS; f++) {
				uint32_t k = 0;

				while (one((edit_t)e, (fault_t)f, k, false, &old, &neu[e]) &&
				       one((edit_t)e, (fault_t)f, k, true, &old, &neu[e])) {
					k++;
				}
				if (r == 0 && getenv("VERBOSE") != NULL)
					printf("edit %u fault %d: %u calls\n", e, f, (unsigned)k);
			}
		}
		put_back();
		sim_flash_free();
	}
	CHECK(unread != 0);
	printf("# unfinishedSaveTest: %d checks, %d failures; %u edits refused once, %u channels unread\n", checks, failures,
	       refused, unread);
	return failures != 0;
}
