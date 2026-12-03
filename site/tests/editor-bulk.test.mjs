// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's Bulk Edit (static/js/editor/bulk.js, bulkdialog.js) and the table's row selection
// (grid.js): every channel form field, the rows a field skips, zones, one Undo, and Shift and Ctrl selection.
// Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

// ---- just enough DOM for dom.js h(), the dialog and the grid's selection
class El {
	constructor(tag) {
		this.tagName = tag.toUpperCase();
		this.children = [];
		this.attrs = {};
		this.listeners = {};
		this.className = "";
		this.hidden = false;
		this.disabled = false;
		this.checked = false;
		this.value = "";
		this.selectedIndex = -1;
		this.dataset = {};
		const cls = new Set();
		this.classList = {
			add: (c) => cls.add(c), remove: (c) => cls.delete(c), contains: (c) => cls.has(c),
			toggle: (c, on = !cls.has(c)) => (on ? cls.add(c) : cls.delete(c), on),
		};
	}
	append(...cs) { for (const c of cs) this.children.push(c instanceof El ? c : { text: String(c) }); }
	replaceChildren(...cs) { this.children = []; this.append(...cs); }
	setAttribute(k, v) {
		this.attrs[k] = v;
		if (k === "value") this.value = v;
	}
	getAttribute(k) { return this.attrs[k] ?? null; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	dispatch(ev, extra = {}) { for (const f of this.listeners[ev] || []) f({ target: this, preventDefault() {}, ...extra }); }
	click() { if (!this.disabled) this.dispatch("click"); }
	showModal() { this.open = true; }
	close() { this.open = false; this.dispatch("close"); }
	remove() { document.body.children = document.body.children.filter((c) => c !== this); }
	get textContent() { return this.children.map((c) => (c instanceof El ? c.textContent : c.text)).join(""); }
	set textContent(v) { this.children = [{ text: String(v) }]; }
	all(pick, out = []) {
		for (const c of this.children) {
			if (!(c instanceof El)) continue;
			if (pick(c)) out.push(c);
			c.all(pick, out);
		}
		return out;
	}
	find(pick) { return this.all(pick)[0] ?? null; }
}
globalThis.Node = El;
globalThis.document = { createElement: (t) => new El(t), createElementNS: (_ns, t) => new El(t), body: new El("body"),
	hasFocus: () => false, getElementById: () => null };

const { channelForm, columns, bulkColumns, powerOptions } = await import("../static/js/editor/views.js");
const { formBulkGroups, columnBulkGroups, runBulk, zonePlan, zoneApply } = await import("../static/js/editor/bulk.js");
const { bulkDialog } = await import("../static/js/editor/bulkdialog.js");
const { Grid } = await import("../static/js/editor/grid.js");
const { History } = await import("../static/js/editor/undo.js");
const { empty, newChannel, newContact, numberAll } = await import("../static/js/codeplug/model.js");
const { LIMITS } = await import("../static/js/codeplug/records.js");

const t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);

function codeplug() {
	const m = empty();
	m.channels.push(
		newChannel({ name: "FM 1", mode: "fm", rxHz: 146520000, txHz: 146520000 }),
		newChannel({ name: "FM 2", mode: "fm", rxHz: 446000000, txHz: 446000000 }),
		newChannel({ name: "DMR 1", mode: "dmr", rxHz: 441000000, txHz: 446000000 }),
	);
	numberAll(m);
	return m;
}
// as app.js builds them: the power levels across the selected channels
const groupsFor = (m, rows) => formBulkGroups(channelForm(m, t), rows, { options: (k, list) => (k === "power" ? powerOptions(t, null, {}, list) : null) });
const fieldOf = (groups, key) => groups.flatMap((g) => g.fields).find((f) => f.key === key);

test("bulk edit offers every channel form field, grouped as the form groups them, but the name", () => {
	const m = codeplug();
	const groups = groupsFor(m, m.channels);
	const keys = groups.flatMap((g) => g.fields.map((f) => f.key));
	for (const k of ["mode", "power", "rxHz", "txHz", "tot", "rxOnly", "bw", "rxTone", "txTone", "squelch", "vox", "toneBurst",
		"colorCode", "timeslot", "contact", "rxList", "dmrId", "dmo", "acceptBadCrc", "aliasTs1", "aliasTs2", "noBeep",
		"zoneSkip", "allSkip", "noEco", "roam", "aprs", "useLocation", "lat", "lon"]) assert.ok(keys.includes(k), `offers ${k}`);
	assert.ok(!keys.includes("name"), "the name differs per channel");
	const groupOf = (k) => groups.find((g) => g.fields.some((f) => f.key === k)).group;
	assert.equal(groupOf("squelch"), "editor.form.analog");
	assert.equal(groupOf("colorCode"), "editor.form.digital");
	assert.equal(groupOf("allSkip"), "editor.form.scan");
	assert.equal(groupOf("aprs"), "editor.form.location");
});

test("a field not in the grid sets every channel it applies to; the others are skipped and counted", () => {
	const m = codeplug();
	const groups = groupsFor(m, m.channels);
	const squelch = fieldOf(groups, "squelch"), allSkip = fieldOf(groups, "allSkip");
	const picks = [{ field: squelch, value: 5 }, { field: allSkip, value: true }];
	const dry = runBulk(m.channels, picks, { dry: true });
	assert.equal(dry.error, null);
	assert.deepEqual(dry.counts, [{ applied: 2, skipped: 1 }, { applied: 3, skipped: 0 }]);
	assert.deepEqual(m.channels.map((c) => c.squelch), [0, 0, 0], "a dry run changes nothing");
	runBulk(m.channels, picks);
	assert.deepEqual(m.channels.map((c) => c.squelch), [5, 5, 0], "the DMR channel keeps its own");
	assert.deepEqual(m.channels.map((c) => c.allSkip), [true, true, true]);
	assert.deepEqual(m.channels.map((c) => c.name), ["FM 1", "FM 2", "DMR 1"], "fields not picked stay");
});

test("a mode picked in the same bulk edit decides which of the later fields apply", () => {
	const m = codeplug();
	const groups = groupsFor(m, m.channels);
	const picks = [{ field: fieldOf(groups, "mode"), value: "dmr" }, { field: fieldOf(groups, "colorCode"), value: 7 },
		{ field: fieldOf(groups, "squelch"), value: 3 }];
	const { counts } = runBulk(m.channels, picks, { dry: true });
	assert.deepEqual(counts, [{ applied: 3, skipped: 0 }, { applied: 3, skipped: 0 }, { applied: 0, skipped: 3 }]);
	runBulk(m.channels, picks);
	assert.ok(m.channels.every((c) => c.mode === "dmr" && c.colorCode === 7));
});

test("transmit fields skip receive-only channels; an RX frequency alone keeps simplex channels simplex", () => {
	const m = codeplug();
	m.channels[1].rxOnly = true;
	const groups = groupsFor(m, m.channels);
	const { counts } = runBulk(m.channels, [{ field: fieldOf(groups, "txTone"), value: "100.0" }], { dry: true });
	assert.deepEqual(counts, [{ applied: 1, skipped: 2 }], "an RX only FM channel and a DMR channel");
	runBulk(m.channels, [{ field: fieldOf(groups, "rxHz"), value: "145.500" }]);
	assert.deepEqual(m.channels.map((c) => [c.rxHz, c.txHz]), [[145500000, 145500000], [145500000, 145500000], [145500000, 446000000]]);
});

test("a value a channel refuses is an error before anything changes", () => {
	const m = codeplug();
	const groups = groupsFor(m, m.channels);
	const { error } = runBulk(m.channels, [{ field: fieldOf(groups, "rxHz"), value: "nonsense" }], { dry: true });
	assert.match(error, /^editor\.col\.rx: /);
	assert.equal(m.channels[0].rxHz, 146520000);
});

test("adding to a full zone names the zone and counts the channels not added", () => {
	const m = codeplug();
	const filler = Array.from({ length: LIMITS.zoneChannels - 1 }, (_, i) => newChannel({ name: `F${i}` }));
	const zone = { name: "Home", channels: [...filler, m.channels[0]] };
	const other = { name: "Away", channels: [m.channels[2]] };
	m.zones.push(zone, other);
	const plan = zonePlan(m.channels, { join: zone, leave: other });
	assert.deepEqual({ adds: plan.join.adds, already: plan.join.already, full: plan.join.full }, { adds: 0, already: 1, full: 2 });
	assert.deepEqual({ removes: plan.leave.removes, absent: plan.leave.absent }, { removes: 1, absent: 2 });
	zone.channels.pop();
	zone.channels.pop();
	const room = zonePlan(m.channels, { join: zone });
	assert.deepEqual([room.join.adds, room.join.full], [2, 1]);
	zoneApply(m.channels, { join: zone, leave: other });
	assert.equal(zone.channels.length, LIMITS.zoneChannels, "never past the limit");
	assert.deepEqual(zone.channels.slice(-2), [m.channels[0], m.channels[1]]);
	assert.deepEqual(other.channels, []);
});

test("contacts keep the table's columns as their bulk fields", () => {
	const m = empty();
	m.contacts.push(newContact({ name: "A", id: 1 }), newContact({ name: "B", id: 2 }));
	numberAll(m);
	const groups = columnBulkGroups(bulkColumns("contacts", m, t), m.contacts);
	assert.deepEqual(groups[0].fields.map((f) => f.key), bulkColumns("contacts", m, t).map((c) => c.key));
	runBulk(m.contacts, [{ field: fieldOf(groups, "type"), value: "private" }]);
	assert.deepEqual(m.contacts.map((c) => c.type), ["private", "private"]);
	assert.ok(columns("contacts", m, t).length > groups[0].fields.length, "the name and number are not offered");
});

// The dialog as app.js runs it: one change in the history, which one Undo takes back
function openBulk(m, rows, history) {
	const groups = groupsFor(m, rows);
	let applied = 0;
	bulkDialog("Bulk", groups, rows, t, {
		zones: m.zones,
		onApply: (picks, zones) => {
			const { error } = runBulk(rows, picks, { dry: true });
			if (error) return error;
			history.record(m, "bulk");
			runBulk(rows, picks);
			zoneApply(rows, zones);
			applied++;
			return null;
		},
	});
	const dlg = document.body.children.at(-1);
	const row = (label) => dlg.find((e) => String(e.className).includes("bulk-row") && e.find((l) => l.tagName === "LABEL")?.textContent === label);
	const apply = dlg.find((e) => e.tagName === "BUTTON" && e.textContent === "editor.apply");
	return { dlg, row, apply, applied: () => applied };
}

test("the dialog: a field changes only once ticked, says what it skips, and one Undo reverses the whole change", () => {
	const m = codeplug();
	const history = new History();
	const d = openBulk(m, m.channels, history);
	assert.ok(d.apply.disabled, "nothing ticked: nothing to apply");
	const sq = d.row("editor.col.squelch");
	const select = sq.find((e) => e.tagName === "SELECT");
	select.selectedIndex = 7;	// squelch 6 (after Radio Default and Always open)
	select.dispatch("change");
	const box = sq.find((e) => e.tagName === "INPUT" && e.attrs.type === "checkbox");
	assert.ok(box.checked, "picking a value ticks the field");
	const status = sq.find((e) => String(e.className).includes("bulk-status"));
	assert.ok(!status.hidden);
	assert.equal(status.textContent, `editor.bulk.skips ${JSON.stringify({ n: 1, of: 3 })}`);
	assert.ok(!d.apply.disabled);
	d.apply.click();
	assert.equal(d.applied(), 1);
	assert.ok(!d.dlg.open, "the dialog closes");
	assert.deepEqual(m.channels.map((c) => c.squelch), [6, 6, 0]);
	history.undo(m);
	assert.deepEqual(m.channels.map((c) => c.squelch), [0, 0, 0], "one Undo");
});

test("the dialog refuses a bad value and names the field", () => {
	const m = codeplug();
	const d = openBulk(m, m.channels, new History());
	const rx = d.row("editor.col.rx");
	const input = rx.find((e) => e.tagName === "INPUT" && e.attrs.type === "text");
	input.value = "abc";
	input.dispatch("input");
	assert.ok(d.apply.disabled);
	const err = d.dlg.find((e) => String(e.className) === "notice bad");
	assert.ok(!err.hidden && err.textContent.startsWith("editor.col.rx: "));
	d.dlg.close();
});

// ---- the grid's selection, on a bare Grid: the rows shown, without drawing the table
function bareGrid(n) {
	const rows = Array.from({ length: n }, (_, i) => ({ name: `R${i}` }));
	let picked = null;
	const g = Object.assign(Object.create(Grid.prototype), {
		rows, view: rows, selected: new Set(), anchor: null, kb: null, focus: { row: 0, col: 0 },
		columns: [{ key: "name", type: "text", get: (r) => r.name }],
		table: { querySelectorAll: () => [], querySelector: () => null },
		onSelect: (s) => (picked = s), moveTo() {},
	});
	return { g, rows, picked: () => picked.map((r) => r.name) };
}
const keyOn = (g, i, key, extra = {}) => g.key({ key, shiftKey: false, preventDefault() {}, ...extra,
	target: { closest: (sel) => (sel === "input, select" ? null : { dataset: { col: "0" }, parentNode: { dataset: { i: String(i) } } }) } });

test("Shift-click selects the range from the last row clicked; Ctrl-click toggles one row", () => {
	const { g, rows, picked } = bareGrid(8);
	assert.equal(g.selectRange(3), false, "no row clicked yet: no range");
	g.toggleRow(2);
	g.selectRange(5);
	assert.deepEqual(picked(), ["R2", "R3", "R4", "R5"]);
	g.toggleRow(3);
	assert.deepEqual(picked(), ["R2", "R4", "R5"], "Ctrl-click takes one away");
	g.selectRange(0);
	assert.deepEqual(picked(), ["R0", "R1", "R2", "R3", "R4", "R5"], "a range backwards from the new anchor");
	g.selectRange(1, false);
	assert.deepEqual(picked(), ["R2", "R3", "R4", "R5"], "a Shift-click that clears its box clears the range");
	// the range is over the rows shown: a filtered view skips the rows it hides
	g.view = rows.filter((_, i) => i % 2 === 0);
	g.selected = new Set();
	g.toggleRow(0);
	g.selectRange(2);
	assert.deepEqual(picked(), ["R0", "R2", "R4"]);
});

test("Shift with Up or Down extends the selection and shrinks it again", () => {
	const { g, picked } = bareGrid(6);
	keyOn(g, 2, "ArrowDown", { shiftKey: true });
	assert.deepEqual(picked(), ["R2", "R3"]);
	keyOn(g, 3, "ArrowDown", { shiftKey: true });
	assert.deepEqual(picked(), ["R2", "R3", "R4"]);
	keyOn(g, 4, "ArrowUp", { shiftKey: true });
	assert.deepEqual(picked(), ["R2", "R3"], "back up: the range shrinks");
	keyOn(g, 3, "ArrowUp", { shiftKey: true });
	keyOn(g, 2, "ArrowUp", { shiftKey: true });
	assert.deepEqual(picked(), ["R1", "R2"], "past the start: the other way");
	keyOn(g, 1, "ArrowDown");
	keyOn(g, 2, "ArrowDown", { shiftKey: true });
	assert.deepEqual(picked(), ["R1", "R2", "R3"], "a new range keeps the rows selected before");
});

test("the dialog: rows that differ show Mixed, and a group that applies to no row is folded until a Mode makes it apply", () => {
	const m = codeplug();
	const d = openBulk(m, m.channels, new History());
	const mode = d.row("editor.col.mode");
	const select = mode.find((e) => e.tagName === "SELECT");
	const box = mode.find((e) => e.tagName === "INPUT" && e.attrs.type === "checkbox");
	assert.equal(select.children[select.selectedIndex].textContent, "editor.bulk.mixed", "FM and DMR rows: Mixed, not FM");
	const folded = d.dlg.all((e) => e.tagName === "DETAILS");
	assert.ok(folded.length >= 1 && folded.every((x) => !x.open), "the other modes' fields start folded");
	const p25 = select.children.findIndex((o) => o.textContent === "P25");
	assert.ok(p25 > 0, "P25 offered");
	select.selectedIndex = p25;
	select.dispatch("change");
	assert.ok(box.checked, "a value picked ticks the box");
	assert.ok(folded.some((x) => x.open && x.find((l) => l.tagName === "LABEL" && /\(P25\)$/.test(l.textContent))), "P25's fields open");
	select.selectedIndex = 0;
	select.dispatch("change");
	assert.ok(!box.checked, "Mixed again clears the box");
	assert.equal(d.dlg.find((e) => String(e.className).includes("bulk-summary")).textContent, "editor.bulk.nothing");
	d.dlg.close();
});

test("the dialog: a field that applies to none of the rows shows its first choice, not Mixed", () => {
	const m = codeplug();
	const fm = m.channels.slice(0, 2);
	const d = openBulk(m, fm, new History());
	const ts = d.row("editor.col.ts").find((e) => e.tagName === "SELECT");
	assert.notEqual(ts.children[ts.selectedIndex].textContent, "editor.bulk.mixed");
	d.dlg.close();
});
