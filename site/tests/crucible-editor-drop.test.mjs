// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Drop positions, Move to and the changed flag of static/js/codeplug/order.js (crucible-editor-order.test.mjs has the
// moves themselves). Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

import { moveRecords, dropIndex, positionIndex, ordered } from "../static/js/codeplug/order.js";

const chans = (...numbers) => numbers.map((n) => ({ name: `C${n}`, number: n }));
const names = (table, numbered = true) => ordered(table, numbered).map((x) => x.name);

test("a block moves down as one, in its order, and the numbers stay the table's", () => {
	const t = chans(1, 2, 3, 4, 5, 6);
	const [c1, , c3] = t;
	// picked out of order: the block keeps table order
	assert.equal(moveRecords(t, [c3, c1], 3), true);
	assert.deepEqual(names(t), ["C2", "C4", "C5", "C1", "C3", "C6"]);
	assert.deepEqual(t.map((x) => x.number), [1, 2, 3, 4, 5, 6]);
	assert.equal(c1.number, 4);
	assert.equal(c3.number, 5);
});

test("a block moves up to the top, and to the end", () => {
	const t = chans(1, 2, 3, 4, 5);
	moveRecords(t, [t[3], t[4]], 0);
	assert.deepEqual(names(t), ["C4", "C5", "C1", "C2", "C3"]);
	moveRecords(t, [t[0]], 99);
	assert.deepEqual(names(t), ["C5", "C1", "C2", "C3", "C4"]);
});

test("a gap in the numbers stays where it was", () => {
	const t = chans(1, 2, 5, 9);
	moveRecords(t, [t[3]], 0);
	assert.deepEqual(names(t), ["C9", "C1", "C2", "C5"]);
	assert.deepEqual(t.map((x) => x.number), [1, 2, 5, 9]);
});

test("a move to where the block already is changes nothing", () => {
	const t = chans(1, 2, 3);
	assert.equal(moveRecords(t, [t[1]], 1), false);
	assert.equal(moveRecords(t, [], 0), false);
	assert.equal(moveRecords(t, [{ name: "other", number: 7 }], 0), false);
	assert.deepEqual(t.map((x) => x.number), [1, 2, 3]);
});

test("zones move in the array; references hold the records, so zones and channels follow a move", () => {
	const t = chans(1, 2, 3, 4);
	const contact = { name: "TG91", number: 1 };
	const rxList = { name: "List", number: 1, contacts: [contact] };
	t[2].contact = contact;
	t[2].rxList = rxList;
	const zones = [{ name: "A", channels: [t[0], t[2]] }, { name: "B", channels: [t[3]] }, { name: "C", channels: [] }];
	moveRecords(t, [t[2]], 0);
	// the zone still holds C3, now number 1, and C3 still has its contact and list
	assert.deepEqual(zones[0].channels.map((c) => [c.name, c.number]), [["C1", 2], ["C3", 1]]);
	assert.equal(zones[0].channels[1].contact, contact);
	assert.equal(zones[0].channels[1].rxList.contacts[0], contact);
	moveRecords(zones, [zones[2]], 0, { numbered: false });
	assert.deepEqual(zones.map((z) => z.name), ["C", "A", "B"]);
});

test("records without a number stay last", () => {
	const t = [{ name: "X", number: null }, ...chans(1, 2)];
	moveRecords(t, [t[2]], 0);
	assert.deepEqual(names(t), ["C2", "C1", "X"]);
	assert.equal(t[2].number, null);
});

test("dropIndex: before or after a row, among the rows that stay; a drop on the block leaves it in place", () => {
	const t = chans(1, 2, 3, 4, 5);
	const [c1, c2, c3, c4, c5] = t;
	assert.equal(dropIndex(t, [c2], c4, false), 2);
	assert.equal(dropIndex(t, [c2], c4, true), 3);
	assert.equal(dropIndex(t, [c4, c5], c1, false), 0);
	assert.equal(dropIndex(t, [c2, c3], c3, true), 1);
	assert.equal(dropIndex(t, [c1], c1, false), 0);
	moveRecords(t, [c2], dropIndex(t, [c2], c4, true));
	assert.deepEqual(names(t), ["C1", "C3", "C4", "C2", "C5"]);
	assert.equal(dropIndex(t, [c1], { number: 9 }, false), null);
});

test("positionIndex: Move to a number in a numbered table, to a position in zones", () => {
	const t = chans(1, 2, 5, 9, 10);
	const [c1] = t;
	// to number 9: C1 takes the number 9 had, the rows between move up
	moveRecords(t, [c1], positionIndex(t, [c1], 9));
	assert.equal(c1.number, 9);
	// the rows between move up a place, and take the numbers before it
	assert.deepEqual(names(t), ["C2", "C5", "C9", "C1", "C10"]);
	assert.deepEqual(t.map((x) => x.number), [1, 2, 5, 9, 10]);
	assert.equal(positionIndex(t, [c1], 0), 0);
	assert.equal(positionIndex(t, [c1], 999), 4);
	const zones = [{ name: "A" }, { name: "B" }, { name: "C" }];
	assert.equal(positionIndex(zones, [zones[0]], 3, { numbered: false }), 2);
	moveRecords(zones, [zones[0]], 2, { numbered: false });
	assert.deepEqual(zones.map((z) => z.name), ["B", "C", "A"]);
});
