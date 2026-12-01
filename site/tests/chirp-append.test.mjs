// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// CHIRP CSV import modes (static/js/codeplug/chirp.js): append (the default) keeps the codeplug and adds the file's
// channels in zones named after the file, replace puts them in its place; rows left out are listed by row number;
// the 1024 channel and 68 zone limits. And the export against CHIRP's generic CSV rules (chirp/drivers/generic_csv.py
// and chirp/chirp_common.py, read 2026-11-29), with a fixture file (data/chirp/crucible-export.csv). The samples are
// made up.

import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

import { empty, newChannel } from "../static/js/codeplug/model.js";
import { importChirp, exportChirp, ChirpError, DEFAULT_IMPORT, IMPORT_MODES, rowList } from "../static/js/codeplug/chirp.js";
import { History } from "../static/js/editor/undo.js";

const HEAD = "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment";
const row = (i, name, mhz, mode = "FM") => `${i},${name},${mhz},,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,${mode},5.00,,5.0W,`;
const csv = (rows) => `${HEAD}\r\n${rows.join("\r\n")}\r\n`;
const many = (n, base = 0) => csv(Array.from({ length: n }, (_, i) => row(i, `C${base + i}`, (146 + (base + i) / 1000).toFixed(6))));

// A codeplug with channels 1-3, a zone, a contact and a VFO pointing at the contact
function existing() {
	const m = empty();
	m.contacts.push({ number: 1, name: "TG 9", id: 9, type: "group", timeslot: 0 });
	for (let n = 1; n <= 3; n++) m.channels.push(newChannel({ number: n, name: `Old ${n}`, mode: "dmr", contact: m.contacts[0] }));
	m.zones.push({ name: "Home", channels: [...m.channels], slot: null });
	m.vfo[0] = newChannel({ number: 0, contact: m.contacts[0] });
	return m;
}

test("append is the default import, and replace the other choice", () => {
	assert.equal(DEFAULT_IMPORT, "append");
	assert.deepEqual(IMPORT_MODES, ["append", "replace"]);
	const m = existing();
	const r = importChirp(m, many(2), "Repeaters");
	assert.equal(r.mode, "append");
	assert.equal(m.channels.length, 5);
});

test("append keeps channels, zones, contacts and VFOs, and adds the file's channels after the last channel", () => {
	const m = existing();
	const before = m.channels.slice();
	const r = importChirp(m, many(3), "Repeaters");
	assert.deepEqual(r.counts, { channels: 3, zones: 1 });
	assert.deepEqual(m.channels.slice(0, 3), before);
	assert.deepEqual(m.channels.map((c) => c.number), [1, 2, 3, 4, 5, 6]);
	assert.deepEqual(m.zones.map((z) => [z.name, z.channels.map((c) => c.number)]), [["Home", [1, 2, 3]], ["Repeaters", [4, 5, 6]]]);
	assert.equal(m.contacts.length, 1);
	assert.equal(m.channels[0].contact, m.contacts[0]);
	assert.equal(m.vfo[0].contact, m.contacts[0]);
});

test("append numbers after the highest channel, then fills the gaps below it", () => {
	const m = empty();
	m.channels.push(newChannel({ number: 2 }), newChannel({ number: 1023 }));
	importChirp(m, many(4), "F");
	assert.deepEqual(m.channels.map((c) => c.number), [2, 1023, 1024, 1, 3, 4]);
});

test("a zone name already in use takes the next number", () => {
	const m = existing();
	m.zones.push({ name: "Repeaters", channels: [], slot: null });
	importChirp(m, many(81), "Repeaters");
	assert.deepEqual(m.zones.map((z) => [z.name, z.channels.length]), [["Home", 3], ["Repeaters", 0], ["Repeaters 2", 80], ["Repeaters 3", 1]]);
	importChirp(m, many(1), "Repeaters");
	assert.equal(m.zones.at(-1).name, "Repeaters 4");
});

test("replace puts the file's channels and zones in place of the codeplug's and keeps contacts", () => {
	const m = existing();
	const r = importChirp(m, many(2), "Repeaters", { mode: "replace" });
	assert.equal(r.mode, "replace");
	assert.deepEqual(m.channels.map((c) => [c.number, c.name]), [[1, "C0"], [2, "C1"]]);
	assert.deepEqual(m.zones.map((z) => z.name), ["Repeaters"]);
	assert.equal(m.contacts.length, 1);
	assert.equal(m.vfo[0].contact, null);
});

test("an unknown import mode is refused", () => {
	assert.throws(() => importChirp(empty(), many(1), "x", { mode: "merge" }));
});

test("append stops at 1024 channels and lists the rows that didn't fit", () => {
	const m = empty();
	for (let n = 1; n <= 1020; n++) m.channels.push(newChannel({ number: n }));
	const { counts, notes } = importChirp(m, many(7), "Full");
	assert.equal(counts.channels, 4);
	assert.equal(m.channels.length, 1024);
	// rows 2-8 hold the channels: the last three didn't fit
	assert.deepEqual(notes, [{ code: "too_many_channels", n: 3, rows: [6, 7, 8] }]);
});

test("append stops at 68 zones and lists the rows that didn't fit", () => {
	const m = empty();
	for (let z = 0; z < 67; z++) m.zones.push({ name: `Z${z}`, channels: [], slot: null });
	const { counts, notes } = importChirp(m, many(85), "Last");
	assert.deepEqual(counts, { channels: 80, zones: 1 });
	assert.equal(m.zones.length, 68);
	assert.deepEqual(notes, [{ code: "too_many_zones", n: 5, rows: [82, 83, 84, 85, 86] }]);
});

test("a full codeplug takes nothing and stays as it was", () => {
	const m = empty();
	for (let n = 1; n <= 1024; n++) m.channels.push(newChannel({ number: n }));
	assert.throws(() => importChirp(m, many(2), "X"), (e) => e instanceof ChirpError && e.code === "full");
	assert.equal(m.channels.length, 1024);
	assert.equal(m.zones.length, 0);
});

test("one undo reverses an append", () => {
	const m = existing();
	const h = new History();
	h.record(m, "import CHIRP x.csv");
	importChirp(m, many(90), "x");
	assert.equal(m.channels.length, 93);
	h.undo(m);
	assert.deepEqual(m.channels.map((c) => c.name), ["Old 1", "Old 2", "Old 3"]);
	assert.deepEqual(m.zones.map((z) => z.name), ["Home"]);
	assert.equal(h.canUndo, false);
});

test("DMR, DN, P25 and NXDN rows are listed by mode and row number; other modes by row number", () => {
	const m = empty();
	const text = csv([row(0, "A", "146.520000"), row(1, "D1", "441.000000", "DMR"), row(2, "D2", "442.000000", "DMR"),
		row(3, "Y", "145.000000", "DN"), row(4, "P", "151.000000", "P25"), row(5, "N", "152.000000", "NXDN"),
		row(6, "Am", "121.500000", "AM"), row(7, "D3", "443.000000", "DMR")]);
	const { notes } = importChirp(m, text, "Mix");
	assert.deepEqual(notes, [
		{ code: "digital", mode: "DMR", n: 3, rows: [3, 4, 9] },
		{ code: "digital", mode: "DN", n: 1, rows: [5] },
		{ code: "digital", mode: "P25", n: 1, rows: [6] },
		{ code: "digital", mode: "NXDN", n: 1, rows: [7] },
		{ code: "mode", n: 1, rows: [8] },
	]);
});

test("row lists are short", () => {
	assert.equal(rowList([2]), "2");
	assert.equal(rowList([2, 3]), "2, 3");
	assert.equal(rowList([2, 3, 4, 7, 9, 10, 11, 12]), "2-4, 7, 9-12");
});

// CHIRP's generic CSV driver's load rules, as far as a file from Crucible touches them: an error here is a row CHIRP
// refuses or a file it won't open
const CHIRP_HEAD = ["Location", "Name", "Frequency", "Duplex", "Offset", "Tone", "rToneFreq", "cToneFreq", "DtcsCode",
	"DtcsPolarity", "RxDtcsCode", "CrossMode", "Mode", "TStep", "Skip", "Power", "Comment", "URCALL", "RPT1CALL", "RPT2CALL", "DVCODE"];
const MODES = ["WFM", "FM", "NFM", "AM", "NAM", "DV", "USB", "LSB", "CW", "RTTY", "DIG", "PKT", "NCW", "NCWR", "CWR", "P25", "Auto",
	"RTTYR", "FSK", "FSKR", "DMR", "DN", "NXDN"];
const CROSS = ["Tone->Tone", "DTCS->", "->DTCS", "Tone->DTCS", "DTCS->Tone", "->Tone", "DTCS->DTCS", "Tone->"];
const ALL_DTCS = [23, 25, 26, 31, 32, 36, 43, 47, 51, 53, 54, 65, 71, 72, 73, 74, 114, 115, 116, 122, 125, 131, 132, 134, 143,
	145, 152, 155, 156, 162, 165, 172, 174, 205, 212, 223, 225, 226, 243, 244, 245, 246, 251, 252, 255, 261, 263, 265, 266, 271,
	274, 306, 311, 315, 325, 331, 332, 343, 346, 351, 356, 364, 365, 371, 411, 412, 413, 423, 431, 432, 445, 446, 452, 454, 455,
	462, 464, 465, 466, 503, 506, 516, 523, 526, 532, 546, 565, 606, 612, 624, 627, 631, 632, 645, 654, 662, 664, 703, 712, 723,
	731, 732, 734, 743, 754, 17, 50, 70, 105, 106, 107, 110, 111, 112, 113, 117, 120, 121, 125, 130, 133, 135, 136, 137, 140, 141,
	142, 144, 146, 147, 151, 153, 154, 157, 160, 161, 163, 164, 166, 167, 170, 171, 173, 175, 176, 177];
const FREQ = /^\d+(\.\d{1,6})?$/;

function chirpErrors(text) {
	const errs = [];
	if (!text.endsWith("\r\n") || text.endsWith("\r\n\r\n")) errs.push("file end");
	const lines = text.slice(0, -2).split("\r\n");
	const head = lines[0].split(",");
	for (const h of head) if (!CHIRP_HEAD.includes(h)) errs.push(`header ${h}`);
	const seen = new Set();
	lines.slice(1).forEach((line, i) => {
		const cells = line.split(",");	// the fixture has no quoted cells
		const bad = (why) => errs.push(`row ${i + 2}: ${why}`);
		if (cells.length !== head.length) return bad("cells");
		const r = Object.fromEntries(head.map((h, k) => [h, cells[k]]));
		const loc = Number(r.Location);
		if (!/^\d+$/.test(r.Location) || seen.has(loc)) bad("Location");
		seen.add(loc);
		if (!FREQ.test(r.Frequency) || Number(r.Frequency) === 0) bad("Frequency");
		if (!FREQ.test(r.Offset)) bad("Offset");
		if (!["", "+", "-", "split", "off"].includes(r.Duplex)) bad("Duplex");
		if (!["", "Tone", "TSQL", "DTCS", "DTCS-R", "TSQL-R", "Cross"].includes(r.Tone)) bad("Tone");
		for (const k of ["rToneFreq", "cToneFreq"]) if (!(Number(r[k]) > 50 && Number(r[k]) < 300)) bad(k);
		for (const k of ["DtcsCode", "RxDtcsCode"]) if (!/^[0-7]+$/.test(r[k]) || !ALL_DTCS.includes(Number(r[k]))) bad(k);
		if (!["NN", "NR", "RN", "RR"].includes(r.DtcsPolarity)) bad("DtcsPolarity");
		if (!CROSS.includes(r.CrossMode)) bad("CrossMode");
		if (!MODES.includes(r.Mode)) bad("Mode");
		if (!/^\d+(\.\d+)?$/.test(r.TStep)) bad("TStep");
		if (!["", "S", "P"].includes(r.Skip)) bad("Skip");
		if (!/^\s*([0-9.]+)\s*([Ww]?)\s*$/.test(r.Power)) bad("Power");
	});
	return errs;
}

// Every kind of channel the export writes, at Locations on both sides of 999
function sampleModel() {
	const m = empty();
	const ch = (number, name, f) => m.channels.push(newChannel({ number, name, power: 0, ...f }));
	ch(1, "Simplex", { rxHz: 146520000, txHz: 146520000, bw: 25 });
	ch(2, "Rptr Up", { rxHz: 147060000, txHz: 147660000, txTone: "100.0", power: 1 });
	ch(3, "Rptr Dn", { rxHz: 449000000, txHz: 444000000, txTone: "123.0", rxTone: "123.0", power: 3, allSkip: true });
	ch(4, "Split", { rxHz: 146000000, txHz: 446000000, power: 5 });
	ch(5, "Dcs", { rxHz: 146700000, txHz: 146700000, txTone: "D047N", rxTone: "D047N", power: 6 });
	ch(6, "Dcs Rev", { rxHz: 146710000, txHz: 146710000, txTone: "D023I", rxTone: "D023I", power: 7 });
	ch(7, "Cross", { rxHz: 146720000, txHz: 146720000, txTone: "100.0", rxTone: "D023N", power: 9 });
	ch(8, "Rx Tone", { rxHz: 146730000, txHz: 146730000, rxTone: "88.5", power: 10 });
	ch(999, "Rx Only", { rxHz: 162550000, txHz: 162550000, rxOnly: true, bw: 25 });
	ch(1000, "Loc 1000", { rxHz: 446006250, txHz: 446006250 });
	ch(1024, "Loc 1024", { rxHz: 433500000, txHz: 433500000, power: 2 });
	ch(500, "DMR", { mode: "dmr" });
	ch(501, "P25", { kind: 2 });
	return m;
}

test("the export matches the fixture and loads in CHIRP's generic CSV with no errors", () => {
	const { text, notes } = exportChirp(sampleModel());
	assert.deepEqual(notes, [{ code: "dmr", n: 1 }, { code: "kind", mode: "P25", n: 1 }]);
	assert.equal(text, readFileSync(new URL("data/chirp/crucible-export.csv", import.meta.url), "utf8"));
	assert.deepEqual(chirpErrors(text), []);
	assert.ok(text.split("\r\n").some((l) => l.startsWith("1024,")));
});

test("the CHIRP check finds what CHIRP refuses", () => {
	const good = exportChirp(sampleModel()).text;
	assert.deepEqual(chirpErrors(good.replace(",10.0W,\r\n", ",,\r\n")), ["row 7: Power"]);
	assert.deepEqual(chirpErrors(good + "\r\n"), ["file end", "row 13: cells"]);
	assert.deepEqual(chirpErrors(good.replace("1000,Loc 1000", "999,Loc 1000")), ["row 11: Location"]);
});

test("the fixture reads back as the channels it came from", () => {
	const m = empty();
	const { counts } = importChirp(m, readFileSync(new URL("data/chirp/crucible-export.csv", import.meta.url), "utf8"), "Back");
	assert.equal(counts.channels, 11);
	assert.deepEqual(m.channels.map((c) => c.name).slice(-2), ["Loc 1000", "Loc 1024"]);
});
