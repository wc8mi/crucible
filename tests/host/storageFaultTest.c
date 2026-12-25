// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Each flash call of the storage and settings code fails once: every read, write and erase of a start, a claim, a save, a
// replay, a settings load and a settings save, by its number, none left out. After it the power stays on, or is cut in
// the same operation. What must hold is written from the outside: what an operation that says yes left on flash, what
// an area that is ours is called, and that a start without a fault finds the old content or the new.
// Without a fault, the count of the flash calls is held to a table (test_counts; FAULT_COUNTS prints it).
// RING_SECTORS: the size of the settings ring; 2 is the least a board may have
// FAULT_CUTS: how many cuts, at drawn points, each fault is tried with (FAULT_CUTS=24 is the long run)
#include <stdio.h>
#include <stddef.h>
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
#ifndef RING_SECTORS
#define RING_SECTORS	2u
#endif
#define SECTOR		STORAGE_SECTOR
#define RING		0x4000u
#define RING_SIZE	(RING_SECTORS * SECTOR)
#define J0		(RING + RING_SIZE)
#define TARGET		0x1000u		// the sectors the saves write
#define FLASH_SIZE	(J0 + 2u * SECTOR)
static const hal_flash_map_t map = {
	.settings_addr = RING, .settings_size = RING_SIZE, .journal_addr = J0,
	.openfw_eeprom = 0, .openfw_flash = 0x20000u, .openfw_end = 0x20000u,
};

// The simulated flash with a count of the calls. SIM_FAIL counts them the same way
static uint32_t calls, changes;
static uint32_t dark;		// the ring's sectors that can't be read, a bit each
static bool is_dark(uint32_t a) { return a >= RING && a < J0 && (dark & (1u << ((a - RING) / SECTOR))) != 0; }
static bool t_init(void) { return true; }
static bool t_read(uint32_t a, void *b, uint32_t n) { calls++; return !is_dark(a) && sim_flash.read(a, b, n); }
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
	SET_WROTE,	// the radio wrote settings by itself after a load that couldn't read them all
	RESET_YES,	// a factory reset says yes and the next start has something else
	RESET_STUCK,	// a factory reset doesn't work on an area that is ours
	BAD_WAY,	// a lasting bad spot: a start that isn't what the documentation says of it
	AES_AGAIN,	// a place in the AES sequence is used a second time with the same keys
	AES_STUCK,	// a start without a fault, nothing saved since the fault, still blocks AES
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
	"settings: neither old nor new", "settings: written by the radio itself after a failed read",
	"reset: yes, and the next start has others", "reset: not possible", "bad spot: a start says something else",
	"AES: a used place is used again", "AES: blocked at a good start with nothing saved",
};
// The operations swept, each with its count of broken rules and the first call that broke one
#define OPS 40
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
	// A save that is cut, and a ring without a record of ours: only the entry says that the area is ours
	for (unsigned k = 0; k < KINDS; k++) {
		for (unsigned part = 1; part < 12; part++) {
			from(used_s);
			boot();
			sim_flash_cut_after(SECTOR * part / 5u + 30u);
			(void)save(k);
			power_on();
			memset(&sim_flash_data[RING], 0xFF, RING_SIZE);
			keep(pend);
			// Cut before the entry's own proof is written: nothing is saved yet
			if (storage_init(), storage_region() != STORAGE_REGION_OURS) {
				no_proof++;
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

// --- factory reset (factory_reset_job in core/ui/ui_svc_storage.c, which radioCoreTest runs; here its settings part) ---

static bool reset_settings(void)
{
	settings_t *st = settings_begin();
	uint32_t res = st->aes_mi_res;
	uint32_t mig = st->aes_migration;
	settings_defaults(st);
	st->aes_mi_res = res;
	st->aes_migration = (uint8_t)mig;
	settings_end(0);
	return settings_flush_reset();
}
static bool is_reset(void)
{
	settings_t d, s = live_now();
	settings_defaults(&d);
	return s.squelch == d.squelch && s.vfo_power == d.vfo_power && s.mic_gain == d.mic_gain &&
	       s.brightness == d.brightness && s.vfo2_cc == d.vfo2_cc && s.p25_nac == d.p25_nac;
}
static uint8_t load_now(void)
{
	settings_stats_t st;
	settings_get_stats(&st);
	return st.load;
}
static void reset_after_start(void)
{
	heal();
	start_all();
	op->runs--;
	arm();
	said = reset_settings();
}
// The start fails, not the reset
static void start_then_reset(void)
{
	start_all();
	if (!sim_flash_is_cut()) {
		heal();
		said = reset_settings();
		must(said || storage_region() == STORAGE_REGION_UNREADABLE, RESET_STUCK);
	}
}
static void check_reset(void)
{
	power_on();
	start_all();
	settings_t s = live_now();
	must(!said || is_reset(), RESET_YES);
	must(is_reset() || chosen(&s, set_v), SET_MIXED);
	must(load_now() != SETTINGS_UNREAD, SET_QUIET);
	must(reset_settings(), RESET_STUCK);
	start_all();
	must(is_reset(), RESET_YES);
	said = false;
}

// After a start with a failed read: the radio's own changes and time write nothing; then the operator's next action
static unsigned next_act;
static uint32_t unread_starts;
static void act_now(void)
{
	said = false;
	unread_starts += settings_unread();
	if (settings_unread()) {
		uint32_t w = changes;
		settings_begin()->fw_build[0] ^= 1u;
		settings_end_own(1);
		settings_poll(100000u);
		(void)settings_flush();
		must(changes == w, SET_WROTE);
	}
	if (next_act == 0) {
		change((uint8_t)(set_v + 1u));
		said = settings_flush();
	} else if (next_act == 1 && storage_ready()) {
		must(save(1), SAVE_AGAIN);
	} else if (next_act == 2) {
		must(reset_settings() || !storage_ready(), RESET_STUCK);
	}
}
static void start_then_act(void)
{
	said = false;
	start_all();
	if (!sim_flash_is_cut()) {
		heal();
		act_now();
	}
}
static void check_act(void)
{
	power_on();
	start_all();
	settings_t s = live_now();
	must(load_now() != SETTINGS_UNREAD && storage_ready(), START_NEXT);
	must(!said || chosen(&s, (uint8_t)(set_v + 1u)), SET_SAVE);
	must(said || chosen(&s, set_v) || (next_act == 2 && is_reset()), SET_MIXED);
}
// The same after a start that couldn't read 1 to 4 slots next to each other
static void unread_then_act(const uint8_t *s)
{
	begin("next action after a start with slots unread");
	for (uint32_t n = 1; n <= 4; n++) {
		for (uint32_t a = RING; a + n * STORAGE_SLOT_SIZE <= RING + RING_SIZE; a += STORAGE_SLOT_SIZE) {
			from(s);
			op->runs++;
			fault_n = (a - RING) / STORAGE_SLOT_SIZE + 1u;	// for the report: the slot
			CHECK(storage_init());
			sim_flash_bad_read(a, n * STORAGE_SLOT_SIZE);
			(void)settings_init();
			sim_flash_bad_read(0, 0);
			act_now();
			check_act();
		}
	}
	fault_n = 0;
}

// One piece of the area can't be read, at this start and every later one
static void bad_spots(const uint8_t *s, const uint8_t *foreign)
{
	begin("lasting bad spot");
	for (uint32_t a = RING; a < J0 + 2u * SECTOR; a += STORAGE_SLOT_SIZE) {
		from(s);
		fault_n = (a - RING) / STORAGE_SLOT_SIZE + 1u;		// for the report: the piece
		op->runs++;
		sim_flash_bad_read(a, STORAGE_SLOT_SIZE);
		for (unsigned i = 0; i < 3; i++) {
			calls = changes = 0;
			start_all();
			must(storage_region() != STORAGE_REGION_FOREIGN, OWN_FOREIGN);
			must(!storage_claim_request(), OWN_CLAIMED);
			settings_t is = live_now();
			must(chosen(&is, set_v) || settings_unread(), SET_QUIET);
			must(a >= J0 || storage_ready(), BAD_WAY);	// the other records of the ring prove the area
			uint32_t w = changes;
			settings_poll(100000u);
			must(!settings_unread() || changes == w, SET_WROTE);
		}
		// The way out: the reset. The spot is still bad at the starts after it
		if (storage_ready()) {
			must(reset_settings(), RESET_STUCK);
			for (unsigned i = 0; i < 2; i++) {
				start_all();
				must(is_reset(), RESET_YES);
				must(storage_ready(), BAD_WAY);
			}
			change(set_v);
			must(settings_flush(), SET_SAVE);
			start_all();
			settings_t is = live_now();
			must(chosen(&is, set_v), SET_SAVE);
		}
		sim_flash_bad_read(0, 0);
		start_all();
		must(storage_ready() && load_now() != SETTINGS_UNREAD, START_NEXT);
		// Another firmware's area with such a spot
		from(foreign);
		sim_flash_bad_read(a, STORAGE_SLOT_SIZE);
		start_all();
		must(!storage_ready() && storage_region() != STORAGE_REGION_OURS, OWN_TAKEN);
		must(changes == 0, OWN_WROTE);
		sim_flash_bad_read(0, 0);
	}
	// No set can be read at all: nothing is saved by a change, and a reset writes a new set
	begin("no settings record can be read");
	from(s);
	op->runs++;
	CHECK(storage_init());
	sim_flash_bad_read(RING, RING_SIZE);
	(void)settings_init();
	calls = changes = 0;
	must(settings_unread(), SET_QUIET);
	change((uint8_t)(set_v + 1u));
	settings_poll(100000u);
	must(!settings_flush() && changes == 0, SET_WROTE);
	sim_flash_bad_read(0, 0);
	must(reset_settings(), RESET_STUCK);
	start_all();
	must(is_reset() && load_now() == SETTINGS_LOADED, RESET_YES);
	fault_n = 0;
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
		said = false;
		sweep("factory reset", s, reset_after_start, check_reset);
		sweep("factory reset after a start with a failed call", s, start_then_reset, check_reset);
		for (next_act = 0; next_act < 4; next_act++) {	// 3: none
			sweep("next action after a start with a failed call", s, start_then_act, check_act);
			unread_then_act(s);
		}
		bad_spots(s, foreign_s);
	}
}

// --- the AES sequence (docs/spec/dmr-voice.md; core/radio/radio_aes.c with plain numbers for the places) ---

#define AES_STEP	4u
static struct {
	bool blocked;
	uint32_t next, end, pending;
	uint32_t used;		// the highest place used with the keys in the radio
} aes;
static uint32_t aes_used, aes_refused;
static void aes_load(void)
{
	aes.blocked = settings_aes_migration_required();
	aes.next = SETTINGS_FIELD(aes_mi_res);
	aes.end = aes.next;
	aes.pending = 0;
}
static void aes_start(void)
{
	start_all();
	aes_load();
}
static uint32_t aes_ms;		// the clock: a save that was refused is tried again later
static void aes_use(void)
{
	aes.blocked = aes.blocked || settings_aes_migration_required();
	if (aes.blocked) {
		aes_refused++;
		return;
	}
	if (aes.next == aes.end && aes.pending == 0) {
		aes.pending = aes.end + AES_STEP;
		settings_begin()->aes_mi_res = aes.pending;
		settings_end_own(aes_ms);
	}
	if (aes.pending != 0) {
		settings_poll(aes_ms += 100000u);
		if (!settings_u32_is_saved(offsetof(settings_t, aes_mi_res), aes.pending)) {
			return;
		}
		aes.end = aes.pending;
		aes.pending = 0;
	}
	for (unsigned i = 0; i < AES_STEP - 1u && aes.next < aes.end; i++) {
		aes.next++;
		must(aes.next > aes.used, AES_AGAIN);
		if (aes.next > aes.used) {
			aes.used = aes.next;
		}
		aes_used++;
	}
}
static uint8_t aes_v;
#define AES_ACTS 10u
static void aes_act(unsigned act)
{
	switch (act) {
	case 0: aes_use(); break;
	case 1:					// a change by the operator
		change(++aes_v % 100u);
		(void)settings_flush();
		break;
	case 2:					// factory reset, which restarts the radio
		(void)reset_settings();
		aes_start();
		break;
	case 3: aes_start(); break;
	case 4:					// a start with one failed call, or with slots that can't be read
		sim_flash_fault(SIM_FAIL, draw(90u) - 1u);
		aes_start();
		heal();
		break;
	case 5:
		if (storage_init()) {
			uint32_t n = draw(4u);
			sim_flash_bad_read(RING + (draw(RING_SIZE / STORAGE_SLOT_SIZE - n + 1u) - 1u) * STORAGE_SLOT_SIZE,
					   n * STORAGE_SLOT_SIZE);
		}
		aes_start();
		sim_flash_bad_read(0, 0);
		break;
	case 6:					// the power goes in a save, of the operator's or the radio's
	case 7:
		sim_flash_cut_after(draw(3u * STORAGE_SLOT_SIZE));
		if (act == 6) {
			change(++aes_v % 100u);
			(void)settings_flush();
		} else {
			aes_use();
		}
		power_on();
		aes_start();
		break;
	case 8:					// a save with one failed call
		sim_flash_fault(SIM_FAIL, draw(12u) - 1u);
		change(++aes_v % 100u);
		(void)settings_flush();
		heal();
		break;
	default:				// new keys, confirmed on the recovery screen
		if (settings_aes_migration_required()) {
			aes.used = 0;
			(void)settings_aes_recover(settings_begin(), false);
			settings_end(0);
			(void)settings_flush();
		}
		break;
	}
}
// A radio that has used the sequence, with sets enough that the ring has wrapped or is about to
static uint32_t aes_state_used;
static void aes_state(uint8_t *s, unsigned sets)
{
	from(blank_s);
	memset(&aes, 0, sizeof(aes));
	aes_start();
	for (unsigned i = 0; i < sets; i++) {
		aes_use();
		aes_act(1);
	}
	keep(s);
	aes_state_used = aes.used;
}
static void aes_from(const uint8_t *s)
{
	from(s);
	memset(&aes, 0, sizeof(aes));
	aes.used = aes_state_used;
	op->runs++;
}

// Whole sectors can't be read at a start; then a change or a reset is saved, with a cut or without. Every number of
// sectors from every place, from rings that have wrapped, with the newest set at different slots of its sector. The
// sectors read again right after the start (back), or only after the next one; then the operator's next save has to
// work, with a restart before it and without one
#define DARK_STATES	(FAULT_CUTS > 1u ? 16u : 3u)
#define DARK_CUTS	(FAULT_CUTS > 1u ? 12u : 2u)
static uint32_t dark_saves[RING_SECTORS + 1u][2][2], dark_refused[RING_SECTORS + 1u][2][2];
static bool aes_saved(uint8_t v)
{
	settings_t s = live_now();
	return s.squelch == 1u + v % 8u && s.brightness == 10u + v && s.p25_nac == 0x100u + v;
}
static void dark_run(const uint8_t *s, uint32_t used, uint8_t v, unsigned lose, unsigned at, unsigned how)
{
	bool back = (how & 1u) != 0, reset = (how & 2u) != 0, late = (how & 4u) != 0, restart = (how & 8u) != 0;
	uint8_t v2 = (uint8_t)((v + 1u) % 100u), v3 = (uint8_t)((v + 2u) % 100u);

	from(s);
	memset(&aes, 0, sizeof(aes));
	aes.used = used;
	op->runs++;
	uint32_t mask = 0;
	for (unsigned i = 0; i < lose; i++) {
		mask |= 1u << ((at + i) % RING_SECTORS);
	}
	dark = late ? 0 : mask;			// late: the area is known as ours before the reads fail
	CHECK(storage_init() || dark != 0);
	dark = mask;
	(void)settings_init();
	storage_job_poll();
	aes_load();
	dark = back ? 0 : mask;
	if (cut_n != 0) {
		sim_flash_cut_after(cut_n);
	}
	if (reset) {
		said = reset_settings();
	} else {
		change(v2);
		said = settings_flush();
	}
	if (cut_n == 0) {
		dark_saves[lose][back][reset]++;
		dark_refused[lose][back][reset] += !said;
		aes_use();			// the same start goes on
	}
	power_on();
	if (restart || cut_n != 0) {
		aes_start();
		aes_use();
	}
	dark = 0;
	keep(now);
	uint32_t before = aes.used;
	// Without a restart. A start that read no set at all saves no change, and a reset opens the ring again. A ring of
	// two sectors may have no place: the newest set in one, free slots in none
	if (storage_ready() && lose == RING_SECTORS && settings_unread()) {
		must(reset_settings(), RESET_STUCK);
		aes_use();
		aes_start();
		must(is_reset(), RESET_YES);
		aes_use();
	} else if (storage_ready()) {
		change(v3);
		bool yes = settings_flush();
		must(yes || RING_SECTORS == 2u, SAVE_AGAIN);
		aes_use();
		aes_start();
		must(!yes || aes_saved(v3), SET_SAVE);
		aes_use();
		aes_use();
	}
	// With one, from the same flash
	memcpy(sim_flash_data, now, FLASH_SIZE);
	aes.used = before;
	aes_start();
	must(storage_ready() && load_now() != SETTINGS_UNREAD, START_NEXT);
	must(said ? (reset ? is_reset() : aes_saved(v2)) : (aes_saved(v) || (reset ? is_reset() : aes_saved(v2))), SET_MIXED);
	aes_use();
	change(v3);
	must(settings_flush(), SAVE_AGAIN);
	aes_use();
	aes_start();
	must(aes_saved(v3), SET_SAVE);
	aes_use();
}
static void dark_sectors(void)
{
	static uint8_t s[16][FLASH_SIZE];
	static uint32_t used[16];
	static uint8_t v[16];
	static char name[RING_SECTORS + 1u][64];
	unsigned n = 0;

	from(blank_s);
	memset(&aes, 0, sizeof(aes));
	aes_start();
	for (unsigned i = 0; n < DARK_STATES && i < 2000u; i++) {
		aes_use();
		aes_act(1);
		settings_stats_t st;
		settings_get_stats(&st);
		// Past the first round; the newest set first and last in its sector, and in the middle
		if (i > RING_SECTORS * 8u && (n % 3u == 0 ? st.slot >= 14u : n % 3u == 1u ? st.slot <= 2u : st.slot == 8u)) {
			keep(s[n]);
			v[n] = aes_v % 100u;
			used[n++] = aes.used;
		}
	}
	CHECK(n == DARK_STATES);
	for (unsigned lose = 1; lose <= RING_SECTORS; lose++) {
		if (FAULT_CUTS == 1u && lose + 2u < RING_SECTORS) {
			continue;		// here all but two or fewer; the long run has every number
		}
		snprintf(name[lose], sizeof(name[0]), "%u of %u sectors unread at a start", lose, (unsigned)RING_SECTORS);
		begin(name[lose]);
		for (unsigned i = 0; i < n * RING_SECTORS * 16u; i++) {
			for (unsigned c = 0; c <= DARK_CUTS; c++) {
				fault_n = i;		// for the report: the state, the place and the way
				// Within the erase and the two records that follow it; 0: none
				cut_n = c == 0 ? 0 : 1u + (c - 1u) * 1100u / DARK_CUTS + draw(1100u / DARK_CUTS);
				dark_run(s[i / 16u / RING_SECTORS], used[i / 16u / RING_SECTORS], v[i / 16u / RING_SECTORS], lose,
					 i / 16u % RING_SECTORS, i % 16u);
			}
		}
		printf("%s: refused, of %u each: change %u, reset %u; reading again: change %u, reset %u\n", name[lose],
		       (unsigned)dark_saves[lose][0][0], (unsigned)dark_refused[lose][0][0], (unsigned)dark_refused[lose][0][1],
		       (unsigned)dark_refused[lose][1][0], (unsigned)dark_refused[lose][1][1]);
	}
	fault_n = cut_n = 0;
}

static void test_aes(unsigned i)
{
	static uint8_t s[FLASH_SIZE];
	static const uint8_t sets[] = { 2, 5, RING_SECTORS * 4u };
	static const uint8_t then[][4] = {	// after the faulted start, before the use at the end
		{ 0, 0, 0, 0 }, { 1, 0, 3, 0 }, { 2, 0, 3, 0 }, { 6, 0, 3, 0 }, { 1, 9, 3, 0 }, { 2, 9, 3, 0 }, { 3, 0, 1, 3 },
	};

	seed = 7u + i;
	aes_state(s, sets[i]);
	// Every call of the start fails once
	begin("AES after a start with a failed call");
	from(s);
	calls = 0;
	aes_start();
	uint32_t n = calls;
	for (fault_n = 1; fault_n <= n; fault_n++) {
		for (unsigned t = 0; t < sizeof(then) / sizeof(then[0]); t++) {
			aes_from(s);
			sim_flash_fault(SIM_FAIL, fault_n - 1u);
			aes_start();
			heal();
			bool unread = settings_unread();
			if (t == 0) {
				aes_use();
				aes_start();		// nothing was saved: the newest set reads, AES works
				uint32_t u = aes_used;
				aes_use();
				must(!unread || aes_used > u, AES_STUCK);
				continue;
			}
			for (unsigned j = 0; j < 4; j++) {
				aes_act(then[t][j]);
			}
			aes_use();
		}
	}
	// Every run of 1 to 4 slots can't be read
	begin("AES after a start with slots unread");
	for (uint32_t w = 1; w <= 4; w++) {
		for (uint32_t a = 0; a + w <= RING_SIZE / STORAGE_SLOT_SIZE; a++) {
			for (unsigned t = 1; t < sizeof(then) / sizeof(then[0]); t++) {
				aes_from(s);
				fault_n = a + 1u;	// for the report: the slot
				(void)storage_init();
				sim_flash_bad_read(RING + a * STORAGE_SLOT_SIZE, w * STORAGE_SLOT_SIZE);
				aes_start();
				sim_flash_bad_read(0, 0);
				for (unsigned j = 0; j < 4; j++) {
					aes_act(then[t][j]);
				}
				aes_use();
			}
		}
	}
	// Every sequence of three actions with a use after each, then long ones drawn with a fixed seed
	begin("AES in every sequence of three actions");
	for (unsigned q = 0; q < AES_ACTS * AES_ACTS * AES_ACTS; q++) {
		for (unsigned again = 0; again < 1u + FAULT_CUTS; again++) {
			aes_from(s);
			fault_n = q;		// for the report: the sequence
			aes_start();
			for (unsigned j = 0, r = q; j < 3; j++, r /= AES_ACTS) {
				aes_act(r % AES_ACTS);
				aes_use();
			}
		}
	}
	begin("AES in long sequences");
	for (unsigned q = 0; q < 1000u * FAULT_CUTS; q++) {
		aes_from(s);
		fault_n = q;
		aes_start();
		for (unsigned j = 0; j < 20; j++) {
			aes_act(draw(AES_ACTS) - 1u);
		}
		aes_use();
	}
	fault_n = 0;
}

// --- without a fault: the same flash calls as before a failed read had a meaning of its own (commit bd777e103) ---

#define BY_RING(two, eight)	(RING_SECTORS == 2u ? (two) : (eight))
static void counted(const char *what, uint32_t want_calls, uint32_t want_changes)
{
#ifdef FAULT_COUNTS
	(void)want_calls;
	(void)want_changes;
	printf("%s: %u calls, %u changes\n", what, (unsigned)calls, (unsigned)changes);
#else
	if (calls != want_calls || changes != want_changes) {
		failures++;
		printf("FAIL %s without a fault: %u flash calls, %u of them changes, not %u and %u\n", what,
		       (unsigned)calls, (unsigned)changes, (unsigned)want_calls, (unsigned)want_changes);
	}
#endif
	calls = changes = 0;
}
static void test_counts(void)
{
	static uint8_t s[FLASH_SIZE], pend[FLASH_SIZE];

	from(blank_s);
	boot();
	counted("first start", BY_RING(102, 198), 2);
	from(foreign_s);
	boot();
	counted("start on another firmware's area", BY_RING(34, 130), 0);
	claim();
	CHECK(said);
	counted("claim", BY_RING(137 + 34, 335 + 130), BY_RING(6, 12));	// 34, 130 reads: the area again, under the lock
	from(used_s);
	boot();
	counted("start", BY_RING(35, 131), 0);
	CHECK(save(0));
	counted("save of a sector", 141, 23);
	CHECK(save(2));
	counted("save across two sectors", 329, 17);
	CHECK(save(2));
	counted("save of what is there", 1, 0);
	from(used_s);
	boot();
	sim_flash_cut_after(SECTOR + 2000u);		// the entry is complete, the sector not
	CHECK(!save(0));
	power_on();
	keep(pend);
	from(pend);
	boot();
	CHECK(storage_ready() && holds(new2[0]));
	counted("start with a replay", BY_RING(192, 288), 19);
	from(blank_s);
	start_all();
	for (uint8_t v = 1; v <= 5; v++) {
		change(v);
		CHECK(settings_flush());
	}
	keep(s);
	from(s);
	CHECK(storage_init());
	calls = changes = 0;
	(void)settings_init();
	counted("settings load", BY_RING(66, 258), 0);
	change(6);
	CHECK(settings_flush());
	counted("settings save", 8, 4);
}

// With names as arguments only those parts, so that a long run can be split
static bool part(int argc, char **argv, const char *name)
{
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], name) == 0) {
			return true;
		}
	}
	return argc < 2;
}

int main(int argc, char **argv)
{
	states();
	test_counts();
#ifdef FAULT_COUNTS
	return 0;
#endif
	if (part(argc, argv, "start")) {
		test_start();
	}
	if (part(argc, argv, "save")) {
		test_save();
	}
	if (part(argc, argv, "settings")) {
		test_settings();
		CHECK(unread_starts > 0);
	}
	for (unsigned i = 0; i < 3u; i++) {
		static const char *const names[] = { "aes1", "aes2", "aes3" };
		if (!part(argc, argv, names[i])) {
			continue;
		}
		test_aes(i);
		CHECK(aes_used > 1000u && aes_refused > 1000u);		// both are tried
	}
	if (part(argc, argv, "sectors")) {
		dark_sectors();
	}
	CHECK(sim_flash_violations() == 0);
	CHECK(ops[OPS - 1].name == NULL);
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
	CHECK(runs > 0);
	printf("storageFaultTest: %u cut first saves leave no proof at all, not swept\n", no_proof);
	printf("%s: %u runs\n", failures ? "storageFaultTest FAILED" : "storageFaultTest passed", (unsigned)runs);
	sim_flash_free();
	return failures != 0;
}
