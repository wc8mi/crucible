// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Channels table's Mode and Zone filters: the choices each list offers and the row tests they hand the grid
// (Grid.setWhere). Pure, so the site tests run them without a page.

// Mode: the modes the Mode column offers (the ones the Made for radios have), then any other mode a channel holds,
// so a channel of a mode the picked radio lacks can still be found. [[value, label]], the value as the column's get()
export function modeChoices(col, rows, text) {
	const out = col.options(null).map(([v, label]) => [v, label]);
	const have = new Set(out.map(([v]) => v));
	for (const r of rows) {
		const v = col.get(r);
		if (!have.has(v)) {
			have.add(v);
			out.push([v, text(col, r)]);
		}
	}
	return out;
}

// A grid condition for one mode, or null for any mode
export const modeWhere = (col, value) => (value ? () => (r) => col.get(r) === value : null);

// Zone: "" any zone, "none" in no zone, or a zone record. A condition reads the zones when the grid filters, so a
// change to a zone's channels shows at the next redraw
export function zoneWhere(zones, zone) {
	if (!zone) return null;
	if (zone === "none") return () => {
		const used = new Set(zones().flatMap((z) => z.channels));
		return (r) => !used.has(r);
	};
	return () => {
		const members = new Set(zone.channels);
		return (r) => members.has(r);
	};
}
