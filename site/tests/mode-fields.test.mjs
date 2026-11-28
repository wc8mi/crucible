// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Codeplug fields the firmware stores, in the Codeplug Editor and its CSV files: M17 (CAN, hear every CAN, destination,
// the source callsign record), NXDN (RX and TX RAN, the scrambler key), DMR Accept Invalid CRC, and an encrypted P25
// channel another editor wrote (bytes past our block kept, a warning).
import { test } from "node:test";
import assert from "node:assert/strict";

import { CodeplugImage } from "../static/js/codeplug/image.js";
import { decodeArea, getValue, setValue, putArea } from "../static/js/codeplug/kv.js";
import { decode, encode, empty, newChannel, validate, numberAll } from "../static/js/codeplug/model.js";
import { MODE_KEY, decodeTag, setKind, newSystem } from "../static/js/codeplug/channelmodes.js";
import { exportTable, importTable, parse } from "../static/js/codeplug/csv.js";
import * as m17 from "../static/js/codeplug/mode_m17.js";
import { decodeConv as p25Decode } from "../static/js/codeplug/mode_p25.js";
import { channelForm } from "../static/js/editor/views.js";
import { parseSpec } from "../static/js/editor/modefields.js";

const area = (img) => decodeArea(img.bytes).entries;
const t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);
const bytes = (s) => Uint8Array.from(s.match(/../g) ?? [], (x) => parseInt(x, 16));
const ascii = (s) => Uint8Array.from(s, (ch) => ch.charCodeAt(0));
const row = (text, name) => {
	const rows = parse(text);
	const r = rows.find((x) => x[rows[0].indexOf("Name")] === name);
	return Object.fromEntries(rows[0].map((h, i) => [h, r[i]]));
};

function chan(m, name, kind, params = null, hz = 438500000) {
	const c = newChannel({ name, rxHz: hz, txHz: hz });
	m.channels.push(c);
	if (kind) setKind(m, c, kind);
	if (params) c.params = { ...c.params, ...params };
	return c;
}

// --- M17 ---

test("M17 block: CAN, hear every CAN, destination; read as the radio reads it", () => {
	assert.deepEqual(m17.decodeChan(null), { can: 0, hearAny: false, dest: "" });
	assert.deepEqual(m17.decodeChan(Uint8Array.of(0x1C, ...ascii("W1AW-1   "))), { can: 12, hearAny: true, dest: "W1AW-1" });
	assert.deepEqual(m17.decodeChan(Uint8Array.of(0xE3, ...ascii("all      "))), { can: 3, hearAny: false, dest: "" }, "ALL, lower case: broadcast");
	assert.deepEqual(m17.decodeChan(Uint8Array.of(0, ...ascii("M17-M17 C"))).dest, "M17-M17 C", "space inside");
	assert.deepEqual(m17.decodeChan(Uint8Array.of(0, ...ascii("W1AW"), 0, 0x41)).dest, "W1AW", "up to the first NUL");
	assert.equal(m17.decodeChan(Uint8Array.of(0, ...ascii("W1AW#"))).dest, "", "a character outside the alphabet: broadcast");
	// the reserved bits and the bytes past the block stay
	const prev = Uint8Array.of(0xE0, ...ascii("OLD      "), 0xAB);
	const v = m17.encodeChan({ can: 5, hearAny: true, dest: "ref.c" }, prev);
	assert.deepEqual([...v], [0xF5, ...ascii("REF.C    "), 0xAB]);
});

test("M17 source callsign record: up to 9 of A-Z 0-9 - /, blank is no record", () => {
	assert.deepEqual(m17.decodeRadio(null), { callsign: "" });
	assert.deepEqual(m17.decodeRadio(ascii("w1aw/p")), { callsign: "W1AW/P" });
	assert.deepEqual(m17.decodeRadio(Uint8Array.of(...ascii("N0CALL"), 0, 0, 0)), { callsign: "N0CALL" });
	assert.deepEqual(m17.decodeRadio(ascii("W1 AW")), { callsign: "" }, "no space in a callsign");
	assert.deepEqual(m17.decodeRadio(ascii("W1.AW")), { callsign: "" });
	assert.equal(m17.encodeRadio({ callsign: "" }), null);
	assert.deepEqual([...m17.encodeRadio({ callsign: "kf8s" })], [...ascii("KF8S"), 0, 0, 0, 0, 0]);
	const problems = [];
	const pr = { err: (f, code) => problems.push([f, code]), warn: () => {} };
	m17.m17Kind.settings.validate({ callsign: "W1AW.X" }, pr);
	m17.m17Kind.settings.validate({ callsign: "TOOLONGCALL" }, pr);
	m17.m17Kind.settings.validate({ callsign: "W1AW-12" }, pr);
	assert.deepEqual(problems, [["callsign", "m17_callsign"], ["callsign", "m17_callsign"]]);
});

test("M17: a channel and the callsign record round-trip through the image", () => {
	const m = decode(CodeplugImage.blank());
	chan(m, "M17 Ref", 7, { can: 9, hearAny: true, dest: "M17-USA A" });
	chan(m, "M17 Any", 7);
	numberAll(m);
	m.modeSettings[7] = { callsign: "KF8S" };
	const img = encode(m);
	assert.deepEqual([...getValue(area(img), MODE_KEY.setting + 7)], [...ascii("KF8S"), 0, 0, 0, 0, 0]);
	const d = decode(img);
	assert.deepEqual(d.channels.map((c) => [c.name, c.kind, c.params]), [
		["M17 Ref", 7, { can: 9, hearAny: true, dest: "M17-USA A" }],
		["M17 Any", 7, { can: 0, hearAny: false, dest: "" }],
	]);
	assert.deepEqual(d.modeSettings[7], { callsign: "KF8S" });
	// unchanged, the same bytes
	assert.deepEqual(encode(d).bytes, img.bytes);
	// cleared, the record goes
	d.modeSettings[7] = { callsign: "" };
	assert.equal(getValue(area(encode(d)), MODE_KEY.setting + 7), null);
});

test("M17 channel form: CAN, hear every CAN and the destination, upper case on entry, the alphabet checked", () => {
	const m = empty();
	const c = chan(m, "M17", 7);
	numberAll(m);
	const form = channelForm(m, t, { features: "FM,DMR,M17" });
	const f = (k) => form.find((x) => x.key === `k7.${k}`);
	for (const k of ["can", "hearAny", "dest"]) assert.ok(f(k)?.show(c), k);
	const w = { ...c };
	assert.equal(f("can").parse(w, "k7.can", "15"), undefined);
	assert.ok(f("can").parse(w, "k7.can", "16"), "16 is out of range");
	f("hearAny").set(w, true);
	assert.equal(f("dest").parse(w, "k7.dest", "m17-m17 c"), undefined);
	assert.deepEqual(w.params, { can: 15, hearAny: true, dest: "M17-M17 C" });
	assert.equal(f("dest").parse(w, "k7.dest", "W1AW#"), 'editor.m17.dest_bad {"max":9}');
	assert.equal(f("dest").parse(w, "k7.dest", "ABCDEFGHIJ"), 'editor.m17.dest_bad {"max":9}', "ten characters");
	assert.equal(w.params.dest, "M17-M17 C", "a bad entry keeps the value");
	// another kind's channel: the fields neither show nor set
	const other = chan(m, "P25", 2);
	assert.equal(f("dest").show(other), false);
	// the callsign field as the Radio tab parses it
	const call = m17.m17Kind.settings.fields[0];
	assert.deepEqual(parseSpec(call, "kf8s/m", t), { value: "KF8S/M" });
	assert.deepEqual(parseSpec(call, "KF8S M", t), { error: 'editor.m17.callsign_bad {"max":9}' });
	// the module's own check, for what a file brings
	const m2 = empty();
	const bad = chan(m2, "Bad", 7, { dest: "W1AW#" });
	numberAll(m2);
	assert.ok(validate(m2).some((p) => p.item === bad && p.code === "m17_dest"));
});

test("M17 CSV columns: CAN, destination and hear every CAN read back unchanged, into a blank codeplug too", () => {
	const m = empty();
	chan(m, "M17 Ref", 7, { can: 9, hearAny: true, dest: "M17-USA A" });
	chan(m, "M17 Any", 7);
	chan(m, "FM", 0);
	numberAll(m);
	const text = exportTable(m, "channels");
	const r = row(text, "M17 Ref");
	assert.deepEqual([r.Mode, r["M17 CAN"], r["M17 Destination"], r["M17 Hear Any"]], ["M17", "9", "M17-USA A", "Yes"]);
	assert.deepEqual([row(text, "M17 Any")["M17 Destination"], row(text, "FM")["M17 CAN"]], ["", ""]);
	const view = (x) => x.channels.map((c) => [c.name, c.kind || 0, c.params]);
	const before = view(m);
	assert.deepEqual(importTable(m, text).problems, []);
	assert.deepEqual(view(m), before);
	const blank = empty();
	assert.deepEqual(importTable(blank, text).problems, []);
	assert.deepEqual(view(blank), before);
	assert.deepEqual(view(decode(encode(blank))).filter(([, k]) => k === 7), before.filter(([, k]) => k === 7));
});

test("M17 CSV values: lower case and ALL, a blank destination is broadcast; bad values are problems", () => {
	const m = empty();
	const r = importTable(m, "Name,Mode,RX Frequency,M17 CAN,Destination,Hear Any CAN\n" +
		"A,M17,438.5,3,ref.c,yes\nB,M17,438.5,,all,\nC,FM,146.52,4,,\nD,M17,438.5,16,W1AW#,maybe\nE,M17,438.5,,ABCDEFGHIJ,\n");
	assert.deepEqual(r.problems.map((p) => [p.row, p.column, p.code]), [
		[4, "M17 CAN", "not_mode"],
		[5, "M17 CAN", "range"],
		[5, "M17 Destination", "bad_m17_dest"],
		[5, "M17 Hear Any", "bad_bool"],
		[6, "M17 Destination", "too_long"],
	]);
	assert.deepEqual(r.problems[0].params, { mode: "M17" });
	const p = (n) => m.channels.find((c) => c.name === n).params;
	assert.deepEqual(p("A"), { can: 3, hearAny: true, dest: "REF.C" });
	assert.deepEqual(p("B"), { can: 0, hearAny: false, dest: "" });
	// a blank destination over a set one is broadcast
	const k = empty();
	chan(k, "R", 7, { dest: "W1AW" });
	numberAll(k);
	importTable(k, "Number,Name,RX Frequency,M17 Destination\n1,R,438.5,\n");
	assert.equal(k.channels[0].params.dest, "");
});

// --- NXDN ---

function nxdnModel() {
	const m = empty();
	const sys = newSystem(m, 4, "Scr");
	sys.trafficKeys = [{ id: 7, seed: 1234 }];
	m.systems.push(sys);
	chan(m, "Ops", 4, { rxRan: 9, txRan: 5 }, 451250000);
	const s = chan(m, "Secure", 4, { rxRan: 0, txRan: 1, txKeyId: 7 }, 451250000);
	s.system = sys;
	chan(m, "Same", 4, { rxRan: 12, txRan: 12 }, 451250000);
	numberAll(m);
	return m;
}

test("NXDN CSV columns: RX and TX RAN, the scrambler key and TX read back unchanged", () => {
	const m = nxdnModel();
	const text = exportTable(m, "channels");
	const cols = (n) => ["NXDN RX RAN", "NXDN TX RAN", "NXDN Scrambler Key ID", "NXDN Scrambler TX"].map((h) => row(text, n)[h]);
	assert.deepEqual(cols("Ops"), ["9", "5", "", "No"]);
	assert.deepEqual(cols("Secure"), ["0", "1", "7", "Yes"]);
	const view = (x) => x.channels.map((c) => [c.name, c.params]);
	const before = view(m);
	assert.deepEqual(importTable(m, text).problems, []);
	assert.deepEqual(view(m), before);
	// and through the image: byte 3 the scrambler, byte 4 the key ID
	const img = encode(m);
	const sec = decodeTag(getValue(area(img), MODE_KEY.tag + 1));
	assert.deepEqual([...sec.params], [0x04, 0, 0, 1, 7]);
	assert.deepEqual(view(decode(img)), before);
});

test("NXDN CSV: a blank TX RAN is the RX RAN's default, a changed RX RAN takes a default TX RAN along", () => {
	const m = empty();
	const r = importTable(m, "Name,Mode,RX Frequency,RX RAN,TX RAN\nA,NXDN,451.25,9,\nB,NXDN,451.25,0,\nC,NXDN,451.25,9,4\n");
	assert.deepEqual(r.problems, []);
	assert.deepEqual(m.channels.map((c) => [c.params.rxRan, c.params.txRan]), [[9, 9], [0, 1], [9, 4]]);
	// TX RAN before RX RAN in the file: the blank still follows the row's RX RAN
	const k = empty();
	importTable(k, "Name,Mode,RX Frequency,TX RAN,RX RAN\nA,NXDN,451.25,,22\n");
	assert.deepEqual([k.channels[0].params.rxRan, k.channels[0].params.txRan], [22, 22]);
	// a file without a TX RAN column: a TX RAN that was the default follows; a set one stays
	const n = nxdnModel();
	importTable(n, "Number,Name,RX Frequency,NXDN RX RAN\n1,Ops,451.25,20\n2,Secure,451.25,20\n3,Same,451.25,30\n", "channels");
	assert.deepEqual(n.channels.map((c) => [c.name, c.params.rxRan, c.params.txRan]), [["Ops", 20, 5], ["Secure", 20, 20], ["Same", 30, 30]],
		"Secure's TX RAN 1 was RX RAN 0's default");
});

test("NXDN CSV: Scrambler TX No sends in the clear, Yes needs a key ID; values out of range are problems", () => {
	const m = nxdnModel();
	const r = importTable(m, "Number,Name,RX Frequency,NXDN Scrambler TX,NXDN Scrambler Key ID,NXDN RX RAN\n" +
		"1,Ops,451.25,Yes,,64\n2,Secure,451.25,No,7,\n3,Same,451.25,yes,3,\n", "channels");
	assert.deepEqual(r.problems.map((p) => [p.row, p.column, p.code]), [[2, "NXDN RX RAN", "range"], [2, "NXDN Scrambler TX", "nxdn_no_key"]]);
	const p = (n) => m.channels.find((c) => c.name === n).params;
	assert.equal(p("Ops").txKeyId, undefined);
	assert.equal(p("Secure").txKeyId, undefined, "No wins over a key ID in the same row");
	assert.equal(p("Same").txKeyId, 3);
	// the key must be one of the channel's system: the editor says so
	assert.ok(validate(m).some((x) => x.code === "nxdn_missing_tx_key" && x.item === m.channels[2]));
	const bad = importTable(empty(), "Name,Mode,RX Frequency,NXDN Scrambler Key ID\nA,FM,146.52,3\n");
	assert.deepEqual(bad.problems.map((x) => [x.code, x.params]), [["not_mode", { mode: "NXDN" }]]);
});

test("NXDN channel form: RX RAN, TX RAN and the transmit key are editable", () => {
	const m = nxdnModel();
	const form = channelForm(m, t, { features: "FM,DMR,NXDN" });
	const c = m.channels[1];
	for (const k of ["k4.rxRan", "k4.txRan", "k4.txKeyId", "k4.system"]) assert.ok(form.find((x) => x.key === k)?.show(c), k);
	const w = { ...c };
	form.find((x) => x.key === "k4.txKeyId").set(w, null);
	assert.equal("txKeyId" in w.params, false, "Clear drops the key");
	const tx = form.find((x) => x.key === "k4.txRan");
	w.params = { ...w.params, rxRan: 9 };
	tx.parse(w, "k4.txRan", "");
	assert.equal(w.params.txRan, 9, "blank TX RAN: the RX RAN");
});

// --- DMR Accept Invalid CRC ---

test("DMR Accept Invalid CRC: a CSV column and a channel form field, through the image", () => {
	const m = empty();
	const a = newChannel({ name: "Bad CRC", mode: "dmr", rxHz: 438500000, txHz: 438500000, acceptBadCrc: true });
	const b = newChannel({ name: "Good CRC", mode: "dmr", rxHz: 438500000, txHz: 438500000 });
	m.channels.push(a, b);
	numberAll(m);
	const text = exportTable(m, "channels");
	assert.deepEqual([row(text, "Bad CRC")["Accept Invalid CRC"], row(text, "Good CRC")["Accept Invalid CRC"]], ["Yes", "No"]);
	const blank = empty();
	assert.deepEqual(importTable(blank, text).problems, []);
	assert.deepEqual(blank.channels.map((c) => c.acceptBadCrc), [true, false]);
	assert.deepEqual(decode(encode(blank)).channels.map((c) => c.acceptBadCrc), [true, false]);
	const f = channelForm(m, t).find((x) => x.key === "acceptBadCrc");
	assert.ok(f.show(a));
	assert.equal(f.show(newChannel({ mode: "fm" })), false, "a DMR field");
});

// --- P25: another editor's encryption bits ---

test("P25: byte 5 bit 0 (encryption required) warns, never set by the editor, and bytes 5 on are kept", () => {
	assert.equal(p25Decode(bytes("0093820000")).encrypted, undefined);
	assert.equal(p25Decode(bytes("009382000001AB12")).encrypted, true);
	assert.equal(p25Decode(bytes("009382000002AB12")).encrypted, undefined, "DES alone is no flag of ours");
	const m = decode(CodeplugImage.blank());
	const c = chan(m, "Enc", 2);
	chan(m, "Clear", 2);
	numberAll(m);
	const img = encode(m);
	const key = MODE_KEY.tag + c.number - 1;
	const tag = getValue(area(img), key);
	const enc = Uint8Array.from([...tag, 0x03, 0x34, 0x12]);
	putArea(img.bytes, setValue(area(img), key, enc));
	const d = decode(img);
	const e = d.channels.find((x) => x.name === "Enc");
	assert.equal(e.params.encrypted, true);
	const p = validate(d);
	const w = p.filter((x) => x.code === "p25_encrypted");
	assert.deepEqual(w.map((x) => [x.level, x.item.name, x.field]), [["warning", "Enc", "mode"]]);
	// edited, the block's bytes past ours stay as found
	e.params = { ...e.params, rxNac: 0x34 };
	const out = getValue(area(encode(d)), key);
	assert.deepEqual([...out.subarray(-3)], [0x03, 0x34, 0x12]);
	assert.equal(p25Decode(decodeTag(out).params).rxNac, 0x34);
	// the form has no field for it
	assert.equal(channelForm(d, t).some((x) => String(x.key).includes("encrypted")), false);
});
