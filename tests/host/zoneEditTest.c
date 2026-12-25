// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Zone editing (core/codeplug/zone_edit.c) on the real codeplug over a simulated NOR flash: the zone_t helpers, a
// channel added, removed and moved, a new channel written and added in one step, zones created, copied, renamed and
// deleted, the virtual "All channels" zone kept when the first zone is made, where an added zone lands, the limits.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codeplug/codeplug.h"
#include "codeplug/zone_edit.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_tag.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define FLASH_SIZE	0x200000u
#define EE		0x000000u
#define FL		0x020000u

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = 0x19000u,
	.openfw_eeprom = EE, .openfw_flash = FL, .openfw_end = FLASH_SIZE,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
};

static band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };

const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 9, .flash = &sim_flash };

static void fresh(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	settings_init();
	codeplug_init();
}

// Power on again after a cut: the storage journal, the settings, the codeplug, then what the radio core does first
static void boot_again(void)
{
	sim_flash_power_on();
	CHECK(storage_init());
	settings_init();
	codeplug_init();
	zone_edit_settle();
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
	return c;
}

static zone_t zone_of(const char *name, const uint16_t *ch, uint16_t n)
{
	zone_t z;
	memset(&z, 0, sizeof(z));
	strncpy(z.name, name, CODEPLUG_NAME_LEN);
	for (uint16_t i = 0; i < n; i++)
		z.channels[z.count++] = ch[i];
	return z;
}

// The zone at index holds exactly these channels, in this order
static bool holds(uint16_t index, const uint16_t *ch, uint16_t n)
{
	zone_t z;
	if (!cp_good(codeplug_zone(index, &z)) || z.count != n)
		return false;
	for (uint16_t i = 0; i < n; i++)
		if (z.channels[i] != ch[i])
			return false;
	return true;
}

static bool named(uint16_t index, const char *name)
{
	zone_t z;
	return cp_good(codeplug_zone(index, &z)) && strcmp(z.name, name) == 0;
}

static void test_list(void)
{
	zone_t z = zone_of("L", (const uint16_t[]){ 5, 6, 7 }, 3);
	CHECK(zone_list_find(&z, 6) == 1 && zone_list_find(&z, 9) == -1);
	CHECK(zone_list_insert(&z, 0, 9, 80) == ZONE_EDIT_OK);			// first
	CHECK(zone_list_insert(&z, 4, 10, 80) == ZONE_EDIT_OK);		// appended
	CHECK(zone_list_insert(&z, 2, 11, 80) == ZONE_EDIT_OK);		// between
	CHECK(z.count == 6 && z.channels[0] == 9 && z.channels[1] == 5 && z.channels[2] == 11 && z.channels[3] == 6 &&
	      z.channels[5] == 10);
	CHECK(zone_list_insert(&z, 7, 12, 80) == ZONE_EDIT_NO_CHANNEL);	// past the end
	CHECK(zone_list_insert(&z, 0, 0, 80) == ZONE_EDIT_NO_CHANNEL);
	CHECK(zone_list_insert(&z, 0, 6, 80) == ZONE_EDIT_IN_ZONE);
	CHECK(zone_list_insert(&z, 0, 12, 6) == ZONE_EDIT_FULL);		// at its capacity
	CHECK(z.count == 6);
	CHECK(zone_list_move(&z, 0, -1) == ZONE_EDIT_EDGE && zone_list_move(&z, 5, 1) == ZONE_EDIT_EDGE);
	CHECK(zone_list_move(&z, 6, 1) == ZONE_EDIT_NO_CHANNEL);
	CHECK(zone_list_move(&z, 0, 1) == ZONE_EDIT_OK && z.channels[0] == 5 && z.channels[1] == 9);
	CHECK(zone_list_move(&z, 5, -1) == ZONE_EDIT_OK && z.channels[4] == 10 && z.channels[5] == 7);
	CHECK(zone_list_remove(&z, 6) == ZONE_EDIT_NO_CHANNEL);
	CHECK(zone_list_remove(&z, 0) == ZONE_EDIT_OK && z.count == 5 && z.channels[0] == 9 && z.channels[4] == 7);
	CHECK(zone_list_remove(&z, 4) == ZONE_EDIT_OK && z.count == 4 && z.channels[3] == 10);
	// A full zone_t
	zone_t f;
	memset(&f, 0, sizeof(f));
	for (uint16_t i = 0; i < CODEPLUG_ZONE_MAX; i++)
		f.channels[f.count++] = (uint16_t)(i + 1u);
	CHECK(zone_list_insert(&f, 0, 200, 999) == ZONE_EDIT_FULL);

	char name[CODEPLUG_NAME_LEN + 1];
	zone_copy_name(name, "Local");
	CHECK(strcmp(name, "Local 2") == 0);
	zone_copy_name(name, "Northeast Region");	// 16 characters: cut to 14
	CHECK(strcmp(name, "Northeast Regi 2") == 0 && strlen(name) == CODEPLUG_NAME_LEN);
	zone_copy_name(name, "");
	CHECK(strcmp(name, " 2") == 0);
}

// Channels 1-6 are the built-in set; 20 and 21 are written here
static void test_codeplug(void)
{
	fresh();
	channel_t c = make("Twenty", 145500000);
	CHECK(cp_done(codeplug_set_channel(20, &c)));
	c = make("Twenty-one", 146500000);
	CHECK(cp_done(codeplug_set_channel(21, &c)));
	CHECK(!codeplug_zones_stored() && codeplug_zone_count() == 0);

	// A detour holds the settings: refused before anything is written (the codeplug stays as it was)
	zone_t z = zone_of("Local", (const uint16_t[]){ 20, 1, 3 }, 3);
	uint16_t at = 99;
#if CONFIG_RADIO_DETOUR
	CHECK(settings_hold());
	CHECK(zone_edit_create(&z, &at) == ZONE_EDIT_FAILED && zone_edit_new("Held", NULL) == ZONE_EDIT_FAILED &&
	      zone_edit_copy(0, NULL) == ZONE_EDIT_FAILED);
	CHECK(!codeplug_zones_stored() && codeplug_zone_count() == 0 && at == 99);
	settings_release(true);
#endif

	// All channels is read-only: no edit but a copy (a stored zone) and a new channel (written, in no zone)
	CHECK(zone_edit_rename(CODEPLUG_ZONE_ALL, "Mine") == ZONE_EDIT_NO_ZONE);
	CHECK(zone_edit_insert(CODEPLUG_ZONE_ALL, 0, 1) == ZONE_EDIT_NO_ZONE);
	CHECK(zone_edit_delete(CODEPLUG_ZONE_ALL) == ZONE_EDIT_NO_ZONE);
	CHECK(zone_edit_create(&z, &at) == ZONE_EDIT_OK && at == 0);	// the first stored zone: nothing moves
	CHECK(zone_edit_delete(0) == ZONE_EDIT_OK && !codeplug_zones_stored());
	// Its copy is the first stored zone, then the new one after it
	CHECK(zone_edit_copy(CODEPLUG_ZONE_ALL, &at) == ZONE_EDIT_OK && at == 0);
	CHECK(zone_edit_create(&z, &at) == ZONE_EDIT_OK && at == 1);
	CHECK(codeplug_zones_stored() && codeplug_zone_count() == 2);
	CHECK(named(0, "All channels 2") && holds(0, (const uint16_t[]){ 1, 2, 3, 4, 5, 6, 20, 21 }, 8));
	CHECK(named(1, "Local") && holds(1, (const uint16_t[]){ 20, 1, 3 }, 3));

	// Add, move, remove
	uint32_t s0 = codeplug_serial();
	CHECK(zone_edit_insert(1, 1, 21) == ZONE_EDIT_OK);
	CHECK(codeplug_serial() != s0);
	CHECK(holds(1, (const uint16_t[]){ 20, 21, 1, 3 }, 4));
	CHECK(zone_edit_insert(1, 4, 2) == ZONE_EDIT_OK && holds(1, (const uint16_t[]){ 20, 21, 1, 3, 2 }, 5));
	CHECK(zone_edit_insert(1, 0, 21) == ZONE_EDIT_IN_ZONE);
	CHECK(zone_edit_insert(1, 0, 99) == ZONE_EDIT_NO_CHANNEL);		// not stored
	CHECK(zone_edit_insert(5, 0, 2) == ZONE_EDIT_NO_ZONE);
	CHECK(zone_edit_move(1, 0, 1) == ZONE_EDIT_OK && holds(1, (const uint16_t[]){ 21, 20, 1, 3, 2 }, 5));
	CHECK(zone_edit_move(1, 4, -1) == ZONE_EDIT_OK && holds(1, (const uint16_t[]){ 21, 20, 1, 2, 3 }, 5));
	CHECK(zone_edit_move(1, 4, 1) == ZONE_EDIT_EDGE && zone_edit_move(1, 0, -1) == ZONE_EDIT_EDGE);
	CHECK(zone_edit_remove(1, 2) == ZONE_EDIT_OK && holds(1, (const uint16_t[]){ 21, 20, 2, 3 }, 4));
	CHECK(zone_edit_remove(1, 4) == ZONE_EDIT_NO_CHANNEL);
	CHECK(cp_good(codeplug_channel(1, &c)));		// removed from the zone only: the channel stays

	// Rename
	CHECK(zone_edit_rename(1, "") == ZONE_EDIT_NO_NAME);
	CHECK(zone_edit_rename(1, "Hotspot and more!") == ZONE_EDIT_OK && named(1, "Hotspot and more"));	// cut to 16
	CHECK(zone_edit_rename(7, "X") == ZONE_EDIT_NO_ZONE);

	// Copy: the same channels, the name with " 2"
	CHECK(zone_edit_copy(1, &at) == ZONE_EDIT_OK && at == 2);
	CHECK(named(2, "Hotspot and mo 2") && holds(2, (const uint16_t[]){ 21, 20, 2, 3 }, 4));
	CHECK(zone_edit_copy(9, &at) == ZONE_EDIT_NO_ZONE);

	// A new channel written and added in one step, after position 0
	uint16_t free_n = unread_as_none(codeplug_free_channel());
	CHECK(free_n == 7);
	c = make("Twenty-one 2", 146500000);
	CHECK(zone_edit_add_new(1, 1, free_n, &c, 0) == ZONE_EDIT_OK);
	CHECK(holds(1, (const uint16_t[]){ 21, 7, 20, 2, 3 }, 5));
	channel_t back;
	CHECK(cp_good(codeplug_channel(7, &back)) && strcmp(back.name, "Twenty-one 2") == 0);
	CHECK(zone_edit_add_new(1, 0, 7, &c, 0) == ZONE_EDIT_NO_FREE);	// a stored channel is never overwritten
	CHECK(zone_edit_add_new(1, 0, 0, &c, 0) == ZONE_EDIT_NO_FREE);
	CHECK(zone_edit_add_new(1, 9, 8, &c, 0) == ZONE_EDIT_NO_CHANNEL && !cp_good(codeplug_channel(8, &back)));

	// Delete, then a new zone takes the free record: it lands at index 0, not last
	CHECK(zone_edit_delete(0) == ZONE_EDIT_OK && codeplug_zone_count() == 2 && named(0, "Hotspot and more"));
	CHECK(zone_edit_delete(5) == ZONE_EDIT_NO_ZONE);
	z = zone_of("New", (const uint16_t[]){ 6 }, 1);
	CHECK(zone_edit_create(&z, &at) == ZONE_EDIT_OK && at == 0 && named(0, "New") && named(1, "Hotspot and more"));
	z.name[0] = 0;
	CHECK(zone_edit_create(&z, &at) == ZONE_EDIT_NO_NAME);

	// A new empty zone (Zones > Create New Zone), then a channel added to it
	zone_op_t op;
	memset(&op, 0, sizeof op);
	op.kind = ZONE_OP_NEW;
	strcpy(op.name, "Empty");
	CHECK(zone_edit_apply(&op, &at) == ZONE_EDIT_OK && at == 3 && named(3, "Empty"));
	CHECK(cp_good(codeplug_zone(3, &z)) && z.count == 0);
	CHECK(zone_edit_insert(3, 0, 6) == ZONE_EDIT_OK && holds(3, (const uint16_t[]){ 6 }, 1));
	CHECK(zone_edit_new("", &at) == ZONE_EDIT_NO_NAME && codeplug_zone_count() == 4);

	// The same after a reboot
	CHECK(codeplug_init() == CODEPLUG_OPENFW);
	CHECK(codeplug_zone_count() == 4 && holds(1, (const uint16_t[]){ 21, 7, 20, 2, 3 }, 5));
	CHECK(named(3, "Empty") && holds(3, (const uint16_t[]){ 6 }, 1));
	CHECK(codeplug_zone_capacity() == CODEPLUG_ZONE_MAX);
	CHECK(sim_flash_violations() == 0);
}

static uint16_t prio(uint16_t index)
{
	zone_t z;
	return cp_good(codeplug_zone(index, &z)) ? z.priority : 0xFFFFu;
}

static int prio_key(uint16_t slot)
{
	uint8_t v[4];
	int n = unread_as_no_length(codeplug_kv_get((uint16_t)(CODEPLUG_KEY_ZONE_PRIO + slot), v, sizeof(v)));
	return n == 2 ? v[0] | v[1] << 8 : n < 0 ? -1 : -2;
}

// The zone scan's priority channel (zone_edit_priority): a key beside the zone record (CODEPLUG_KEY_ZONE_PRIO + the
// record's slot), so the record's format stays as it is
static void test_priority(void)
{
	fresh();
	channel_t c = make("Twenty", 145500000);
	CHECK(cp_done(codeplug_set_channel(20, &c)));
	zone_t z = zone_of("A", (const uint16_t[]){ 1, 2, 3 }, 3);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);
	z = zone_of("B", (const uint16_t[]){ 20, 1, 3 }, 3);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);
	CHECK(prio(0) == 0 && prio(1) == 0 && prio_key(0) == -1 && prio_key(1) == -1);

	uint32_t s0 = codeplug_serial();
	CHECK(zone_edit_priority(1, 3, true) == ZONE_EDIT_OK && prio(1) == 3 && prio(0) == 0);
	CHECK(prio_key(1) == 3 && codeplug_serial() != s0);	// the radio reads the zone again
	CHECK(zone_edit_priority(1, 2, true) == ZONE_EDIT_NO_CHANNEL && prio(1) == 3);	// not in the zone
	CHECK(zone_edit_priority(1, 20, false) == ZONE_EDIT_OK && prio(1) == 3);	// clears only its own mark
	CHECK(zone_edit_priority(1, 20, true) == ZONE_EDIT_OK && prio(1) == 20);	// one per zone: replaced
	CHECK(zone_edit_priority(9, 20, true) == ZONE_EDIT_NO_ZONE);
	CHECK(zone_edit_priority(CODEPLUG_ZONE_ALL, 1, true) == ZONE_EDIT_NO_ZONE);
	zone_op_t op;
	memset(&op, 0, sizeof op);
	op.kind = ZONE_OP_PRIORITY;
	op.channel = 2;
	op.dir = 1;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_OK && prio(0) == 2);

	// Kept through a restart, a rename, a move and a copy
	boot_again();
	CHECK(prio(0) == 2 && prio(1) == 20);
	CHECK(zone_edit_rename(1, "B2") == ZONE_EDIT_OK && zone_edit_move(1, 0, 1) == ZONE_EDIT_OK && prio(1) == 20);
	uint16_t at = 99;
	CHECK(zone_edit_copy(1, &at) == ZONE_EDIT_OK && at == 2 && prio(2) == 20 && prio_key(2) == 20);

	// Gone with its channel, and cleared
	CHECK(holds(1, (const uint16_t[]){ 1, 20, 3 }, 3));
	CHECK(zone_edit_remove(1, 1) == ZONE_EDIT_OK && prio(1) == 0 && prio_key(1) == -1);
	CHECK(zone_edit_priority(0, 2, false) == ZONE_EDIT_OK && prio(0) == 0 && prio_key(0) == -1);

	// A deleted zone's key goes too: a zone added in its record later starts with none
	CHECK(zone_edit_delete(2) == ZONE_EDIT_OK && prio_key(2) == -1);
	z = zone_of("C", (const uint16_t[]){ 20, 1 }, 2);
	CHECK(zone_edit_create(&z, &at) == ZONE_EDIT_OK && at == 2 && prio(2) == 0);

	// A key written by another editor: read at once (the key area's serial moves), and none while its channel isn't
	// in the zone
	CHECK(cp_done(codeplug_kv_set(CODEPLUG_KEY_ZONE_PRIO + 2, (const uint8_t[]){ 6, 0 }, 2)) && prio(2) == 0);
	CHECK(cp_done(codeplug_kv_set(CODEPLUG_KEY_ZONE_PRIO + 2, (const uint8_t[]){ 1, 0 }, 2)) && prio(2) == 1);
	CHECK(sim_flash_violations() == 0);
}

// A full zone refuses a new channel before writing it, so none is left behind in no zone
static void test_full(void)
{
	fresh();
	channel_t c = make("C", 145000000);
	zone_t z;
	memset(&z, 0, sizeof(z));
	strcpy(z.name, "Full");
	for (uint16_t n = 1; n <= CODEPLUG_ZONE_MAX; n++) {
		CHECK(cp_done(codeplug_set_channel(n, &c)));
		z.channels[z.count++] = n;
	}
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);
	uint16_t full = (uint16_t)(codeplug_zone_count() - 1u);
	CHECK(cp_good(codeplug_zone(full, &z)) && z.count == CODEPLUG_ZONE_MAX);
	CHECK(cp_done(codeplug_set_channel(100, &c)));
	CHECK(zone_edit_insert(full, 0, 100) == ZONE_EDIT_FULL);
	uint16_t n = unread_as_none(codeplug_free_channel());
	CHECK(zone_edit_add_new(full, 0, n, &c, 0) == ZONE_EDIT_FULL && !cp_good(codeplug_channel(n, &c)));
	// The zone limit
	uint16_t made = codeplug_zone_count();
	z = zone_of("Z", (const uint16_t[]){ 1 }, 1);
	while (made < CODEPLUG_ZONES_MAX && zone_edit_create(&z, NULL) == ZONE_EDIT_OK)
		made++;
	CHECK(made == CODEPLUG_ZONES_MAX && codeplug_zone_count() == CODEPLUG_ZONES_MAX);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_ZONES_FULL);
	CHECK(zone_edit_copy(0, NULL) == ZONE_EDIT_ZONES_FULL);
	CHECK(sim_flash_violations() == 0);
}

// No zones stored, and the codeplug only the built-in set: the edits still work (they store it first)
static void test_builtin(void)
{
	fresh();
	CHECK(codeplug_source() == CODEPLUG_BUILTIN);
	CHECK(zone_edit_delete(0) == ZONE_EDIT_NO_ZONE);	// no zone stored
	channel_t c = make("Copy", 146000000);
	uint16_t n = unread_as_none(codeplug_free_channel());
	CHECK(zone_edit_add_new(0, 0, n, &c, 0) == ZONE_EDIT_NO_ZONE);
	// A new channel in All channels: written (the built-in set stored first), no zone made
	CHECK(zone_edit_add_new(CODEPLUG_ZONE_ALL, 0, n, &c, 0) == ZONE_EDIT_OK);
	CHECK(codeplug_source() == CODEPLUG_OPENFW && !codeplug_zones_stored() && codeplug_zone_count() == 0);
	CHECK(codeplug_all_count() == 7 && codeplug_all_pos(n) == 6);
	CHECK(zone_edit_add_new(CODEPLUG_ZONE_ALL, 0, n, &c, 0) == ZONE_EDIT_NO_FREE);	// never over a channel
	CHECK(zone_edit_rename(CODEPLUG_ZONE_ALL, "Mine") == ZONE_EDIT_NO_ZONE);

	// Copy All channels of a stored codeplug without zones
	fresh();
	CHECK(cp_done(codeplug_set_channel(9, &c)));
	uint16_t at = 99;
	CHECK(zone_edit_copy(CODEPLUG_ZONE_ALL, &at) == ZONE_EDIT_OK && at == 0 && codeplug_zone_count() == 1);
	CHECK(named(0, "All channels 2") && holds(0, (const uint16_t[]){ 1, 2, 3, 4, 5, 6, 9 }, 7));
	// More channels than a zone holds: no copy cut short
	for (uint16_t k = 100; k < 100u + CODEPLUG_ZONE_MAX; k++) {
		CHECK(cp_done(codeplug_set_channel(k, &c)));
	}
	CHECK(codeplug_all_count() == 7u + CODEPLUG_ZONE_MAX);
	CHECK(zone_edit_copy(CODEPLUG_ZONE_ALL, &at) == ZONE_EDIT_FULL && codeplug_zone_count() == 1);
	CHECK(sim_flash_violations() == 0);
}

static void test_apply_follow(void)
{
	fresh();
	channel_t c = make("A", 145000000);
	CHECK(cp_done(codeplug_set_channel(10, &c)));
	zone_op_t op;
	memset(&op, 0, sizeof(op));
	op.kind = ZONE_OP_COPY;
	op.zone = CODEPLUG_ZONE_ALL;
	uint16_t at = 99, out;
	uint32_t s = zone_edit_shifts();
	CHECK(zone_edit_apply(&op, &at) == ZONE_EDIT_OK && at == 0 && codeplug_zone_count() == 1);
	CHECK(zone_edit_shifts() == s);		// the first stored zone moves nothing
	op.zone = 0;
	uint32_t s0 = zone_edit_shifts();
	CHECK(zone_edit_apply(&op, &at) == ZONE_EDIT_OK && at == 1 && codeplug_zone_count() == 2);
	// All channels never moves
	CHECK(zone_edit_map(s0, zone_edit_shifts(), CODEPLUG_ZONE_ALL, &out) == ZONE_MAP_KEPT && out == CODEPLUG_ZONE_ALL);
	// A zone at or after the new one moves on; one before stays
	uint32_t s1 = zone_edit_shifts();
	CHECK(s1 == s0 + 1u && !zone_edit_busy());
	CHECK(zone_edit_map(s0, s1, 0, &out) == ZONE_MAP_KEPT && out == 0);
	CHECK(zone_edit_map(s0, s1, 1, &out) == ZONE_MAP_KEPT && out == 2);
	op.kind = ZONE_OP_RENAME;
	strcpy(op.name, "Renamed");
	op.zone = 1;
	CHECK(zone_edit_apply(&op, &at) == ZONE_EDIT_OK && at == 1 && named(1, "Renamed"));
	op.kind = ZONE_OP_INSERT;
	op.zone = 1;
	op.pos = 0;
	op.channel = 10;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_IN_ZONE);	// the copy of a copy of All channels has it
	op.kind = ZONE_OP_REMOVE;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_OK);
	op.kind = ZONE_OP_MOVE;
	op.dir = 1;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_OK);
	op.kind = ZONE_OP_ADD_NEW;
	op.channel = unread_as_none(codeplug_free_channel());
	op.ch = make("New", 146000000);
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_OK);
	// 1-6 and 10, less the first, the next two swapped, the new one first
	CHECK(holds(1, (const uint16_t[]){ op.channel, 3, 2, 4, 5, 6, 10 }, 7));
	CHECK(zone_edit_shifts() == s1);	// edits inside a zone and a rename move no index
	op.kind = ZONE_OP_DELETE;
	op.zone = 0;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_OK && codeplug_zone_count() == 1 && named(0, "Renamed"));
	// After a delete the ones after it move back; the deleted index is the next zone now
	uint32_t s2 = zone_edit_shifts();
	CHECK(zone_edit_map(s1, s2, 0, &out) == ZONE_MAP_GONE && out == 0);
	CHECK(zone_edit_map(s1, s2, 3, &out) == ZONE_MAP_KEPT && out == 2);
	// Both entries at once: the copy (index 1) is index 0 now; the original zone 0 is gone
	CHECK(zone_edit_map(s0, s2, 0, &out) == ZONE_MAP_GONE && out == 0);
	// The last stored zone deleted: no stored zone, All channels is left
	op.kind = ZONE_OP_DELETE;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_OK && !codeplug_zones_stored() && codeplug_zone_count() == 0);
	CHECK(zone_edit_map(s2, zone_edit_shifts(), 0, &out) == ZONE_MAP_GONE && out == 0);
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_NO_ZONE);
	op.zone = CODEPLUG_ZONE_ALL;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_NO_ZONE);	// All channels can't be deleted
	op.kind = 0xEE;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_FAILED);
	CHECK(sim_flash_violations() == 0);
}

// The zone index log: mapping through several entries, a zone deleted then others added ahead of where it was, a
// reader too far behind
static void test_log(void)
{
	fresh();
	channel_t c = make("A", 145000000);
	CHECK(cp_done(codeplug_set_channel(10, &c)));
	zone_t z = zone_of("Zero", (const uint16_t[]){ 10 }, 1);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);	// 0 Zero
	z = zone_of("One", (const uint16_t[]){ 10 }, 1);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);	// 1 One
	z = zone_of("Two", (const uint16_t[]){ 10 }, 1);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);	// 2 Two
	z = zone_of("Three", (const uint16_t[]){ 10 }, 1);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);	// 3 Three
	uint32_t s0 = zone_edit_shifts();
	uint16_t out;
	CHECK(zone_edit_delete(1) == ZONE_EDIT_OK);		// One goes: Two 1, Three 2, slot 1 free
	z = zone_of("New", (const uint16_t[]){ 10 }, 1);
	uint16_t at = 99;
	CHECK(zone_edit_create(&z, &at) == ZONE_EDIT_OK && at == 1 && named(1, "New"));	// the free slot: ahead of Two
	uint32_t s1 = zone_edit_shifts();
	CHECK(s1 == s0 + 2u);
	CHECK(zone_edit_map(s0, s1, 0, &out) == ZONE_MAP_KEPT && out == 0);
	CHECK(zone_edit_map(s0, s1, 2, &out) == ZONE_MAP_KEPT && out == 2 && named(2, "Two"));
	CHECK(zone_edit_map(s0, s1, 3, &out) == ZONE_MAP_KEPT && out == 3 && named(3, "Three"));
	CHECK(zone_edit_map(s0, s1, 1, &out) == ZONE_MAP_GONE && out == 2);	// One's place went to Two, then New came
	CHECK(zone_edit_map(s1, s1, 3, &out) == ZONE_MAP_KEPT && out == 3);
	// The last zone deleted: its index is the count now (a reader clamps it)
	CHECK(zone_edit_delete(3) == ZONE_EDIT_OK);
	CHECK(zone_edit_map(s1, zone_edit_shifts(), 3, &out) == ZONE_MAP_GONE && out == 3 && codeplug_zone_count() == 3);
	// More entries than the log keeps
	uint32_t s2 = zone_edit_shifts();
	for (unsigned i = 0; i <= ZONE_SHIFT_LOG; i++) {
		CHECK(zone_edit_copy(0, NULL) == ZONE_EDIT_OK);
	}
	CHECK(zone_edit_map(s2, zone_edit_shifts(), 0, &out) == ZONE_MAP_LOST);
	CHECK(zone_edit_map(s2 + 1u, zone_edit_shifts(), 0, &out) == ZONE_MAP_KEPT);
	CHECK(!zone_edit_busy() && sim_flash_violations() == 0);
}

// A new zone is checked whole before anything is written (an import hands in any zone_t); Copy here's channel is
// taken back when its zone can't be written
static void test_refusals(void)
{
	fresh();
	channel_t c = make("A", 145000000);
	CHECK(cp_done(codeplug_set_channel(10, &c)));
	CHECK(cp_done(codeplug_set_channel(11, &c)));
	zone_t z = zone_of("Zero", (const uint16_t[]){ 11 }, 1);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);
	z = zone_of("One", (const uint16_t[]){ 10 }, 1);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);
	uint16_t count = codeplug_zone_count();
	uint32_t s0 = zone_edit_shifts(), serial = codeplug_serial();
	z = zone_of("Bad", (const uint16_t[]){ 10, 99 }, 2);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_NO_CHANNEL);
	z = zone_of("Twice", (const uint16_t[]){ 10, 11, 10 }, 3);
	CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_IN_ZONE);
	CHECK(codeplug_zone_count() == count && zone_edit_shifts() == s0 && codeplug_serial() == serial);
	// The zone records can't be written. The journal holds the zone, so no other save is taken: the channel stays, and
	// the next start finishes the zone with the channel in it
	sim_flash_bad_range(0x8000u, 0x8000u);
	uint16_t n = unread_as_none(codeplug_free_channel());
	CHECK(zone_edit_add_new(1, 0, n, &c, 0) == ZONE_EDIT_FAILED);
	CHECK(cp_good(codeplug_channel(n, &c)) && cp_is_unread(codeplug_zone(1, &z)));	// its sector may be half done
	sim_flash_bad_range(0, 0);
	boot_again();
	CHECK(cp_good(codeplug_channel(n, &c)) && cp_good(codeplug_zone(1, &z)) && z.count == 2 && z.channels[0] == n && z.channels[1] == 10);
	// The same without a restart: the next save finishes it
	n = unread_as_none(codeplug_free_channel());
	sim_flash_bad_range(0x8000u, 0x8000u);
	CHECK(zone_edit_remove(1, 0) == ZONE_EDIT_FAILED);
	sim_flash_bad_range(0, 0);
	CHECK(zone_edit_add_new(0, 0, n, &c, 0) == ZONE_EDIT_OK);	// finishes the removal first
	CHECK(cp_good(codeplug_zone(1, &z)) && z.count == 1 && z.channels[0] == 10);
}

static int find_named(const char *name)
{
	zone_t z;
	for (uint16_t i = 0; i < codeplug_zone_count(); i++) {
		if (cp_good(codeplug_zone(i, &z)) && strcmp(z.name, name) == 0) {
			return i;
		}
	}
	return -1;
}

// A power cut through a zone add or delete that moves indexes: after the next power on the saved zone
// in use is the same zone (deleted: the one that took its index) and the roaming flags are on the same zones. The
// settings hold zone Three in use and Two, Three and Four roaming
enum { CUT_DELETE_AHEAD, CUT_DELETE_IN_USE, CUT_ADD_AHEAD, CUT_KINDS };

static void cut_setup(int kind)
{
	fresh();
	channel_t c = make("A", 145000000);
	CHECK(cp_done(codeplug_set_channel(10, &c)));
	static const char *const names[] = { "Zero", "One", "Two", "Three", "Four" };
	for (unsigned i = 0; i < 5; i++) {
		zone_t z = zone_of(names[i], (const uint16_t[]){ 10 }, 1);
		CHECK(zone_edit_create(&z, NULL) == ZONE_EDIT_OK);	// 0 Zero, 1 One .. 4 Four
	}
	if (kind == CUT_ADD_AHEAD) {
		CHECK(zone_edit_delete(1) == ZONE_EDIT_OK);	// slot 1 free: a new zone lands ahead of Two
	}
	settings_t *st = settings_begin();
	st->zone_index = (uint16_t)find_named("Three");
	st->zone_pos = 0;
	st->channel = 10;
	memset(st->roam_zones, 0, sizeof(st->roam_zones));
	for (unsigned i = 2; i < 5; i++) {
		int zi = find_named(names[i]);
		st->roam_zones[zi / 8] |= (uint8_t)(1u << (zi % 8));
	}
	settings_end(1);
	CHECK(settings_flush());
}

static void cut_op(int kind)
{
	if (kind == CUT_ADD_AHEAD) {
		zone_t z = zone_of("New", (const uint16_t[]){ 10 }, 1);
		zone_edit_create(&z, NULL);
	} else {
		zone_edit_delete(kind == CUT_DELETE_AHEAD ? 1 : 3);
	}
}

// The saved indexes against the zone list now. Returns false on a mismatch
static bool cut_consistent(int kind, uint32_t cut, uint32_t total)
{
	settings_t st;
	settings_read(&st);
	int three = find_named("Three");
	uint16_t n = codeplug_zone_count();
	uint16_t want = three >= 0 ? (uint16_t)three : (uint16_t)(3u < n ? 3u : n - 1u);
	bool ok = st.zone_index == want && st.zone_jrn_kind == SETTINGS_ZONE_JRN_NONE;
	for (uint16_t z = 0; z < SETTINGS_ROAM_ZONE_BYTES * 8u; z++) {
		bool flag = (st.roam_zones[z / 8u] & (1u << (z % 8u))) != 0;
		bool roaming = (int)z == find_named("Two") || (int)z == find_named("Three") || (int)z == find_named("Four");
		ok = ok && flag == roaming;
	}
	if (!ok) {
		printf("FAIL zone power cut: kind %d, cut after %u of %u units: zone_index %u (want %u), roam %02x\n", kind,
		       cut, total, st.zone_index, want, st.roam_zones[0]);
	}
	return ok;
}

static void test_power_cut(void)
{
	for (int kind = 0; kind < CUT_KINDS; kind++) {
		cut_setup(kind);
		uint8_t *snapshot = malloc(FLASH_SIZE);
		memcpy(snapshot, sim_flash_data, FLASH_SIZE);
		uint32_t u0 = sim_flash_units();
		cut_op(kind);
		uint32_t total = sim_flash_units() - u0;
		CHECK(total > 0);
		boot_again();
		CHECK(cut_consistent(kind, 0, total));		// no cut
		CHECK(find_named("Three") == (kind == CUT_DELETE_IN_USE ? -1 : kind == CUT_ADD_AHEAD ? 3 : 2));
		int done = 0, not_done = 0;
		// Every unit at the start and the end (the settings records), every 17th in the sector copies between
		for (uint32_t cut = 1; cut <= total; cut += cut < 600u || total - cut < 600u ? 1u : 17u) {
			memcpy(sim_flash_data, snapshot, FLASH_SIZE);
			boot_again();
			sim_flash_cut_after(cut);
			cut_op(kind);
			boot_again();
			if (!cut_consistent(kind, cut, total)) {
				failures++;
			}
			uint16_t n = codeplug_zone_count();
			if (kind == CUT_ADD_AHEAD ? n == 5 : n == 4) {
				done++;
			} else {
				not_done++;
			}
		}
		CHECK(done > 0 && not_done > 0);	// cuts on both sides of the zone write
		free(snapshot);
	}
	CHECK(sim_flash_violations() == 0);
}

// A note left by a power cut, and a start that can't read the zones: the saved indexes and the note stay, since "no
// zones" would be taken for the change made (or not made). The next start with the zones read finishes it
static void test_settle_unread(void)
{
	for (int kind = 0; kind < CUT_KINDS; kind++) {
		for (int made = 0; made < 2; made++) {
			settings_t before, st;

			cut_setup(kind);
			zone_settle_begin(kind != CUT_ADD_AHEAD, kind == CUT_DELETE_IN_USE ? 3 : 1);	// the add takes index 1
			if (made) {	// the zone write alone, as a cut right after it leaves it
				zone_t z = zone_of("New", (const uint16_t[]){ 10 }, 1);
				CHECK(cp_done(kind == CUT_ADD_AHEAD ? codeplug_set_zone(codeplug_zone_count(), &z) :
					      codeplug_delete_zone(kind == CUT_DELETE_IN_USE ? 3 : 1)));
			}
			settings_read(&before);
			CHECK(before.zone_jrn_kind != SETTINGS_ZONE_JRN_NONE);
			sim_flash_bad_read(EE + 0x8010u, 32u);
			(void)codeplug_reload();
			zone_edit_settle();
			settings_read(&st);
			CHECK(st.zone_jrn_kind == before.zone_jrn_kind && st.zone_jrn_index == before.zone_jrn_index &&
			      st.zone_jrn_count == before.zone_jrn_count && st.zone_index == before.zone_index &&
			      memcmp(st.roam_zones, before.roam_zones, sizeof st.roam_zones) == 0);
			sim_flash_bad_read(0, 0);
			boot_again();
			CHECK(cut_consistent(kind, 0, 0));
		}
	}
}

// Copy here of a channel of a kind: the copy written and put in the zone takes the source's tag in the same op
static void test_add_copy_tag(void)
{
	fresh();
	channel_t c = make("Kind Ch", 451000000);
	c.mode = RADIO_MODE_DMR;
	c.rx_only = true;
	CHECK(cp_done(codeplug_set_channel(1, &c)));
	codeplug_tag_t t = { .kind = 0x80u, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };
	const uint8_t blk[2] = { 9, 8 };
	CHECK(cp_done(codeplug_tag_write(1, "Kind Ch", &t, blk, sizeof blk)));
	zone_t z = zone_of("Z", (const uint16_t[]){ 1 }, 1);
	uint16_t at;
	CHECK(zone_edit_create(&z, &at) == ZONE_EDIT_OK);
	zone_op_t op;
	memset(&op, 0, sizeof op);
	op.kind = ZONE_OP_ADD_NEW;
	op.zone = at;
	op.pos = 1;
	op.channel = unread_as_none(codeplug_free_channel());
	CHECK(cp_good(codeplug_channel(1, &op.ch)) && op.ch.kind == 0x80u && !op.ch.rx_only);
	strcpy(op.ch.name, "Kind Ch 2");
	op.from = 1;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_OK && holds(at, (const uint16_t[]){ 1, op.channel }, 2));
	channel_t back;
	CHECK(cp_good(codeplug_channel(op.channel, &back)) && back.kind == 0x80u && !back.rx_only);
	CHECK(cp_good(codeplug_tag_read(op.channel, &t)) && t.check == codeplug_name_check("Kind Ch 2") && t.len == 7);
	// Without its source nothing is written, and the op says it failed
	op.channel = unread_as_none(codeplug_free_channel());
	strcpy(op.ch.name, "Kind Ch 3");
	op.from = 9;
	CHECK(zone_edit_apply(&op, NULL) == ZONE_EDIT_FAILED);
	CHECK(cp_absent(codeplug_channel(op.channel, &back)) && holds(at, (const uint16_t[]){ 1, (uint16_t)(op.channel - 1u) }, 2));
}

// Start-up with a held save of the channel bitmap, whose sector is erased: the channels look gone. Any save then
// finishes it, and an edit after that must not write the bitmaps from what start-up read
static void test_held_bitmap(void)
{
	channel_t c;
	const uint16_t other = 300;	// in another bank, which keeps the codeplug from looking blank

	for (unsigned run = 0; run < 6; run++) {
		unsigned how = run / 2u;
		bool blank = run & 1u;
		fresh();
		for (uint16_t n = 10; n < 13; n++) {
			c = make("Kept", 451000000u + n * 12500u);
			CHECK(cp_done(codeplug_set_channel(n, &c)));
		}
		CHECK(blank || cp_done(codeplug_set_channel(other, &c)));
		sim_flash_bad_range(EE + 0x3000u, STORAGE_SECTOR);
		CHECK(!cp_done(codeplug_set_channel(13, &c)));
		boot_again();
		CHECK(codeplug_source() == (blank ? CODEPLUG_BUILTIN : CODEPLUG_OPENFW));
		sim_flash_bad_range(0, 0);
		c = make("New", 452000000u);
		if (how == 0) {
			CHECK(cp_done(codeplug_kv_set(0x7001u, "x", 1)));
		} else if (how == 1) {
			CHECK(storage_write(FL + 0x87620u, "x", 1));
		}
		// The first edit is refused, as what the user saw was the damaged state. The next one keeps every channel
		CHECK(!cp_done(codeplug_set_channel(14, &c)));
		CHECK(cp_done(codeplug_set_channel(14, &c)));
		for (unsigned again = 0; again < 2; again++) {
			for (uint16_t n = 10; n < 15; n++) {
				if (n == 13) {
					// Its record's save failed, before its in-use bit
					CHECK(!cp_good(codeplug_channel(n, &c)));
					continue;
				}
				CHECK(cp_good(codeplug_channel(n, &c)) && strcmp(c.name, n == 14 ? "New" : "Kept") == 0);
			}
			CHECK((blank || cp_good(codeplug_channel(other, &c))) && codeplug_source() == CODEPLUG_OPENFW);
			boot_again();
		}
	}
}

int main(void)
{
	test_list();
	test_codeplug();
	test_priority();
	test_full();
	test_builtin();
	test_apply_follow();
	test_log();
	test_refusals();
	test_power_cut();
	test_settle_unread();
	test_add_copy_tag();
	test_held_bitmap();
	if (failures) {
		printf("zoneEditTest: %d failures\n", failures);
		return 1;
	}
	printf("zoneEditTest: all passed\n");
	return 0;
}
