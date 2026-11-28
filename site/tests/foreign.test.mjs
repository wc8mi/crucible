// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Another editor's tag layout (docs/spec/channel-modes.md 2.5, codeplug/foreign.js): its signs, the channels that read
// as unsupported because of it, and their tags kept byte for byte on save.
import { test } from "node:test";
import assert from "node:assert/strict";

import { CodeplugImage } from "../static/js/codeplug/image.js";
import { decodeArea, getValue, setValue, putArea } from "../static/js/codeplug/kv.js";
import { decode, encode, newChannel, validate, numberAll } from "../static/js/codeplug/model.js";
import { MODE_KEY, encodeTag, newSystem, setKind } from "../static/js/codeplug/channelmodes.js";
import { nameCheck } from "../static/js/codeplug/modebytes.js";
import { keyringFound, otherTag, otherChannel, detectLayout, KEYRING_ADDR } from "../static/js/codeplug/foreign.js";
import { crc32 } from "../static/js/flasher/bytes.js";
import { channelForm } from "../static/js/editor/views.js";
import { exportTable, importTable, parse } from "../static/js/codeplug/csv.js";

const area = (img) => decodeArea(img.bytes).entries;
const t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);

function keyring(bytes, { slots = 4, entry = 96, crc = null } = {}) {
	const h = new Uint8Array(16);
	h.set([0x44, 0x56, 0x41, 0x45, 0x53, 0x31, 0, 0, slots, entry]);
	const c = crc ?? crc32(h.subarray(0, 12));
	h.set([c & 0xFF, (c >>> 8) & 0xFF, (c >>> 16) & 0xFF, c >>> 24], 12);
	bytes.set(h, KEYRING_ADDR);
}

test("keyring header: magic, slot count 4, entry size 96 and its CRC-32", () => {
	const img = CodeplugImage.blank();
	assert.equal(keyringFound(img.bytes), false, "an erased 0x7C00");
	keyring(img.bytes);
	assert.equal(keyringFound(img.bytes), true);
	keyring(img.bytes, { slots: 5 });
	assert.equal(keyringFound(img.bytes), false, "another slot count");
	keyring(img.bytes, { entry: 64 });
	assert.equal(keyringFound(img.bytes), false, "another entry size");
	keyring(img.bytes, { crc: 0x12345678 });
	assert.equal(keyringFound(img.bytes), false, "a bad CRC");
});

test("tag signs: kind 5 short or without 0x25 or 00, kinds 6, 8 and 9; our tags are none", () => {
	const tag = (kind, ...p) => ({ kind, params: Uint8Array.from(p) });
	assert.equal(otherTag(tag(5)), true, "AM: no block");
	assert.equal(otherTag(tag(5, 0x25)), true, "a block of one octet");
	assert.equal(otherTag(tag(5, 0x11, 0x01)), true, "another algorithm");
	assert.equal(otherTag(tag(5, 0x00, 0x00)), false, "our AES with no key");
	assert.equal(otherTag(tag(5, 0x25, 0x01)), false, "our AES");
	for (const k of [6, 8, 9]) assert.equal(otherTag(tag(k, 1, 2)), true, `kind ${k}`);
	for (const k of [1, 2, 3, 4, 7, 103, 0x80]) assert.equal(otherTag(tag(k, 0, 0, 0, 1)), false, `kind ${k}`);
	// an NXDN AES channel only with the layout's signs: byte 3 = 1 is our scrambler too
	assert.equal(otherChannel(tag(4, 0, 1, 0, 1, 2), false), false);
	assert.equal(otherChannel(tag(4, 0, 1, 0, 1, 2), true), true);
	assert.equal(otherChannel(tag(4, 0, 1, 0), true), false, "the three-octet form is clear");
	assert.equal(otherChannel(tag(4, 0, 1, 0, 2, 2), true), false, "bit 0 clear");
	const blank = CodeplugImage.blank().bytes;
	assert.deepEqual(detectLayout(blank, [tag(5, 0x25, 1), tag(4, 0, 1, 0, 1, 2)]), { layout: false, tags: 0, keyring: false });
	assert.deepEqual(detectLayout(blank, [tag(6), tag(9), tag(5, 0x25, 1)]), { layout: true, tags: 2, keyring: false });
});

// An image of our editor's with channels A-F, then that editor's tags written over the settings area. Channels are the
// safe stand-in (DMR, receive only), as a tagged channel's record is
function otherImage({ withKeyring = false, signs = true } = {}) {
	const m = decode(CodeplugImage.blank());
	const names = ["AM", "YSF", "NXDN AES", "Scrambled", "OurAES", "Plain", "DSTAR", "NXDN Scr"];
	for (const name of names) m.channels.push(newChannel({ name, mode: "dmr", rxOnly: true, rxHz: 145500000, txHz: 145500000 }));
	numberAll(m);
	const img = encode(m);
	const tags = {
		"AM": { kind: 5, params: [] },
		"YSF": { kind: 6, params: [1, 2, 3] },
		"NXDN AES": { kind: 4, params: [0x04, 1, 0, 0x01, 7] },
		"Scrambled": { kind: 4, params: [0x04, 1, 0, 0x00] },
		"OurAES": { kind: 5, params: [0x25, 3] },
		"DSTAR": { kind: 9, params: [0xAA] },
		"NXDN Scr": { kind: 4, params: [0x04, 1, 0, 0x01, 9] },
	};
	if (!signs) {
		for (const k of ["AM", "YSF", "DSTAR"]) delete tags[k];
	}
	let e = area(img);
	const raw = {};
	for (const [name, x] of Object.entries(tags)) {
		const n = names.indexOf(name) + 1;
		raw[name] = encodeTag({ kind: x.kind, system: 0xFF, check: nameCheck(name), flags: 0x01 | 0x20, params: Uint8Array.from(x.params) });
		e = setValue(e, MODE_KEY.tag + n - 1, raw[name]);
	}
	putArea(img.bytes, e);
	if (withKeyring) keyring(img.bytes);
	return { img, raw, names };
}

test("a codeplug of that editor's: its channels unsupported, one count for the warning, ours as ours", () => {
	const { img } = otherImage();
	const m = decode(img);
	const by = (n) => m.channels.find((c) => c.name === n);
	// AM (5 no 0x25), YSF (6), D-STAR (9), and with the signs found both NXDN channels with byte 3 bit 0
	assert.deepEqual(m.otherLayout, { channels: 5 });
	for (const n of ["AM", "YSF", "DSTAR", "NXDN AES", "NXDN Scr"]) {
		assert.equal(by(n).opaque, true, n);
		assert.equal(by(n).params, null, `${n}: never decoded`);
	}
	assert.equal(by("OurAES").opaque, undefined);
	assert.deepEqual(by("OurAES").params, { id: 3 }, "a block with 0x25 is our AES");
	assert.equal(by("Scrambled").opaque, undefined, "byte 3 bit 0 clear: our NXDN");
	assert.equal(by("Scrambled").params.rxRan, 1);
	assert.equal(by("Plain").kind, 0);
	// each shows as a mode this editor doesn't know, and no mode's own warning (AES key, amateur encryption)
	const p = validate(m);
	for (const n of ["AM", "YSF", "DSTAR", "NXDN AES", "NXDN Scr"]) {
		const mine = p.filter((x) => x.item === by(n));
		assert.deepEqual(mine.map((x) => x.code), ["mode_kind_unknown"], n);
	}
});

test("the keyring alone is a sign: an NXDN tag with byte 3 bit 0 then reads as that editor's AES", () => {
	const plain = decode(otherImage({ signs: false }).img);
	assert.equal(plain.otherLayout, null, "no sign: byte 3 = 1 is our scrambler");
	assert.deepEqual(plain.channels.find((c) => c.name === "NXDN AES").params.txKeyId, 7);
	const ring = decode(otherImage({ signs: false, withKeyring: true }).img);
	assert.deepEqual(ring.otherLayout, { channels: 2 });
	assert.equal(ring.channels.find((c) => c.name === "NXDN AES").opaque, true);
	assert.equal(ring.channels.find((c) => c.name === "Scrambled").opaque, undefined);
});

test("their tags are kept byte for byte on save, through edits of the channel record and a rename", () => {
	const { img, raw, names } = otherImage({ withKeyring: true });
	const m = decode(img);
	const by = (n) => m.channels.find((c) => c.name === n);
	by("YSF").power = 2;
	by("NXDN AES").rxHz = 145600000;
	const out = encode(m);
	for (const n of ["AM", "YSF", "DSTAR", "NXDN AES", "NXDN Scr"]) {
		assert.deepEqual(getValue(area(out), MODE_KEY.tag + names.indexOf(n)), raw[n], n);
	}
	assert.ok(keyringFound(out.bytes), "the keyring is kept");
	// a rename moves the check only: kind, flags and block stay
	by("DSTAR").name = "DSTAR 2";
	const t2 = getValue(area(encode(m)), MODE_KEY.tag + names.indexOf("DSTAR"));
	assert.deepEqual([t2[0], ...t2.subarray(4)], [raw.DSTAR[0], ...raw.DSTAR.subarray(4)]);
	assert.equal(t2[2] | (t2[3] << 8), nameCheck("DSTAR 2"));
	// read again, they are still that editor's
	assert.deepEqual(decode(out).otherLayout, { channels: 5 });
});

test("the channel form: such a channel shows as unknown, no mode's fields; picking a mode makes it ours", () => {
	const m = decode(otherImage().img);
	const c = m.channels.find((x) => x.name === "AM");
	const form = channelForm(m, t, { features: null });
	const mode = form.find((x) => x.key === "mode");
	assert.equal(mode.get(c), "x5");
	assert.deepEqual(mode.options(c).at(-1), ["x5", "?"]);
	assert.ok(mode.options(c).some(([v]) => v === "k5"), "our AES is still offered");
	assert.equal(form.find((x) => x.key === "k5.id").show(c), false, "no AES key field");
	assert.equal(form.find((x) => x.key === "k5.system").show(c), false);
	const w = { ...c };
	mode.set(w, "x5");
	assert.equal(w.opaque, true, "picking it again changes nothing");
	mode.set(w, "k5");
	assert.equal(w.kind, 5);
	assert.equal(w.opaque, undefined);
	assert.deepEqual(w.params, { id: null });
});

test("CSV: such a channel's mode reads back unchanged and takes no mode's values", () => {
	const m = decode(otherImage().img);
	const text = exportTable(m, "channels");
	const rows = parse(text);
	const col = (h) => rows[0].indexOf(h);
	const am = rows.find((r) => r[col("Name")] === "AM");
	assert.equal(am[col("Mode")], "? 5");
	assert.equal(am[col("NXDN RX RAN")], "");
	const r = importTable(m, text);
	assert.deepEqual(r.problems, []);
	const c = m.channels.find((x) => x.name === "AM");
	assert.equal(c.kind, 5);
	assert.equal(c.opaque, true);
	const bad = importTable(m, "Name,NXDN RX RAN\nNXDN AES,3\n", "channels");
	assert.deepEqual(bad.problems.map((p) => p.code), ["not_mode"]);
});

test("our AES channel with no key (00 00) stays ours, never that editor's AM", () => {
	const m = decode(CodeplugImage.blank());
	const c = newChannel({ name: "Secure", rxHz: 446000000, txHz: 446000000 });
	m.channels.push(c);
	m.systems.push(newSystem(m, 5, "Keys"));
	numberAll(m);
	setKind(m, c, 5);
	c.system = m.systems[0];
	const d = decode(encode(m));
	assert.equal(d.otherLayout, null);
	const back = d.channels.find((x) => x.name === "Secure");
	assert.equal(back.kind, 5);
	assert.equal(back.opaque, undefined);
	assert.deepEqual(back.params, { id: null }, "no key picked stays no key");
});
