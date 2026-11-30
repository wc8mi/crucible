// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's Duplicate (site/crucible/docs/channels.md): each copy goes right after its original, named
// with the next free number, and a channel's copy joins the original's zones. New numbers come from assignNumbers
// and the move from order.js, so references, held by object, stay right.

import { LIMITS } from "./records.js";
import { joinZone } from "./zones.js";
import { moveRecords } from "./order.js";
import { assignNumbers } from "./model.js";

const MAX = { channels: LIMITS.channels, zones: LIMITS.zones, contacts: LIMITS.contacts, rxLists: LIMITS.rxLists,
	dtmfContacts: LIMITS.dtmfContacts, aprs: LIMITS.aprs };

// rows without a number last (Infinity - Infinity is NaN, which breaks the sort)
const key = (x) => (Number.isInteger(x.number) ? x.number : Number.MAX_SAFE_INTEGER);
const byNumber = (a, b) => key(a) - key(b);

// The name of a copy: the original's with " 2", " 3" ... (the first not in use), cut to fit `max`, the number kept
export function copyName(name, used, max) {
	const base = String(name ?? "").trimEnd();
	for (let n = 2; ; n++) {
		const tail = base ? ` ${n}` : String(n);
		const out = base.slice(0, Math.max(0, max - tail.length)).trimEnd() + tail;
		if (!used.has(out)) return out;
	}
}

// Duplicate `items` of m[table] in place. Returns the copies, and the names of the zones a channel's copy did not join
// because they were full. Copies past the table's room are not made
export function duplicateRecords(m, table, items) {
	const max = MAX[table];
	const nameMax = table === "aprs" ? LIMITS.aprsName : LIMITS.name;
	const list = m[table];
	const numbered = table !== "zones";
	const order = numbered ? [...items].sort(byNumber)
		: [...items].sort((a, b) => list.indexOf(a) - list.indexOf(b));
	const used = new Set(list.map((x) => x.name));
	const copies = [], full = [];
	for (const orig of order.slice(0, Math.max(0, max - list.length))) {
		const copy = { ...orig, name: copyName(orig.name, used, nameMax) };
		for (const k of Object.keys(copy)) if (Array.isArray(copy[k])) copy[k] = copy[k].slice();
		used.add(copy.name);
		// a new number from assignNumbers, then right after the original (order.js renumbers the rows between)
		list.push(copy);
		if (numbered) {
			// the first free number above the original, so only the rows after it renumber; else any free one
			const taken = new Set(list.map((x) => x.number));
			let k = Number.isInteger(orig.number) ? orig.number + 1 : max + 1;
			while (k <= max && taken.has(k)) k++;
			copy.number = k <= max ? k : null;
			if (copy.number == null) assignNumbers(list, max);
		}
		const rest = (numbered ? [...list].sort(byNumber) : list).filter((x) => x !== copy);
		moveRecords(list, [copy], rest.indexOf(orig) + 1, { numbered });
		copies.push(copy);
		if (table !== "channels") continue;
		for (const z of m.zones)
			if (z.channels.includes(orig) && !joinZone(z, copy, orig) && !full.includes(z.name)) full.push(z.name);
	}
	return { copies, full };
}
