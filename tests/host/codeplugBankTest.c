// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Everything that reads or writes the codeplug, with the codeplug in the open-firmware images and in each bank
// (docs/spec/settings-store.md 4.1). The same steps run in each place with other codeplugs in the other two, and must
// give the same answers and the same codeplug, and change nothing else. The writers that only know the open-firmware
// images are refused while a bank is in use. Built with CONFIG_CODEPLUG_BANKS on and off: both print a checksum of the
// answers and of every flash call on the open-firmware images, and the Makefile compares the two
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_modes.h"
#include "codeplug/codeplug_tag.h"
#include "cps/cps_fast.h"
#include "cps/cps_openfw.h"
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "net/tftp_codeplug.h"
#include "net/tftp_iddb.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define SECTOR		STORAGE_SECTOR
#define EE		0x1000u		// the images don't start at 0, so an offset taken for an address shows
#define FL		(EE + 0x20000u)
#define FL_END		(FL + 0xC0000u)
#define SETTINGS	(EE + 0x11000u)
#define JOURNAL		(EE + 0x19000u)
#define CAL		(EE + 0x10000u)
#define NATIVE		FL_END
#define NATIVE_SIZE	(STORAGE_NATIVE_PLAN + 0x4000u)
#define STAGING		(NATIVE + NATIVE_SIZE)
#define THEME		(STAGING + 0x30000u)
#define FLASH_SIZE	(THEME + SECTOR)

static const hal_flash_map_t map = {
	.settings_addr = SETTINGS, .settings_size = 0x8000u, .journal_addr = JOURNAL,
	.openfw_eeprom = EE, .openfw_flash = FL, .openfw_end = FL_END,
	.calibration_addr = CAL, .calibration_size = 0x200u,
	.native_addr = NATIVE, .native_size = NATIVE_SIZE,
	.staging_addr = STAGING, .staging_size = 0x30000u,
	.theme_addr = THEME, .theme_size = SECTOR,
};

// The simulated flash behind a checksum of each call and its data
static uint32_t trace, calls;
static bool note(uint8_t op, uint32_t addr, uint32_t len, const void *data, bool ok)
{
	const uint32_t call[3] = { op | (uint32_t)ok << 8, addr, len };
	trace = storage_crc32(storage_crc32(trace, call, sizeof(call)), data, data != NULL ? len : 0);
	calls++;
	return ok;
}
static bool t_init(void) { return true; }
static bool t_read(uint32_t a, void *b, uint32_t n)
{
	bool ok = sim_flash.read(a, b, n);
	return note(1, a, n, ok ? b : NULL, ok);
}
static bool t_write(uint32_t a, const void *b, uint32_t n) { return note(2, a, n, b, sim_flash.write(a, b, n)); }
static bool t_erase(uint32_t a) { return note(3, a, 0, NULL, sim_flash.erase(a)); }
static hal_flash_t flash = { .init = t_init, .erase_size = SECTOR, .read = t_read, .write = t_write, .erase = t_erase };

static band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };
static const uint8_t legacy[5] = { 0, 0, 2, 5, 6 };
const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 7, .power_legacy_count = 5,
			.power_legacy = legacy, .flash = &flash };

// --- the three places ---

enum { ON_A, ON_P, ON_Q, PLACES };
#define RUNS	4u
// The runs of sectors that hold a codeplug, in the order a bank keeps them: written down apart from the code under test
static const struct { uint32_t addr, size; } run[RUNS] = {
	{ EE, 0xB000u }, { EE + 0xE000u, 0x1000u }, { FL, 0x2000u }, { FL + 0x7B000u, 0x14000u },
};
#define CP_SIZE		0x22000u
static const uint32_t bank[PLACES] = { 0, NATIVE + STORAGE_BANK_P_AT, NATIVE + STORAGE_BANK_Q_AT };

static void get_cp(unsigned p, const uint8_t *from, uint8_t *cp)
{
	uint32_t at = 0;
	for (unsigned i = 0; i < RUNS; at += run[i++].size) {
		memcpy(cp + at, from + (p == ON_A ? run[i].addr : bank[p] + at), run[i].size);
	}
}

static void put_cp(unsigned p, const uint8_t *cp)
{
	uint32_t at = 0;
	for (unsigned i = 0; i < RUNS; at += run[i++].size) {
		memcpy(sim_flash_data + (p == ON_A ? run[i].addr : bank[p] + at), cp + at, run[i].size);
	}
}

static bool start_on(unsigned p)
{
	sim_flash_power_on();
	storage_buffer_release();
#if CONFIG_CODEPLUG_BANKS
	return storage_mount() && storage_start((storage_place_t)(STORAGE_PLACE_A + p));
#else
	return p == ON_A && storage_init();
#endif
}

// --- the programs ---

static uint8_t out[8192];
static size_t out_len;
static uint32_t now = 1000;
static void io_write(const uint8_t *b, size_t n)
{
	if (out_len + n <= sizeof(out)) {
		memcpy(out + out_len, b, n);
	}
	out_len += n;
}
static void io_reboot(bool save) { (void)save; }
static const cps_io_t io = { .write = io_write, .reboot = io_reboot };

static void request(const uint8_t *b, size_t n)
{
	out_len = 0;
	cps_feed(b, n, now);
	for (unsigned i = 0; i < CPS_STALL_MS / 5 + 3 && out_len == 0; i++) {
		now += 5;
		cps_feed(NULL, 0, now);
	}
	now++;
}

static bool cps_read(uint8_t area, uint32_t addr, uint32_t n)
{
	const uint8_t r[8] = { 'R', area, (uint8_t)(addr >> 24), (uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr,
			       (uint8_t)(n >> 8), (uint8_t)n };
	request(r, sizeof(r));
	return out_len == 3u + n && out[0] == 'R';
}

#if CONFIG_CODEPLUG_BANKS
static bool cps_prepare(uint32_t addr)
{
	uint32_t s = addr / SECTOR;
	const uint8_t r[5] = { 'X', 1, (uint8_t)(s >> 16), (uint8_t)(s >> 8), (uint8_t)s };
	request(r, sizeof(r));
	return out_len == 2 && out[0] == 'X';
}

static bool cps_data(uint32_t addr, uint8_t v)
{
	const uint8_t r[9] = { 'X', 2, (uint8_t)(addr >> 24), (uint8_t)(addr >> 16), (uint8_t)(addr >> 8), (uint8_t)addr, 0, 1, v };
	request(r, sizeof(r));
	return out_len == 2 && out[0] == 'X';
}

static bool cps_commit(void)
{
	const uint8_t r[2] = { 'X', 3 };
	request(r, sizeof(r));
	return out_len == 2 && out[0] == 'X';
}

#endif

static uint8_t rep[DL_REPLY_MAX];
static size_t rep_len;
static void p32(uint8_t *p, uint32_t v)
{
	for (unsigned i = 0; i < 4; i++) {
		p[i] = (uint8_t)(v >> (8 * i));
	}
}
static uint8_t fast(const uint8_t *r, size_t n)
{
	memset(rep, 0, sizeof(rep));
	rep_len = cps_fast_cmd(r, (uint16_t)n, rep, sizeof(rep), now++);
	return rep[0];
}
#if CONFIG_CODEPLUG_BANKS
static uint8_t fast_begin(uint8_t mode, uint8_t area)
{
	const uint8_t r[3] = { CPSF_OP_BEGIN, mode, area };
	return fast(r, sizeof(r));
}
static uint8_t fast_op(uint8_t op) { return fast(&op, 1); }
#endif

static uint8_t cpkv(uint8_t op, uint16_t key, uint8_t v)
{
	const uint8_t r[6] = { op, (uint8_t)key, (uint8_t)(key >> 8), 0, 0, v };
	rep_len = debuglink_cmd_cpkv(r, op == DL_CPKV_SET ? 6 : op == DL_CPKV_GET ? 5 : 3, rep, sizeof(rep));
	return rep[0];
}

static bool boot(unsigned p)
{
	bool ok = start_on(p);
	settings_init();
	codeplug_init();
	cps_init(&io);
	return ok;
}

// --- the codeplugs ---

// Edits, each one call into the codeplug's code. false: refused
#define EDITS	24u
static bool edit(unsigned e, unsigned seed)
{
	channel_t c;
	zone_t z;
	contact_t ct;
	listen_list_t l;
	memset(&c, 0, sizeof(c));
	memset(&z, 0, sizeof(z));
	memset(&l, 0, sizeof(l));
	snprintf(c.name, sizeof(c.name), "Ch %u %u", e, seed);
	c.rx_hz = c.tx_hz = 145000000u + (e * 7u + seed) * 12500u;
	c.power = (uint8_t)((e + seed) % 7u);
	c.timeslot = 1;
	c.mode = e % 2u != 0 ? RADIO_MODE_DMR : RADIO_MODE_FM;
	snprintf(z.name, sizeof(z.name), "Zone %u %u", e, seed);
	z.count = 3;
	z.channels[0] = 1; z.channels[1] = 200; z.channels[2] = 1000;
	ct = (contact_t){ .id = 100u + e + seed, .type = CONTACT_GROUP };
	snprintf(ct.name, sizeof(ct.name), "TG %u %u", e, seed);
	snprintf(l.name, sizeof(l.name), "List %u", seed);
	l.count = 2;
	l.contacts[0] = 1; l.contacts[1] = 1024;
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_NXDN, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };
	const uint8_t v[4] = { (uint8_t)seed, 2, 3, 4 };
	uint16_t keys[CODEPLUG_QUICK_KEYS];
	switch (e) {
	case 0: return codeplug_set_channel(1, &c);
	case 1: return codeplug_set_channel(128, &c);	// the last in the EEPROM image
	case 2: return codeplug_set_channel(129, &c);	// the first in the flash image
	case 3: return codeplug_set_channel(200, &c);
	case 4: return codeplug_set_channel(1000, &c);
	case 5: return codeplug_set_channel(1024, &c);
	case 6: return codeplug_set_zone(0, &z);
	case 7: return codeplug_set_zone(1, &z);
	case 8: return codeplug_set_contact(1, &ct);
	case 9: return codeplug_set_contact(1024, &ct);
	case 10: return codeplug_set_listen_list(1, &l);
	case 11: return codeplug_set_listen_list(76, &l);
	case 12: return codeplug_set_dmr_id(3100000u + seed);
	case 13: return codeplug_set_radio_name(z.name);
	case 14: return codeplug_set_boot_text(c.name, z.name);
	case 15:
		for (unsigned i = 0; i < CODEPLUG_QUICK_KEYS; i++) {
			keys[i] = (uint16_t)(i + seed);
		}
		return codeplug_set_quick_keys(keys);
	case 16: return codeplug_kv_set(CODEPLUG_KEY_IP_GATEWAY, v, 4);
	case 17: return codeplug_kv_set(CODEPLUG_KEY_ARS_SERVER, v, 4);
	case 18: return codeplug_tag_write(200, "Ch 3 9", &t, v, 4);
	case 19: return codeplug_base_copy(1000, 129);
	case 20: return codeplug_kv_remove(CODEPLUG_KEY_IP_GATEWAY);
	case 21: return codeplug_delete_channel(200);
	case 22: return codeplug_delete_zone(1);
	default: return codeplug_delete_contact(1024) && codeplug_delete_listen_list(76);
	}
}

static uint8_t cp1[CP_SIZE], cp2[CP_SIZE], cp3[CP_SIZE];
static uint8_t base_image[FLASH_SIZE], was[FLASH_SIZE];

static void make(void)
{
	flash.map = &map;
	flash.size = FLASH_SIZE;
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(boot(ON_A));
	settings_t *w = settings_begin();
	w->vfo_rx_hz = w->vfo_tx_hz = 146520000;	// a live VFO, which the programs' reads show in its record
	settings_end(now);
	settings_flush();
	memcpy(base_image, sim_flash_data, FLASH_SIZE);
	base_image[EE + 0x1588u] = 'P';		// an APRS configuration, which only a program can make
	base_image[EE + 0x1588u + 0x3Eu] = 0x53;
	base_image[EE + 0x1588u + 0x3Fu] = 0x41;
	for (unsigned k = 0; k < 3; k++) {
		memcpy(sim_flash_data, base_image, FLASH_SIZE);
		CHECK(boot(ON_A));
		for (unsigned e = 0; e < (k == 0 ? 20u : 16u); e++) {
			CHECK(edit(e, 9u + 60u * k));
		}
#if CONFIG_APRS_AFSK
		CHECK(codeplug_set_aprs_path(1, "WIDE1-1", k == 0 ? "WIDE2-1" : ""));
#endif
		// The bytes a program's VFO record has that this firmware doesn't know
		memcpy(sim_flash_data + EE + 0x7590u, sim_flash_data + EE + 0x3790u, CODEPLUG_OPENFW_CHANNEL_SIZE);
		for (unsigned i = 24; i < CODEPLUG_OPENFW_CHANNEL_SIZE; i++) {
			sim_flash_data[EE + 0x7590u + i] = (uint8_t)(0x31u * (k + 1u) + i);
		}
		if (k == 0) {
			// A key twice, as another program could write it: only its first entry counts
			uint8_t *kv = sim_flash_data + EE + CODEPLUG_KV_ADDR, *d = kv + kv[5];
			CHECK((d[0] | d[1] << 8) == CODEPLUG_KEY_IP_GATEWAY);
			d[0] = (uint8_t)CODEPLUG_KEY_ARS_SERVER;
			d[1] = (uint8_t)(CODEPLUG_KEY_ARS_SERVER >> 8);
			p32(&kv[8], storage_crc32(0, d, (uint32_t)(kv[6] | kv[7] << 8)));
			CHECK(codeplug_kv_check(kv) == CODEPLUG_KV_VALID);
		}
		get_cp(ON_A, sim_flash_data, k == 0 ? cp1 : k == 1 ? cp2 : cp3);
	}
	CHECK(memcmp(cp1, cp2, CP_SIZE) != 0 && memcmp(cp2, cp3, CP_SIZE) != 0);
	// What isn't codeplug: in the gaps between the runs, the calibration and the reserved native part
	for (uint32_t a = EE + 0xB000u; a < EE + 0xE000u; a++) {
		base_image[a] = (uint8_t)(a * 5u);
	}
	for (uint32_t a = FL + 0x2000u; a < FL_END; a++) {
		base_image[a] = a - FL < 0x7B000u || a - FL >= 0x8F000u ? (uint8_t)(a * 3u + (a >> 8)) : 0xFFu;
	}
	for (uint32_t a = 0; a < 0x200u; a++) {
		base_image[CAL + a] = (uint8_t)(a ^ 0x5Au);
	}
}

// The codeplug at place p, another one in each of the other two
static void setup(unsigned p, const uint8_t *cp)
{
	memcpy(sim_flash_data, base_image, FLASH_SIZE);
	put_cp((p + 1u) % PLACES, cp2);
	put_cp((p + 2u) % PLACES, cp3);
	put_cp(p, cp);
	memcpy(was, sim_flash_data, FLASH_SIZE);
}

// Whether nothing changed but the codeplug at place p (p >= PLACES: not that either) and the journal p uses
static bool rest_same(unsigned p)
{
	for (uint32_t s = 0; s < FLASH_SIZE; s += SECTOR) {
		uint32_t j = p % PLACES == ON_A ? JOURNAL : NATIVE + STORAGE_JOURNAL_AT;
		bool may = s - j < 2u * SECTOR;
		if (p == ON_A) {
			for (unsigned i = 0; i < RUNS; i++) {
				may = may || s - run[i].addr < run[i].size;
			}
		} else if (p < PLACES) {
			may = may || s - bank[p] < CP_SIZE;
		}
		if (!may && memcmp(sim_flash_data + s, was + s, SECTOR) != 0) {
			printf("# changed: the sector at %06x\n", (unsigned)s);
			return false;
		}
	}
	return true;
}

// --- the same answers everywhere ---

static uint32_t sum;
static void add(const void *b, size_t n) { sum = storage_crc32(sum, b, (uint32_t)n); }
static void add_ok(bool ok) { add(&ok, 1); }

static bool each_contact(uint16_t i, const contact_t *c, void *ctx)
{
	(void)ctx;
	if (c != NULL) {
		add(&i, 2);
		add(c->name, strlen(c->name));
		add(&c->id, 4);
	}
	return true;
}

// Every read of the codeplug's own code; its answers go into sum
static void read_codeplug(void)
{
	channel_t c;
	zone_t z;
	listen_list_t l;
	contact_t ct;
	char a[CODEPLUG_NAME_LEN + 1], b[CODEPLUG_NAME_LEN + 1];
	uint8_t v[64];

	CHECK(codeplug_source() == CODEPLUG_OPENFW && !codeplug_foreign());
	for (uint16_t n = 1; n <= 1024; n++) {
		memset(&c, 0, sizeof(c));
		if (codeplug_channel(n, &c)) {
			add(&n, 2);
			add(&c, sizeof(c));
			memset(a, 0, sizeof(a));
			add_ok(codeplug_channel_name(n, a));
			add(a, sizeof(a));
			memset(v, 0, sizeof(v));
			int k = codeplug_tag_params(n, &c, v, 8);
			add(&k, sizeof(k));
			add(v, 8);
		}
	}
	for (uint16_t n = 0; n < codeplug_zone_count(); n++) {
		memset(&z, 0, sizeof(z));
		add_ok(codeplug_zone(n, &z));
		add(z.name, sizeof(z.name));
		add(z.channels, 2u * z.count);
	}
	add_ok(codeplug_contacts_each(each_contact, NULL));
	add_ok(codeplug_contact(1024, &ct));
	uint16_t at = codeplug_contact_find_index(117, true, NULL);
	add(&at, 2);
	for (uint16_t n = 1; n <= CODEPLUG_LISTS_MAX; n++) {
		memset(&l, 0, sizeof(l));
		add_ok(codeplug_listen_list(n, &l));
		add(&l, sizeof(l));
	}
	uint32_t id = codeplug_dmr_id();
	add(&id, 4);
	memset(a, 0, sizeof(a));
	memset(b, 0, sizeof(b));
	codeplug_radio_name(a);
	add(a, strlen(a));
	codeplug_boot_text(a, b);
	add(a, strlen(a));
	add(b, strlen(b));
	uint16_t keys[CODEPLUG_QUICK_KEYS];
	add_ok(codeplug_quick_keys(keys));
	add(keys, sizeof(keys));
	codeplug_dmr_settings_t g;
	memset(&g, 0, sizeof(g));
	add_ok(codeplug_dmr_settings(&g));
	add(&g, sizeof(g));
#if CONFIG_APRS_AFSK
	codeplug_aprs_t ap;
	memset(&ap, 0, sizeof(ap));
	add_ok(codeplug_aprs(1, &ap));
	add(ap.path, sizeof(ap.path));
#endif
	codeplug_kv_cursor_t cur;
	uint16_t key;
	codeplug_kv_begin(&cur, 1, 0xFFFFu);
	for (int k; memset(v, 0, sizeof(v)), (k = codeplug_kv_next(&cur, &key, v, sizeof(v))) >= 0;) {
		add(&key, 2);
		add(v, sizeof(v));
	}
	add_ok(cpkv(DL_CPKV_GET, CODEPLUG_KEY_ARS_SERVER, 0) == DL_ST_OK);
	add(rep, rep_len);
}

// The programs' reads of the whole images. The bytes a place's codeplug has are in want, everything else is in flash
static uint8_t want[0x10000u + 0xC0000u];	// the EEPROM image, then the flash image
static void read_programs(unsigned p, const uint8_t *cp)
{
	static uint8_t got[SECTOR];
	uint32_t at = 0;

	memcpy(want, sim_flash_data + EE, 0x10000u);
	memcpy(want + 0x10000u, sim_flash_data + FL, 0xC0000u);
	for (unsigned i = 0; i < RUNS; at += run[i++].size) {
		uint32_t a = run[i].addr;
		memcpy(want + (a < FL ? a - EE : a - FL + 0x10000u), cp + at, run[i].size);
	}
	// VFO A shows the live VFO in these programs: its record is compared as the codeplug's bytes with the overlay
	cps_openfw_vfo_overlay(EE, want, 0x10000u);
	// Sizes that fall across the runs' edges and the program's own chunks
	static const uint32_t sizes[] = { 32, 999, 2045, 4096 };
	unsigned bad = 0;
	for (unsigned s = 0; s < 4; s++) {
		for (uint32_t a = 0; a < 0xD0000u; a += sizes[s]) {
			uint32_t phys = a < 0x10000u ? EE + a : FL + a - 0x10000u;
			uint32_t n = a < 0x10000u && 0x10000u - a < sizes[s] ? 0x10000u - a : 0xD0000u - a < sizes[s] ? 0xD0000u - a : sizes[s];
			bad += !cps_read(1, phys, n) || memcmp(out + 3, want + a, n) != 0;
			bad += a < 0x10000u && (!cps_read(2, a, n) || memcmp(out + 3, want + a, n) != 0);
			if (n != sizes[s] && a < 0x10000u) {	// on to the start of the flash image
				a = 0x10000u - sizes[s];
			}
		}
	}
	CHECK(bad == 0 && cps_read(1, EE + 0x7590u, CODEPLUG_OPENFW_CHANNEL_SIZE));
	add(out, out_len);
	for (uint32_t off = 0; off < 0xE0000u; off += off == 0xF000u ? 0x11000u : SECTOR) {	// no image from 0x10000 to 0x20000
		const uint8_t *w = want + (off < 0x10000u ? off : off - 0x10000u);
		uint8_t r[8] = { CPSF_OP_SUMS };
		p32(&r[1], off);
		r[5] = 1;
		if (fast(r, 6) != DL_ST_OK) {
			bad++;
			continue;
		}
		uint32_t crc = storage_crc32(0, w, SECTOR), n;
		memcpy(&n, &rep[8], 4);
		bad += n != crc;
		r[0] = CPSF_OP_READ;
		r[5] = r[6] = 0;
		bad += fast(r, 7) != DL_ST_OK || memcmp(&rep[8], &crc, 4) != 0;
	}
	CHECK(bad == 0);
	// codeplug.bin: the regions it carries, 0xFF between them
	static const uint32_t reg[][2] = { { 0x80, 0x6060 }, { 0x7500, 0xB000 }, { 0x20000, 0x211A0 }, { 0x9B000, 0xAEE60 } };
	uint32_t size;
	CHECK(tftp_codeplug_file.open_read(&size) && size == TFTP_CODEPLUG_SIZE);
	for (unsigned i = 0; i < 4; i++) {
		for (uint32_t off = reg[i][0]; off < reg[i][1]; off += 512) {
			uint32_t n = reg[i][1] - off < 512 ? reg[i][1] - off : 512;
			const uint8_t *w = off < 0x10000u ? (cp + off) : want + off - 0x10000u;
			bad += !tftp_codeplug_file.read(off, got, (uint16_t)n) || memcmp(got, w, n) != 0;
		}
	}
	CHECK(bad == 0);
	(void)p;
}

static uint32_t want_sum;
static uint8_t edited[CP_SIZE];
static void test_same(unsigned p)
{
	static uint8_t now_cp[CP_SIZE];

	setup(p, cp1);
	CHECK(boot(p));
	sum = 0;
	read_codeplug();
	read_programs(p, cp1);
	CHECK(rest_same(PLACES + p));
	// Every edit once more with other values, the reads between them
	for (unsigned e = 0; e < EDITS; e++) {
		if (!edit(e == 18 ? 18 : e, 9u + e)) {
			failures++;
			printf("FAIL edit %u refused, place %u\n", e, p);
		}
		read_codeplug();
	}
	get_cp(p, sim_flash_data, now_cp);
	read_programs(p, now_cp);
	CHECK(rest_same(p));
	if (p == ON_A) {
		want_sum = sum;
		memcpy(edited, now_cp, CP_SIZE);
		CHECK(memcmp(edited, cp1, CP_SIZE) != 0);
	}
	CHECK(sum == want_sum);
	CHECK(memcmp(edited, now_cp, CP_SIZE) == 0);
	// The same after a start
	CHECK(boot(p));
	uint32_t s = sum = 0;
	read_codeplug();
	s = sum;
	CHECK(boot(p));
	sum = 0;
	read_codeplug();
	CHECK(s == sum && sim_flash_violations() == 0);
}

// --- a failed read, and the reply's header ---

static void test_bad_read(unsigned p)
{
	const uint32_t at = p == ON_A ? EE + 0x3000u : bank[p] + 0x3000u;
	setup(p, cp1);
	CHECK(boot(p));
	for (unsigned i = 0; i < 4; i++) {
		static const uint32_t off[] = { 0, 1, 1000, 2044 };
		sim_flash_bad_read(at + off[i], 1);
		CHECK(!cps_read(1, EE + 0x3000u, 2045) && out_len == 1 && out[0] == '-');
		CHECK(!cps_read(2, 0x3000u, 2045) && out_len == 1 && out[0] == '-');
		uint8_t r[8] = { CPSF_OP_SUMS, 0, 0x30, 0, 0, 1 };
		CHECK(fast(r, 6) == DL_ST_REFUSED && rep[1] == CPSF_R_FLASH);
		r[0] = CPSF_OP_READ;
		r[5] = 0;
		CHECK(fast(r, 7) == DL_ST_REFUSED && rep[1] == CPSF_R_FLASH);
		uint8_t b[512];
		CHECK(!tftp_codeplug_file.read(0x3000u + (off[i] & ~511u), b, 512));
	}
	sim_flash_bad_read(0, 0);
	CHECK(cps_read(1, EE + 0x3000u, 2045));
}

#if CONFIG_CODEPLUG_BANKS
// --- with a bank in use ---

// The programs that write a whole codeplug know the open-firmware images only. p PLACES: the place isn't known
static void test_refused(unsigned p)
{
	const char *msg;
	storage_place_t place = p == PLACES ? STORAGE_PLACE_NONE : (storage_place_t)(STORAGE_PLACE_A + p);

	setup(p % PLACES, cp1);
	sim_flash_power_on();
	storage_buffer_release();
	CHECK(storage_mount() && storage_start(place));
	settings_init();
	codeplug_init();
	cps_init(&io);
	unsigned bad = 0;
	for (unsigned i = 0; i < RUNS; i++) {
		for (uint32_t s = run[i].addr; s < run[i].addr + run[i].size; s += SECTOR) {
			bad += cps_prepare(s) || cps_commit();
		}
	}
	for (uint32_t s = NATIVE; s < NATIVE + STORAGE_NATIVE_PLAN; s += SECTOR) {
		bad += cps_prepare(s);
	}
	CHECK(bad == 0);
	for (uint8_t m = CPSF_MODE_DIRECT; m <= CPSF_MODE_STAGED; m++) {
		CHECK(fast_begin(m, CPSF_AREA_IMAGE) == DL_ST_REFUSED && rep[1] == CPSF_R_STORAGE);
	}
	tftp_codeplug_allow_write(true);
	msg = NULL;
	CHECK(tftp_codeplug_file.open_write(0, &msg) == TFTP_FAIL(TFTP_ERR_ACCESS) && msg != NULL);
	msg = NULL;
	CHECK(tftp_iddb_file.open_write(0, &msg) == TFTP_FAIL(TFTP_ERR_ACCESS) && msg != NULL);
	uint8_t h[TFTP_IDDB_HEADER];
	memcpy(h, "Id-\x5A" "100\0\x01\0\0\0", sizeof(h));
	uint32_t end;
	msg = NULL;
	CHECK(tftp_iddb_header_ok(h, &end, &msg));
	CHECK(tftp_iddb_begin(h, &msg) == TFTP_FAIL(TFTP_ERR_ACCESS) && msg != NULL);
	CHECK(cpkv(DL_CPKV_SET, CODEPLUG_KEY_ARS_SERVER, 7) == DL_ST_REFUSED && rep_len == 1);
	CHECK(cpkv(DL_CPKV_REMOVE, CODEPLUG_KEY_ARS_SERVER, 0) == DL_ST_REFUSED && rep_len == 1);
	static uint8_t ff[SECTOR];
	memset(ff, 0xFF, sizeof(ff));	// also what the commit would keep and call done
	CHECK(!codeplug_kv_commit(EE + CODEPLUG_KV_ADDR, ff));
	CHECK(rest_same(PLACES + p % PLACES));
	// The theme isn't codeplug
	CHECK(fast_begin(CPSF_MODE_DIRECT, CPSF_AREA_THEME) == DL_ST_OK && fast_op(CPSF_OP_ABORT) == DL_ST_OK);
	// Nor is the calibration, which stays writable except where nothing is
	bool cal = cps_prepare(CAL) && cps_data(CAL + 4u, 0x77) && cps_commit();
	CHECK(cal == (p != PLACES) && (sim_flash_data[CAL + 4u] == 0x77) == cal);
	sim_flash_data[CAL + 4u] = was[CAL + 4u];
	CHECK(rest_same(PLACES + p % PLACES));
}

// A finished or half finished old transfer waits for the next start on the open-firmware images, and is done there
static void test_resume(void)
{
	static uint8_t cut_at[FLASH_SIZE];
	for (unsigned k = 0; k < 2; k++) {
		setup(ON_A, cp1);
		CHECK(boot(ON_A));
		if (k == 0) {
			static uint8_t b[SECTOR];
			CHECK(fast_begin(CPSF_MODE_STAGED, CPSF_AREA_IMAGE) == DL_ST_OK);
			uint8_t r[12] = { CPSF_OP_BLOCK, 0, 0x30, 0, 0, CPSF_FMT_BLANK };
			memset(b, 0xFF, SECTOR);
			p32(&r[8], storage_crc32(0, b, SECTOR));
			CHECK(fast(r, sizeof(r)) == DL_ST_OK);
			if (fast_op(CPSF_OP_END) != DL_ST_OK) {
				CHECK(rep[0] == DL_ST_OK);
			}
			CHECK(fast_op(CPSF_OP_COMMIT) == DL_ST_OK);
		} else {
			const char *msg = NULL;
			uint32_t size;
			static uint8_t file[TFTP_CODEPLUG_SIZE];
			tftp_codeplug_allow_write(true);
			CHECK(tftp_codeplug_file.open_read(&size) && size == sizeof(file));
			for (uint32_t off = 0; off < size; off += 512) {
				CHECK(tftp_codeplug_file.read(off, file + off, (uint16_t)(size - off < 512 ? size - off : 512)));
			}
			file[0x9000] ^= 1;
			CHECK(tftp_codeplug_file.open_write(size, &msg) == TFTP_OK);
			for (uint32_t off = 0; off < size; off += 512) {
				CHECK(tftp_codeplug_file.write(off, file + off, (uint16_t)(size - off < 512 ? size - off : 512), &msg) == TFTP_OK);
			}
			CHECK(tftp_codeplug_file.commit(size, &msg) == TFTP_PENDING);
		}
		memcpy(cut_at, sim_flash_data, FLASH_SIZE);
		for (unsigned p = 0; p < 3; p++) {	// a bank, the other one, then a place not known
			CHECK(p == 2 ? storage_mount() && storage_start(STORAGE_PLACE_NONE) : start_on(ON_P + p));
			CHECK(!cps_fast_resume() && !tftp_codeplug_resume());
			CHECK(!cps_fast_staging_busy() || k == 0);
			CHECK(memcmp(sim_flash_data, cut_at, FLASH_SIZE) == 0);
		}
		CHECK(start_on(ON_A) && (k == 0 ? cps_fast_resume() : tftp_codeplug_resume()));
		// The record is gone, and the codeplug has the change
		CHECK(sim_flash_data[STAGING] == 0xFF && !cps_fast_resume() && !tftp_codeplug_resume());
		CHECK(sim_flash_data[k == 0 ? EE + 0x3790u : EE + 0x9000u] == (k == 0 ? 0xFF : (uint8_t)(cut_at[EE + 0x9000u] ^ 1u)));
	}
}

// Where the place isn't known there is no codeplug, and nothing is written
static void test_unknown(void)
{
	setup(ON_A, cp1);
	sim_flash_power_on();
	CHECK(storage_mount() && storage_start(STORAGE_PLACE_NONE));
	settings_init();
	CHECK(codeplug_init() != CODEPLUG_OPENFW);
	cps_init(&io);
	memcpy(was, sim_flash_data, FLASH_SIZE);
	for (unsigned e = 0; e < EDITS; e++) {
		if (edit(e, 3)) {
			failures++;
			printf("FAIL edit %u taken with no place known\n", e);
		}
	}
	uint32_t id;
	CHECK(!codeplug_kv_get_id(CODEPLUG_KEY_ARS_SERVER, &id));
	CHECK(!cps_read(1, EE + 0x3000u, 32) && out_len == 1 && !cps_read(2, 0xE000u - 16u, 32) && out_len == 1);
	CHECK(cps_read(1, CAL, 32) && cps_read(2, 0xB000u, 32));
	uint8_t b[64];
	CHECK(!tftp_codeplug_file.read(0x3000u, b, 64));
	CHECK(memcmp(sim_flash_data, was, FLASH_SIZE) == 0);
}

// The former power levels: only in the open-firmware images; tried again where the place isn't known
static void test_migrate(void)
{
	setup(ON_A, cp1);
	sim_flash_power_on();
	CHECK(storage_mount() && storage_start(STORAGE_PLACE_NONE));
	codeplug_init();
	CHECK(codeplug_power_migrate(5) == CODEPLUG_MIGRATE_FAILED && codeplug_power_migrate(0) == CODEPLUG_MIGRATE_FAILED);
	CHECK(codeplug_power_migrate(7) == CODEPLUG_MIGRATE_NONE);	// nothing to do stays nothing to do
	CHECK(memcmp(sim_flash_data, was, FLASH_SIZE) == 0);
	for (unsigned p = ON_P; p <= ON_Q; p++) {
		CHECK(start_on(p));
		codeplug_init();
		CHECK(codeplug_power_migrate(5) == CODEPLUG_MIGRATE_NONE && codeplug_power_migrate(0) == CODEPLUG_MIGRATE_NONE);
		CHECK(memcmp(sim_flash_data, was, FLASH_SIZE) == 0);
	}
	// The next normal start on the open-firmware images does it
	CHECK(boot(ON_A) && codeplug_power_migrate(5) == CODEPLUG_MIGRATE_DONE);
	CHECK(memcmp(sim_flash_data, was, FLASH_SIZE) != 0 && rest_same(ON_A));
}

// A power cut at the same step of the same edit leaves the same codeplug in a bank as in the open-firmware images
static void test_cuts(void)
{
	static uint8_t on_a[CP_SIZE], on_b[CP_SIZE];
	unsigned n = 0, bad = 0, torn = 0;
	for (unsigned e = 0; e < EDITS; e++) {
		for (uint32_t cut = 1, done = 0; done == 0; cut += 1361u) {
			for (unsigned k = 0; k < 2; k++) {
				unsigned p = k == 0 ? ON_A : ON_P + e % 2u;
				setup(p, cp1);
				CHECK(boot(p));
				sim_flash_cut_after(cut);
				edit(e, 70);
				done += !sim_flash_is_cut();
				CHECK(boot(p));
				get_cp(p, sim_flash_data, k == 0 ? on_a : on_b);
				if (!rest_same(p)) {
					bad++;
				}
			}
			n++;
			torn += memcmp(on_a, cp1, CP_SIZE) != 0;
			if (memcmp(on_a, on_b, CP_SIZE) != 0 || done == 1) {
				bad++;
			}
			done = done != 0;
		}
	}
	CHECK(bad == 0 && n > 100 && torn > EDITS);
	printf("# %u power cuts in %u edits: %u wrong\n", n, EDITS, bad);
}
#endif

#if CONFIG_CODEPLUG_BANKS
// A map with the open-firmware images high in the flash and sectors right below the flash image that no writer here may
// ever take, whatever the place
static void test_other_map(void)
{
	static const hal_flash_map_t far = {
		.settings_addr = 0x711000u, .settings_size = 0x8000u, .journal_addr = 0x719000u,
		.openfw_eeprom = 0x700000u, .openfw_flash = 0x720000u, .openfw_end = 0x7F0000u,
		.native_addr = 0xF00000u, .native_size = 0x100000u,
	};
	flash.map = &far;
	flash.size = 0x1000000u;
	sim_flash_create(flash.size, &far);
	for (uint32_t s = 0x71B000u; s < 0x720000u; s++) {
		sim_flash_data[s] = (uint8_t)(s >> 3);
	}
	uint32_t at = 0, bad = 0;
	for (unsigned i = 0; i < RUNS; at += run[i++].size) {
		uint32_t a = run[i].addr < FL ? 0x700000u + run[i].addr - EE : 0x720000u + run[i].addr - FL;
		memcpy(sim_flash_data + a, cp2 + at, run[i].size);
		memcpy(sim_flash_data + 0xF20000u + at, cp1 + at, run[i].size);
	}
	CHECK(start_on(ON_P));
	settings_init();
	codeplug_init();
	cps_init(&io);
	channel_t c;
	CHECK(codeplug_channel(1024, &c) && strcmp(c.name, "Ch 5 9") == 0);
	CHECK(cps_read(1, 0x71FFF0u, 32) && memcmp(out + 3, sim_flash_data + 0x71FFF0u, 16) == 0 &&
	      memcmp(out + 19, sim_flash_data + 0xF20000u + 0xC000u, 16) == 0);
	for (unsigned p = 0; p <= PLACES; p++) {
		CHECK(p == PLACES ? storage_mount() && storage_start(STORAGE_PLACE_NONE) : start_on(p));
		cps_init(&io);
		bad += cps_prepare(0x71E000u) || cps_prepare(0x71F000u);
		bool took = cps_prepare(0x720000u);
		CHECK(took == (p == ON_A));
		if (took) {
			CHECK(cps_commit());
		}
	}
	CHECK(bad == 0 && sim_flash_violations() == 0);
	for (uint32_t s = 0x71B000u; s < 0x720000u; s++) {
		bad += sim_flash_data[s] != (uint8_t)(s >> 3);
	}
	CHECK(bad == 0);
}
#endif

int main(void)
{
	make();
	trace = calls = 0;
	test_same(ON_A);
	test_bad_read(ON_A);
	uint32_t c = calls, t = trace;
	printf("as today: answers %08x, %u flash calls, checksum %08x\n", (unsigned)want_sum, (unsigned)c, (unsigned)t);
#if CONFIG_CODEPLUG_BANKS
	for (unsigned p = ON_P; p <= ON_Q; p++) {
		test_same(p);
		test_bad_read(p);
	}
	test_refused(ON_P);
	test_refused(ON_Q);
	test_refused(PLACES);
	test_resume();
	test_unknown();
	test_migrate();
	test_cuts();
	sim_flash_free();
	test_other_map();
#endif
	sim_flash_free();
	printf("# codeplugBankTest %s (%d failures)\n", failures ? "FAILED" : "PASSED", failures);
	return failures ? 1 : 0;
}
