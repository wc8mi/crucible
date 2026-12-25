// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// NOR-like 4 KB sectors over NAND (nand_sectors.h, docs/spec/nand-sectors.md).
//
// A record is the content of one sector at one moment: two pages (half 0, half 1), or for an erased sector a page that
// names it and a page that says it is erased. Every page carries META_LEN bytes in its spare area at META_COL:
//   0  u32 sequence number (one per record, both halves the same; it only grows)
//   4  u16 logical sector     6  u8 half (0, 1)     7  u8 kind (KIND_DATA, KIND_ERASED)
//   8  u32 CRC-32 of the page's 2048 data bytes
//   12 u32 CRC-32 of META_MAGIC and bytes 0-11: a page whose spare area doesn't check isn't ours
// Pages are written in one stream: one open block at a time, filled in page order, every record numbered after the
// last. So blocks ordered by their first sequence number, pages in page order, are records oldest first, and a
// sector's current record is the last complete one seen. Nothing is ever overwritten in place: a rewrite programs a
// new record and only then moves the map, and a block is erased only once nothing current is left in it.
//
// The page a power cut stopped may read whole at one start and torn at the next, until its block is erased. So the last
// record of a session is not trusted: a record is finished only when something written after it shows that. The mount
// writes the unfinished ones again into a fresh block, between a START mark and two SEAL marks, before it erases
// anything that could hold the content they replaced (the start step, below).
#include <string.h>
#include "nand_sectors.h"

#define P		NAND_SECTORS_PAGE
#define META_SPARE	8u		// offset in the spare area: bytes 0-7 stay erased (the factory bad-block mark is
					// byte 0; a stock firmware keeps its own block marks at bytes 4-5)
#define META_COL	(P + META_SPARE)
#define META_LEN	16u
#define META_MAGIC	0x314C534Eu	// "NSL1"
#define KIND_DATA	0x5Du
#define KIND_ERASED	0xE5u

// Marks: one page each, tagged as the erase record of a sector no region has, so a release without them skips them
#define MARK_START	0xFFFEu		// page 0 of a block the start step fills. Its data CRC field holds the sequence
					// number of the oldest start block this one replaces, or its own if none
#define MARK_SEAL	0xFFFDu		// two of them after the copies: the start step is complete
#define SEALS		2u

// map entries: the record's first page in the region, or the page that says the sector is erased with ERASED_BIT. NONE
// for a sector never written
#define NONE		0xFFFFu
#define ERASED_BIT	0x8000u
#define PAGE_MASK	0x7FFFu

// Block flags
#define F_BAD		0x01u	// bad: never touched
#define F_RETIRE	0x02u	// a program in it failed: emptied first, then retired
#define F_CLEAN		0x04u	// erased this session and nothing written since
#define F_OURS		0x08u	// the mount found records of ours in it
#define F_SKIP		0x10u	// mount: a start step that was cut before its seals, its records don't count
#define F_FOREIGN	0x20u	// holds data the layer didn't write: never touched
#define F_HOLD		0x40u	// mount: may hold the only finished copy of a sector, not erased before the seals
#define F_LIST		0x80u	// mount: its last record (or a whole start block) may be unfinished

#define CHUNK		NAND_SECTORS_CHUNK
#define ATTEMPTS	3u
// Static wear leveling: after this many blocks opened, the block holding the oldest data is emptied into the stream,
// so blocks full of data that never changes (a codeplug) take their turn too. Costs at most one block's copy per
// LEVEL_EVERY blocks written
#define LEVEL_EVERY	16u

typedef struct {
	uint32_t seq;
	uint16_t sector;
	uint8_t half;
	uint8_t kind;
	uint32_t dcrc;
} meta_t;

typedef enum { META_BLANK, META_VALID, META_INVALID } meta_state_t;

// CRC-32 (IEEE 802.3, reflected), four bits at a time: a 64-byte table instead of 1 KB, still fast enough for a
// page per millisecond
static const uint32_t crc_nibble[16] = {
	0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
	0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu, 0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
};

uint32_t nand_sectors_crc(uint32_t crc, const void *buf, uint32_t len)
{
	const uint8_t *p = buf;
	while (len-- > 0) {
		crc ^= *p++;
		crc = (crc >> 4) ^ crc_nibble[crc & 15u];
		crc = (crc >> 4) ^ crc_nibble[crc & 15u];
	}
	return crc;
}

uint32_t nand_sectors_crc_ff(uint32_t crc, uint32_t len)
{
	static const uint8_t ff[16] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
					0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	while (len > 0) {
		uint32_t n = len < sizeof(ff) ? len : sizeof(ff);
		crc = nand_sectors_crc(crc, ff, n);
		len -= n;
	}
	return crc;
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

static uint32_t meta_crc(const uint8_t *b)
{
	uint8_t magic[4];
	put32(magic, META_MAGIC);
	return ~nand_sectors_crc(nand_sectors_crc(~0u, magic, 4), b, 12);
}

static void meta_encode(const meta_t *m, uint8_t b[META_LEN])
{
	put32(&b[0], m->seq);
	b[4] = (uint8_t)m->sector;
	b[5] = (uint8_t)(m->sector >> 8);
	b[6] = m->half;
	b[7] = m->kind;
	put32(&b[8], m->dcrc);
	put32(&b[12], meta_crc(b));
}

static uint32_t ppb(const nand_sectors_t *ns)
{
	return ns->dev->pages_per_block;
}

static bool excluded(const nand_sectors_t *ns, uint32_t page)
{
	for (unsigned i = 0; i < ns->excluded_count; i++) {
		if (ns->excluded[i] == page) {
			return true;
		}
	}
	return false;
}

static void busy(const nand_sectors_t *ns)
{
	if (ns->dev->busy != NULL) {
		ns->dev->busy(ns->dev->ctx);
	}
}

static meta_state_t read_meta(nand_sectors_t *ns, uint32_t page, meta_t *m)
{
	uint8_t b[META_LEN];
	if (!ns->dev->read(ns->dev->ctx, page, META_COL, b, sizeof(b))) {
		return META_INVALID;		// ECC couldn't correct it: torn or worn
	}
	bool blank = true;
	for (unsigned i = 0; i < sizeof(b) && blank; i++) {
		blank = b[i] == 0xFF;
	}
	if (blank) {
		return META_BLANK;
	}
	if (get32(&b[12]) != meta_crc(b) || (b[7] != KIND_DATA && b[7] != KIND_ERASED) || b[6] > 1) {
		return META_INVALID;
	}
	m->seq = get32(&b[0]);
	m->sector = (uint16_t)(b[4] | (b[5] << 8));
	m->half = b[6];
	m->kind = b[7];
	m->dcrc = get32(&b[8]);
	return META_VALID;
}

// CRC-32 of a page's data as the chip reads it now
static bool page_crc(nand_sectors_t *ns, uint32_t page, uint32_t *out)
{
	uint8_t *c = ns->chunk;
	uint32_t crc = ~0u;
	for (uint32_t col = 0; col < P; col += CHUNK) {
		if (!ns->dev->read(ns->dev->ctx, page, (uint16_t)col, c, CHUNK)) {
			return false;
		}
		crc = nand_sectors_crc(crc, c, CHUNK);
	}
	*out = ~crc;
	return true;
}

static bool is_data(uint16_t e)
{
	return e != NONE && (e & ERASED_BIT) == 0;
}

static uint32_t entry_page(uint16_t e)
{
	return e & PAGE_MASK;
}

// Pages the record takes when it is moved. A one-page erase record of an earlier release gets its second page then
static uint8_t entry_pages(uint16_t e)
{
	return e == NONE ? 0 : 2;
}

// --- Blocks ---

static bool usable(const nand_sectors_t *ns, uint16_t b)
{
	return (ns->flags[b] & (F_BAD | F_RETIRE | F_FOREIGN)) == 0;
}

static bool is_free(const nand_sectors_t *ns, uint16_t b)
{
	return usable(ns, b) && ns->live[b] == 0 && b != ns->open && (ns->flags[b] & F_HOLD) == 0;
}

static uint16_t free_blocks(const nand_sectors_t *ns)
{
	uint16_t n = 0;
	for (uint16_t b = 0; b < ns->dev->blocks; b++) {
		n = (uint16_t)(n + is_free(ns, b));
	}
	return n;
}

static void retire(nand_sectors_t *ns, uint16_t b)
{
	ns->dev->mark_bad(ns->dev->ctx, b);
	ns->flags[b] = F_BAD;
	ns->stats.retired++;
}

// --- Foreign data ---
//
// The region may hold data someone else wrote (a firmware that used these blocks). The layer never erases it: before
// a block that isn't known to be ours is erased, its first and last pages are looked at. Stock firmware writes with
// the chip's ECC on, so its pages read back clean; a page of ours cut by a power cut or a torn erase reads back
// uncorrectable, blank or as a valid record.

typedef enum { BLOCK_BLANK, BLOCK_OURS, BLOCK_TORN, BLOCK_FOREIGN } block_kind_t;
typedef enum { PAGE_BLANK, PAGE_OURS, PAGE_UNREADABLE, PAGE_OTHER } page_kind_t;

static page_kind_t page_kind(nand_sectors_t *ns, uint32_t page)
{
	meta_t m;
	meta_state_t st = read_meta(ns, page, &m);
	if (st == META_VALID) {
		return PAGE_OURS;
	}
	// The whole page, data and spare area, must be erased to count as blank, but for the device's factory mark
	const uint8_t *mark = ns->dev->factory_mark;
	uint32_t mark_len = mark != NULL ? ns->dev->factory_mark_len : 0u;
	uint8_t *c = ns->chunk;
	uint32_t end = P + ns->dev->spare_size;
	for (uint32_t col = 0; col < end; col += CHUNK) {
		uint32_t n = end - col < CHUNK ? end - col : CHUNK;
		if (!ns->dev->read(ns->dev->ctx, page, (uint16_t)col, c, n)) {
			return PAGE_UNREADABLE;
		}
		for (uint32_t i = 0; i < n; i++) {
			uint32_t at = col + i;
			if (c[i] != 0xFFu && !(at < mark_len && c[i] == mark[at])) {
				return PAGE_OTHER;
			}
		}
	}
	return st == META_INVALID ? PAGE_UNREADABLE : PAGE_BLANK;
}

// The layer erases every block itself before it programs the first page, so a valid record on page 0 or page 1
// means the block is ours (page 0 may be one of ours that read back wrong). Otherwise a readable, programmed first or
// last page without our spare area is someone else's. An unreadable page is what a power cut leaves of ours
static block_kind_t block_kind(nand_sectors_t *ns, uint16_t b)
{
	uint32_t first = (uint32_t)b * ppb(ns);
	page_kind_t k0 = page_kind(ns, first);
	meta_t m;
	if (k0 == PAGE_OURS || read_meta(ns, first + 1u, &m) == META_VALID) {
		return BLOCK_OURS;
	}
	page_kind_t kl = page_kind(ns, first + ppb(ns) - 1u);
	if (k0 == PAGE_OTHER || kl == PAGE_OTHER) {
		return BLOCK_FOREIGN;
	}
	if (kl == PAGE_OURS) {
		return BLOCK_OURS;
	}
	return k0 == PAGE_BLANK && kl == PAGE_BLANK ? BLOCK_BLANK : BLOCK_TORN;
}

static void found_foreign(nand_sectors_t *ns, uint16_t b)
{
	if (ns->stats.foreign == 0) {
		ns->stats.foreign_block = b;
	}
	ns->stats.foreign++;
	ns->flags[b] |= F_FOREIGN;
}

// Erase a block that holds nothing current
static void release(nand_sectors_t *ns, uint16_t b)
{
	if (ns->flags[b] & F_RETIRE) {
		retire(ns, b);
		return;
	}
	nand_result_t r = ns->dev->erase(ns->dev->ctx, b);
	ns->stats.erases++;
	if (r == NAND_OK) {
		ns->flags[b] = F_CLEAN;
	} else if (r == NAND_FAILED) {
		retire(ns, b);
	} else {
		ns->stats.errors++;
		ns->flags[b] &= (uint8_t)~F_CLEAN;	// erased again when it's next used
	}
}

// Open the next free block after the last one (wear goes round the region), erased unless it is already
static bool open_block(nand_sectors_t *ns)
{
	uint16_t blocks = ns->dev->blocks;
	for (uint16_t i = 1; i <= blocks; i++) {
		uint16_t b = (uint16_t)((ns->rotor + i) % blocks);
		if (!is_free(ns, b)) {
			continue;
		}
		if (!(ns->flags[b] & F_CLEAN)) {
			// Checked again just before the erase, so a block can't be lost to a read error at the mount
			if (!(ns->flags[b] & F_OURS) && block_kind(ns, b) == BLOCK_FOREIGN) {
				found_foreign(ns, b);
				continue;
			}
			release(ns, b);
			if (!(ns->flags[b] & F_CLEAN)) {
				continue;
			}
		}
		ns->flags[b] &= (uint8_t)~F_CLEAN;
		ns->rotor = b;
		ns->open = b;
		ns->next = 0;
		ns->order[b] = ns->seq;
		ns->opened++;
		return true;
	}
	return false;
}

static void close_block(nand_sectors_t *ns)
{
	ns->open = NONE;
}

// The old record of sector s gives way to the new one: map and live counts
static void commit(nand_sectors_t *ns, uint16_t s, uint16_t entry)
{
	uint16_t old = ns->map[s];
	if (old != NONE) {
		ns->live[entry_page(old) / ppb(ns)] = (uint8_t)(ns->live[entry_page(old) / ppb(ns)] - entry_pages(old));
	}
	ns->map[s] = entry;
	ns->live[entry_page(entry) / ppb(ns)] = (uint8_t)(ns->live[entry_page(entry) / ppb(ns)] + entry_pages(entry));
}

// Program one page of a record and read it back: the spare area exactly, the data by its CRC (unless it's an erase
// record). NAND_FAILED from the chip retires the block; a page that reads back wrong is only skipped
static nand_result_t put_page(nand_sectors_t *ns, uint32_t page, uint32_t src, const nand_chunk_t *data,
			      const meta_t *m)
{
	uint8_t b[META_LEN], back[META_LEN];
	nand_chunk_t c[2];
	unsigned n = 0;
	meta_encode(m, b);
	if (data != NULL) {
		c[n++] = *data;
	}
	c[n].column = META_COL;
	c[n].len = META_LEN;
	c[n].data = b;
	n++;
	nand_result_t r = ns->dev->program(ns->dev->ctx, page, src, c, n);
	if (r != NAND_OK) {
		ns->stats.errors++;
		return r;
	}
	uint32_t crc;
	if (!ns->dev->read(ns->dev->ctx, page, META_COL, back, sizeof(back)) || memcmp(b, back, sizeof(b)) != 0 ||
	    (m->kind == KIND_DATA && (!page_crc(ns, page, &crc) || crc != m->dcrc))) {
		ns->stats.verify_fails++;
		ns->stats.errors++;
		return NAND_ERROR;
	}
	return NAND_OK;
}

static bool room(nand_sectors_t *ns, uint16_t pages, bool collect);

// A program in the open block went wrong. The block takes no more pages: the page may have been left looking blank,
// and the mount stops reading a block at its first blank page. If the chip said the program failed, the block is
// emptied and retired
static void failed(nand_sectors_t *ns, nand_result_t r)
{
	uint16_t b = ns->open;
	if (r == NAND_FAILED) {
		ns->flags[b] |= F_RETIRE;
	}
	close_block(ns);
	// A first page that went wrong would make the block look foreign to the next mount (programmed, maybe readable,
	// without a valid spare area). Nothing else is in the block yet: erase it (or retire it) now
	if (ns->next == 0) {
		release(ns, b);
	}
}

// The two pages of an erase record for sector s. The first one names the sector: if the power fails in the second, the
// next start still knows which sector is in question
static void erase_record(meta_t m[2], uint16_t s)
{
	m[0] = (meta_t){ .sector = s, .kind = KIND_DATA, .dcrc = ~nand_sectors_crc_ff(~0u, P) };
	m[1] = m[0];
	m[1].kind = KIND_ERASED;
}

// Program the two pages of a record of sector s in the open block, their data copied inside the chip from src, and make
// it the current one
static bool put_pair(nand_sectors_t *ns, uint16_t s, uint32_t src, meta_t m[2])
{
	uint32_t dst = ns->open * ppb(ns) + ns->next;
	uint32_t seq = ns->seq++;
	for (uint8_t i = 0; i < 2; i++) {
		m[i].seq = seq;
		nand_result_t r = put_page(ns, dst + i, src == NAND_SECTORS_NO_PAGE ? src : src + i, NULL, &m[i]);
		if (r != NAND_OK) {
			failed(ns, r);
			return false;
		}
	}
	ns->next = (uint16_t)(ns->next + 2u);
	commit(ns, s, (uint16_t)(m[1].kind == KIND_ERASED ? (dst + 1u) | ERASED_BIT : dst));
	return true;
}

// Write the current record of sector s again in the open block under a new sequence number
static bool move_record(nand_sectors_t *ns, uint16_t s, unsigned attempts)
{
	uint16_t e = ns->map[s];
	uint32_t src = is_data(e) ? entry_page(e) : NAND_SECTORS_NO_PAGE;
	meta_t m[2];
	if (!is_data(e)) {
		erase_record(m, s);
	} else if (read_meta(ns, src, &m[0]) != META_VALID || read_meta(ns, src + 1u, &m[1]) != META_VALID) {
		ns->stats.errors++;
		return false;
	}
	while (attempts-- > 0) {
		if (!room(ns, 2, false)) {
			return false;
		}
		if (put_pair(ns, s, src, m)) {
			ns->stats.gc_copies++;
			return true;
		}
	}
	return false;
}

// Move every current record out of block v
static bool empty(nand_sectors_t *ns, uint16_t v, unsigned attempts)
{
	uint32_t first = v * ppb(ns);
	for (uint32_t p = 0; p < ppb(ns) && ns->live[v] > 0; p++) {
		busy(ns);
		meta_t m;
		meta_state_t st = read_meta(ns, first + p, &m);
		if (st == META_BLANK) {
			break;
		}
		if (st != META_VALID || m.sector >= ns->sectors || m.half != 0) {
			continue;
		}
		uint16_t e = ns->map[m.sector];
		if (e == NONE || entry_page(e) != first + p) {
			continue;		// superseded
		}
		if (!move_record(ns, m.sector, attempts)) {
			return false;
		}
	}
	return ns->live[v] == 0;
}

// Empty block v, then erase it
static bool evacuate(nand_sectors_t *ns, uint16_t v)
{
	if (!empty(ns, v, ATTEMPTS)) {
		return false;
	}
	release(ns, v);
	ns->stats.gc_blocks++;
	return true;
}

// Garbage collection: while too few blocks are free, empty the block with the fewest current pages (a block marked
// for retirement first)
static void collect(nand_sectors_t *ns)
{
	while (free_blocks(ns) <= NAND_SECTORS_RESERVE) {
		busy(ns);
		uint16_t v = NONE;
		for (uint16_t b = 0; b < ns->dev->blocks; b++) {
			if (b == ns->open || (ns->flags[b] & F_BAD)) {
				continue;
			}
			bool retiring = (ns->flags[b] & F_RETIRE) != 0;
			if (ns->live[b] == 0) {
				if (retiring) {
					retire(ns, b);
				}
				continue;
			}
			if (v != NONE && (ns->flags[v] & F_RETIRE)) {
				continue;		// a block to retire goes first
			}
			if (v == NONE || retiring || ns->live[b] < ns->live[v]) {
				v = b;
			}
		}
		if (v == NONE || (!(ns->flags[v] & F_RETIRE) && ns->live[v] >= ppb(ns)) || !evacuate(ns, v)) {
			return;			// nothing to gain, or the copy failed: the writes use what is left
		}
	}
}

// Static wear leveling (LEVEL_EVERY)
static void level(nand_sectors_t *ns)
{
	if ((uint16_t)(ns->opened - ns->leveled) < LEVEL_EVERY) {
		return;
	}
	ns->leveled = ns->opened;
	uint16_t v = NONE;
	for (uint16_t b = 0; b < ns->dev->blocks; b++) {
		if (b != ns->open && usable(ns, b) && ns->live[b] > 0 && (v == NONE || ns->order[b] < ns->order[v])) {
			v = b;
		}
	}
	if (v != NONE && evacuate(ns, v)) {
		ns->stats.leveled++;
	}
}

// pages free pages in the open block: a new block when it hasn't, after garbage collection if allowed
static bool room(nand_sectors_t *ns, uint16_t pages, bool may_collect)
{
	if (ns->unsettled) {
		return false;			// the mount could not finish an earlier write: nothing may be erased
	}
	// A save leaves a block free: the start step after a power cut needs one
	unsigned spare = may_collect ? 1u : 0u;
	bool fits = ns->open != NONE && ns->next + pages <= ppb(ns);
	if (fits && free_blocks(ns) >= spare) {
		return true;
	}
	if (!fits) {
		close_block(ns);
	}
	if (may_collect) {
		collect(ns);
		level(ns);
		if (ns->open != NONE && ns->next + pages <= ppb(ns)) {
			return free_blocks(ns) >= spare;	// room left after the collection's copies
		}
		close_block(ns);
	}
	return free_blocks(ns) > spare && open_block(ns);
}

// --- Mount ---

// The block next to b in age among those with records of ours, by first sequence number: the next newer one, or the
// next older one. b NONE starts at the oldest or the newest. NONE at the end
static uint16_t next_block(const nand_sectors_t *ns, uint16_t b, bool newer)
{
	uint16_t best = NONE;
	for (uint16_t i = 0; i < ns->dev->blocks; i++) {
		if (!(ns->flags[i] & F_OURS) || i == b) {
			continue;
		}
		// Two blocks can show the same number (a cut page can hide it from the mount that gave it out again)
		bool after = b == NONE || (ns->order[i] == ns->order[b] ? i > b : ns->order[i] > ns->order[b]) == newer;
		if (after && (best == NONE ||
			      (ns->order[i] == ns->order[best] ? i < best : ns->order[i] < ns->order[best]) == newer)) {
			best = i;
		}
	}
	return best;
}

// Is entry e of the map a later record than the one that starts at page?
static bool later(const nand_sectors_t *ns, uint16_t e, uint32_t page)
{
	if (e == NONE) {
		return false;
	}
	uint32_t eb = entry_page(e) / ppb(ns), pb = page / ppb(ns);
	return eb == pb ? entry_page(e) > page + 1u : ns->order[eb] > ns->order[pb];
}

static bool start_mark(nand_sectors_t *ns, uint16_t b, meta_t *m)
{
	return read_meta(ns, b * ppb(ns), m) == META_VALID && m->kind == KIND_ERASED && m->sector == MARK_START;
}

// The part of a block that may be unfinished: its last record, whose first page is returned (NONE: no record). A
// start block nothing was saved to since is taken whole, from page 1: *seals is then how many seals it shows
// (otherwise NONE)
static uint16_t tail(nand_sectors_t *ns, uint16_t b, uint16_t *seals)
{
	meta_t m;
	bool start = start_mark(ns, b, &m), saved = false;
	uint16_t at = NONE, n = 0;
	uint32_t seq = 0;
	busy(ns);
	for (uint16_t p = 0; p < ppb(ns); p++) {
		meta_state_t st = read_meta(ns, b * ppb(ns) + p, &m);
		ns->stats.mount_reads++;
		if (st == META_BLANK) {
			break;
		}
		if (st != META_VALID || m.half != 0) {
			continue;
		}
		if (m.sector == MARK_SEAL) {
			n++;
		} else if (m.sector < ns->sectors) {
			saved = saved || n > 0;
			if (at == NONE || m.seq != seq) {
				at = p;
				seq = m.seq;
			}
		}
	}
	start = start && !saved;
	*seals = start ? n : NONE;
	return start ? 1u : at;
}

// Each block's first sequence number (bad blocks were found before), and the start blocks whose records don't count.
// True if the region has a start block
static bool mount_order(nand_sectors_t *ns)
{
	bool any = false;
	for (uint16_t b = 0; b < ns->dev->blocks; b++) {
		ns->flags[b] &= (uint8_t)~(F_OURS | F_SKIP | F_HOLD | F_LIST);
		ns->order[b] = 0xFFFFFFFFu;
		if (ns->flags[b] & F_BAD) {
			continue;
		}
		busy(ns);
		for (uint32_t p = 0; p < ppb(ns); p++) {
			meta_t m;
			meta_state_t st = read_meta(ns, b * ppb(ns) + p, &m);
			ns->stats.mount_reads++;
			if (st == META_BLANK) {
				break;
			}
			if (st == META_VALID) {
				ns->order[b] = m.seq;
				ns->flags[b] |= F_OURS;
				break;
			}
		}
	}
	// The newest first: a start block that a later one replaced has no say in what its own mark replaces
	for (uint16_t b = next_block(ns, NONE, false); b != NONE; b = next_block(ns, b, false)) {
		meta_t m;
		uint16_t seals;
		if (!start_mark(ns, b, &m)) {
			continue;
		}
		any = true;
		uint32_t from = m.dcrc;
		tail(ns, b, &seals);
		if (ns->flags[b] & F_SKIP) {
			seals = 0;
		} else if (seals == 0) {
			ns->flags[b] |= F_SKIP;
		}
		// Between the oldest start block it replaces and itself there are only start blocks. One that shows no
		// START mark there was being erased when the power failed. Once this one shows a seal, it holds everything
		// the others do
		for (uint16_t i = 0; i < ns->dev->blocks; i++) {
			if ((ns->flags[i] & F_OURS) && ns->order[i] >= from && ns->order[i] < ns->order[b] &&
			    (seals != 0 || !start_mark(ns, i, &m))) {
				ns->flags[i] |= F_SKIP;
			}
		}
	}
	return any;
}

// Mark (F_LIST) the blocks whose tail may be unfinished: the start blocks at the end of the stream and the block before
// them. A start block with both seals ends that: the second was begun after the first had worked, so what it holds is
// finished, and so is all before it. all: every block, for a region without a start block, which an earlier release may
// have written (it left an unfinished record at the end of any block). True if there are any. *from is the oldest of the
// start blocks' numbers
static bool mount_list(nand_sectors_t *ns, bool all, uint32_t *from)
{
	bool any = false;
	for (uint16_t b = next_block(ns, NONE, false); b != NONE; b = next_block(ns, b, false)) {
		meta_t m;
		uint16_t seals;
		if (ns->flags[b] & F_SKIP) {
			if (start_mark(ns, b, &m)) {
				tail(ns, b, &seals);
				*from = ns->order[b];
				ns->flags[b] |= seals != 0 && !(ns->flags[b] & F_LIST) ? F_HOLD : 0;
				any = true;
			}
			continue;
		}
		uint16_t at = tail(ns, b, &seals);
		if (seals != NONE) {
			if (seals >= SEALS) {
				// Finished, and nothing was saved after it. Not replaced either: a start block after it can show
				// the same number (next_block)
				*from += *from == ns->order[b];
				break;
			}
			*from = ns->order[b];
			ns->flags[b] |= F_LIST | F_HOLD;
			any = true;
		} else {
			if (at != NONE) {
				// Its last record may be finished, and the write cut after it not show: held as well
				ns->flags[b] |= all ? F_LIST : F_LIST | F_HOLD;
				any = true;
			}
			if (!all) {
				break;
			}
		}
	}
	return any;
}

// The map from the pages' tags. finished: without what mount_list marked
static void mount_scan(nand_sectors_t *ns, bool finished)
{
	uint32_t max_seq = 0;
	bool any = false;

	for (uint16_t s = 0; s < ns->sectors; s++) {
		ns->map[s] = NONE;
	}
	memset(ns->live, 0, ns->dev->blocks);
	// The blocks oldest first, each page in order: a complete record replaces what the map had for its sector
	for (uint16_t b = next_block(ns, NONE, true); b != NONE; b = next_block(ns, b, true)) {
		uint16_t seals, end = finished && (ns->flags[b] & F_LIST) ? tail(ns, b, &seals) : NONE;
		busy(ns);
		ns->rotor = b;		// the newest block: allocation goes on after it
		uint32_t first = b * ppb(ns);
		for (uint32_t p = 0; p < ppb(ns); p++) {
			meta_t m, m1;
			meta_state_t st = read_meta(ns, first + p, &m);
			ns->stats.mount_reads++;
			if (st == META_BLANK) {
				break;
			}
			if (st != META_VALID) {
				continue;
			}
			if (!any || (int32_t)(m.seq - max_seq) > 0) {
				max_seq = m.seq;
				any = true;
			}
			if (excluded(ns, first + p) || m.sector >= ns->sectors || m.half != 0 || p >= end ||
			    (ns->flags[b] & F_SKIP)) {
				continue;
			}
			if (m.kind == KIND_ERASED) {
				// Kept even if no older record shows: one may be in a block whose erase was cut
				ns->map[m.sector] = (uint16_t)((first + p) | ERASED_BIT);
				continue;
			}
			if (p + 1 >= ppb(ns) || excluded(ns, first + p + 1)) {
				continue;
			}
			meta_state_t st1 = read_meta(ns, first + p + 1, &m1);
			ns->stats.mount_reads++;
			if (st1 == META_VALID && m1.seq == m.seq && m1.sector == m.sector && m1.half == 1 &&
			    m1.kind == KIND_DATA) {
				ns->map[m.sector] = (uint16_t)(first + p);
				p++;
			}
		}
	}
	ns->seq = any ? max_seq + 1u : 1u;
	for (uint16_t s = 0; s < ns->sectors; s++) {
		uint16_t e = ns->map[s];
		if (e != NONE) {
			ns->live[entry_page(e) / ppb(ns)] = (uint8_t)(ns->live[entry_page(e) / ppb(ns)] + entry_pages(e));
		}
	}
}

// Does a data page read back as it was written?
static bool page_whole(nand_sectors_t *ns, uint32_t page)
{
	uint32_t crc;
	meta_t m;
	return read_meta(ns, page, &m) == META_VALID && page_crc(ns, page, &crc) && crc == m.dcrc;
}

// Every current data record read whole: a page whose data doesn't match its CRC was torn by a power cut while it
// was programmed (or has decayed). It is set aside and the scan runs again, so the record before it counts. True if
// one was found
static bool mount_verify(nand_sectors_t *ns)
{
	for (uint16_t s = 0; s < ns->sectors; s++) {
		uint16_t e = ns->map[s];
		if (!is_data(e)) {
			continue;
		}
		busy(ns);
		for (uint32_t h = 0; h < 2; h++) {
			if (!page_whole(ns, entry_page(e) + h)) {
				if (ns->excluded_count >= NAND_SECTORS_EXCLUDE) {
					return false;	// more than a power cut leaves: take the map as it is
				}
				ns->excluded[ns->excluded_count++] = (uint16_t)(entry_page(e) + h);
				ns->stats.torn++;
				return true;
			}
		}
	}
	return false;
}

// One mark in the open block
static bool put_mark(nand_sectors_t *ns, uint16_t mark, uint32_t value)
{
	meta_t m = { .seq = ns->seq++, .sector = mark, .kind = KIND_ERASED, .dcrc = value };
	nand_result_t r = put_page(ns, ns->open * ppb(ns) + ns->next, NAND_SECTORS_NO_PAGE, NULL, &m);
	if (r != NAND_OK) {
		failed(ns, r);
		return false;
	}
	ns->next++;
	return true;
}

// Write every sector named in what mount_list marked again, as the map has it: the new content if it reads whole now,
// else the old. False if the open block failed or they don't fit in it. count: nothing is written, only whether they fit
// in a new block
static bool copy_listed(nand_sectors_t *ns, bool count)
{
	uint32_t next = 1;		// after the START mark
	for (uint16_t b = next_block(ns, NONE, false); b != NONE; b = next_block(ns, b, false)) {
		uint16_t seals, other;
		if ((ns->flags[b] & (F_LIST | F_SKIP)) != F_LIST) {
			continue;
		}
		for (uint32_t p = tail(ns, b, &seals); p < ppb(ns); p++) {
			meta_t m;
			uint32_t page = b * ppb(ns) + p;
			meta_state_t st = read_meta(ns, page, &m);
			if (st == META_BLANK) {
				break;
			}
			if (st != META_VALID || m.half != 0 || m.sector >= ns->sectors) {
				continue;
			}
			uint16_t e = ns->map[m.sector];
			if (later(ns, e, page) ||
			    (is_data(e) && !(page_whole(ns, entry_page(e)) && page_whole(ns, entry_page(e) + 1u)))) {
				continue;		// copied or replaced already, or worn: it stays where it is
			}
			uint32_t eb = entry_page(e) / ppb(ns);
			if (count && e != NONE && entry_page(e) != page && (ns->flags[eb] & (F_LIST | F_SKIP)) == F_LIST &&
			    entry_page(e) % ppb(ns) >= tail(ns, (uint16_t)eb, &other)) {
				continue;		// this one reads torn: the sector is counted where the map has it
			}
			next = count ? next + 2u : ns->next + 2u;
			if (next + SEALS > ppb(ns)) {
				return false;
			}
			if (!count && !move_record(ns, m.sector, 1) && ns->open == NONE) {
				return false;
			}
		}
		if (seals != NONE && seals != 0) {
			break;		// its copies were all written before the seal: nothing older is unfinished
		}
	}
	return true;
}

// Garbage collection as part of the start step: while too few blocks are free, the block with the fewest current pages
// moves in too, as far as the open block has room. False if the open block failed
static bool make_free(nand_sectors_t *ns)
{
	for (;;) {
		uint16_t v = NONE, spare = 0;
		for (uint16_t b = 0; b < ns->dev->blocks; b++) {
			if (b == ns->open || !usable(ns, b)) {
				continue;
			}
			if (ns->live[b] == 0) {
				spare++;	// held or not: it is free after the seals
			} else if (v == NONE || ns->live[b] < ns->live[v]) {
				v = b;
			}
		}
		if (spare > NAND_SECTORS_RESERVE || v == NONE || ns->next + ns->live[v] + SEALS > ppb(ns) ||
		    !empty(ns, v, 1)) {
			return ns->open != NONE;
		}
	}
}

// The start step: the records that may be unfinished, written again in a block of their own. Until its first seal
// shows, the next mount ignores that block and does the step again from the same records. False if no block took it.
// Its START mark says that it replaces whole blocks, so it is not begun unless all their records fit
static bool start_step(nand_sectors_t *ns, uint32_t from)
{
	if (!copy_listed(ns, true)) {
		return false;
	}
	for (unsigned attempt = 0; attempt < ATTEMPTS && open_block(ns); attempt++) {
		uint16_t b = ns->open;
		if (!put_mark(ns, MARK_START, from != 0 ? from : ns->seq)) {
			continue;
		}
		if (copy_listed(ns, false) && make_free(ns) && put_mark(ns, MARK_SEAL, 0) && put_mark(ns, MARK_SEAL, 0)) {
			for (b = 0; b < ns->dev->blocks; b++) {
				ns->flags[b] &= (uint8_t)~(F_HOLD | F_LIST);
			}
			return true;
		}
		// The map may point into this block now: the next attempt copies from it
		ns->flags[b] |= F_OURS | F_LIST;
		from = from != 0 ? from : ns->order[b];
	}
	return false;
}

// The map as it reads now, a torn record giving way to the one before it
static void mount_map(nand_sectors_t *ns)
{
	ns->excluded_count = 0;
	ns->stats.torn = 0;
	do {
		mount_scan(ns, false);
	} while (mount_verify(ns));
}

// No block is free: one gives way. The first choice is a start block that a later one replaced. Otherwise it is the
// newest block, if the region holds its records without it: the copies garbage collection was making when the power
// failed (what it copied isn't erased yet), or a start block cut between its seals (what it replaces isn't erased yet)
static bool give_way(nand_sectors_t *ns)
{
	uint16_t b;
	meta_t m, old;
	for (b = next_block(ns, NONE, true); b != NONE; b = next_block(ns, b, true)) {
		if ((ns->flags[b] & F_SKIP) && b != ns->rotor && start_mark(ns, b, &m)) {
			ns->flags[b] |= F_LIST;		// with F_SKIP: not held either
			return true;
		}
	}
	b = ns->rotor;
	bool start = start_mark(ns, b, &m);
	ns->flags[b] |= F_SKIP | F_LIST;
	mount_map(ns);
	for (uint32_t page = b * ppb(ns); page < (b + 1u) * ppb(ns); page++) {
		meta_state_t st = read_meta(ns, page, &m);
		if (st == META_BLANK) {
			break;
		}
		if (st != META_VALID || m.sector >= ns->sectors) {
			continue;
		}
		uint16_t e = ns->map[m.sector];
		// None at all is not the same content either: the block it came from may have been retired since
		if (e == NONE || (!start && (m.kind == KIND_ERASED ? is_data(e) :
					     !is_data(e) ? m.dcrc != ~nand_sectors_crc_ff(~0u, P) :
					     read_meta(ns, entry_page(e) + m.half, &old) != META_VALID ||
					     old.dcrc != m.dcrc))) {
			ns->flags[b] &= (uint8_t)~(F_SKIP | F_LIST);
			return false;
		}
	}
	return true;
}

// Blocks with the last finished record of a sector keep it until the start step is sealed
static void hold(nand_sectors_t *ns)
{
	mount_scan(ns, true);
	for (uint16_t b = 0; b < ns->dev->blocks; b++) {
		ns->flags[b] |= ns->live[b] > 0 ? F_HOLD : 0;
	}
}

// Rebuild the map and finish what the last session may have left unfinished
static void mount_settle(nand_sectors_t *ns)
{
	bool all = !mount_order(ns);
	for (unsigned attempt = 0; attempt < 3; attempt++) {
		uint32_t from = 0;
		if (mount_list(ns, false, &from)) {
			hold(ns);
			if (all) {
				// The record before the last may be the end of a block too, and finished or not
				mount_list(ns, true, &from);
				hold(ns);
			}
			mount_map(ns);
			if ((!all || free_blocks(ns) >= 2) && start_step(ns, from)) {
				return;
			}
		} else {
			mount_map(ns);
			return;
		}
		// No block is free: the end of the stream only then, and after that one block gives way
		all = false;
		mount_order(ns);
		if (attempt == 1 && !give_way(ns)) {
			break;
		}
	}
	mount_map(ns);
	ns->unsettled = true;
}

// A torn record stays its sector's newest until something newer is written: the content the mount fell back to is
// written again (or an erase record if there was none), so the next boots don't trip over the torn one
static void mount_fixup(nand_sectors_t *ns)
{
	for (unsigned i = 0; i < ns->excluded_count; i++) {
		meta_t m;
		// Room first, with garbage collection like any write: the region may have no block free otherwise. The
		// record may move in the collection
		if (read_meta(ns, ns->excluded[i], &m) == META_VALID && m.sector < ns->sectors &&
		    !later(ns, ns->map[m.sector], ns->excluded[i]) && room(ns, 2, true) &&
		    !later(ns, ns->map[m.sector], ns->excluded[i])) {
			move_record(ns, m.sector, ATTEMPTS);
		}
	}
}

bool nand_sectors_mount(nand_sectors_t *ns)
{
	const nand_dev_t *d = ns->dev;
	ns->mounted = false;
	ns->unsettled = false;
	memset(&ns->stats, 0, sizeof(ns->stats));
	ns->stats.status = NAND_SECTORS_BAD_SETUP;
	if (d == NULL || d->pages_per_block < 8 || d->pages_per_block > 127 || d->blocks == 0 ||
	    (uint32_t)d->blocks * d->pages_per_block > PAGE_MASK || d->spare_size < META_SPARE + META_LEN ||
	    ns->sectors == 0 || ns->map == NULL || ns->live == NULL || ns->flags == NULL || ns->order == NULL) {
		return false;
	}
	ns->excluded_count = 0;
	ns->open = NONE;
	ns->next = 0;
	ns->opened = 0;
	ns->leveled = 0;
	ns->rotor = (uint16_t)(d->blocks - 1u);
	// Foreign data anywhere in the region: no mount, nothing programmed or erased. The owner decides what to do
	for (uint16_t b = 0; b < d->blocks; b++) {
		busy(ns);
		bool bad = false;
		if (!d->block_bad(d->ctx, b, &bad)) {
			bad = true;		// unreadable: left alone
		}
		ns->flags[b] = bad ? F_BAD : 0;
		if (!bad && block_kind(ns, b) == BLOCK_FOREIGN) {
			found_foreign(ns, b);
		}
	}
	if (ns->stats.foreign != 0) {
		ns->stats.status = NAND_SECTORS_FOREIGN;
		return false;
	}
	mount_settle(ns);
	mount_fixup(ns);
	// Writes go on after the start step's seals, or in a fresh block: the last page of the newest one may have been cut
	// part way, looking blank, and a page must not be programmed twice
	ns->mounted = true;
	ns->stats.status = NAND_SECTORS_MOUNTED;
	return true;
}

uint32_t nand_sectors_size(const nand_sectors_t *ns)
{
	return (uint32_t)ns->sectors * NAND_SECTORS_SECTOR;
}

bool nand_sectors_settled(const nand_sectors_t *ns)
{
	return ns->mounted && !ns->unsettled;
}

// --- Read, write, erase ---

static bool range_ok(const nand_sectors_t *ns, uint32_t addr, uint32_t len)
{
	uint32_t size = nand_sectors_size(ns);
	return ns->mounted && addr <= size && len <= size - addr;
}

bool nand_sectors_read(nand_sectors_t *ns, uint32_t addr, void *buf, uint32_t len)
{
	uint8_t *out = buf;
	if (!range_ok(ns, addr, len)) {
		return false;
	}
	while (len > 0) {
		uint16_t e = ns->map[addr / NAND_SECTORS_SECTOR];
		uint32_t off = addr % P;
		uint32_t n = P - off < len ? P - off : len;
		if (!is_data(e)) {
			memset(out, 0xFF, n);
		} else {
			uint32_t page = entry_page(e) + (addr % NAND_SECTORS_SECTOR) / P;
			if (!ns->dev->read(ns->dev->ctx, page, (uint16_t)off, out, n)) {
				ns->stats.errors++;
				return false;
			}
		}
		addr += n;
		out += n;
		len -= n;
	}
	return true;
}

// The new content of half h of a sector: its CRC, whether it differs from the old, and whether the write is legal
// (programs only clear bits; not checked for a replace, which may set any bit). Bytes [lo, hi) of the half (offsets in
// it) come from data
static bool half_crc(nand_sectors_t *ns, uint16_t e, uint32_t h, uint32_t lo, uint32_t hi, const uint8_t *data,
		     uint32_t *crc_out, bool *changed, bool replace)
{
	if (is_data(e) && lo >= hi) {
		meta_t m;
		if (read_meta(ns, entry_page(e) + h, &m) != META_VALID) {
			ns->stats.errors++;
			return false;
		}
		*crc_out = m.dcrc;
		return true;
	}
	uint8_t *c = ns->chunk;
	uint32_t crc = ~0u;
	for (uint32_t col = 0; col < P; col += CHUNK) {
		if (is_data(e)) {
			if (!ns->dev->read(ns->dev->ctx, entry_page(e) + h, (uint16_t)col, c, CHUNK)) {
				ns->stats.errors++;
				if (!replace) {
					return false;
				}
				memset(c, 0x00, CHUNK);	// a replace doesn't depend on the old page: it counts as changed
			}
		} else {
			memset(c, 0xFF, CHUNK);
		}
		for (uint32_t i = col < lo ? lo : col; i < hi && i < col + CHUNK; i++) {
			uint8_t o = c[i - col], w = data[i - lo];
			if (!replace && (o & w) != w) {
				return false;		// a 0 bit back to 1: needs an erase
			}
			*changed = *changed || o != w;
			c[i - col] = w;
		}
		crc = nand_sectors_crc(crc, c, CHUNK);
	}
	*crc_out = ~crc;
	return true;
}

// Bytes [off, off + n) of sector s
static bool write_sector(nand_sectors_t *ns, uint16_t s, uint32_t off, const uint8_t *data, uint32_t n, bool replace)
{
	uint32_t crc[2], lo[2], hi[2];
	bool changed = false;
	for (uint32_t h = 0; h < 2; h++) {
		uint32_t a = h * P;
		uint32_t a0 = off > a ? off : a, a1 = off + n < a + P ? off + n : a + P;
		lo[h] = a1 > a0 ? a0 - a : 0;
		hi[h] = a1 > a0 ? a1 - a : 0;
		if (!half_crc(ns, ns->map[s], h, lo[h], hi[h], data + (a1 > a0 ? a0 - off : 0), &crc[h], &changed, replace)) {
			return false;
		}
	}
	if (!changed) {
		return !ns->unsettled;		// a later start may read it differently: not saved
	}
	for (unsigned attempt = 0; attempt < ATTEMPTS; attempt++) {
		if (!room(ns, 2, true)) {
			return false;
		}
		uint16_t e = ns->map[s];	// garbage collection may have moved it (same content)
		uint32_t dst = ns->open * ppb(ns) + ns->next;
		meta_t m = { .seq = ns->seq++, .sector = s, .kind = KIND_DATA };
		nand_result_t r = NAND_OK;
		for (uint32_t h = 0; h < 2 && r == NAND_OK; h++) {
			nand_chunk_t c = { (uint16_t)lo[h], (uint16_t)(hi[h] - lo[h]),
					   data + (hi[h] > lo[h] ? h * P + lo[h] - off : 0) };
			// From the old page, unless there is none or the write covers the whole half
			uint32_t src = is_data(e) && !(lo[h] == 0 && hi[h] == P) ? entry_page(e) + h : NAND_SECTORS_NO_PAGE;
			m.half = (uint8_t)h;
			m.dcrc = crc[h];
			r = put_page(ns, dst + h, src, hi[h] > lo[h] ? &c : NULL, &m);
		}
		if (r == NAND_OK) {
			ns->next = (uint16_t)(ns->next + 2u);
			commit(ns, s, (uint16_t)dst);
			ns->stats.writes++;
			return true;
		}
		failed(ns, r);
	}
	return false;
}

bool nand_sectors_write(nand_sectors_t *ns, uint32_t addr, const void *buf, uint32_t len)
{
	const uint8_t *p = buf;
	if (!range_ok(ns, addr, len)) {
		return false;
	}
	while (len > 0) {
		uint32_t off = addr % NAND_SECTORS_SECTOR;
		uint32_t n = NAND_SECTORS_SECTOR - off < len ? NAND_SECTORS_SECTOR - off : len;
		busy(ns);	// a run of sector writes (a codeplug import) busy-waits as long as a collection
		if (!write_sector(ns, (uint16_t)(addr / NAND_SECTORS_SECTOR), off, p, n, false)) {
			return false;
		}
		addr += n;
		p += n;
		len -= n;
	}
	return true;
}

bool nand_sectors_replace(nand_sectors_t *ns, uint32_t addr, const void *buf)
{
	if (!range_ok(ns, addr, NAND_SECTORS_SECTOR) || addr % NAND_SECTORS_SECTOR != 0) {
		return false;
	}
	busy(ns);
	return write_sector(ns, (uint16_t)(addr / NAND_SECTORS_SECTOR), 0, buf, NAND_SECTORS_SECTOR, true);
}

bool nand_sectors_erase(nand_sectors_t *ns, uint32_t addr)
{
	if (!range_ok(ns, addr, NAND_SECTORS_SECTOR) || addr % NAND_SECTORS_SECTOR != 0) {
		return false;
	}
	uint16_t s = (uint16_t)(addr / NAND_SECTORS_SECTOR);
	if (!is_data(ns->map[s])) {
		return !ns->unsettled;		// erased already
	}
	busy(ns);
	meta_t m[2];
	erase_record(m, s);
	for (unsigned attempt = 0; attempt < ATTEMPTS; attempt++) {
		if (!room(ns, 2, true)) {
			return false;
		}
		if (put_pair(ns, s, NAND_SECTORS_NO_PAGE, m)) {
			ns->stats.writes++;
			return true;
		}
	}
	return false;
}

void nand_sectors_get_stats(const nand_sectors_t *ns, nand_sectors_stats_t *out)
{
	*out = ns->stats;
	out->seq = ns->seq;
	out->blocks_free = 0;
	out->blocks_used = 0;
	out->blocks_bad = 0;
	out->sectors_used = 0;
	if (!ns->mounted) {
		return;
	}
	for (uint16_t b = 0; b < ns->dev->blocks; b++) {
		if (!usable(ns, b)) {
			out->blocks_bad++;
		} else if (ns->live[b] == 0 && b != ns->open) {
			out->blocks_free++;
		} else {
			out->blocks_used++;
		}
	}
	for (uint16_t s = 0; s < ns->sectors; s++) {
		out->sectors_used = (uint16_t)(out->sectors_used + is_data(ns->map[s]));
	}
}
