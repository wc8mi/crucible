// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Transmit power tuning in the Codeplug Editor: the link's PATUNE calls (flasher/link.js) against a simulated radio
// (codeplug/fakepatune.js) that refuses any request over 64 bytes, the dialog's checks (editor/patune.js), and the
// dialog itself: nothing before the warnings are accepted, a review of every change before a store, its own
// confirmation for back to factory. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

// ---- just enough DOM for dom.js h() and the dialog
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
		this.dataset = {};
		this.classList = { add() {}, remove() {}, contains: () => false, toggle() {} };
	}
	append(...cs) { for (const c of cs) this.children.push(c instanceof El ? c : { text: String(c) }); }
	prepend(...cs) { this.children.unshift(...cs); }
	replaceChildren(...cs) { this.children = []; this.append(...cs.filter((c) => c != null)); }
	setAttribute(k, v) {
		this.attrs[k] = v;
		if (k === "value") this.value = v;
		if (k === "id") this.id = v;
		if (k === "disabled") this.disabled = true;
	}
	getAttribute(k) { return this.attrs[k] ?? null; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	dispatch(ev) { for (const f of this.listeners[ev] || []) f({ target: this, preventDefault() {} }); }
	click() { if (!this.disabled) this.dispatch("click"); }
	focus() {}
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

const { Link, LinkError } = await import("../static/js/flasher/link.js");
const { FakeCpsRadio } = await import("../static/js/codeplug/fakecps.js");
const { FakePaTune, REQ_MAX } = await import("../static/js/codeplug/fakepatune.js");
const { patuneDialog, checkBand, scaleRow, changes } = await import("../static/js/editor/patune.js");

const t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);

function radio(opts = {}) {
	const pt = new FakePaTune(opts);
	const link = new Link(new FakeCpsRadio({ board: "Test", patune: pt }).stream(), { timeout: 200 });
	return { pt, link };
}

async function readAll(link, info) {
	const out = [];
	for (let b = 0; b < info.bands.length; b++) out.push(await link.patuneGet(b, info.rows.length, info.bands[b].hz.length, info.levels));
	return out;
}

test("the link reads the description and a band's factory, own and level values", async () => {
	const { link } = radio({ ignored: [0] });
	const info = await link.patuneInfo();
	assert.deepEqual(info.rows, ["5 W", "10 W", "25 W", "40 W"]);
	assert.equal(info.levels, 6);
	assert.equal(info.unit, "drive step");
	assert.deepEqual(info.bands.map((b) => [b.name, b.hz.length, b.min, b.max, b.ignored]), [["VHF", 5, 55, 218, true], ["UHF", 9, 28, 218, false]]);
	const uhf = await link.patuneGet(1, 4, 9, 6);
	assert.deepEqual(uhf.factory[2].slice(4, 6), [93, 101]);
	assert.ok(uhf.own.every((r) => r.every((v) => v === null)), "no own values yet");
	assert.equal(uhf.levels.length, 6);
	assert.ok(uhf.levels.every((r) => r.length === 9 && r.every((v) => v > 0)));
});

test("a radio without power tuning answers none, not an error", async () => {
	const link = new Link(new FakeCpsRadio({ board: "Test" }).stream(), { timeout: 200 });
	assert.equal(await link.patuneInfo(), null);
});

test("a band is stored a row at a time, every request within the 64-byte limit, then read back", async () => {
	const { pt, link } = radio();
	const own = [Array(9).fill(null), Array(9).fill(null), Array(9).fill(null), Array(9).fill(null)];
	own[2][4] = 84;
	own[2][5] = 92;
	await link.patuneSet(1, own);
	assert.ok(pt.requests.every((n) => n <= REQ_MAX), `request lengths ${pt.requests}`);
	assert.equal(pt.commits, 1);
	const uhf = await link.patuneGet(1, 4, 9, 6);
	assert.deepEqual(uhf.own[2].slice(3, 7), [null, 84, 92, null]);
	assert.equal(uhf.factory[2][4], 93, "the factory value stays");
	await link.patuneClear();
	assert.ok((await link.patuneGet(1, 4, 9, 6)).own.every((r) => r.every((v) => v === null)));
});

test("the radio's refusals come back as LinkError status 2 (values) and 7 (transmitting); nothing stored", async () => {
	const { pt, link } = radio();
	const own = Array.from({ length: 4 }, () => Array(9).fill(null));
	own[0][0] = 300;
	await assert.rejects(link.patuneSet(1, own), (e) => e instanceof LinkError && e.status === 2);
	own[0][0] = null;
	own[1][0] = 30;	// under the 5 W row's factory 42: rows no longer rise
	await assert.rejects(link.patuneSet(1, own), (e) => e instanceof LinkError && e.status === 2);
	own[1][0] = null;
	own[3][0] = 100;
	pt.transmitting = true;
	await assert.rejects(link.patuneSet(1, own), (e) => e instanceof LinkError && e.status === 7);
	await assert.rejects(link.patuneClear(), (e) => e instanceof LinkError && e.status === 7);
	assert.equal(pt.commits, 0);
	// a request over the limit is refused by the radio, as the real one refuses it
	await assert.rejects(link.request(0x29, new Uint8Array(REQ_MAX + 1)), (e) => e instanceof LinkError && e.status === 6);
});

test("the dialog's checks: range, rising rows with factory values where none is given, a scaled row", () => {
	const band = { hz: [1, 2], min: 28, max: 218 };
	const factory = [[40, 50], [60, 70]];
	assert.equal(checkBand(band, factory, [[null, null], [null, null]]).size, 0);
	assert.deepEqual([...checkBand(band, factory, [[20, null], [null, null]])], [["0,0", "range"]]);
	assert.deepEqual([...checkBand(band, factory, [[null, 80], [null, null]])], [["1,1", "order"]]);
	assert.deepEqual([...checkBand(band, factory, [[NaN, null], [null, null]])], [["0,0", "range"]]);
	assert.deepEqual(scaleRow(band, [40, 50, 200], 90), [36, 45, 180]);
	assert.deepEqual(scaleRow(band, [40, 50, 200], 100), [null, null, null], "100 % is the factory value");
	assert.deepEqual(scaleRow(band, [30, 200], 50), [28, 100], "kept in range");
	assert.deepEqual(scaleRow(band, [40, 200], 150), [60, 218]);
	assert.deepEqual(changes([[[null, 1]]], [[[5, 1]]]), [{ band: 0, row: 0, point: 0, from: null, to: 5 }]);
});

const find = (dlg, pick) => dlg.find(pick);
const buttonNamed = (dlg, key) => dlg.find((e) => e.tagName === "BUTTON" && e.textContent.startsWith(key));
const tick = async () => { for (let i = 0; i < 20; i++) await new Promise((r) => setTimeout(r, 0)); };

// The dialog on a simulated radio; before(link) runs first (own values already stored)
async function open(before = async () => {}) {
	const { pt, link } = radio();
	await before(link);
	const info = await link.patuneInfo();
	const data = await readAll(link, info);
	const calls = [];
	const dlg = patuneDialog({ info, data, t, reload: () => readAll(link, info),
		store: (b, own) => (calls.push(["store", b, own.map((r) => [...r])]), link.patuneSet(b, own)),
		clear: () => (calls.push(["clear"]), link.patuneClear()),
		error: (e) => `refused ${e.status}` });
	return { pt, link, info, dlg, calls };
}

test("the dialog shows the warnings first: nothing to edit until they are accepted", async () => {
	const { dlg } = await open();
	assert.ok(dlg.open);
	for (const k of ["warn_damage", "warn_license", "warn_warranty", "warn_meter"]) assert.ok(dlg.textContent.includes(`editor.patune.${k}`), k);
	assert.equal(find(dlg, (e) => e.className === "patune-in"), null, "no table yet");
	const go = buttonNamed(dlg, "editor.patune.continue");
	assert.ok(go.disabled);
	const ok = find(dlg, (e) => e.tagName === "INPUT" && e.attrs.type === "checkbox");
	ok.checked = true;
	ok.dispatch("change");
	assert.ok(!go.disabled);
	go.click();
	assert.ok(find(dlg, (e) => e.className === "patune-in"), "the table");
});

function accept(dlg) {
	const ok = find(dlg, (e) => e.tagName === "INPUT" && e.attrs.type === "checkbox");
	ok.checked = true;
	ok.dispatch("change");
	buttonNamed(dlg, "editor.patune.continue").click();
}

const cell = (dlg, band, r, i) => find(dlg, (e) => e.id === `patune-${band}-${r}-${i}`);

test("a changed value is reviewed, then the whole band is stored; the table shows the radio's values after", async () => {
	const { pt, dlg, calls } = await open();
	accept(dlg);
	// the first band shown is VHF (no own values anywhere): go to UHF
	find(dlg, (e) => e.attrs.role === "tab" && e.textContent.startsWith("UHF")).click();
	const c = cell(dlg, 1, 2, 4);
	assert.equal(c.attrs.placeholder, undefined, "an empty box is empty: no factory value that looks typed in");
	assert.ok(dlg.textContent.includes('editor.patune.factory_n {"n":93}'), "and is shown under the box");
	c.value = "84";
	c.dispatch("input");
	const review = buttonNamed(dlg, "editor.patune.review");
	assert.ok(review.textContent.includes('"n":1'));
	assert.ok(!review.disabled);
	review.click();
	assert.ok(dlg.textContent.includes("editor.patune.review_warn"));
	assert.match(dlg.textContent, /editor\.patune\.change \{"band":"UHF","mhz":"440\.0","row":"25 W","from":"editor\.patune\.factory_v \{\\"n\\":93\}","to":"84"\}/);
	assert.equal(calls.length, 0, "nothing stored before Store");
	buttonNamed(dlg, "editor.patune.store").click();
	await tick();
	assert.equal(calls.length, 1);
	assert.equal(calls[0][1], 1);
	assert.equal(calls[0][2][2][4], 84);
	assert.equal(calls[0][2][0][0], null, "the factory value elsewhere");
	assert.equal(pt.bands[1].own[2][4], 84);
	assert.ok(dlg.textContent.includes("editor.patune.stored"));
	assert.equal(cell(dlg, 1, 2, 4).value, "84", "read back from the radio");
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled, "nothing left to store");
});

test("a value out of range or rows that don't rise can't be reviewed", async () => {
	const { dlg } = await open();
	accept(dlg);
	const c = cell(dlg, 0, 0, 0);
	c.value = "300";
	c.dispatch("input");
	assert.ok(dlg.textContent.includes("editor.patune.bad_range"));
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled);
	const c2 = cell(dlg, 0, 0, 0);
	c2.value = "70";	// above the 10 W row's 64
	c2.dispatch("input");
	assert.ok(dlg.textContent.includes("editor.patune.bad_order"));
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled);
	const c3 = cell(dlg, 0, 0, 0);
	c3.value = "";
	c3.dispatch("input");
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled, "back to factory: no change");
});

test("the radio's refusal is shown and the table keeps the person's edits", async () => {
	const { pt, dlg } = await open();
	accept(dlg);
	const c = cell(dlg, 0, 3, 0);
	c.value = "100";
	c.dispatch("input");
	pt.transmitting = true;
	buttonNamed(dlg, "editor.patune.review").click();
	buttonNamed(dlg, "editor.patune.store").click();
	await tick();
	assert.ok(dlg.textContent.includes("refused 7"));
	assert.equal(cell(dlg, 0, 3, 0).value, "100");
	assert.equal(pt.commits, 0);
});

test("the scale helper sets a row to a percentage of its factory values", async () => {
	const { dlg } = await open();
	accept(dlg);
	const row = find(dlg, (e) => e.id === "patune-scale-row");
	row.value = "3";
	find(dlg, (e) => e.id === "patune-scale-pct").value = "90";
	buttonNamed(dlg, "editor.apply").click();
	assert.equal(cell(dlg, 0, 3, 0).value, "81", "90 % of the 40 W row's 90");
	assert.equal(cell(dlg, 0, 2, 0).value, "", "other rows stay");
});

test("back to factory has its own confirmation and removes every own value", async () => {
	const own = Array.from({ length: 4 }, () => Array(9).fill(null));
	own[3][8] = 140;
	const { pt, dlg, calls } = await open((link) => link.patuneSet(1, own));
	accept(dlg);
	assert.ok(dlg.textContent.includes("editor.patune.state_own"));
	assert.equal(cell(dlg, 1, 3, 8).value, "140", "the band with own values is shown first");
	buttonNamed(dlg, "editor.patune.all_factory").click();
	assert.ok(dlg.textContent.includes("editor.patune.clear_text"));
	assert.equal(pt.clears, 0, "nothing removed before the confirmation");
	buttonNamed(dlg, "editor.patune.all_factory").click();
	await tick();
	assert.deepEqual(calls, [["clear"]]);
	assert.equal(pt.clears, 1);
	assert.ok(dlg.textContent.includes("editor.patune.cleared"));
	assert.equal(cell(dlg, 1, 3, 8).value, "");
	assert.ok(buttonNamed(dlg, "editor.patune.all_factory").disabled, "nothing left to remove");
});

test("without own values, back to factory is not offered", async () => {
	const { dlg } = await open();
	accept(dlg);
	assert.ok(buttonNamed(dlg, "editor.patune.all_factory").disabled);
});
