// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A P25 or NXDN channel with a key whose base record is a channel of its own (tag flag bit 1, docs/spec/channel-modes.md
// 2.4) and may transmit: at every power cut and every failed flash call inside an edit it is the old channel, the new
// one, or one that only receives. The plain record never transmits in the kind's place, unless making the channel
// plain is the edit, and then only once the edit is complete.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_tag.h"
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

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x2000u, .journal_addr = 0x19000u,
	.openfw_eeprom = 0, .openfw_flash = 0x20000u, .openfw_end = FLASH_SIZE,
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

#define CH	100u	// its record, its in-use bit and its tag lie in three sectors
#define OTHER	1u
#define OLD	"Mixed"
#define NEW	"Renamed"

typedef enum { RENAME, KIND, KIND_RENAME, PLAIN, PLAIN_RENAME, OVER, DELETE, EDITS } edit_t;
typedef enum { CUT, ONE_CALL, ONE_READ, READS_FROM, FAULTS } fault_t;

// The power cuts to try: the first two units of every flash call of the edit, its middle and its last
#define CUTS	2000u
static uint32_t cuts[CUTS], cut_count, first_unit;
static bool noting;

static void note_call(uint32_t from)
{
	const uint32_t at[] = { from + 1u, from + 2u, (from + sim_flash_units() + 1u) / 2u, sim_flash_units() };
	for (unsigned i = 0; noting && i < 4; i++) {
		if (at[i] > from && at[i] <= sim_flash_units() && (cut_count == 0 || at[i] - first_unit > cuts[cut_count - 1u])) {
			CHECK(cut_count < CUTS);
			cuts[cut_count++] = at[i] - first_unit;
		}
	}
}

static bool t_write(uint32_t addr, const void *buf, uint32_t len)
{
	uint32_t from = sim_flash_units();
	bool ok = sim_flash.write(addr, buf, len);
	note_call(from);
	return ok;
}

static bool t_erase(uint32_t addr)
{
	uint32_t from = sim_flash_units();
	bool ok = sim_flash.erase(addr);
	note_call(from);
	return ok;
}

static uint8_t kind;	// the channel's before the edit
static uint8_t before[FLASH_SIZE];
static unsigned holds;

static void start(void)
{
	storage_init();
	settings_init();
	codeplug_reload();
}

static void well(void)
{
	sim_flash_fault(SIM_NO_FAULT, 0);
	sim_flash_fail_reads(0, 0);
	sim_flash_cut_after(0);
	sim_flash_power_on();
}

static channel_t make(const char *name)
{
	channel_t c;

	memset(&c, 0, sizeof(c));
	strncpy(c.name, name, CODEPLUG_NAME_LEN);
	c.rx_hz = c.tx_hz = 145500000u;
	c.mode = RADIO_MODE_FM;
	c.bw = RADIO_BW_12K5;
	c.power = CODEPLUG_POWER_DEFAULT;
	c.color_code = c.timeslot = 1;
	c.system = CODEPLUG_SYSTEM_NONE;
	return c;
}

// The block bytes that make it a channel with a key: NXDN's cipher and key ID, P25's bytes after those this firmware
// writes
static const uint8_t block[2][8] = { { 0x93, 0x82, 0x93, 0x82, 0, 0x81, 0x12 }, { 0, 5, 0, 1, 0x12 } };
static uint16_t block_len(void) { return kind == CODEPLUG_KIND_P25 ? 7 : 5; }
static const uint8_t *block_of(void) { return block[kind == CODEPLUG_KIND_P25 ? 0 : 1]; }

static void base(void)
{
	codeplug_tag_t t = { .kind = kind, .system = CODEPLUG_SYSTEM_NONE,
			     .flags = CODEPLUG_TAG_TX | CODEPLUG_TAG_BASE_OWN };
	channel_t c = make(OLD), o = make("Other");

	memset(sim_flash_data, 0xFF, FLASH_SIZE);
	start();
	CHECK(cp_done(codeplug_set_channel(OTHER, &o)));
	CHECK(cp_done(codeplug_set_channel(CH, &c)));
	CHECK(cp_done(codeplug_tag_write(CH, OLD, &t, block_of(), block_len())));
	CHECK(cp_good(codeplug_channel(CH, &c)) && c.kind == kind && !c.rx_only);
	settings_flush();
	memcpy(before, sim_flash_data, FLASH_SIZE);
}

static bool wants_plain(edit_t e) { return e == PLAIN || e == PLAIN_RENAME || e == OVER; }

// The channel as the edit makes it. Only the edit's own fields differ from the one read before it
static channel_t wanted(edit_t e, const channel_t *was)
{
	channel_t c = *was;

	if (e == RENAME || e == KIND_RENAME || e == PLAIN_RENAME) {
		strcpy(c.name, NEW);
	}
	if (e == KIND || e == KIND_RENAME) {
		c.kind = kind == CODEPLUG_KIND_P25 ? CODEPLUG_KIND_NXDN : CODEPLUG_KIND_P25;
	} else if (e == PLAIN || e == PLAIN_RENAME) {
		c.kind = CODEPLUG_KIND_NONE;
	} else if (e == OVER) {
		c = make("Written over");
		c.rx_hz = c.tx_hz = 146000000u;
	}
	return c;
}

static bool edit(edit_t e, const channel_t *was)
{
	channel_t c = wanted(e, was);

	return e == DELETE ? cp_done(codeplug_delete_channel(CH)) : cp_done(codeplug_set_channel(CH, &c));
}

// The channel the radio would load: never a plain one that transmits, but for a complete edit that asked for one
static void look(edit_t e, const channel_t *was, bool done)
{
	channel_t c, want = wanted(e, was);

	if (!cp_good(codeplug_channel(CH, &c)) || c.tag_unread) {
		return;		// not loaded, or known as one whose kind can't be read
	}
	if (c.kind == CODEPLUG_KIND_NONE && !c.rx_only) {
		CHECK(wants_plain(e) && strcmp(c.name, want.name) == 0 && c.rx_hz == want.rx_hz);
	}
	if (c.kind == kind && !c.rx_only) {		// still the channel with the key, so the key is there
		uint8_t b[8 + CODEPLUG_TAG_HEAD_MAX];
		cp_got_t n = codeplug_tag_params(CH, &c, b, 8);
		CHECK(cp_is_unread(n) || (cp_good(n) && cp_value(n) == block_len() && memcmp(b, block_of(), block_len()) == 0));
	}
	if (c.kind == CODEPLUG_KIND_NONE && c.rx_only) {
		holds++;
	}
	CHECK(!done || e == DELETE || strcmp(c.name, want.name) == 0);
}

static void find_cuts(edit_t e)
{
	channel_t was;

	memcpy(sim_flash_data, before, FLASH_SIZE);
	well();
	start();
	CHECK(cp_good(codeplug_channel(CH, &was)));
	cut_count = 0;
	first_unit = sim_flash_units();
	noting = true;
	CHECK(edit(e, &was));
	noting = false;
	CHECK(cut_count > 8u && cuts[cut_count - 1u] == sim_flash_units() - first_unit);
	cut_count--;		// (the edit's very last unit: nothing is lost after it)
}

// False once the fault comes after the edit's last call
static bool one(edit_t e, fault_t f, uint32_t k, bool restart)
{
	static const char *const edits[] = { "rename", "kind", "kind and name", "plain", "plain and name", "written over", "delete" };
	static const char *const faults[] = { "power cut", "failed call", "failed read", "reads fail from" };
	channel_t was;

	snprintf(where, sizeof where, "%s, replace %d, %s, %s %u, restart %d", kind == CODEPLUG_KIND_P25 ? "P25" : "NXDN",
		 flash.replace != NULL, edits[e], faults[f], (unsigned)k, restart);
	memcpy(sim_flash_data, before, FLASH_SIZE);
	well();
	start();
	CHECK(cp_good(codeplug_channel(CH, &was)) && was.kind == kind);
	if (f == CUT) {
		sim_flash_cut_after(cuts[k]);
	} else if (f == ONE_CALL) {
		sim_flash_fault(SIM_FAIL, k);
	} else {
		sim_flash_fail_reads(k, f == ONE_READ ? 1 : UINT32_MAX);
	}
	bool done = edit(e, &was);
	bool hit = f == CUT ? sim_flash_is_cut() : f == ONE_CALL ? sim_flash_faulted() : sim_flash_unread() != 0;
	if (!sim_flash_is_cut()) {
		look(e, &was, done);	// the fault still on, the radio running
		if (f == READS_FROM) {
			sim_flash_fail_reads(0, 0);
			look(e, &was, done);
		}
	}
	well();
	if (restart) {
		start();
	}
	look(e, &was, done);
	if (!hit) {
		CHECK(done && f != CUT);
		return false;
	}
	// The same edit again goes through: every other time of the channel as it was on the screen before the fault, with
	// its kind and key, else as it is read now. That may be a plain one that only receives, and stays so
	bool again = k % 2u != 0;
	if (again && (!cp_good(codeplug_channel(CH, &was)) || was.tag_unread)) {
		start();	// an unfinished save covers it until the next start
		if (!cp_good(codeplug_channel(CH, &was))) {
			CHECK(e == DELETE);
			return true;
		}
	}
	(void)(edit(e, &was) || edit(e, &was));		// (one refused edit after a save that was finished late)
	start();
	look(e, &was, true);
	channel_t c;
	bool there = cp_good(codeplug_channel(CH, &c));
	CHECK(there == (e != DELETE));
	if (e == RENAME) {
		CHECK(c.kind == was.kind && c.rx_only == was.rx_only && (again || c.kind == kind));
	}
	if (wants_plain(e)) {
		CHECK(c.kind == CODEPLUG_KIND_NONE && c.rx_only == (e != OVER && was.rx_only));
	}
	channel_t o;
	CHECK(cp_good(codeplug_channel(OTHER, &o)) && strcmp(o.name, "Other") == 0 && !o.rx_only);
	return true;
}

// Every fault with the argument "all", else every third one, another third for each kind and flash
int main(int argc, char **argv)
{
	unsigned runs = 0;
	const uint32_t step = argc > 1 && strcmp(argv[1], "all") == 0 ? 1 : 3;

	sim_flash_create(FLASH_SIZE, &map);
	flash = sim_flash;
	flash.write = t_write;
	flash.erase = t_erase;
	for (unsigned replace = 0; replace < 2; replace++) {
		flash.replace = replace != 0 ? t_replace : NULL;
		for (unsigned i = 0; i < 2; i++) {
			kind = i != 0 ? CODEPLUG_KIND_NXDN : CODEPLUG_KIND_P25;
			well();
			base();
			for (unsigned e = 0; e < EDITS; e++) {
				find_cuts((edit_t)e);
				for (uint32_t k = (replace * 2u + i) % step; k < cut_count; k += step, runs++) {
					CHECK(one((edit_t)e, CUT, k, true));
				}
				for (unsigned f = ONE_CALL; f < FAULTS; f++) {
					uint32_t k = (replace * 2u + i) % step;
					while (one((edit_t)e, (fault_t)f, k, false) && one((edit_t)e, (fault_t)f, k, true)) {
						k += step;
						runs += 2;
					}
				}
			}
		}
	}
	CHECK(holds != 0);
	sim_flash_free();
	printf("# baseOwnTest: %d checks, %d failures; %u faulted edits, channel seen receive only %u times\n", checks, failures,
	       runs, holds);
	return failures != 0;
}
