// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Zone membership in the Codeplug Editor (static/js/codeplug/zones.js). Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

import { joinZone, leaveZone, zoneFull } from "../static/js/codeplug/zones.js";
import { newChannel } from "../static/js/codeplug/model.js";

const channels = (n) => Array.from({ length: n }, (_, i) => newChannel({ name: `C${i + 1}`, number: i + 1 }));

test("joinZone: after a member, else at the end; never twice", () => {
	const [a, b, c] = channels(3);
	const z = { name: "Z", channels: [a, b] };
	assert.equal(joinZone(z, c, a), true);
	assert.deepEqual(z.channels, [a, c, b]);
	assert.equal(joinZone(z, c), false, "already in");
	assert.deepEqual(z.channels, [a, c, b]);
	const y = { name: "Y", channels: [] };
	assert.equal(joinZone(y, a, b), true, "after a channel not in the zone: at the end");
	assert.deepEqual(y.channels, [a]);
});

test("joinZone: a zone of 80 channels is full and takes no more", () => {
	const all = channels(81);
	const z = { name: "F", channels: all.slice(0, 79) };
	assert.equal(zoneFull(z), false);
	assert.equal(joinZone(z, all[79]), true);
	assert.equal(zoneFull(z), true);
	assert.equal(joinZone(z, all[80]), false);
	assert.equal(z.channels.length, 80);
});

test("leaveZone: takes the channel out, false when it was not in", () => {
	const [a, b] = channels(2);
	const z = { name: "Z", channels: [a, b] };
	assert.equal(leaveZone(z, a), true);
	assert.deepEqual(z.channels, [b]);
	assert.equal(leaveZone(z, a), false);
	assert.deepEqual(z.channels, [b]);
});

// --- A zone's priority channel (codeplug-settings.md, key 0x1E00) ---

import { decode, encode, empty, remove } from "../static/js/codeplug/model.js";
import { decodeArea, getValue } from "../static/js/codeplug/kv.js";
import { ZONE_PRIO_KEY } from "../static/js/codeplug/zones.js";
import { exportTable, importTable, importAll, exportAll } from "../static/js/codeplug/csv.js";

// A blank codeplug with channels 1-4 and zones A (1 2 3) and B (3 4)
function plug() {
	const m = empty();
	m.channels = channels(4).map((c) => ({ ...c, rxHz: 438500000 + c.number * 12500, txHz: 438500000 + c.number * 12500 }));
	const [c1, c2, c3, c4] = m.channels;
	m.zones = [{ name: "A", channels: [c1, c2, c3], slot: null, priority: null },
		{ name: "B", channels: [c3, c4], slot: null, priority: null }];
	return m;
}
const keyOf = (img, slot) => getValue(decodeArea(img.bytes).entries, ZONE_PRIO_KEY + slot);

test("zone priority: written at the zone's slot as the channel's number, read back", () => {
	const m = plug();
	m.zones[1].priority = m.channels[3];
	const img = encode(m);
	assert.equal(keyOf(img, 0), null, "zone A has none: no key");
	assert.deepEqual([...keyOf(img, 1)], [4, 0], "zone B: channel 4, little-endian");
	const back = decode(img);
	assert.equal(back.zones[0].priority, null);
	assert.equal(back.zones[1].priority?.number, 4);
	assert.equal(back.zones[1].channels.includes(back.zones[1].priority), true, "one of the zone's own channels");
});

test("zone priority: follows its zone to a new slot, and goes when cleared or the zone is deleted", () => {
	const m = plug();
	m.zones[1].priority = m.channels[2];
	let back = decode(encode(m));
	back.zones.reverse();	// B now packs into slot 0
	back = decode(encode(back));
	assert.equal(back.zones[0].name, "B");
	assert.equal(back.zones[0].priority?.number, 3);
	assert.equal(back.zones[1].priority, null);
	back.zones[0].priority = null;
	let img = encode(back);
	assert.equal(keyOf(img, 0), null, "cleared: the key is removed");
	back = decode(img);
	back.zones[1].priority = back.zones[1].channels[0];
	back = decode(encode(back));
	back.zones.splice(0, 1);	// delete B: A packs into slot 0, its key with it
	img = encode(back);
	assert.equal(keyOf(img, 1), null);
	assert.equal(decode(img).zones[0].priority?.number, 1);
});

test("zone priority: a channel the zone does not hold is never written", () => {
	const s = decode(encode(plug()));
	s.zones[0].priority = s.channels[3];	// channel 4 is not in zone A
	const img = encode(s);
	assert.equal(keyOf(img, 0), null);
	assert.equal(decode(img).zones[0].priority, null);
});

test("zone priority: leaving the zone or removing the channel clears it", () => {
	const m = plug();
	const [, c2, c3] = m.channels;
	m.zones[0].priority = c2;
	m.zones[1].priority = c3;
	leaveZone(m.zones[0], c2);
	assert.equal(m.zones[0].priority, null);
	remove(m, "channels", [c3]);
	assert.equal(m.zones[1].priority, null);
	assert.equal(m.zones[0].channels.includes(c3), false);
});

test("CSV: Priority Zones on the channel row, out and back", () => {
	const m = plug();
	m.zones[0].priority = m.channels[2];
	m.zones[1].priority = m.channels[2];
	const text = exportTable(m, "channels");
	assert.match(text.split("\r\n")[0], /Priority Zones/);
	const row3 = text.split("\r\n").find((l) => l.startsWith("3,"));
	assert.match(row3, /,A\|B,/);
	m.zones[0].priority = null;
	m.zones[1].priority = m.channels[3];
	const r = importTable(m, text, "channels");
	assert.equal(r.problems.length, 0, JSON.stringify(r.problems));
	assert.equal(m.zones[0].priority?.number, 3);
	assert.equal(m.zones[1].priority?.number, 3, "the column names B for channel 3 and not for 4");
});

test("CSV: a channel file without Priority Zones changes no zone's priority", () => {
	const m = plug();
	m.zones[0].priority = m.channels[1];
	m.zones[1].priority = m.channels[3];
	const before = encode(m).bytes.slice();
	const head = "Number,Name,RX Frequency,TX Frequency\r\n";
	const rows = m.channels.map((c) => `${c.number},${c.name},${(c.rxHz / 1e6).toFixed(5)},${(c.txHz / 1e6).toFixed(5)}`).join("\r\n");
	const r = importTable(m, head + rows + "\r\n", "channels");
	assert.equal(r.problems.length, 0, JSON.stringify(r.problems));
	assert.equal(m.zones[0].priority?.number, 2);
	assert.equal(m.zones[1].priority?.number, 4);
	assert.deepEqual(encode(m).bytes, before, "the image is unchanged");
});

test("CSV: a zone not holding the channel is ignored, and the .zip import sets new zones' priorities", () => {
	const m = plug();
	const rows = exportTable(m, "channels").split("\r\n");
	const head = rows[0].split(","), at = head.indexOf("Priority Zones");
	const cells = rows[1].split(",");
	cells[at] = "B|Nowhere";
	rows[1] = cells.join(",");
	const r = importTable(m, rows.join("\r\n"), "channels");
	assert.equal(m.zones[1].priority, null, "channel 1 is not in B");
	assert.equal(r.problems.length, 0);

	const src = plug();
	src.zones.push({ name: "C", channels: [src.channels[0], src.channels[1]], slot: null, priority: null });
	src.zones[2].priority = src.channels[1];
	const files = exportAll(src).map((f) => ({ name: f.name, text: f.data }));
	const dst = plug();
	importAll(dst, files);
	const c = dst.zones.find((z) => z.name === "C");
	assert.equal(c?.priority?.number, 2, "zones.csv made zone C after channels.csv named it");
});
