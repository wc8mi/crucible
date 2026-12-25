// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Each flash call of the storage and settings code fails once: every read, write and erase of a start, a claim, a save, a
// replay, a settings load and a settings save, by its number, none left out. After it the power stays on, or is cut in
// the same operation. What must hold is written from the outside: what an operation that says yes left on flash, what
// an area that is ours is called, and that a start without a fault finds the old content or the new.
// FAULT_CUTS: how many cuts, at drawn points, each fault is tried with (FAULT_CUTS=24 is the long run)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "storage/storage.h"
#include "settings/settings.h"
#include "sim/sim_flash.h"

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#ifndef FAULT_CUTS
#define FAULT_CUTS	1u
#endif
#define SECTOR		STORAGE_SECTOR
#define RING		0x4000u
#define RING_SIZE	0x2000u
#define J0		0x6000u
#define TARGET		0x1000u		// the sectors the saves write
#define FLASH_SIZE	0x8000u
static const hal_flash_map_t map = {
	.settings_addr = RING, .settings_size = RING_SIZE, .journal_addr = J0,
	.openfw_eeprom = 0, .openfw_flash = 0x20000u, .openfw_end = 0x20000u,
};

// The simulated flash with a count of the calls. SIM_FAIL counts them the same way
static uint32_t calls, changes;
static bool t_init(void) { return true; }
static bool t_read(uint32_t a, void *b, uint32_t n) { calls++; return sim_flash.read(a, b, n); }
static bool t_write(uint32_t a, const void *b, uint32_t n) { calls++; changes++; return sim_flash.write(a, b, n); }
static bool t_erase(uint32_t a) { calls++; changes++; return sim_flash.erase(a); }
static hal_flash_t flash = { .init = t_init, .erase_size = SECTOR, .size = FLASH_SIZE, .map = &map,
			     .read = t_read, .write = t_write, .erase = t_erase };
const board_t board = { .name = "test", .flash = &flash, .power_count = 5 };

// --- what must hold, and how often it did not ---

enum {
	OWN_FOREIGN,	// an area that is ours is called foreign
	OWN_CLAIMED,	// and a claim of it is accepted
	OWN_ENTRY,	// after which a sector is half old, half new
	OWN_TAKEN,	// another firmware's area is called ours
	OWN_WROTE,	// another firmware's area was written without a claim
	START_MARK,	// a start calls the area ours, and nothing on flash says so
	START_NEXT,	// the next start, without a fault, isn't ready
	CLAIM_MARK,	// a claim says yes, and nothing on flash says the area is ours
	CLAIM_STUCK,	// a claim says no and can't be repeated
	SAVE_YES,	// a save says yes and the content isn't there
	SAVE_MIXED,	// neither the old content nor the new after the next start
	SAVE_AGAIN,	// the same save doesn't work without the fault
	SET_LOST,	// a start with a failed read, no change by the user: the next start has lost the settings
	SET_EDIT,	// the same with one change by the user: the others are lost
	SET_QUIET,	// the settings in use are not the stored ones and the load says they are
	SET_SAVE,	// a settings save says yes and the next start has something else
	SET_MIXED,	// a settings save says no and the next start has neither the old nor the new
	RULES
};
static const char *const rule_name[RULES] = {
	"our area is called foreign", "a claim of our own area is accepted", "a sector is half new after that claim",
	"another firmware's area is called ours", "another firmware's area is written without a claim",
	"start: ours, and no record on flash says so", "start: the next one isn't ready",
	"claim: yes, and no record on flash says so", "claim: no, and it can't be repeated",
	"save: yes, and the content isn't there", "save: neither old nor new", "save: not possible again without the fault",
	"settings: lost at the start after a failed read", "settings: lost at the first change after a failed read",
	"settings: others than the stored ones, called loaded", "settings: saved, and the next start has others",
	"settings: neither old nor new",
};
// The operations swept, each with its count of broken rules and the first call that broke one
#define OPS 20
static struct {
	const char *name;
	uint32_t runs, broken[RULES], first[RULES];
} ops[OPS], *op = ops;
static uint32_t fault_n, cut_n;
static int failures;
static unsigned no_proof;
static void must(bool ok, unsigned rule)
{
	if (!ok && op->broken[rule]++ == 0) {
		op->first[rule] = fault_n;
	}
}
static void begin(const char *name)
{
	for (op = ops; op->name != NULL && strcmp(op->name, name) != 0; op++) {
	}
	op->name = name;
}
#define CHECK(c) do { if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// --- the flash of a state ---

static uint8_t now[FLASH_SIZE];
static void keep(uint8_t *to) { memcpy(to, sim_flash_data, FLASH_SIZE); }
static void power_on(void)
{
	sim_flash_fault(SIM_NO_FAULT, 0);
	sim_flash_power_on();
}
// The rest runs without the fault and without the cut
static void heal(void)
{
	sim_flash_fault(SIM_NO_FAULT, 0);
	sim_flash_cut_after(0);
}
static void from(const uint8_t *state)
{
	power_on();
	memcpy(sim_flash_data, state, FLASH_SIZE);
	calls = changes = 0;
}
// The next operation: its call fault_n fails (from 1, 0: none), its unit cut_n is cut
static void arm(void)
{
	calls = changes = 0;
	if (fault_n != 0) {
		sim_flash_fault(SIM_FAIL, fault_n - 1u);
	}
	if (cut_n != 0) {
		sim_flash_cut_after(cut_n);
	}
	op->runs++;
}
static void boot(void)
{
	(void)storage_init();
	storage_job_poll();
}

static bool erased(uint32_t a, uint32_t n)
{
	while (n > 0 && sim_flash_data[a] == 0xFF) {
		a++;
		n--;
	}
	return n == 0;
}
// A record in the ring that proves the area ours. One in the journal goes away with the next save, so a start that finds
// only that has to write one here
static bool proved(void)
{
	for (uint32_t a = RING; a < RING + RING_SIZE; a += STORAGE_SLOT_SIZE) {
		if (storage_slot_check(&sim_flash_data[a]) == STORAGE_SLOT_VALID) {
			return true;
		}
	}
	return false;
}

// --- the saves ---

#define KINDS 5		// a sector, a small write in one, one across two, longer than one transaction, the same to erased
static uint8_t img[SECTOR], edit[64], long_e[SECTOR + 0x100u], old2[3 * SECTOR], new2[KINDS][3 * SECTOR];
static bool save(unsigned kind)
{
	return kind == 0 ? storage_sector_write(TARGET, img) : kind == 1 ? storage_write(TARGET + 0x40u, edit, sizeof(edit)) :
	       kind == 2 ? storage_write(TARGET + SECTOR - 32u, edit, sizeof(edit)) :
	       storage_write(TARGET + 0x40u, kind == 3 ? long_e : NULL, sizeof(long_e));
}
static bool holds(const uint8_t *w) { return memcmp(&sim_flash_data[TARGET], w, 3 * SECTOR) == 0; }
// Each sector is wholly old or new (a long write is more than one transaction)
static bool whole(unsigned kind)
{
	bool all = holds(old2) || holds(new2[kind]);
	for (unsigned s = 0; s < 3 && kind >= 3; s++) {
		const uint8_t *is = &sim_flash_data[TARGET + s * SECTOR];
		if (memcmp(is, &old2[s * SECTOR], SECTOR) != 0 && memcmp(is, &new2[kind][s * SECTOR], SECTOR) != 0) {
			return false;
		}
		all = all || s == 2;
	}
	return all;
}

static uint8_t blank_s[FLASH_SIZE], used_s[FLASH_SIZE], foreign_s[FLASH_SIZE], marked_s[FLASH_SIZE];

static void states(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	for (uint32_t i = 0; i < sizeof(old2); i++) {
		old2[i] = (uint8_t)(i * 7u + (i >> 8) * 3u + 1u);
	}
	for (uint32_t i = 0; i < sizeof(long_e); i++) {
		long_e[i] = (uint8_t)(i * 11u + 5u);
	}
	for (uint32_t i = 0; i < SECTOR; i++) {
		img[i] = (uint8_t)(i * 13u + 9u);
	}
	memset(edit, 0x5A, sizeof(edit));
	for (unsigned k = 0; k < KINDS; k++) {
		memcpy(new2[k], old2, sizeof(old2));
	}
	memcpy(new2[0], img, SECTOR);
	memcpy(new2[1] + 0x40u, edit, sizeof(edit));
	memcpy(new2[2] + SECTOR - 32u, edit, sizeof(edit));
	memcpy(new2[3] + 0x40u, long_e, sizeof(long_e));
	memset(new2[4] + 0x40u, 0xFF, sizeof(long_e));
	memcpy(&sim_flash_data[TARGET], old2, sizeof(old2));
	keep(blank_s);
	boot();
	CHECK(storage_ready() && proved());
	keep(marked_s);
	// Two saves, so the ring's marker isn't the only trace and the journal was used
	CHECK(save(1));
	memcpy(&sim_flash_data[TARGET], old2, sizeof(old2));
	keep(used_s);
	from(blank_s);
	for (uint32_t i = RING; i < J0 + 2u * SECTOR; i++) {
		sim_flash_data[i] = (uint8_t)(i * 5u + 0x33u);
	}
	keep(foreign_s);
}

// --- a start, and what may follow a wrong answer ---

static const uint8_t *after;	// the state the start began with
static int pending_kind = -1;	// the save whose entry is pending in it, or -1

static void check_start(bool ours)
{
	storage_region_t r = storage_region();
	bool cut = sim_flash_is_cut();

	if (!cut) {
		if (ours) {
			must(r != STORAGE_REGION_FOREIGN, OWN_FOREIGN);
			must(!storage_ready() || proved(), START_MARK);
		} else {
			must(r != STORAGE_REGION_OURS, OWN_TAKEN);
			must(changes == 0, OWN_WROTE);
		}
	}
	keep(now);
	if (!cut && ours && r == STORAGE_REGION_FOREIGN) {
		// The user takes the offer
		heal();
		bool yes = storage_claim_request() && storage_claim();
		must(!yes, OWN_CLAIMED);
		power_on();
		boot();
		must(pending_kind < 0 || whole((unsigned)pending_kind), OWN_ENTRY);
		memcpy(sim_flash_data, now, FLASH_SIZE);
	}
	power_on();
	boot();
	if (ours) {
		must(storage_ready() && !storage_pending(), START_NEXT);
		must(pending_kind < 0 ? memcmp(&sim_flash_data[TARGET], &after[TARGET], 3 * SECTOR) == 0 :
		     whole((unsigned)pending_kind), SAVE_MIXED);
		must(save(1) && memcmp(&sim_flash_data[TARGET + 0x40u], edit, sizeof(edit)) == 0, SAVE_AGAIN);
	} else {
		must(!storage_ready(), OWN_TAKEN);
	}
}

// Every call of fn from state fails once; with it no cut, one cut at a place drawn with a fixed seed, or each cut
static uint32_t seed;
static uint32_t draw(uint32_t n)
{
	seed = seed * 1103515245u + 12345u;
	return 1u + (seed >> 8) % n;
}
static void sweep(const char *name, const uint8_t *state, void (*fn)(void), void (*check)(void))
{
	begin(name);
	seed = 1;
	fault_n = cut_n = 0;
	from(state);
	uint32_t u0 = sim_flash_units();
	arm();
	fn();
	uint32_t n = calls, units = sim_flash_units() - u0;
	check();
	for (fault_n = 1; fault_n <= n; fault_n++) {
		cut_n = 0;
		from(state);
		arm();
		fn();
		check();
		for (unsigned c = 0; units != 0 && c < FAULT_CUTS; c++) {
			cut_n = draw(units);
			from(state);
			arm();
			fn();
			check();
		}
	}
	fault_n = cut_n = 0;
}

static void start_ours(void) { check_start(true); }
static void start_foreign(void) { check_start(false); }
static void test_start(void)
{
	static uint8_t pend[FLASH_SIZE], torn[FLASH_SIZE];

	after = blank_s;
	sweep("first start", blank_s, boot, start_ours);
	after = marked_s;
	sweep("start with the marker only", marked_s, boot, start_ours);
	after = used_s;
	sweep("start", used_s, boot, start_ours);
	after = foreign_s;
	sweep("start on another firmware's area", foreign_s, boot, start_foreign);
	// The marker cut while it was written
	from(blank_s);
	sim_flash_cut_after(9);
	boot();
	power_on();
	keep(torn);
	after = torn;
	sweep("start with a torn marker", torn, boot, start_ours);
	// A first start that couldn't write its marker, then a save that is cut: only the entry says that the area is ours
	from(blank_s);
	boot();
	uint32_t marker = changes;
	CHECK(marker == 2);
	for (unsigned k = 0; k < KINDS; k++) {
		for (unsigned part = 1; part < 12; part++) {
			from(blank_s);
			sim_flash_bad_range(RING, SECTOR);
			boot();
			CHECK(storage_ready());
			sim_flash_cut_after(SECTOR * part / 5u + 30u);
			(void)save(k);
			sim_flash_bad_range(0, 0);
			power_on();
			keep(pend);
			// Cut before the entry's own proof is written: foreign with no read failing, and nothing saved yet
			if (storage_init(), storage_region() != STORAGE_REGION_OURS) {
				no_proof++;
				from(pend);
				continue;
			}
			from(pend);
			after = pend;
			pending_kind = (int)k;
			sweep("start without a marker, an entry pending", pend, boot, start_ours);
			pending_kind = -1;
		}
	}
	// An entry pending, from each kind of save, cut early, in the middle and late
	for (unsigned k = 0; k < KINDS; k++) {
		from(used_s);
		boot();
		uint32_t u = sim_flash_units();
		CHECK(save(k));
		u = sim_flash_units() - u;
		for (unsigned part = 1; part < 12; part++) {
			from(used_s);
			boot();
			sim_flash_cut_after(u * part / 12u);
			CHECK(!save(k));
			power_on();
			keep(pend);
			after = pend;
			pending_kind = (int)k;
			sweep("start with an entry pending", pend, boot, start_ours);
			pending_kind = -1;
		}
	}
}

// --- a claim ---

static bool said;
static void claim(void) { said = storage_claim_request() && storage_claim(); }
static void check_claim(void)
{
	bool cut = sim_flash_is_cut();

	must(!said || cut || (proved() && erased(J0, 2u * SECTOR)), CLAIM_MARK);
	heal();
	if (!cut && !said) {
		must(storage_claim_request() && storage_claim() && proved(), CLAIM_STUCK);
	}
	power_on();
	boot();
	if (!storage_ready()) {
		must(storage_claim_request() && storage_claim() && proved(), CLAIM_STUCK);
	}
	must(save(2), SAVE_AGAIN);
}
static void claim_after_start(void)
{
	// The start isn't part of it: its calls aren't counted
	heal();
	boot();
	op->runs--;
	arm();
	claim();
}

// --- a save ---

static unsigned kind_now;
static bool same_data;
static void save_after_start(void)
{
	heal();
	boot();
	op->runs--;
	arm();
	said = save(kind_now);
}
static void check_save(void)
{
	must(!said || holds(new2[kind_now]), SAVE_YES);
	power_on();
	boot();
	must(storage_ready() && !storage_pending() && whole(kind_now), SAVE_MIXED);
	must(!same_data || holds(new2[kind_now]), SAVE_MIXED);
	must(save(kind_now) && holds(new2[kind_now]), SAVE_AGAIN);
}
static void test_save(void)
{
	static uint8_t s[FLASH_SIZE];

	sweep("claim", foreign_s, claim_after_start, check_claim);
	for (kind_now = 0; kind_now < KINDS; kind_now++) {
		same_data = false;
		sweep("save", used_s, save_after_start, check_save);
		same_data = true;
		memcpy(s, used_s, sizeof(s));
		memcpy(&s[TARGET], new2[kind_now], sizeof(new2[0]));
		sweep("save of what is there", s, save_after_start, check_save);
	}
}

// --- the settings ---

// What the user has set, by the number of the save. Values a radio transmits with among them
static void choose(settings_t *s, uint8_t v)
{
	s->squelch = (uint8_t)(1u + v % 8u);
	s->vfo_power = (uint8_t)(v % 4u);
	s->mic_gain = (uint8_t)(1u + v % 9u);
	s->brightness = (uint8_t)(10u + v);
	s->vfo2_cc = (uint8_t)(1u + v % 14u);
	s->p25_nac = (uint16_t)(0x100u + v);	// page 1
}
static bool chosen(const settings_t *s, uint8_t v)
{
	settings_t w = *s;
	choose(&w, v);
	return memcmp(&w, s, sizeof(w)) == 0;
}
static settings_t live_now(void)
{
	settings_t s;
	settings_read(&s);
	return s;
}
static void start_all(void)
{
	(void)storage_init();
	(void)settings_init();
	storage_job_poll();
}
static void change(uint8_t v)
{
	choose(settings_begin(), v);
	settings_end(0);
}

static uint8_t set_v;		// the choice stored in the state
static void check_load(void)
{
	if (sim_flash_is_cut()) {
		power_on();
		start_all();
	} else {
		settings_t s = live_now();
		settings_stats_t st;
		settings_get_stats(&st);
		must(chosen(&s, set_v) || st.load != SETTINGS_LOADED, SET_QUIET);
	}
	heal();
	keep(now);
	bool ready = storage_ready();
	for (unsigned edited = 0; edited < 2; edited++) {
		if (edited != 0) {
			// The same start again, up to here
			from(ready ? after : now);
			if (!ready) {
				break;
			}
			arm();
			op->runs--;
			start_all();
			power_on();
			settings_begin()->beeps ^= 1u;
			settings_end(1);
		}
		settings_poll(100000u);		// the save waits until changes rest
		start_all();
		settings_t s = live_now();
		must(chosen(&s, set_v), edited != 0 ? SET_EDIT : SET_LOST);
	}
}

static void flush(void)
{
	heal();
	start_all();
	change((uint8_t)(set_v + 1u));
	op->runs--;
	arm();
	said = settings_flush();
}
static void check_flush(void)
{
	power_on();
	start_all();
	settings_t s = live_now();
	must(!said || chosen(&s, (uint8_t)(set_v + 1u)), SET_SAVE);
	must(chosen(&s, set_v) || chosen(&s, (uint8_t)(set_v + 1u)), SET_MIXED);
	must(storage_ready(), START_NEXT);
}

// Two to four slots next to each other can't be read at a start and read again at the next
static void unread_slots(const uint8_t *s)
{
	begin("settings load, 2 to 4 slots unreadable");
	for (uint32_t n = 2; n <= 4; n++) {
		for (uint32_t a = RING; a + n * STORAGE_SLOT_SIZE <= RING + RING_SIZE; a += STORAGE_SLOT_SIZE) {
			from(s);
			CHECK(storage_init());
			sim_flash_bad_read(a, n * STORAGE_SLOT_SIZE);
			arm();
			fault_n = (a - RING) / STORAGE_SLOT_SIZE + 1u;	// for the report: the slot
			(void)settings_init();
			change((uint8_t)(set_v + 1u));
			said = settings_flush();
			sim_flash_bad_read(0, 0);
			start_all();
			settings_t is = live_now();
			must(!said || chosen(&is, (uint8_t)(set_v + 1u)), SET_SAVE);
			must(said || chosen(&is, set_v), SET_MIXED);
			fault_n = 0;
		}
	}
}

static void test_settings(void)
{
	static uint8_t s[FLASH_SIZE];
	// One set, two, and as many as fill the first sector or wrap the ring
	static const uint8_t sets[] = { 1, 2, 5, 9 };

	for (unsigned i = 0; i < sizeof(sets); i++) {
		from(blank_s);
		start_all();
		CHECK(settings_flush());
		for (set_v = 1; set_v <= sets[i]; set_v++) {
			change(set_v);
			CHECK(settings_flush());
		}
		set_v--;
		keep(s);
		after = s;
		start_all();
		settings_t is = live_now();
		CHECK(chosen(&is, set_v));
		sweep("settings load", s, start_all, check_load);
		sweep("settings save", s, flush, check_flush);
		unread_slots(s);
	}
}

int main(void)
{
	states();
	test_start();
	test_save();
	test_settings();
	CHECK(sim_flash_violations() == 0);
	uint32_t runs = 0;
	for (op = ops; op->name != NULL; op++) {
		runs += op->runs;
		for (unsigned i = 0; i < RULES; i++) {
			if (op->broken[i] != 0) {
				failures++;
				printf("FAIL %s: %s: %u of %u runs, first at call %u\n", op->name, rule_name[i],
				       (unsigned)op->broken[i], (unsigned)op->runs, (unsigned)op->first[i]);
			}
		}
	}
	printf("storageFaultTest: %u cut first saves leave no proof at all, not swept\n", no_proof);
	printf("%s: %u runs\n", failures ? "storageFaultTest FAILED" : "storageFaultTest passed", (unsigned)runs);
	sim_flash_free();
	return failures != 0;
}
