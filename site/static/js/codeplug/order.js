// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The order of a table in the Codeplug Editor: the one place rows are moved and renumbered (Duplicate, drag to
// reorder). It only reorders: new numbers come from assignNumbers (model.js). Records refer to each other as objects,
// so zones, RX lists and a channel's contact, list and APRS follow with no fix-up.

// Move `items` of `table` to `index`, a 0-based position among the rows left once the items are taken out, keeping
// the items' own order. A numbered table is ordered by number: the same set of numbers is handed back out in the new
// order, so its gaps stay where they were, and the table is sorted by number. Zones (numbered: false) move in the
// array. Mutates in place; the caller wraps it in change() for one Undo. Returns whether the order changed, so a drop
// back where the rows were adds no Undo step
export function moveRecords(table, items, index, { numbered = true } = {}) {
	const moving = new Set(items);
	const order = ordered(table, numbered);
	const picked = order.filter((x) => moving.has(x));
	const rest = order.filter((x) => !moving.has(x));
	rest.splice(Math.max(0, Math.min(index, rest.length)), 0, ...picked);
	if (numbered) {
		const numbers = order.map((x) => x.number);
		rest.forEach((x, i) => (x.number = numbers[i]));
	}
	const changed = rest.some((x, i) => x !== order[i]);
	table.splice(0, table.length, ...rest);
	return changed;
}

// Number order, rows without a number (beyond what the radio holds) last
const byNumber = (a, b) => (a.number == null) - (b.number == null) || (a.number ?? 0) - (b.number ?? 0);

// The table's rows in their order: by number for a numbered table, as in the array for zones
export function ordered(table, numbered = true) {
	return numbered ? [...table].sort(byNumber) : [...table];
}

// The index moveRecords takes for a drop just before or just after `target`, a row of the table; null if it isn't
// one. A drop on a row of the moved block leaves the block where it is.
export function dropIndex(table, items, target, after, { numbered = true } = {}) {
	const order = ordered(table, numbered);
	const moving = new Set(items);
	let i = order.indexOf(target);
	if (i < 0) return null;
	if (moving.has(target)) {
		while (i >= 0 && moving.has(order[i])) i--;
		after = true;
	}
	const before = order.slice(0, Math.max(i, 0)).filter((x) => !moving.has(x)).length;
	return i < 0 ? 0 : before + (after ? 1 : 0);
}

// The index for Move to: the first moved row takes number n (a numbered table: the number some row has now, so the
// table keeps its numbers) or position n, 1-based (zones). Clamped to the table.
export function positionIndex(table, items, n, { numbered = true } = {}) {
	const moving = new Set(items);
	const rest = table.filter((x) => !moving.has(x)).length;
	const at = numbered ? table.filter((x) => x.number != null && x.number < n).length : Math.trunc(n) - 1;
	return Math.max(0, Math.min(rest, at));
}

// The index for a step: the block of items moves d places among the other rows (-1 up, 1 down), clamped at the ends.
// The block's first row sets its place, so a scattered selection closes up around it
export function stepIndex(table, items, d, { numbered = true } = {}) {
	const order = ordered(table, numbered);
	const moving = new Set(items);
	const first = order.findIndex((x) => moving.has(x));
	if (first < 0) return null;
	const rest = order.length - order.filter((x) => moving.has(x)).length;
	const at = order.slice(0, first).filter((x) => !moving.has(x)).length;
	return Math.max(0, Math.min(rest, at + d));
}
