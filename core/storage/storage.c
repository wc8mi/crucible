// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 RadioFoundry Theme Pack contributors
// Copyright (c) 2026 David Behnke
// The sector journal (storage.h, docs/spec/settings-store.md 4). Two erase units at map->journal_addr:
//   J0  header: magic, target address, CRC-32 of the copy, header CRC, then a "done" byte (0xFF = pending)
//   J1  the new content of the target sector
// A rewrite: J1 erased and programmed, J0 erased and the header programmed, the target erased and programmed, then
// the entry retired. A cut before the header is complete leaves the target as it was; a cut after it is finished at
// the next boot from J1.
// A write of up to P_MAX bytes (storage_write: a codeplug record, which may cross a sector end) is one transaction
// over the one or two sectors it touches, so a cut never leaves a record half old, half new:
//   J0  patch header: magic "OJN2", address, length, CRC-32 of bytes 0-11 and the data; marks (staged and done per
//       sector, then all done; 0xFF = not yet); the data at P_DATA; after it a CRC-32 per sector that binds J1 to
//       this entry and that sector
//   J1  the new content of the sector being rewritten
// J0 programmed is the commit point. Then for each sector: J1 = the sector merged with the data, its CRC, "staged",
// the sector erased and programmed from J1, "done". Replay: a sector not staged is still intact, so it is merged
// again; a staged one is copied from J1 only when the CRC matches.
// A finished entry is retired: everything after the magic that makes it valid is programmed to 0, so an erase of J0 cut
// half way can't bring it back when J1 already holds something else.
// An entry that can't be finished is held: J0 and J1 stay as they are and every save is refused, because the next one
// would erase the only good copy. Each start and each save tries again. J_TRIES failed starts, counted in J0, let the
// next save release it (journal_release).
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
#define P_MAX		(STORAGE_SECTOR - P_DATA - P_BIND)
#define P_MAX_OLD	(STORAGE_SECTOR - P_DATA)	// the longest entry of firmware without the binding
#define P_UNREADABLE	1u		// patch_len: J0 can't be read
#define J_COUNT		21u		// starts whose replay failed, a byte each, programmed to 0
#define J_TRIES		3u
#define J_RETIRE	4u		// what journal_retire clears: from the address to the first mark or done byte
#define J_RETIRE_LEN	(J_DONE + 1u - J_RETIRE)
#define CHUNK		256u

static bool ready;			// usable flash (the region may still be foreign)
static storage_region_t region;
static bool claim_pending;
static uint8_t buffer[STORAGE_SECTOR] RFOUNDRY_COLD_RAM;	// task-side only (storage_buffer_acquire)
static bool buffer_taken;
static storage_stats_t stats;
static bool pending;			// J0 may hold an entry that isn't finished
static bool started;			// start-up is over: the housekeeping task runs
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

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

const hal_flash_map_t *storage_map(void)
{
	return board.flash != NULL ? board.flash->map : NULL;
}

static bool overlaps(uint32_t a, uint32_t alen, uint32_t b, uint32_t blen)
{
	return blen != 0 && a < b + blen && b < a + alen;
}

uint32_t storage_staging_size(void)
{
	const hal_flash_map_t *m = storage_map();
	if (m == NULL || m->staging_size < 2u * STORAGE_SECTOR || m->staging_addr % STORAGE_SECTOR != 0 ||
	    m->staging_addr > board.flash->size || m->staging_size > board.flash->size - m->staging_addr) {
		return 0;
	}
	uint32_t a = m->staging_addr, n = m->staging_size;
	bool clear = !overlaps(a, n, m->settings_addr, m->settings_size) && !overlaps(a, n, m->journal_addr, 2u * STORAGE_SECTOR) &&
		     !overlaps(a, n, m->openfw_eeprom, 0x10000u) && !overlaps(a, n, m->openfw_flash, m->openfw_end - m->openfw_flash) &&
		     !overlaps(a, n, m->native_addr, m->native_size) && !overlaps(a, n, m->calibration_addr, m->calibration_size) &&
		     !overlaps(a, n, m->voice_addr, m->voice_size) && !overlaps(a, n, m->theme_addr, m->theme_size);
	return clear ? n - n % STORAGE_SECTOR : 0;
}

uint32_t storage_voice_size(void)
{
	const hal_flash_map_t *m = storage_map();
	if (m == NULL || m->voice_size == 0u || m->voice_addr % STORAGE_SECTOR != 0 || m->voice_size % STORAGE_SECTOR != 0 ||
	    m->voice_addr > board.flash->size || m->voice_size > board.flash->size - m->voice_addr) {
		return 0;
	}
	uint32_t a = m->voice_addr, n = m->voice_size;
	bool clear = !overlaps(a, n, m->settings_addr, m->settings_size) && !overlaps(a, n, m->journal_addr, 2u * STORAGE_SECTOR) &&
		     !overlaps(a, n, m->openfw_eeprom, 0x10000u) && !overlaps(a, n, m->openfw_flash, m->openfw_end - m->openfw_flash) &&
		     !overlaps(a, n, m->native_addr, m->native_size) && !overlaps(a, n, m->calibration_addr, m->calibration_size) &&
		     !overlaps(a, n, m->staging_addr, m->staging_size) && !overlaps(a, n, m->satellite_addr, m->satellite_size) &&
		     !overlaps(a, n, m->theme_addr, m->theme_size);
	return clear ? n : 0;
}

uint32_t storage_theme_size(void)
{
	const hal_flash_map_t *m = storage_map();
	if (m == NULL || m->theme_size != STORAGE_SECTOR || m->theme_addr % STORAGE_SECTOR != 0 ||
	    board.flash->erase_size != STORAGE_SECTOR || m->theme_addr > board.flash->size ||
	    m->theme_size > board.flash->size - m->theme_addr) {
		return 0;
	}
	uint32_t a = m->theme_addr, n = m->theme_size;
	bool clear = !overlaps(a, n, m->settings_addr, m->settings_size) && !overlaps(a, n, m->journal_addr, 2u * STORAGE_SECTOR) &&
		     !overlaps(a, n, m->openfw_eeprom, 0x10000u) && !overlaps(a, n, m->openfw_flash, m->openfw_end - m->openfw_flash) &&
		     !overlaps(a, n, m->native_addr, m->native_size) && !overlaps(a, n, m->calibration_addr, m->calibration_size) &&
		     !overlaps(a, n, m->staging_addr, m->staging_size) && !overlaps(a, n, m->satellite_addr, m->satellite_size) &&
		     !overlaps(a, n, m->voice_addr, m->voice_size);
	return clear ? n : 0;
}

static bool fail(void)
{
	stats.errors++;
	return false;
}

static bool rd(uint32_t addr, void *buf, uint32_t len)
{
	return board.flash->read(addr, buf, len) || fail();
}

static bool wr(uint32_t addr, const void *buf, uint32_t len)
{
	return board.flash->write(addr, buf, len) || fail();
}

static bool er(uint32_t addr)
{
	return board.flash->erase(addr) || fail();
}

// CRC of a flash range, read in chunks, continuing from crc (0 to start)
static bool flash_crc(uint32_t addr, uint32_t len, uint32_t crc, uint32_t *out)
{
	uint8_t c[CHUNK];

	for (uint32_t off = 0; off < len; off += CHUNK) {
		uint32_t n = len - off < CHUNK ? len - off : CHUNK;
		if (!rd(addr + off, c, n)) {
			return false;
		}
		crc = storage_crc32(crc, c, n);
	}
	*out = crc;
	return true;
}

// Whether the flash holds exactly data
static bool same(uint32_t addr, const uint8_t *data, uint32_t len)
{
	uint8_t c[CHUNK];

	for (uint32_t off = 0; off < len; off += CHUNK) {
		uint32_t n = len - off < CHUNK ? len - off : CHUNK;
		if (!rd(addr + off, c, n) || memcmp(c, data + off, n) != 0) {
			return false;
		}
	}
	return true;
}

// Program len (up to J_RETIRE_LEN) bytes to 0 and check that they are
static bool clear(uint32_t addr, uint32_t len)
{
	static const uint8_t zero[J_RETIRE_LEN];
	return wr(addr, zero, len) && same(addr, zero, len);
}

// Make the sector at dst the copy in J1, unless it is: b: a buffer of step bytes
static bool from_j1(uint32_t dst, uint32_t j1, uint8_t *b, uint32_t step)
{
	for (unsigned pass = 0; pass < 2; pass++) {
		uint32_t off = 0;
		if (pass != 0 && !er(dst)) {
			return false;
		}
		while (off < STORAGE_SECTOR) {
			if (!rd(j1 + off, b, step) || (pass != 0 && !wr(dst + off, b, step))) {
				return false;
			}
			if (!same(dst + off, b, step)) {
				break;
			}
			off += step;
		}
		if (off == STORAGE_SECTOR) {
			return true;
		}
	}
	return false;
}

static bool target_ok(const hal_flash_map_t *m, uint32_t target)
{
	uint32_t j = m->journal_addr;

	return (target % STORAGE_SECTOR) == 0 && target < board.flash->size && target + STORAGE_SECTOR > target &&
	       !(target + STORAGE_SECTOR > j && target < j + 2u * STORAGE_SECTOR);
}

static bool patch_two(uint32_t addr, uint32_t len)
{
	return (addr & (STORAGE_SECTOR - 1u)) + len > STORAGE_SECTOR;
}

static bool patch_targets_ok(const hal_flash_map_t *m, uint32_t addr, uint32_t len)
{
	uint32_t base = addr & ~(STORAGE_SECTOR - 1u);
	return target_ok(m, base) && (!patch_two(addr, len) || target_ok(m, base + STORAGE_SECTOR));
}

// A patch header in J0 (h: its first P_DATA bytes): the bytes of J0 its header and data use, 0 if it isn't one or is
// torn, P_UNREADABLE
static uint32_t patch_len(const hal_flash_map_t *m, const uint8_t *h)
{
	uint32_t len = get32(&h[8]), crc;
	if (get32(&h[0]) != P_MAGIC || len == 0 || len > P_MAX_OLD) {
		return 0;
	}
	if (!flash_crc(m->journal_addr + P_DATA, len, storage_crc32(0, h, 12), &crc)) {
		return P_UNREADABLE;
	}
	return crc == get32(&h[12]) ? P_DATA + len : 0;
}

// J1 = the sector at base merged with the data of the patch in J0, or (!write) whether it is that already. b: a buffer
// of step bytes
static bool patch_j1(const hal_flash_map_t *m, const uint8_t *h, uint32_t base, uint8_t *b, uint32_t step, bool write)
{
	uint32_t j0 = m->journal_addr, j1 = j0 + STORAGE_SECTOR, addr = get32(&h[4]), end = addr + get32(&h[8]);

	if (write && !er(j1)) {
		return false;
	}
	for (uint32_t off = 0; off < STORAGE_SECTOR; off += step) {
		uint32_t at = base + off;
		uint32_t lo = addr > at ? addr : at, hi = end < at + step ? end : at + step;
		if (!rd(at, b, step) || (lo < hi && !rd(j0 + P_DATA + (lo - addr), b + (lo - at), hi - lo)) ||
		    (write && !wr(j1 + off, b, step)) || !same(j1 + off, b, step)) {
			return false;
		}
	}
	return true;
}

// Sector k (0, 1) of the patch transaction in J0 (h: its first P_DATA bytes): staged into J1 unless it was (the sector
// is still intact then), then rewritten from J1. b: a buffer of step bytes
static bool patch_sector(const hal_flash_map_t *m, const uint8_t *h, unsigned k, uint8_t *b, uint32_t step)
{
	uint32_t j0 = m->journal_addr, j1 = j0 + STORAGE_SECTOR, len = get32(&h[8]);
	uint32_t base = (get32(&h[4]) & ~(STORAGE_SECTOR - 1u)) + k * STORAGE_SECTOR;
	uint32_t mark = j0 + P_MARK + 2u * k, bind = j0 + P_DATA + len + 4u * k, crc;
	uint8_t mk[2], w[4] = { 0xFF, 0xFF, 0xFF, 0xFF }, half = (uint8_t)k;

	if (!rd(mark, mk, 2)) {
		return false;
	}
	if (mk[1] == 0) {
		return true;
	}
	if ((mk[0] != 0 && !patch_j1(m, h, base, b, step, true)) || (len <= P_MAX && !rd(bind, w, 4)) ||
	    !flash_crc(j1, STORAGE_SECTOR, storage_crc32(storage_crc32(0, h, P_MARK), &half, 1), &crc)) {
		return false;
	}
	if (mk[0] != 0) {
		put32(w, crc);
		if ((len <= P_MAX && !(wr(bind, w, 4) && same(bind, w, 4))) || !clear(mark, 1)) {
			return false;
		}
	} else if (get32(w) == 0xFFFFFFFFu) {
		// Staged by firmware without the binding. J1 is proved this sector's copy only when it is what the sector
		// merged with the data gives now (the sector not erased yet, or already rewritten)
		if (!patch_j1(m, h, base, b, step, false)) {
			return false;
		}
	} else if (get32(w) != crc) {
		return false;
	}
	if (!from_j1(base, j1, b, step)) {
		return false;
	}
	stats.sector_writes++;
	return clear(mark + 1u, 1);
}

static bool retired(const uint8_t *h)
{
	uint8_t any = 0;
	for (unsigned i = J_RETIRE; i < J_RETIRE + J_RETIRE_LEN; i++) {
		any |= h[i];
	}
	return any == 0;
}

// The entry in J0 is over: no erase of J0 cut half way may bring it back
static bool journal_retire(const hal_flash_map_t *m)
{
	if (!clear(m->journal_addr + J_RETIRE, J_RETIRE_LEN)) {
		return false;
	}
	pending = false;
	return true;
}

// Every sector of the patch transaction in J0
static bool patch_finish(const hal_flash_map_t *m, const uint8_t *h, uint8_t *b, uint32_t step)
{
	return patch_sector(m, h, 0, b, step) &&
	       (!patch_two(get32(&h[4]), get32(&h[8])) || patch_sector(m, h, 1, b, step)) && journal_retire(m);
}

// The whole-sector entry in J0: its header's CRC covers the target and J1's CRC
static bool sector_finish(const hal_flash_map_t *m, const uint8_t *h)
{
	uint32_t j1 = m->journal_addr + STORAGE_SECTOR, target = get32(&h[4]), crc;

	if (!(flash_crc(target, STORAGE_SECTOR, 0, &crc) && crc == get32(&h[8])) &&
	    !(flash_crc(j1, STORAGE_SECTOR, 0, &crc) && crc == get32(&h[8]) &&
	      from_j1(target, j1, region_slot, sizeof(region_slot)))) {
		return false;
	}
	return journal_retire(m);
}

typedef enum {
	REPLAY_IDLE,		// nothing pending (any more)
	REPLAY_FAILED,		// an entry is pending and couldn't be finished
	REPLAY_UNREADABLE,	// J0 can't be read: whether an entry is pending isn't known
} replay_t;

// Finish the pending journal entry, if there is one. h: J0's first P_DATA bytes
static replay_t replay(const hal_flash_map_t *m, uint8_t h[P_DATA])
{
	bool live = false, patch;

	if (!rd(m->journal_addr, h, P_DATA)) {
		return REPLAY_UNREADABLE;
	}
	patch = get32(&h[0]) == P_MAGIC;
	if (patch && h[P_ALL] == 0xFF) {
		uint32_t n = patch_len(m, h);
		if (n == P_UNREADABLE) {
			return REPLAY_UNREADABLE;
		}
		live = n != 0 && patch_targets_ok(m, get32(&h[4]), get32(&h[8]));
	} else if (get32(&h[0]) == J_MAGIC) {
		live = h[J_DONE] == 0xFF && get32(&h[12]) == storage_crc32(0, h, 12) && target_ok(m, get32(&h[4]));
	} else if (!patch) {
		pending = false;
		return REPLAY_IDLE;
	}
	if (live) {
		if (!(patch ? patch_finish(m, h, region_slot, sizeof(region_slot)) : sector_finish(m, h))) {
			return REPLAY_FAILED;
		}
		stats.replays++;
		return REPLAY_IDLE;
	}
	// Torn, or finished by firmware that didn't retire its entries
	if (!retired(h)) {
		(void)journal_retire(m);
	}
	pending = false;
	return REPLAY_IDLE;
}

// Start-up: finish what a power cut interrupted. A replay that ran and failed is counted in J0. A byte that a cut left
// half programmed doesn't count and is programmed again. When the count can't be written the entry stays held
static void journal_start(const hal_flash_map_t *m)
{
	uint8_t h[P_DATA];

	pending = true;
	if (replay(m, h) == REPLAY_FAILED) {
		for (unsigned i = 0; i < J_TRIES; i++) {
			if (h[J_COUNT + i] != 0) {
				(void)clear(m->journal_addr + J_COUNT + i, 1);
				break;
			}
		}
	}
}

// Whether a held entry may be given up: J_TRIES starts couldn't finish it, and this is a save after start-up. The only
// place that decides it
static bool journal_release(const hal_flash_map_t *m, const uint8_t h[P_DATA])
{
	if (!started || (h[J_COUNT] | h[J_COUNT + 1u] | h[J_COUNT + 2u]) != 0 || !journal_retire(m)) {
		return false;
	}
	stats.dropped++;
	return true;
}

// Before anything else is written: the entry pending in J0 finished or released, else the save is refused. Also refused
// when that changed the range to be written, unless it holds p (may be NULL) now: the caller may have made p from what
// was there before
static bool journal_ready(const hal_flash_map_t *m, uint32_t addr, const uint8_t *p, uint32_t len)
{
	uint8_t h[P_DATA];
	uint32_t before, after;

	if (!pending) {
		return true;
	}
	bool known = flash_crc(addr, len, 0, &before);
	replay_t r = replay(m, h);
	if (r != REPLAY_IDLE && !(r == REPLAY_FAILED && journal_release(m, h))) {
		return false;
	}
	return (known && flash_crc(addr, len, 0, &after) && after == before) || (p != NULL && same(addr, p, len));
}

storage_slot_t storage_slot_check(const uint8_t r[STORAGE_SLOT_SIZE])
{
	bool erased = true;
	for (unsigned i = 0; i < STORAGE_SLOT_SIZE && erased; i++) {
		erased = r[i] == 0xFF;
	}
	if (erased) {
		return STORAGE_SLOT_FREE;
	}
	if (get32(&r[0]) != STORAGE_SLOT_MAGIC) {
		// A save cut inside the magic: the bytes programmed so far are on their way to it (programming only
		// clears bits) and everything after them is still erased
		static const uint8_t magic[4] = { 'O', 'S', 'E', 'T' };
		unsigned i = 0;
		while (i < 4 && r[i] == magic[i]) {
			i++;
		}
		if ((r[i] & magic[i]) != magic[i]) {
			return STORAGE_SLOT_OTHER;
		}
		for (unsigned k = i + 1; k < STORAGE_SLOT_SIZE; k++) {
			if (r[k] != 0xFF) {
				return STORAGE_SLOT_OTHER;
			}
		}
		return STORAGE_SLOT_TORN;
	}
	uint16_t n = (uint16_t)(r[10] | (r[11] << 8));
	if (get32(&r[STORAGE_SLOT_COMMIT]) != 0 || n > STORAGE_SLOT_PAYLOAD_MAX ||
	    get32(&r[STORAGE_SLOT_HDR + n]) != storage_crc32(0, r, STORAGE_SLOT_HDR + n)) {
		return STORAGE_SLOT_TORN;
	}
	return STORAGE_SLOT_VALID;
}

// Whether len bytes at addr are all erased; false also when unreadable
static bool blank(uint32_t addr, uint32_t len)
{
	uint8_t c[CHUNK];
	for (uint32_t off = 0; off < len; off += CHUNK) {
		uint32_t n = len - off < CHUNK ? len - off : CHUNK;
		if (!rd(addr + off, c, n)) {
			return false;
		}
		for (uint32_t i = 0; i < n; i++) {
			if (c[i] != 0xFF) {
				return false;
			}
		}
	}
	return true;
}

// An ownership mark: a valid settings slot of layout 0 (which no settings layout uses, so the settings load their
// defaults past it) in the first free slot of the ring. Written while the region holds no valid record of ours, so
// from then on one always exists (saves never erase the sector holding the newest record) and a cut in the middle
// of a journal rewrite (J0 erased, J1 full) can't make the region look foreign at the next boot
static void mark(const hal_flash_map_t *m)
{
	uint8_t *r = region_slot;
	for (uint32_t a = m->settings_addr; a + STORAGE_SLOT_SIZE <= m->settings_addr + m->settings_size;
	     a += STORAGE_SLOT_SIZE) {
		if (!rd(a, r, STORAGE_SLOT_SIZE) || storage_slot_check(r) != STORAGE_SLOT_FREE) {
			continue;
		}
		memset(r, 0xFF, STORAGE_SLOT_SIZE);
		put32(&r[0], STORAGE_SLOT_MAGIC);
		put32(&r[4], 0);		// sequence 0: any real record is newer
		r[8] = r[9] = 0;		// layout 0
		r[10] = r[11] = 0;		// no payload
		put32(&r[STORAGE_SLOT_HDR], storage_crc32(0, r, STORAGE_SLOT_HDR));
		static const uint8_t commit[4] = { 0, 0, 0, 0 };
		if (wr(a, r, STORAGE_SLOT_HDR + 4u)) {
			wr(a + STORAGE_SLOT_COMMIT, commit, sizeof(commit));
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
		storage_slot_t s = rd(a, r, STORAGE_SLOT_SIZE) ? storage_slot_check(r) : STORAGE_SLOT_OTHER;
		ring = ring || s == STORAGE_SLOT_VALID;
		other = (uint16_t)(other + (s == STORAGE_SLOT_OTHER));
	}
	ours = ring;
	// J0: erased, or our header (a torn one counts as ours-looking), and nothing after the marks
	uint8_t h[P_DATA];
	bool j0_blank = blank(m->journal_addr, STORAGE_SECTOR);
	if (!j0_blank) {
		bool hdr = rd(m->journal_addr, h, sizeof(h)) && get32(&h[0]) == J_MAGIC;
		bool valid = hdr && get32(&h[12]) == storage_crc32(0, h, 12);
		uint32_t used = P_DATA;
		if (!hdr && get32(&h[0]) == P_MAGIC) {
			// A patch header: valid when its CRC matches; torn (a cut while it was programmed): ours-looking,
			// but then where its data ends isn't known, so the rest isn't checked
			used = patch_len(m, h);
			hdr = true;
			valid = used > P_UNREADABLE;
			used = valid && used <= P_DATA + P_MAX ? used + P_BIND : STORAGE_SECTOR;
		}
		ours = ours || valid || (hdr && retired(h));
		if (!hdr || !blank(m->journal_addr + used, STORAGE_SECTOR - used)) {
			other++;
		}
	}
	// J1: a sector copy, any content, but only after our J0 header has been written at least once
	if (j0_blank && !blank(m->journal_addr + STORAGE_SECTOR, STORAGE_SECTOR)) {
		other++;
	}
	stats.foreign_slots = other;
	if (other != 0 && !ours) {
		return STORAGE_REGION_FOREIGN;
	}
	if (!ring) {
		mark(m);	// also when only J0 is ours: it isn't valid any more once its entry is retired
	}
	return STORAGE_REGION_OURS;
}

bool storage_init(void)
{
	const hal_flash_map_t *m = storage_map();

	ready = false;
	region = STORAGE_REGION_NONE;
	claim_pending = false;
	pending = false;
	started = false;
	if (m == NULL || board.flash->size == 0 || board.flash->erase_size != STORAGE_SECTOR ||
	    board.flash->write == NULL || board.flash->erase == NULL) {
		return false;
	}
	ready = true;
	storage_lock();
	region = scan_region(m);
	if (region == STORAGE_REGION_OURS) {
		journal_start(m);
	}
	storage_unlock();
	return region == STORAGE_REGION_OURS;
}

bool storage_ready(void)
{
	return ready && region == STORAGE_REGION_OURS;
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
		for (uint32_t a = m->settings_addr; ok && a < m->settings_addr + m->settings_size; a += STORAGE_SECTOR) {
			ok = er(a) && blank(a, STORAGE_SECTOR);
		}
		for (uint32_t a = m->journal_addr; ok && a < m->journal_addr + 2u * STORAGE_SECTOR; a += STORAGE_SECTOR) {
			ok = er(a) && blank(a, STORAGE_SECTOR);
		}
		if (ok) {
			region = STORAGE_REGION_OURS;
			stats.foreign_slots = 0;
			mark(m);
		}
	}
	claim_pending = false;
	storage_unlock();
	return ok;
}

static bool inside(uint32_t addr, uint32_t len, uint32_t base, uint32_t size)
{
	return size != 0 && addr >= base && len <= size && addr - base <= size - len;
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

bool storage_sector_write(uint32_t addr, const uint8_t *data)
{
	const hal_flash_map_t *m = storage_map();
	bool ok = false;

	if (!storage_ready() || !target_ok(m, addr)) {
		return refused();
	}
	storage_lock();
	if (!journal_ready(m, addr, data, STORAGE_SECTOR)) {
		storage_unlock();
		return false;
	}
	if (same(addr, data, STORAGE_SECTOR)) {
		stats.sector_skips++;
		storage_unlock();
		return true;
	}
	if (board.flash->replace != NULL) {
		// Copy on write underneath: the new sector replaces the old in one step, so the journal's copy, header and
		// the erase would only wear the flash (on NAND, 11 page programs against 2)
		ok = board.flash->replace(addr, data) && same(addr, data, STORAGE_SECTOR);
		stats.sector_writes += ok;
		if (!ok) {
			stats.errors++;
		}
		storage_unlock();
		return ok;
	}
	uint32_t crc = storage_crc32(0, data, STORAGE_SECTOR);
	uint32_t j1 = m->journal_addr + STORAGE_SECTOR;
	uint8_t h[J_HDR_LEN];
	put32(&h[0], J_MAGIC);
	put32(&h[4], addr);
	put32(&h[8], crc);
	put32(&h[12], storage_crc32(0, h, 12));
	uint32_t check;
	if (er(j1) && wr(j1, data, STORAGE_SECTOR) && flash_crc(j1, STORAGE_SECTOR, 0, &check) && check == crc &&
	    (pending = true) && er(m->journal_addr) && wr(m->journal_addr, h, sizeof(h)) &&
	    same(m->journal_addr, h, sizeof(h)) &&
	    er(addr) && wr(addr, data, STORAGE_SECTOR) && same(addr, data, STORAGE_SECTOR) && journal_retire(m)) {
		stats.sector_writes++;
		ok = true;
	}
	storage_unlock();
	return ok;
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

bool storage_write(uint32_t addr, const void *buf, uint32_t len)
{
	const hal_flash_map_t *m = storage_map();
	const uint8_t *p = buf;

	if (!storage_ready()) {
		return refused();
	}
	if (len == 0 || addr + len < addr || addr + len > board.flash->size) {
		return len == 0;
	}
	storage_lock();
	uint8_t *b = journal_ready(m, addr, p, len) ? storage_buffer_acquire() : NULL;
	bool ok = b != NULL;
	if (ok && p != NULL && len <= P_MAX) {
		// One transaction for the one or two sectors it touches (above)
		if (same(addr, p, len)) {
			stats.sector_skips++;
		} else if (!patch_targets_ok(m, addr, len)) {
			ok = false;
		} else {
			uint8_t h[P_DATA];
			memset(b, 0xFF, P_DATA);
			put32(&b[0], P_MAGIC);
			put32(&b[4], addr);
			put32(&b[8], len);
			put32(&b[12], storage_crc32(storage_crc32(0, b, 12), p, len));
			memcpy(b + P_DATA, p, len);
			memcpy(h, b, P_DATA);
			pending = true;
			ok = er(m->journal_addr) && wr(m->journal_addr, b, P_DATA + len) &&
			     same(m->journal_addr, b, P_DATA + len) && patch_finish(m, h, b, STORAGE_SECTOR);
		}
		len = 0;
	}
	while (ok && len > 0) {
		uint32_t base = addr & ~(STORAGE_SECTOR - 1u);
		uint32_t off = addr - base;
		uint32_t n = STORAGE_SECTOR - off < len ? STORAGE_SECTOR - off : len;
		ok = rd(base, b, STORAGE_SECTOR);
		if (ok) {
			if (p != NULL) {
				memcpy(b + off, p, n);
				p += n;
			} else {
				memset(b + off, 0xFF, n);
			}
			ok = storage_sector_write(base, b);
		}
		addr += n;
		len -= n;
	}
	if (b != NULL) {
		storage_buffer_release();
	}
	storage_unlock();
	return ok;
}

storage_native_t storage_native_erase(void)
{
	const hal_flash_map_t *m = storage_map();
	// a map without a native area (a small chip's): nothing there to empty, so a factory reset goes on
	if (storage_ready() && m != NULL && m->native_size == 0) {
		return STORAGE_NATIVE_BLANK;
	}
	if (!storage_ready() || m == NULL || (m->native_addr % STORAGE_SECTOR) != 0 ||
	    (m->native_size % STORAGE_SECTOR) != 0 || m->native_addr + m->native_size > board.flash->size) {
		return STORAGE_NATIVE_FAILED;
	}
	storage_native_t r = STORAGE_NATIVE_FAILED;
	uint8_t h[4];
	storage_lock();
	if (!journal_ready(m, m->native_addr, NULL, 0) || !rd(m->native_addr, h, sizeof(h))) {
		goto out;
	}
	if (get32(h) != STORAGE_NATIVE_MAGIC) {
		r = blank(m->native_addr, m->native_size) ? STORAGE_NATIVE_BLANK : STORAGE_NATIVE_FOREIGN;
		goto out;
	}
	for (uint32_t a = m->native_addr + m->native_size; a > m->native_addr; ) {
		a -= STORAGE_SECTOR;		// from the end: the header sector last
		if (!blank(a, STORAGE_SECTOR) && !er(a)) {
			goto out;
		}
	}
	r = blank(m->native_addr, STORAGE_SECTOR) ? STORAGE_NATIVE_ERASED : STORAGE_NATIVE_FAILED;
out:
	storage_unlock();
	return r;
}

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
	s->pending = pending;
	s->claim_pending = claim_pending;
	s->range_foreign = storage_range_foreign();
}
