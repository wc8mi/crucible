// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 RadioFoundry Theme Pack contributors
// Copyright (c) 2026 David Behnke
// The sector journal (storage.h, docs/spec/settings-store.md 4). Two erase units at map->journal_addr, or for the two
// banks (CONFIG_CODEPLUG_BANKS) at a place of their own. One start uses one of the two journals:
//   J0  header: magic, target address, CRC-32 of the copy, header CRC, then a "done" byte (0xFF = pending)
//   J1  the new content of the target sector
// A rewrite: J1 erased and programmed, J0 erased and the header programmed, the target erased and programmed, then
// the entry retired. A cut before the header is complete leaves the target as it was; a cut after it is finished at
// the next boot from J1.
// A write of up to P_MAX bytes (storage_write: a codeplug record, which may cross a sector end) is one transaction
// over the one or two sectors it touches, so a cut never leaves a record half old, half new:
//   J0  patch header: magic "OJN2", address, length, CRC-32 of bytes 0-11 and the data; marks (staged and done per
//       sector, then all done, which only older firmware programs; 0xFF = not yet); the data at P_DATA; after it a
//       CRC-32 per sector that binds J1 to this entry and that sector
//   J1  the new content of the sector being rewritten
// J0 programmed is the commit point. Then for each sector: J1 = the sector merged with the data, its CRC, "staged",
// the sector erased and programmed from J1, "done". Replay: with nothing staged no sector was touched, so the entry is
// dropped; else the sectors not done are finished, a staged one from J1 only when the CRC matches.
// The cells of a write or erase that was cut may read differently at each start until they are written again or erased.
// So a replay programs the header and the marks again as it read them before it touches a sector, programs a target
// that reads right again before it is marked done, and the first save after a start programs the retirement again.
// A finished entry is retired: everything after the magic that makes it valid is programmed to 0, so an erase of J0 cut
// half way can't bring it back when J1 already holds something else.
// An entry that can't be finished is held: J0 and J1 stay as they are and every save is refused, because the next one
// would erase the only good copy. Each start and each save tries to finish it. J_TRIES failed starts, counted in J0,
// let the next save release it (journal_release). In the banks' journal a sector that can't be read isn't a failed start:
// the entry stays until the sector reads again or a sync erases the journal.
#include <stddef.h>
#include <string.h>
#include "config.h"
#include "storage/storage.h"

#define J_MAGIC		0x4C4E4A4Fu	// "OJNL"
#define J_HDR_LEN	16u		// magic, target, data CRC, header CRC
#define J_DONE		J_HDR_LEN	// the done byte's offset
#define P_MAGIC		0x324E4A4Fu	// "OJN2"
#define P_MARK		16u		// staged, done for the first sector, the same for the second, then all done
#define P_ALL		(P_MARK + 4u)
#define P_DATA		24u
#define P_BIND		8u		// a CRC-32 per sector, after the data (firmware before it: left 0xFF)
#define P_BIND_MASK	0x7FFFFFFFu	// of a binding, so that none looks like an entry without one
#define P_MAX		(STORAGE_SECTOR - P_DATA - P_BIND)
#define J_UNREADABLE	1u		// entry_len: J0 can't be read
#define J_COUNT		21u		// starts whose replay failed, a byte each, programmed to 0
#define J_TRIES		3u
#define J_RETIRE	4u		// what journal_retire clears: from the address to the first mark or done byte
#define J_RETIRE_LEN	(J_DONE + 1u - J_RETIRE)
#define CHUNK		128u		// on the stack of the deepest call chains

static bool ready;			// usable flash (the region may still be foreign)
static storage_region_t region;
static bool claim_pending;
static uint8_t buffer[STORAGE_SECTOR] RFOUNDRY_COLD_RAM;	// task-side only (storage_buffer_acquire)
static bool buffer_taken;
static storage_stats_t stats;
static bool sure;			// J0's retirement was written since start-up, not only read
static bool started;			// start-up is over: the housekeeping task runs
static bool own_buffer;			// a small edit holds the shared buffer, for merged()
// J0's first bytes, of the entry being written or finished: magic, target address, length (a patch) or CRC-32 of J1,
// header CRC, then marks. As words, because each radio and host is little-endian like the flash format. Under the
// storage lock; static to stay off the stack
static uint32_t head[P_DATA / 4u];
static uint32_t sector, source;		// the target sector being finished (finish) and where its content is, with head
#define HEAD_BYTE(i)	(((const uint8_t *)head)[i])
// One settings slot for scan_region and the mark it may write, and the step buffer of a replay (the shared buffer may
// hold the caller's data then). Under the storage lock; static to stay off the start-up task's stack
static uint8_t region_slot[STORAGE_SLOT_SIZE];

uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len)
{
	const uint8_t *p = buf;

	crc = ~crc;
	while (len-- > 0) {
		crc ^= *p++;
		for (int k = 0; k < 8; k++) {
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
		}
	}
	return ~crc;
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

const hal_flash_map_t *storage_map(void)
{
	return board.flash != NULL ? board.flash->map : NULL;
}

// The addresses of J0 and J1
#if CONFIG_CODEPLUG_BANKS
static storage_place_t place;		// of the codeplug in use: which journal is, and which bank may be written
static bool banks;			// storage_banks, looked up when the flash is mounted

static uint32_t j0_addr(void)
{
	const hal_flash_map_t *m = storage_map();
	return place > STORAGE_PLACE_A ? m->native_addr + STORAGE_JOURNAL_AT : m->journal_addr;
}

// Whether a journal is in use: without one nothing may be written through it, nor its state asked
static bool journal_known(void)
{
	return place != STORAGE_PLACE_NONE;
}
#else
static uint32_t j0_addr(void)
{
	return storage_map()->journal_addr;
}
#define journal_known()	true
#endif

static uint32_t j1_addr(void)
{
	return j0_addr() + STORAGE_SECTOR;
}

static bool overlaps(uint32_t a, uint32_t alen, uint32_t b, uint32_t blen)
{
	return alen != 0 && blen != 0 && a < b + blen && b < a + alen;
}

// Whether len bytes at addr are in the flash and clear of the journal
static bool range_ok(const hal_flash_map_t *m, uint32_t addr, uint32_t len)
{
	return addr + len > addr && addr + len <= board.flash->size &&
	       !overlaps(addr, len, m->journal_addr, 2u * STORAGE_SECTOR);
}

static bool inside(uint32_t addr, uint32_t len, uint32_t base, uint32_t size)
{
	return size != 0 && addr >= base && len <= size && addr - base <= size - len;
}

#if CONFIG_CODEPLUG_BANKS
#define OPENFW_CODEPLUG_END	0x8F000u	// what follows a codeplug's last sector, from openfw_flash
// What a bank holds, one after the other: the sectors of the open-firmware images that a codeplug uses
static const struct {
	uint32_t at, size;
	bool flash;			// at counts from openfw_flash, else from openfw_eeprom
} part[] = {
	{ 0x00000u, 0x0B000u, false },
	{ 0x0E000u, 0x01000u, false },
	{ 0x00000u, 0x02000u, true },
	{ 0x7B000u, OPENFW_CODEPLUG_END - 0x7B000u, true },
};
_Static_assert(0x0B000u + 0x01000u + 0x02000u + OPENFW_CODEPLUG_END - 0x7B000u == STORAGE_BANK_SIZE, "a bank's sectors");

static uint32_t bank_addr(void)
{
	return storage_map()->native_addr + (place == STORAGE_PLACE_Q ? STORAGE_BANK_Q_AT : STORAGE_BANK_P_AT);
}

// Where the byte at *addr of the open-firmware images is, for a place other than those, into *addr, and *n cut to what
// follows it there. False for a codeplug's byte while the place isn't known
static bool locate(uint32_t *addr, uint32_t *n)
{
	const hal_flash_map_t *m = storage_map();
	uint32_t to = 0;

	for (unsigned i = 0; i < sizeof(part) / sizeof(part[0]); i++) {
		uint32_t from = (part[i].flash ? m->openfw_flash : m->openfw_eeprom) + part[i].at;
		uint32_t off = *addr - from;
		if (off < part[i].size) {
			*n = *n < part[i].size - off ? *n : part[i].size - off;
			*addr = bank_addr() + to + off;
			return place != STORAGE_PLACE_NONE;
		}
		if (from > *addr && *n > from - *addr) {
			*n = from - *addr;
		}
		to += part[i].size;
	}
	return true;
}

bool storage_codeplug_closed(uint32_t addr, uint32_t len)
{
	const hal_flash_map_t *m = storage_map();

	for (unsigned i = 0; banks && place != STORAGE_PLACE_A && i < sizeof(part) / sizeof(part[0]); i++) {
		if (overlaps(addr, len, (part[i].flash ? m->openfw_flash : m->openfw_eeprom) + part[i].at, part[i].size)) {
			return true;
		}
	}
	return false;
}

// Whether len bytes at addr may be written through the journal: as range_ok, but not the open-firmware images' codeplug
// while another is in use, and of the reserved start of the native area only the bank in use, in a write that was sent
// there (codeplug). An entry the replay finds for the other bank fails this too, so it is dropped
static bool writable(uint32_t addr, uint32_t len, bool codeplug)
{
	const hal_flash_map_t *m = storage_map();

	if (!range_ok(m, addr, len) || storage_codeplug_closed(addr, len)) {
		return false;
	}
	return !banks || !overlaps(addr, len, m->native_addr, STORAGE_NATIVE_PLAN) ||
	       (codeplug && place > STORAGE_PLACE_A && inside(addr, len, bank_addr(), STORAGE_BANK_SIZE));
}
#else
#define writable(addr, len, codeplug)	range_ok(storage_map(), addr, len)
#endif

// The area whose address is word w of the flash map (its size follows): its size when it is on the flash, starts at a
// sector and is clear of every other area, else 0
#define AREA(field)	(offsetof(hal_flash_map_t, field) / 4u)
static uint32_t area_size(unsigned w)
{
	const hal_flash_map_t *m = storage_map();
	const uint32_t *words = (const uint32_t *)m;

	if (m == NULL || words[w] % STORAGE_SECTOR != 0 || !range_ok(m, words[w], words[w + 1u])) {
		return 0;
	}
	uint32_t a = words[w], n = words[w + 1u];
	bool clear = !overlaps(a, n, m->settings_addr, m->settings_size) && !overlaps(a, n, m->openfw_eeprom, 0x10000u) &&
		     !overlaps(a, n, m->openfw_flash, m->openfw_end - m->openfw_flash);
	// The calibration, native, staging, satellite, voice and theme areas: address and size pairs
	for (unsigned i = AREA(calibration_addr); i <= AREA(theme_addr); i += 2u) {
		clear = clear && (i == w || !overlaps(a, n, words[i], words[i + 1u]));
	}
	return clear ? n : 0;
}
_Static_assert(AREA(theme_addr) - AREA(calibration_addr) == 10u, "area_size: six pairs");

uint32_t storage_staging_size(void)
{
	uint32_t n = area_size(AREA(staging_addr));
	return n < 2u * STORAGE_SECTOR ? 0 : n - n % STORAGE_SECTOR;
}

uint32_t storage_voice_size(void)
{
	uint32_t n = area_size(AREA(voice_addr));
	return n % STORAGE_SECTOR != 0 ? 0 : n;
}

uint32_t storage_theme_size(void)
{
	uint32_t n = area_size(AREA(theme_addr));
	return n == STORAGE_SECTOR && board.flash->erase_size == STORAGE_SECTOR ? n : 0;
}

static bool fail(void)
{
	stats.errors++;
	return false;
}

// What a read or a compare found, and what a step made of them came to. A struct, so that no caller can take it as yes
// or no: a failed read says nothing about what the flash holds
typedef struct {
	enum { GOOD, DIFFERS, UNREAD } is;	// DIFFERS: also a write or an erase that failed
} found_t;
static const found_t good = { GOOD };

static bool is_good(found_t f)
{
	return f.is == GOOD;
}

// The next step of a row: done only while everything before it was good
#define THEN(f, step)	(is_good(f) ? (step) : (f))

// A write or an erase
static found_t done(bool worked)
{
	return worked || fail() ? good : (found_t){ DIFFERS };
}

// What a failed read is, decided here only. On a bank it says nothing about the flash: whatever needed the read stops,
// and nothing is written, erased or counted for it. On the open-firmware images it is a difference, by choice: an entry
// is given up after three starts that couldn't finish it, or a sector that never reads again would refuse every save
// for good, as they have no sync that erases their journal (docs/spec/settings-store.md 4)
static found_t unread(void)
{
	(void)fail();
#if CONFIG_CODEPLUG_BANKS
	if (place > STORAGE_PLACE_A) {
		return (found_t){ UNREAD };
	}
#endif
	return (found_t){ DIFFERS };
}

static found_t rd(uint32_t addr, void *buf, uint32_t len)
{
	return board.flash->read(addr, buf, len) ? good : unread();
}

static found_t wr(uint32_t addr, const void *buf, uint32_t len)
{
	return done(board.flash->write(addr, buf, len));
}

static found_t er(uint32_t addr)
{
	return done(board.flash->erase(addr));
}

// Read len bytes of flash at addr in chunks: into the CRC *crc, or (crc NULL) whether they are data, or erased (data
// NULL too)
static found_t scan(uint32_t addr, const uint8_t *data, uint32_t len, uint32_t *crc)
{
	uint8_t c[CHUNK];

	for (uint32_t off = 0; off < len; off += CHUNK) {
		uint32_t n = len - off < CHUNK ? len - off : CHUNK;
		found_t f = rd(addr + off, c, n);
		if (!is_good(f)) {
			return f;
		}
		if (crc != NULL) {
			*crc = storage_crc32(*crc, c, n);
			continue;
		}
		for (uint32_t i = 0; i < n; i++) {
			if (c[i] != (data != NULL ? data[off + i] : 0xFF)) {
				return (found_t){ DIFFERS };
			}
		}
	}
	return good;
}

static found_t compare(uint32_t addr, const uint8_t *data, uint32_t len)
{
	return scan(addr, data, len, NULL);
}

static found_t blank(uint32_t addr, uint32_t len)
{
	return compare(addr, NULL, len);
}

// Program and read back
static found_t put(uint32_t addr, const uint8_t *data, uint32_t len)
{
	found_t f = wr(addr, data, len);
	return THEN(f, compare(addr, data, len));
}

// The same for a sector that holds something else: erased first
static found_t renew(uint32_t addr, const uint8_t *data, uint32_t len)
{
	found_t f = er(addr);
	return THEN(f, put(addr, data, len));
}

// Program len (up to J_RETIRE_LEN) bytes to 0. Also when they read as 0: a cut write may read differently at the next
// start until it is written again
static found_t clear(uint32_t addr, uint32_t len)
{
	static const uint8_t zero[J_RETIRE_LEN];
	return put(addr, zero, len);
}

// The entry in head is a patch, else a whole sector
static bool patch(void)
{
	return head[0] == P_MAGIC;
}

// The length of what the entry in head writes
static uint32_t span(void)
{
	return patch() ? head[2] : STORAGE_SECTOR;
}

static bool ours_magic(void)
{
	return patch() || head[0] == J_MAGIC;
}

// The data of the patch in J0 that falls in len bytes at addr, read into b over them (a whole-sector entry has none)
static found_t overlay(uint32_t addr, uint8_t *b, uint32_t len)
{
	uint32_t at = head[1], lo = at, hi = patch() ? at + span() : 0;
	if (lo < addr) {
		lo = addr;
	}
	if (hi > addr + len) {
		hi = addr + len;
	}
	return lo >= hi ? good : rd(j0_addr() + P_DATA + (lo - at), b + (lo - addr), hi - lo);
}

// Whether J1 (stage) is the sector being finished with the data of the patch in J0 over it, or that sector is source
// with it. write: program it so first
static found_t merged(bool stage, bool write)
{
	// Whole sectors where it can: a NAND without a page buffer starts a new copy of the block for each small write
	uint8_t *b = own_buffer ? buffer : region_slot;
	uint32_t step = own_buffer ? STORAGE_SECTOR : STORAGE_SLOT_SIZE;
	found_t f = good;

	for (uint32_t off = 0; is_good(f) && off < STORAGE_SECTOR; off += step) {
		uint32_t at = sector + off, to = stage ? j1_addr() + off : at;
		f = rd(stage ? at : source + off, b, step);
		f = THEN(f, overlay(at, b, step));
		f = THEN(f, write ? wr(to, b, step) : good);
		f = THEN(f, compare(to, b, step));
	}
	return f;
}

// The entry in J0 (head): the bytes of J0 its header and data use, 0 if it isn't one or is torn, J_UNREADABLE
static uint32_t entry_len(void)
{
	uint32_t len = patch() ? span() : 0, crc = storage_crc32(0, head, 12);
	if (!ours_magic() || len > P_MAX) {
		return 0;
	}
	if (!is_good(scan(j0_addr() + P_DATA, NULL, len, &crc))) {
		return J_UNREADABLE;
	}
	return crc == head[3] ? P_DATA + len : 0;
}

static bool retired(void)
{
	return (head[1] | head[2] | head[3]) == 0;
}

// The entry in J0 is over: no erase of J0 cut half way may bring it back
static bool journal_retire(void)
{
	if (!is_good(clear(j0_addr() + J_RETIRE, J_RETIRE_LEN))) {
		return false;
	}
	stats.pending = false;
	sure = true;
	return true;
}

// The binding of J1 as it is now to the entry in head and its first or second sector (half). Little-endian in flash
static found_t bound_crc(uint8_t half, uint32_t *crc)
{
	*crc = storage_crc32(storage_crc32(0, head, P_MARK), &half, 1);
	found_t f = scan(j1_addr(), NULL, STORAGE_SECTOR, crc);
	*crc &= P_BIND_MASK;
	return f;
}

typedef enum {
	REPLAY_IDLE,		// nothing pending
	REPLAY_DONE,		// the entry in head was finished
	REPLAY_FAILED,		// a sector of the entry couldn't be finished
	REPLAY_BLOCKED,		// J0 or J1 can't be read (in the banks' journal: the sector neither), or the entry can't be
				// retired: not a failed repair
} replay_t;

static replay_t not_finished(found_t f)
{
	return f.is == UNREAD ? REPLAY_BLOCKED : REPLAY_FAILED;
}

// Finish the sectors of the entry in J0: each one staged into J1 unless it was (the sector is still intact then), J1
// proved to be the copy for this entry and this sector, the sector rewritten from it. REPLAY_DONE only when each sector
// was programmed to the end and read back since the entry was written: one that only reads right may not next time
static replay_t finish(void)
{
	static uint32_t crc, bind;	// off the stack, like head
	uint32_t mark = j0_addr() + P_MARK;
	uint8_t half = 0;
	found_t f;

	for (sector = head[1] & ~(STORAGE_SECTOR - 1u); sector < head[1] + span();
	     sector += STORAGE_SECTOR, half++, mark += 2u) {
		source = j1_addr();
		if (!patch()) {
			// The header's CRC covers the target and J1's CRC. J1 may read as something else: firmware that didn't
			// retire its entries reused it before J0, whose cut erase then brought a finished entry back. Its
			// sector is right still, and programmed again from itself
			for (;; source = sector) {
				crc = 0;
				f = scan(source, NULL, STORAGE_SECTOR, &crc);
				if (is_good(f) && crc == head[2]) {
					break;
				}
				if (source == sector) {
					return not_finished(f);
				}
				if (!is_good(f)) {
					return REPLAY_BLOCKED;
				}
			}
		} else if (HEAD_BYTE(P_MARK + 2u * half + 1u) == 0) {
			continue;
		} else {
			bool staged = HEAD_BYTE(P_MARK + 2u * half) == 0;
			uint32_t at = j0_addr() + P_DATA + span() + 4u * half;

			if (!is_good(rd(at, &bind, 4)) || !is_good(bound_crc(half, &crc))) {
				return REPLAY_BLOCKED;
			}
			f = good;
			if (!staged) {
				// A copy bound to this sector is whole, also when its staged mark was cut: that one may read
				// as set at the next start, so J1 isn't staged again
				if (bind != crc) {
					f = er(j1_addr());
					f = THEN(f, merged(true, true));
					f = THEN(f, bound_crc(half, &crc));
				}
				f = THEN(f, put(at, (const uint8_t *)&crc, 4));
				f = THEN(f, clear(mark, 1));
			} else if (bind != crc) {
				// Not this sector's copy. Without a binding (older firmware) J1 is proved only when it is what
				// the sector merged with the data gives now: the sector not erased yet, or already rewritten
				f = bind != 0xFFFFFFFFu ? (found_t){ DIFFERS } : merged(true, false);
			}
			if (!is_good(f)) {
				return not_finished(f);
			}
		}
		// A sector that reads right already is programmed again without an erase: its write may have been cut (bits
		// that read right only now), or it is whole and the mark after it was cut (that mark may read as set at the
		// next start, so the sector must not be erased any more)
		f = merged(false, false);
		if (f.is == DIFFERS && source != sector) {
			f = er(sector);
		}
		f = THEN(f, merged(false, true));
		if (is_good(f)) {
			stats.sector_writes++;
			f = patch() ? clear(mark + 1u, 1) : good;
		}
		if (!is_good(f)) {
			return not_finished(f);
		}
	}
	return REPLAY_DONE;
}

// Finish the pending journal entry, if there is one. J0's first bytes are in head after it
static replay_t replay(void)
{
	uint32_t n = 0;

	if (!is_good(rd(j0_addr(), head, P_DATA))) {
		return REPLAY_BLOCKED;
	}
	if (HEAD_BYTE(patch() ? P_ALL : J_DONE) == 0xFF) {
		n = entry_len();
	}
	if (n == J_UNREADABLE) {
		return REPLAY_BLOCKED;
	}
	// Not one: torn, or finished by firmware that didn't retire its entries
	// A patch without its first staged mark hasn't touched its sectors: dropped, as its own write may have been cut
	bool live = n != 0 && (patch() ? HEAD_BYTE(P_MARK) == 0 : head[1] % STORAGE_SECTOR == 0) &&
		    writable(head[1], span(), true);
	// The same for a whole-sector entry's header and for a mark that reads as set: written again as they read, so
	// that they stay so once a sector is erased for them
	if (live && !is_good(put(j0_addr(), (const uint8_t *)head, P_DATA))) {
		return REPLAY_BLOCKED;
	}
	replay_t r = live ? finish() : REPLAY_IDLE;
	if (r > REPLAY_DONE) {
		return r;
	}
	// Pending until it is retired: a cut erase of J0 could bring it back with J1 holding something else
	if (ours_magic() && !retired() && !journal_retire()) {
		return REPLAY_BLOCKED;
	}
	stats.pending = false;
	stats.replays += live;
	return r;
}

// Start-up: finish what a power cut interrupted. A replay that ran and failed is counted in J0. A byte that a cut left
// half programmed doesn't count and is programmed again. When the count can't be written the entry stays held
static void journal_start(void)
{
	stats.pending = true;
	if (replay() == REPLAY_FAILED) {
		for (unsigned i = 0; i < J_TRIES; i++) {
			if (HEAD_BYTE(J_COUNT + i) != 0) {
				(void)clear(j0_addr() + J_COUNT + i, 1);
				break;
			}
		}
	}
}

// Whether a held entry may be given up: J_TRIES starts couldn't finish it, and this is a save after start-up. The only
// place that decides it
static bool journal_release(void)
{
	if (!started || HEAD_BYTE(J_COUNT + J_TRIES - 1u) != 0 || !journal_retire()) {
		return false;
	}
	stats.dropped++;
	return true;
}

// Before anything else is written: the entry pending in J0 finished or released, else the save is refused. Also refused
// when finishing it rewrote a sector of the range to be written, unless the range holds p (NULL: erased) now: the caller
// may have made p from what the sector held before
static bool journal_ready(uint32_t addr, const uint8_t *p, uint32_t len)
{
	replay_t r = stats.pending ? replay() : REPLAY_IDLE;
	if (r == REPLAY_DONE) {
		// finish() left sector at the end of the last one
		uint32_t first = head[1] & ~(STORAGE_SECTOR - 1u);
		return !overlaps(first, sector - first, addr, len) || is_good(compare(addr, p, len));
	}
	// J1 isn't reused before J0 surely holds no entry: one that reads as retired or torn now may read as whole later.
	// Without the magic (blank, or a header cut in it) J0 is erased instead: a retirement alone would look foreign
	return r == REPLAY_IDLE ? sure || (ours_magic() ? journal_retire() : (sure = is_good(er(j0_addr())))) :
	       r == REPLAY_FAILED && journal_release();
}

storage_slot_t storage_slot_check(const uint8_t r[STORAGE_SLOT_SIZE])
{
	uint32_t magic = get32(r);

	if (magic != STORAGE_SLOT_MAGIC) {
		// Free, or a save cut inside the magic: its bits are on their way to it (programming only clears bits) and
		// everything after them is still erased
		for (unsigned k = 4; k < STORAGE_SLOT_SIZE; k++) {
			if (r[k] != 0xFF) {
				return STORAGE_SLOT_OTHER;
			}
		}
		return magic == 0xFFFFFFFFu ? STORAGE_SLOT_FREE :
		       (magic & STORAGE_SLOT_MAGIC) == STORAGE_SLOT_MAGIC ? STORAGE_SLOT_TORN : STORAGE_SLOT_OTHER;
	}
	uint16_t n = (uint16_t)(r[10] | (r[11] << 8));
	if (get32(&r[STORAGE_SLOT_COMMIT]) != 0 || n > STORAGE_SLOT_PAYLOAD_MAX ||
	    get32(&r[STORAGE_SLOT_HDR + n]) != storage_crc32(0, r, STORAGE_SLOT_HDR + n)) {
		return STORAGE_SLOT_TORN;
	}
	return STORAGE_SLOT_VALID;
}

// An ownership mark: a valid settings slot of layout 0 (which no settings layout uses, so the settings load their
// defaults past it) in the first free slot of the ring. Written while the region holds no valid record of ours, so
// from then on one always exists (saves never erase the sector holding the newest record) and a cut in the middle
// of a journal rewrite (J0 erased, J1 full) can't make the region look foreign at the next boot
static void mark_ours(const hal_flash_map_t *m)
{
	uint8_t *r = region_slot;
	for (uint32_t a = m->settings_addr; a + STORAGE_SLOT_SIZE <= m->settings_addr + m->settings_size;
	     a += STORAGE_SLOT_SIZE) {
		if (!is_good(rd(a, r, STORAGE_SLOT_SIZE)) || storage_slot_check(r) != STORAGE_SLOT_FREE) {
			continue;
		}
		// Sequence 0 (any real record is newer), layout 0, no payload, then the CRC-32 of these
		static const uint32_t mark[4] = { STORAGE_SLOT_MAGIC, 0, 0, 0x8F538955u };
		if (is_good(put(a, (const uint8_t *)mark, sizeof(mark)))) {
			(void)clear(a + STORAGE_SLOT_COMMIT, 4);
		}
		return;
	}
}

// Classify the settings ring and the journal (storage.h "Foreign region guard")
static storage_region_t scan_region(const hal_flash_map_t *m)
{
	uint8_t *r = region_slot;
	bool ring = false, ours;		// one valid record of ours in the ring, and anywhere
	uint16_t other = 0;

	for (uint32_t a = m->settings_addr; a + STORAGE_SLOT_SIZE <= m->settings_addr + m->settings_size;
	     a += STORAGE_SLOT_SIZE) {
		storage_slot_t s = is_good(rd(a, r, STORAGE_SLOT_SIZE)) ? storage_slot_check(r) : STORAGE_SLOT_OTHER;
		ring = ring || s == STORAGE_SLOT_VALID;
		other = (uint16_t)(other + (s == STORAGE_SLOT_OTHER));
	}
	ours = ring;
	// J0: erased, or our header (a torn one counts as ours-looking), and nothing after the entry
	bool j0_blank = is_good(blank(m->journal_addr, STORAGE_SECTOR));
	if (!j0_blank) {
		bool hdr = is_good(rd(m->journal_addr, head, P_DATA)) && ours_magic();
		uint32_t used = hdr ? entry_len() : 0;
		bool valid = used > J_UNREADABLE;
		if (!valid || patch()) {
			// Where the data of a torn patch (a cut while it was programmed) ends isn't known: the rest isn't
			// checked. After a valid one comes its binding
			used = !patch() ? P_DATA : valid ? used + P_BIND : STORAGE_SECTOR;
		}
		ours = ours || valid || (hdr && retired());
		if (!hdr || !is_good(blank(m->journal_addr + used, STORAGE_SECTOR - used))) {
			other++;
		}
	}
	// J1: a sector copy, any content, but only after our J0 header has been written at least once
	if (j0_blank && !is_good(blank(m->journal_addr + STORAGE_SECTOR, STORAGE_SECTOR))) {
		other++;
	}
	stats.foreign_slots = other;
	if (other != 0 && !ours) {
		return STORAGE_REGION_FOREIGN;
	}
	if (!ring) {
		mark_ours(m);	// also when only J0 is ours: it isn't valid any more once its entry is retired
	}
	return STORAGE_REGION_OURS;
}

// Up to the choice of a journal
static bool mount(void)
{
	const hal_flash_map_t *m = storage_map();

	ready = false;
	region = STORAGE_REGION_NONE;
	claim_pending = false;
	stats.pending = false;
	sure = false;
	started = false;
#if CONFIG_CODEPLUG_BANKS
	place = STORAGE_PLACE_NONE;
	banks = false;
#endif
	if (m == NULL || board.flash->size == 0 || board.flash->erase_size != STORAGE_SECTOR ||
	    board.flash->write == NULL || board.flash->erase == NULL) {
		return false;
	}
	ready = true;
#if CONFIG_CODEPLUG_BANKS
	banks = board.flash->replace == NULL && area_size(AREA(native_addr)) >= STORAGE_NATIVE_PLAN &&
		m->openfw_end - m->openfw_flash >= OPENFW_CODEPLUG_END;
#endif
	storage_lock();
	region = scan_region(m);
	storage_unlock();
	return region == STORAGE_REGION_OURS;
}

#if CONFIG_CODEPLUG_BANKS
bool storage_mount(void)
{
	return mount();
}

bool storage_banks(void)
{
	return banks;
}

bool storage_start(storage_place_t p)
{
	if (!ready || (p > STORAGE_PLACE_A && !banks)) {
		return false;
	}
	place = p;
	// The banks' journal isn't in the region the guard looks at (storage.h "Foreign region guard"), so its entry is
	// finished also when that one is foreign
	if (p > STORAGE_PLACE_A || (p == STORAGE_PLACE_A && region == STORAGE_REGION_OURS)) {
		storage_lock();
		journal_start();
		storage_unlock();
	}
	return true;
}

storage_place_t storage_place(void)
{
	return place;
}

bool storage_init(void)
{
	bool ok = mount();
	(void)storage_start(STORAGE_PLACE_A);
	return ok;
}
#else
bool storage_init(void)
{
	if (!mount()) {
		return false;
	}
	storage_lock();
	journal_start();
	storage_unlock();
	return true;
}
#endif

bool storage_ready(void)
{
	return ready && region == STORAGE_REGION_OURS;
}

bool storage_pending(void)
{
	return stats.pending;
}

storage_region_t storage_region(void)
{
	return region;
}

// A range of the flash the driver keeps unmounted for foreign data (board.flash_range), claimable with the region
bool storage_range_foreign(void)
{
	return region == STORAGE_REGION_OURS && board.flash_range != NULL && board.flash_range->foreign();
}

bool storage_claim_request(void)
{
	if (region != STORAGE_REGION_FOREIGN && !storage_range_foreign()) {
		return false;
	}
	claim_pending = true;
	return true;
}

bool storage_claim_pending(void)
{
	return claim_pending;
}

static bool wipe(uint32_t addr, uint32_t size)
{
	for (uint32_t a = addr; a < addr + size; a += STORAGE_SECTOR) {
		if (!is_good(er(a)) || !is_good(blank(a, STORAGE_SECTOR))) {
			return false;
		}
	}
	return true;
}

bool storage_claim(void)
{
	const hal_flash_map_t *m = storage_map();
	bool ok = true;

	// Pending until the work is done: a host polling claim_pending then range_foreign must not see the range's
	// state mid-claim. The range's claim runs outside the storage lock: the driver keeps the range to itself meanwhile,
	// and the core's other flash users (a channel read by the UI, CPS) aren't held up while it erases each foreign block
	if (storage_range_foreign()) {
		ok = board.flash_range->claim();
		claim_pending = false;
		return ok;
	}
	storage_lock();
	if (region != STORAGE_REGION_FOREIGN) {
		ok = false;
	} else {
		ok = wipe(m->settings_addr, m->settings_size) && wipe(m->journal_addr, 2u * STORAGE_SECTOR);
		if (ok) {
			region = STORAGE_REGION_OURS;
			stats.foreign_slots = 0;
			sure = sure || j0_addr() == m->journal_addr;	// J0 was just erased
			mark_ours(m);
		}
	}
	claim_pending = false;
	storage_unlock();
	return ok;
}

bool storage_debug_read_allowed(uint32_t addr, uint32_t len)
{
	const hal_flash_map_t *m = storage_map();
	if (m == NULL || len == 0 || addr + len < addr) {
		return false;
	}
	return inside(addr, len, m->settings_addr, m->settings_size) ||
	       inside(addr, len, m->journal_addr, 2u * STORAGE_SECTOR) ||
	       inside(addr, len, m->calibration_addr, m->calibration_size);
}

// A write refused because the region is foreign (counted), or because there is no flash
static bool refused(void)
{
	if (ready && region == STORAGE_REGION_FOREIGN) {
		stats.foreign_refusals++;
	}
	return false;
}

// A new entry's first bytes in head: len and CRC of the data (none for a whole-sector entry, whose word is J1's CRC)
static void header(uint32_t magic, uint32_t addr, uint32_t word, const uint8_t *data, uint32_t len)
{
	memset(head, 0xFF, P_DATA);
	head[0] = magic;
	head[1] = addr;
	head[2] = word;
	head[3] = storage_crc32(storage_crc32(0, head, 12), data, len);
}

// The entry of head, len bytes at b, into J0 (the commit point), then finished and retired
static bool commit(const uint8_t *b, uint32_t len)
{
	stats.pending = true;
	sure = false;
	return is_good(renew(j0_addr(), b, len)) && finish() == REPLAY_DONE && journal_retire();
}

static bool sector_write(uint32_t addr, const uint8_t *data, bool codeplug)
{
	(void)codeplug;
	if (!storage_ready() || !journal_known() || addr % STORAGE_SECTOR != 0 ||
	    !writable(addr, STORAGE_SECTOR, codeplug)) {
		return refused();
	}
	storage_lock();
	bool saved = journal_ready(addr, data, STORAGE_SECTOR);
	found_t f = saved ? compare(addr, data, STORAGE_SECTOR) : good;
	if (!saved) {
		// refused
	} else if (f.is == UNREAD) {
		saved = false;
	} else if (is_good(f)) {
		stats.sector_skips++;
	} else if (board.flash->replace != NULL) {
		// Copy on write underneath: the new sector replaces the old in one step, so the journal's copy, header and
		// the erase would only wear the flash (a NAND programs whole pages)
		saved = (board.flash->replace(addr, data) && is_good(compare(addr, data, STORAGE_SECTOR))) || fail();
		stats.sector_writes += saved;
	} else {
		header(J_MAGIC, addr, storage_crc32(0, data, STORAGE_SECTOR), NULL, 0);
		saved = is_good(renew(j1_addr(), data, STORAGE_SECTOR)) && commit((const uint8_t *)head, P_DATA);
	}
	storage_unlock();
	return saved;
}

bool storage_sector_write(uint32_t addr, const uint8_t *data)
{
	return sector_write(addr, data, false);
}

uint8_t *storage_buffer_acquire(void)
{
	uint8_t *b = NULL;

	storage_lock();
	if (!buffer_taken) {
		buffer_taken = true;
		b = buffer;
	}
	storage_unlock();
	return b;
}

void storage_buffer_release(void)
{
	storage_lock();
	buffer_taken = false;
	storage_unlock();
}

bool storage_sync(void)
{
	if (board.flash == NULL || board.flash->sync == NULL) {
		return true;
	}
	storage_lock();
	bool ok = board.flash->sync();
	storage_unlock();
	return ok;
}

static bool range_write(uint32_t addr, const void *buf, uint32_t len, bool codeplug)
{
	const uint8_t *p = buf;

	if (!storage_ready() || !journal_known()) {
		return refused();
	}
	if (len != 0 && !writable(addr, len, codeplug)) {
		return false;
	}
	storage_lock();
	// The buffer first: whoever has it may have read it from a sector that finishing a held entry changes
	uint8_t *b = storage_buffer_acquire();
	bool saved = b != NULL && journal_ready(addr, p, len);
	if (saved && p != NULL && len <= P_MAX) {
		// One transaction for the one or two sectors it touches (above)
		found_t f = compare(addr, p, len);
		if (f.is == UNREAD) {
			saved = false;
		} else if (is_good(f)) {
			stats.sector_skips++;
		} else {
			header(P_MAGIC, addr, len, p, len);
			memcpy(b, head, P_DATA);
			memcpy(b + P_DATA, p, len);
			own_buffer = true;
			saved = commit(b, P_DATA + len);
			own_buffer = false;
		}
		len = 0;
	}
	while (saved && len > 0) {
		uint32_t base = addr & ~(STORAGE_SECTOR - 1u);
		uint32_t off = addr - base;
		uint32_t n = STORAGE_SECTOR - off < len ? STORAGE_SECTOR - off : len;
		saved = is_good(rd(base, b, STORAGE_SECTOR));
		if (saved) {
			if (p != NULL) {
				memcpy(b + off, p, n);
				p += n;
			} else {
				memset(b + off, 0xFF, n);
			}
			saved = sector_write(base, b, codeplug);
		}
		addr += n;
		len -= n;
	}
	if (b != NULL) {
		storage_buffer_release();
	}
	storage_unlock();
	return saved;
}

bool storage_write(uint32_t addr, const void *buf, uint32_t len)
{
	return range_write(addr, buf, len, false);
}

#if CONFIG_CODEPLUG_BANKS
bool storage_codeplug_read(uint32_t addr, void *buf, uint32_t len)
{
	uint8_t *p = buf;

	if (!banks || place == STORAGE_PLACE_A) {
		return board.flash->read(addr, buf, len);
	}
	if (addr + len < addr || addr + len > board.flash->size) {
		return false;
	}
	while (len > 0) {
		uint32_t at = addr, n = len;
		if (!locate(&at, &n) || !board.flash->read(at, p, n)) {
			return false;
		}
		addr += n;
		p += n;
		len -= n;
	}
	return true;
}

// Where a codeplug's len bytes at addr go, and whether that is the bank in use. False where they aren't in one piece
static bool target(uint32_t *addr, uint32_t len, bool *bank)
{
	uint32_t at = *addr, n = len;

	if (banks && place != STORAGE_PLACE_A && len != 0 && (!locate(&at, &n) || n != len)) {
		return false;
	}
	*bank = at != *addr;
	*addr = at;
	return true;
}

bool storage_codeplug_write(uint32_t addr, const void *buf, uint32_t len)
{
	bool bank;
	return target(&addr, len, &bank) && range_write(addr, buf, len, bank);
}

bool storage_codeplug_sector_write(uint32_t addr, const uint8_t *data)
{
	bool bank;
	return target(&addr, STORAGE_SECTOR, &bank) && sector_write(addr, data, bank);
}
#endif

static storage_job_fn volatile job_fn;	// set last by the poster, cleared by the housekeeping task when done
static void *volatile job_ctx;

bool storage_job_post(storage_job_fn fn, void *ctx)
{
	if (fn == NULL || job_fn != NULL) {
		return false;
	}
	job_ctx = ctx;
	job_fn = fn;
	return true;
}

bool storage_job_busy(void)
{
	return job_fn != NULL;
}

void storage_job_poll(void)
{
	storage_job_fn fn = job_fn;
	started = true;
	if (fn != NULL) {
		fn(job_ctx);
		job_fn = NULL;
	}
}

void storage_get_stats(storage_stats_t *s)
{
	*s = stats;
	s->claim_pending = claim_pending;
	s->range_foreign = storage_range_foreign();
}
