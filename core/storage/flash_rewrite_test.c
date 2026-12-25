// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The flash rewrite test (flash_rewrite_test.h, docs/spec/flash-rewrite-test.md)
#include "config.h"
#if CONFIG_FLASH_REWRITE_TEST
#include <stddef.h>
#include <string.h>
#include "storage/flash_rewrite_test.h"
#include "storage/storage.h"
#include "hal_time.h"

// The fields a job works on are written before the job is set, and its results before the job is cleared
#define SETTLE()	__asm__ volatile("" ::: "memory")

#define PAGE		256u
#define HALF		(PAGE / 2u)
#define FRT_SLICE_MS	100u
#define SINGLE_BYTES	64u		// page 2: bytes written to zero one at a time
#define PATTERN_END	(6u * PAGE)	// pages 1 to 5
// Page 3: the four bytes the satellite store writes twice (core/satellite/store.c, commit_transaction)
#define TWICE_AT	(3u * PAGE + 20u)

// Page 0. Every byte of the sector has one expected value at each step, and one that reads otherwise is a failure, with
// one exception: a pass mark may be as far as a cut CHECK can have written it (pass_wrong), so that a power cut there
// does not fail a good chip. AT_DONE is written once the record at AT_WAIT read back right: from then on a record that
// is not valid was changed, not cut. Any byte of the fail mark counts as failed
#define AT_WAIT		32u
#define AT_DONE		56u
#define AT_PASS		64u
#define AT_FAIL		128u
#define MARK_LEN	8u

static const uint8_t marker[16] = {
	'C', 'R', 'U', 'C', 'I', 'B', 'L', 'E', ' ', 'R', 'E', 'W', 'R', 'I', 'T', 'E',
};
// Written one byte at a time, in order. The first byte clears a single bit: the only one in the sector whose change
// during the day off can't be told from a cut CHECK
static const uint8_t pass_mark[MARK_LEN] = { 0x7F, 'P', 'A', 'S', 'S', 'E', 'D', 0 };
static const uint8_t done_mark;
static const uint8_t fail_mark[MARK_LEN] = { 0 };
static const uint8_t twice_first[4] = { 0x43, 0x4D, 0x49, 0xD4 };
static const uint8_t twice_then[4] = { 0x43, 0x4D, 0x49, 0x54 };

#define WAIT_MAGIC	0x54494157u	// "WAIT"
typedef struct {
	uint32_t magic, jedec, below, above, host_time, crc;
} wait_t;

typedef enum {
	STEP_BEGIN, STEP_ERASE, STEP_MARK, STEP_PROGRAM, STEP_ZERO, STEP_BYTES, STEP_TWICE_FIRST, STEP_TWICE_THEN,
	STEP_SAME, STEP_READS, STEP_END, STEP_PASS,
} step_t;

static struct {
	volatile flash_rewrite_job_t job;	// set last by the requester, cleared last by the housekeeping task
	step_t step;
	uint32_t i;			// within STEP_BYTES and STEP_READS
	uint32_t host_time;
	uint32_t below, above;		// checksums of the neighbors
	wait_t wait;			// what page 0 holds at AT_WAIT, magic 0: nothing
	bool done;			// AT_DONE is written
	uint16_t saved;			// one bit for each page read out since the sector last changed
	bool failed;			// a job found a difference and the sector was not cleaned since, whatever it reads now
	bool written_now;		// the pattern was written since the radio was started
	flash_rewrite_refused_t refused;
	flash_rewrite_result_t result;
	uint8_t round;
	uint32_t writes, reads, erases;
	uint16_t diff_at;
	uint8_t diff_want, diff_got, diff_step;
} t;
static uint8_t page_buf[PAGE];		// the housekeeping task's

// --- The one sector ---

static bool touches(uint32_t a, uint32_t addr, uint32_t len)
{
	return len != 0u && a < addr + len && addr < a + STORAGE_SECTOR;
}

// The sector, from the board's map each time; false unless it is whole, free and on a chip the test is for
static bool test_sector(uint32_t *sector)
{
	const hal_flash_map_t *m = storage_map();
	uint32_t magic;
	if (!storage_ready() || m == NULL || board.flash->replace != NULL || board.flash->erase_size != STORAGE_SECTOR ||
	    m->native_addr % STORAGE_SECTOR != 0u || m->native_size % STORAGE_SECTOR != 0u ||
	    m->native_size < 3u * STORAGE_SECTOR || m->native_addr > board.flash->size ||
	    m->native_size > board.flash->size - m->native_addr) {
		return false;
	}
	uint32_t a = m->native_addr + m->native_size - 2u * STORAGE_SECTOR;
	if (touches(a, m->settings_addr, m->settings_size) || touches(a, m->journal_addr, 2u * STORAGE_SECTOR) ||
	    touches(a, m->openfw_eeprom, 0x10000u) || touches(a, m->openfw_flash, m->openfw_end - m->openfw_flash) ||
	    touches(a, m->calibration_addr, m->calibration_size) || touches(a, m->staging_addr, m->staging_size) ||
	    touches(a, m->satellite_addr, m->satellite_size) || touches(a, m->voice_addr, m->voice_size) ||
	    touches(a, m->theme_addr, m->theme_size)) {
		return false;
	}
	// A radio with a native codeplug is not for this test
	if (!board.flash->read(m->native_addr, &magic, sizeof(magic)) || magic == STORAGE_NATIVE_MAGIC) {
		return false;
	}
	*sector = a;
	return true;
}

// Every read, write and erase of the test sector goes through these three
static bool sector_read(uint32_t offset, void *buf, uint32_t len)
{
	uint32_t a;
	return offset < STORAGE_SECTOR && len <= STORAGE_SECTOR - offset && test_sector(&a) &&
	       board.flash->read(a + offset, buf, len);
}

static bool sector_write(uint32_t offset, const void *buf, uint32_t len)
{
	uint32_t a;
	t.saved = 0;
	t.writes++;
	return offset < STORAGE_SECTOR && len <= STORAGE_SECTOR - offset && test_sector(&a) &&
	       board.flash->write(a + offset, buf, len);
}

static bool sector_erase(void)
{
	uint32_t a;
	t.saved = 0;
	t.erases++;
	return test_sector(&a) && board.flash->erase(a);
}

static uint32_t chip_id(void)
{
	return board.flash != NULL && board.flash->jedec != NULL ? board.flash->jedec() : 0u;
}

// --- What the sector holds ---

static bool all_ff(const uint8_t *p, uint32_t len)
{
	for (uint32_t i = 0; i < len; i++) {
		if (p[i] != 0xFFu) {
			return false;
		}
	}
	return true;
}

static bool wait_valid(const wait_t *w)
{
	return w->magic == WAIT_MAGIC && w->crc == storage_crc32(0, w, offsetof(wait_t, crc));
}

// The first byte of a pass mark that no cut CHECK can have left as it is, MARK_LEN when there is none. The bytes are
// written in order, so: whole ones, then one that may lack some of its zeros but has no other, then 0xFF
static uint32_t pass_wrong(const uint8_t *p)
{
	uint32_t k = 0;
	while (k < MARK_LEN && p[k] == pass_mark[k]) {
		k++;
	}
	if (k < MARK_LEN && (p[k] & pass_mark[k]) == pass_mark[k]) {
		k++;
		while (k < MARK_LEN && p[k] == 0xFFu) {
			k++;
		}
	}
	return k;
}

// Bytes that are not 0xFF, with the first ones in s (NULL: only the count); false on a read error
static bool count_not_ff(uint32_t *count, flash_rewrite_status_t *s)
{
	uint8_t b[64];
	*count = 0;
	for (uint32_t off = 0; off < STORAGE_SECTOR; off += sizeof(b)) {
		if (!sector_read(off, b, sizeof(b))) {
			return false;
		}
		for (uint32_t i = 0; i < sizeof(b); i++) {
			if (b[i] == 0xFFu) {
				continue;
			}
			++*count;
			if (s != NULL && s->shown < FLASH_REWRITE_SHOWN) {
				s->first_at[s->shown] = (uint16_t)(off + i);
				s->first_value[s->shown++] = b[i];
			}
		}
	}
	return true;
}

static flash_rewrite_holds_t look(wait_t *w)
{
	uint8_t head[sizeof(marker)], pass[MARK_LEN], fail[MARK_LEN], done;
	uint32_t first, second;
	w->magic = 0;
	if (!sector_read(0, head, sizeof(head)) || !sector_read(AT_WAIT, w, sizeof(*w)) ||
	    !sector_read(AT_DONE, &done, 1) || !sector_read(AT_PASS, pass, sizeof(pass)) ||
	    !sector_read(AT_FAIL, fail, sizeof(fail))) {
		w->magic = 0;
		return FRT_HOLDS_UNREADABLE;
	}
	bool valid = wait_valid(w), finished = done == done_mark;
	if (!valid) {
		w->magic = 0;
	}
	if (memcmp(head, marker, sizeof(marker)) != 0) {
		if (valid && finished) {
			return FRT_HOLDS_FAILED;	// a finished run whose marker changed: nobody else writes this record
		}
		w->magic = 0;
		if (!count_not_ff(&first, NULL) || !count_not_ff(&second, NULL)) {
			return FRT_HOLDS_UNREADABLE;
		}
		return first == 0u && second == 0u ? FRT_HOLDS_BLANK : FRT_HOLDS_OTHER;
	}
	if (!all_ff(fail, sizeof(fail)) || (!valid && done != 0xFFu)) {
		return FRT_HOLDS_FAILED;
	}
	if (!valid || !finished) {
		return FRT_HOLDS_CUT_RUN;
	}
	return memcmp(pass, pass_mark, sizeof(pass)) == 0 ? FRT_HOLDS_PASSED : FRT_HOLDS_WAITING;
}

// --- What it should hold ---

static uint8_t pattern(uint32_t off)
{
	return (uint8_t)(0x5Au ^ (off * 0x1Du) ^ (off >> 7));
}

// The byte at off once step has done its i-th part
static uint8_t expected(uint32_t off, step_t step, uint32_t i)
{
	uint32_t page = off / PAGE, at = off % PAGE;
	if (step < STEP_MARK) {
		return 0xFFu;
	}
	if (page == 0u) {
		if (off < sizeof(marker)) {
			return marker[off];
		}
		if (t.wait.magic != 0u && off >= AT_WAIT && off < AT_WAIT + sizeof(t.wait)) {
			return ((const uint8_t *)&t.wait)[off - AT_WAIT];
		}
		if (t.done && off == AT_DONE) {
			return done_mark;
		}
		if (step == STEP_PASS && off >= AT_PASS && off < AT_PASS + MARK_LEN) {
			return pass_mark[off - AT_PASS];
		}
		return 0xFFu;
	}
	if (off >= PATTERN_END || step < STEP_PROGRAM) {
		return 0xFFu;
	}
	if (page == 1u && at < HALF && step >= STEP_ZERO) {
		return 0u;
	}
	if (page == 2u && at < SINGLE_BYTES &&
	    (step > STEP_BYTES || (step == STEP_BYTES && at <= i / FLASH_REWRITE_TIMES))) {
		return 0u;
	}
	if (off >= TWICE_AT && off < TWICE_AT + sizeof(twice_first)) {
		return step >= STEP_TWICE_THEN ? twice_then[off - TWICE_AT] :
		       step == STEP_TWICE_FIRST ? twice_first[off - TWICE_AT] : 0xFFu;
	}
	return pattern(off);
}

static bool stop(flash_rewrite_result_t r)
{
	t.result = r;
	return false;
}

// Read a range back after the step's i-th part
static bool compare(uint32_t from, uint32_t len)
{
	for (uint32_t off = from; off < from + len; off += PAGE) {
		uint32_t n = from + len - off < PAGE ? from + len - off : PAGE;
		if (!sector_read(off, page_buf, n)) {
			return stop(FRT_RESULT_ERROR);
		}
		for (uint32_t k = 0; k < n; k++) {
			uint8_t want = expected(off + k, t.step, t.i);
			if (page_buf[k] == want) {
				continue;
			}
			// CHECK reads whole pages, so the mark is all in the buffer
			if (t.job == FRT_JOB_CHECK && t.step == STEP_READS && off == 0u && k >= AT_PASS &&
			    k < AT_PASS + MARK_LEN && k != AT_PASS + pass_wrong(page_buf + AT_PASS)) {
				continue;
			}
			t.diff_at = (uint16_t)(off + k);
			t.diff_want = want;
			t.diff_got = page_buf[k];
			t.diff_step = (uint8_t)t.step;
			return stop(FRT_RESULT_DIFFERS);
		}
	}
	return true;
}

static bool compare_all(void)
{
	t.reads++;
	return compare(0, STORAGE_SECTOR);
}

static bool write_then_compare(uint32_t offset, const void *buf, uint32_t len)
{
	return sector_write(offset, buf, len) ? compare(offset - offset % PAGE, PAGE) : stop(FRT_RESULT_ERROR);
}

static bool neighbor(uint32_t addr, uint32_t *crc)
{
	*crc = 0;
	for (uint32_t off = 0; off < STORAGE_SECTOR; off += PAGE) {
		if (!board.flash->read(addr + off, page_buf, PAGE)) {
			return false;
		}
		*crc = storage_crc32(*crc, page_buf, PAGE);
	}
	return true;
}

static bool neighbors(uint32_t *below, uint32_t *above)
{
	uint32_t a;
	return test_sector(&a) && neighbor(a - STORAGE_SECTOR, below) && neighbor(a + STORAGE_SECTOR, above);
}

static bool neighbors_same(void)
{
	uint32_t below, above;
	if (!neighbors(&below, &above)) {
		return stop(FRT_RESULT_ERROR);
	}
	return below == t.below && above == t.above ? true : stop(FRT_RESULT_NEIGHBOR);
}

// --- The job, in small actions: each returns false when the job is over ---

static bool refuse(flash_rewrite_refused_t why)
{
	t.refused = why;
	return false;
}

static bool begin(void)
{
	uint32_t a;
	if (!test_sector(&a)) {
		return refuse(FRT_REFUSED_SECTOR);
	}
	flash_rewrite_holds_t h = look(&t.wait);
	t.done = false;
	if (h == FRT_HOLDS_UNREADABLE) {
		return stop(FRT_RESULT_ERROR);
	}
	if (t.saved != 0xFFFFu) {
		return refuse(FRT_REFUSED_NOT_SAVED);
	}
	switch (t.job) {
	case FRT_JOB_START:
		if (t.failed || (h != FRT_HOLDS_BLANK && h != FRT_HOLDS_CUT_RUN)) {
			return refuse(FRT_REFUSED_CONTENT);
		}
		if (chip_id() == 0u) {
			return refuse(FRT_REFUSED_NO_ID);
		}
		if (!neighbors(&t.below, &t.above)) {
			return stop(FRT_RESULT_ERROR);
		}
		t.round = 1;
		t.wait.magic = 0;
		break;
	case FRT_JOB_CHECK:
		// After a pass too: a cut between the mark and its last read leaves one that nobody has seen reported
		if (t.failed || (h != FRT_HOLDS_WAITING && h != FRT_HOLDS_PASSED)) {
			return refuse(FRT_REFUSED_CONTENT);
		}
		if (t.written_now) {
			return refuse(FRT_REFUSED_NOT_RESTARTED);
		}
		if (t.wait.jedec != chip_id()) {
			return refuse(FRT_REFUSED_OTHER_CHIP);
		}
		t.below = t.wait.below;
		t.above = t.wait.above;
		t.done = true;
		t.step = STEP_READS;
		return true;
	case FRT_JOB_CLEAN:
		if (h != FRT_HOLDS_BLANK && h != FRT_HOLDS_CUT_RUN && h != FRT_HOLDS_PASSED && h != FRT_HOLDS_FAILED) {
			return refuse(FRT_REFUSED_CONTENT);
		}
		break;
	default:	// FRT_JOB_DISCARD: whatever is there
		break;
	}
	// A finished run's record goes first: were the erase cut, what is left must not read as a pattern that waits for its
	// check, or as one that passed. It reads as failed, and CLEAN takes that
	static const uint32_t no_record;
	if (t.wait.magic != 0u && !sector_write(AT_WAIT, &no_record, sizeof(no_record))) {
		return stop(FRT_RESULT_ERROR);
	}
	// The first erase in the same action as the look. A blank sector is erased too: a cut erase can leave one that
	// reads blank and is not firm
	t.wait.magic = 0;
	if (!sector_erase()) {
		return stop(FRT_RESULT_ERROR);
	}
	t.step = STEP_MARK;
	return true;
}

static bool blank_twice(void)
{
	uint32_t i = t.i;
	t.step = STEP_ERASE;		// expects a blank sector
	t.i = 0;
	bool ok = compare_all() && compare_all();
	t.i = i;
	return ok;
}

static bool program(void)
{
	for (uint32_t page = 1; page < PATTERN_END / PAGE; page++) {
		for (uint32_t k = 0; k < PAGE; k++) {
			page_buf[k] = expected(page * PAGE + k, STEP_PROGRAM, 0);
		}
		if (!sector_write(page * PAGE, page_buf, PAGE)) {
			return stop(FRT_RESULT_ERROR);
		}
	}
	return compare_all();
}

// The pass mark, one byte at a time, then everything once more: PASS is said only of what was read back
static bool pass(void)
{
	uint8_t p[MARK_LEN];
	if (!sector_read(AT_PASS, p, sizeof(p))) {
		return stop(FRT_RESULT_ERROR);
	}
	for (uint32_t k = 0; k < MARK_LEN; k++) {
		if (p[k] != pass_mark[k] && !sector_write(AT_PASS + k, &pass_mark[k], 1)) {
			return stop(FRT_RESULT_ERROR);
		}
	}
	t.step = STEP_PASS;
	return compare_all() && neighbors_same() ? stop(FRT_RESULT_PASS) : false;
}

static bool end_round(void)
{
	if (!neighbors_same()) {
		return false;
	}
	if (t.job == FRT_JOB_CHECK) {
		return pass();
	}
	if (t.round <= FLASH_REWRITE_ROUNDS) {
		t.round++;
		t.step = STEP_ERASE;
		return true;
	}
	wait_t w = { WAIT_MAGIC, chip_id(), t.below, t.above, t.host_time, 0 };
	w.crc = storage_crc32(0, &w, offsetof(wait_t, crc));
	t.wait = w;
	t.written_now = true;
	if (!write_then_compare(AT_WAIT, &w, sizeof(w))) {
		return false;
	}
	t.done = true;
	return write_then_compare(AT_DONE, &done_mark, 1) ? stop(FRT_RESULT_WAITING) : false;
}

static bool action(void)
{
	static const uint8_t zeros[HALF];
	switch (t.step) {
	case STEP_BEGIN:
		return begin();
	case STEP_ERASE:
		if (!sector_erase()) {
			return stop(FRT_RESULT_ERROR);
		}
		t.step = STEP_MARK;
		return true;
	case STEP_MARK:
		if (!blank_twice()) {
			return false;
		}
		if (t.job != FRT_JOB_START) {
			return stop(FRT_RESULT_CLEANED);
		}
		t.step = STEP_MARK;
		if (!write_then_compare(0, marker, sizeof(marker))) {
			return false;
		}
		t.step = STEP_PROGRAM;
		return true;
	case STEP_PROGRAM:
		if (!program()) {
			return false;
		}
		t.step = STEP_ZERO;
		return true;
	case STEP_ZERO:
		if (!write_then_compare(PAGE, zeros, HALF)) {
			return false;
		}
		t.step = STEP_BYTES;
		t.i = 0;
		return true;
	case STEP_BYTES:
		if (!write_then_compare(2u * PAGE + t.i / FLASH_REWRITE_TIMES, zeros, 1)) {
			return false;
		}
		if (++t.i == SINGLE_BYTES * FLASH_REWRITE_TIMES) {
			t.step = STEP_TWICE_FIRST;
			t.i = 0;
		}
		return true;
	case STEP_TWICE_FIRST:
		if (!write_then_compare(TWICE_AT, twice_first, sizeof(twice_first))) {
			return false;
		}
		t.step = STEP_TWICE_THEN;
		return true;
	case STEP_TWICE_THEN:
		if (!write_then_compare(TWICE_AT, twice_then, sizeof(twice_then))) {
			return false;
		}
		t.step = STEP_SAME;
		return true;
	case STEP_SAME: {
		uint8_t same[HALF];
		for (uint32_t k = 0; k < HALF; k++) {
			same[k] = pattern(4u * PAGE + k);
		}
		if (!write_then_compare(4u * PAGE, same, sizeof(same))) {
			return false;
		}
		t.step = STEP_READS;
		t.i = 0;
		return true;
	}
	case STEP_READS:
		if (!compare_all()) {
			return false;
		}
		if (++t.i == FLASH_REWRITE_READS) {
			t.step = STEP_END;
		}
		return true;
	default:
		return end_round();
	}
}

// Is the sector still this test's? Asked at the start of each slice: other tasks had the flash in between
static bool still_ours(void)
{
	uint8_t head[sizeof(marker)];
	if (t.step == STEP_BEGIN || t.step == STEP_MARK) {
		return true;		// both look at the whole sector themselves
	}
	if (!sector_read(0, head, sizeof(head))) {
		return stop(FRT_RESULT_ERROR);
	}
	for (uint32_t k = 0; k < sizeof(head); k++) {
		if (head[k] != marker[k]) {
			t.diff_at = (uint16_t)k;
			t.diff_want = marker[k];
			t.diff_got = head[k];
			t.diff_step = (uint8_t)t.step;
			return stop(FRT_RESULT_DIFFERS);
		}
	}
	return true;
}

// A difference stays on the flash, so that a new start cannot wipe it away. Only over this test's own marker
static void note_failure(void)
{
	uint8_t head[sizeof(marker)];
	if (t.result == FRT_RESULT_CLEANED) {
		t.failed = false;
	}
	if (t.result < FRT_RESULT_DIFFERS) {
		return;
	}
	t.failed = true;
	if ((t.job == FRT_JOB_START || t.job == FRT_JOB_CHECK) &&
	    sector_read(0, head, sizeof(head)) && memcmp(head, marker, sizeof(marker)) == 0) {
		(void)sector_write(AT_FAIL, fail_mark, sizeof(fail_mark));
	}
}

void flash_rewrite_poll(void)
{
	if (t.job == FRT_JOB_NONE) {
		return;
	}
	uint32_t start = hal_millis();
	bool more;
	storage_lock();
	more = still_ours();
	while (more) {
		more = action();
		// An erase or a refusal ends the slice at once
		if (t.step == STEP_MARK || hal_millis() - start >= FRT_SLICE_MS) {
			break;
		}
	}
	if (!more) {
		note_failure();
	}
	storage_unlock();
	if (!more) {
		SETTLE();
		t.job = FRT_JOB_NONE;
	}
}

// --- The debug link's side ---

bool flash_rewrite_request(flash_rewrite_job_t job, uint32_t host_time)
{
	if (t.job != FRT_JOB_NONE || job == FRT_JOB_NONE || job >= FRT_JOB_COUNT) {
		return false;
	}
	t.step = STEP_BEGIN;
	t.i = 0;
	t.host_time = host_time;
	t.refused = FRT_REFUSED_NO;
	t.result = FRT_RESULT_NONE;
	t.round = 0;
	t.writes = t.reads = t.erases = 0;
	t.diff_at = 0;
	t.diff_want = t.diff_got = t.diff_step = 0;
	SETTLE();
	t.job = job;
	return true;
}

bool flash_rewrite_read(uint32_t offset, uint8_t *buf, uint32_t len)
{
	if (t.job != FRT_JOB_NONE) {
		return false;
	}
	storage_lock();
	bool ok = sector_read(offset, buf, len);
	storage_unlock();
	for (uint32_t page = 0; ok && page < STORAGE_SECTOR / PAGE; page++) {
		if (offset <= page * PAGE && offset + len >= (page + 1u) * PAGE) {
			t.saved |= (uint16_t)(1u << page);
		}
	}
	return ok;
}

void flash_rewrite_status(flash_rewrite_status_t *s)
{
	memset(s, 0, sizeof(*s));
	s->jedec = chip_id();
	s->running = t.job;
	if (s->running == FRT_JOB_NONE) {
		wait_t w;
		storage_lock();
		if (test_sector(&s->sector)) {
			s->holds = look(&w);
			if (!count_not_ff(&s->not_ff, s)) {
				s->holds = FRT_HOLDS_UNREADABLE;
			}
			s->written_at = w.magic != 0u ? w.host_time : 0u;
		}
		storage_unlock();
	}
	s->saved = t.saved == 0xFFFFu;
	s->restarted = !t.written_now;
	s->refused = t.refused;
	s->result = t.result;
	s->round = t.round;
	s->writes = t.writes;
	s->reads = t.reads;
	s->erases = t.erases;
	s->diff_at = t.diff_at;
	s->diff_want = t.diff_want;
	s->diff_got = t.diff_got;
	s->diff_step = t.diff_step;
}
#endif
