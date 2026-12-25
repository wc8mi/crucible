// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
//
// Safe writes to the board's data flash
// (docs/spec/settings-store.md 4): a sector rewrite goes through a journal (a copy of the new sector and a header
// saying where it goes), so a power cut in the middle of the erase or the program is finished at the next boot instead
// of leaving a half-erased codeplug sector. Shared by the codeplug editor and the open-firmware CPS shim. No RTOS here:
// storage_lock() / storage_unlock() come from storage_rtos.c in the firmware and from the test in host tests.
#ifndef RFOUNDRY_STORAGE_H
#define RFOUNDRY_STORAGE_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"
#include "board.h"

#define STORAGE_SECTOR		4096u	// the erase unit the core works in (boards with another erase size: no writes)

// One recursive lock around every flash transaction sequence of the core (settings, codeplug, CPS)
void storage_lock(void);
void storage_unlock(void);
// A second lock for short RAM-only sections (the settings copy): never held across a flash operation, so the radio
// task never waits for an erase
void storage_quick_lock(void);
void storage_quick_unlock(void);

// After the board's flash works, before the settings and the codeplug are read: check that the settings ring and the
// journal are ours (else the region is foreign, below), then finish a journaled rewrite that a power cut
// interrupted. False if there is no usable flash or the region is foreign (then every write is refused)
bool storage_init(void);

// --- The reserved start of the native area (docs/spec/codeplug-native.md 4), as offsets from native_addr ---
// An area of at least STORAGE_NATIVE_PLAN bytes holds these in front of the native codeplug; a smaller one doesn't
#define STORAGE_DECISION_AT	0x00000u	// the decision record, two sectors (storage/decision_record.h)
#define STORAGE_JOURNAL_AT	0x06000u	// the banks' own journal, two sectors
#define STORAGE_BANK_P_AT	0x20000u
#define STORAGE_BANK_Q_AT	0x42000u
#define STORAGE_BANK_SIZE	0x22000u	// 34 sectors: those of the open-firmware images that a codeplug uses
#define STORAGE_NATIVE_PLAN	0x64000u	// where the native codeplug starts

#if CONFIG_CODEPLUG_BANKS
// --- Two more places for a codeplug (docs/spec/settings-store.md 4.1) ---
// storage_init in two steps, for a radio that must read which codeplug it uses in between: storage_mount checks the
// region as above and leaves both journals as they are, storage_start finishes what a power cut interrupted in the
// journal of that place. storage_init is both, for the open-firmware images
typedef enum {
	STORAGE_PLACE_NONE,		// not known (the state after storage_mount): no journal is read or written, and
					// every write but the settings' is refused
	STORAGE_PLACE_A,		// the open-firmware images, with the journal at journal_addr
	STORAGE_PLACE_P,		// a bank, with the banks' own journal
	STORAGE_PLACE_Q,
} storage_place_t;
// As storage_init's result
bool storage_mount(void);
// Once per start, after storage_mount. False, with the place not known: a bank on a radio that has none
// (storage_banks), or no usable flash
bool storage_start(storage_place_t place);
storage_place_t storage_place(void);
// Whether the radio has the banks: NOR flash (without replace) and a native area that is large enough and clear of
// every other area
bool storage_banks(void);
#endif

// --- The codeplug in use, by its addresses in the open-firmware images (docs/spec/settings-store.md 4.1) ---
// Everything that reads or writes a codeplug uses these, with the address the byte has in the open-firmware images.
// While a bank is in use, the 34 sectors a bank holds are read and written there; any other address stays as it is.
// With the banks not in use they are the flash's read and the two writes below
#if CONFIG_CODEPLUG_BANKS
// True when all of it was read. Refused where the place isn't known and a codeplug's sector is part of the range
bool storage_codeplug_read(uint32_t addr, void *buf, uint32_t len);
// As storage_write. False also for a range partly in a run of the bank's sectors and partly outside
bool storage_codeplug_write(uint32_t addr, const void *buf, uint32_t len);
// As storage_sector_write
bool storage_codeplug_sector_write(uint32_t addr, const uint8_t *data);
// Whether a byte of the range is one of those 34 sectors while the open-firmware images aren't the codeplug in use:
// the programs that write a whole codeplug there are refused, and so is every write that doesn't go through these
bool storage_codeplug_closed(uint32_t addr, uint32_t len);
#else
#define storage_codeplug_read(addr, buf, len)		board.flash->read(addr, buf, len)
#define storage_codeplug_write(addr, buf, len)		storage_write(addr, buf, len)
#define storage_codeplug_sector_write(addr, data)	storage_sector_write(addr, data)
#define storage_codeplug_closed(addr, len)		((void)(addr), (void)(len), false)
#endif
// Flash usable and the region ours: writes allowed
bool storage_ready(void);
// An earlier save isn't finished: the sectors it covers may hold anything, and saves are refused until it is
bool storage_pending(void);

// --- Foreign region guard (docs/spec/settings-store.md 5) ---
// A flash that held another firmware may have its own data where our settings ring and journal go. When the region
// holds bytes that are neither erased nor ours, and not one valid record of ours (a settings record, a journal
// header) is anywhere in it, it is foreign: nothing is erased or programmed there (and so no codeplug or CPS write
// goes through the journal) until the debug link claims it (after the host dumped it)
typedef enum {
	STORAGE_REGION_NONE,		// no flash map / unusable flash
	STORAGE_REGION_OURS,		// blank, or holding our records
	STORAGE_REGION_FOREIGN,		// someone else's data: hands off
} storage_region_t;
storage_region_t storage_region(void);
// The region is ours, but the flash keeps a range of its own unmounted because it holds foreign data (a NAND ID
// database range, board.flash_range): the claim below takes that range instead
bool storage_range_foreign(void);
// Ask for a claim (the debug link, behind the UID token): the housekeeping task erases the settings ring and the
// journal (settings_poll -> storage_claim) and the region becomes ours, or it claims the foreign range. False if
// neither is foreign
bool storage_claim_request(void);
bool storage_claim_pending(void);
// Erase the region and take it, or the foreign range (false if neither is foreign or the flash failed). Slow: some 10
// sector erases, or one block erase per foreign block of the range
bool storage_claim(void);
// The flash ranges the debug link may read (the settings ring, the journal, the calibration copy): true when the
// whole of [addr, addr + len) is inside one of them
bool storage_debug_read_allowed(uint32_t addr, uint32_t len);

// --- Settings slots (the record format, shared with core/settings so the guard knows our records) ---
#define STORAGE_SLOT_SIZE	256u
#define STORAGE_SLOT_MAGIC	0x5445534Fu	// "OSET"
#define STORAGE_SLOT_HDR	12u		// magic, sequence, layout, payload length
#define STORAGE_SLOT_COMMIT	(STORAGE_SLOT_SIZE - 4u)
#define STORAGE_SLOT_PAYLOAD_MAX (STORAGE_SLOT_COMMIT - STORAGE_SLOT_HDR - 4u)
typedef enum {
	STORAGE_SLOT_FREE,		// all 0xFF
	STORAGE_SLOT_VALID,		// a complete record (magic, length, CRC, commit word)
	STORAGE_SLOT_TORN,		// our magic but not complete (a cut during a save)
	STORAGE_SLOT_OTHER,		// anything else (a torn erase, or someone else's data)
} storage_slot_t;
storage_slot_t storage_slot_check(const uint8_t slot[STORAGE_SLOT_SIZE]);

// Rewrite the erase unit at addr (aligned) with data (STORAGE_SECTOR bytes), through the journal. Skipped when the
// flash already holds exactly that. False, with nothing written, while an earlier save that failed can't be finished:
// each call tries to finish it first (docs/spec/settings-store.md 4). Also false when finishing it rewrote the sector
// and it doesn't hold data now, as data may be made from its old content: read it again and retry. Both hold for
// storage_write too, for every sector the range touches
bool storage_sector_write(uint32_t addr, const uint8_t *data);

// Write any range: each sector it touches is read into the shared buffer, merged and rewritten as above. False if
// the shared buffer is taken (a CPS write in progress) or the flash fails. buf NULL erases the range (all 0xFF),
// and len 0 writes nothing but tries to finish an earlier save (storage_pending)
bool storage_write(uint32_t addr, const void *buf, uint32_t len);
// Finish writes the flash keeps pending (hal_flash_t.sync); true when there was nothing to finish
bool storage_sync(void);

// The shared sector buffer (STORAGE_SECTOR bytes): NULL while someone else has it
uint8_t *storage_buffer_acquire(void);
void storage_buffer_release(void);

// The flash map, NULL without one
const hal_flash_map_t *storage_map(void);

// The staging area (hal_flash_map_t.staging_*) is shared by the TFTP codeplug write (docs/spec/tftp.md 4) and the fast
// codeplug protocol (docs/spec/cps-fast.md 7). The first word of its first sector says whose commit record is there;
// each one's boot resume leaves the other's record alone, and neither starts while the other holds the area
#define STORAGE_STAGE_MAGIC_TFTP	0x5452444Fu	// bytes 4F 44 52 54 in memory order
#define STORAGE_STAGE_MAGIC_CPSF	0x4652444Fu	// bytes 4F 44 52 46
// The staging area's size in whole sectors when the board has a usable one (on the flash, clear of the settings, the
// journal, both open-firmware images, the native area and the calibration window), else 0
uint32_t storage_staging_size(void);
// The voice prompt area's size (hal_flash_map_t voice_addr, docs/spec/voice-prompts.md 7) when the board has a usable
// one (whole sectors, on the flash, clear of every other area), else 0: the pack reader trusts nothing else
uint32_t storage_voice_size(void);
// The theme area's size (one sector), 0 if the board has none or it isn't clear of every other area
uint32_t storage_theme_size(void);

// --- The native codeplug area (docs/spec/codeplug-native.md 4) ---
// Its header sector, at STORAGE_NATIVE_PLAN (in an area smaller than that, at its start), starts with this magic (bytes
// 4F 44 52 4E, little endian). Nothing writes it yet; the magic is what tells our data from another firmware's there
#define STORAGE_NATIVE_MAGIC	0x4E52444Fu
typedef enum {
	STORAGE_NATIVE_BLANK,		// nothing there (or no native area in the map): nothing to do
	STORAGE_NATIVE_ERASED,		// our native data was there and is erased now
	STORAGE_NATIVE_FOREIGN,		// something that isn't ours (no magic in the header sector): left alone
	STORAGE_NATIVE_FAILED,		// no flash or map, the region isn't ours, or an erase failed
} storage_native_t;
// Empty the native area from its header sector on (factory reset): only when that part holds our data (the magic) or
// nothing. What is in front of it stays: the decision record, the banks' journal and the banks. The data sectors go
// first and the header sector last, so a cut in between leaves the magic and the reset can run again. Slow: one
// erase per sector that isn't blank (a 1 MB area: up to 256)
storage_native_t storage_native_erase(void);

// --- Deferred flash work: a task that must not wait for the flash (the UI) hands a job to the housekeeping task,
// which runs it from its loop (storage_job_poll, every 100 ms). One job at a time, posted from one task ---
typedef void (*storage_job_fn)(void *ctx);
// False while the last job is still pending or running
bool storage_job_post(storage_job_fn fn, void *ctx);
bool storage_job_busy(void);
// The housekeeping task: run the pending job, if any
void storage_job_poll(void);

typedef struct {
	uint32_t sector_writes;		// journaled rewrites done
	uint32_t sector_skips;		// rewrites skipped (same content)
	uint32_t replays;		// interrupted rewrites finished later (at boot, or before the next save)
	uint32_t dropped;		// interrupted rewrites given up after three failed starts
	uint32_t errors;		// flash operations that failed
	uint32_t foreign_refusals;	// writes refused because the region is foreign
	uint16_t foreign_slots;		// settings slots (and journal sectors) that were neither erased nor ours at boot
	bool pending;			// an interrupted rewrite isn't finished: saves are refused until it is
	bool claim_pending;
	bool range_foreign;		// storage_range_foreign()
} storage_stats_t;

void storage_get_stats(storage_stats_t *s);

// CRC-32 (IEEE 802.3, reflected, init and final XOR 0xFFFFFFFF); crc = 0 to start
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len);

#endif
