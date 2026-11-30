// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Bulk Edit in the Codeplug Editor: the fields it offers and what applying them does, without a page, so the tests run
// it. A field is {key, label, type: "text" | "select" | "bool", options, combo, get(row), text(value): as typed,
// applies(row), set(row, value) -> error}.
// The channels table takes its fields from the channel form (views.js channelForm), group by group; the other tables
// from their grid columns. A field picked applies only to the rows it is shown for in the form (a DMR field on DMR
// channels, a transmit field on channels that transmit): the others are skipped and counted.

import { joinZone, leaveZone } from "../codeplug/zones.js";
import { LIMITS } from "../codeplug/records.js";
import { kindName } from "../codeplug/modes.js";

// The form's fields as Bulk Edit groups: [{group, fields}]. Left out: the name (each channel has its own), notes and
// drawn parts, and lists whose choices depend on the channel (opts.options(key, rows) can still give them, as for
// the power levels across the selected channels). A mode's own field is labeled with the mode: the form shows one
// mode's fields at a time, the dialog all of them, and several share a label (System, Squelch)
export function formBulkGroups(fields, rows, { options = () => null, t = (k, p) => `${p.field} (${p.mode})` } = {}) {
	const all = [];
	for (const f of fields) {
		// a pair's own disabled locks the buttons between its two inputs, not the inputs: each field keeps its own
		if (f.type === "pair") for (const g of f.fields) all.push({ ...g, show: g.show ?? f.show });
		else all.push(f);
	}
	const byKey = new Map(all.filter((f) => f.key).map((f) => [f.key, f]));
	const get = (f, r) => (f.get ? f.get(r) : r[f.key]);
	// what the form's show and disabled tests read from its inputs, taken from the record as stored
	const value = (r) => (k) => {
		const f = byKey.get(k);
		if (!f) return "";
		const v = get(f, r);
		return f.format ? String(f.format(v ?? "", r)) : String(v ?? "");
	};
	const checked = (r) => (k) => {
		const f = byKey.get(k);
		return !!(f && get(f, r));
	};
	const groups = [];
	let group = null;
	for (const f of all) {
		if (f.group) {
			group = { group: f.group, fields: [] };
			groups.push(group);
			continue;
		}
		if (!group || !f.key || f.key === "name" || !["text", "select", "bool"].includes(f.type)) continue;
		let opts = null;
		if (f.type === "select") {
			opts = options(f.key, rows);
			if (!opts && f.dynamicOptions) continue;
			if (!opts) {
				const sample = rows.find((r) => !f.show || f.show(r, value(r))) ?? rows[0] ?? {};
				opts = f.options(sample, value(sample));
			}
		}
		const applies = (r) => (!f.show || !!f.show(r, value(r))) && !(f.disabled && f.disabled(r, value(r), checked(r)));
		const set = (r, v) => {
			if (f.type === "text") {
				if (f.parse) return f.parse(r, f.key, v) || null;
				r[f.key] = v;
				return null;
			}
			if (f.set) f.set(r, v);
			else r[f.key] = v;
			return null;
		};
		const base = typeof f.label === "function" ? f.label({}) : f.label;
		const kind = /^k(\d+)\./.exec(f.key);
		group.fields.push({
			key: f.key, label: kind ? t("editor.bulk.mode_field", { field: base, mode: kindName(+kind[1]) }) : base, type: f.type, options: opts, combo: f.combo,
			get: (r) => get(f, r), text: (v) => (f.format ? String(f.format(v ?? "")) : String(v ?? "")), applies, set,
		});
	}
	return groups.filter((g) => g.fields.length);
}

// A table's editable columns (views.js bulkColumns) as one Bulk Edit group
export function columnBulkGroups(cols, rows) {
	return [{
		group: null,
		fields: cols.map((c) => ({
			key: c.key, label: c.label, type: c.type,
			options: c.type === "select" ? (c.bulkOptions ? c.bulkOptions(rows) : c.options(rows[0])) : null,
			combo: c.combo ? () => c.combo(rows[0]) : null,
			get: (r) => c.get(r),
			text: (v) => String((c.editValue ? c.editValue(v) : c.format ? c.format(v) : v) ?? ""),
			applies: (r) => !(typeof c.readOnly === "function" && c.readOnly(r)),
			set: (r, v) => c.set(r, v) || null,
		})),
	}];
}

// A copy that a dry run may change: the editor's records hold plain values, references to other records and arrays
// (copied), and a kind's params object (setters replace it, never change it)
const copy = (r) => {
	const c = { ...r };
	for (const k of Object.keys(c)) if (Array.isArray(c[k])) c[k] = c[k].slice();
	return c;
};

// Apply picks [{field, value}] to rows, row by row in the order given and each row's picks in form order, so a Mode
// picked first decides which of the later fields apply. dry: on copies, for the counts the dialog shows. Returns
// {counts: [{applied, skipped}] per pick, error: the first "Label: message", which stops the run, rows: the rows as
// changed (the copies on a dry run)}. A frequency
// picked for RX alone keeps a simplex channel simplex, as typing it in the table does.
export function runBulk(rows, picks, { dry = false } = {}) {
	const counts = picks.map(() => ({ applied: 0, skipped: 0 }));
	const after = [];
	const rxOnly = picks.some((p) => p.field.key === "rxHz") && !picks.some((p) => p.field.key === "txHz");
	for (const row of rows) {
		const r = dry ? copy(row) : row;
		after.push(r);
		for (let i = 0; i < picks.length; i++) {
			const { field, value } = picks[i];
			if (!field.applies(r)) {
				counts[i].skipped++;
				continue;
			}
			const simplex = rxOnly && field.key === "rxHz" && r.txHz === r.rxHz;
			const err = field.set(r, value);
			if (err) return { counts, error: `${field.label}: ${err}`, rows: after };
			if (simplex) r.txHz = r.rxHz;
			counts[i].applied++;
		}
	}
	return { counts, error: null, rows: after };
}

// Channels added to or taken out of a zone: {zone, adds: how many join, already: in it already, full: refused
// because the zone holds LIMITS.zoneChannels} for a join, {zone, removes, absent} for a leave. Counted without a
// change; zoneApply makes it (joins in the order of rows, after the zone's last channel)
export function zonePlan(rows, { join = null, leave = null } = {}) {
	const out = {};
	if (join) {
		const fresh = rows.filter((r) => !join.channels.includes(r)).length;
		const room = Math.max(0, LIMITS.zoneChannels - join.channels.length);
		out.join = { zone: join, adds: Math.min(fresh, room), already: rows.length - fresh, full: Math.max(0, fresh - room) };
	}
	if (leave) {
		const removes = rows.filter((r) => leave.channels.includes(r)).length;
		out.leave = { zone: leave, removes, absent: rows.length - removes };
	}
	return out;
}

export function zoneApply(rows, { join = null, leave = null } = {}) {
	if (leave) for (const r of rows) leaveZone(leave, r);
	if (join) for (const r of rows) joinZone(join, r);
}
