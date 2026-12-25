// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
//
// A bench test of the data flash chip (CONFIG_FLASH_REWRITE_TEST, docs/spec/flash-rewrite-test.md): does it take
// zeros over programmed bytes, and the same bytes again, without an erase between? It uses one sector, the last but
// one of the native codeplug area, computed from the board's flash map. No caller can name an address.
#ifndef RFOUNDRY_FLASH_REWRITE_TEST_H
#define RFOUNDRY_FLASH_REWRITE_TEST_H

#include <stdint.h>
#include <stdbool.h>

// Smaller counts are for the host test that cuts the power at every byte
#ifndef FLASH_REWRITE_ROUNDS
#define FLASH_REWRITE_ROUNDS	10u	// rounds that end with an erase; one more leaves its pattern for the check
#endif
#ifndef FLASH_REWRITE_TIMES
#define FLASH_REWRITE_TIMES	100u	// zero writes to each single byte
#endif
#ifndef FLASH_REWRITE_READS
#define FLASH_REWRITE_READS	100u	// reads of the whole sector
#endif

// What the sector holds
typedef enum {
	FRT_HOLDS_UNREADABLE,		// no usable sector, or a read failed
	FRT_HOLDS_BLANK,		// all 0xFF
	FRT_HOLDS_CUT_RUN,		// this test's marker, no finished run: one that was cut
	FRT_HOLDS_WAITING,		// a finished run's pattern, to be checked a day later
	FRT_HOLDS_PASSED,		// checked, no difference
	FRT_HOLDS_FAILED,		// a difference was found, or a finished run's marks changed (a cut CLEAN too)
	FRT_HOLDS_OTHER,		// none of these: somebody else's data, or this test's after a cut erase or marker
	FRT_HOLDS_COUNT
} flash_rewrite_holds_t;

typedef enum {
	FRT_JOB_NONE,
	FRT_JOB_START,			// the rounds, then the pattern to leave for a day
	FRT_JOB_CHECK,			// read that pattern, after a restart
	FRT_JOB_CLEAN,			// erase what is this test's and done with
	FRT_JOB_DISCARD,		// erase the sector whatever it holds
	FRT_JOB_COUNT
} flash_rewrite_job_t;

// Why the last job did not begin
typedef enum {
	FRT_REFUSED_NO,
	FRT_REFUSED_SECTOR,		// the map, the chip or the native area does not allow the sector
	FRT_REFUSED_NO_ID,		// the chip's ID is not known, so a result would count for nothing
	FRT_REFUSED_NOT_SAVED,		// the sector's present content was not read out first
	FRT_REFUSED_CONTENT,		// not what this job works on (see holds), or START or CHECK after a failure
	FRT_REFUSED_NOT_RESTARTED,	// the radio was not switched off since the pattern was written
	FRT_REFUSED_OTHER_CHIP,		// the pattern was written on a chip with another ID
	FRT_REFUSED_COUNT
} flash_rewrite_refused_t;

typedef enum {
	FRT_RESULT_NONE,
	FRT_RESULT_WAITING,		// all rounds without a difference; the pattern waits for the check
	FRT_RESULT_PASS,		// the check found no difference either
	FRT_RESULT_CLEANED,		// the sector is blank
	FRT_RESULT_DIFFERS,		// a byte read back wrong
	FRT_RESULT_NEIGHBOR,		// a sector beside the test sector changed
	FRT_RESULT_ERROR,		// the flash refused or failed a read, a write or an erase
	FRT_RESULT_COUNT
} flash_rewrite_result_t;

#define FLASH_REWRITE_SHOWN	8u

typedef struct {
	uint32_t sector;		// 0: none usable
	uint32_t jedec;			// the chip's ID (hal_flash_t.jedec), 0 unknown
	flash_rewrite_job_t running;	// FRT_JOB_NONE: idle, and the fields below up to first_value are read just now
	flash_rewrite_holds_t holds;
	uint32_t not_ff;		// bytes that are not 0xFF
	uint8_t shown;			// how many of the first ones follow
	uint16_t first_at[FLASH_REWRITE_SHOWN];
	uint8_t first_value[FLASH_REWRITE_SHOWN];
	uint32_t written_at;		// the host's time from the start command, seconds; 0 unless a finished run is there
	bool saved;			// the whole sector was read out since it last changed
	bool restarted;			// the radio was started since the pattern was written
	// The last job since the radio was started
	flash_rewrite_refused_t refused;
	flash_rewrite_result_t result;
	uint8_t round;			// 1 to FLASH_REWRITE_ROUNDS + 1
	uint32_t writes, reads, erases;	// write calls, whole-sector reads, erases
	uint16_t diff_at;		// FRT_RESULT_DIFFERS: where, in the sector
	uint8_t diff_want, diff_got;
	uint8_t diff_step;		// the test's step it was found in (flash_rewrite_test.c)
} flash_rewrite_status_t;

void flash_rewrite_status(flash_rewrite_status_t *s);
// Read the test sector; false outside it, on a read error or while a job runs. Every job wants the whole sector read
// out first, so that the host has it on file
bool flash_rewrite_read(uint32_t offset, uint8_t *buf, uint32_t len);
// Ask for a job; false while one runs. host_time is kept with the pattern (START only). The housekeeping task runs it
bool flash_rewrite_request(flash_rewrite_job_t job, uint32_t host_time);
// The housekeeping task: a slice of the job that runs, if any (about FRT_SLICE_MS, one erase longer at most)
void flash_rewrite_poll(void);

#endif
