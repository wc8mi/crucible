// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Reordering rows in the Codeplug Editor (Regula u38): a block moves up and down as one, references follow, one Undo
// step brings the old order back, drag and Alt+arrows are refused while a sort or the filter is on, and Alt+Up and
// Alt+Down reach the move. The grid runs against a small stand-in for the DOM. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

// ---- just enough DOM for dom.js h() and the grid's render()
class El {
	constructor(tag) {
		this.tagName = String(tag).toUpperCase();
		this.children = [];
		this.attrs = {};
		this.listeners = {};
		this.dataset = {};
		this.style = {};
		this.className = "";
		const cls = new Set();
		this.classList = { add: (...c) => c.forEach((x) => cls.add(x)), remove: (...c) => c.forEach((x) => cls.delete(x)),
			toggle: (c, on) => ((on ?? !cls.has(c)) ? cls.add(c) : cls.delete(c)), contains: (c) => cls.has(c) };
	}
	append(...cs) { for (const c of cs) this.children.push(c); }
	prepend(...cs) { this.children.unshift(...cs); }
	replaceChildren(...cs) { this.children = []; this.append(...cs); }
	setAttribute(k, v) { this.attrs[k] = String(v); }
	getAttribute(k) { return this.attrs[k] ?? null; }
	removeAttribute(k) { delete this.attrs[k]; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	removeEventListener() {}
	querySelector() { return null; }
	querySelectorAll() { return []; }
	closest() { return null; }
	focus() {}
	scrollIntoView() {}
	remove() {}
	getBoundingClientRect() { return { top: 0, bottom: 0, left: 0, right: 0, height: 0, width: 0 }; }
	get tBodies() { return []; }
	get tHead() { return null; }
	get rows() { return []; }
	set textContent(v) { this.children = [String(v)]; }
	get textContent() { return this.children.map((c) => (c instanceof El ? c.textContent : String(c))).join(""); }
}
globalThis.Node = El;
globalThis.document = {
	body: new El("body"),
	createElement: (t) => new El(t),
	createElementNS: (_, t) => new El(t),
	createTextNode: (s) => String(s),
	addEventListener() {},
	removeEventListener() {},
	hasFocus: () => false,
	getElementById: () => null,
	querySelector: () => null,
	querySelectorAll: () => [],
	documentElement: { lang: "en", dataset: {} },
};
document.body.dataset = {};

const { Grid } = await import("../static/js/editor/grid.js");
const { moveRecords, dropIndex, stepIndex, positionIndex } = await import("../static/js/codeplug/order.js");
const { History } = await import("../static/js/editor/undo.js");

const t = (k, v) => (v ? `${k} ${JSON.stringify(v)}` : k);

function model() {
	const channels = [1, 2, 3, 4, 5].map((n) => ({ number: n, name: `C${n}` }));
	const zone = { name: "Z", channels: [channels[0], channels[3]] };
	return { channels, zones: [zone], contacts: [], rxLists: [], dtmfContacts: [], aprs: [], systems: [], vfo: [], general: {}, modeSettings: {} };
}
const names = (rows) => [...rows].sort((a, b) => a.number - b.number).map((r) => r.name);

test("a block moves up and down one place as one, and stays at the ends", () => {
	const m = model();
	const [c1, , c3, c4] = m.channels;
	moveRecords(m.channels, [c3, c4], stepIndex(m.channels, [c3, c4], -1));
	assert.deepEqual(names(m.channels), ["C1", "C3", "C4", "C2", "C5"]);
	moveRecords(m.channels, [c3, c4], stepIndex(m.channels, [c3, c4], 1));
	moveRecords(m.channels, [c3, c4], stepIndex(m.channels, [c3, c4], 1));
	assert.deepEqual(names(m.channels), ["C1", "C2", "C5", "C3", "C4"]);
	assert.equal(moveRecords(m.channels, [c3, c4], stepIndex(m.channels, [c3, c4], 1)), false, "already at the end");
	assert.equal(moveRecords(m.channels, [c1], stepIndex(m.channels, [c1], -1)), false, "already at the top");
	assert.deepEqual(m.channels.map((c) => c.number), [1, 2, 3, 4, 5], "numbers kept");
});

test("a scattered selection closes up around its first row", () => {
	const m = model();
	const [c1, , c3, , c5] = m.channels;
	moveRecords(m.channels, [c1, c3, c5], stepIndex(m.channels, [c1, c3, c5], 1));
	assert.deepEqual(names(m.channels), ["C2", "C1", "C3", "C5", "C4"]);
});

test("a drop keeps references: a zone still holds the same channels after they renumber", () => {
	const m = model();
	const [c1, , , c4] = m.channels;
	moveRecords(m.channels, [c1], dropIndex(m.channels, [c1], c4, true));
	assert.deepEqual(names(m.channels), ["C2", "C3", "C4", "C1", "C5"]);
	assert.equal(c1.number, 4);
	assert.deepEqual(m.zones[0].channels, [c1, c4], "the zone holds the same records, in its own order");
	assert.deepEqual(m.zones[0].channels.map((c) => c.number), [4, 3]);
});

test("one Undo brings back the order and the numbers of a block drop", () => {
	const m = model();
	const h = new History();
	const before = names(m.channels);
	const [c1, c2, , , c5] = m.channels;
	h.record(m, "Move");
	moveRecords(m.channels, [c1, c2], dropIndex(m.channels, [c1, c2], c5, true));
	assert.deepEqual(names(m.channels), ["C3", "C4", "C5", "C1", "C2"]);
	assert.notEqual(h.undo(m), null);
	assert.deepEqual(names(m.channels), before);
	assert.deepEqual(m.zones[0].channels.map((c) => c.name), ["C1", "C4"]);
	assert.equal(h.undo(m), null, "one step only");
});

test("Move to puts the block at a number; a zone moves to a position", () => {
	const m = model();
	const [c1, c2] = m.channels;
	moveRecords(m.channels, [c1, c2], positionIndex(m.channels, [c1, c2], 4));
	assert.equal(c1.number, 4);
	assert.equal(c2.number, 5);
	const zones = ["A", "B", "C"].map((name) => ({ name, channels: [] }));
	moveRecords(zones, [zones[2]], positionIndex(zones, [zones[2]], 1, { numbered: false }), { numbered: false });
	assert.deepEqual(zones.map((z) => z.name), ["C", "A", "B"]);
});

function grid(rows, opts = {}) {
	const calls = { drop: [], step: [] };
	const g = new Grid({
		columns: [{ key: "name", label: "Name", get: (r) => r.name }], rows, t,
		onChange: () => null, onSelect: () => {}, onDrop: (...a) => calls.drop.push(a), onStep: (d) => calls.step.push(d), ...opts,
	});
	return { g, calls };
}
const alt = (key) => ({ key, altKey: true, target: new El("td"), preventDefault() { this.prevented = true; } });

test("Alt+Up and Alt+Down call the move one place", () => {
	const { g, calls } = grid(model().channels);
	g.key(alt("ArrowUp"));
	g.key(alt("ArrowDown"));
	assert.deepEqual(calls.step, [-1, 1]);
});

test("a sort or the filter turns drag and Alt+arrows off", () => {
	const rows = model().channels;
	const { g, calls } = grid(rows);
	assert.equal(g.reordered(), false);
	g.sort = { key: "name", dir: -1 };
	assert.equal(g.reordered(), true);
	const e = alt("ArrowUp");
	g.key(e);
	assert.equal(e.prevented, true, "the key is still taken, so the page doesn't scroll");
	assert.deepEqual(calls.step, []);
	let started = false;
	g.dragStart = () => (started = true);
	g.press({ button: 0, clientX: 0, clientY: 0, pointerId: 1, preventDefault() {} }, rows[0], new El("button"));
	assert.equal(started, false, "no drag while sorted");
	g.sort = null;
	g.filter = "C2";
	assert.equal(g.reordered(), true);
	g.key(alt("ArrowDown"));
	assert.deepEqual(calls.step, []);
});

test("the handle says why drag is off", () => {
	const { g } = grid(model().channels);
	const on = g.handle(g.rows[0]);
	assert.equal(on.getAttribute("aria-disabled"), null);
	assert.equal(on.getAttribute("title"), "editor.drag.handle");
	g.filter = "C";
	const off = g.handle(g.rows[0]);
	assert.equal(off.getAttribute("aria-disabled"), "true");
	assert.equal(off.getAttribute("title"), "editor.drag.off");
});

test("a drag carries the selection when its row is in it, else the row alone", () => {
	const rows = model().channels;
	const { g } = grid(rows);
	g.selected = new Set([rows[3], rows[1]]);
	assert.deepEqual(g.dragged(rows[3]).map((r) => r.name), ["C2", "C4"]);
	assert.deepEqual(g.dragged(rows[0]).map((r) => r.name), ["C1"]);
});

test("a drop ends in onDrop with the rows, the target and the side", () => {
	const rows = model().channels;
	const { g, calls } = grid(rows);
	const d = { items: [rows[0]], ghost: new El("div"), target: rows[3], after: true, mark: null, timer: null };
	g.dragEnd(d, true);
	assert.deepEqual(calls.drop, [[[rows[0]], rows[3], true]]);
	g.dragEnd({ ...d, ghost: new El("div") }, false);
	assert.equal(calls.drop.length, 1, "Escape or a cancel drops nothing");
});
