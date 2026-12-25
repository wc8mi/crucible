// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The two codeplug banks in the reserved start of the native area (core/storage/storage.h) and their own journal. Built
// with CONFIG_CODEPLUG_BANKS on and off; both print a checksum of every flash call a radio on the open-firmware images
// makes, and the Makefile compares the two
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define SECTOR		STORAGE_SECTOR
#define NATIVE		0xB2000u
#define FLASH_SIZE	(NATIVE + STORAGE_NATIVE_PLAN + 0x4000u)
#define OPENFW_FLASH	0x20000u
#define J0		0x19000u	// the journal of the open-firmware images
#define PJ0		(NATIVE + STORAGE_JOURNAL_AT)
#define BANK_P		(NATIVE + STORAGE_BANK_P_AT)
#define BANK_Q		(NATIVE + STORAGE_BANK_Q_AT)
#define CAL		0x10000u

#define MAP(native_bytes) { \
	.settings_addr = 0x11000u, .settings_size = 0x2000u, .journal_addr = J0, \
	.openfw_eeprom = 0, .openfw_flash = OPENFW_FLASH, .openfw_end = NATIVE, \
	.calibration_addr = CAL, .calibration_size = 0x200u, \
	.native_addr = NATIVE, .native_size = (native_bytes) }
static const hal_flash_map_t map = MAP(STORAGE_NATIVE_PLAN + 0x4000u);
#if CONFIG_CODEPLUG_BANKS
static const hal_flash_map_t map_exact = MAP(STORAGE_NATIVE_PLAN);
#endif

// The simulated flash behind a checksum of each call and its data
static uint32_t trace, calls;
static uint32_t reads, bad_read;	// read calls, and which of them fails (from 1; 0: none)
static uint32_t changes, late;		// writes and erases, and those after the read that failed
static uint32_t in_p;			// writes and erases in bank P
static uint32_t first;			// the address of the first write or erase since it was set to 0
static bool note(uint8_t op, uint32_t addr, uint32_t len, const void *data, bool ok)
{
	const uint32_t call[3] = { op | (uint32_t)ok << 8, addr, len };
	trace = storage_crc32(storage_crc32(trace, call, sizeof(call)), data, data != NULL ? len : 0);
	calls++;
	if (op != 1) {
		changes++;
		late += bad_read != 0 && reads >= bad_read;
		in_p += addr - (NATIVE + STORAGE_BANK_P_AT) < STORAGE_BANK_SIZE;
		first = first != 0 ? first : addr;
	}
	return ok;
}
static bool t_init(void) { return true; }
static uint32_t weak_at;		// a write there is cut (SIM_WEAK), 0: none
static bool t_read(uint32_t a, void *b, uint32_t n)
{
	bool ok = ++reads != bad_read && sim_flash.read(a, b, n);
	return note(1, a, n, ok ? b : NULL, ok);
}
static bool t_write(uint32_t a, const void *b, uint32_t n)
{
	if (weak_at != 0 && a == weak_at) {
		sim_flash_fault(SIM_WEAK, 0);
	}
	return note(2, a, n, b, sim_flash.write(a, b, n));
}
static bool t_erase(uint32_t a) { return note(3, a, 0, NULL, sim_flash.erase(a)); }
static hal_flash_t flash = { .init = t_init, .erase_size = SECTOR, .read = t_read, .write = t_write, .erase = t_erase };
const board_t board = { .name = "test", .flash = &flash };

static void create(const hal_flash_map_t *m)
{
	sim_flash_create(FLASH_SIZE, m);
	flash.map = m;
	flash.size = FLASH_SIZE;
	flash.replace = NULL;
}

static void fill(uint8_t *b, uint8_t seed, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		b[i] = (uint8_t)(seed + i * 7u + (i >> 8) * 3u);
	}
}

#if CONFIG_CODEPLUG_BANKS
static uint8_t was[FLASH_SIZE];
static void keep(void) { memcpy(was, sim_flash_data, FLASH_SIZE); }
// Whether the flash outside of len bytes at addr is as at keep()
static bool same_but(uint32_t addr, uint32_t len)
{
	return memcmp(was, sim_flash_data, addr) == 0 &&
	       memcmp(&was[addr + len], &sim_flash_data[addr + len], FLASH_SIZE - addr - len) == 0;
}
#endif

// --- both builds ---

#define SAVES 3
#define ALL_SAVES 5			// with the ones longer than one transaction: data, and to erased
static uint8_t long_e[SECTOR + 0x100u];
// base may be in the bank in use: then the save names the address its codeplug has in the open-firmware images
static bool save(unsigned kind, uint32_t base, const uint8_t *img, const uint8_t *e)
{
#if CONFIG_CODEPLUG_BANKS
	uint32_t at = base - (storage_place() == STORAGE_PLACE_Q ? BANK_Q : BANK_P);
	if (storage_place() > STORAGE_PLACE_A && at < STORAGE_BANK_SIZE) {
		CHECK(at + 2u * SECTOR <= 0xB000u);	// the bank's first run of sectors: the same offset in both
		return kind == 0 ? storage_codeplug_sector_write(at, img) :
		       kind == 1 ? storage_codeplug_write(at + 0x40u, e, 64) :
		       kind == 2 ? storage_codeplug_write(at + SECTOR - 32u, e, 64) :
		       storage_codeplug_write(at + 0x40u, kind == 3 ? long_e : NULL, sizeof(long_e));
	}
#endif
	return kind == 0 ? storage_sector_write(base, img) : kind == 1 ? storage_write(base + 0x40u, e, 64) :
	       kind == 2 ? storage_write(base + SECTOR - 32u, e, 64) :
	       storage_write(base + 0x40u, kind == 3 ? long_e : NULL, sizeof(long_e));
}

// A radio on the open-firmware images: saves, power cuts, a failed read, a foreign region and its claim
static void test_as_today(void)
{
	static uint8_t img[SECTOR], e[64], start[FLASH_SIZE];

	fill(img, 70, SECTOR);
	fill(e, 5, sizeof(e));
	create(&map);
	fill(&sim_flash_data[NATIVE], 33, STORAGE_NATIVE_PLAN);	// nobody looks at this
	trace = calls = 0;
	CHECK(storage_init());
	memcpy(start, sim_flash_data, FLASH_SIZE);
	for (unsigned kind = 0; kind < SAVES; kind++) {
		bool done = false;
		for (uint32_t cut = 1; !done; cut += cut < 200 ? 7 : 997) {
			memcpy(sim_flash_data, start, FLASH_SIZE);
			CHECK(storage_init());
			sim_flash_cut_after(cut);
			done = save(kind, 0x3000u, img, e);
			sim_flash_power_on();
			storage_init();
			CHECK(storage_ready() && !storage_pending());
			CHECK(save(kind, 0x3000u, img, e) && save(kind, 0x3000u, img, e));
		}
	}
	sim_flash_bad_read(J0, 4);
	storage_init();
	CHECK(storage_pending() && !save(1, 0x5000u, img, e));
	sim_flash_bad_read(0, 0);
	CHECK(save(1, 0x5000u, img, e) && !storage_pending());
	memset(&sim_flash_data[0x11000u], 0x33, 0x2000u);
	memset(&sim_flash_data[J0], 0x33, 0x2000u);
	CHECK(!storage_init() && !save(0, 0x3000u, img, e) && storage_claim_request() && storage_claim());
	CHECK(save(0, 0x7000u, img, e) && save(2, 0x3000u, img, e));
	CHECK(storage_init());
	CHECK(sim_flash_violations() == 0);
	printf("as today: %u flash calls, checksum %08x\n", (unsigned)calls, (unsigned)trace);
}

// The boot of a radio, up to its housekeeping task: from then on a save may give up an entry that three starts failed on
static void boot_a(void)
{
	(void)storage_init();
	storage_job_poll();
}

// A chosen limit, not an oversight: on the open-firmware images a sector that can't be read at three starts gives the
// entry up at the next save, and when the sector reads again its record is half new, half old. A sector that never reads
// again must not refuse every save for good there. The banks' journal does it the other way (test_target_unreadable)
static void test_a_gives_up(void)
{
	static uint8_t img[SECTOR], old[2 * SECTOR], e[64], new2[2 * SECTOR];
	static const uint32_t base = 0x3000u;
	storage_stats_t st;

	for (unsigned c = 0; c < 4; c++) {
		bool whole = c >= 2;
		unsigned starts = 2 + c % 2;		// 2: not given up
		create(&map);
		boot_a();
		fill(sim_flash_data, 1, 0x10000u);
		fill(img, 70, SECTOR);
		memset(e, 0x5A, sizeof(e));
		memcpy(old, &sim_flash_data[base], sizeof(old));
		memcpy(new2, old, sizeof(old));
		memcpy(&new2[whole ? 0 : SECTOR - 32u], whole ? img : e, whole ? SECTOR : sizeof(e));
		sim_flash_draw(SIM_READ_OLD, 1);
		if (whole) {
			sim_flash_cut_after(SECTOR + 26u);	// J0 and J1 are written, the target isn't erased yet
		} else {
			weak_at = J0 + 24u + sizeof(e) + 4u;	// the first sector is done, the second's copy not bound
		}
		CHECK(!save(whole ? 0 : 2, base, img, e));
		weak_at = 0;
		sim_flash_fault(SIM_NO_FAULT, 0);
		sim_flash_power_on();
		sim_flash_bad_read(base + (whole ? 0 : SECTOR), SECTOR);
		for (unsigned i = 0; i < starts; i++) {
			boot_a();
			CHECK(storage_pending());
		}
		CHECK(save(1, 0x7000u, img, e) == (starts == 3));
		storage_get_stats(&st);
		CHECK(st.pending == (starts != 3));
		sim_flash_bad_read(0, 0);
		boot_a();
		CHECK(!storage_pending() && (memcmp(&sim_flash_data[base], new2, sizeof(new2)) == 0) == (starts != 3) &&
		      memcmp(&sim_flash_data[base], old, sizeof(old)) != 0);
		CHECK(save(2, 0x7000u, img, e));
	}
	CHECK(sim_flash_violations() == 0);
}

#if CONFIG_CODEPLUG_BANKS
// --- the banks ---

static bool start(storage_place_t p)
{
	return storage_mount() && storage_start(p);
}

static uint8_t img_n[SECTOR], edit[0x2000];

static uint32_t bank_of(storage_place_t p) { return p == STORAGE_PLACE_P ? BANK_P : BANK_Q; }

// A radio with settings, and other content in each place
static void setup(void)
{
	static uint8_t made[FLASH_SIZE];
	static bool have;

	create(&map);
	if (!have) {
		CHECK(storage_init());
		fill(sim_flash_data, 1, 0x10000u);
		fill(&sim_flash_data[CAL], 50, 0x200u);
		fill(&sim_flash_data[NATIVE], 21, 2u * SECTOR);
		fill(&sim_flash_data[BANK_P], 90, STORAGE_BANK_SIZE);
		fill(&sim_flash_data[BANK_Q], 160, STORAGE_BANK_SIZE);
		memcpy(made, sim_flash_data, FLASH_SIZE);
		fill(img_n, 201, SECTOR);
		fill(long_e, 37, sizeof(long_e));
		memset(edit, 0x5A, sizeof(edit));
		have = true;
	}
	memcpy(sim_flash_data, made, FLASH_SIZE);
}

// What a finished save gives in the two sectors at base
static void wanted(unsigned kind, uint32_t base, uint8_t w[2 * SECTOR])
{
	memcpy(w, &was[base], 2 * SECTOR);
	if (kind == 0) {
		memcpy(w, img_n, SECTOR);
	} else if (kind == 3) {
		memcpy(w + 0x40u, long_e, sizeof(long_e));
	} else if (kind == 4) {
		memset(w + 0x40u, 0xFF, sizeof(long_e));
	} else {
		memcpy(w + (kind == 1 ? 0x40u : SECTOR - 32u), edit, 64);
	}
}

static bool changed(uint32_t base) { return memcmp(&sim_flash_data[base], &was[base], 2 * SECTOR) != 0; }
static bool holds(uint32_t base, const uint8_t w[2 * SECTOR]) { return memcmp(&sim_flash_data[base], w, 2 * SECTOR) == 0; }

// The flash outside of two sectors at base and of the banks' journal is as at keep()
static bool rest_same(uint32_t base)
{
	bool in = base > PJ0;
	uint32_t a = in ? PJ0 : base, b = in ? base : PJ0;
	return memcmp(sim_flash_data, was, a) == 0 && memcmp(&sim_flash_data[a + 2 * SECTOR], &was[a + 2 * SECTOR], b - a - 2 * SECTOR) == 0 &&
	       memcmp(&sim_flash_data[b + 2 * SECTOR], &was[b + 2 * SECTOR], FLASH_SIZE - b - 2 * SECTOR) == 0;
}

// Before the place is known nothing is read back, finished or written, whatever the journals hold
static void test_mount(void)
{
	setup();
	keep();
	CHECK(storage_init());
	sim_flash_cut_after(SECTOR + 70u);		// the target of the save is half erased
	CHECK(!save(0, 0x3000u, img_n, edit));
	sim_flash_power_on();
	CHECK(start(STORAGE_PLACE_P));
	sim_flash_cut_after(SECTOR + 70u);
	CHECK(!save(0, BANK_P, img_n, edit));
	sim_flash_power_on();
	keep();
	uint32_t u = sim_flash_units();
	CHECK(storage_mount() && storage_place() == STORAGE_PLACE_NONE && storage_ready());
	CHECK(!save(0, 0x5000u, img_n, edit) && !save(1, 0x5000u, img_n, edit) && !save(0, BANK_P, img_n, edit) &&
	      !save(1, BANK_Q, img_n, edit) && !save(1, CAL, img_n, edit) && !storage_write(0, NULL, 0));
	CHECK(storage_start(STORAGE_PLACE_NONE) && storage_place() == STORAGE_PLACE_NONE);
	CHECK(!save(1, 0x5000u, img_n, edit) && !save(1, BANK_P, img_n, edit));
	CHECK(same_but(0, 0) && sim_flash_units() == u);
	// The entry of the open-firmware images waits while a bank is used, byte for byte, and is finished there later
	CHECK(start(STORAGE_PLACE_Q) && !storage_pending());
	CHECK(save(2, BANK_Q, img_n, edit) && start(STORAGE_PLACE_Q) && save(0, BANK_Q + 0x4000u, img_n, edit));
	CHECK(memcmp(sim_flash_data, was, NATIVE) == 0 && memcmp(&sim_flash_data[0x3000], img_n, SECTOR) != 0);
	CHECK(storage_init() && storage_place() == STORAGE_PLACE_A && memcmp(&sim_flash_data[0x3000], img_n, SECTOR) == 0);
	CHECK(sim_flash_violations() == 0);
}

// Which writes each place takes
static void test_guard(void)
{
	static const struct { uint32_t addr, len; char ok[4]; } t[] = {	// ok: on A, P, Q
		// The codeplug's sectors in the open-firmware images: only while they are the ones in use
		{ 0, 8, "ynn" }, { 0x5000u, 64, "ynn" }, { 0xB000u - 8u, 8, "ynn" }, { 0xB000u - 8u, 16, "ynn" },
		{ 0xB000u, 8, "yyy" }, { 0xE000u - 8u, 8, "yyy" }, { 0xE000u - 8u, 16, "ynn" }, { 0xE000u, 8, "ynn" },
		{ 0xF000u - 8u, 8, "ynn" }, { 0xF000u, 8, "yyy" },
		{ OPENFW_FLASH - 8u, 8, "yyy" }, { OPENFW_FLASH - 8u, 16, "ynn" }, { OPENFW_FLASH, 8, "ynn" },
		{ OPENFW_FLASH + 0x1000u, 0x2000u, "ynn" }, { OPENFW_FLASH + 0x2000u, 8, "yyy" },
		{ OPENFW_FLASH + 0x7B000u - 8u, 8, "yyy" }, { OPENFW_FLASH + 0x7B000u - 8u, 16, "ynn" },
		{ OPENFW_FLASH + 0x7B000u, 8, "ynn" }, { OPENFW_FLASH + 0x8F000u - 8u, 8, "ynn" },
		{ OPENFW_FLASH + 0x8F000u - 8u, 16, "ynn" }, { OPENFW_FLASH + 0x8F000u, 8, "yyy" },
		{ CAL, 64, "yyy" },
		{ NATIVE - 8u, 8, "yyy" },
		{ J0, 8, "nnn" }, { J0 + 2u * SECTOR - 8u, 8, "nnn" },
		{ NATIVE - 8u, 16, "nnn" },
		{ NATIVE, 8, "nnn" }, { NATIVE + SECTOR, 8, "nnn" },	// the decision record
		{ PJ0, 8, "nnn" }, { PJ0 + SECTOR, 8, "nnn" },
		{ NATIVE + 0x8000u, 8, "nnn" }, { BANK_P - 8u, 8, "nnn" },
		{ BANK_P - 8u, 16, "nnn" },
		{ BANK_P, 8, "nnn" }, { BANK_Q - 8u, 8, "nnn" },	// a bank only through storage_codeplug_*
		{ BANK_Q - 8u, 16, "nnn" },
		{ BANK_Q, 8, "nnn" }, { BANK_Q + STORAGE_BANK_SIZE - 8u, 8, "nnn" },
		{ BANK_Q + STORAGE_BANK_SIZE - 8u, 16, "nnn" },
		{ NATIVE + STORAGE_NATIVE_PLAN, 8, "yyy" },
	};
	for (unsigned p = 0; p < 3; p++) {
		for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
			setup();
			keep();
			CHECK(start((storage_place_t)(STORAGE_PLACE_A + p)));
			uint32_t s = t[i].addr & ~(SECTOR - 1u);
			bool ok = storage_write(t[i].addr, edit, t[i].len);
			bool want = t[i].ok[p] == 'y';
			if (ok != want || (!ok && !same_but(0, 0))) {
				failures++;
				printf("FAIL place %u: write of %u at %05x\n", p, (unsigned)t[i].len, (unsigned)t[i].addr);
			}
			if (t[i].addr % SECTOR == 0) {
				CHECK(storage_sector_write(s, img_n) == want);
			}
			// A long write goes sector by sector and checks the whole range first
			CHECK(!storage_write(BANK_Q - SECTOR, NULL, 2 * SECTOR));
		}
	}
}

// Where each byte of a codeplug is while p is in use, written down apart from the code under test. 0: refused
static uint32_t at_place(storage_place_t p, uint32_t addr)
{
	uint32_t b = p == STORAGE_PLACE_P ? BANK_P : BANK_Q, f = addr - OPENFW_FLASH;
	if (p != STORAGE_PLACE_A) {
		if (addr < 0xB000u) {
			return b + addr;
		} else if (addr >= 0xE000u && addr < 0xF000u) {
			return b + 0xB000u + (addr - 0xE000u);
		} else if (f < 0x2000u) {
			return b + 0xC000u + f;
		} else if (f >= 0x7B000u && f < 0x8F000u) {
			return b + 0xE000u + (f - 0x7B000u);
		}
	}
	return addr;
}

// The edges of the runs of sectors a bank holds, in the open-firmware images
static const uint32_t edges[] = { 0, 0xB000u, 0xE000u, 0xF000u, OPENFW_FLASH, OPENFW_FLASH + 0x2000u,
				  OPENFW_FLASH + 0x7B000u, OPENFW_FLASH + 0x8F000u };
#define EDGES	(sizeof(edges) / sizeof(edges[0]))

// Reads by the address in the open-firmware images, across every edge, with other content in each place
static void test_read(void)
{
	static uint8_t got[0xA0000], want[0xA0000];

	for (unsigned k = 0; k < 4; k++) {
		storage_place_t p = k == 3 ? STORAGE_PLACE_NONE : (storage_place_t)(STORAGE_PLACE_A + k);
		setup();
		CHECK(storage_mount() && storage_start(p));
		for (unsigned i = 0; i < EDGES; i++) {
			static const uint32_t sizes[] = { 1, 2, 48, 4096, 0x5001u, 0x98000u };
			for (unsigned s = 0; s < 6; s++) {
				for (unsigned back = 0; back < 4; back++) {
					uint32_t before = back == 0 ? 0 : back == 1 ? 1 : back == 2 ? sizes[s] / 2u : sizes[s];
					uint32_t a = edges[i] - before, n = sizes[s];
					if (before > edges[i] || a + n > FLASH_SIZE) {
						continue;
					}
					bool touches = false;
					for (uint32_t x = 0; x < n; x++) {
						uint32_t t = at_place(k == 3 ? STORAGE_PLACE_P : p, a + x);
						want[x] = sim_flash_data[t];
						touches = touches || t != a + x;
					}
					memset(got, 0xA5, n);
					bool ok = storage_codeplug_read(a, got, n);
					if (ok != (k != 3 || !touches) || (ok && memcmp(got, want, n) != 0)) {
						failures++;
						printf("FAIL read of %u at %05x, place %u\n", (unsigned)n, (unsigned)a, (unsigned)p);
					}
				}
			}
		}
		CHECK(storage_codeplug_closed(0xAFF8u, 16) == (k != 0) && !storage_codeplug_closed(0xB000u, 0x3000u));
		CHECK(storage_codeplug_closed(0xB000u, 0x3001u) == (k != 0) && !storage_codeplug_closed(CAL, 0x200u));
		CHECK(storage_codeplug_closed(0, FLASH_SIZE) == (k != 0));
		CHECK(storage_codeplug_closed(OPENFW_FLASH + 0x8EFFFu, 1) == (k != 0));
		// Past the end, and round the address space
		CHECK(!storage_codeplug_read(FLASH_SIZE - 8u, got, 16) && !storage_codeplug_read(0xFFFFFFF0u, got, 32));
	}
	// A failed read anywhere fails the whole. What a bank replaces isn't read
	setup();
	CHECK(start(STORAGE_PLACE_Q));
	sim_flash_bad_read(BANK_Q + 0xB000u, 1);
	CHECK(!storage_codeplug_read(0xD000u, got, 0x1001u) && !storage_codeplug_read(0xD000u, got, 0x3000u));
	CHECK(storage_codeplug_read(0xD000u, got, 0x1000u));
	sim_flash_bad_read(0xE000u, 0x1000u);
	CHECK(storage_codeplug_read(0xD000u, got, 0x3000u));
	sim_flash_bad_read(0xF000u, 1);
	CHECK(!storage_codeplug_read(0xD000u, got, 0x3000u));
	sim_flash_bad_read(0, 0);
}

// Writes by the address in the open-firmware images: the bytes in the place in use change and no others
static void test_write(void)
{
	for (unsigned k = 0; k < 3; k++) {
		storage_place_t p = (storage_place_t)(STORAGE_PLACE_A + k);
		for (unsigned i = 0; i < EDGES; i++) {
			for (unsigned c = 0; c < 9; c++) {
				static const struct { uint32_t before, len; } w[] = {
					{ 0, 8 }, { 8, 8 }, { 8, 16 }, { 0, 0x1100u }, { 0x1100u, 0x1100u }, { 0x1000u, 0x2000u },
				};
				bool whole = c >= 6;
				uint32_t before = whole ? (c - 6u) * SECTOR : w[c].before, n = whole ? SECTOR : w[c].len;
				uint32_t a = edges[i] - before;
				if (before > edges[i] || (whole && c == 8 && i == 0)) {
					continue;
				}
				uint32_t t = at_place(p, a);
				bool want = t - a == at_place(p, a + n - 1u) - (a + n - 1u);
				setup();
				keep();
				CHECK(start(p));
				bool ok = whole ? storage_codeplug_sector_write(a, img_n) : storage_codeplug_write(a, edit, n);
				uint32_t lo = ok ? t : 0, ln = ok ? n : 0;
				// The journal in use is the only other thing that changes
				memcpy(&was[p > STORAGE_PLACE_A ? PJ0 : J0], &sim_flash_data[p > STORAGE_PLACE_A ? PJ0 : J0], 2 * SECTOR);
				bool good = ok == want && same_but(lo, ln) && (!ok || memcmp(&sim_flash_data[t], whole ? img_n : edit, n) == 0);
				if (!good) {
					failures++;
					printf("FAIL write of %u at %05x, place %u: %d\n", (unsigned)n, (unsigned)a, (unsigned)p, ok);
				}
			}
		}
	}
	// Not a codeplug's: refused through these too, a bank's own address included
	static const uint32_t no[] = { J0, NATIVE, PJ0, BANK_P, BANK_P + 0x3000u, BANK_Q, BANK_Q + 0x3000u };
	setup();
	CHECK(start(STORAGE_PLACE_P));
	keep();
	for (unsigned i = 0; i < sizeof(no) / sizeof(no[0]); i++) {
		CHECK(!storage_codeplug_write(no[i], edit, 8) && !storage_codeplug_sector_write(no[i], img_n));
	}
	CHECK(same_but(0, 0) && storage_codeplug_write(0x3000u, NULL, 0));
	CHECK(storage_mount());
	CHECK(!storage_codeplug_write(0x3000u, edit, 8) && !storage_codeplug_sector_write(0x3000u, img_n) && same_but(0, 0));
}

// A cut at every step of a save in a bank, or in the calibration window while on a bank: the next start on that bank
// gives the old or the new content, and nothing else on the flash has changed
static void test_cuts(void)
{
	static const uint32_t at[] = { 0x3000u, SECTOR };	// in the bank
	uint8_t w[2 * SECTOR];
	unsigned n = 0, bad = 0;

	for (unsigned c = 0; c < 2 * SAVES * 2 + SAVES; c++) {
		storage_place_t p = c % 2 != 0 ? STORAGE_PLACE_Q : STORAGE_PLACE_P;
		unsigned kind = c / 2 % SAVES;
		uint32_t base = c >= 4 * SAVES ? CAL : bank_of(p) + at[c / (2 * SAVES)];
		bool done = false;
		if (base == CAL && kind == 2) {
			continue;		// its next sector is the settings
		}
		for (uint32_t i = 0; !done && i < 200; i++) {
			setup();
			keep();
			wanted(kind, base, w);
			CHECK(start(p));
			sim_flash_fault(SIM_CUT, i);
			done = save(kind, base, img_n, edit);
			sim_flash_power_on();
			sim_flash_fault(SIM_NO_FAULT, 0);
			bool good = start(p) && !storage_pending() && (holds(base, w) || (!done && !changed(base))) && rest_same(base);
			good = good && save(kind, base, img_n, edit) && start(p) && holds(base, w) && rest_same(base);
			n++;
			if (!good && bad++ < 5) {
				printf("FAIL case %u cut at %u\n", c, (unsigned)i);
			}
		}
	}
	printf("bank cuts: %u runs, %u wrong\n", n, bad);
	failures += bad != 0;
	CHECK(n > 100 && sim_flash_violations() == 0);
}

// An entry for the other bank, left by a cut at each step of a save there: it is retired and never replayed. The
// retiring is cut too, with cells that read either way later, and nothing depends on what they read: neither bank
// changes at any start, and edits in the bank in use work. Before the other bank is written again both journal sectors
// are erased, and then nothing of the entry is left. An entry for the calibration window is finished on either bank
static void test_other_bank(void)
{
	uint8_t w[2 * SECTOR], cal[2 * SECTOR];
	unsigned n = 0, bad = 0, seed = 0;

	for (unsigned kind = 0; kind < SAVES; kind++) {
		bool fired = true;
		for (uint32_t i = 0; fired && i < 200; i++) {
			bool again = true;
			for (uint32_t j = 0; fired && again && j < 40; j++) {
				for (unsigned d = 0; d < SIM_DRAWS * SIM_DRAWS; d++) {
					setup();
					sim_flash_sure();
					sim_flash_draw(d % SIM_DRAWS, ++seed);
					CHECK(start(STORAGE_PLACE_P));
					sim_flash_fault(SIM_WEAK, i);
					(void)save(kind, BANK_P + 0x3000u, img_n, edit);
					fired = sim_flash_faulted();
					sim_flash_power_on();
					keep();
					in_p = 0;
					sim_flash_fault(SIM_WEAK, j);
					(void)start(STORAGE_PLACE_Q);
					again = sim_flash_faulted();
					sim_flash_fault(SIM_NO_FAULT, 0);
					sim_flash_power_on();
					bool good = rest_same(BANK_P + 0x3000u);
					for (unsigned k = 0; k < SIM_DRAWS; k++) {
						sim_flash_draw(k, seed + k);
						sim_flash_power_on();
						good = good && start(STORAGE_PLACE_Q) && !storage_pending();
						good = good && rest_same(BANK_P + 0x3000u);
					}
					// Edits on Q
					sim_flash_draw(d / SIM_DRAWS, seed);
					sim_flash_power_on();
					keep();
					wanted(kind, BANK_Q + 0x6000u, w);
					good = good && start(STORAGE_PLACE_Q) && save(kind, BANK_Q + 0x6000u, img_n, edit);
					good = good && holds(BANK_Q + 0x6000u, w) && rest_same(BANK_Q + 0x6000u);
					good = good && start(STORAGE_PLACE_Q) && holds(BANK_Q + 0x6000u, w);
					good = good && rest_same(BANK_Q + 0x6000u);
					// The start of a sync to P
					good = good && sim_flash.erase(PJ0) && sim_flash.erase(PJ0 + SECTOR);
					good = good && start(STORAGE_PLACE_P) && !storage_pending() && in_p == 0;
					n++;
					if (!good && bad++ < 5) {
						printf("FAIL kind %u: cut at %u, then %u, draws %u\n", kind, (unsigned)i, (unsigned)j, d);
					}
				}
			}
		}
	}
	printf("other bank's entry: %u runs, %u wrong\n", n, bad);
	failures += bad != 0;
	CHECK(n > 300 && sim_flash_violations() == 0);

	// Calibration, saved on P and cut while its sector is erased
	setup();
	keep();
	wanted(1, CAL, cal);
	CHECK(start(STORAGE_PLACE_P));
	for (uint32_t i = 0; i < 40 && memcmp(&sim_flash_data[CAL], &was[CAL], SECTOR) == 0; i++) {
		setup();
		CHECK(start(STORAGE_PLACE_P));
		sim_flash_fault(SIM_CUT, i);
		(void)save(1, CAL, img_n, edit);
		sim_flash_power_on();
		sim_flash_fault(SIM_NO_FAULT, 0);
	}
	CHECK(!holds(CAL, cal));
	CHECK(start(STORAGE_PLACE_Q) && holds(CAL, cal) && rest_same(CAL));
}

// A start on a bank, up to the housekeeping task. fail_read: which read of its replay fails (from 1; 0: none)
static bool boot_bank(storage_place_t p, uint32_t fail_read)
{
	bool ok = storage_mount();
	reads = 0;
	bad_read = fail_read;
	ok = storage_start(p) && ok;
	bad_read = 0;
	storage_job_poll();
	return ok;
}

// After a fault is gone: the edit at base is whole, old or new, the next edit works and the next start keeps it
static bool whole_again(storage_place_t p, unsigned kind, uint32_t base, const uint8_t w[2 * SECTOR])
{
	static uint8_t w2[2 * SECTOR];
	uint32_t next = bank_of(p) + 0x7000u;
	bool good = boot_bank(p, 0) && !storage_pending() && (holds(base, w) || !changed(base)) && rest_same(base);
	keep();
	wanted(2, next, w2);
	good = good && save(2, next, img_n, edit) && boot_bank(p, 0) && holds(next, w2) && rest_same(next);
	return good && save(kind, base, img_n, edit) && boot_bank(p, 0) && holds(base, w);
}

// The other way than on the open-firmware images (test_a_gives_up): a sector of a bank that can't be read is never a
// failed start. The entry stays, edits are refused, and once the sector reads again the edit is finished
static void test_target_unreadable(void)
{
	static const uint32_t gone[] = { BANK_P, BANK_P + SECTOR, PJ0, PJ0 + SECTOR };
	uint8_t w[2 * SECTOR];
	storage_stats_t st;

	storage_get_stats(&st);
	uint32_t dropped = st.dropped;
	for (unsigned c = 0; c < 8; c++) {
		uint32_t bad = gone[c / 2];
		bool whole = c % 2 != 0;
		if (whole && bad == BANK_P + SECTOR) {
			continue;			// not a sector of that save
		}
		setup();
		keep();
		wanted(whole ? 0 : 2, BANK_P, w);
		CHECK(boot_bank(STORAGE_PLACE_P, 0));
		sim_flash_draw(SIM_READ_OLD, 1);
		if (whole) {
			sim_flash_cut_after(SECTOR + 26u);
		} else {
			weak_at = PJ0 + 24u + 64u + (bad == BANK_P ? 0 : 4u);
		}
		CHECK(!save(whole ? 0 : 2, BANK_P, img_n, edit));
		weak_at = 0;
		sim_flash_fault(SIM_NO_FAULT, 0);
		sim_flash_power_on();
		if (!whole && bad == BANK_P) {
			// The mark is needed too: without it the entry hasn't touched its sectors and is dropped
			CHECK(sim_flash.write(PJ0 + 16u, "", 1));
		}
		sim_flash_bad_read(bad, SECTOR);
		static uint8_t held[FLASH_SIZE];
		memcpy(held, sim_flash_data, FLASH_SIZE);
		for (unsigned i = 0; i < 5; i++) {
			CHECK(boot_bank(STORAGE_PLACE_P, 0) && storage_pending());
			memcpy(held, sim_flash_data, PJ0 + SECTOR);	// a start may bind the copy
			CHECK(!save(0, BANK_P + 4u * SECTOR, img_n, edit) && !save(1, CAL, img_n, edit) && storage_pending());
			// Nothing erased or counted for it. J1 may be made again, for a copy that wasn't bound yet
			CHECK(memcmp(held, sim_flash_data, PJ0 + SECTOR) == 0 &&
			      memcmp(&held[BANK_P], &sim_flash_data[BANK_P], FLASH_SIZE - BANK_P) == 0);
			CHECK(sim_flash_data[PJ0 + 21u] == 0xFF);
		}
		storage_get_stats(&st);
		CHECK(st.dropped == dropped);
		sim_flash_bad_read(0, 0);
		// Gone within the same session: this save finishes the entry
		if (c % 4 < 2) {
			CHECK(save(1, BANK_P + 0x9000u, img_n, edit) && !storage_pending() && holds(BANK_P, w));
			keep();
		}
		CHECK(whole_again(STORAGE_PLACE_P, whole ? 0 : 2, BANK_P, w) && holds(BANK_P, w));
	}

	// The save was whole but for the retirement, and J1 holds something else by now: the sector itself is the only copy
	setup();
	CHECK(boot_bank(STORAGE_PLACE_P, 0));
	wanted(0, BANK_P, w);
	sim_flash_draw(SIM_READ_OLD, 1);
	weak_at = PJ0 + 4u;
	(void)save(0, BANK_P, img_n, edit);
	weak_at = 0;
	sim_flash_fault(SIM_NO_FAULT, 0);
	sim_flash_power_on();
	sim_flash_sure();
	sim_flash_data[PJ0 + SECTOR + 7u] ^= 1u;
	sim_flash_bad_read(BANK_P, SECTOR);
	for (unsigned i = 0; i < 4; i++) {
		CHECK(boot_bank(STORAGE_PLACE_P, 0) && !save(1, BANK_P + 0x5000u, img_n, edit) && storage_pending());
		CHECK(sim_flash_data[PJ0 + 21u] == 0xFF);
	}
	sim_flash_bad_read(0, 0);
	CHECK(boot_bank(STORAGE_PLACE_P, 0) && !storage_pending() && memcmp(&sim_flash_data[BANK_P], w, SECTOR) == 0);
	CHECK(save(1, BANK_P + 0x5000u, img_n, edit) && boot_bank(STORAGE_PLACE_P, 0));

	// A sector that can't be written still counts, also with failed reads at the starts between
	setup();
	keep();
	CHECK(boot_bank(STORAGE_PLACE_Q, 0));
	sim_flash_cut_after(2u * SECTOR);		// the target is half programmed
	CHECK(!save(0, BANK_Q, img_n, edit));
	sim_flash_power_on();
	sim_flash_bad_range(BANK_Q, SECTOR);
	for (unsigned i = 0; i < 3; i++) {
		CHECK(boot_bank(STORAGE_PLACE_Q, 0));
		if (i == 2) {			// the third failed start: still not given up for a failed read
			sim_flash_bad_read(BANK_Q, SECTOR);
			CHECK(!save(1, BANK_Q + 0x5000u, img_n, edit) && storage_pending());
			sim_flash_bad_read(0, 0);
		}
		CHECK(!save(1, BANK_Q + 0x5000u, img_n, edit) == (i < 2));
		if (i < 2) {
			sim_flash_bad_read(BANK_Q, SECTOR);
			CHECK(boot_bank(STORAGE_PLACE_Q, 0) && !save(1, BANK_Q + 0x5000u, img_n, edit));
			sim_flash_bad_read(0, 0);
		}
	}
	storage_get_stats(&st);
	CHECK(st.dropped == dropped + 1u && !storage_pending());
	sim_flash_bad_range(0, 0);
	CHECK(sim_flash_violations() == 0);
}

// A cut at each step of an edit in a bank, then one failed read at three starts, each read of the replay in turn, and an
// edit after them. It is refused while the entry is pending, and the first edit is whole at the first good start
static void test_read_errors(void)
{
	uint8_t w[2 * SECTOR];
	unsigned n = 0, bad = 0;

	for (unsigned kind = 0; kind < SAVES; kind++) {
		bool done = false;
		for (uint32_t i = 0; !done && i < 200; i++) {
			bool more = true;
			for (uint32_t k = 1; more; k += k < 6 ? 1 : 5) {
				storage_place_t p = k % 2 != 0 ? STORAGE_PLACE_P : STORAGE_PLACE_Q;
				uint32_t base = bank_of(p) + 0x3000u;
				setup();
				sim_flash_sure();
				keep();
				wanted(kind, base, w);
				CHECK(boot_bank(p, 0));
				sim_flash_draw(k % SIM_DRAWS, i + k);
				sim_flash_fault(SIM_WEAK, i);
				done = save(kind, base, img_n, edit);
				sim_flash_fault(SIM_NO_FAULT, 0);
				sim_flash_power_on();
				bool good = true;
				for (unsigned b = 0; b < 3; b++) {
					good = boot_bank(p, k) && good;
					more = b == 0 ? reads >= k : more;
				}
				good = good && sim_flash_data[PJ0 + 21u] != 0;	// none of them counted
				if (storage_pending()) {
					reads = 0;
					bad_read = k;
					good = !save(1, bank_of(p) + 0x9000u, img_n, edit) && good;
					bad_read = 0;
				}
				if (late != 0) {	// nothing written or erased after the failed read
					late = 0;
					good = false;
				}
				good = good && whole_again(p, kind, base, w);
				n++;
				if (!good && bad++ < 5) {
					printf("FAIL kind %u: cut at %u, read %u fails\n", kind, (unsigned)i, (unsigned)k);
				}
			}
		}
	}
	printf("failed reads: %u runs, %u wrong\n", n, bad);
	failures += bad != 0;
	CHECK(n > 300 && sim_flash_violations() == 0);
}

// A foreign region is claimed as today; the banks' journal isn't part of it
// Every read of every edit of a bank fails once, for new data and for the data it holds already: the edit answers
// false and writes and erases nothing after that read. Then the same edit works, the next one and the next start
static void test_edit_read_errors(void)
{
	uint8_t w[2 * SECTOR];
	unsigned n = 0, bad = 0;

	for (unsigned c = 0; c < 2u * ALL_SAVES; c++) {
		unsigned kind = c / 2u;
		bool held = c % 2u != 0, hit = true;
		for (uint32_t k = 1; hit; k++) {
			storage_place_t p = k % 2 != 0 ? STORAGE_PLACE_P : STORAGE_PLACE_Q;
			uint32_t base = bank_of(p) + 0x3000u;
			setup();
			keep();
			wanted(kind, base, w);
			CHECK(boot_bank(p, 0) && (!held || save(kind, base, img_n, edit)));
			reads = changes = late = 0;
			bad_read = k;
			bool saved = save(kind, base, img_n, edit);
			hit = reads >= k;
			bad_read = 0;
			// Read 1 is of the bank: only J0 may be erased before it, as no save went through it yet
			bool good = saved == !hit && late == 0 && (held ? changes == 0 : k > 1 || changes <= 1);
			// One over more than two sectors' worth is refused once when finishing its first sector was left
			// to it (journal_ready)
			good = good && (save(kind, base, img_n, edit) || (kind > 2 && save(kind, base, img_n, edit)));
			good = good && holds(base, w) && rest_same(base) && boot_bank(p, 0) && holds(base, w);
			keep();
			wanted(kind, base, w);
			good = good && whole_again(p, kind, base, w);
			n++;
			if (!good && bad++ < 5) {
				printf("FAIL kind %u, %s data: read %u fails\n", kind, held ? "the same" : "new", (unsigned)k);
			}
		}
	}
	printf("failed reads in edits: %u runs, %u wrong\n", n, bad);
	failures += bad != 0;
	CHECK(n > 500 && sim_flash_violations() == 0);
}

// The mount and a claim look at the settings ring and the journal of the open-firmware images, on a bank too. A read
// that fails there can make the region look foreign for this start; the bank, its journal and the images stay, and the
// next start or claim works
static void test_mount_read_errors(void)
{
	unsigned n = 0, bad = 0;
	bool hit = true;

	for (uint32_t k = 1; hit; k += k < 80 ? 1 : 7) {
		setup();
		keep();
		reads = 0;
		bad_read = k;
		bool mounted = storage_mount();
		hit = reads >= k;
		bad_read = 0;
		bool good = storage_start(STORAGE_PLACE_P) && !storage_pending();
		storage_job_poll();
		good = good && save(1, BANK_P + 0x3000u, img_n, edit) == mounted;
		memcpy(&was[map.settings_addr], &sim_flash_data[map.settings_addr], map.settings_size);
		good = good && (mounted || same_but(0, 0));
		good = good && boot_bank(STORAGE_PLACE_P, 0) && save(1, BANK_P + 0x3000u, img_n, edit);
		good = good && rest_same(BANK_P + 0x3000u);
		n++;
		if (!good && bad++ < 5) {
			printf("FAIL mount: read %u fails\n", (unsigned)k);
		}
	}
	hit = true;
	for (uint32_t k = 1; hit; k += k < 5 ? 1 : 7) {
		setup();
		memset(&sim_flash_data[map.settings_addr], 0x33, SECTOR);
		sim_flash_sure();
		keep();
		CHECK(!storage_mount() && storage_start(STORAGE_PLACE_P) && storage_claim_request());
		reads = late = 0;
		bad_read = k;
		bool claimed = storage_claim();
		hit = reads >= k;
		bad_read = 0;
		// The blank check of the four sectors reads 128 bytes at a time; the ring's mark after it may fail
		bool good = claimed ? (!hit || k > 4u * SECTOR / 128u) && storage_ready() : late == 0 && storage_region() == STORAGE_REGION_FOREIGN;
		good = good && (claimed || (storage_claim_request() && storage_claim()));
		late = 0;
		memcpy(&was[map.settings_addr], &sim_flash_data[map.settings_addr], map.settings_size);
		good = good && rest_same(J0) && boot_bank(STORAGE_PLACE_P, 0) && save(1, BANK_P + 0x3000u, img_n, edit);
		n++;
		if (!good && bad++ < 5) {
			printf("FAIL claim: read %u fails\n", (unsigned)k);
		}
	}
	printf("failed reads at mount and in a claim: %u runs, %u wrong\n", n, bad);
	failures += bad != 0;
	late = 0;
	CHECK(n > 50 && sim_flash_violations() == 0);
}

static void test_claim(void)
{
	setup();
	CHECK(start(STORAGE_PLACE_P));
	uint32_t whole = SECTOR + 70u;
	sim_flash_cut_after(whole);
	CHECK(!save(0, BANK_P, img_n, edit));
	sim_flash_power_on();
	memset(&sim_flash_data[0x11000u], 0x33, 0x2000u);
	memset(&sim_flash_data[J0], 0x33, 0x2000u);
	keep();
	CHECK(!storage_mount() && storage_region() == STORAGE_REGION_FOREIGN && same_but(0, 0));
	// The bank's own save is finished: the journal isn't in that region
	CHECK(storage_start(STORAGE_PLACE_P) && !storage_ready());
	CHECK(memcmp(&sim_flash_data[BANK_P], img_n, SECTOR) == 0 && memcmp(sim_flash_data, was, NATIVE) == 0);
	CHECK(!save(1, BANK_P, img_n, edit));
	keep();
	CHECK(storage_claim_request() && storage_claim() && storage_ready());
	CHECK(memcmp(&sim_flash_data[NATIVE], &was[NATIVE], FLASH_SIZE - NATIVE) == 0);
	CHECK(save(1, BANK_P, img_n, edit) && save(2, BANK_P, img_n, edit) && start(STORAGE_PLACE_P));
	// The claim erased the other journal, not this one: its J0 is made sure before J1 is erased
	memset(&sim_flash_data[0x11000u], 0x33, 0x2000u);
	memset(&sim_flash_data[J0], 0x33, 0x2000u);
	CHECK(!storage_mount() && storage_start(STORAGE_PLACE_P) && storage_claim_request() && storage_claim());
	first = 0;
	CHECK(save(0, BANK_P + 0x5000u, img_n, edit) && first - PJ0 < SECTOR);
	// Claimed before the place is known: still no journal
	memset(&sim_flash_data[0x11000u], 0x33, 0x2000u);
	CHECK(!storage_mount() || storage_region() == STORAGE_REGION_OURS);
	memset(&sim_flash_data[J0], 0x33, 0x2000u);
	CHECK(!storage_mount() && storage_claim_request() && storage_claim() && storage_ready());
	CHECK(!save(1, 0x5000u, img_n, edit) && storage_start(STORAGE_PLACE_A) && save(1, 0x5000u, img_n, edit));
	CHECK(sim_flash_violations() == 0);
}

// A radio without room for the banks, or on flash that replaces sectors: no banks, all else as it was
static bool replace(uint32_t addr, const void *data)
{
	return sim_flash.erase(addr) && sim_flash.write(addr, data, SECTOR);
}

static void test_no_banks(void)
{
	static const hal_flash_map_t small = MAP(STORAGE_NATIVE_PLAN - SECTOR), none = MAP(0);
	static hal_flash_map_t over;		// the area runs into another one
	over = map;
	over.openfw_end = NATIVE + SECTOR;
	static hal_flash_map_t shorter;		// a flash image that ends before the codeplug's last sector
	shorter = map;
	shorter.openfw_end = OPENFW_FLASH + 0x8F000u - SECTOR;
	static const hal_flash_map_t *const m[] = { &small, &none, &over, &shorter, &map };

	fill(img_n, 201, SECTOR);
	for (unsigned i = 0; i < 5; i++) {
		create(m[i]);
		flash.replace = i == 4 ? replace : NULL;
		CHECK(storage_mount() && !storage_banks());
		CHECK(!storage_start(STORAGE_PLACE_P) && storage_place() == STORAGE_PLACE_NONE);
		CHECK(!storage_start(STORAGE_PLACE_Q) && !save(0, 0x3000u, img_n, edit));
		CHECK(storage_start(STORAGE_PLACE_A) && save(0, 0x3000u, img_n, edit) && save(0, BANK_P, img_n, edit) &&
		      save(1, NATIVE, img_n, edit));
		CHECK(!storage_codeplug_closed(0, FLASH_SIZE) && storage_codeplug_write(0xE000u - 8u, edit, 16));
	}
	create(&map_exact);
	CHECK(storage_mount() && storage_banks() && start(STORAGE_PLACE_Q));
	create(NULL);
	CHECK(!storage_mount() && !storage_banks() && !storage_start(STORAGE_PLACE_A) && !save(0, 0x3000u, img_n, edit));
}
#endif

int main(void)
{
	test_as_today();
	test_a_gives_up();
#if CONFIG_CODEPLUG_BANKS
	test_mount();
	test_guard();
	test_read();
	test_write();
	test_cuts();
	test_other_bank();
	test_target_unreadable();
	test_read_errors();
	test_edit_read_errors();
	test_mount_read_errors();
	test_claim();
	test_no_banks();
#endif
	sim_flash_free();
	printf("# %s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
	return failures ? 1 : 0;
}
