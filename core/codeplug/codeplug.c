// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 David Behnke
// Codeplug: an open-firmware codeplug in the board's data flash (docs/spec/open-firmware-cps.md 7,
// docs/spec/hardware-dm1701.md 13.2), or a small built-in set of simplex FM channels when there is none.
// Records are read from flash on demand; RAM holds only an in-use bitmap of the channels and the used zone slots.
// Edits rewrite records through the sector journal (core/storage) and keep every byte the model doesn't own.
#include <string.h>
#include "codeplug.h"
#include "codeplug_kv.h"	// CODEPLUG_KV_ADDR: Start new clears the settings area
#include "codeplug_tag.h"
#include "board.h"
#include "storage/storage.h"

// Where the two open-firmware images sit in the data flash when the board gives no map (a driver drops a map its chip
// is too small for): the board's own bases from board.mk, as dmr_iddb.c reads them, so a board whose low flash holds
// the radio's own data never has that read as a codeplug. Without them, the STM32 family's: the 64 KB EEPROM image at
// 0 and the flash image at +128 KB
#ifdef CODEPLUG_OPENFW_EEPROM_BASE
#define DEFAULT_EEPROM_BASE	CODEPLUG_OPENFW_EEPROM_BASE
#else
#define DEFAULT_EEPROM_BASE	0x000000u
#endif
#ifdef CODEPLUG_OPENFW_FLASH_BASE
#define DEFAULT_FLASH_BASE	CODEPLUG_OPENFW_FLASH_BASE
#else
#define DEFAULT_FLASH_BASE	0x020000u
#endif

static uint32_t ee_base = DEFAULT_EEPROM_BASE;
static uint32_t fl_base = DEFAULT_FLASH_BASE;

#define EE(a)		(ee_base + (a))
#define FL(a)		(fl_base + (a))

// Channels (7.3.3): bank 0 = channels 1-128 in the EEPROM image, banks 1-7 = 129-1024 in the flash image.
// Every bank is a 16-byte in-use bitmap followed by 128 records of 56 bytes
#define CH_MAX		CODEPLUG_CHANNELS_MAX
#define CH_PER_BANK	128u
#define CH_BANKS	(CH_MAX / CH_PER_BANK)
#define CH_SIZE		CODEPLUG_OPENFW_CHANNEL_SIZE
#define BANK0_BITMAP	EE(0x3780u)
#define BANK1_BITMAP	FL(0x7B1B0u)
#define BANK_STRIDE	(16u + CH_PER_BANK * CH_SIZE)

// Channel record offsets
#define CH_NAME		0x00u
#define CH_RX		0x10u
#define CH_TX		0x14u
#define CH_MODE		0x18u
#define CH_POWER	0x19u
#define CH_TOT		0x1Bu	// 15 s units, 0 = off
#define CH_RX_TONE	0x20u
#define CH_TX_TONE	0x22u
#define CH_SFR_A	0x25u	// SFR byte A (ours, open-firmware-cps.md 7.3.3)
#define CH_LFLAG1	0x26u
#define CH_DMR_ID	0x27u
#define CH_SFR_B	0x2Au	// SFR byte B (ours); bit 6 the FM tone burst, read without the SFR flag
#define SFRB_TONE_BURST	0x40u
// Bits 5-4: 2 = accept a failed CRC on control messages and LC (channel_t.accept_bad_crc); any other value is off.
// A pattern, not one bit, so the 0xFF a writer fills unknown bytes with, and the 0xBF earlier versions of ours left
// there, read as off
#define SFRB_BAD_CRC_MASK	0x30u
#define SFRB_BAD_CRC_ON		0x20u
#define CH_RX_GROUP	0x2Bu
#define CH_CC		0x2Cu
#define CH_CONTACT	0x2Eu
#define CH_FLAG1	0x30u	// bits 0-1 talker alias on TS1, 2-3 on TS2: 0 off, 1 APRS, 2 text, 3 both
#define CH_FLAG2	0x31u
#define CH_FLAG4	0x33u
#define CH_SQUELCH	0x37u	// FM squelch: CODEPLUG_SQUELCH_DEFAULT, 1-21, CODEPLUG_SQUELCH_OPEN
#define FLAG2_TS2	0x40u
#define FLAG4_VOX	0x40u
#define FLAG4_ZONE_SKIP	0x20u	// zone scan skip
#define FLAG4_RX_ONLY	0x04u
#define FLAG4_25K	0x02u
#define LFLAG1_ID	0x80u	// per-channel DMR ID present (FM: the signaling ID, when CH_DMR_ID has ANI_MARK)
// An FM channel's signaling ID in the first DMR ID byte (7.3.3.2): bit 7 marks it (no DMR ID is that large), bits
// 6-4 are the CODEPLUG_ANI_* options, bits 3-0 the type; the ID is the two bytes after it
#define ANI_MARK	0x80u
#define ANI_OPT_SHIFT	4u
#define ANI_OPT_MASK	0x07u
#define ANI_TYPE_MASK	0x0Fu
#define LFLAG1_NO_BEEP	0x40u
#define LFLAG1_NO_ECO	0x20u	// no power saving on this channel
#define LFLAG1_DMO	0x04u	// force direct mode
#define LFLAG1_SFR	0x02u	// SFR set for this channel (read only, like the SFR bytes)
#define LFLAG1_ROAM	0x01u	// roaming (read only: the encoder keeps the bit as read)

// General settings (7.3.2): the callsign (radio name) and the radio's DMR ID, 8 BCD digits big endian
#define GEN_CALLSIGN	EE(0x00E0u)
#define GEN_NAME_LEN	8u
#define QUICK_KEYS	EE(0x7524u)	// CODEPLUG_QUICK_KEYS x 2 bytes, LE (open-firmware-cps.md 7.2)
#define BOOT_TEXT	EE(0x7540u)	// two 16 byte lines (open-firmware-cps.md 7, CPS section 2)
#define GEN_BASE	GEN_CALLSIGN	// the general settings block
#define GEN_DMR_ID	EE(0x00E8u)
#define GEN_GROUP_HANG	0x18u	// offsets in the block
#define GEN_PRIV_HANG	0x19u
#define GEN_CLEAR	0x1Au	// the bytes up to the hang times: what the radio reads of the block
#define GEN_HANG_UNIT_MS 500u	// assumed, not confirmed: no unit in the interop spec, the ref notes or the vendor
				// guide (docs/spec/dmr-voice.md 8); check with the vendor CPS on the bench

// Contacts (7.3.5) and RX group lists (7.3.6), flash image
#define CONTACT_BASE	FL(0x87620u)
#define CONTACT_SIZE	24u
#define LIST_COUNTS	FL(0x8D620u)
#define LIST_BASE	FL(0x8D6A0u)
#define LIST_SIZE	80u
#define CONTACT_COUNT	1024u	// CODEPLUG_CONTACTS_MAX, CODEPLUG_LISTS_MAX: the layout's, built with DMR or not
#define LIST_COUNT	76u

// Zones (7.2, 7.3.4)
#define ZONE_SLOTS	CODEPLUG_ZONES_MAX
#define ZONE_BITMAP	EE(0x8010u)
#define ZONE_DATA	EE(0x8030u)
#define ZONE_LAYOUT	EE(0x806Fu)	// 0x00-0x04: 80 channels per zone, else the old 16-channel layout
#define ZONE_NAME_LEN	16u
#define ZONE_RECORD_80	(ZONE_NAME_LEN + 2u * 80u)

static codeplug_source_t source = CODEPLUG_NONE;
static uint32_t serial;
// Open-firmware evidence (codeplug-stock-tyt.md 2, step 1), which codeplug_foreign() decides from (no flag of its own:
// RAM is tight on some radios)
static uint16_t ev_good, ev_bad;
static uint8_t accept;	// codeplug_accept_t: the owner's "Use anyway", which turns the verdict off; | ACCEPT_UNSTORED
#define ACCEPT_UNSTORED	0x80u	// changed since codeplug_accept_take

// Open-firmware codeplug index
static uint8_t used[CH_MAX / 8];	// bit set = channel record passed the checks
// What the index couldn't read. Each part has a mark of its own, is read again at the next use that depends on it, and
// comes back without a restart (look_again). Until then a write that depends on it is refused
static uint8_t banks_unread;	// bit per bank whose in-use bitmap wasn't read: which of its channels exist isn't known
static bool zones_unread;	// the zone layout byte or in-use bitmap
static bool none_read;		// every record marked in use that isn't erased: a codeplug, or a blank flash
static cp_got_t keyring;	// another editor's keyring (below), UNREAD until its place was read
// The evidence that couldn't be read: how many records it may hold, and the first failed read, which is tried again
static uint16_t ev_unread;
static uint32_t ev_at;
static uint8_t ev_len;

// The Open25 web editor's AES keyring (docs/spec/channel-modes.md 2.5): a 16 byte header at EEPROM 0x7C00, the
// magic "DVAES1" and two NULs, slot count 4, entry size 96, CRC-32 of bytes 0-11 at 12. Our layout leaves 0x7C00 unused
#define OTHER_KEYRING	EE(0x7C00u)
_Static_assert(CH_BANKS <= 8u, "banks_unread");
static uint16_t channel_max;		// highest used channel number
static uint8_t zone_slot[ZONE_SLOTS];
static uint8_t zone_count;
static uint8_t zone_channels;		// 80 or 16
static uint16_t zone_written;		// the index codeplug_set_zone wrote last
static uint16_t zone_record;		// 0xB0 or 0x30
#if CONFIG_ZONE_PRIORITY
// Each zone record slot's priority channel (CODEPLUG_KEY_ZONE_PRIO + slot), read again when codeplug_kv_serial() moves:
// a key the editor writes moves only that serial. Without the switch the keys are neither read nor changed
static uint16_t zone_prio[ZONE_SLOTS];
static uint8_t zone_prio_serial;
static bool zone_prio_read;
#endif

// Built-in channels: common simplex calling and working frequencies, kept if they fall in one of the board's bands
typedef struct {
	const char *name;
	uint32_t hz;
	uint8_t bw;
} builtin_t;

static const builtin_t builtin[] = {
	{ "Simplex 145.500", 145500000u, RADIO_BW_25K },
	{ "Simplex 146.520", 146520000u, RADIO_BW_25K },
	{ "Simplex 146.550", 146550000u, RADIO_BW_25K },
	{ "Simplex 433.500", 433500000u, RADIO_BW_12K5 },
	{ "Simplex 446.000", 446000000u, RADIO_BW_12K5 },
	{ "Simplex 446.500", 446500000u, RADIO_BW_12K5 },
};

#define BUILTIN_COUNT	(sizeof(builtin) / sizeof(builtin[0]))

static uint8_t builtin_map[BUILTIN_COUNT];	// channel number - 1 -> builtin[] index
static uint8_t builtin_count;

static bool have_flash(void)
{
	return board.flash != NULL && board.flash->size != 0;
}

bool codeplug_flash_read(uint32_t addr, void *buf, uint32_t len)
{
	if (!have_flash()) {
		return false;
	}
	storage_lock();
	bool ok = storage_unfinished(addr, len) != STORAGE_UNFINISHED && board.flash->read(addr, buf, len);
	storage_unlock();
	return ok;
}

static bool flash_read(uint32_t addr, void *buf, uint32_t len)
{
	return codeplug_flash_read(addr, buf, len);
}

static bool save_left;		// an edit's save isn't finished: the index is of before it, and right until it is

void codeplug_save_failed(void)
{
	save_left |= storage_pending();
}

// The one place a save's answer comes from storage: any failure there is NOT_SAVED (the old data, the new, or finished
// later from the journal)
static cp_put_t flash_write(uint32_t addr, const void *buf, uint32_t len)
{
	if (storage_write(addr, buf, len)) {
		return cp_put(CP_DONE);
	}
	codeplug_save_failed();
	return cp_put(CP_NOT_SAVED);
}

static uint16_t le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// Packed BCD, digits most significant first in the word; false if a nibble is not 0-9
static bool bcd(uint32_t word, uint8_t digits, uint32_t *out)
{
	uint32_t v = 0;
	for (int i = digits - 1; i >= 0; i--) {
		uint32_t d = (word >> (4 * i)) & 0xFu;
		if (d > 9u) {
			return false;
		}
		v = v * 10u + d;
	}
	*out = v;
	return true;
}

static uint32_t to_bcd(uint32_t v, uint8_t digits)
{
	uint32_t w = 0;
	for (uint8_t i = 0; i < digits; i++) {
		w |= (v % 10u) << (4u * i);
		v /= 10u;
	}
	return w;
}

// Frequency field: BCD of 10 Hz units as a LE word (438.500 MHz = bytes 00 00 85 43)
static bool freq(const uint8_t *p, uint32_t *hz)
{
	uint32_t v;
	if (!bcd(le32(p), 8, &v) || v == 0) {
		return false;
	}
	*hz = v * 10u;
	return true;
}

static void put_freq(uint8_t *p, uint32_t hz)
{
	uint32_t w = to_bcd(hz / 10u, 8);
	p[0] = (uint8_t)w;
	p[1] = (uint8_t)(w >> 8);
	p[2] = (uint8_t)(w >> 16);
	p[3] = (uint8_t)(w >> 24);
}

// Tone field (7.3.3): 0 / 0xFFFF none; bit 15 DCS (bit 14 inverted) with the octal digits written as hex digits;
// otherwise CTCSS as BCD tenths of Hz. Anything malformed reads as no tone
static subtone_t tone(uint16_t v)
{
	subtone_t t = { TONE_NONE, 0 };
	if (v == 0 || v == 0xFFFFu) {
		return t;
	}
	if (v & 0x8000u) {
		uint16_t code = 0;
		for (int i = 2; i >= 0; i--) {
			uint16_t d = (v >> (4 * i)) & 0xFu;
			if (d > 7u) {
				return t;
			}
			code = (uint16_t)(code * 8u + d);
		}
		t.type = (v & 0x4000u) ? TONE_DCS_INV : TONE_DCS;
		t.value = code;
	} else if ((v & 0x4000u) == 0) {
		uint32_t tenths;
		if (bcd(v, 4, &tenths) && tenths >= 300u && tenths <= 3000u) {
			t.type = TONE_CTCSS;
			t.value = (uint16_t)tenths;
		}
	}
	return t;
}

static uint16_t tone_word(const subtone_t *t)
{
	switch (t->type) {
	case TONE_CTCSS:
		return (uint16_t)to_bcd(t->value, 4);
	case TONE_DCS:
	case TONE_DCS_INV: {
		// Octal digits written as hex digits
		uint16_t v = (uint16_t)(((t->value >> 6) & 7u) << 8 | ((t->value >> 3) & 7u) << 4 | (t->value & 7u));
		return (uint16_t)(v | 0x8000u | (t->type == TONE_DCS_INV ? 0x4000u : 0));
	}
	default:
		return 0xFFFFu;
	}
}

static void copy_name(char *dst, const uint8_t *src, unsigned len)
{
	unsigned n = 0;
	while (n < len && src[n] != 0x00 && src[n] != 0xFF) {
		dst[n] = (char)src[n];
		n++;
	}
	dst[n] = '\0';
}

// A name field: the text, then 0xFF padding. A 0xFF byte in the text would end the field there, so it is written as '?',
// the byte the CPS writes for a character a name can't hold (U+00FF): the name is never cut where it stood
static void put_name(uint8_t *dst, const char *src, unsigned len)
{
	unsigned n = 0;
	memset(dst, 0xFF, len);
	while (n < len && src[n] != '\0') {
		uint8_t c = (uint8_t)src[n];
		dst[n++] = c == 0xFFu ? '?' : c;
	}
}

static uint32_t bank_bitmap(unsigned bank)
{
	return bank == 0 ? BANK0_BITMAP : BANK1_BITMAP + (bank - 1u) * BANK_STRIDE;
}

static uint32_t channel_addr(uint16_t number)
{
	uint32_t i = number - 1u;
	return bank_bitmap(i / CH_PER_BANK) + 16u + (i % CH_PER_BANK) * CH_SIZE;
}

static bool is_used(uint16_t number)
{
	return number >= 1 && number <= CH_MAX && (used[(number - 1u) / 8u] & (1u << ((number - 1u) % 8u))) != 0;
}

static void set_used(uint16_t number, bool on)
{
	uint8_t bit = (uint8_t)(1u << ((number - 1u) % 8u));
	if (on) {
		used[(number - 1u) / 8u] |= bit;
	} else {
		used[(number - 1u) / 8u] &= (uint8_t)~bit;
	}
}

// A single byte of a name field: printable ASCII, a Latin-1 byte (U+00A0..U+00FE, one byte), or a font.h glyph byte
// (0x80..0x85). Control bytes (0x01-0x1F) and 0x7F-0x9F are invalid, except the glyph bytes 0x80-0x85 that sit in
// that range
static bool name_byte_ok(uint8_t c)
{
	if (c >= 0x20u && c <= 0x7Eu) {
		return true;				// printable ASCII
	}
	if (c >= 0x80u && c <= 0x85u) {
		return true;				// font.h's glyph bytes
	}
	if (c >= 0xA0u && c <= 0xFEu) {
		return true;				// Latin-1 printable
	}
	return false;					// 0x00, 0xFF, 0x01-0x1F, 0x7F, 0x86-0x9F
}

// A name field: printable text up to the first 0x00 or 0xFF, only 0x00 or 0xFF after it. The text the CPS or the radio
// writes is ASCII and Latin-1 (U+00A0..U+00FF) one byte each, font.h's glyph bytes (0x80..0x85) too, and 3-byte UTF-8
// sequences for the rest (a Chinese name). Latin-1 and UTF-8 mix freely: a valid UTF-8 sequence where there is one and a
// Latin-1 byte where there isn't. A 3-byte lead (0xE0-0xEF) without its two continuation bytes is a Latin-1 byte (à, ï, …),
// so "Café" or "à la" stays valid; a control byte (0x01-0x1F, 0x7F) or a stray continuation byte (0x86-0x9F) is invalid
bool name_field_ok(const uint8_t *p, unsigned len, bool *empty)
{
	unsigned n = 0;
	while (n < len && p[n] != 0x00 && p[n] != 0xFF) {
		n++;
	}
	*empty = n == 0;
	for (unsigned i = n; i < len; i++) {
		if (p[i] != 0x00 && p[i] != 0xFF) {
			return false;
		}
	}
	if (n == 0) {
		return true;
	}
	for (unsigned i = 0; i < n; ) {
		uint8_t c = p[i];
		// A 3-byte UTF-8 sequence (the face covers the BMP only): a lead 0xE0-0xEF with two
		// continuation bytes. Without two continuations it is a Latin-1 byte, accepted below.
		if ((c & 0xF0u) == 0xE0u && i + 2 < n &&
				(p[i + 1] & 0xC0u) == 0x80u && (p[i + 2] & 0xC0u) == 0x80u) {
			uint32_t cp = ((uint32_t)(c & 0x0Fu) << 12) | ((uint32_t)(p[i + 1] & 0x3Fu) << 6) | (p[i + 2] & 0x3Fu);
			if (cp >= 0x800u) {		// not overlong
				i += 3;
				continue;
			}
		}
		// a single byte: ASCII, a Latin-1 byte, or a font glyph byte (0x80-0x85); invalid otherwise
		if (!name_byte_ok(c)) {
			return false;
		}
		i += 1;
	}
	return true;
}

// A record that counts by its name: good when the name is valid and not empty
static void named(const uint8_t *p)
{
	bool empty;
	if (name_field_ok(p, CODEPLUG_NAME_LEN, &empty) && !empty) {
		ev_good++;
	} else {
		ev_bad++;
	}
}

static bool all_ff(const uint8_t *p, unsigned len)
{
	while (len > 0 && p[len - 1u] == 0xFF) {
		len--;
	}
	return len == 0;
}

// Evidence that couldn't be read: count records at most, len bytes at addr
static void ev_lost(uint32_t addr, uint8_t len, uint16_t count)
{
	if (ev_unread == 0) {
		ev_at = addr;
		ev_len = len;
	}
	ev_unread = (uint16_t)(ev_unread + count);
}

// Erased flash (all 0xFF), read in pieces: 1 or 0. An unread piece is counted as lost evidence here
static cp_got_t erased(uint32_t addr, unsigned len, uint8_t *buf, unsigned size)
{
	while (len > 0) {
		unsigned n = len < size ? len : size;
		if (!flash_read(addr, buf, n)) {
			ev_lost(addr, (uint8_t)n, 1);
			return cp_unread();
		}
		if (!all_ff(buf, n)) {
			return cp_got(0);
		}
		addr += n;
		len -= n;
	}
	return cp_got(1);
}

static bool bank_known(uint16_t number)
{
	return (banks_unread & (1u << ((number - 1u) / CH_PER_BANK))) == 0;
}

static void find_max(void)
{
	channel_max = 0;
	for (uint16_t n = CH_MAX; n >= 1; n--) {
		if (is_used(n)) {
			channel_max = n;
			break;
		}
	}
}

// In-use bitmaps, then the frequencies of every marked record: an erased bank (all 0xFF) fails the BCD check. Counts
// the channels' evidence on the way: a marked record that isn't erased is good with valid frequencies and name. A read
// that fails is no evidence that a record is unused: a bank without its bitmap is marked (banks_unread), and a record
// keeps its in-use bit and answers UNREAD itself. Otherwise a save in the bank would write the drop to flash and a new
// channel could take the slot
static void index_channels(void)
{
	uint8_t r[CH_SIZE];
	bool good = false;

	for (unsigned bank = 0; bank < CH_BANKS; bank++) {
		uint8_t *bits = &used[bank * (CH_PER_BANK / 8u)];
		if (!flash_read(bank_bitmap(bank), bits, CH_PER_BANK / 8u)) {
			memset(bits, 0, CH_PER_BANK / 8u);
			banks_unread |= (uint8_t)(1u << bank);
			ev_lost(bank_bitmap(bank), CH_PER_BANK / 8u, CH_PER_BANK);
			continue;
		}
		for (unsigned k = 0; k < CH_PER_BANK; k++) {
			uint16_t number = (uint16_t)(bank * CH_PER_BANK + k + 1u);
			if (!is_used(number)) {
				continue;
			}
			uint32_t rx, tx;
			if (!flash_read(channel_addr(number), r, sizeof(r))) {
				ev_lost(channel_addr(number), sizeof(r), 1);
				continue;
			}
			if (!freq(&r[CH_RX], &rx) || !freq(&r[CH_TX], &tx)) {
				set_used(number, false);
				ev_bad += all_ff(r, sizeof(r)) ? 0u : 1u;
			} else {
				named(&r[CH_NAME]);
				good = true;
			}
		}
	}
	find_max();
	none_read = channel_max > 0 && !good;
	if (none_read) {
		memset(used, 0, sizeof(used));	// shown as a blank one, until one of them can be read
		channel_max = 0;
	}
}

static void index_zones(void)
{
	uint8_t layout, bits[(ZONE_SLOTS + 7u) / 8u];
	zone_count = 0;
	zone_channels = 80;
	zone_record = ZONE_RECORD_80;
	zones_unread = !flash_read(ZONE_LAYOUT, &layout, 1) || !flash_read(ZONE_BITMAP, bits, sizeof(bits));
	if (zones_unread) {
		return;
	}
	zone_channels = layout <= 0x04 ? 80 : 16;
	zone_record = (uint16_t)(ZONE_NAME_LEN + 2u * zone_channels);
	for (unsigned slot = 0; slot < ZONE_SLOTS; slot++) {
		if ((bits[slot / 8u] & (1u << (slot % 8u))) == 0) {
			continue;
		}
		uint8_t first;
		// A record that can't be read is a zone all the same, and says UNREAD itself (codeplug_zone)
		if (!flash_read(ZONE_DATA + slot * zone_record, &first, 1) || (first != 0x00 && first != 0xFF)) {
			zone_slot[zone_count++] = (uint8_t)slot;
		}
	}
}

// The rest of the open-firmware evidence (codeplug-stock-tyt.md 2, step 1, the web editor's rule in
// site/static/js/codeplug/detect.js) for what the radio shows from the codeplug: the zones and the RX group lists. Not
// the contacts or the general settings: another firmware's contacts left beside a codeplug edited on the radio
// mustn't hide it, and the checks cost flash
static void index_evidence(void)
{
	uint8_t r[CH_SIZE];

	// Zones whose in-use bit is set and whose record isn't erased
	uint8_t layout, bits[(ZONE_SLOTS + 7u) / 8u];
	if (flash_read(ZONE_LAYOUT, &layout, 1) && flash_read(ZONE_BITMAP, bits, sizeof(bits))) {
		uint32_t rec = ZONE_NAME_LEN + 2u * (layout <= 0x04 ? 80u : 16u);
		for (unsigned slot = 0; slot < ZONE_SLOTS; slot++) {
			uint32_t a = ZONE_DATA + slot * rec;
			if ((bits[slot / 8u] & (1u << (slot % 8u))) == 0) {
				continue;
			}
			cp_got_t blank = erased(a, rec, r, sizeof(r));
			if (!cp_good(blank) || cp_value(blank) != 0) {
				continue;
			}
			if (flash_read(a, r, ZONE_NAME_LEN)) {
				named(r);
			} else {
				ev_lost(a, ZONE_NAME_LEN, 1);
			}
		}
	} else {
		ev_lost(ZONE_BITMAP, sizeof(bits), ZONE_SLOTS);
	}
	// RX group lists whose count is set: a count past 32 members is bad
	for (unsigned i = 0; i < LIST_COUNT; i++) {
		uint8_t n;
		if (!flash_read(LIST_COUNTS + i, &n, 1)) {
			ev_lost(LIST_COUNTS + i, 1, 1);
			continue;
		}
		if (n == 0 || n == 0xFF) {
			continue;
		}
		if (n > 33u) {
			ev_bad++;
		} else if (flash_read(LIST_BASE + i * LIST_SIZE, r, CODEPLUG_NAME_LEN)) {
			named(r);
		} else {
			ev_lost(LIST_BASE + i * LIST_SIZE, CODEPLUG_NAME_LEN, 1);
		}
	}
}

static void index_builtin(void)
{
	builtin_count = 0;
	for (unsigned i = 0; i < BUILTIN_COUNT; i++) {
		if (board_band_count() == 0 || board_in_band(builtin[i].hz, false)) {
			builtin_map[builtin_count++] = (uint8_t)i;
		}
	}
}

static cp_got_t find_keyring(void)
{
	static const uint8_t magic[8] = { 'D', 'V', 'A', 'E', 'S', '1', 0, 0 };
	uint8_t h[16];
	if (!flash_read(OTHER_KEYRING, h, sizeof h)) {
		return have_flash() ? cp_unread() : cp_got(0);
	}
	return cp_got(memcmp(h, magic, sizeof magic) == 0 && h[8] == 4u && h[9] == 96u &&
		      le32(&h[12]) == storage_crc32(0, h, 12));
}

cp_got_t codeplug_other_keyring(void)
{
	if (cp_is_unread(keyring)) {
		keyring = find_keyring();
	}
	return keyring;
}

static bool index_held;		// index_all read the flash while an earlier save wasn't finished (storage_pending)
static bool seen_less;		// ... and it was made again since: what the operator saw was less than there is. Or the
				// zone numbers mean other zones now

static codeplug_source_t index_all(void)
{
	const hal_flash_map_t *m = have_flash() ? board.flash->map : NULL;

	ee_base = m != NULL ? m->openfw_eeprom : DEFAULT_EEPROM_BASE;
	fl_base = m != NULL ? m->openfw_flash : DEFAULT_FLASH_BASE;
	memset(used, 0, sizeof(used));
	banks_unread = 0;
	zones_unread = none_read = false;
	channel_max = 0;
	zone_count = 0;
	ev_good = ev_bad = ev_unread = 0;
	index_held = storage_pending();
	save_left = seen_less = false;
	index_builtin();
	if (have_flash()) {
		index_channels();
		index_evidence();
	}
	keyring = find_keyring();	// a sign of that editor's tag layout
	// Records in use that fail the rule are another firmware's codeplug: shown as none (the built-in set), the bytes
	// left alone
	if (codeplug_foreign()) {
		memset(used, 0, sizeof(used));
		channel_max = 0;
	}
	if (channel_max > 0) {
		index_zones();
		source = CODEPLUG_OPENFW;
	} else {
		source = CODEPLUG_BUILTIN;
	}
	if (storage_unfinished(0, 0) == STORAGE_UNKNOWN) {
		// Any sector may be half done, so what looks unused may be a channel or a zone. What reads right is shown
		banks_unread = (uint8_t)((1u << CH_BANKS) - 1u);
		zones_unread = true;
	}
	return source;
}

// The index is made again once a save it was made during, or that an edit left unfinished, is finished: whoever asks
// next, or the housekeeping task, notices. Every copy made from the old one is made again. Under storage_lock
static void index_fresh(void)
{
	if ((index_held || save_left) && !storage_pending()) {
		bool less = index_held;
		uint32_t zones = storage_crc32(0, zone_slot, zone_count);
		index_all();
		seen_less = less || zones != storage_crc32(0, zone_slot, zone_count);
		serial++;
	}
}

// A part of the index that wasn't read (len bytes at addr failed): read again, and when that works now the whole index
// with it. The serial moves, so every copy made from the old one is made again. Under storage_lock
static void look_again(uint32_t addr, uint8_t len)
{
	uint8_t b[CH_SIZE];
	_Static_assert(sizeof(b) >= sizeof(((channel_t *)0)->name) && CH_PER_BANK / 8u <= sizeof(b), "an index read fits");
	// (Not known which sector is half done: a read that works says nothing new)
	if (storage_unfinished(0, 0) != STORAGE_UNKNOWN && flash_read(addr, b, len)) {
		index_all();
		serial++;
	}
}

static void look_at_banks(void)
{
	for (unsigned bank = 0; bank < CH_BANKS; bank++) {
		if ((banks_unread & (1u << bank)) != 0) {
			look_again(bank_bitmap(bank), CH_PER_BANK / 8u);
		}
	}
}

// Whether records that weren't read could turn the verdict of codeplug_foreign(). Without a bad one found there is no
// question
static bool verdict_open(void)
{
	return codeplug_acceptance() != CODEPLUG_ACCEPT_YES && ev_bad != 0 && ev_unread != 0 &&
	       (codeplug_foreign() ? (uint32_t)ev_bad * 4u <= (uint32_t)ev_good + ev_unread
				   : ((uint32_t)ev_bad + ev_unread) * 4u > ev_good);
}

cp_got_t codeplug_ours(void)
{
	storage_lock();
	index_fresh();
	if (verdict_open()) {
		look_again(ev_at, ev_len);
	}
	cp_got_t g = verdict_open() ? cp_unread() : codeplug_foreign() ? cp_not_there() : cp_got(1);
	storage_unlock();
	return g;
}

// Whether a codeplug is stored: UNREAD while what couldn't be read may be what makes it look like none. Under
// storage_lock
static cp_got_t stored(void)
{
	index_fresh();
	if (source != CODEPLUG_BUILTIN) {
		return source == CODEPLUG_OPENFW ? cp_got(1) : cp_not_there();
	}
	cp_got_t ours = codeplug_ours();
	if (source == CODEPLUG_BUILTIN && cp_good(ours) && none_read) {
		look_again(ev_at, ev_len);
	}
	if (source == CODEPLUG_BUILTIN && cp_good(ours) && banks_unread != 0) {
		look_at_banks();
	}
	if (source == CODEPLUG_OPENFW) {
		return cp_got(1);
	}
	return cp_is_unread(ours) || (cp_good(ours) && (banks_unread != 0 || none_read)) ? cp_unread() : cp_not_there();
}

// Whether channel number exists in the stored codeplug: 1 or 0, UNREAD while its bank isn't known. Under storage_lock
static cp_got_t in_use(uint16_t number)
{
	if (number < 1 || number > CH_MAX) {
		return cp_got(0);
	}
	if (!bank_known(number)) {
		look_again(bank_bitmap((number - 1u) / CH_PER_BANK), CH_PER_BANK / 8u);
	}
	return bank_known(number) ? cp_got(is_used(number)) : cp_unread();
}

cp_got_t codeplug_channels_known(void)
{
	storage_lock();
	cp_got_t g = stored();
	if (cp_good(g) && banks_unread != 0) {
		look_at_banks();
	}
	g = cp_is_unread(g) || (cp_good(g) && banks_unread != 0) ? cp_unread() : cp_got(1);
	storage_unlock();
	return g;
}

cp_got_t codeplug_zones_known(void)
{
	storage_lock();
	cp_got_t g = stored();
	if (cp_good(g) && zones_unread) {
		look_again(ZONE_LAYOUT, 1);
		if (zones_unread) {
			look_again(ZONE_BITMAP, (ZONE_SLOTS + 7u) / 8u);
		}
	}
	g = cp_is_unread(g) || (cp_good(g) && zones_unread) ? cp_unread() : cp_got(codeplug_zone_count());
	storage_unlock();
	return g;
}

codeplug_source_t codeplug_init(void)
{
	storage_lock();
	codeplug_source_t s = index_all();
	storage_unlock();
	return s;
}

codeplug_source_t codeplug_reload(void)
{
	storage_sync();		// every write session ends here: what it left pending in the flash is finished first
	storage_lock();
	codeplug_source_t s = index_all();
	serial++;
	storage_unlock();
	return s;
}

codeplug_source_t codeplug_source(void)
{
	return source;
}

// At least one good record and at most one bad one for every four good: the open-firmware layout. No record in use:
// blank
bool codeplug_foreign(void)
{
	return codeplug_acceptance() != CODEPLUG_ACCEPT_YES && ev_bad != 0 && (uint32_t)ev_bad * 4u > ev_good;
}

void codeplug_accept(bool on)
{
	accept = (uint8_t)((on ? CODEPLUG_ACCEPT_YES : CODEPLUG_ACCEPT_NO) | ACCEPT_UNSTORED);
}

codeplug_accept_t codeplug_acceptance(void)
{
	return (codeplug_accept_t)(accept & ~ACCEPT_UNSTORED);
}

bool codeplug_accept_take(codeplug_accept_t *store)
{
	if (index_held || save_left) {	// the poll that notices a save finished later, by whatever was saved since
		storage_lock();
		index_fresh();
		storage_unlock();
	}
	uint8_t a = accept;
	if ((a & ACCEPT_UNSTORED) == 0) {
		return false;
	}
	*store = (a & ~ACCEPT_UNSTORED) == CODEPLUG_ACCEPT_YES ? CODEPLUG_ACCEPT_YES : CODEPLUG_ACCEPT_NO;
	accept = (uint8_t)*store;
	return true;
}

codeplug_source_t codeplug_written(void)
{
	accept = CODEPLUG_ACCEPT_DROPPED | ACCEPT_UNSTORED;
	return codeplug_reload();
}

void codeplug_evidence(uint16_t *good, uint16_t *bad)
{
	*good = ev_good;
	*bad = ev_bad;
}

uint32_t codeplug_serial(void)
{
	return serial;
}

uint16_t codeplug_channel_count(void)
{
	switch (source) {
	case CODEPLUG_OPENFW:
		return channel_max;
	case CODEPLUG_BUILTIN:
		return builtin_count;
	default:
		return 0;
	}
}

static bool builtin_channel(uint16_t number, channel_t *out)
{
	if (number < 1 || number > builtin_count) {
		return false;
	}
	const builtin_t *b = &builtin[builtin_map[number - 1u]];
	memset(out, 0, sizeof(*out));
	strncpy(out->name, b->name, CODEPLUG_NAME_LEN);
	out->rx_hz = out->tx_hz = b->hz;
	out->mode = RADIO_MODE_FM;
	out->bw = b->bw;
	out->power = CODEPLUG_POWER_DEFAULT;
	out->rx_only = board_band_count() != 0 && !board_in_band(b->hz, true);
	out->color_code = 1;
	out->timeslot = 1;
	return true;
}

// The power byte is qdmr's 10-step scale (1 min ... 10 max, 7.x), read and written through the board's mapping
// (board_power_level, board_power_byte: board_t.power_bytes, else one byte per level from BOARD_POWER_DIRECT_MIN levels
// and the scale spread over fewer)
static uint8_t power_from_byte(uint8_t n)
{
	return board_power_level(n);
}

static uint8_t power_to_byte(uint8_t level)
{
	return board_power_byte(level);
}

bool codeplug_openfw_decode(const uint8_t *r, channel_t *out)
{
	memset(out, 0, sizeof(*out));
	if (!freq(&r[CH_RX], &out->rx_hz) || !freq(&r[CH_TX], &out->tx_hz)) {
		return false;
	}
	copy_name(out->name, &r[CH_NAME], CODEPLUG_NAME_LEN);
	out->mode = r[CH_MODE] == 1 ? RADIO_MODE_DMR : RADIO_MODE_FM;
	out->bw = (r[CH_FLAG4] & FLAG4_25K) ? RADIO_BW_25K : RADIO_BW_12K5;
	out->rx_tone = tone(le16(&r[CH_RX_TONE]));
	out->tx_tone = tone(le16(&r[CH_TX_TONE]));
	out->power = r[CH_POWER] == 0 ? CODEPLUG_POWER_DEFAULT : power_from_byte(r[CH_POWER]);
	// Above the open value is no level at all (a stray byte, a writer filling with 0xFF): the radio default, never a
	// tighter or an open squelch by surprise
	out->squelch = r[CH_SQUELCH] <= CODEPLUG_SQUELCH_OPEN ? r[CH_SQUELCH] : CODEPLUG_SQUELCH_DEFAULT;
	out->rx_only = (r[CH_FLAG4] & FLAG4_RX_ONLY) != 0;
	out->color_code = r[CH_CC] & 0x0Fu;
	out->timeslot = (r[CH_FLAG2] & FLAG2_TS2) ? 2 : 1;
	out->contact = le16(&r[CH_CONTACT]);
	out->listen_list = r[CH_RX_GROUP];
	if (r[CH_LFLAG1] & LFLAG1_ID) {
		out->dmr_id = ((uint32_t)r[CH_DMR_ID] << 16) | ((uint32_t)r[CH_DMR_ID + 1] << 8) | r[CH_DMR_ID + 2];
	}
	out->dmo = (r[CH_LFLAG1] & LFLAG1_DMO) != 0;
	out->tot_s = (uint16_t)(r[CH_TOT] * 15u);
	out->scan_skip = (r[CH_FLAG4] & FLAG4_ZONE_SKIP) != 0;
	out->vox = (r[CH_FLAG4] & FLAG4_VOX) != 0;
	out->no_beep = (r[CH_LFLAG1] & LFLAG1_NO_BEEP) != 0;
	out->no_eco = (r[CH_LFLAG1] & LFLAG1_NO_ECO) != 0;
	out->roam = (r[CH_LFLAG1] & LFLAG1_ROAM) != 0;
	out->tone_burst = r[CH_SFR_B] != 0xFFu && (r[CH_SFR_B] & SFRB_TONE_BURST) != 0;	// 0xFF: a writer that fills unknown bytes
	out->accept_bad_crc = (r[CH_SFR_B] & SFRB_BAD_CRC_MASK) == SFRB_BAD_CRC_ON;
	if (r[CH_LFLAG1] & LFLAG1_SFR) {
		out->sfr_flag1 = LFLAG1_SFR;
		out->sfr_a = r[CH_SFR_A];
		out->sfr_b = r[CH_SFR_B];
	}
	out->alias_tx = (uint8_t)(((r[CH_FLAG1] & 0x02u) ? CODEPLUG_ALIAS_TS1_TEXT : 0u) |
				  ((r[CH_FLAG1] & 0x08u) ? CODEPLUG_ALIAS_TS2_TEXT : 0u) |
				  ((r[CH_FLAG1] & 0x01u) ? CODEPLUG_ALIAS_TS1_GPS : 0u) |
				  ((r[CH_FLAG1] & 0x04u) ? CODEPLUG_ALIAS_TS2_GPS : 0u));
#if CONFIG_MDC1200
	// An FM channel's signaling ID where the other modes keep their own ID. A type this firmware doesn't know
	// reads as none, and the bytes stay as they are (a DMR ID left on the channel too)
	uint8_t ani = r[CH_DMR_ID];
	if (out->mode == RADIO_MODE_FM && (r[CH_LFLAG1] & LFLAG1_ID) && (ani & ANI_MARK)) {
		if ((ani & ANI_TYPE_MASK) != CODEPLUG_ANI_NONE && (ani & ANI_TYPE_MASK) < CODEPLUG_ANI_TYPES) {
			out->dmr_id = 0;
			out->ani_type = ani & ANI_TYPE_MASK;
			out->ani_opts = (ani >> ANI_OPT_SHIFT) & ANI_OPT_MASK;
			out->ani_id = (uint16_t)((r[CH_DMR_ID + 1] << 8) | r[CH_DMR_ID + 2]);
		}
	}
#endif
	return true;
}

// A fresh record: what a CPS writes for a channel with nothing set (7.3.3)
static void blank_channel(uint8_t *r)
{
	memset(r, 0, CH_SIZE);
	memset(&r[CH_NAME], 0xFF, CODEPLUG_NAME_LEN);
	put16(&r[CH_RX_TONE], 0xFFFFu);
	put16(&r[CH_TX_TONE], 0xFFFFu);
	r[CH_DMR_ID + 1] = 0x16;	// the vendor defaults these bytes replaced
}

void codeplug_openfw_encode(const channel_t *ch, uint8_t *r)
{
	uint32_t rx;
	if (!freq(&r[CH_RX], &rx)) {
		blank_channel(r);	// not a record yet (erased or junk): start from the blank one
	}
	put_name(&r[CH_NAME], ch->name, CODEPLUG_NAME_LEN);
	put_freq(&r[CH_RX], ch->rx_hz);
	put_freq(&r[CH_TX], ch->tx_hz);
	r[CH_MODE] = ch->mode == RADIO_MODE_DMR ? 1 : 0;
	r[CH_POWER] = ch->power == CODEPLUG_POWER_DEFAULT ? 0 : power_to_byte(ch->power);
	r[CH_SQUELCH] = ch->squelch <= CODEPLUG_SQUELCH_OPEN ? ch->squelch : CODEPLUG_SQUELCH_DEFAULT;
	put16(&r[CH_RX_TONE], tone_word(&ch->rx_tone));
	put16(&r[CH_TX_TONE], tone_word(&ch->tx_tone));
	r[CH_FLAG4] = (uint8_t)((r[CH_FLAG4] & ~(FLAG4_VOX | FLAG4_ZONE_SKIP | FLAG4_RX_ONLY | FLAG4_25K)) |
				(ch->vox ? FLAG4_VOX : 0) | (ch->scan_skip ? FLAG4_ZONE_SKIP : 0) |
				(ch->rx_only ? FLAG4_RX_ONLY : 0) | (ch->bw == RADIO_BW_25K ? FLAG4_25K : 0));
	r[CH_FLAG2] = (uint8_t)((r[CH_FLAG2] & ~FLAG2_TS2) | (ch->timeslot == 2 ? FLAG2_TS2 : 0));
	r[CH_CC] = ch->color_code & 0x0Fu;
	put16(&r[CH_CONTACT], ch->contact);
	r[CH_RX_GROUP] = (uint8_t)(ch->listen_list <= 0xFFu ? ch->listen_list : 0);
	r[CH_LFLAG1] = (uint8_t)((r[CH_LFLAG1] & ~(LFLAG1_ID | LFLAG1_NO_BEEP | LFLAG1_NO_ECO | LFLAG1_DMO)) |
				 (ch->dmr_id != 0 ? LFLAG1_ID : 0) | (ch->no_beep ? LFLAG1_NO_BEEP : 0) |
				 (ch->no_eco ? LFLAG1_NO_ECO : 0) | (ch->dmo ? LFLAG1_DMO : 0));
	// The rest of SFR byte B is kept as read (the SFR fields are read only here). Bits 5-4 are always written, so the
	// byte is never 0xFF, which reads as "not set"
	r[CH_SFR_B] = (uint8_t)((r[CH_SFR_B] & ~(SFRB_TONE_BURST | SFRB_BAD_CRC_MASK)) |
				(ch->tone_burst ? SFRB_TONE_BURST : 0) | (ch->accept_bad_crc ? SFRB_BAD_CRC_ON : 0));
	uint32_t tot = (ch->tot_s + 14u) / 15u;
	r[CH_TOT] = (uint8_t)(tot > 255u ? 255u : tot);
	// Each timeslot's talker alias field: its text bit and its position (APRS) bit
	r[CH_FLAG1] = (uint8_t)((r[CH_FLAG1] & ~0x0Fu) | ((ch->alias_tx & CODEPLUG_ALIAS_TS1_TEXT) ? 0x02u : 0u) |
				((ch->alias_tx & CODEPLUG_ALIAS_TS2_TEXT) ? 0x08u : 0u) |
				((ch->alias_tx & CODEPLUG_ALIAS_TS1_GPS) ? 0x01u : 0u) |
				((ch->alias_tx & CODEPLUG_ALIAS_TS2_GPS) ? 0x04u : 0u));
	if (ch->dmr_id != 0) {
		r[CH_DMR_ID] = (uint8_t)(ch->dmr_id >> 16);
		r[CH_DMR_ID + 1] = (uint8_t)(ch->dmr_id >> 8);
		r[CH_DMR_ID + 2] = (uint8_t)ch->dmr_id;
	} else {
		r[CH_DMR_ID] = 0x00;
		r[CH_DMR_ID + 1] = 0x16;
		r[CH_DMR_ID + 2] = 0x00;
	}
#if CONFIG_MDC1200
	// An FM channel's signaling ID takes the DMR ID's bytes (open-firmware-cps.md 7.3.3.2)
	if (ch->mode == RADIO_MODE_FM && ch->ani_type != CODEPLUG_ANI_NONE) {
		r[CH_LFLAG1] |= LFLAG1_ID;
		r[CH_DMR_ID] = (uint8_t)(ANI_MARK | ((ch->ani_opts & ANI_OPT_MASK) << ANI_OPT_SHIFT) |
					 (ch->ani_type & ANI_TYPE_MASK));
		r[CH_DMR_ID + 1] = (uint8_t)(ch->ani_id >> 8);
		r[CH_DMR_ID + 2] = (uint8_t)ch->ani_id;
	}
#endif
}

static uint32_t ch_errors;	// a used channel that couldn't be read or decoded (codeplug_channel_errors)

static cp_got_t openfw_channel(uint16_t number, channel_t *out)
{
	uint8_t r[CH_SIZE];
	cp_got_t here = in_use(number);
	if (!cp_good(here) || cp_value(here) == 0) {
		return cp_good(here) ? cp_not_there() : here;
	}
	if (!flash_read(channel_addr(number), r, sizeof(r))) {
		ch_errors++;
		return cp_unread();
	}
	if (!codeplug_openfw_decode(r, out)) {
		ch_errors++;
		return cp_not_there();	// it couldn't be read at the index, and is no channel
	}
	return cp_got(1);
}

uint32_t codeplug_channel_errors(void)
{
	return ch_errors;
}

cp_got_t codeplug_channel(uint16_t number, channel_t *out)
{
	cp_got_t g = cp_not_there();
	storage_lock();
	cp_got_t have = stored();
	if (cp_good(have)) {
		g = openfw_channel(number, out);
		if (cp_good(g)) {
			codeplug_tag_apply(number, out);	// so no caller takes a tagged channel for a plain one
#if CONFIG_MDC1200
			if (out->kind != CODEPLUG_KIND_NONE && out->ani_type != CODEPLUG_ANI_NONE) {
				// not a signaling ID: this kind's unit ID, which reads as one (the bytes as they were)
				out->dmr_id = ((uint32_t)(ANI_MARK | ((out->ani_opts & ANI_OPT_MASK) << ANI_OPT_SHIFT) |
					       (out->ani_type & ANI_TYPE_MASK)) << 16) | out->ani_id;
				out->ani_type = out->ani_opts = CODEPLUG_ANI_NONE;
				out->ani_id = 0;
			}
#endif
		}
	} else if (source == CODEPLUG_BUILTIN && builtin_channel(number, out)) {
		g = cp_got(1);
	} else if (cp_is_unread(have)) {
		g = have;
	}
	storage_unlock();
	return g;
}

// The scans' block buffer (codeplug_contacts_each, codeplug_channel_names_each). Static, used only under the storage
// lock: on the stack it overflowed the radio task, whose DMR set-up scans through codeplug_contact_find (a DMR VFO whose
// talk target is a contact, at boot). in_scan marks it in use, so a scan nested in a scan's callback (same task: the
// lock is recursive) reads record by record instead of reusing it
#define CONTACTS_PER_READ	32u	// records per flash read in a scan: 768 bytes
#define CHANNELS_PER_READ	13u	// 728 bytes
static uint8_t scan_blk[CONTACTS_PER_READ * CONTACT_SIZE];
static bool in_scan;
_Static_assert(CHANNELS_PER_READ * CH_SIZE <= sizeof scan_blk, "channel block");

bool codeplug_channel_used(uint16_t number)
{
	return source == CODEPLUG_BUILTIN ? number >= 1 && number <= builtin_count : source == CODEPLUG_OPENFW && is_used(number);
}

cp_got_t codeplug_channel_name(uint16_t number, char out[CODEPLUG_NAME_LEN + 1])
{
	uint8_t r[CODEPLUG_NAME_LEN];
	cp_got_t g = cp_not_there();
	storage_lock();
	cp_got_t have = stored();
	if (cp_good(have)) {
		g = in_use(number);
		if (cp_good(g)) {
			g = cp_value(g) == 0 ? cp_not_there() :
			    flash_read(channel_addr(number) + CH_NAME, r, sizeof(r)) ? cp_got(1) : cp_unread();
		}
		if (cp_good(g)) {
			copy_name(out, r, CODEPLUG_NAME_LEN);
		}
	} else if (source == CODEPLUG_BUILTIN && number >= 1 && number <= builtin_count) {
		strncpy(out, builtin[builtin_map[number - 1u]].name, CODEPLUG_NAME_LEN);
		out[CODEPLUG_NAME_LEN] = '\0';
		g = cp_got(1);
	} else if (cp_is_unread(have)) {
		g = have;
	}
	storage_unlock();
	return g;
}

cp_got_t codeplug_channel_names_each(codeplug_name_fn fn, void *ctx, bool names)
{
	char name[CODEPLUG_NAME_LEN + 1];
	cp_got_t known = codeplug_channels_known();	// first: it may bring back what the walk goes over
	uint16_t top = codeplug_channel_count();
	bool ok = true, go = true;
	uint16_t n;
	for (uint16_t first = 1; first <= top && ok && go; first = (uint16_t)(first + n)) {
		// A block never crosses a bank: the next one starts after the bitmap
		n = (uint16_t)(CH_PER_BANK - (first - 1u) % CH_PER_BANK);
		n = n < CHANNELS_PER_READ ? n : CHANNELS_PER_READ;
		n = n < top - first + 1u ? n : (uint16_t)(top - first + 1u);
		storage_lock();
		bool table = source == CODEPLUG_BUILTIN, nested = in_scan;
		// Only the span from the first used record to the last
		uint16_t lo = first, hi = (uint16_t)(first + n - 1u);
		while (!table && lo <= hi && !is_used(lo)) {
			lo++;
		}
		while (!table && hi >= lo && !is_used(hi)) {
			hi--;
		}
		in_scan = true;
		ok = table || !names || nested || lo > hi ||
		     flash_read(channel_addr(lo), scan_blk, (uint32_t)(hi - lo + 1u) * CH_SIZE);
		for (uint16_t k = first; k < first + n && ok && go; k++) {
			const char *got = NULL;
			if (!names && (table || is_used(k))) {
				got = "";
			} else if (table || nested) {
				cp_got_t one = codeplug_channel_name(k, name);
				got = cp_good(one) ? name : NULL;
				if (cp_is_unread(one)) {
					ok = false;	// not an empty number
					break;
				}
			} else if (is_used(k)) {
				copy_name(name, &scan_blk[(k - lo) * CH_SIZE + CH_NAME], CODEPLUG_NAME_LEN);
				got = name;
			}
			go = fn(k, got, ctx);
		}
		in_scan = nested;
		storage_unlock();
	}
	return ok ? known : cp_unread();
}

uint16_t codeplug_zone_count(void)
{
	if (source == CODEPLUG_NONE) {
		return 0;
	}
	return zone_count;
}

bool codeplug_zones_stored(void)
{
	return source == CODEPLUG_OPENFW && zone_count > 0;
}

// The virtual zone All channels: every used channel in number order, from the in-use bitmap
#define ALL_CHANNELS	"All channels"

static bool all_used(uint16_t number)
{
	return source == CODEPLUG_BUILTIN || is_used(number);
}

uint16_t codeplug_all_count(void)
{
	uint16_t n = 0;
	if (source == CODEPLUG_NONE) {
		return 0;
	}
	storage_lock();
	for (uint16_t k = codeplug_channel_count(); k >= 1; k--) {
		n = (uint16_t)(n + (all_used(k) ? 1u : 0u));
	}
	storage_unlock();
	return n;
}

uint16_t codeplug_all_channel(uint16_t pos)
{
	uint16_t got = 0;
	if (source == CODEPLUG_NONE) {
		return 0;
	}
	storage_lock();
	uint16_t top = codeplug_channel_count();
	for (uint16_t k = 1; k <= top && got == 0; k++) {
		if (all_used(k) && pos-- == 0) {
			got = k;
		}
	}
	storage_unlock();
	return got;
}

uint16_t codeplug_all_pos(uint16_t number)
{
	uint16_t pos = 0;
	if (source == CODEPLUG_NONE || number < 1 || number > codeplug_channel_count()) {
		return CODEPLUG_ALL_NONE;
	}
	storage_lock();
	bool in = all_used(number);
	for (uint16_t k = 1; in && k < number; k++) {
		pos = (uint16_t)(pos + (all_used(k) ? 1u : 0u));
	}
	storage_unlock();
	return in ? pos : CODEPLUG_ALL_NONE;
}

#if CONFIG_ZONE_PRIORITY
// Under storage_lock. UNREAD: the keys are walked again at the next use
static cp_got_t slot_priority(uint8_t slot)
{
	uint8_t kv = codeplug_kv_serial();
	if (!zone_prio_read || kv != zone_prio_serial) {
		memset(zone_prio, 0, sizeof(zone_prio));
		codeplug_kv_cursor_t c;
		uint16_t key;
		uint8_t v[CODEPLUG_KV_SCALAR];
		cp_got_t g;
		uint32_t x;
		zone_prio_read = false;
		codeplug_kv_begin(&c, CODEPLUG_KEY_ZONE_PRIO, (uint16_t)(CODEPLUG_KEY_ZONE_PRIO + ZONE_SLOTS - 1u));
		while (cp_good(g = codeplug_kv_next(&c, &key, v, sizeof(v)))) {
			if (codeplug_kv_uint(v, cp_value(g), &x) && x <= 0xFFFFu) {
				zone_prio[key - CODEPLUG_KEY_ZONE_PRIO] = (uint16_t)x;
			}
		}
		if (cp_is_unread(g)) {
			return g;
		}
		zone_prio_serial = kv;
		zone_prio_read = true;
	}
	return cp_got(zone_prio[slot]);
}
#endif

// Stored zone index is there: UNREAD while the zones aren't known. Under storage_lock
static cp_got_t zone_there(uint16_t index)
{
	cp_got_t n = codeplug_zones_known();
	return !cp_good(n) ? n : index < cp_value(n) ? cp_got(0) : cp_not_there();
}

cp_got_t codeplug_zone(uint16_t index, zone_t *out)
{
	uint8_t r[ZONE_RECORD_80];
	if (index == CODEPLUG_ZONE_ALL && source != CODEPLUG_NONE) {
		memset(out, 0, sizeof(*out));
		strncpy(out->name, ALL_CHANNELS, CODEPLUG_NAME_LEN);
		out->all = true;
		out->members_unread = !cp_good(codeplug_channels_known());
		return cp_got(1);
	}
	storage_lock();
	cp_got_t g = zone_there(index);
	if (cp_good(g) && !flash_read(ZONE_DATA + zone_slot[index] * zone_record, r, zone_record)) {
		g = cp_unread();
	} else if (cp_good(g) && (r[0] == 0x00 || r[0] == 0xFF)) {
		g = cp_not_there();	// it couldn't be read at the index, and is no zone
	}
	if (cp_good(g)) {
		memset(out, 0, sizeof(*out));
		copy_name(out->name, r, ZONE_NAME_LEN);
		for (unsigned i = 0; i < zone_channels && out->count < CODEPLUG_ZONE_MAX; i++) {
			uint16_t n = le16(&r[ZONE_NAME_LEN + 2u * i]);
			if (n == 0) {
				break;
			}
			// One more try per zone, not one per member
			cp_got_t here = out->members_unread && n <= CH_MAX && !bank_known(n) ? cp_unread() : in_use(n);
			if (cp_is_unread(here)) {
				out->members_unread = true;	// a zone written back from this would lose it
			} else if (cp_value(here) != 0) {
				out->channels[out->count++] = n;	// skip references to empty or broken records
			}
		}
#if CONFIG_ZONE_PRIORITY
		// Kept only while it is a member: a channel removed by another editor leaves no priority behind
		cp_got_t p = slot_priority(zone_slot[index]);
		out->prio_unread = !cp_good(p);
		for (uint16_t i = 0; cp_good(p) && cp_value(p) != 0 && i < out->count; i++) {
			if (out->channels[i] == cp_value(p)) {
				out->priority = out->channels[i];
				break;
			}
		}
#endif
	}
	storage_unlock();
	return g;
}

cp_got_t codeplug_zone_name(uint16_t index, char out[CODEPLUG_NAME_LEN + 1])
{
	uint8_t r[ZONE_NAME_LEN];
	if (index == CODEPLUG_ZONE_ALL && source != CODEPLUG_NONE) {
		strncpy(out, ALL_CHANNELS, CODEPLUG_NAME_LEN + 1);
		return cp_got(1);
	}
	storage_lock();
	cp_got_t g = zone_there(index);
	if (cp_good(g) && !flash_read(ZONE_DATA + zone_slot[index] * zone_record, r, sizeof(r))) {
		g = cp_unread();
	} else if (cp_good(g) && (r[0] == 0x00 || r[0] == 0xFF)) {
		g = cp_not_there();
	}
	if (cp_good(g)) {
		copy_name(out, r, ZONE_NAME_LEN);
	}
	storage_unlock();
	return g;
}

// --- Editing ---

static const uint8_t zero[32];	// what the bitmaps and the quick keys are cleared with

// Finishes a save that an earlier edit left, or that was open at the index, then makes the index again. False when that
// save can't be finished, and once after an index made while it was open: its sectors looked empty or weren't read, so
// the edit was made from less than there is, and would write bitmaps, or a whole new codeplug, from that. An index
// that was right goes on being the base of the edit: the save it didn't see was answered as not saved
static bool index_settled(void)
{
	if (!codeplug_save_finished()) {
		return false;
	}
	index_fresh();
	bool settled = !seen_less;
	seen_less = false;
	return settled;
}

bool codeplug_settled(void)
{
	storage_lock();
	bool settled = index_settled();
	storage_unlock();
	return settled;
}

bool codeplug_save_finished(void)
{
	return !storage_pending() || cp_done(flash_write(0, NULL, 0));
}

static cp_put_t set_channel(uint16_t number, const channel_t *ch, const codeplug_tag_from_t *from);

// A codeplug to edit: the built-in set first becomes a stored one (its channels written, the bitmaps, zones and
// lists that may hold junk from other firmware cleared). Never over another firmware's codeplug (foreign): only
// codeplug_start_new clears that. And never while a part that wasn't read may be what makes it look blank
static cp_put_t materialize(void)
{
	if (!index_settled()) {
		return cp_put(CP_REFUSED);
	}
	cp_got_t have = stored();
	if (cp_good(have)) {
		return cp_put(CP_DONE);
	}
	if (cp_is_unread(have)) {
		return cp_put(CP_UNREAD);
	}
	if (source != CODEPLUG_BUILTIN || !storage_ready() || codeplug_foreign()) {
		return cp_put(CP_REFUSED);
	}
	if (cp_is_unread(codeplug_tag_any())) {
		return cp_put(CP_UNREAD);	// each channel below looks for a tag left at its number
	}
	cp_put_t p = cp_put(CP_DONE);
	for (unsigned bank = 0; bank < CH_BANKS && cp_done(p); bank++) {
		p = flash_write(bank_bitmap(bank), zero, CH_PER_BANK / 8u);
	}
	p = cp_done(p) ? flash_write(ZONE_BITMAP, zero, sizeof(zero)) : p;
	p = cp_done(p) ? flash_write(LIST_COUNTS, NULL, LIST_COUNT) : p;
	memset(used, 0, sizeof(used));
	channel_max = 0;
	zone_count = 0;
	zone_channels = 80;
	zone_record = ZONE_RECORD_80;
	source = CODEPLUG_OPENFW;
	for (uint16_t n = 1; n <= builtin_count && cp_done(p); n++) {
		channel_t ch;
		builtin_channel(n, &ch);
		p = set_channel(n, &ch, NULL);
	}
	if (!cp_done(p)) {
		index_all();
		serial++;
		return cp_put(CP_NOT_SAVED);	// whatever stopped it: the bitmaps are cleared
	}
	return p;
}

// Also the rest the evidence reads (the callsign and DMR ID, the contacts) and what the radio reads (boot text, quick
// keys), so the codeplug made is a clean one and the next start-up finds it ours
cp_put_t codeplug_start_new(void)
{
	_Static_assert(sizeof(zero) >= CODEPLUG_QUICK_KEYS * 2u, "zero clears the quick keys");
	cp_put_t p = cp_put(CP_REFUSED);
	storage_lock();
	if (index_settled() && !codeplug_foreign()) {
		// Nothing to clear: the edit makes the codeplug as for a blank flash. Not known yet: nothing is cleared
		p = cp_put(cp_is_unread(stored()) ? CP_UNREAD : CP_DONE);
	} else if (!index_held && codeplug_foreign() && storage_ready()) {
		p = flash_write(GEN_BASE, NULL, GEN_CLEAR);
		p = cp_done(p) ? flash_write(BOOT_TEXT, NULL, 2u * CODEPLUG_NAME_LEN) : p;
		p = cp_done(p) ? flash_write(QUICK_KEYS, zero, CODEPLUG_QUICK_KEYS * 2u) : p;
		p = cp_done(p) ? flash_write(CONTACT_BASE, NULL, CONTACT_COUNT * CONTACT_SIZE) : p;
		// The settings area: keys from before the other firmware (it never wrote there) would come back to
		// life in a codeplug meant to be clean (docs/spec/codeplug-settings.md 5)
		p = cp_done(p) ? flash_write(EE(CODEPLUG_KV_ADDR), NULL, STORAGE_SECTOR) : p;
		if (cp_done(p)) {
			// Cleared: ours from now on (a failure re-reads it), and the owner chose to clear what wasn't read:
			// materialize writes every bitmap
			ev_bad = ev_unread = 0;
			banks_unread = 0;
			zones_unread = none_read = false;
			serial++;	// what was found in the settings area is of before
			p = materialize();
		}
		if (!cp_done(p)) {
			index_all();
			serial++;
			p = cp_put(CP_NOT_SAVED);
		}
	}
	storage_unlock();
	return p;
}

// One record of the codeplug, or part of one: what every setting's writer does
static cp_put_t put_bytes(uint32_t addr, const void *buf, uint32_t len)
{
	storage_lock();
	cp_put_t p = materialize();
	if (cp_done(p)) {
		p = flash_write(addr, buf, len);
		serial++;	// a failed write too: what is there now is read again
	}
	storage_unlock();
	return p;
}

static cp_put_t write_bitmap(uint16_t number)
{
	unsigned bank = (number - 1u) / CH_PER_BANK;
	return flash_write(bank_bitmap(bank), &used[bank * (CH_PER_BANK / 8u)], CH_PER_BANK / 8u);
}

static uint16_t first_free(void)
{
	uint16_t n;
	for (n = 1; n <= CH_MAX && (is_used(n) || !bank_known(n)); n++) {
	}
	return n;
}

cp_got_t codeplug_free_channel(void)
{
	storage_lock();
	cp_got_t g = stored();
	if (cp_good(g)) {
		uint16_t n = first_free();
		if (n > CH_MAX && banks_unread != 0) {
			look_at_banks();
			n = first_free();
		}
		g = n <= CH_MAX ? cp_got(n) : banks_unread != 0 ? cp_unread() : cp_not_there();
	} else if (cp_absent(g)) {
		_Static_assert(CH_MAX > UINT8_MAX, "the built-in set never takes every number");
		g = cp_got(source == CODEPLUG_BUILTIN ? builtin_count + 1 : 1);
	}
	storage_unlock();
	return g;
}

static cp_put_t write_flag4(uint16_t number, uint8_t flag4)
{
	return flash_write(channel_addr(number) + CH_FLAG4, &flag4, 1);
}

// ch written at number, with its tag (docs/spec/channel-modes.md 2.4): from its own, or from what from says. Everything
// the write depends on is read before the first byte is written
static cp_put_t set_channel(uint16_t number, const channel_t *ch, const codeplug_tag_from_t *from)
{
	uint8_t r[CH_SIZE], src[CH_SIZE];
	char old_name[CODEPLUG_NAME_LEN + 1], src_name[CODEPLUG_NAME_LEN + 1];
	codeplug_tag_from_t copy;
	codeplug_tag_plan_t plan;
	if (number < 1 || number > CH_MAX || ch->rx_hz == 0 || ch->tx_hz == 0 || ch->rx_hz >= 1000000000u ||
	    ch->tx_hz >= 1000000000u) {
		return cp_put(CP_REFUSED);
	}
	if (ch->tag_unread) {
		return cp_put(CP_UNREAD);	// ch was read without its tag: this would write the kind away
	}
	const bool copied = from != NULL && from->number != 0;
	storage_lock();
	cp_put_t p = materialize();
	cp_got_t here = cp_done(p) ? in_use(number) : cp_not_there();
	const bool old = cp_good(here) && cp_value(here) != 0;
	if (cp_done(p) && (cp_is_unread(here) || (old && !flash_read(channel_addr(number), r, sizeof(r))))) {
		p = cp_put(CP_UNREAD);
	}
	if (cp_done(p) && copied) {
		cp_got_t there = in_use(from->number);
		if (!cp_good(there) || cp_value(there) == 0) {
			p = cp_stop(cp_good(there) ? cp_not_there() : there);
		} else if (!flash_read(channel_addr(from->number), src, sizeof(src))) {
			p = cp_put(CP_UNREAD);
		} else {
			copy_name(src_name, &src[CH_NAME], CODEPLUG_NAME_LEN);
			copy = (codeplug_tag_from_t){ .number = from->number, .name = src_name };
			from = &copy;
		}
	}
	if (cp_done(p)) {
		if (old) {
			copy_name(old_name, &r[CH_NAME], CODEPLUG_NAME_LEN);
		}
		p = codeplug_tag_plan(&plan, number, ch, old ? old_name : NULL, from);
	}
	if (cp_done(p)) {
		if (!old) {
			blank_channel(r);	// a free slot's bytes aren't ours to keep (another firmware's, or deleted)
		}
		const uint8_t own = FLAG4_RX_ONLY | FLAG4_25K;
		const uint8_t old_flag4 = r[CH_FLAG4];
		uint8_t base_mode = copied ? src[CH_MODE] : r[CH_MODE], base_flag4 = copied ? src[CH_FLAG4] : r[CH_FLAG4];
		codeplug_openfw_encode(ch, r);
		if (ch->kind != CODEPLUG_KIND_NONE && plan.base_own && (old || copied)) {
			// The tag says the base record is a channel of its own (flag bit 1). Its mode, receive-only bit and
			// bandwidth are that channel's: ch has the kind's in their place, so they stay as stored
			r[CH_MODE] = base_mode;
			r[CH_FLAG4] = (uint8_t)((r[CH_FLAG4] & ~own) | (base_flag4 & own));
		} else if (ch->kind != CODEPLUG_KIND_NONE) {
			r[CH_MODE] = 1;		// the safe base: a radio that doesn't know the kind receives DMR
			r[CH_FLAG4] |= FLAG4_RX_ONLY;
		}
		// A record that is a channel of its own transmits as a plain one as soon as its tag doesn't fit it. So it is
		// receive only before the tag changes, until the last write
		const bool hold = plan.loses_own && (old_flag4 & FLAG4_RX_ONLY) == 0;
		if (hold) {
			p = write_flag4(number, old_flag4 | FLAG4_RX_ONLY);
		}
		// The tag first: a cut after it leaves a tag whose name doesn't fit the record, which isn't used. Then the
		// record, and last the in-use bit that makes a new one a channel
		if (cp_done(p)) {
			p = codeplug_tag_carry_out(&plan, number);
			if (hold && !cp_done(p) && cp_code(p) != CP_NOT_SAVED && !cp_done(write_flag4(number, old_flag4))) {
				p = cp_put(CP_NOT_SAVED);	// the tag is as it was, the record isn't
			}
		}
		if (cp_done(p)) {
			p = flash_write(channel_addr(number), r, sizeof(r));
		}
		if (cp_done(p) && !old) {
			set_used(number, true);
			p = write_bitmap(number);
			if (!cp_done(p)) {
				set_used(number, false);
			}
		}
		find_max();
		serial++;
	}
	storage_unlock();
	return p;
}

cp_put_t codeplug_set_channel(uint16_t number, const channel_t *ch)
{
	return set_channel(number, ch, NULL);
}

cp_put_t codeplug_set_channel_tag(uint16_t number, const channel_t *ch, const codeplug_tag_t *t, const uint8_t *params,
				  uint16_t len)
{
	if (ch->kind == CODEPLUG_KIND_NONE || ch->kind != t->kind) {
		return cp_put(CP_REFUSED);
	}
	const codeplug_tag_from_t from = { .tag = t, .params = params, .len = len };
	return set_channel(number, ch, &from);
}

cp_put_t codeplug_set_channel_copy(uint16_t number, const channel_t *ch, uint16_t of)
{
	if (of < 1 || of > CH_MAX) {
		return cp_put(CP_REFUSED);
	}
	const codeplug_tag_from_t from = { .number = of };
	return set_channel(number, ch, ch->kind != CODEPLUG_KIND_NONE && of != number ? &from : NULL);
}

// The power byte as firmware read it before BOARD_POWER_DIRECT_MIN: spread under 9 levels, one byte per level from 9
static uint8_t power_from_byte_legacy(uint8_t count, uint8_t n)
{
	return count >= 9u ? board_power_direct_level(count, n) : board_power_spread_level(count, n);
}

codeplug_migrate_t codeplug_power_migrate(uint8_t saved_levels)
{
	uint8_t old = board.power_legacy_count;
	// A board with power_bytes keeps its channels by its own bytes (board.h): never migrated
	if (board.power_legacy == NULL || board.power_bytes != NULL || old == 0 || board.power_count == 0 ||
	    old == board.power_count ||
	    (saved_levels != old && saved_levels != 0u)) {
		return CODEPLUG_MIGRATE_NONE;
	}
	storage_lock();
	// All of it readable before the first byte changes: a second run would take a level already moved for an old one
	bool ok = index_settled() && cp_good(codeplug_channels_known());
	for (uint16_t n = 1; ok && source == CODEPLUG_OPENFW && n <= channel_max; n++) {
		uint8_t b;
		ok = !is_used(n) || flash_read(channel_addr(n) + CH_POWER, &b, 1);
	}
	uint8_t *buf = ok ? storage_buffer_acquire() : NULL;
	ok = buf != NULL;
	bool changed = false;
	uint32_t base = 0;
	bool loaded = false, patched = false;
	// Each sector read once and written once with all its channels: a journaled write per channel would cost two erases
	for (uint16_t n = 1; ok && source == CODEPLUG_OPENFW && n <= channel_max; n++) {
		if (!is_used(n)) {
			continue;
		}
		uint32_t addr = channel_addr(n) + CH_POWER;
		uint32_t sec = addr & ~(uint32_t)(STORAGE_SECTOR - 1u);
		if (!loaded || sec != base) {
			if (patched) {
				ok = storage_sector_write(base, buf);
				changed = changed || ok;
				patched = false;
			}
			base = sec;
			loaded = true;
			ok = ok && flash_read(base, buf, STORAGE_SECTOR);
			if (!ok) {
				break;
			}
		}
		uint8_t b = buf[addr - base];
		if (b == 0) {
			continue;
		}
		uint8_t level = board.power_legacy[power_from_byte_legacy(old, b)];
		if (level >= board.power_count) {
			level = (uint8_t)(board.power_count - 1u);
		}
		if (power_from_byte(b) != level) {
			buf[addr - base] = power_to_byte(level);
			patched = true;
		}
	}
	if (ok && patched) {
		ok = storage_sector_write(base, buf);
		changed = changed || ok;
	}
	if (buf != NULL) {
		storage_buffer_release();
	}
	if (changed) {
		serial++;
	}
	storage_unlock();
	return ok ? CODEPLUG_MIGRATE_DONE : CODEPLUG_MIGRATE_FAILED;
}

cp_put_t codeplug_delete_channel(uint16_t number)
{
	if (number < 1 || number > CH_MAX) {
		return cp_put(CP_REFUSED);
	}
	storage_lock();
	cp_put_t p = materialize();
	cp_got_t here = cp_done(p) ? in_use(number) : cp_not_there();
	cp_got_t tag = cp_done(p) ? codeplug_tag_stored(number) : cp_not_there();
	if (cp_done(p) && (cp_is_unread(here) || cp_is_unread(tag))) {
		p = cp_put(CP_UNREAD);
	}
	if (cp_done(p)) {
		const bool old = cp_value(here) != 0;
		if (old) {
			set_used(number, false);
			p = write_bitmap(number);
			if (!cp_done(p)) {
				set_used(number, true);
			}
		}
		// Its tag goes too: a channel written at this number later is a new one
		if (cp_done(p) && cp_good(tag)) {
			p = codeplug_tag_remove(number);
			if (!cp_done(p) && old) {
				p = cp_put(CP_NOT_SAVED);	// the channel is gone, its tag isn't
			}
		}
		find_max();
		serial++;
	}
	storage_unlock();
	return p;
}

// Whether zone slot can be written: every member a channel, and no member of the stored one hidden
static cp_put_t members_ok(uint16_t index, const zone_t *z, uint8_t old[ZONE_RECORD_80])
{
	for (uint16_t i = 0; i < z->count; i++) {
		cp_got_t here = in_use(z->channels[i]);
		if (!cp_good(here) || cp_value(here) == 0) {
			return cp_put(cp_is_unread(here) ? CP_UNREAD : CP_REFUSED);
		}
	}
	if (index >= zone_count) {
		return cp_put(CP_DONE);
	}
	if (!flash_read(ZONE_DATA + zone_slot[index] * zone_record, old, zone_record)) {
		return cp_put(CP_UNREAD);
	}
	// A channel of a bank that isn't known isn't in z: written back, the zone would lose it
	for (unsigned i = 0; banks_unread != 0 && i < zone_channels; i++) {
		uint16_t n = le16(&old[ZONE_NAME_LEN + 2u * i]);
		if (n == 0) {
			break;
		}
		if (n <= CH_MAX && !bank_known(n)) {
			return cp_put(CP_UNREAD);
		}
	}
	return cp_put(CP_DONE);
}

// What a zone write does with the priority key of its slot
typedef struct {
	uint16_t key, value;
	bool write;
	bool first;	// before the record: what the stored record lists hides the new value until then
} zone_key_t;

static cp_put_t put_zone_key(const zone_key_t *k)
{
	uint8_t v[2] = { (uint8_t)k->value, (uint8_t)(k->value >> 8) };
	return !k->write ? cp_put(CP_DONE) : k->value != 0 ? codeplug_kv_set(k->key, v, sizeof(v)) :
	    codeplug_kv_remove(k->key);
}

// Every read of it done here. old: the stored record, NULL for a new zone
static cp_put_t plan_zone_key(zone_key_t *k, uint8_t slot, const zone_t *z, const uint8_t *old, uint16_t channels)
{
	memset(k, 0, sizeof(*k));
#if CONFIG_ZONE_PRIORITY
	if (z->prio_unread) {
		// z was read without it. An edit of the rest leaves the key alone: what it names is shown while it is a member.
		// A new zone made from z would be without it
		return cp_put(z->priority != 0 || old == NULL ? CP_UNREAD : CP_DONE);
	}
	cp_got_t now = slot_priority(slot);
	if (!cp_good(now)) {
		return cp_put(CP_UNREAD);
	}
	k->key = (uint16_t)(CODEPLUG_KEY_ZONE_PRIO + slot);
	for (uint16_t i = 0; z->priority != 0 && i < z->count; i++) {
		if (z->channels[i] == z->priority) {
			k->value = z->priority;
		}
	}
	// Only when it changes: most zone writes leave the key area alone
	k->write = cp_value(now) != k->value;
	k->first = true;	// a new zone in a freed slot must not take the old one's
	for (uint16_t i = 0; old != NULL && k->value != 0 && k->first && i < channels; i++) {
		uint16_t n = le16(&old[ZONE_NAME_LEN + 2u * i]);
		if (n == 0) {
			break;
		}
		k->first = n != k->value;
	}
	if (old != NULL && k->value == 0) {
		k->first = false;
	}
#else
	(void)slot;
	(void)z;
	(void)old;
	(void)channels;
#endif
	return cp_put(CP_DONE);
}

cp_put_t codeplug_set_zone(uint16_t index, const zone_t *z)
{
	uint8_t r[ZONE_RECORD_80], old[ZONE_RECORD_80];
	if (z->count > CODEPLUG_ZONE_MAX || z->name[0] == '\0') {
		return cp_put(CP_REFUSED);
	}
	if (z->members_unread) {
		return cp_put(CP_UNREAD);	// z was read without some of its channels: this would write them away
	}
	storage_lock();
	cp_put_t p = materialize();
	if (cp_done(p)) {
		// members_ok asks for the banks of the stored members too; before the count, it can index again
		look_at_banks();
		cp_got_t known = codeplug_zones_known();
		p = !cp_good(known) ? cp_put(CP_UNREAD) : index > zone_count ? cp_put(CP_REFUSED) : members_ok(index, z, old);
	}
	// A fresh zone table gets the 80-channel layout (slot 0's padding selects it). The old 16-channel layout holds at
	// most 16 per zone; switching layouts would need every zone rewritten
	const bool append = index >= zone_count;
	const uint16_t channels = zone_count == 0 ? 80u : zone_channels;
	const uint32_t record = zone_count == 0 ? ZONE_RECORD_80 : zone_record;
	uint16_t slot = append ? codeplug_zone_add_index() : zone_slot[index];
	const uint32_t bits_at = ZONE_BITMAP + slot / 8u;
	uint8_t bits = 0;
	zone_key_t key;
	if (cp_done(p) && (z->count > channels || slot >= ZONE_SLOTS)) {
		p = cp_put(CP_NO_ROOM);
	}
	if (cp_done(p) && append && !flash_read(bits_at, &bits, 1)) {
		p = cp_put(CP_UNREAD);
	}
	if (cp_done(p)) {
		p = plan_zone_key(&key, (uint8_t)slot, z, append ? NULL : old, channels);
	}
	if (cp_done(p)) {
		memset(r, 0, sizeof(r));
		put_name(r, z->name, ZONE_NAME_LEN);
		for (uint16_t i = 0; i < z->count; i++) {
			put16(&r[ZONE_NAME_LEN + 2u * i], z->channels[i]);
		}
		if (key.first) {
			p = put_zone_key(&key);
		}
		if (cp_done(p) && (append || memcmp(r, old, record) != 0)) {
			p = flash_write(ZONE_DATA + slot * record, r, record);
		}
		if (cp_done(p) && append) {
			bits |= (uint8_t)(1u << (slot % 8u));	// last: it makes the record a zone
			p = flash_write(bits_at, &bits, 1);
		}
		if (cp_done(p) && !key.first) {
			p = put_zone_key(&key);
			if (!cp_done(p) && memcmp(r, old, record) != 0) {
				p = cp_put(CP_NOT_SAVED);	// the zone is saved, its priority isn't
			}
		}
		if (cp_done(p) && append) {
			zone_channels = channels;
			zone_record = record;
			// An added zone takes the lowest free slot, and zones are in slot order: slot zones come before it
			memmove(&zone_slot[slot + 1u], &zone_slot[slot], (zone_count - slot) * sizeof(zone_slot[0]));
			zone_slot[slot] = (uint8_t)slot;
			zone_count++;
		}
		if (cp_done(p)) {
			zone_written = append ? slot : index;
		}
		serial++;
	}
	storage_unlock();
	return p;
}

uint16_t codeplug_zone_written(void)
{
	return zone_written;
}

uint16_t codeplug_zone_add_index(void)
{
	// The lowest free slot; zones are indexed in slot order, so the slots before it are zones 0..slot-1
	storage_lock();
	bool taken[ZONE_SLOTS] = { false };
	for (uint8_t i = 0; i < zone_count; i++) {
		taken[zone_slot[i]] = true;
	}
	uint16_t slot = 0;
	while (slot < ZONE_SLOTS && taken[slot]) {
		slot++;
	}
	storage_unlock();
	return slot;
}

uint16_t codeplug_zone_capacity(void)
{
	storage_lock();
	uint16_t n = codeplug_zones_stored() ? zone_channels : CODEPLUG_ZONE_MAX;
	storage_unlock();
	return n;
}

cp_put_t codeplug_delete_zone(uint16_t index)
{
	storage_lock();
	cp_put_t p = cp_put(CP_REFUSED);
	if (index_settled()) {
		cp_got_t there = zone_there(index);
		p = cp_good(there) ? cp_put(CP_DONE) : cp_stop(there);
	}
	uint8_t bits = 0;
	const uint8_t slot = cp_done(p) ? zone_slot[index] : 0;
	const uint32_t bits_at = ZONE_BITMAP + slot / 8u;
	if (cp_done(p) && !flash_read(bits_at, &bits, 1)) {
		p = cp_put(CP_UNREAD);
	}
	if (cp_done(p)) {
		bits &= (uint8_t)~(1u << (slot % 8u));
		p = flash_write(bits_at, &bits, 1);
		if (cp_done(p)) {
			zone_count--;
			memmove(&zone_slot[index], &zone_slot[index + 1u], (zone_count - index) * sizeof(zone_slot[0]));
#if CONFIG_ZONE_PRIORITY
			// Its priority goes if it can. One left behind is no zone's: a new zone in the slot writes its own first
			cp_got_t prio = slot_priority(slot);
			if (cp_good(prio) && cp_value(prio) != 0) {
				cp_put_t left = codeplug_kv_remove((uint16_t)(CODEPLUG_KEY_ZONE_PRIO + slot));
				(void)left;
			}
#endif
		}
		serial++;
	}
	storage_unlock();
	return p;
}

// len bytes at addr when a codeplug is stored: GOOD, NOT_THERE without one, UNREAD
static cp_got_t get_bytes(uint32_t addr, void *buf, uint32_t len)
{
	storage_lock();
	cp_got_t g = stored();
	if (cp_good(g) && !flash_read(addr, buf, len)) {
		g = cp_unread();
	}
	storage_unlock();
	return g;
}

cp_got_t codeplug_radio_name(char out[CODEPLUG_NAME_LEN + 1])
{
	uint8_t b[GEN_NAME_LEN];
	out[0] = '\0';
	cp_got_t g = get_bytes(GEN_CALLSIGN, b, sizeof(b));
	if (cp_good(g)) {
		copy_name(out, b, GEN_NAME_LEN);
	}
	return g;
}

cp_got_t codeplug_quick_keys(uint16_t out[CODEPLUG_QUICK_KEYS])
{
	uint8_t b[CODEPLUG_QUICK_KEYS * 2u];
	cp_got_t g = get_bytes(QUICK_KEYS, b, sizeof(b));
	for (unsigned i = 0; i < CODEPLUG_QUICK_KEYS; i++) {
		out[i] = cp_good(g) ? le16(&b[2u * i]) : 0;
	}
	return g;
}

cp_put_t codeplug_set_quick_keys(const uint16_t in[CODEPLUG_QUICK_KEYS])
{
	uint8_t b[CODEPLUG_QUICK_KEYS * 2u];
	for (unsigned i = 0; i < CODEPLUG_QUICK_KEYS; i++) {
		put16(&b[2u * i], in[i]);
	}
	return put_bytes(QUICK_KEYS, b, sizeof(b));
}

cp_got_t codeplug_boot_text(char line1[CODEPLUG_NAME_LEN + 1], char line2[CODEPLUG_NAME_LEN + 1])
{
	uint8_t b[2u * CODEPLUG_NAME_LEN];
	line1[0] = line2[0] = '\0';
	cp_got_t g = get_bytes(BOOT_TEXT, b, sizeof(b));
	if (cp_good(g)) {
		copy_name(line1, b, CODEPLUG_NAME_LEN);
		copy_name(line2, b + CODEPLUG_NAME_LEN, CODEPLUG_NAME_LEN);
	}
	return g;
}

#if CONFIG_APRS_AFSK
// APRS configuration records (the AX.25 half reads them) (open-firmware-cps.md 7.3.8)
#define APRS_BASE	EE(0x1588u)
#define APRS_SIZE	0x40u
#define APRS_MAGIC	0x4153u	// 0x4152: the older layout, ambiguity one bit lower

static void aprs_path(char *out, const uint8_t *p)
{
	char call[7];
	copy_name(call, p, 6);
	unsigned n = 0;
	while (call[n] != '\0' && call[n] != ' ') {
		n++;
	}
	call[n] = '\0';
	out[0] = '\0';
	if (n == 0) {
		return;
	}
	memcpy(out, call, n);
	if (p[6] >= 1 && p[6] <= 15) {
		out[n++] = '-';
		if (p[6] >= 10) {
			out[n++] = '1';
		}
		out[n++] = (char)('0' + p[6] % 10u);
	}
	out[n] = '\0';
}

cp_got_t codeplug_aprs(uint8_t n, codeplug_aprs_t *out)
{
	uint8_t b[APRS_SIZE];
	memset(out, 0, sizeof(*out));
	if (n < 1 || n > CODEPLUG_APRS_CONFIGS) {
		return cp_not_there();
	}
	cp_got_t g = get_bytes(APRS_BASE + (uint32_t)(n - 1u) * APRS_SIZE, b, sizeof(b));
	if (!cp_good(g)) {
		return g;
	}
	uint16_t magic = le16(&b[0x3E]);
	if (b[0] == 0xFF || b[0] == 0x00 || (magic != APRS_MAGIC && magic != APRS_MAGIC - 1u)) {
		return cp_not_there();
	}
	out->ssid = b[0x08] <= 15 ? b[0x08] : 0;
	aprs_path(out->path[0], &b[0x0F]);
	aprs_path(out->path[1], &b[0x16]);
	out->sym_table = (char)b[0x1D];
	out->sym_code = (char)b[0x1E];
	if (out->sym_code < '!' || out->sym_code > '~') {
		out->sym_table = out->sym_code = 0;
	}
	copy_name(out->comment, &b[0x1F], CODEPLUG_APRS_COMMENT);
	uint8_t amb = magic == APRS_MAGIC ? (uint8_t)(b[0x3D] >> 5) : (uint8_t)((b[0x3D] >> 4) & 7u);
	out->ambiguity = amb <= 4 ? amb : 4;
	if (!freq(&b[0x37], &out->tx_hz)) {
		out->tx_hz = 0;
	}
	return g;
}

// One path entry from "CALL-N" (or "" for none): the callsign space padded, then the SSID
static void put_aprs_path(uint8_t *p, const char *text)
{
	unsigned n = 0;
	memset(p, ' ', 6);
	p[6] = 0;
	while (n < 6 && text[n] != '\0' && text[n] != '-') {
		p[n] = (uint8_t)text[n];
		n++;
	}
	if (text[n] == '-') {
		unsigned ssid = 0;
		for (const char *d = &text[n + 1u]; *d >= '0' && *d <= '9'; d++) {
			ssid = ssid * 10u + (unsigned)(*d - '0');
		}
		p[6] = ssid <= 15 ? (uint8_t)ssid : 0;
	}
}

// Rewrite len bytes at off of configuration n's record, after checking it holds a configuration
static cp_put_t aprs_patch(uint8_t n, uint8_t off, const uint8_t *bytes, uint8_t len)
{
	uint8_t b[APRS_SIZE];
	if (n < 1 || n > CODEPLUG_APRS_CONFIGS) {
		return cp_put(CP_REFUSED);
	}
	uint32_t addr = APRS_BASE + (uint32_t)(n - 1u) * APRS_SIZE;
	cp_put_t p;
	storage_lock();
	cp_got_t g = get_bytes(addr, b, sizeof(b));
	uint16_t magic = cp_good(g) ? le16(&b[0x3E]) : 0;
	if (cp_good(g) && b[0] != 0xFF && b[0] != 0x00 && (magic == APRS_MAGIC || magic == APRS_MAGIC - 1u)) {
		p = flash_write(addr + off, bytes, len);
		serial++;
	} else {
		p = cp_stop(g);
	}
	storage_unlock();
	return p;
}

cp_put_t codeplug_set_aprs_path(uint8_t n, const char *path1, const char *path2)
{
	uint8_t p[14];
	put_aprs_path(&p[0], path1);
	put_aprs_path(&p[7], path2);
	return aprs_patch(n, 0x0Fu, p, sizeof(p));
}

cp_put_t codeplug_set_aprs_ssid(uint8_t n, uint8_t ssid)
{
	return ssid <= 15 ? aprs_patch(n, 0x08u, &ssid, 1) : cp_put(CP_REFUSED);
}

cp_put_t codeplug_set_aprs_freq(uint8_t n, uint32_t hz)
{
	uint8_t f[4];
	put_freq(f, hz);
	return aprs_patch(n, 0x37u, f, sizeof(f));
}
#endif

cp_put_t codeplug_set_radio_name(const char *name)
{
	uint8_t b[GEN_NAME_LEN];
	put_name(b, name, GEN_NAME_LEN);
	return put_bytes(GEN_CALLSIGN, b, sizeof(b));
}

cp_put_t codeplug_set_boot_text(const char *line1, const char *line2)
{
	uint8_t b[2u * CODEPLUG_NAME_LEN];
	put_name(b, line1, CODEPLUG_NAME_LEN);
	put_name(b + CODEPLUG_NAME_LEN, line2, CODEPLUG_NAME_LEN);
	return put_bytes(BOOT_TEXT, b, sizeof(b));
}

#if CONFIG_DMR
// DMR ID or talkgroup: 8 BCD digits, bytes in reading order; 0 if malformed or out of the 24-bit range
static uint32_t bcd_id(const uint8_t *p)
{
	uint32_t word = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
	uint32_t v;
	if (!bcd(word, 8, &v) || v > 0xFFFFFFu) {
		return 0;
	}
	return v;
}

static void put_bcd_id(uint8_t *p, uint32_t id)
{
	uint32_t w = to_bcd(id, 8);
	p[0] = (uint8_t)(w >> 24);
	p[1] = (uint8_t)(w >> 16);
	p[2] = (uint8_t)(w >> 8);
	p[3] = (uint8_t)w;
}

cp_got_t codeplug_dmr_id(void)
{
	uint8_t b[4];
	cp_got_t g = get_bytes(GEN_DMR_ID, b, sizeof(b));
	uint32_t id = cp_good(g) ? bcd_id(b) : 0;
	return !cp_good(g) ? g : id != 0 ? cp_got((int32_t)id) : cp_not_there();
}

cp_put_t codeplug_set_dmr_id(uint32_t id)
{
	uint8_t b[4];
	if (id > 0xFFFFFFu) {
		return cp_put(CP_REFUSED);
	}
	if (id == 0) {
		memset(b, 0xFF, sizeof(b));
	} else {
		put_bcd_id(b, id);
	}
	return put_bytes(GEN_DMR_ID, b, sizeof(b));
}

// One contact record decoded; false for an empty or unusable slot
static bool contact_decode(const uint8_t *r, contact_t *out)
{
	if (r[0] == 0xFF || r[0x14] > CONTACT_ALL_CALL) {
		return false;
	}
	memset(out, 0, sizeof(*out));
	copy_name(out->name, r, CODEPLUG_NAME_LEN);
	out->type = r[0x14];
	out->id = out->type == CONTACT_ALL_CALL ? 0xFFFFFFu : bcd_id(&r[0x10]);
	if (out->id == 0) {
		return false;
	}
	if (r[0x17] != 0xFF && (r[0x17] & 0x01u) == 0) {
		out->timeslot = (r[0x17] & 0x02u) ? 2 : 1;
	}
	return true;
}

// The contacts are read on the built-in set too: the first contact saved from the keypad (a new or a sanitized radio)
// needs its free slot and duplicate check, and a contact the CPS stored beside no channels is still there. Not
// another firmware's: codeplug_start_new clears them before the first edit
static cp_got_t contacts_shown(void)
{
	storage_lock();
	cp_got_t g = source == CODEPLUG_BUILTIN ? codeplug_ours() : cp_got(1);
	g = source == CODEPLUG_NONE ? cp_not_there() : g;
	storage_unlock();
	return g;
}

cp_got_t codeplug_contact(uint16_t index, contact_t *out)
{
	uint8_t r[CONTACT_SIZE];
	if (index < 1 || index > CODEPLUG_CONTACTS_MAX) {
		return cp_not_there();
	}
	storage_lock();
	cp_got_t g = contacts_shown();
	if (cp_good(g) && !flash_read(CONTACT_BASE + (index - 1u) * CONTACT_SIZE, r, sizeof(r))) {
		g = cp_unread();
	}
	storage_unlock();
	return !cp_good(g) ? g : contact_decode(r, out) ? cp_got(1) : cp_not_there();
}

cp_got_t codeplug_contacts_each(codeplug_contact_fn fn, void *ctx)
{
	cp_got_t shown = contacts_shown();
	if (cp_absent(shown) && source == CODEPLUG_BUILTIN) {
		// Another firmware's contacts: none shown, every slot free (the first edit clears them)
		for (uint16_t index = 1; index <= CODEPLUG_CONTACTS_MAX && fn(index, NULL, ctx); index++) {
		}
		return cp_got(1);
	}
	if (!cp_good(shown)) {
		return shown;
	}
	contact_t c;
	bool ok = true, go = true;
	// The lock is taken per read, so the radio task's own reads wait for one block's callbacks at most
	for (unsigned first = 0; first < CODEPLUG_CONTACTS_MAX && ok && go; first += CONTACTS_PER_READ) {
		unsigned n = CODEPLUG_CONTACTS_MAX - first < CONTACTS_PER_READ ? CODEPLUG_CONTACTS_MAX - first
									  : CONTACTS_PER_READ;
		storage_lock();
		bool nested = in_scan;
		in_scan = true;
		ok = nested || flash_read(CONTACT_BASE + first * CONTACT_SIZE, scan_blk, n * CONTACT_SIZE);
		for (unsigned i = 0; i < n && ok && go; i++) {
			uint16_t index = (uint16_t)(first + i + 1u);
			cp_got_t one = nested ? codeplug_contact(index, &c) :
				       contact_decode(&scan_blk[i * CONTACT_SIZE], &c) ? cp_got(1) : cp_not_there();
			ok = !cp_is_unread(one);
			go = ok && fn(index, cp_good(one) ? &c : NULL, ctx);
		}
		in_scan = nested;
		storage_unlock();
	}
	return ok ? cp_got(1) : cp_unread();
}

cp_put_t codeplug_set_contact(uint16_t index, const contact_t *c)
{
	uint8_t r[CONTACT_SIZE];
	if (index < 1 || index > CODEPLUG_CONTACTS_MAX || c->type > CONTACT_ALL_CALL || c->name[0] == '\0' ||
	    (c->type != CONTACT_ALL_CALL && (c->id == 0 || c->id > 0xFFFFFFu)) || c->timeslot > 2) {
		return cp_put(CP_REFUSED);
	}
	put_name(r, c->name, CODEPLUG_NAME_LEN);
	put_bcd_id(&r[0x10], c->type == CONTACT_ALL_CALL ? 0xFFFFFFu : c->id);
	r[0x14] = c->type;
	r[0x15] = 0;
	r[0x16] = 0;
	r[0x17] = c->timeslot == 0 ? 0x01u : (uint8_t)((c->timeslot - 1u) << 1);
	return put_bytes(CONTACT_BASE + (index - 1u) * CONTACT_SIZE, r, sizeof(r));
}

cp_put_t codeplug_delete_contact(uint16_t index)
{
	uint8_t r[CONTACT_SIZE];
	if (index < 1 || index > CODEPLUG_CONTACTS_MAX) {
		return cp_put(CP_REFUSED);
	}
	memset(r, 0xFF, sizeof(r));
	return put_bytes(CONTACT_BASE + (index - 1u) * CONTACT_SIZE, r, sizeof(r));
}

cp_got_t codeplug_listen_list(uint16_t index, listen_list_t *out)
{
	uint8_t n;
	uint8_t r[LIST_SIZE];
	if (index < 1 || index > CODEPLUG_LISTS_MAX) {
		return cp_not_there();
	}
	storage_lock();
	cp_got_t g = get_bytes(LIST_COUNTS + (index - 1u), &n, 1);
	if (cp_good(g)) {
		g = n == 0 || n == 0xFF ? cp_not_there() : get_bytes(LIST_BASE + (index - 1u) * LIST_SIZE, r, sizeof(r));
	}
	storage_unlock();
	if (!cp_good(g)) {
		return g;
	}
	memset(out, 0, sizeof(*out));
	copy_name(out->name, r, CODEPLUG_NAME_LEN);
	unsigned members = n - 1u;
	if (members > CODEPLUG_LIST_LEN) {
		members = CODEPLUG_LIST_LEN;
	}
	for (unsigned i = 0; i < members; i++) {
		uint16_t c = le16(&r[ZONE_NAME_LEN + 2u * i]);
		if (c == 0 || c > CODEPLUG_CONTACTS_MAX) {
			break;
		}
		out->contacts[out->count++] = c;
	}
	return g;
}

cp_put_t codeplug_set_listen_list(uint16_t index, const listen_list_t *l)
{
	uint8_t r[LIST_SIZE];
	if (index < 1 || index > CODEPLUG_LISTS_MAX || l->count > CODEPLUG_LIST_LEN || l->name[0] == '\0') {
		return cp_put(CP_REFUSED);
	}
	memset(r, 0, sizeof(r));
	put_name(r, l->name, CODEPLUG_NAME_LEN);
	for (unsigned i = 0; i < l->count; i++) {
		if (l->contacts[i] == 0 || l->contacts[i] > CODEPLUG_CONTACTS_MAX) {
			return cp_put(CP_REFUSED);
		}
		put16(&r[ZONE_NAME_LEN + 2u * i], l->contacts[i]);
	}
	uint8_t n = (uint8_t)(l->count + 1u);
	storage_lock();
	// The record first, then the count that makes it visible
	cp_put_t p = materialize();
	if (cp_done(p)) {
		p = flash_write(LIST_BASE + (index - 1u) * LIST_SIZE, r, sizeof(r));
		p = cp_done(p) ? flash_write(LIST_COUNTS + (index - 1u), &n, 1) : p;
		serial++;
	}
	storage_unlock();
	return p;
}

cp_put_t codeplug_delete_listen_list(uint16_t index)
{
	uint8_t n = 0;
	if (index < 1 || index > CODEPLUG_LISTS_MAX) {
		return cp_put(CP_REFUSED);
	}
	return put_bytes(LIST_COUNTS + (index - 1u), &n, 1);
}

typedef struct {
	uint32_t id;
	bool group;
	contact_t *out;
	uint16_t index;
} find_t;

static bool find_one(uint16_t index, const contact_t *c, void *ctx)
{
	find_t *f = ctx;
	if (c == NULL || c->id != f->id || (c->type == CONTACT_PRIVATE) == f->group) {
		return true;
	}
	if (f->out != NULL) {
		*f->out = *c;
	}
	f->index = index;
	return false;
}

cp_got_t codeplug_contact_find_index(uint32_t id, bool group, contact_t *out)
{
	if (id == 0 || id > 0xFFFFFFu) {
		return cp_not_there();
	}
	// Locked like every other reader: the radio task and the UI task both search, and an edit may be writing
	find_t f = { .id = id, .group = group, .out = out };
	cp_got_t g = codeplug_contacts_each(find_one, &f);
	return f.index != 0 ? cp_got(f.index) : cp_is_unread(g) ? g : cp_not_there();
}

cp_got_t codeplug_contact_find(uint32_t id, bool group, contact_t *out)
{
	return codeplug_contact_find_index(id, group, out);
}

// A stored hang time in ms. A byte above 131 is more than the field holds: the longest time, not what is left of it
static uint16_t hang_ms(uint8_t v)
{
	uint32_t ms = v * GEN_HANG_UNIT_MS;
	return (uint16_t)(ms > UINT16_MAX ? UINT16_MAX : ms);
}

cp_got_t codeplug_dmr_settings(codeplug_dmr_settings_t *out)
{
	uint8_t g[0x1A];

	memset(out, 0, sizeof(*out));
	cp_got_t got = get_bytes(GEN_BASE, g, sizeof(g));
	if (!cp_good(got)) {
		return got;
	}
	unsigned n = 0;
	while (n < CODEPLUG_RADIO_NAME_LEN && g[n] >= 0x20 && g[n] < 0x7F) {
		out->radio_name[n] = (char)g[n];
		n++;
	}
	while (n > 0 && out->radio_name[n - 1] == ' ') {
		n--;
	}
	out->radio_name[n] = '\0';
	if (g[GEN_GROUP_HANG] != 0xFF) {
		out->group_hang_ms = hang_ms(g[GEN_GROUP_HANG]);
	}
	if (g[GEN_PRIV_HANG] != 0xFF) {
		out->private_hang_ms = hang_ms(g[GEN_PRIV_HANG]);
	}
	return got;
}
#endif
