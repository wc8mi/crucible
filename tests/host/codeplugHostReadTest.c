// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What a host is given of a codeplug the radio cannot read in part: the open-firmware CPS, the fast codeplug protocol
// and codeplug.bin over TFTP, on a flash whose reads fail and on one with a save left unfinished at any flash call.
// Every reply is the codeplug as it was or as the save makes it, or a refusal, never erased or half-written bytes. A
// CPS reply whose header is out ends short. A host's write finishes the save first, so the sector can be written again.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "cps/cps_fast.h"
#include "cps/cps_openfw.h"
#include "debuglink/debuglink_proto.h"
#include "net/tftp_codeplug.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures, checks;
static char where[80] = "";

#define CHECK(cond) do { checks++; if (!(cond)) { \
	if (failures++ < 25) printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, where); } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define FLASH_SIZE	0x200000u
#define SECTOR		STORAGE_SECTOR
#define FL		0x020000u
#define STAGING		0x100000u

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = 0x19000u,
	.openfw_eeprom = 0, .openfw_flash = FL, .openfw_end = STAGING,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
	.staging_addr = STAGING, .staging_size = FLASH_SIZE - STAGING,
};
static band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };
const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 5, .flash = &sim_flash };

// Channels 1-128, zones, the settings area, channels 129 and up (none of them the VFO's sector: a CPS read shows the
// live VFO there)
static const uint32_t sectors[] = { 0x3000u, 0x8000u, CODEPLUG_KV_ADDR, 0x9B000u };
#define SECTORS		(sizeof sectors / sizeof sectors[0])

static uint8_t first[FLASH_SIZE], old[SECTOR], neu[SECTOR];
static uint32_t now = 1000;

// ---- the open-firmware CPS ----
static uint8_t out[0x9000];
static size_t out_len;

static void io_write(const uint8_t *buf, size_t len)
{
	if (out_len + len <= sizeof(out)) {
		memcpy(out + out_len, buf, len);
	}
	out_len += len;
}
static void io_reboot(bool save) { (void)save; }
static const cps_io_t io = { .write = io_write, .reboot = io_reboot };

static void cps(const uint8_t *req, size_t len)
{
	out_len = 0;
	cps_feed(req, len, now += 10);
	cps_feed(NULL, 0, now += 10);
}

static void cps_read(uint32_t addr, uint16_t len)
{
	uint8_t r[8] = { 'R', 1, (uint8_t)(addr >> 24), (uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr,
			 (uint8_t)(len >> 8), (uint8_t)len };
	cps(r, sizeof(r));
}

static bool cps_prepare(uint32_t addr)
{
	uint32_t s = addr / SECTOR;
	uint8_t r[5] = { 'X', 1, (uint8_t)(s >> 16), (uint8_t)(s >> 8), (uint8_t)s };
	cps(r, sizeof(r));
	return out_len == 2;
}

static bool cps_commit(void)
{
	uint8_t r[2] = { 'X', 3 };
	cps(r, sizeof(r));
	return out_len == 2;
}

// ---- the fast protocol ----
static uint8_t rep[1024];

static uint32_t g32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint8_t fast(uint8_t op, uint32_t addr, unsigned args)
{
	uint8_t r[8] = { op, (uint8_t)addr, (uint8_t)(addr >> 8), (uint8_t)(addr >> 16), (uint8_t)(addr >> 24), op == CPSF_OP_SUMS };
	memset(rep, 0, sizeof(rep));
	cps_fast_cmd(r, (uint16_t)(1u + args), rep, sizeof(rep), now += 10);
	return rep[0];
}

// ---- the answers ----

static bool is_a_state(const uint8_t *p, uint32_t len, uint32_t off)
{
	return memcmp(p, old + off, len) == 0 || memcmp(p, neu + off, len) == 0;
}

// Every reader on one sector; the number of refusals
static unsigned read_all(uint32_t s)
{
	unsigned no = 0;
	const uint16_t len[] = { 32, 1000, SECTOR };
	for (unsigned l = 0; l < 3; l++) {
		for (uint32_t off = 0; off + len[l] <= SECTOR; off += len[l]) {
			cps_read(s + off, len[l]);
			bool refused = out_len == 1 && out[0] == '-';
			no += refused;
			CHECK(refused || (out_len == 3u + len[l] && out[0] == 'R' && is_a_state(out + 3, len[l], off)));
		}
	}
	// two sectors in one read: the good one ahead of it doesn't let the header out
	cps_read(s - 512, 1024);
	CHECK((out_len == 1 && out[0] == '-') || (out_len == 1027 && is_a_state(out + 3 + 512, 512, 0)));

	uint32_t a = storage_crc32(0, old, SECTOR), b = storage_crc32(0, neu, SECTOR);
	uint8_t st = fast(CPSF_OP_SUMS, s, 5);
	no += st != DL_ST_OK;
	CHECK(st == DL_ST_OK ? g32(&rep[8]) == a || g32(&rep[8]) == b : rep[1] == CPSF_R_FLASH);
	st = fast(CPSF_OP_READ, s, 6);
	no += st != DL_ST_OK;
	CHECK(st == DL_ST_OK ? g32(&rep[8]) == a || g32(&rep[8]) == b : rep[1] == CPSF_R_FLASH);

	uint8_t t[512];
	for (uint32_t off = 0; off < SECTOR; off += sizeof(t)) {
		bool ok = tftp_codeplug_file.read(s + off, t, sizeof(t));
		no += !ok;
		CHECK(!ok || is_a_state(t, sizeof(t), off));
	}
	return no;
}

static void start(void)
{
	sim_flash_fault(SIM_NO_FAULT, 0);
	sim_flash_fail_reads(0, 0);
	sim_flash_bad_read(0, 0);
	storage_buffer_release();
	storage_init();
	settings_init();
	codeplug_init();
	cps_init(&io);
}

static void base(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	start();
	for (uint16_t n = 1; n <= 140; n += n == 40 ? 89 : 1) {
		channel_t c = { .rx_hz = 146000000u + n * 12500u, .tx_hz = 146000000u + n * 12500u, .mode = RADIO_MODE_FM };
		snprintf(c.name, sizeof(c.name), "Chan %u", n);
		CHECK(cp_done(codeplug_set_channel(n, &c)));
	}
	CHECK(cp_done(codeplug_kv_set(CODEPLUG_KEY_ARS_SERVER, "abc", 4)));
	memcpy(first, sim_flash_data, FLASH_SIZE);
}

static void again(void)
{
	memcpy(sim_flash_data, first, FLASH_SIZE);
	start();
}

// A save of the sector that fails at flash call k, or whose reads all fail from read k on, then hosts that read, and one
// that writes. False when the save has no such call
static bool unfinished(uint32_t s, bool reads, uint32_t k, unsigned writer, unsigned *refusals)
{
	again();
	memcpy(old, sim_flash_data + s, SECTOR);
	memcpy(neu, old, SECTOR);
	for (uint32_t i = 700; i < SECTOR; i += 900) {
		memset(neu + i, 0x3C, 40);
	}
	if (reads) {
		sim_flash_fail_reads(k, UINT32_MAX);
	} else {
		sim_flash_fault(SIM_FAIL, k);
	}
	bool saved = storage_sector_write(s, neu);
	bool hit = reads ? sim_flash_unread() != 0 : sim_flash_faulted();
	sim_flash_fault(SIM_NO_FAULT, 0);
	sim_flash_fail_reads(0, 0);
	snprintf(where, sizeof(where), "sector %05x, %s %u, writer %u", (unsigned)s, reads ? "reads from" : "call", (unsigned)k,
		 writer);
	*refusals += read_all(s) != 0;
	CHECK(!saved || memcmp(sim_flash_data + s, neu, SECTOR) == 0);

	// The host writes: the sector is whole first, and nothing of it is lost
	if (writer == 0) {
		CHECK(cps_prepare(s) && cps_commit());
	} else {
		uint8_t r[2] = { CPSF_OP_BEGIN, writer == 1 ? CPSF_MODE_STAGED : CPSF_MODE_DIRECT };
		CHECK(cps_fast_cmd(r, 2, rep, sizeof(rep), now += 10) != 0 && rep[0] == DL_ST_OK);
	}
	CHECK(is_a_state(sim_flash_data + s, SECTOR, 0));
	CHECK(read_all(s) == 0);
	fast(CPSF_OP_ABORT, 0, 0);
	return hit;
}

// Reads that fail inside a host's read: a refusal, or a reply that ends short after true bytes, and never anything after it
static void failing_reads(void)
{
	again();
	const uint32_t s = sectors[0];
	memcpy(old, sim_flash_data + s, SECTOR);
	memcpy(neu, old, SECTOR);
	unsigned refused = 0, ended = 0;
	for (uint32_t times = 1; times != 0; times = times == 1 ? UINT32_MAX : 0) {
		for (uint32_t k = 0;; k++) {
			snprintf(where, sizeof(where), "read %u, %u times", (unsigned)k, (unsigned)times);
			sim_flash_fail_reads(k, times);
			cps_read(s, 1000);
			bool hit = sim_flash_unread() != 0;
			sim_flash_fail_reads(0, 0);
			if (!hit) {
				CHECK(out_len == 1003);
				break;
			}
			if (out_len == 1) {
				CHECK(out[0] == '-');
				refused++;
			} else {
				CHECK(out[0] == 'R' && out_len > 3 && out_len < 1003 && memcmp(out + 3, old, out_len - 3) == 0);
				ended++;
			}
			cps_read(s, 1000);	// the next request is answered as ever
			CHECK(out_len == 1003 && memcmp(out + 3, old, 1000) == 0);
		}
	}
	CHECK(refused != 0 && ended != 0);

	// One bad spot late in the range: refused before the header
	strcpy(where, "bad spot");
	sim_flash_bad_read(s + 3000, 1);
	cps_read(s, SECTOR);
	CHECK(out_len == 1 && out[0] == '-');
	CHECK(!cps_prepare(s));
	CHECK(fast(CPSF_OP_READ, s, 6) == DL_ST_REFUSED && rep[1] == CPSF_R_FLASH);
	CHECK(fast(CPSF_OP_SUMS, s, 5) == DL_ST_REFUSED && rep[1] == CPSF_R_FLASH);
	uint8_t t[512];
	CHECK(!tftp_codeplug_file.read(s + 2900, t, sizeof(t)));
	CHECK(tftp_codeplug_file.read(s, t, sizeof(t)) && memcmp(t, old, sizeof(t)) == 0);
	sim_flash_bad_read(0, 0);
	CHECK(cps_prepare(s) && cps_commit());

	// A flash that answers nothing from the start: every reader refuses
	strcpy(where, "silent at start");
	sim_flash_fail_reads(0, UINT32_MAX);
	storage_init();
	codeplug_init();
	cps_read(s, 32);
	CHECK(out_len == 1 && out[0] == '-');
	CHECK(fast(CPSF_OP_READ, s, 6) != DL_ST_OK);
	CHECK(!tftp_codeplug_file.read(s, t, sizeof(t)));
	// The radio shows its built-in channels, as it always did, but knows that they stand for something not read: no
	// answer says "no such channel" or "no zones", and no edit is taken
	channel_t c, before;
	CHECK(!storage_ready() && !storage_pending());
	CHECK(codeplug_source() == CODEPLUG_BUILTIN && cp_good(codeplug_channel(1, &c)));
	CHECK(cp_is_unread(codeplug_channel(900, &before)));
	CHECK(cp_is_unread(codeplug_channels_known()) && cp_is_unread(codeplug_zones_known()));
	uint32_t written = sim_flash_units();
	CHECK(cp_code(codeplug_set_channel(1, &c)) == CP_UNREAD);
	CHECK(cp_code(codeplug_set_channel(900, &c)) == CP_UNREAD);
	CHECK(sim_flash_units() == written);
	// The chip answers again: a start reads the codeplug that was there all along
	sim_flash_fail_reads(0, 0);
	storage_init();
	codeplug_init();
	CHECK(cp_good(codeplug_channels_known()) && memcmp(&sim_flash_data[s], old, SECTOR) == 0);
}

int main(void)
{
	base();
	unsigned refusals = 0, saves = 0;
	for (unsigned i = 0; i < SECTORS; i++) {
		for (unsigned writer = 0; writer < 3; writer++) {
			for (unsigned reads = 0; reads < 2; reads++) {
				for (uint32_t k = 0; unfinished(sectors[i], reads != 0, k, writer, &refusals); k++) {
					saves++;
				}
			}
		}
	}
	CHECK(refusals != 0);
	failing_reads();
	sim_flash_free();
	printf("# codeplugHostReadTest: %d checks, %d failures; %u failed saves, %u of them with a refused read\n", checks,
	       failures, saves, refusals);
	return failures ? 1 : 0;
}
