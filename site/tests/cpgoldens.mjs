// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The codeplug regression check's golden codeplugs (docs/dev/cps-and-codeplug.md "Regression check"): synthetic, built
// by the Codeplug Editor's model, one per mode and one each for trunking and another editor's layout. Never a radio's
// codeplug. Their dumps (cpsSim --detail, the image's SHA-256) are tests/vectors/codeplug/<name>.txt;
// site/tests/cpcheck.test.mjs compares them.

import { CodeplugImage } from "../static/js/codeplug/image.js";
import { decodeArea, getValue, setValue, putArea } from "../static/js/codeplug/kv.js";
import { decode, encode, newChannel, newContact, numberAll } from "../static/js/codeplug/model.js";
import { MODE_KEY, encodeTag, decodeTag, newSystem, setKind } from "../static/js/codeplug/channelmodes.js";
import { nameCheck } from "../static/js/codeplug/modebytes.js";
import { KEYRING_ADDR } from "../static/js/codeplug/foreign.js";
import { crc32 } from "../static/js/flasher/bytes.js";

const blank = () => {
	const m = decode(CodeplugImage.blank());
	m.general.radioName = "Q0TST";
	m.general.dmrId = 3100001;
	return m;
};
const add = (m, ...chs) => {
	m.channels.push(...chs);
	return chs;
};
const zone = (m, name, chs) => m.zones.push({ name, channels: chs });

// Another editor's keyring header at EEPROM 0x7C00 (channel-modes.md 2.5): the magic, 4 slots of 96 octets, its CRC
export function putKeyring(bytes, { slots = 4, entry = 96, crc = null } = {}) {
	const h = new Uint8Array(16);
	h.set([0x44, 0x56, 0x41, 0x45, 0x53, 0x31, 0, 0, slots, entry]);
	const c = crc ?? crc32(h.subarray(0, 12));
	h.set([c & 0xFF, (c >>> 8) & 0xFF, (c >>> 16) & 0xFF, c >>> 24], 12);
	bytes.set(h, KEYRING_ADDR);
}

// Write raw tags into an encoded image: {channel number: {kind, flags, params}} for channel names in names (1-based)
function putTags(img, names, tags) {
	let e = decodeArea(img.bytes).entries;
	for (const [name, x] of Object.entries(tags)) {
		const n = names.indexOf(name) + 1;
		e = setValue(e, MODE_KEY.tag + n - 1, encodeTag({ kind: x.kind, system: 0xFF, check: nameCheck(name), flags: x.flags ?? 0x01, params: Uint8Array.from(x.params) }));
	}
	putArea(img.bytes, e);
}

// FM and DMR: tones, bandwidths, power levels, time-outs, DMR contacts of each type, lists, every flag
function fmDmr() {
	const m = blank();
	const tg = newContact({ name: "TG 3100", id: 3100 });
	const pc = newContact({ name: "Unit 3100002", id: 3100002, type: "private", timeslot: 2 });
	const all = newContact({ name: "All Call", type: "all" });
	m.contacts.push(tg, pc, all);
	m.rxLists.push({ name: "Locals", contacts: [tg, all] });
	const chs = add(m,
		newChannel({ name: "FM Simplex", rxHz: 146520000, txHz: 146520000, bw: 25 }),
		newChannel({ name: "FM CTCSS", rxHz: 145230000, txHz: 144630000, rxTone: "100.0", txTone: "100.0", bw: 25, power: 1, tot: 180 }),
		newChannel({ name: "FM DCS", rxHz: 442100000, txHz: 447100000, rxTone: "D023N", txTone: "D754I", power: 3, vox: true }),
		newChannel({ name: "FM Burst", rxHz: 145600000, txHz: 145000000, txTone: "88.5", toneBurst: true, zoneSkip: true }),
		newChannel({ name: "FM RX only", rxHz: 162550000, txHz: 162550000, rxOnly: true }),
		newChannel({ name: "DMR TG", mode: "dmr", rxHz: 444000000, txHz: 449000000, colorCode: 1, timeslot: 2, contact: tg, rxList: m.rxLists[0], power: 2 }),
		newChannel({ name: "DMR Private", mode: "dmr", rxHz: 441000000, txHz: 446000000, colorCode: 15, timeslot: 1, contact: pc, dmrId: 3100009, noBeep: true, noEco: true }),
		newChannel({ name: "DMR Simplex", mode: "dmr", rxHz: 441000000, txHz: 441000000, colorCode: 1, contact: all, dmo: true, aliasTs1: 3, aliasTs2: 1 }),
		newChannel({ name: "DMR Bad CRC", mode: "dmr", rxHz: 433450000, txHz: 433450000, colorCode: 7, acceptBadCrc: true, tot: 600 }),
	);
	zone(m, "Analog", chs.slice(0, 5));
	zone(m, "Digital", chs.slice(5));
	numberAll(m);
	return encode(m);
}

// DMR AES-256: a system with traffic keys, a channel with a key and one with none (00 00, still ours)
function aes() {
	const m = blank();
	const tg = newContact({ name: "TG 9", id: 9 });
	m.contacts.push(tg);
	const s = newSystem(m, 5, "Keys");
	s.trafficKeys = [{ id: 0, key: "11".repeat(32) }, { id: 7, key: "22".repeat(32) }];
	m.systems.push(s);
	const [keyed, none] = add(m,
		newChannel({ name: "AES Key 7", mode: "dmr", rxHz: 446100000, txHz: 446100000, contact: tg }),
		newChannel({ name: "AES No Key", mode: "dmr", rxHz: 446200000, txHz: 446200000, contact: tg }),
	);
	numberAll(m);
	setKind(m, keyed, 5);
	keyed.system = s;
	keyed.params = { id: 7 };
	setKind(m, none, 5);
	none.system = s;
	return encode(m);
}

// P25 conventional: default, set and any NACs, selective squelch, the unit ID record, a unit talk target, receive only,
// and a block another editor marked encrypted (octet 5 bit 0, p25-codeplug.md 2.4)
function p25() {
	const m = blank();
	const tg = newContact({ name: "TG 101", id: 101 });
	const unit = newContact({ name: "Unit 77", id: 77, type: "private" });
	m.contacts.push(tg, unit);
	const chs = add(m,
		newChannel({ name: "P25 Default", rxHz: 145090000, txHz: 145090000, contact: tg }),
		newChannel({ name: "P25 NAC", rxHz: 453100000, txHz: 458100000, contact: tg }),
		newChannel({ name: "P25 Any", rxHz: 453200000, txHz: 458200000, contact: unit }),
		newChannel({ name: "P25 RX", rxHz: 460500000, txHz: 465500000 }),
		newChannel({ name: "P25 Enc", rxHz: 460600000, txHz: 465600000, contact: tg }),
	);
	numberAll(m);
	for (const c of chs) setKind(m, c, 2);
	chs[1].params = { ...chs[1].params, rxNac: 0x34, txNac: 0x35, squelch: 1 };
	chs[2].params = { ...chs[2].params, rxNac: 0xF7E };
	chs[3].tagTx = false;
	m.modeSettings[2] = { unitId: 1234567 };
	const img = encode(m);
	// octet 5 bit 0 (encrypt) and bit 1 (DES), key ID 0x0102 in octets 6-7: written only by the other editor
	let e = decodeArea(img.bytes).entries;
	const key = MODE_KEY.tag + chs[4].number - 1, t = decodeTag(getValue(e, key));
	const params = new Uint8Array(8);
	params.set(t.params.subarray(0, 5));
	params.set([0x03, 0x02, 0x01], 5);
	e = setValue(e, key, encodeTag({ ...t, params }));
	putArea(img.bytes, e);
	return img;
}

// NXDN conventional: both rates, RANs, a TX RAN of its own, a channel's own unit ID, a unit target, a system with
// scrambler keys and a channel transmitting with one
function nxdn() {
	const m = blank();
	const grp = newContact({ name: "Group 7", id: 7 });
	const unit = newContact({ name: "Unit 42", id: 42, type: "private" });
	m.contacts.push(grp, unit);
	const s = newSystem(m, 4, "Ops");
	s.trafficKeys = [{ id: 0, seed: 32767 }, { id: 63, seed: 1 }];
	m.systems.push(s);
	const chs = add(m,
		newChannel({ name: "NXDN 4800", rxHz: 451250000, txHz: 456250000, contact: grp }),
		newChannel({ name: "NXDN 9600", rxHz: 451300000, txHz: 456300000, contact: grp }),
		newChannel({ name: "NXDN Unit", rxHz: 451350000, txHz: 451350000, contact: unit, dmrId: 4321 }),
		newChannel({ name: "NXDN Scr", rxHz: 451400000, txHz: 456400000, contact: grp }),
	);
	numberAll(m);
	for (const c of chs) setKind(m, c, 4);
	chs[1].params = { ...chs[1].params, rate9600: true, rxRan: 9, txRan: 9, squelch: 1 };
	chs[2].params = { ...chs[2].params, rxRan: 0, txRan: 2 };
	chs[3].system = s;
	chs[3].params = { ...chs[3].params, rxRan: 12, txRan: 12, txKeyId: 63 };
	m.modeSettings[4] = { unitId: 1234 };
	return encode(m);
}

// YSF: DN, VW and V/D mode 1, narrow, DG-IDs, the callsign record
function ysf() {
	const m = blank();
	const chs = add(m,
		newChannel({ name: "YSF DN", rxHz: 145587500, txHz: 145587500 }),
		newChannel({ name: "YSF VW", rxHz: 438500000, txHz: 431100000 }),
		newChannel({ name: "YSF VD1", rxHz: 438600000, txHz: 431200000 }),
	);
	numberAll(m);
	for (const c of chs) setKind(m, c, 103);
	chs[0].params = { txDgid: 0, rxDgid: 0, voice: "dn", narrow: false };
	chs[1].params = { txDgid: 12, rxDgid: 0, voice: "vw", narrow: true };
	chs[2].params = { txDgid: 40, rxDgid: 40, voice: "vd1", narrow: false };
	m.modeSettings[103] = { callsign: "Q0TST" };
	return encode(m);
}

// M17: CANs, hear every CAN, a destination and broadcast, the source callsign record
function m17() {
	const m = blank();
	const chs = add(m,
		newChannel({ name: "M17 Bcast", rxHz: 433475000, txHz: 433475000 }),
		newChannel({ name: "M17 Ref", rxHz: 439800000, txHz: 432200000 }),
		newChannel({ name: "M17 Any", rxHz: 145825000, txHz: 145825000 }),
	);
	numberAll(m);
	for (const c of chs) setKind(m, c, 7);
	chs[1].params = { can: 15, hearAny: false, dest: "M17-M17 C" };
	chs[2].params = { can: 3, hearAny: true, dest: "Q0ABC" };
	m.modeSettings[7] = { callsign: "Q0TST/P" };
	return encode(m);
}

// Trunking (DMR Tier III, P25 trunked): Crucible builds them off, so each reads as an unsupported kind
function trunk() {
	const m = blank();
	const tg = newContact({ name: "TG 100", id: 100 });
	m.contacts.push(tg);
	const plain = newChannel({ name: "Plain FM" });
	const t3 = newChannel({ name: "T3 Ops", contact: tg });
	const p25t = newChannel({ name: "P25 Trunk", contact: tg });
	add(m, plain, t3, p25t);
	const s1 = newSystem(m, 1, "Site net");
	s1.fields.net = 5;
	s1.entries.push({ cls: 0, group: 0xFF, control: true, flags: 0, chan: 12, rxHz: 451000000, txHz: 456000000, cc: null });
	const s3 = newSystem(m, 3, "County");
	s3.fields.wacn = 0xBEE00;
	s3.fields.sysid = 0x1A2;
	s3.entries.push({ cls: 0, group: 0, control: true, flags: 0, iden: 1, chanNo: 0x123, chan: 0, rxHz: 851012500, txHz: 0 });
	m.systems.push(s1, s3);
	numberAll(m);
	setKind(m, t3, 1);
	t3.system = s1;
	setKind(m, p25t, 3);
	p25t.system = s3;
	return encode(m);
}

// Another editor's layout (channel-modes.md 2.5): its AM (kind 5, no block), YSF (6), D-STAR (9) and NXDN AES (kind
// 4, byte 3 bit 0), its keyring, and beside them our AES channel with no key and our scrambled NXDN
function other() {
	const m = blank();
	const names = ["AM", "YSF6", "DSTAR", "NXDN AES", "Our NoKey", "Our Scr", "Plain"];
	for (const name of names) m.channels.push(newChannel({ name, mode: "dmr", rxOnly: true, rxHz: 145500000, txHz: 145500000 }));
	numberAll(m);
	const img = encode(m);
	putTags(img, names, {
		"AM": { kind: 5, params: [] },
		"YSF6": { kind: 6, params: [1, 2, 3] },
		"DSTAR": { kind: 9, params: [0xAA] },
		"NXDN AES": { kind: 4, params: [0x04, 1, 0, 0x01, 7] },
		"Our NoKey": { kind: 5, params: [0x00, 0x00] },
		"Our Scr": { kind: 4, params: [0x04, 1, 0, 0x01, 5], flags: 0x00 },
	});
	putKeyring(img.bytes);
	return img;
}

export const GOLDENS = { "fm-dmr": fmDmr, aes, p25, nxdn, ysf, m17, trunk, other };
