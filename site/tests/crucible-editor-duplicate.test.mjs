// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's Duplicate (static/js/codeplug/duplicate.js): where a copy goes, its name, its zones.
// Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

import { copyName, duplicateRecords } from "../static/js/codeplug/duplicate.js";
import { empty, newChannel, newContact } from "../static/js/codeplug/model.js";

function model(names, numbers = names.map((_, i) => i + 1)) {
	const m = empty();
	m.channels = names.map((name, i) => newChannel({ name, number: numbers[i] }));
	return m;
}
const byNumber = (m) => [...m.channels].sort((a, b) => a.number - b.number).map((c) => `${c.number}:${c.name}`);

test("a copy goes right after its original; the channels after it move up one", () => {
	const m = model(["A", "B", "C"]);
	const { copies } = duplicateRecords(m, "channels", [m.channels[0]]);
	assert.equal(copies.length, 1);
	assert.deepEqual(byNumber(m), ["1:A", "2:A 2", "3:B", "4:C"]);
	assert.deepEqual(m.channels.map((c) => c.name), ["A", "A 2", "B", "C"]);
});

test("only the channels up to the first free number move", () => {
	const m = model(["A", "B", "C"], [1, 2, 10]);
	duplicateRecords(m, "channels", [m.channels[0]]);
	assert.deepEqual(byNumber(m), ["1:A", "2:A 2", "3:B", "10:C"]);
});

test("a gap below the original leaves the original's number alone", () => {
	const m = model(["A", "B", "C"], [1, 5, 6]);
	duplicateRecords(m, "channels", [m.channels[1]]);
	assert.deepEqual(byNumber(m), ["1:A", "5:B", "6:B 2", "7:C"]);
});

test("with no free number above, the table's numbers are handed out again in the new order", () => {
	const m = model(["A", "B", "C"], [1021, 1023, 1024]);
	duplicateRecords(m, "channels", [m.channels[1]]);
	assert.deepEqual(byNumber(m), ["1:A", "1021:B", "1023:B 2", "1024:C"]);
});

test("names: the first free number, cut to 16 characters with the number kept", () => {
	assert.equal(copyName("Rpt", new Set(["Rpt"]), 16), "Rpt 2");
	assert.equal(copyName("Rpt", new Set(["Rpt", "Rpt 2", "Rpt 3"]), 16), "Rpt 4");
	assert.equal(copyName("ABCDEFGHIJKLMNOP", new Set(), 16), "ABCDEFGHIJKLMN 2");
	assert.equal(copyName("ABCDEFGHIJKLMNOP", new Set(["ABCDEFGHIJKLMN 2"]), 16), "ABCDEFGHIJKLMN 3");
	assert.equal(copyName("ABCDEFGHIJKLM QRS", new Set(Array.from({ length: 8 }, (_, i) => `ABCDEFGHIJKLM ${i + 2}`)), 16),
		"ABCDEFGHIJKLM 10");
	assert.equal(copyName("ABCDEFGHIJKLM PQ", new Set(), 16), "ABCDEFGHIJKLM 2", "no space doubled at the cut");
	assert.equal(copyName("APRSNAME", new Set(), 8), "APRSNA 2");
	assert.equal(copyName("", new Set(), 16), "2");
});

test("a copy joins each zone the original is in, right after the original", () => {
	const m = model(["A", "B", "C"]);
	const [a, b, c] = m.channels;
	m.zones = [{ name: "Z1", channels: [c, a, b] }, { name: "Z2", channels: [b] }];
	const { copies, full } = duplicateRecords(m, "channels", [a]);
	assert.deepEqual(full, []);
	assert.deepEqual(m.zones[0].channels, [c, a, copies[0], b]);
	assert.deepEqual(m.zones[1].channels, [b]);
});

test("a full zone is skipped and named; the other zones still get the copy", () => {
	const names = Array.from({ length: 81 }, (_, i) => `C${i + 1}`);
	const m = model(names);
	const a = m.channels[0];
	m.zones = [{ name: "Full", channels: m.channels.slice(0, 80) }, { name: "Room", channels: [a] }];
	const { copies, full } = duplicateRecords(m, "channels", [a]);
	assert.deepEqual(full, ["Full"]);
	assert.equal(m.zones[0].channels.length, 80);
	assert.ok(!m.zones[0].channels.includes(copies[0]));
	assert.deepEqual(m.zones[1].channels, [a, copies[0]]);
});

test("several channels keep their order, each copy after its own original", () => {
	const m = model(["A", "B", "C", "D"]);
	const [a, , c] = m.channels;
	m.zones = [{ name: "Z", channels: [a, c] }];
	const { copies } = duplicateRecords(m, "channels", [c, a]);
	assert.deepEqual(byNumber(m), ["1:A", "2:A 2", "3:B", "4:C", "5:C 2", "6:D"]);
	assert.deepEqual(m.zones[0].channels, [a, copies[0], c, copies[1]]);
});

test("the copies' names do not collide with each other", () => {
	const m = model(["A", "A"], [1, 2]);
	duplicateRecords(m, "channels", m.channels.slice());
	assert.deepEqual(byNumber(m).map((x) => x.split(":")[1]), ["A", "A 2", "A", "A 3"]);
});

test("a copy is its own record: changing its lists leaves the original's alone", () => {
	const m = empty();
	const tg = newContact({ name: "TG 91", number: 1 });
	m.contacts = [tg];
	m.rxLists = [{ number: 1, name: "List", contacts: [tg] }];
	const { copies } = duplicateRecords(m, "rxLists", [m.rxLists[0]]);
	assert.equal(copies[0].name, "List 2");
	assert.equal(copies[0].number, 2);
	copies[0].contacts.pop();
	assert.deepEqual(m.rxLists[0].contacts, [tg]);
});

test("contacts use the same placement and names, and join no zones", () => {
	const m = empty();
	m.contacts = ["TG 91", "TG 3100"].map((name, i) => newContact({ name, number: i + 1 }));
	m.zones = [{ name: "Z", channels: [] }];
	duplicateRecords(m, "contacts", [m.contacts[0]]);
	assert.deepEqual(m.contacts.map((c) => `${c.number}:${c.name}`), ["1:TG 91", "2:TG 91 2", "3:TG 3100"]);
	assert.deepEqual(m.zones[0].channels, []);
});

test("zones: the copy follows its original in the list", () => {
	const m = model(["A"]);
	m.zones = [{ name: "Z1", channels: [m.channels[0]] }, { name: "Z2", channels: [] }];
	const { copies } = duplicateRecords(m, "zones", [m.zones[0]]);
	assert.deepEqual(m.zones.map((z) => z.name), ["Z1", "Z1 2", "Z2"]);
	assert.notEqual(copies[0].channels, m.zones[0].channels);
});

test("no more copies than the table has room for", () => {
	const m = model(Array.from({ length: 1023 }, (_, i) => `C${i + 1}`));
	const { copies } = duplicateRecords(m, "channels", m.channels.slice(0, 3));
	assert.equal(copies.length, 1);
	assert.equal(m.channels.length, 1024);
	assert.equal(new Set(m.channels.map((c) => c.number)).size, 1024);
});
