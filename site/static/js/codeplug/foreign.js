// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Another editor's tag layout (docs/spec/channel-modes.md 2.5). The Open25 web editor writes channel tags in the
// settings area with kind ids of its own: 5 AM receive with no block (ours: DMR AES, whose block starts with its
// algorithm 0x25, or 00 00 with no key), 6 YSF, 8 NXDN scrambler, 9 D-STAR, and on kind 4 its AES in byte 3 bit 0
// (ours: the cipher, 1 the scrambler). It also keeps an AES keyring at EEPROM 0x7C00, which our layout leaves unused. A channel of that
// editor's reads as a mode this editor doesn't know: kept byte for byte, never decoded as AES or a scrambler. The
// firmware reads such a channel the same way (core/codeplug/codeplug_tag.c).

import { EE } from "./image.js";
import { kindRow } from "./modes.js";
import { crc32 } from "../flasher/bytes.js";

export const KEYRING_ADDR = EE + 0x7C00;
const KEYRING_MAGIC = [0x44, 0x56, 0x41, 0x45, 0x53, 0x31, 0, 0];	// "DVAES1" and two NULs
const KEYRING_SLOTS = 4, KEYRING_ENTRY = 96;
const AES_KIND = 5, AES_ALG = 0x25, NXDN_KIND = 4;

// The keyring's 16 byte header: the magic, slot count 4, entry size 96, CRC-32 (little endian) of bytes 0-11 at 12
export function keyringFound(bytes) {
	const h = bytes?.subarray(KEYRING_ADDR, KEYRING_ADDR + 16);
	if (!h || h.length < 16 || !KEYRING_MAGIC.every((x, i) => h[i] === x)) return false;
	const crc = (h[12] | (h[13] << 8) | (h[14] << 16) | (h[15] << 24)) >>> 0;
	return h[8] === KEYRING_SLOTS && h[9] === KEYRING_ENTRY && crc === crc32(h.subarray(0, 12));
}

// An id that editor claims and our registry doesn't know: once one gets a row here it is ours, no longer a sign
const otherId = (kind) => (kind === 6 || kind === 8 || kind === 9) && !kindRow(kind);

// Whether a tag ({kind, params}) is that editor's on its own: a kind 5 without our algorithm, or one of its ids
export function otherTag(t) {
	if (!t) return false;
	// Our editors write "no key" as 00 00: that stays ours
	if (t.kind === AES_KIND) return t.params.length < 2 || (t.params[0] !== AES_ALG && t.params[0] !== 0);
	return otherId(t.kind);
}

// Whether a tag is that editor's in a codeplug of its layout (layout: its signs found): also a kind 4 with byte 3
// bit 0 set, its AES
export function otherChannel(t, layout) {
	if (otherTag(t)) return true;
	return !!layout && !!t && t.kind === NXDN_KIND && t.params.length >= 4 && (t.params[3] & 1) !== 0;
}

// The signs of that editor's layout in an image: {layout, tags (how many tags are its own), keyring}. tags: every tag
// the settings area holds, live or not, as {kind, params}
export function detectLayout(bytes, tags) {
	const n = tags.filter(otherTag).length;
	const keyring = keyringFound(bytes);
	return { layout: n > 0 || keyring, tags: n, keyring };
}
