// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Single cases of a codeplug the radio cannot read in part, each found in a review: one flash read fails, in a save or
// while the codeplug is found at start, and what the radio then says or writes is checked. The storage layer is the
// real one, and its own reads fail as any other. codeplugUnreadTest.c does the same for every edit
#include <stdio.h>
#include <string.h>
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_tag.h"
#include "codeplug/zone_edit.h"
#include "codeplug/zone_import.h"
#include "p25/p25_codeplug.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define FLASH_SIZE	0x200000u
#define EE		0x000000u
#define FL		0x020000u
#define KEYRING		(EE + 0x7C00u)
#define BANK0_BITS	(EE + 0x3780u)
#define BANK1_BITS	(FL + 0x7B1B0u)

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = 0x19000u,
	.openfw_eeprom = EE, .openfw_flash = FL, .openfw_end = FLASH_SIZE,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
};
static band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };
const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 5, .flash = &sim_flash };

static uint8_t before[FLASH_SIZE];

static channel_t make(const char *name, uint32_t hz)
{
	channel_t c;

	memset(&c, 0, sizeof(c));
	strncpy(c.name, name, CODEPLUG_NAME_LEN);
	c.rx_hz = c.tx_hz = hz;
	c.mode = RADIO_MODE_FM;
	c.bw = RADIO_BW_12K5;
	c.power = CODEPLUG_POWER_DEFAULT;
	c.color_code = 1;
	c.timeslot = 1;
	return c;
}

static void heal(void)
{
	sim_flash_fail_reads(0, 0);
	sim_flash_bad_read(0, 0);
}

static void put_back(void)
{
	heal();
	memcpy(sim_flash_data, before, FLASH_SIZE);
	CHECK(storage_init());
	settings_init();
	codeplug_reload();
}

static void base(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	settings_init();
	codeplug_reload();
	for (uint16_t i = 1; i <= 6; i++) {
		char name[CODEPLUG_NAME_LEN + 1];

		snprintf(name, sizeof(name), "Channel %u", (unsigned)i);
		channel_t c = make(name, 145000000u + i * 25000u);

		CHECK(cp_done(codeplug_set_channel(i, &c)));
	}
	zone_t z;

	memset(&z, 0, sizeof(z));
	strcpy(z.name, "Local");
	z.count = 3;
	z.channels[0] = 1;
	z.channels[1] = 2;
	z.channels[2] = 5;
	CHECK(cp_done(codeplug_set_zone(0, &z)));
	CHECK(cp_done(codeplug_set_radio_name("N0CALL")) && cp_done(codeplug_set_boot_text("One", "Two")));
	CHECK(cp_done(codeplug_set_quick_keys((const uint16_t[CODEPLUG_QUICK_KEYS]){ 0x5A5A, 3, 4 })));
}

static void keep(void)
{
	settings_flush();
	memcpy(before, sim_flash_data, FLASH_SIZE);
}

static const p25_conv_t conv = { .rx_nac = 0x293, .tx_nac = 0x293 };

// A P25 channel whose tag names a fallback channel, whose record is an FM channel of its own, and whose block goes on
// after what this firmware writes. Saved from the radio, it keeps the three, whatever read fails
static void test_save_keeps_the_tag(void)
{
	static const uint8_t block[] = { 0x93, 0x02, 0x93, 0x02, 0, 0xA1, 0xA2 };
	int lost = 0;

	base();
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_P25, .system = CODEPLUG_SYSTEM_NONE,
			     .flags = CODEPLUG_TAG_TX | CODEPLUG_TAG_FALLBACK | CODEPLUG_TAG_BASE_OWN, .fb_chan = 2,
			     .fb_check = codeplug_name_check("Channel 2") };

	CHECK(cp_done(codeplug_tag_write(5, "Channel 5", &t, block, sizeof(block))));
	keep();
	for (uint32_t k = 0; ; k++) {
		channel_t c;

		put_back();
		CHECK(cp_good(codeplug_channel(5, &c)) && c.kind == CODEPLUG_KIND_P25);
		sim_flash_fail_reads(k, 1);
		(void)!cp_done(p25_conv_save(5, &c, &conv));
		if (sim_flash_unread() == 0) {
			break;
		}
		heal();
		codeplug_reload();

		uint8_t got[sizeof(block) + CODEPLUG_TAG_HEAD_MAX];
		codeplug_tag_t is;
		if (storage_pending()) {
			// The save goes on at the next one: until then the channel is unread or right, never something else
			codeplug_accept_t a;
			CHECK(!cp_good(codeplug_channel(5, &c)) || c.kind == CODEPLUG_KIND_P25 || c.tag_unread);
			CHECK(!cp_absent(codeplug_channel(5, &c)) && !cp_absent(codeplug_tag_read(5, &is)));
			CHECK(storage_write(0, NULL, 0) && !codeplug_accept_take(&a));
		}

		if (!cp_good(codeplug_channel(5, &c)) || c.kind != CODEPLUG_KIND_P25 || !cp_good(codeplug_tag_read(5, &is)) ||
		    is.flags != t.flags || is.fb_chan != 2 || unread_as_no_length(codeplug_tag_params(5, &c, got, sizeof(block))) != sizeof(block) ||
		    got[5] != 0xA1 || got[6] != 0xA2) {
			if (lost++ == 0) {
				printf("     P25 save over a tag: read %u fails and the tag is not kept\n", (unsigned)k);
			}
		}
	}
	printf("     P25 save over a tag: %d failed reads lose it\n", lost);
	CHECK(lost == 0);
}

// A new P25 channel: what is there afterwards is a P25 channel or none, never a DMR channel, and a yes is a P25 channel
static void test_save_new(void)
{
	int half = 0, wrong = 0;

	base();
	keep();
	for (uint32_t k = 0; ; k++) {
		channel_t c = make("New P25", 446000000);

		put_back();
		c.kind = CODEPLUG_KIND_P25;
		c.system = CODEPLUG_SYSTEM_NONE;
		sim_flash_fail_reads(k, 1);

		bool yes = cp_done(p25_conv_save(8, &c, &conv));

		if (sim_flash_unread() == 0) {
			CHECK(yes);
			break;
		}
		heal();
		codeplug_reload();

		bool there = codeplug_channel_used(8) && cp_good(codeplug_channel(8, &c));

		wrong += yes && !(there && c.kind == CODEPLUG_KIND_P25);
		half += there && c.kind != CODEPLUG_KIND_P25;
	}
	printf("     new P25 channel: %d failed reads leave a DMR channel, %d answer yes with no P25 channel\n", half, wrong);
	CHECK(half == 0 && wrong == 0);
}

// A copy of a channel whose record is a channel of its own keeps that, or is not made
static void test_copy_base_own(void)
{
	int wrong = 0, left = 0;

	base();
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_P25, .system = CODEPLUG_SYSTEM_NONE,
			     .flags = CODEPLUG_TAG_TX | CODEPLUG_TAG_BASE_OWN };

	CHECK(cp_done(codeplug_tag_write(5, "Channel 5", &t, (const uint8_t *)"\x93\x02\x01", 3)));
	keep();
	for (uint32_t k = 0; ; k++) {
		zone_op_t op;
		uint16_t at;
		codeplug_tag_t is;
		channel_t c;

		put_back();
		memset(&op, 0, sizeof(op));
		op.kind = ZONE_OP_ADD_NEW;
		op.pos = 1;
		op.channel = 8;
		op.from = 5;
		CHECK(cp_good(codeplug_channel(5, &op.ch)));
		strcpy(op.ch.name, "Copy of 5");
		sim_flash_fail_reads(k, 1);

		bool yes = zone_edit_apply(&op, &at) == ZONE_EDIT_OK;

		if (sim_flash_unread() == 0) {
			CHECK(yes);
			break;
		}
		heal();
		codeplug_reload();
		if (yes) {
			wrong += !cp_good(codeplug_tag_read(8, &is)) || is.flags != t.flags;
		} else {
			// Half a copy: a channel that reads as another kind than the one it copies
			left += codeplug_channel_used(8) && cp_good(codeplug_channel(8, &c)) && c.kind != CODEPLUG_KIND_P25;
		}
	}
	printf("     copy of a channel of a kind: %d failed reads answer yes with another tag, %d leave half a copy\n", wrong,
	       left);
	CHECK(wrong == 0 && left == 0);
}

// One failed look at whether there are tags is asked again
static void test_any_tag_asked_again(void)
{
	static uint8_t out[ZS_RECORD_MAX];
	uint8_t included = 0;
	channel_t c;

	base();
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_P25, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX | CODEPLUG_TAG_BASE_OWN };

	CHECK(cp_done(codeplug_tag_write(5, "Channel 5", &t, (const uint8_t *)"\x93\x02\x01", 3)));
	keep();

	int bad = 0;

	for (uint32_t k = 0; ; k++) {
		put_back();
		sim_flash_fail_reads(k, 1);
		(void)!cp_good(codeplug_channel(1, &c));
		if (sim_flash_unread() == 0) {
			break;
		}
		heal();
		bad += !cp_good(codeplug_channel(5, &c)) || c.kind != CODEPLUG_KIND_P25 ||
		       zone_export_zone(0, out, sizeof(out), &included) <= 0;
	}
	printf("     the walk of the tags: %d failed reads stay until a restart\n", bad);
	CHECK(bad == 0);
}

// The other editor's keyring header, unread at start, is read again: its tags are not ours
static void test_keyring_asked_again(void)
{
	static const uint8_t head[12] = { 'D', 'V', 'A', 'E', 'S', '1', 0, 0, 4, 96 };
	uint32_t crc = storage_crc32(0, head, sizeof(head));
	uint8_t crc4[4] = { (uint8_t)crc, (uint8_t)(crc >> 8), (uint8_t)(crc >> 16), (uint8_t)(crc >> 24) };
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_NXDN, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };
	channel_t c = make("Channel 6", 146000000);

	base();
	c.mode = RADIO_MODE_DMR;
	c.rx_only = true;
	CHECK(cp_done(codeplug_set_channel(6, &c)));
	CHECK(storage_write(KEYRING, head, sizeof(head)) && storage_write(KEYRING + 12u, crc4, 4));
	CHECK(cp_done(codeplug_tag_write(6, "Channel 6", &t, (const uint8_t[]){ 0, 0, 0, 1 }, 4)));
	keep();
	put_back();
	CHECK(cp_good(codeplug_channel(6, &c)));

	CHECK(c.kind == CODEPLUG_KIND_OTHER);
	sim_flash_bad_read(KEYRING, 16);
	codeplug_reload();
	heal();
	CHECK(!cp_good(codeplug_channel(6, &c)) || c.kind == CODEPLUG_KIND_OTHER);
	CHECK(cp_good(codeplug_channel(6, &c)) && c.kind == CODEPLUG_KIND_OTHER);
}

// The first bank's bitmap, unread at start: the codeplug is the user's, not the built-in one, and once the place reads
// again the radio says what is in it
static void test_first_bank(void)
{
	char a[CODEPLUG_NAME_LEN + 1] = "", b[CODEPLUG_NAME_LEN + 1] = "";
	uint16_t q[CODEPLUG_QUICK_KEYS] = { 0 };

	base();
	keep();
	put_back();
	sim_flash_bad_read(BANK0_BITS, 16);
	codeplug_reload();
	CHECK(unread_as_none(codeplug_free_channel()) == 0);	// none is known to be free
	heal();
	CHECK(unread_as_none(codeplug_free_channel()) == 7);
	cp_good(codeplug_radio_name(a));
	CHECK(strcmp(a, "N0CALL") == 0);
	cp_good(codeplug_boot_text(a, b));
	CHECK(strcmp(a, "One") == 0 && strcmp(b, "Two") == 0);
	CHECK(cp_good(codeplug_quick_keys(q)) && q[0] == 0x5A5A && q[1] == 3 && q[2] == 4);
}

// A channel read while its tag can't be is shown by its record alone. Written back, it would lose its mode: refused,
// though by then the tag can be read
static void test_tag_unread_not_written(void)
{
	int seen = 0;

	base();
	channel_t p = make("Channel 5", 446000000);
	CHECK(cp_done(p25_conv_save(5, &p, &conv)));
	keep();
	for (uint32_t k = 0; ; k++) {
		channel_t c, d;

		put_back();
		sim_flash_fail_reads(k, 1);
		cp_got_t g = codeplug_channel(5, &c);
		bool failed = sim_flash_unread() != 0;
		heal();
		if (!failed) {
			break;
		}
		if (!cp_good(g) || !c.tag_unread) {
			continue;
		}
		seen++;
		c.power = 1;
		CHECK(cp_code(codeplug_set_channel(5, &c)) == CP_UNREAD);
		CHECK(memcmp(before + FL, sim_flash_data + FL, FLASH_SIZE - FL) == 0);
		CHECK(cp_good(codeplug_channel(5, &d)) && !d.tag_unread && d.kind == CODEPLUG_KIND_P25);
	}
	CHECK(seen != 0);
}

// The channel map of the second bank couldn't be read at start and nothing has read the codeplug since: the first thing
// asked is to write a zone that names a channel of it, and that looks again
static void test_zone_after_bank_unread(void)
{
	channel_t c = make("Channel 130", 446000000);
	zone_t z, is;

	base();
	CHECK(cp_done(codeplug_set_channel(130, &c)));
	CHECK(cp_good(codeplug_zone(0, &z)));
	z.channels[1] = 130;
	CHECK(cp_done(codeplug_set_zone(0, &z)));
	keep();
	z.channels[1] = 2;	// 130 taken out: only the stored zone names it
	for (int late = 0; late < 2; late++) {
		put_back();
		sim_flash_bad_read(BANK1_BITS, 16);
		codeplug_reload();
		if (late) {
			CHECK(cp_code(codeplug_set_zone(0, &z)) == CP_UNREAD);
		}
		heal();
		CHECK(cp_done(codeplug_set_zone(0, &z)));
		CHECK(cp_good(codeplug_zone(0, &is)) && is.count == 3 && is.channels[1] == 2);
	}
}

int main(void)
{
	test_save_keeps_the_tag();
	test_save_new();
	test_copy_base_own();
	test_any_tag_asked_again();
	test_keyring_asked_again();
	test_first_bank();
	test_tag_unread_not_written();
	test_zone_after_bank_unread();
	printf("codeplugUnreadCasesTest: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
