// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Saves asked for in a start whose flash is not settled (hal_flash_t.settled, docs/spec/nand-sectors.md 7). Such a start
// can show a cut save that the next start no longer has, and the flash refuses every write. So no code above the flash
// may answer "already saved" because the content it reads is the same: each kind of save has to fail there, and the
// same save has to work and stay after the first settled start. Flash without the hook answers as it always did
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_keys.h"
#include "codeplug/codeplug_kv.h"
#include "settings/settings.h"
#include "storage/record_sector.h"
#include "storage/storage.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s: %s\n", __FILE__, __LINE__, name, #cond); failures++; } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define SIZE		0x80000u
#define DATA		0x060000u	// codeplug sectors the test writes
#define RECORD		0x07F000u
#define NATIVE		0x070000u
#define KEY		0x7001u
#define JOURNAL		0x019000u	// two sectors

static uint8_t mem[SIZE], before[SIZE], after[SIZE];
static bool is_settled;
static unsigned changes;		// erases and programs asked for outside the journal, which makes itself ready for a save

static bool f_init(void) { return true; }
static bool f_settled(void) { return is_settled; }

static bool f_read(uint32_t a, void *b, uint32_t n)
{
	if (a > SIZE || n > SIZE - a) {		// the codeplug's index reads past this small flash; a driver refuses that
		return false;
	}
	memcpy(b, mem + a, n);
	return true;
}

static bool f_write(uint32_t a, const void *b, uint32_t n)
{
	changes += a - JOURNAL >= 2u * STORAGE_SECTOR;
	for (uint32_t i = 0; i < n && is_settled; i++) {
		mem[a + i] &= ((const uint8_t *)b)[i];
	}
	return is_settled;
}

static bool f_erase(uint32_t a)
{
	changes += a - JOURNAL >= 2u * STORAGE_SECTOR;
	if (is_settled) {
		memset(mem + a / STORAGE_SECTOR * STORAGE_SECTOR, 0xFF, STORAGE_SECTOR);
	}
	return is_settled;
}

static bool f_replace(uint32_t a, const void *b)
{
	changes += a - JOURNAL >= 2u * STORAGE_SECTOR;
	if (is_settled) {
		memcpy(mem + a, b, STORAGE_SECTOR);
	}
	return is_settled;
}

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = JOURNAL,
	.openfw_eeprom = 0, .openfw_flash = 0x20000u, .openfw_end = NATIVE,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u, .native_addr = NATIVE, .native_size = 2u * STORAGE_SECTOR,
};
static hal_flash_t flash = {
	.init = f_init, .size = SIZE, .erase_size = STORAGE_SECTOR, .read = f_read, .write = f_write, .erase = f_erase,
	.replace = f_replace, .map = &map,
};
static band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };
const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 2, .flash = &flash };

static void start(const uint8_t *image, bool settled)
{
	if (image != mem) {
		memcpy(mem, image, sizeof(mem));
	}
	is_settled = settled;
	(void)storage_init();
	settings_init();
	codeplug_init();
	changes = 0;
}

// --- Each kind of save: v false the content before, true the content of the save that was cut. The answer it gives ---

static uint8_t sector[STORAGE_SECTOR];

static const uint8_t *content(bool v)
{
	memset(sector, v ? 0x5A : 0x33, sizeof(sector));
	return sector;
}

static bool by_sector(bool v) { return storage_sector_write(DATA, content(v)); }
static bool by_patch(bool v) { return storage_write(DATA + 100u, content(v), 64); }
static bool by_sectors(bool v) { return storage_write(DATA + 100u, content(v), sizeof(sector)); }
static bool by_fill(bool v) { return storage_write(DATA + 100u, v ? NULL : content(v), 3000); }

static bool by_settings(bool v)
{
	settings_t *s = settings_begin();
	s->brightness = v ? 70 : 40;
	settings_end(0);
	return settings_flush();
}

// The AES counter's question after its save: may it go on?
static bool by_reserved(bool v)
{
	settings_t *s = settings_begin();
	s->aes_mi_res = v ? 2000u : 1000u;
	settings_end(0);
	(void)settings_flush();
	return settings_u32_is_saved(offsetof(settings_t, aes_mi_res), v ? 2000u : 1000u);
}

// The amplifier's levels at a frequency; removing levels that aren't there is a save too
static bool by_levels_gone(bool v)
{
	static const uint16_t set[SETTINGS_PA_LEVELS] = { 100 }, none[SETTINGS_PA_LEVELS];
	settings_pa_profile_t p = { .hz = 145000000u };
	settings_pa_profile(p.hz, &p);
	bool there = p.drive[0] != 0;
	p = (settings_pa_profile_t){ .hz = 145000000u };
	memcpy(p.drive, v ? none : set, sizeof(p.drive));
	return settings_pa_store(&p, there ? set : none, 0);
}

static bool by_record(bool v)
{
	static const record_sector_t r = { .addr = RECORD, .size = STORAGE_SECTOR, .magic = { 'T', 'E', 'S', 'T' }, .record_size = 24 };
	uint8_t p[16];
	memset(p, v ? 7 : 3, sizeof(p));
	return record_sector_save(&flash, &r, p);
}

static bool by_key(bool v) { return codeplug_kv_set(KEY, v ? "new" : "old", 3); }
static bool by_key_gone(bool v) { return v ? codeplug_kv_remove(KEY) : codeplug_kv_set(KEY, "old", 3); }

// A key's record that the running settings, loaded in this start, hold already
static bool by_key_record(bool v)
{
	uint8_t was[3] = { 0 };
	(void)codeplug_kv_get(KEY, was, sizeof(was));
	return codeplug_keys_write_record(KEY, was, v ? "new" : "old", 3);
}

// A whole settings area as a codeplug write sends it; one without keys leaves the radio's, and that is a save too
static bool by_area(bool v)
{
	static uint8_t area[2][STORAGE_SECTOR];
	if (area[v][0] == 0) {
		if (!by_key(v)) {
			return false;
		}
		memcpy(area[v], mem + CODEPLUG_KV_ADDR, STORAGE_SECTOR);
	}
	return codeplug_kv_commit(CODEPLUG_KV_ADDR, area[v]);
}

static bool by_area_kept(bool v)
{
	static uint8_t none[STORAGE_SECTOR];
	memset(none, 0xFF, sizeof(none));
	bool ok = by_key(v);
	return v ? codeplug_kv_commit(CODEPLUG_KV_ADDR, none) : ok;
}

static bool by_native_erase(bool v)
{
	if (v) {
		return storage_native_erase() != STORAGE_NATIVE_FAILED;
	}
	// Another firmware's area, put there past the storage code
	for (uint32_t i = 0; i < 4; i++) {
		mem[NATIVE + i] = (uint8_t)(STORAGE_NATIVE_MAGIC >> (8 * i));
	}
	mem[NATIVE + STORAGE_SECTOR] = 1;
	return true;
}

static const struct { const char *name; bool (*save)(bool v); } saves[] = {
	{ "a sector", by_sector }, { "a few bytes", by_patch }, { "bytes of two sectors", by_sectors }, { "a fill", by_fill },
	{ "the settings", by_settings }, { "a reserved counter", by_reserved }, { "a board's record", by_record },
	{ "a key", by_key }, { "a key removed", by_key_gone }, { "a key's record", by_key_record },
	{ "a settings area", by_area }, { "a settings area left as it is", by_area_kept },
	{ "the native area erased", by_native_erase },
	{ "an amplifier's levels removed", by_levels_gone },
};

static void test_save(const char *name, bool (*save)(bool v))
{
	static uint8_t blank[SIZE];
	memset(blank, 0xFF, sizeof(blank));

	// What the flash holds without the cut save and with it
	flash.settled = NULL;
	start(blank, true);
	CHECK(codeplug_kv_set(KEY + 1u, "other", 5));
	CHECK(save(false));
	memcpy(before, mem, sizeof(before));
	start(before, true);
	CHECK(save(true));
	CHECK(changes != 0);
	memcpy(after, mem, sizeof(after));

	// Flash that can't say (no hook), and flash that says it is settled: saved already, and nothing is written
	start(after, true);
	CHECK(save(true));
	CHECK(changes == 0);
	flash.settled = f_settled;
	start(after, true);
	CHECK(save(true));
	CHECK(changes == 0);

	// The start after two cuts: it shows the save, and the next one may not
	start(after, false);
	CHECK(!save(true));
	CHECK(!save(true));
	CHECK(memcmp(mem, after, sizeof(mem)) == 0);

	// The first settled start came up without it: the same save works, and is there at the next start
	start(before, true);
	CHECK(save(true));
	CHECK(changes != 0);
	start(mem, true);
	CHECK(save(true));
	CHECK(changes == 0);
}

int main(void)
{
	for (unsigned i = 0; i < sizeof(saves) / sizeof(saves[0]); i++) {
		test_save(saves[i].name, saves[i].save);
	}
	// A record sector with nothing stored reads as all zero: saving that writes nothing, but only a settled start knows
	const char *name = "a blank board's record";
	static const record_sector_t r = { .addr = RECORD, .size = STORAGE_SECTOR, .magic = { 'T', 'E', 'S', 'T' }, .record_size = 24 };
	static const uint8_t zero[16];
	memset(before, 0xFF, sizeof(before));
	start(before, true);
	CHECK(record_sector_save(&flash, &r, zero) && changes == 0);
	start(before, false);
	CHECK(!record_sector_save(&flash, &r, zero));
	if (failures != 0) {
		printf("flashSettledTest: %d failure(s)\n", failures);
		return 1;
	}
	printf("flashSettledTest: all passed\n");
	return 0;
}
