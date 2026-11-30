// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The order of a table in the Codeplug Editor: the one place rows are moved and renumbered (Duplicate, drag to
// reorder). It only reorders: new numbers come from assignNumbers (model.js). Records refer to each other as objects,
// so zones, RX lists and a channel's contact, list and APRS follow with no fix-up.

// Move `items` of `table` to `index`, a 0-based position among the rows left once the items are taken out, keeping
// the items' own order. A numbered table is ordered by number: the same set of numbers is handed back out in the new
// order, so its gaps stay where they were, and the table is sorted by number. Zones (numbered: false) move in the
// array. Mutates in place; the caller wraps it in change() for one Undo
export function moveRecords(table, items, index, { numbered = true } = {}) {
	const moving = new Set(items);
	const byNumber = (a, b) => (a.number ?? Infinity) - (b.number ?? Infinity);
	const order = numbered ? [...table].sort(byNumber) : [...table];
	const picked = order.filter((x) => moving.has(x));
	const rest = order.filter((x) => !moving.has(x));
	rest.splice(Math.max(0, Math.min(index, rest.length)), 0, ...picked);
	if (numbered) {
		const numbers = order.map((x) => x.number);
		rest.forEach((x, i) => (x.number = numbers[i]));
	}
	table.splice(0, table.length, ...rest);
}
