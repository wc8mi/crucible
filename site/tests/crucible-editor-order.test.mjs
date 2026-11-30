// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The order of a table in the Codeplug Editor (static/js/codeplug/order.js). Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

import { moveRecords } from "../static/js/codeplug/order.js";

const rows = (names, numbers = names.map((_, i) => i + 1)) => names.map((name, i) => ({ name, number: numbers[i] }));
const show = (list) => list.map((r) => `${r.number}:${r.name}`);

test("a block moves to a position; the rows renumber in the new order", () => {
	const list = rows(["A", "B", "C", "D", "E"]);
	moveRecords(list, [list[3], list[4]], 1);
	assert.deepEqual(show(list), ["1:A", "2:D", "3:E", "4:B", "5:C"]);
});

test("the items keep their own order, whatever order they are given in", () => {
	const list = rows(["A", "B", "C", "D"]);
	moveRecords(list, [list[3], list[1]], 0);
	assert.deepEqual(show(list), ["1:B", "2:D", "3:A", "4:C"]);
});

test("the table's numbers stay the same set: gaps stay where they were", () => {
	const list = rows(["A", "B", "C"], [1, 5, 9]);
	moveRecords(list, [list[2]], 0);
	assert.deepEqual(show(list), ["1:C", "5:A", "9:B"]);
});

test("an index past the end puts the items last; the table ends up in number order", () => {
	const list = rows(["C", "A", "B"], [3, 1, 2]);
	moveRecords(list, [list[1]], 99);
	assert.deepEqual(show(list), ["1:B", "2:C", "3:A"]);
});

test("a copy given a number by assignNumbers moves to just after its original", () => {
	const list = rows(["A", "B", "C"], [1, 2, 10]);
	const x = { name: "X", number: 3 };
	list.push(x);
	moveRecords(list, [x], 1);
	assert.deepEqual(show(list), ["1:A", "2:X", "3:B", "10:C"]);
});

test("references held by object follow the move", () => {
	const list = rows(["A", "B", "C"]);
	const zone = { name: "Z", channels: [list[2]] };
	moveRecords(list, [list[2]], 0);
	assert.equal(zone.channels[0].name, "C");
	assert.equal(zone.channels[0].number, 1);
});

test("zones move in the array, with no numbers", () => {
	const zones = [{ name: "Z1" }, { name: "Z2" }, { name: "Z3" }];
	moveRecords(zones, [zones[2]], 1, { numbered: false });
	assert.deepEqual(zones.map((z) => z.name), ["Z1", "Z3", "Z2"]);
	assert.ok(zones.every((z) => !("number" in z)));
});
