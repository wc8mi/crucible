// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// core/storage/decision_record.c: one named test for each fault that a review of its first version found, and for each
// limit (docs/spec/decision-record.md 7). Each test makes the fault, looks at the starts after it, and then does the
// next valid thing: a sync that works and stays, or a clear refusal that changes nothing.
//
//   decisionRecordTest           every test
//   decisionRecordTest <name>    one test
//
// The flash is two sectors. Each byte has two contents, before and after a cut, and each start shows one of them or a
// mix. On copy-on-write flash (NAND) a whole sector shows one or the other. There the layer below the record fixes, before
// the record's own start, what that start reads, unless the test says that it could not (settles).
// -DLAYER_STAYS_OPEN: a layer that claims to have fixed it and has not. The record can't stand that, so full_list fails.
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "storage/decision_record.h"
#include "storage/storage.h"

#define SECTOR		STORAGE_SECTOR
#define SIZE		(2u * SECTOR)
#define SLOT		128u
#define SLOTS		32u
enum { UNKNOWN = 100, NEWER, NONE = 0 };	// results that are not an answer
enum { FAIL_NOTHING, FAIL_LANDED, FAIL_BETWEEN, FAIL_CLAIMS };	// done: nothing, all, open until a start, "done" but nothing
#define MIXES		24			// ways to show what a cut left: 0 before, 1 after, else a mix

static uint8_t before[SIZE], after[SIZE], now[SIZE];
static bool nand, off;
static bool settles;				// NAND: the layer finished its start step
static long unsettle_at;			// NAND: after this change settled() is false, -1: never
static int unsettle_how;			// and that change: 0 done, 1 failed and reads old, 2 failed and reads new
static long fail_at;				// this change goes wrong with the power on, -1: none
static int fail_how;				// one of FAIL_*
static bool held;				// the storage lock
static bool lies;				// NAND: replace reports success and does nothing
static int unread;				// a sector that can't be read, 2: both, -1: none
static int refuse;				// a sector whose writes fail
static long changes, cut_at;			// writes and erases so far, and the one that is cut
static long read_at, read_nth;			// the read of this address fails: the nth one, 0: all of them
static long erase_only;			// a cut erase changes this byte alone, -1: every byte
static decision_t d;
static unsigned long starts;
static const char *test;
static jmp_buf out;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("FAIL %s, %s: %s\n", test, nand ? "NAND" : "NOR", what);
		longjmp(out, 1);
	}
}

void storage_lock(void)
{
	check(!held, "takes the lock twice");
	held = true;
}

void storage_unlock(void)
{
	check(held, "gives back a lock that it does not hold");
	held = false;
}

static uint8_t buffer[SECTOR];
uint8_t *storage_buffer_acquire(void) { return buffer; }
void storage_buffer_release(void) {}
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len)
{
	const uint8_t *p = buf;
	crc = ~crc;
	while (len--) {
		crc ^= *p++;
		for (unsigned i = 0; i < 8; i++) {
			crc = (crc >> 1) ^ (crc & 1u ? 0xEDB88320u : 0);
		}
	}
	return ~crc;
}

static bool flash_read(uint32_t a, void *buf, uint32_t n)
{
	check(a + n <= SIZE, "reads outside its sectors");
	if (off || unread == 2 || unread == (int)(a / SECTOR)) {
		return false;
	}
	if ((long)a == read_at && read_nth == 0) {
		return false;
	}
	if ((long)a == read_at && --read_nth == 0) {
		read_at = -1;
		return false;
	}
	memcpy(buf, &now[a], n);
	return true;
}

static bool cut(void)
{
	off = changes++ == cut_at;
	return off;
}

// The whole sector at once, on copy-on-write flash
static bool renew(uint32_t sector, const uint8_t *data)
{
	uint8_t *is = &now[sector * SECTOR], *old = &before[sector * SECTOR], *new = &after[sector * SECTOR];
	bool torn = cut();
	if (changes - 1 == unsettle_at) {
		unsettle_at = -1;
		settles = false;		// later writes would still work here: the record must not try them
		memcpy(old, unsettle_how ? is : data, SECTOR);
		memcpy(new, data, SECTOR);
		memcpy(is, unsettle_how == 1 ? old : new, SECTOR);
		return unsettle_how == 0;
	}
	memcpy(new, data, SECTOR);
	memcpy(old, torn ? is : data, SECTOR);
	memcpy(is, old, SECTOR);
	return !torn;
}

static bool flash_write(uint32_t a, const void *buf, uint32_t n)
{
	const uint8_t *p = buf;
	uint32_t sector = a / SECTOR;

	check(a + n <= SIZE, "writes outside its sectors");
	if (off || refuse == (int)sector) {
		return false;
	}
	if (changes == fail_at) {
		changes++;
		fail_at = -1;
		for (uint32_t i = 0; i < n; i++) {
			before[a + i] &= fail_how == FAIL_LANDED ? p[i] : 0xFF;
			after[a + i] &= fail_how == FAIL_LANDED || fail_how == FAIL_BETWEEN ? p[i] : 0xFF;
			now[a + i] = before[a + i];
		}
		return fail_how == FAIL_CLAIMS;
	}
	if (nand) {
		static uint8_t b[SECTOR];
		memcpy(b, &now[sector * SECTOR], SECTOR);
		for (uint32_t i = 0; i < n; i++) {
			b[a % SECTOR + i] &= p[i];
		}
		// Nothing to change: nothing is written, and what a cut left stays open
		return memcmp(b, &now[sector * SECTOR], SECTOR) == 0 || renew(sector, b);
	}
	bool torn = cut();
	for (uint32_t i = 0; i < n; i++) {
		before[a + i] &= torn ? 0xFF : p[i];
		after[a + i] &= p[i];
		now[a + i] = before[a + i];
	}
	return !torn;
}

static bool flash_erase(uint32_t a)
{
	uint8_t *is = &now[a];

	check(a % SECTOR == 0 && a < SIZE, "erases outside its sectors");
	if (off) {
		return false;
	}
	if (nand) {
		static uint8_t b[SECTOR];
		memset(b, 0xFF, SECTOR);
		if (unread != (int)(a / SECTOR) && memcmp(b, is, SECTOR) == 0) {
			return true;
		}
		bool ok = renew(a / SECTOR, b);
		unread = ok && unread == (int)(a / SECTOR) ? -1 : unread;
		return ok;
	}
	bool torn = cut();
	for (uint32_t i = a; i < a + SECTOR; i++) {
		if (torn && erase_only >= 0 && erase_only != (long)i) {
			continue;
		}
		after[i] = torn ? after[i] : 0xFF;
		before[i] = now[i] = 0xFF;
	}
	return !torn;
}

static bool flash_replace(uint32_t a, const void *data)
{
	check(nand && a % SECTOR == 0 && a < SIZE, "replaces outside its sectors");
	return !off && (lies || renew(a / SECTOR, data));
}

static bool flash_settled(void)
{
	check(held, "asks settled() without the storage lock");
	return settles;
}

static hal_flash_t flash = { .erase_size = SECTOR, .size = SIZE, .read = flash_read, .write = flash_write,
			     .erase = flash_erase };
const board_t board = { .flash = &flash };

// --- Steps of a test ---

static void no_faults(void)
{
	off = lies = false;
	unread = refuse = -1;
	cut_at = read_at = erase_only = fail_at = -1;
	read_nth = 0;
}

static void blank_flash(void)
{
	no_faults();
	flash.replace = nand ? flash_replace : NULL;
	flash.settled = nand ? flash_settled : NULL;
	settles = true;
	unsettle_at = -1;
	memset(before, 0xFF, SIZE);
	memset(after, 0xFF, SIZE);
	memset(now, 0xFF, SIZE);
}

static int result(void)
{
	return d.state == DECISION_NONE ? NONE : d.state == DECISION_MADE ? d.answer : d.state == DECISION_NEWER ? NEWER : UNKNOWN;
}

// One start, with a sector that can't be read (-1: none)
static int start(int mix, int bad)
{
	no_faults();
	unread = bad;
	for (uint32_t i = 0; i < SIZE; i++) {
		uint32_t n = nand ? i / SECTOR : i;
		// One byte takes the one content or the other, or each bit on its own
		uint8_t draw = (uint8_t)((n * 2654435761u) >> (mix % 24)), byte = draw & 1u ? 0xFF : 0;
		uint8_t m = mix < 2 ? (mix ? 0 : 0xFF) : nand || mix % 3 ? byte : draw;
		now[i] = (uint8_t)((before[i] & m) | (after[i] & ~m));
	}
#ifndef LAYER_STAYS_OPEN
	if (nand && settles) {
		memcpy(before, now, SIZE);
		memcpy(after, now, SIZE);
	}
#endif
	starts++;
	decision_start(&d, 0);
	unread = -1;
	return result();
}

static bool sync_cut(uint8_t answer, long at)	// at: which write or erase is cut, -1: none
{
	uint8_t id[DECISION_ID_LEN];
	memset(id, answer, sizeof(id));
	changes = 0;
	cut_at = at;
	bool prepared = decision_prepare(&d);
	check(d.ready == prepared, "ready is not what prepare returned");
	bool written = prepared && decision_write(&d, answer, id);
	check(!written || !d.ready, "ready after the answer was written");
	check(!prepared || written || d.ready, "does not say that the answer may have landed");
	return written;
}

static void sync_works(uint8_t answer)
{
	check(sync_cut(answer, -1), "a sync without a fault does not work");
}

// Whatever a cut left shows, every start now says this. Nobody but the start writes
static void stays(int want)
{
	for (int mix = 0; mix < MIXES; mix++) {
		check(start(mix, -1) == want, "the result changes at a later start");
	}
}

// The next valid action: a sync, which works and stays
static void recovers(void)
{
	sync_works(50);
	stays(50);
}

static void refuses(void)			// and changes nothing
{
	static uint8_t was[3][SIZE];
	const uint8_t id[DECISION_ID_LEN] = { 0 };
	bool ready = d.ready;
	changes = 0;
	memcpy(was[0], before, SIZE);
	memcpy(was[1], after, SIZE);
	memcpy(was[2], now, SIZE);
	check(!decision_prepare(&d) && !decision_write(&d, 1, id), "goes on where it must refuse");
	check(changes == 0 && !memcmp(was[0], before, SIZE) && !memcmp(was[1], after, SIZE) && !memcmp(was[2], now, SIZE),
	      "changes the flash where it must refuse");
	check(d.ready == ready, "a refused call changes what the write said");
}

static void put(uint32_t a, const void *p, uint32_t n)	// certain content
{
	memcpy(&before[a], p, n);
	memcpy(&after[a], p, n);
}

static void put_entry(unsigned sector, unsigned slot, uint8_t format, uint8_t kind, uint8_t zero, uint32_t number)
{
	uint8_t b[SLOT];
	memset(b, 0xFF, sizeof(b));
	memset(b, 0, 32);
	memcpy(b, "CFDC", 4);
	b[4] = format;
	b[5] = 7;
	b[6] = kind;
	b[7] = zero;
	for (unsigned i = 0; i < 4; i++) {
		b[8 + i] = (uint8_t)(number >> (8u * i));
	}
	uint32_t crc = storage_crc32(0, b, 28);
	for (unsigned i = 0; i < 4; i++) {
		b[28 + i] = (uint8_t)(crc >> (8u * i));
	}
	memset(&b[32], 0, 4);
	b[64] = 0;
	put(sector * SECTOR + slot * SLOT, b, SLOT);
}

// --- The tests ---

// Blockers 1, 5 and 6 of the review (threshold, threshold_minimal, nstep64_wipe, nstep64_line266, nand_rollback_63):
// recoveries and syncs that are cut again and again at one place, any place, use up whatever counts them. The next sync
// must work, its answer must stay, and an older one must never return
static void repeated_cuts(void)
{
	for (long at = 0; at < (nand ? 14 : 104); at++) {
		for (int mix = 0; mix < 5; mix++) {
			blank_flash();
			start(0, -1);
			sync_works(1);
			sync_works(2);
			check(start(0, 0) == UNKNOWN, "a sector that can't be read is passed over");
			unread = nand ? 0 : -1;
			int r = UNKNOWN;
			for (int i = 0; r == UNKNOWN && i < 58; i++) {
				bool ok = sync_cut(3, at);
				r = start(mix, -1);
				check(r == UNKNOWN || r == 3 || (r == 2 && !ok), "an answer that is not allowed");
			}
			stays(r);
			recovers();
		}
	}
}

// Blocker 2 (cancellation, raise_note_flap): one cut at every place of a sync and of a recovery. The next start may say
// the old result or the new one. After that nothing may change it but a sync
static void one_cut(void)
{
	for (int recovery = 0; recovery < 2; recovery++) {
		bool done = false;
		for (long at = 0; !done; at++) {
			for (int mix = 0; mix < MIXES; mix++) {
				blank_flash();
				start(0, -1);
				sync_works(1);
				start(0, recovery ? 0 : -1);
				done = sync_cut(2, at);
				int r = start(mix, -1);
				check(r == 2 || (!done && r == (recovery ? UNKNOWN : 1)) || (recovery && !done && r == 1),
				      "an answer that is not allowed");
				stays(r);
				recovers();
			}
		}
		check(changes >= (nand ? 3 : 5), "the sync ended too early for this test");
	}
}

// Blocker 3 (newer_read_error, newer_overwrite): a read error at any one place, once or for good, never hides a newer
// format that could be read, and nothing changes. The next valid action is newer firmware: a sync is refused
static void newer_format(void)
{
	for (uint32_t a = 0; a < SIZE; a += 32) {
		for (int nth = 0; nth < 3; nth++) {
			for (unsigned slot = 0; slot < 3; slot++) {
				uint32_t body = SECTOR + slot * SLOT;
				if (a == body) {
					continue;		// then nobody can know
				}
				blank_flash();
				put_entry(0, 0, 1, 0, 0, 1);
				memset(&before[32], 0xFF, 4);	// not settled yet, so a start would write
				memset(&after[32], 0xFF, 4);
				put_entry(1, slot, 2, 0, 0, 2);
				memcpy(now, before, SIZE);
				changes = 0;
				read_at = a;
				read_nth = nth;
				decision_start(&d, 0);
				check(result() == NEWER && changes == 0, "a newer format is hidden by a read error");
				refuses();
				stays(NEWER);
			}
		}
	}
}

// Blocker 4 (blind_wipe, blind_wipe_nstep7), and known limit 3. NOR: a sector that can't be read is never erased. The
// sync is refused, and works once the sector can be read again. Zeros that the chip refuses stop the erase too
static void unreadable_sector(void)
{
	for (int bad = 0; bad < 2; bad++) {
		blank_flash();
		start(0, -1);
		sync_works(1);
		sync_works(2);
		for (int i = 0; i < 3; i++) {
			check(start(0, bad) == UNKNOWN, "a sector that can't be read is passed over");
			unread = bad;
			if (!nand) {
				refuses();
			}
		}
		if (nand) {			// there an erase is old or new, so the sector is erased and used
			sync_works(3);
			stays(3);
		} else {
			stays(2);
		}
		start(0, -1);
		refuse = 1 - d.live;
		changes = 0;
		if (nand) {			// no zeros there: the write of the answer fails
			check(!sync_cut(9, -1) && d.failed, "a sector that takes no writes is used");
		} else {
			check(!decision_prepare(&d) && changes == 0 && d.failed, "erases a sector that refused its zeros");
		}
		stays(nand ? 3 : 2);
		recovers();
	}
}

// Blocker 7, and prepare_both_err_not_failed: a read error at each single place of a sync or a recovery, with the power
// on. After an error everything is refused until the next start
static void read_errors(void)
{
	blank_flash();
	start(0, -1);
	sync_works(1);
	unread = 2;
	check(!decision_prepare(&d) && d.failed, "an error on both sectors does not stop the sync");
	unread = -1;
	refuses();
	stays(1);
	start(0, -1);
	unread = d.live;				// the sector that answers
	refuses();
	unread = -1;
	check(d.failed, "an error on the sector that answers does not stop the sync");
	stays(1);
	recovers();
	for (int recovery = 0; recovery < 2; recovery++) {
		for (uint32_t a = 0; a < SIZE; a += 32) {
			for (int nth = 1; nth < 5; nth++) {
				blank_flash();
				start(0, -1);
				sync_works(1);
				start(0, recovery ? 0 : -1);
				read_at = a;
				read_nth = nth;
				bool ok = sync_cut(2, -1), hit = read_at < 0;
				check(ok || hit, "a sync without a fault does not work");
				if (!ok) {
					refuses();
				}
				int r = start(0, -1);
				check(r == 2 || (!ok && (r == 1 || (recovery && r == UNKNOWN))), "an answer that is not allowed");
				stays(r);
				recovers();
			}
		}
	}
}

// Known limit 2, and the list that is full on one side only. Each sector starts with `used` cut "cannot tell" entries
static void fill(unsigned sector, unsigned used, uint8_t kind)
{
	for (unsigned i = 0; i < used; i++) {
		put_entry(sector, i, 1, kind, 0, 1);
	}
}

// NOR, one list full: recoveries cut at the same place until all 32 places of one sector say "cannot tell". The next
// start still says "cannot tell", and the next sync goes on without a new entry, because the one there is certain
static void full_list_nor(void)
{
	for (long at = 3; at < 37; at++) {		// after the new entry, while the other sector is wiped
		for (int mix = 0; mix < 5; mix++) {
			blank_flash();
			start(0, -1);
			sync_works(1);			// in sector 1
			int r = start(0, 0);
			for (unsigned i = 0; i < SLOTS - 1u; i++) {
				check(r == UNKNOWN && !sync_cut(2, at), "a cut recovery is not \"cannot tell\"");
				r = start(mix, -1);
			}
			check(now[2u * SECTOR - SLOT] == 'C', "the list is not full, so this tests nothing");
			stays(UNKNOWN);			// the next start
			check(!sync_cut(2, 5) && start(mix, -1) == UNKNOWN, "a cut with a full list is not \"cannot tell\"");
			stays(UNKNOWN);
			recovers();			// the next sync
		}
	}
	// Full, but the last entry is an answer and not "cannot tell": there is no place to say it, so nothing is touched
	blank_flash();
	fill(0, SLOTS, 0);
	put_entry(1, 0, 1, 0, 0, UINT32_MAX);
	check(start(0, -1) == UNKNOWN, "a list with the last number answers");
	for (unsigned i = 1; i < SLOTS; i++) {
		put_entry(1, i, 1, 0, 0, UINT32_MAX);
	}
	start(0, -1);
	refuses();
	stays(UNKNOWN);
}

// NAND: every place of a recovery is cut until the list is full, once with an answer as the last entry that counts and once
// with "cannot tell". Then the replace that starts the list again is cut. The starts after it all say the same, and so
// do those after the next sync
static void full_list_nand(void)
{
	unsigned answers = 0, unknowns = 0;

	for (long at = 0; at < 9; at++) {
		for (int shows = 0; shows < 4; shows++) {	// what each cut shows, and what the last one shows first
			blank_flash();
			start(0, -1);
			sync_works(1);				// in sector 1
			for (unsigned i = 0; i < 80u && now[2u * SECTOR - SLOT] != 'C'; i++) {
				int r = start(shows & 1, 0);
				check(r == UNKNOWN, "a sector that can't be read is passed over");
				bool ok = sync_cut(2, at);
				check(!ok || at > 7, "the cut comes after the sync");
				r = start(shows & 1, -1);
				check(r == 1 || r == UNKNOWN || r == 2, "an answer that is not allowed");
			}
			if (now[2u * SECTOR - SLOT] != 'C') {
				continue;			// this cut ends in a list that is used from its first place
			}
			int was = start(0, -1);
			answers += was == 1;
			unknowns += was == UNKNOWN;
			start(0, 0);
			check(!sync_cut(2, 0) && off && changes == 1, "the list is not replaced first");
			int r = start(shows >> 1, -1);
			check(r == UNKNOWN || r == was, "an answer that is not allowed");
			for (int i = 0; i < 6; i++) {
				check(start(i & 1, -1) == r, "the result changes at a later start");
			}
			recovers();
		}
	}
	check(answers > 0 && unknowns > 0, "no full list of each kind, so this tests nothing");
}

static void full_list(void)
{
	if (nand) {
		full_list_nand();
	} else {
		full_list_nor();
	}
}

// NAND: the layer could not finish its start step, or does not tell. A sector may then still change, and nothing can be
// written that ends it. So the record gives no answer, writes nothing, and says the right thing at the next good start
static void not_settled(void)
{
	if (!nand) {
		return;
	}
	for (int kind = 0; kind < 3; kind++) {
		for (long at = 0; at < 6; at++) {
			blank_flash();
			start(0, -1);
			sync_works(1);
			bool done = sync_cut(2, at);
			settles = kind == 0;
			flash.settled = kind == 1 ? NULL : flash_settled;
			if (kind == 2) {			// it stops being true after the start
				settles = true;
				start(0, -1);
				settles = false;
				refuses();
			}
			for (int i = 0; kind < 2 && i < 6; i++) {
				settles = kind == 1;
				check(start(i & 1, -1) == UNKNOWN, "answers on flash that may still change");
				refuses();
			}
			settles = true;
			flash.settled = flash_settled;
			int r = start(1, -1);
			check(r == 2 || (r == 1 && !done), "an answer that is not allowed");
			stays(r);
			recovers();
		}
	}
}

// NAND: settled() turns false at any one change of a start, a sync or a recovery (also one that replaces a full list), the
// writes of the answer among them. The change itself may have worked. The record says "cannot tell" at once and writes nothing more. After a restart with a
// finished start step it gives one answer that stays, and the next sync works
static void settled_ends(void)
{
	if (!nand) {
		return;
	}
	for (int kind = 0; kind < 12; kind++) {
		const int during = kind / 3;		// 0: a sync, 1: a recovery, 2: a start that settles an entry, 3: a full list
		long at = 0;
		for (bool ended = true; ended; at++) {
			for (int mix = 0; mix < 4; mix++) {
				blank_flash();
				unsettle_how = kind % 3;
				if (during == 2) {
					put_entry(1, 0, 1, 0, 0, 1);
					memset(&before[SECTOR + 32u], 0xFF, 4);
					memset(&after[SECTOR + 32u], 0xFF, 4);
				} else if (during == 3) {
					fill(1, SLOTS, 1);
					fill(0, 1, 0);
					check(start(0, -1) == UNKNOWN, "a full list of \"cannot tell\" gives an answer");
				} else {
					start(0, -1);
					sync_works(1);
					sync_works(2);			// in sector 0, so a recovery erases it
					start(0, during == 1 ? 0 : -1);
				}
				changes = 0;
				unsettle_at = at;
				bool ok = during == 2 ? start(0, -1) == 7 : sync_cut(3, -1);
				ended = !settles;
				check(ok == !ended, "a sync without a fault does not work, or one with a fault does");
				if (!ended) {
					break;
				}
				check(result() == UNKNOWN && d.failed, "answers after settled() turned false");
				check(changes == at + 1, "goes on after settled() turned false");
				refuses();
				bool maybe = d.ready;
				check(start(mix & 1, -1) == UNKNOWN, "answers on flash that may still change");
				refuses();
				settles = true;
				int r = start(mix, -1);
				check(during == 2 ? r == 7 : (r == 3 && maybe) || (r == 2 && during < 2) || (r == UNKNOWN && during != 0),
				      "an answer that is not allowed");
				stays(r);
				recovers();
			}
		}
		check(at > (during == 2 ? 2 : 3), "too few changes, so this tests nothing");
	}
}

// Every way in which the write of the answer can fail after a good prepare: what the caller is told, against what the next
// good start says. Not ready: nothing was written, and the result before stands. Ready: the new answer or the result before.
// A refused call in between does not change what was told, and the next sync works
static void failed_writes(void)
{
	enum { BEFORE_IT, UNSETTLES, IS_CUT, FAILS, NO_READ_BACK, FAULTS };
	static const uint32_t part[] = { 0, 64, 32 };		// of an entry: body, first step, seal
	for (int kind = 0; kind < 2 * FAULTS; kind++) {
		const int fault = kind / 2, was = kind % 2 ? UNKNOWN : 1;	// after a sync or after a recovery
		unsigned said = 0;				// 1: the result before, 2: the new answer
		if (!nand && fault < IS_CUT) {
			continue;
		}
		for (int how = 0; how < (fault == UNSETTLES ? 3 : fault == FAILS ? 4 : 1); how++) {
			if (nand && fault == FAILS && (how == FAIL_LANDED || how == FAIL_BETWEEN)) {
				continue;			// there settled() turns false: UNSETTLES
			}
			for (long at = 0; at < (fault == BEFORE_IT ? 1 : 3); at++) {
				for (int mix = 0; mix < MIXES; mix++) {
					const uint8_t id[DECISION_ID_LEN] = { 2 };
					blank_flash();
					start(0, -1);
					sync_works(1);
					if (was == UNKNOWN) {	// a list that says "cannot tell", whatever the other one holds
						put_entry(d.live, 1, 1, 1, 0, 0);
					}
					check(start(0, -1) == was && decision_prepare(&d) && d.ready,
					      "a prepare without a fault does not work");
					changes = 0;
					settles = fault != BEFORE_IT;
					unsettle_at = fault == UNSETTLES ? at : -1;
					unsettle_how = how;
					cut_at = fault == IS_CUT ? at : -1;
					fail_at = fault == FAILS ? at : -1;
					fail_how = how;
					read_at = fault == NO_READ_BACK ? (long)(d.target * SECTOR + d.slot * SLOT + part[at]) : -1;
					read_nth = 1;
					check(!decision_write(&d, 2, id) && d.failed, "a write that failed is reported as done");
					check(fault != BEFORE_IT || changes == 0, "writes on flash that may still change");
					check(changes == (fault == BEFORE_IT ? 0 : at + 1), "goes on after a write that failed");
					check(d.ready == (fault != BEFORE_IT), "does not say that the answer may have landed");
					check(result() == (settles ? was : UNKNOWN), "the wrong result after a write that failed");
					refuses();
					bool maybe = d.ready;
					settles = true;
					int r = start(mix, -1);
					check(r == was || (r == 2 && maybe), "an answer that is not allowed");
					said |= r == 2 ? 2 : 1;
					stays(r);
					recovers();
				}
			}
		}
		check(said == (fault == BEFORE_IT ? 1 : 3), "only one of the two results was seen, so this tests too little");
	}
}

// NAND: a replace that reports success and did nothing. It is read back, so the other sector is not wiped
static void replace_lies(void)
{
	if (!nand) {
		return;
	}
	blank_flash();
	fill(1, SLOTS, 1);
	fill(0, 1, 0);
	check(start(0, -1) == UNKNOWN, "a full list of \"cannot tell\" gives an answer");
	lies = true;
	changes = 0;
	check(!decision_prepare(&d) && d.failed && changes == 0, "goes on after a replace that did nothing");
	refuses();
	stays(UNKNOWN);
	recovers();
}

// Known limit 2: both lists full. The sync is refused, now and after every later start, and nothing changes. It takes
// more than 60 recoveries in a row, all of them cut
static void both_lists_full(void)
{
	if (nand) {
		return;
	}
	blank_flash();
	start(0, -1);
	sync_works(1);
	start(0, 0);
	unsigned n = 0;
	for (bool wrote = true; wrote; n++) {
		// First once both sectors say "cannot tell", then each time after one more entry
		sync_cut(2, n == 0 ? 39 : 3);
		wrote = changes > 0;
		check(start(0, -1) == UNKNOWN, "a cut recovery is not \"cannot tell\"");
		check(n < 200, "goes on with both lists full");
	}
	check(n > 60, "fewer than 60 cut recoveries fill both lists");
	for (int i = 0; i < 3; i++) {
		refuses();
		stays(UNKNOWN);
	}
}

// Remarks (wrap, uint32_max_minus_1): an entry with the last number does not count, so a sync that would write it is
// refused, and the answer stays. A recovery starts the numbers again
static void last_number(void)
{
	blank_flash();
	put_entry(1, 0, 1, 0, 0, UINT32_MAX);
	check(start(0, -1) == UNKNOWN, "the last number answers");
	recovers();
	check(d.number == 1, "the numbers do not start again");
	blank_flash();
	put_entry(1, 0, 1, 0, 0, UINT32_MAX - 2u);
	check(start(0, -1) == 7, "a number near the last does not answer");
	sync_works(8);
	refuses();					// without a start between
	stays(8);
	start(0, -1);
	refuses();
	stays(8);
}

// Never written, so never a guess. A sync ends each
static void strange_content(void)
{
	static const struct { uint8_t format, kind, zero; } odd[] = { { 0, 0, 0 }, { 1, 2, 0 }, { 1, 0, 1 } };
	for (unsigned i = 0; i < sizeof(odd) / sizeof(odd[0]); i++) {
		blank_flash();
		put_entry(0, 0, 1, 0, 0, 1);
		put_entry(1, 0, odd[i].format, odd[i].kind, odd[i].zero, 2);
		check(start(0, -1) == UNKNOWN, "an entry that nobody writes is used or passed over");
		stays(UNKNOWN);
		recovers();
	}
	blank_flash();
	put_entry(0, 0, 1, 0, 0, 5);
	put_entry(1, 0, 1, 0, 0, 5);
	check(start(0, -1) == UNKNOWN, "one of two equal numbers is picked");
	recovers();
	for (int fill_with = 0; fill_with < 2; fill_with++) {
		blank_flash();
		memset(before, fill_with ? 0x42 : 0, SIZE);
		memset(after, fill_with ? 0x42 : 0, SIZE);
		check(start(0, -1) == NONE, "foreign bytes are a decision");
		recovers();
	}
}

// A sector that could not be read at the start was not settled, so a sync does not rely on it, also when it can be read
// again. The next start settles it, and then a sync works
static void unsettled_sector(void)
{
	bool done = false;
	for (long at = 0; !done; at++) {
		blank_flash();
		start(0, -1);
		sync_works(1);
		done = sync_cut(2, at);
		check(start(0, 2) == UNKNOWN, "two sectors that can't be read give an answer");
		refuses();
		int r = start(1, -1);
		check(r == 2 || (r == 1 && !done), "an answer that is not allowed");
		stays(r);
		recovers();
	}
}

// A "cannot tell" that a cut left without its step, and that the start then settled as not counting (steps 1 and 2). A
// cut erase can take step 2 away again and leave all the rest. The zeros over every body, not only the first, stop that
static void ended_entry(void)
{
	static const uint8_t zero;
	for (unsigned slot = 1; slot < SLOTS; slot++) {
		bool done = false;
		for (long at = 0; !done; at++) {
			blank_flash();
			put_entry(0, 0, 1, 0, 0, 5);
			put_entry(0, slot, 1, 1, 0, 0);
			put(slot * SLOT + 65u, &zero, 1);
			put_entry(1, 0, 1, 0, 0, 6);
			check(start(0, -1) == 7 && d.live == 1, "an entry that does not count is used");
			erase_only = (long)(slot * SLOT + 65u);
			done = sync_cut(2, at);
			int r = start(0, -1);
			check(r == 2 || (r == 7 && !done), "a cut erase brings an ended entry back");
			stays(r);
			recovers();
		}
	}
}

// A recovery that is cut while it wipes the sector it kept: "cannot tell" is there whole or in part, another way at each
// start. At the next start the other sector, which has it for certain, can't be read. The recovery then keeps the half
// wiped one, and must write "cannot tell" on it again before it wipes the certain one
static void half_wiped(void)
{
	bool done = false;
	for (long at = 0; !done; at++) {
		for (int mix = 0; !done && mix < 2; mix++) {
			bool end = false;
			for (long then = 0; !end; then++) {
				blank_flash();
				start(0, -1);
				sync_works(1);			// in sector 1
				start(0, 0);
				done = sync_cut(2, at);
				if (done || start(mix, -1) != UNKNOWN) {
					break;
				}
				start(mix, 0);
				end = sync_cut(3, then);
				int r = start(1 - mix, -1);
				check(r == 3 || (r == UNKNOWN && !end), "an answer that is not allowed");
				check(start(mix, -1) == r && start(1 - mix, -1) == r, "the result changes at a later start");
			}
		}
	}
}

// The word that an older factory reset looked for at the start of this area (bytes 4F 44 52 4E), with nothing else: no
// decision, and the first sync works, cut or not
static void leftover_word(void)
{
	static const uint8_t word[4] = { 0x4F, 0x44, 0x52, 0x4E };
	bool done = false;
	for (long at = -1; !done; at++) {
		blank_flash();
		memcpy(before, word, 4);
		memcpy(after, word, 4);
		check(start(0, -1) == NONE, "the word counts as something");
		if (at < 0) {
			sync_works(1);
			stays(1);
			recovers();
			continue;
		}
		done = sync_cut(1, at);
		int r = start(0, -1);
		check(done ? r == 1 : r == NONE || r == UNKNOWN || r == 1, "an answer that is not allowed");
		check(start(1, -1) == r, "the result changes at a later start");
		recovers();
	}
}

static void order_of_calls(void)
{
	const uint8_t id[DECISION_ID_LEN] = { 1 };
	blank_flash();
	start(0, -1);
	changes = 0;
	check(!decision_write(&d, 1, id) && changes == 0 && !d.ready, "writes without a prepare");
	start(0, -1);
	sync_works(1);
	changes = 0;
	check(!decision_write(&d, 2, id) && changes == 0 && !d.ready, "writes twice for one prepare");
	stays(1);
	for (int i = 0; i < 100; i++) {
		check(decision_prepare(&d), "a second prepare does not work");
	}
	check(decision_write(&d, 2, id), "a write after two prepares does not work");
	stays(2);
	recovers();
}

static void bad_place(void)			// never a call into flash that can't hold the record
{
	static const uint32_t base[] = { 1, SECTOR - 1u, SECTOR, SIZE, 0xFFFFF000u };
	for (unsigned i = 0; i < 7; i++) {
		blank_flash();
		flash.erase_size = i == 5 ? 65536u : SECTOR;
		flash.size = i == 6 ? SECTOR : SIZE;
		decision_start(&d, i < 5 ? base[i] : 0);
		bool ok = result() == UNKNOWN;
		refuses();
		flash.erase_size = SECTOR;
		flash.size = SIZE;
		check(ok, "a place outside the flash gives an answer");
	}
	start(0, -1);
	recovers();
}

static const struct { const char *name; void (*run)(void); } tests[] = {
	{ "repeated_cuts", repeated_cuts }, { "one_cut", one_cut }, { "newer_format", newer_format },
	{ "unreadable_sector", unreadable_sector }, { "read_errors", read_errors }, { "full_list", full_list },
	{ "not_settled", not_settled }, { "settled_ends", settled_ends }, { "failed_writes", failed_writes },
	{ "replace_lies", replace_lies },
	{ "both_lists_full", both_lists_full }, { "last_number", last_number }, { "strange_content", strange_content },
	{ "unsettled_sector", unsettled_sector }, { "ended_entry", ended_entry }, { "half_wiped", half_wiped },
	{ "leftover_word", leftover_word }, { "order_of_calls", order_of_calls }, { "bad_place", bad_place },
};

int main(int argc, char **argv)
{
	unsigned ran = 0, failed = 0;
	for (unsigned i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		if (argc > 1 && strcmp(argv[1], tests[i].name) != 0) {
			continue;
		}
		test = tests[i].name;
		for (int k = 0; k < 2; k++) {
			nand = k == 1;
			ran++;
			held = false;
			if (setjmp(out) == 0) {
				tests[i].run();
			} else {
				failed++;
			}
		}
	}
	printf("decisionRecordTest: %u runs, %u failed, %lu starts\n", ran, failed, starts);
	return ran == 0 || failed ? 1 : 0;
}
