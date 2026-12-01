// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's table filters (grid.js, filters.js): text in every column or one, the Channels Mode and Zone
// filters, how they combine, the count they give, and that select-all and the selection keep to the rows shown.
// Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

// ---- just enough DOM for dom.js h() and Grid.render()
class El {
	constructor(tag) {
		this.tagName = tag.toUpperCase();
		this.children = [];
		this.attrs = {};
		this.listeners = {};
		this.classList = { toggle() {}, add() {} };
		this.checked = false;
		this.dataset = {};
	}
	append(...cs) { for (const c of cs) if (c != null) this.children.push(c instanceof El ? c : { text: String(c) }); }
	replaceChildren(...cs) { this.children = []; this.append(...cs); }
	setAttribute(k, v) { this.attrs[k] = v; }
	getAttribute(k) { return this.attrs[k] ?? null; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	dispatch(ev) { for (const f of this.listeners[ev] || []) f({ target: this, preventDefault() {} }); }
	querySelector() { return null; }
	find(pick) {
		for (const c of this.children) {
			if (!(c instanceof El)) continue;
			if (pick(c)) return c;
			const deeper = c.find(pick);
			if (deeper) return deeper;
		}
		return null;
	}
}
globalThis.Node = El;
globalThis.document = { createElement: (t) => new El(t), createElementNS: (ns, t) => new El(t), body: new El("body"), getElementById: () => null, hasFocus: () => false };

const { Grid } = await import("../static/js/editor/grid.js");
const { columns } = await import("../static/js/editor/views.js");
const { modeChoices, modeWhere, zoneWhere } = await import("../static/js/editor/filters.js");
const { empty, newChannel, numberAll } = await import("../static/js/codeplug/model.js");

const t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);

// Six channels, two zones: Local holds the two FM repeaters and DMR Home, Hotspot holds DMR Hotspot; "FM Simplex"
// and "DMR Spare" are in no zone
function setup() {
	const m = empty();
	const ch = (name, mode, rxHz) => newChannel({ name, mode, rxHz, txHz: rxHz });
	m.channels.push(ch("FM Rptr A", "fm", 146940000), ch("FM Rptr B", "fm", 147000000), ch("FM Simplex", "fm", 146520000),
		ch("DMR Home", "dmr", 441000000), ch("DMR Hotspot", "dmr", 438800000), ch("DMR Spare", "dmr", 433000000));
	numberAll(m);
	const by = (n) => m.channels.find((c) => c.name === n);
	m.zones.push({ name: "Local", channels: [by("FM Rptr A"), by("FM Rptr B"), by("DMR Home")] },
		{ name: "Hotspot", channels: [by("DMR Hotspot")] });
	const g = new Grid({ columns: columns("channels", m, t), rows: m.channels, t, onChange() {}, onSelect() {} });
	const mode = g.columns.find((c) => c.key === "mode");
	return { m, g, mode, by };
}
const names = (rows) => rows.map((r) => r.name);

test("no filter: every row, and filtering() is off", () => {
	const { g } = setup();
	assert.equal(g.filtering(), false);
	assert.equal(g.view.length, 6);
});

test("the text filter looks in every column, or in the one picked", () => {
	const { g } = setup();
	g.setFilter("dmr");
	// "dmr" is in three names and in three Mode cells: the same three rows
	assert.deepEqual(names(g.view), ["DMR Home", "DMR Hotspot", "DMR Spare"]);
	g.setFilter("146");
	assert.deepEqual(names(g.view), ["FM Rptr A", "FM Simplex"]);
	g.setFilter("146", "name");
	assert.deepEqual(names(g.view), [], "no name holds 146");
	g.setFilter("rptr", "name");
	assert.deepEqual(names(g.view), ["FM Rptr A", "FM Rptr B"]);
	// a column the table doesn't have looks in every column
	g.setFilter("146", "nope");
	assert.equal(g.column, "");
	assert.equal(g.view.length, 2);
});

test("Mode offers the column's modes and finds a channel's mode by its value", () => {
	const { g, mode } = setup();
	const choices = modeChoices(mode, g.rows, (c, r) => g.text(c, r));
	assert.deepEqual(choices.slice(0, 2), [["fm", "FM"], ["dmr", "DMR"]]);
	g.setWhere("mode", modeWhere(mode, "fm"));
	assert.deepEqual(names(g.view), ["FM Rptr A", "FM Rptr B", "FM Simplex"]);
	assert.equal(g.filtering(), true);
	g.setWhere("mode", modeWhere(mode, ""));
	assert.equal(g.view.length, 6, "Any mode takes the condition away");
	assert.equal(g.filtering(), false);
});

test("Mode also offers a mode a channel holds that the column doesn't", () => {
	const { g } = setup();
	const col = { options: () => [["fm", "FM"]], get: (r) => r.mode };
	const choices = modeChoices(col, g.rows, (c, r) => r.mode.toUpperCase());
	assert.deepEqual(choices, [["fm", "FM"], ["dmr", "DMR"]]);
});

test("Zone: one zone, or the channels in no zone", () => {
	const { m, g } = setup();
	g.setWhere("zone", zoneWhere(() => m.zones, m.zones[0]));
	assert.deepEqual(names(g.view), ["FM Rptr A", "FM Rptr B", "DMR Home"]);
	g.setWhere("zone", zoneWhere(() => m.zones, "none"));
	assert.deepEqual(names(g.view), ["FM Simplex", "DMR Spare"]);
	// read when the grid filters: a channel added to a zone leaves "in no zone" at the next redraw
	m.zones[1].channels.push(m.channels.find((c) => c.name === "DMR Spare"));
	g.render();
	assert.deepEqual(names(g.view), ["FM Simplex"]);
	assert.equal(zoneWhere(() => m.zones, ""), null);
});

test("filters combine: Mode, Zone and text together, and the count is shown of all", () => {
	const { m, g, mode } = setup();
	g.setWhere("mode", modeWhere(mode, "fm"));
	g.setWhere("zone", zoneWhere(() => m.zones, m.zones[0]));
	assert.deepEqual(names(g.view), ["FM Rptr A", "FM Rptr B"]);
	g.setFilter("b", "name");
	assert.deepEqual(names(g.view), ["FM Rptr B"]);
	// the count the page shows: rows shown of the table's rows
	assert.deepEqual([g.view.length, g.rows.length], [1, 6]);
	g.clearFilters();
	assert.equal(g.view.length, 6);
	assert.equal(g.filtering(), false);
});

test("filters and sort: the sort orders the filtered rows only", () => {
	const { g, mode } = setup();
	g.setWhere("mode", modeWhere(mode, "dmr"));
	g.sortBy("name");
	g.sortBy("name");	// descending
	assert.deepEqual(names(g.view), ["DMR Spare", "DMR Hotspot", "DMR Home"]);
	assert.deepEqual(names(g.filtered()), ["DMR Home", "DMR Hotspot", "DMR Spare"], "filtered() keeps the table's order");
});

// The header checkbox, as the user ticks it
function selectAll(g, on = true) {
	const box = g.table.find((e) => e.tagName === "INPUT" && e.attrs["aria-label"] === "editor.grid.select_all");
	box.checked = on;
	box.dispatch("change");
}

test("select-all selects the filtered rows only", () => {
	const { g, mode } = setup();
	g.setWhere("mode", modeWhere(mode, "fm"));
	selectAll(g);
	assert.deepEqual(names(g.selection()), ["FM Rptr A", "FM Rptr B", "FM Simplex"]);
	assert.deepEqual(names(g.targets()), ["FM Rptr A", "FM Rptr B", "FM Simplex"]);
	selectAll(g, false);
	assert.deepEqual(g.selection(), []);
});

test("a filter drops the rows it hides from the selection, so actions see shown rows only", () => {
	const { m, g, mode } = setup();
	selectAll(g);
	assert.equal(g.selection().length, 6);
	g.setWhere("zone", zoneWhere(() => m.zones, m.zones[0]));
	assert.deepEqual(names(g.selection()), ["FM Rptr A", "FM Rptr B", "DMR Home"]);
	// clearing the filter doesn't bring the hidden rows back into the selection
	g.clearFilters();
	assert.equal(g.selection().length, 3);
	// a row edited out of the filter leaves the selection with it
	g.setWhere("mode", modeWhere(mode, "fm"));
	assert.deepEqual(names(g.selection()), ["FM Rptr A", "FM Rptr B"]);
	g.rows.find((r) => r.name === "FM Rptr B").mode = "dmr";
	g.setRows(g.rows);
	assert.deepEqual(names(g.selection()), ["FM Rptr A"]);
});

test("takeDropped counts the selected rows a filter hid, once", () => {
	const { m, g } = setup();
	selectAll(g);
	g.setWhere("zone", zoneWhere(() => m.zones, m.zones[1]));
	assert.equal(g.takeDropped(), 5);
	assert.equal(g.takeDropped(), 0);
});

test("reordered() while a sort or a filter is on; clearView() takes both away", () => {
	const { g, mode } = setup();
	assert.equal(g.reordered(), false);
	g.sortBy("name");
	assert.equal(g.reordered(), true);
	g.sortBy("name");
	g.sortBy("name");
	assert.equal(g.reordered(), false);
	g.setWhere("mode", modeWhere(mode, "fm"));
	g.sortBy("name");
	assert.equal(g.reordered(), true);
	g.clearView();
	assert.equal(g.reordered(), false);
	assert.equal(g.view.length, 6);
});
