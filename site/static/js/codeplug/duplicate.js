// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's Duplicate (site/crucible/docs/channels.md): each copy goes right after its original, named
// with the next free number, and a channel's copy joins the original's zones. Records refer to each other as objects
// (model.js), so moving numbers keeps every reference right.

import { LIMITS } from "./records.js";
import { joinZone } from "./zones.js";

const MAX = { channels: LIMITS.channels, zones: LIMITS.zones, contacts: LIMITS.contacts, rxLists: LIMITS.rxLists,
	dtmfContacts: LIMITS.dtmfContacts, aprs: LIMITS.aprs };

// The name of a copy: the original's with " 2", " 3" ... (the first not in use), cut to fit `max`, the number kept
export function copyName(name, used, max) {
	const base = String(name ?? "").trimEnd();
	for (let n = 2; ; n++) {
		const tail = base ? ` ${n}` : String(n);
		const out = base.slice(0, Math.max(0, max - tail.length)).trimEnd() + tail;
		if (!used.has(out)) return out;
	}
}

// Give `copy` the number after `orig` in a numbered table. The channels after it move up one, as far as the first free
// number; with none free above, the original and those before it move down into the free number below
function numberAfter(list, orig, copy, max) {
	const at = new Map(list.map((x) => [x.number, x]));
	let n = orig.number + 1;
	while (n <= max && at.has(n)) n++;
	if (n <= max) {
		for (let k = n - 1; k > orig.number; k--) at.get(k).number = k + 1;
		copy.number = orig.number + 1;
		return true;
	}
	n = orig.number - 1;
	while (n >= 1 && at.has(n)) n--;
	if (n < 1) return false;
	for (let k = n + 1; k <= orig.number; k++) at.get(k).number = k - 1;
	copy.number = orig.number + 1;
	return true;
}

// Duplicate `items` of m[table] in place. Returns the copies, and the names of the zones a channel's copy did not join
// because they were full. Copies past the table's room are not made
export function duplicateRecords(m, table, items) {
	const max = MAX[table];
	const nameMax = table === "aprs" ? LIMITS.aprsName : LIMITS.name;
	const list = m[table];
	const numbered = table !== "zones";
	const order = numbered ? [...items].sort((a, b) => (a.number ?? Infinity) - (b.number ?? Infinity))
		: [...items].sort((a, b) => list.indexOf(a) - list.indexOf(b));
	const used = new Set(list.map((x) => x.name));
	const copies = [], full = [];
	for (const orig of order.slice(0, Math.max(0, max - list.length))) {
		const copy = { ...orig, name: copyName(orig.name, used, nameMax) };
		for (const k of Object.keys(copy)) if (Array.isArray(copy[k])) copy[k] = copy[k].slice();
		used.add(copy.name);
		if (numbered) {
			copy.number = null;
			if (!Number.isInteger(orig.number) || !numberAfter(list, orig, copy, max)) list.push(copy);
			else list.splice(list.indexOf(orig) + 1, 0, copy);
		} else list.splice(list.indexOf(orig) + 1, 0, copy);
		copies.push(copy);
		if (table !== "channels") continue;
		for (const z of m.zones)
			if (z.channels.includes(orig) && !joinZone(z, copy, orig) && !full.includes(z.name)) full.push(z.name);
	}
	if (numbered) list.sort((a, b) => (a.number ?? Infinity) - (b.number ?? Infinity));
	return { copies, full };
}
