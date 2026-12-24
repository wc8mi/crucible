// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Transmit power tuning in the Codeplug Editor: the link's PATUNE calls (flasher/link.js) against a simulated radio
// (codeplug/fakepatune.js) that refuses any request over 64 bytes, the dialog's checks (editor/patune.js), and the
// dialog itself: nothing before the warnings are accepted, a review of every change before a store, its own
// confirmation for back to factory; a radio's values saved to a file and loaded back (only into the boxes), a file for
// another kind of radio refused, another radio's factory values asked about first. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { readdirSync, readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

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
	insertBefore(child, next) { this.children.splice(this.children.indexOf(next), 0, child); }
	replaceChildren(...cs) { this.children = []; this.append(...cs.filter((c) => c != null)); }
	setAttribute(k, v) {
		this.attrs[k] = v;
		if (k === "value") this.value = v;
		if (k === "id") this.id = v;
		if (k === "disabled") this.disabled = true;
	}
	getAttribute(k) { return this.attrs[k] ?? null; }
	removeAttribute(k) { delete this.attrs[k]; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	removeEventListener(ev, f) { this.listeners[ev] = (this.listeners[ev] || []).filter((listener) => listener !== f); }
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
const { FakePaTune, REQ_MAX, REFUSED_FIRST, UNUSED_ROWS } = await import("../static/js/codeplug/fakepatune.js");
const { patuneDialog, checkBand, scaleRow, changes, toFile, fromFile, fileName, FILE_FORMAT, rowUsed } = await import("../static/js/editor/patune.js");
const { nextDrive, isUncertainReading } = await import("../static/js/editor/pa_level_wizard.js");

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

test("the link reads which levels have a fixed drive; none when the radio lists none", async () => {
	assert.deepEqual((await radio({ fixed: [0, 1] }).link.patuneInfo()).fixed, [0, 1]);
	assert.deepEqual((await radio().link.patuneInfo()).fixed, []);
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
	const whys = (m) => [...m].map(([k, w]) => [k, w.why]);
	assert.deepEqual(whys(checkBand(band, factory, [[20, null], [null, null]])), [["0,0", "range"]]);
	assert.deepEqual(whys(checkBand(band, factory, [[null, 80], [null, null]])), [["1,1", "order"]]);
	assert.deepEqual(whys(checkBand(band, factory, [[NaN, null], [null, null]])), [["0,0", "range"]]);
	// the values that would pass: over the row above, under the row below
	assert.deepEqual(checkBand(band, factory, [[null, 80], [null, null]]).get("1,1"),
		{ why: "order", v: 70, factory: true, prev: 80, lo: 81, hi: 218 });
	assert.deepEqual(scaleRow(band, [40, 50, 200], 90), [36, 45, 180]);
	assert.deepEqual(scaleRow(band, [40, 50, 200], 100), [null, null, null], "100 % is the factory value");
	assert.deepEqual(scaleRow(band, [30, 200], 50), [28, 100], "kept in range");
});

test("the dialog's checks with a first-row minimum: factory values count, each refused cell says what passes", () => {
	// a two-row band whose first row must be 56 or more, as PATUNE INFO's first_min says
	const band = { hz: [1, 2, 3], min: 55, max: 218, first_min: 56 };
	const factory = [[53, 60, 56], [61, 70, 57]];
	const own = [[null, null, null], [null, null, null]];
	const bad = checkBand(band, factory, own);
	assert.deepEqual([...bad.keys()], ["0,0"], "only the factory 53; 56 under 57 passes");
	assert.deepEqual(bad.get("0,0"), { why: "first", v: 53, factory: true, prev: null, lo: 56, hi: 60 });
	own[0][0] = 56;
	assert.equal(checkBand(band, factory, own).size, 0, "an own value over it fixes the cell");
	own[0][0] = 55;	// in the band's range, still under the first row's minimum
	assert.deepEqual(checkBand(band, factory, own).get("0,0").factory, false);
	// no value fits when the row below leaves no room
	own[0][0] = null;
	own[1][2] = null;
	const tight = checkBand(band, [[50, 60, 56], [56, 70, 57]], own).get("0,0");
	assert.ok(tight.lo > tight.hi);
	// a missing factory value: the radio can't transmit there, so it refuses the band
	assert.equal(checkBand(band, [[60, null, 60], [70, 70, 70]], [[null, null, null], [null, null, null]]).get("0,1").why, "none");
	// without first_min (older firmware) the first row's minimum is min
	assert.equal(checkBand({ ...band, first_min: 0 }, [[55, 60, 56], [61, 70, 57]], own).size, 0);
	assert.deepEqual(scaleRow(band, [60, 80], 50, 0), [56, 56], "a scaled first row stays at first_min or more");
	assert.deepEqual(scaleRow(band, [40, 200], 150), [60, 218]);
	assert.deepEqual(changes([[[null, 1]]], [[[5, 1]]]), [{ band: 0, row: 0, point: 0, from: null, to: 5 }]);
});

const find = (dlg, pick) => dlg.find(pick);
const buttonNamed = (dlg, key) => dlg.find((e) => e.tagName === "BUTTON" && e.textContent.startsWith(key));
const tick = async () => { for (let i = 0; i < 20; i++) await new Promise((r) => setTimeout(r, 0)); };

// The dialog on a simulated radio; before(link) runs first (own values already stored)
const RADIO = { board: "RADIO-A", name: "Test Radio A", firmware: "v0.7.0" };

async function open(before = async () => {}, { radio: who = RADIO, fake = {}, factory } = {}) {
	const { pt, link } = radio({ ...fake, ...(factory ? { factory } : {}) });
	await before(link, pt);
	const info = await link.patuneInfo();
	const data = await readAll(link, info);
	const calls = [], files = [];
	const dlg = patuneDialog({ info, data, t, reload: () => readAll(link, info), radio: who,
		guide: {
			read: (point, hz) => link.patuneGuideRead(point, hz, info.levels),
			test: (point, hz, step, dmr) => link.patuneGuideTest(point, hz, step, dmr),
			store: (point, hz, steps) => link.patuneGuideSet(point, hz, steps),
		},
		levelGuide: info.levelGuide ? {
			read: (token) => link.patuneLevelInfo(token),
			trial: (...args) => link.patuneLevelTrial(...args),
			store: (...args) => link.patuneLevelStore(...args),
			readSlots: info.levelSlots ? () => link.patuneLevelSlots() : null,
			storeSlot: info.levelSlots ? (...args) => link.patuneLevelStoreSlot(...args) : null,
		} : null,
		download: (name, bytes, type) => files.push({ name, type, text: new TextDecoder().decode(bytes) }),
		store: (b, own) => (calls.push(["store", b, own.map((r) => [...r])]), link.patuneSet(b, own)),
		clear: () => (calls.push(["clear"]), link.patuneClear()),
		error: (e) => `refused ${e.status}` });
	return { pt, link, info, data, dlg, calls, files };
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
	assert.ok(find(dlg, (e) => e.id === "guide-factory-drive"), "guided calibration opens first");
	assert.equal(find(dlg, (e) => e.className === "patune-in"), null, "the table is under Advanced");
	buttonNamed(dlg, "editor.patune.advanced").click();
	assert.ok(find(dlg, (e) => e.className === "patune-in"), "the table");
});

function accept(dlg, advanced = true) {
	const ok = find(dlg, (e) => e.tagName === "INPUT" && e.attrs.type === "checkbox");
	ok.checked = true;
	ok.dispatch("change");
	buttonNamed(dlg, "editor.patune.continue").click();
	if (advanced && find(dlg, (e) => e.id === "guide-factory-band")) buttonNamed(dlg, "editor.patune.advanced").click();
}

const cell = (dlg, band, r, i) => find(dlg, (e) => e.id === `patune-${band}-${r}-${i}`);

test("the factory-point guide reviews, stores and restores a single adjustment", async () => {
	const { pt, link, info, dlg, calls } = await open();
	accept(dlg, false);
	const part = (id) => find(dlg, (e) => e.id === `guide-factory-${id}`);
	const select = (id, i) => {
		const el = part(id);
		el.value = String(i);
		el.dispatch("change");
	};
	select("band", 1);
	select("point", 4);
	select("row", 2);
	assert.equal(Number(part("drive").value), pt.bands[1].factory[2][4]);
	part("drive").value = "84";
	part("drive").dispatch("input");
	assert.equal(calls.length, 0);
	buttonNamed(dlg, "editor.patune.review").click();
	assert.match(dlg.textContent, /"row":"25 W"/);
	assert.equal(calls.length, 0);
	buttonNamed(dlg, "editor.patune.store").click();
	await tick();
	assert.equal(calls.length, 1);
	assert.equal(pt.bands[1].own[2][4], 84);
	assert.equal(pt.bands[1].factory[2][4], 93);
	assert.equal((await readAll(link, info))[1].own[2][3], null);
	assert.ok(info.bands[1].hz.includes(440e6));
	assert.equal(Number(part("drive").value), 84);
	buttonNamed(dlg, "editor.patune.guide_factory_reset").click();
	buttonNamed(dlg, "editor.patune.review").click();
	buttonNamed(dlg, "editor.patune.store").click();
	await tick();
	assert.equal((await readAll(link, info))[1].own[2][4], null);
	assert.equal(Number(part("drive").value), 93);
});

test("the factory-point guide identifies the neighboring row that blocks an adjustment", async () => {
	const { dlg, pt, calls } = await open();
	accept(dlg, false);
	const drive = find(dlg, (e) => e.id === "guide-factory-drive");
	drive.value = String(pt.bands[0].factory[1][1]);
	drive.dispatch("input");
	assert.equal(buttonNamed(dlg, "editor.patune.review").disabled, true);
	assert.match(dlg.textContent, /why_order/);
	assert.match(dlg.textContent, /145\.5/);
	assert.equal(calls.length, 0);
});

test("the guide keeps factory frequencies exact when returning from a different Advanced band", async () => {
	const { dlg } = await open((_link, pt) => {
		pt.bands[0].hz = [136000000, 146125000, 155000000, 164500000, 174000000];
	});
	accept(dlg, false);
	const part = (id) => find(dlg, (e) => e.id === `guide-factory-${id}`);
	part("band").value = "1";
	part("band").dispatch("change");
	part("point").value = "8";
	part("point").dispatch("change");
	buttonNamed(dlg, "editor.patune.advanced").click();
	find(dlg, (e) => e.attrs.role === "tab" && e.textContent.startsWith("VHF")).click();
	buttonNamed(dlg, "editor.patune.guide_title").click();
	assert.ok(part("point").textContent.includes("146.125"));
	assert.equal(Number(part("drive").value), 66);
	part("drive").value = "65";
	part("drive").dispatch("input");
	buttonNamed(dlg, "editor.patune.review").click();
	assert.match(dlg.textContent, /"mhz":"146\.125"/);
});

test("guided calibration measures at a custom frequency, confirms PTT, and stores only the selected range", async () => {
	const { pt, link, info, dlg } = await open(undefined, { fake: { guided: true } });
	assert.deepEqual(info.guided.map((p) => p.hz), [146000000, 446000000, 436000000]);
	assert.deepEqual(info.guided[2], { hz: 436000000, low: 430000000, high: 439999990 });
	accept(dlg);
	await tick();
	assert.equal(find(dlg, (e) => e.className === "patune-in"), null, "the drive table is hidden by default");
	assert.equal(buttonNamed(dlg, "editor.patune.guide_bench_title"), null);
	const click = async (name) => {
		const b = buttonNamed(dlg, `editor.patune.guide_${name}`);
		assert.ok(b && !b.disabled, name);
		b.click();
		await tick();
	};
	const field = (name) => find(dlg, (el) => el.id === `guide-${name}`);
	assert.equal(field("frequency").value, "146.000");
	buttonNamed(dlg, "editor.patune.advanced").click();
	assert.ok(cell(dlg, 0, 0, 0), "Advanced opens the drive table");
	await click("title");
	field("slot").value = "1";
	field("slot").dispatch("change");
	await tick();
	assert.equal(field("frequency").value, "446.000");
	field("frequency").value = "436";
	await click("start");
	assert.match(dlg.textContent, /guide_bad_frequency/);
	const hz = 446012500;
	field("frequency").value = "446.0125";
	await click("start");
	await click("arm");
	await click("back");
	assert.equal(pt.consumeTrial(hz), 0, "going back cancels the prepared test");
	assert.equal(field("frequency").value, "446.0125");
	await click("start");
	await link.patuneGuideSet(2, 436000000, [12, 20, 53, 120, 141]);
	const measure = async (step, watts, missed = false) => {
		field("drive").value = String(step);
		await click("arm");
		assert.match(dlg.textContent, /guide_one_transmission/);
		assert.match(dlg.textContent, /guide_armed/);
		field("watts").value = String(watts);
		if (missed) {
			await click("read");
			assert.match(dlg.textContent, /guide_missed_trial/);
			assert.equal(buttonNamed(dlg, "editor.patune.guide_use").disabled, true);
		}
		assert.equal(pt.consumeTrial(hz), step);
		assert.equal(pt.consumeTrial(hz), 0, "the next transmission cannot reuse the test value");
		await click("read");
		await click("use");
	};
	await measure(16, 1, true);
	await measure(154, 5);
	assert.match(dlg.textContent, /guide_target \{"watts":3\}/);
	await measure(98, 3);
	await measure(8, 0.5);
	assert.match(dlg.textContent, /guide_review/);
	await click("dmr_arm");
	assert.equal(pt.consumeTrial(hz, true), 8);
	await click("dmr_check");
	assert.match(dlg.textContent, /guide_dmr_done/);
	assert.equal(pt.profiles.size, 1);
	await click("save");
	assert.match(dlg.textContent, /guide_saved/);
	assert.deepEqual(await link.patuneGuideRead(1, 0, 5),
		{ hz, max: 154, steps: [8, 16, 98, 154, 154], tested: false, saved: true });
	assert.deepEqual((await link.patuneGuideRead(2, 0, 5)).steps, [12, 20, 53, 120, 141]);
	assert.equal(find(field("slot"), (e) => e.tagName === "OPTION" && "selected" in e.attrs).attrs.value, 1);
	assert.equal(field("frequency").value, "446.0125");
	await click("remove");
	assert.equal(pt.profiles.size, 2, "removal waits for confirmation");
	await click("remove");
	assert.match(dlg.textContent, /guide_removed/);
	assert.equal((await link.patuneGuideRead(1, 0, 5)).saved, false);
	assert.equal((await link.patuneGuideRead(2, 0, 5)).saved, true);
	assert.ok(pt.requests.every((n) => n <= REQ_MAX));
	await link.patuneClear();
	assert.equal((await link.patuneGuideRead(1, 0, 5)).saved, false);
	assert.equal((await link.patuneGuideRead(2, 0, 5)).saved, false);
	dlg.close();
});

test("bench firmware offers the full drive byte only for temporary FM trials", async () => {
	const { pt, link, info, dlg } = await open(undefined, { fake: { guided: true, benchMax: 255 } });
	const hz = 146000000;
	assert.equal(info.benchMax, 255);
	const click = async (name) => {
		const control = buttonNamed(dlg, `editor.patune.guide_${name}`);
		assert.ok(control && !control.disabled);
		control.click();
		await tick();
	};
	accept(dlg);
	await tick();
	await click("bench_title");
	const drive = find(dlg, (el) => el.id === "guide-bench-drive");
	assert.equal(drive.value, 154);
	drive.value = "255";
	await click("arm");
	assert.equal(pt.consumeTrial(hz), 255);
	assert.equal(pt.consumeTrial(hz), 0);
	await click("bench_check");
	assert.match(dlg.textContent, /guide_bench_used/);
	await click("arm");
	drive.value = "0";
	await click("arm");
	assert.match(dlg.textContent, /guide_bench_cleared/);
	assert.equal(pt.consumeTrial(hz), 0);
	await assert.rejects(link.patuneGuideTest(0, hz, 256), (e) => e.status === 2);
	await assert.rejects(link.patuneGuideTest(0, hz, 255, true), (e) => e.status === 2);
	await assert.rejects(link.patuneGuideSet(0, hz, [10, 20, 30, 40, 255]), (e) => e.status === 2);
	assert.equal(pt.profiles.size, 0);
	dlg.close();
});

test("five power levels and the raw calibration rows are editable in separate groups", async () => {
	const rows = ["Low", "Mid", "High", "-L", "L", "M", "H", "H+"];
	const unordered = [3, 4, 5, 6, 7];
	const factory = [5, 9].map((n) => [62, 90, 179, 70, 70, 95, 125, 125].map((v) => Array(n).fill(v)));
	const { dlg, info, calls } = await open(undefined, { fake: { rows, unordered }, factory });
	assert.deepEqual(info.unordered, unordered);
	accept(dlg);
	assert.ok(dlg.textContent.indexOf("editor.patune.presets") < dlg.textContent.indexOf("editor.patune.calibration_rows"));
	assert.match(dlg.textContent, /editor\.patune\.default_n/);
	const min = cell(dlg, 0, 3, 0), max = cell(dlg, 0, 7, 0);
	min.value = "65";
	min.dispatch("input");
	max.value = "140";
	max.dispatch("input");
	const review = buttonNamed(dlg, "editor.patune.review");
	assert.ok(!review.disabled);
	assert.match(review.textContent, /"n":2/);
	review.click();
	buttonNamed(dlg, "editor.patune.store").click();
	await tick();
	assert.equal(calls[0][2][3][0], 65);
	assert.equal(calls[0][2][7][0], 140);
	assert.equal(calls[0][2][2][0], null);
	dlg.close();
});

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
	assert.ok(dlg.textContent.includes("editor.patune.why_range"));
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled);
	const c2 = cell(dlg, 0, 0, 0);
	c2.value = "70";	// above the 10 W row's 64
	c2.dispatch("input");
	assert.ok(dlg.textContent.includes("editor.patune.why_order"));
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

// ---- Save and load a file

// Pick a file in the dialog's file input, as a person does
async function pick(dlg, text) {
	const input = find(dlg, (e) => e.id === "patune-file");
	input.files = [{ text: async () => text }];
	input.dispatch("change");
	await tick();
}

const uhfOwn = (pt) => pt.bands[1].own.map((r) => r.map((v) => (v === 0xFFFF ? null : v)));

test("a file keeps the radio's own and factory values, the board, firmware and date; read back it gives the own values", async () => {
	const { info, data, link } = await open(async (l) => {
		const own = Array.from({ length: 4 }, () => Array(9).fill(null));
		own[2][4] = 84;
		await l.patuneSet(1, own);
	});
	const now = new Date("2026-12-03T00:30:00.123Z");
	const f = toFile({ info, data, radio: RADIO, now });
	assert.equal(f.format, FILE_FORMAT);
	assert.equal(f.version, 1);
	assert.equal(f.saved, "2026-12-03T00:30:00Z");
	assert.deepEqual([f.board, f.radio, f.firmware, f.unit], ["RADIO-A", "Test Radio A", "v0.7.0", "drive step"]);
	assert.deepEqual(f.rows, info.rows);
	assert.equal(f.bands[1].name, "UHF");
	assert.equal(f.bands[1].own[2][4], 84);
	assert.equal(f.bands[1].factory[2][4], 93);
	assert.equal(fileName(RADIO, now), "crucible-power-radio-a-2026-12-03.json");
	const got = fromFile(JSON.stringify(f), { info, data, board: "RADIO-A" });
	assert.deepEqual(got.differ, []);
	assert.equal(got.own[1][2][4], 84);
	assert.equal(got.own[0][0][0], null);
	void link;
});

test("a file that can't be used is refused with the reason", async () => {
	const { info, data } = await open();
	const good = toFile({ info, data, radio: RADIO });
	const load = (f) => fromFile(typeof f === "string" ? f : JSON.stringify(f), { info, data, board: "RADIO-A" });
	assert.equal(load("{not json").error, "file_bad");
	assert.equal(load({ ...good, format: "other" }).error, "file_bad");
	assert.deepEqual(load({ ...good, version: 2 }), { error: "file_version", params: { v: "2" } });
	assert.deepEqual(load({ ...good, board: "RADIO-B", radio: "Test Radio B" }),
		{ error: "file_board", params: { file: "Test Radio B", board: "RADIO-A" } });
	assert.equal(load({ ...good, rows: good.rows.slice(1) }).error, "file_shape", "a row fewer");
	assert.equal(load({ ...good, rows: ["L (5 W)", "M (10 W)", "H (25 W)", "H+ (40 W)"] }).error, undefined,
		"renamed rows load by position");
	assert.equal(load({ ...good, unit: "DAC count" }).error, "file_shape");
	const hz = structuredClone(good);
	hz.bands[1].hz[0] = 401000000;
	assert.equal(load(hz).error, "file_shape");
	const frac = structuredClone(good);
	frac.bands[0].own[0][0] = 60.5;
	assert.equal(load(frac).error, "file_shape");
	const short = structuredClone(good);
	short.bands[0].own.pop();
	assert.equal(load(short).error, "file_shape");
});

test("an own value equal to this radio's factory value loads as the factory value; other factory values are counted", async () => {
	const { info, data } = await open();
	const f = toFile({ info, data, radio: RADIO });
	f.bands[1].own[2][4] = 93;	// this radio's factory value
	f.bands[1].own[2][5] = 92;
	f.bands[1].factory[0][0] = 41;
	f.bands[1].factory[3][8] = 140;
	const got = fromFile(JSON.stringify(f), { info, data, board: "RADIO-A" });
	assert.equal(got.own[1][2][4], null);
	assert.equal(got.own[1][2][5], 92);
	assert.deepEqual(got.differ, [{ band: 1, n: 2 }]);
});

test("Save to file saves what the radio has, not the unsaved edits, and says so", async () => {
	const { dlg, files, pt } = await open(async (l) => {
		const own = Array.from({ length: 4 }, () => Array(9).fill(null));
		own[2][4] = 84;
		await l.patuneSet(1, own);
	});
	accept(dlg);
	buttonNamed(dlg, "editor.patune.save").click();
	assert.equal(files.length, 1);
	assert.match(files[0].name, /^crucible-power-radio-a-\d{4}-\d\d-\d\d\.json$/);
	assert.equal(files[0].type, "application/json");
	assert.deepEqual(JSON.parse(files[0].text).bands[1].own, uhfOwn(pt));
	assert.ok(dlg.textContent.includes("editor.patune.saved {"));
	const c = cell(dlg, 1, 2, 5);
	c.value = "92";
	c.dispatch("input");
	buttonNamed(dlg, "editor.patune.save").click();
	assert.equal(JSON.parse(files[1].text).bands[1].own[2][5], null, "the radio's value, not the edit");
	assert.ok(dlg.textContent.includes("editor.patune.saved_pending"));
});

test("Load from file only fills the boxes; Review changes and Store in radio write it", async () => {
	const saved = await open(async (l) => {
		const own = Array.from({ length: 4 }, () => Array(9).fill(null));
		own[2][4] = 84;
		own[2][5] = 92;
		await l.patuneSet(1, own);
	});
	accept(saved.dlg);
	buttonNamed(saved.dlg, "editor.patune.save").click();
	const text = saved.files[0].text;

	const { dlg, calls, pt } = await open();	// a radio at factory
	accept(dlg);
	await pick(dlg, text);
	assert.deepEqual(calls, [], "nothing sent");
	assert.equal(pt.commits, 0);
	assert.ok(dlg.textContent.includes('editor.patune.loaded {"n":2}'));
	assert.equal(cell(dlg, 1, 2, 4).value, "84", "the band with the values is shown");
	buttonNamed(dlg, "editor.patune.review").click();
	buttonNamed(dlg, "editor.patune.store").click();
	await tick();
	assert.equal(pt.bands[1].own[2][4], 84);
	assert.equal(pt.bands[1].own[2][5], 92);
});

test("a file for another kind of radio is refused and changes nothing", async () => {
	const other = await open(undefined, { radio: { board: "RADIO-B", name: "Test Radio B", firmware: "x" } });
	accept(other.dlg);
	buttonNamed(other.dlg, "editor.patune.save").click();
	const { dlg, calls } = await open();
	accept(dlg);
	await pick(dlg, other.files[0].text);
	assert.ok(dlg.textContent.includes("editor.patune.file_board"));
	assert.equal(buttonNamed(dlg, "editor.patune.review").disabled, true);
	assert.deepEqual(calls, []);
});

test("another radio's factory values: a warning first, Cancel loads nothing, Load anyway fills the boxes", async () => {
	const { dlg, info, data, calls } = await open();
	const f = toFile({ info, data, radio: RADIO });
	f.bands[1].factory[2][4] = 90;
	f.bands[1].own[2][4] = 84;
	accept(dlg);
	await pick(dlg, JSON.stringify(f));
	assert.ok(dlg.textContent.includes("editor.patune.differ_head"));
	assert.ok(dlg.textContent.includes('editor.patune.differ_band {"band":"UHF","n":1}'));
	assert.equal(find(dlg, (e) => e.className === "patune-in"), null, "no table behind the warning");
	buttonNamed(dlg, "editor.cancel").click();
	find(dlg, (e) => e.attrs.role === "tab" && e.textContent.startsWith("UHF")).click();
	assert.equal(cell(dlg, 1, 2, 4).value, "", "nothing filled");
	await pick(dlg, JSON.stringify(f));
	buttonNamed(dlg, "editor.patune.differ_load").click();
	assert.equal(cell(dlg, 1, 2, 4).value, "84");
	assert.deepEqual(calls, [], "still nothing sent");
});

test("a loaded value outside the range shows the usual error and blocks Review", async () => {
	const { dlg, info, data } = await open();
	const f = toFile({ info, data, radio: RADIO });
	f.bands[1].own[0][0] = 300;
	accept(dlg);
	await pick(dlg, JSON.stringify(f));
	assert.ok(dlg.textContent.includes("editor.patune.why_range"));
	assert.equal(buttonNamed(dlg, "editor.patune.review").disabled, true);
});

test("after a load the band with a problem shows first; from another band, the error says where it is", async () => {
	const { dlg, info, data } = await open();
	const f = toFile({ info, data, radio: RADIO });
	f.bands[1].own[2][4] = 84;	// a fine change on UHF
	f.bands[0].own[0][0] = 20;	// below the VHF range
	accept(dlg);
	await pick(dlg, JSON.stringify(f));
	assert.ok(cell(dlg, 0, 0, 0), "VHF, the band with the problem, is shown");
	assert.ok(dlg.textContent.includes("editor.patune.why_range"));
	find(dlg, (e) => e.attrs.role === "tab" && e.textContent.startsWith("UHF")).click();
	assert.ok(dlg.textContent.includes('editor.patune.bad_other {"bands":"VHF"}'));
	assert.equal(buttonNamed(dlg, "editor.patune.review").disabled, true);
});

test("levels with a fixed drive are marked in the level table and named under the range; none without them", async () => {
	const { dlg } = await open(async () => {}, { fake: { fixed: [0, 1] } });
	accept(dlg);
	assert.ok(dlg.textContent.includes('editor.patune.fixed_note {"levels":"1, 2"}'));
	const rows = [];
	dlg.find((e) => { if (e.tagName === "TR" && e.className === "patune-fixed") rows.push(e); return false; });
	assert.equal(rows.length, 2);
	assert.ok(rows.every((r) => r.textContent.includes("editor.patune.fixed")));
	const plain = await open();
	accept(plain.dlg);
	assert.ok(!plain.dlg.textContent.includes("editor.patune.fixed"));
});

// A VHF table from a real radio (u120): its factory L row is 53 at 136 MHz and 54 at 155 MHz, under the 56 the L level
// needs to drive over the fixed -L level, so the radio refused every store of the band and the editor marked only the
// cell the person typed
const VHF_REFUSED = REFUSED_FIRST;

test("factory values the radio refuses are marked with a reason and what passes; Review waits for them", async () => {
	const { pt, dlg, calls, data } = await open(async () => {}, { factory: [VHF_REFUSED] });
	accept(dlg);
	assert.ok(cell(dlg, 0, 0, 0), "VHF is shown");
	// the levels on the L row read back as not transmitting there
	assert.equal(data[0].levels[1][0], null);
	assert.ok(dlg.textContent.includes("editor.patune.no_tx"));
	// both factory cells, named, with the values that pass; told before any change
	assert.ok(dlg.textContent.includes('editor.patune.bad_head_now {"band":"VHF"}'));
	assert.ok(dlg.textContent.includes('editor.patune.why_first {"cell":"editor.patune.cell {\\"row\\":\\"5 W\\",\\"mhz\\":\\"136.0\\"}","value":"editor.patune.v_factory {\\"n\\":53}","n":56,"row":"5 W"}'));
	assert.ok(dlg.textContent.includes('editor.patune.fix_range {"lo":56,"hi":60}'));
	assert.ok(dlg.textContent.includes('editor.patune.fix_range {"lo":56,"hi":57}'), "155 MHz: under M's 58");
	assert.equal(cell(dlg, 0, 0, 0).attrs["aria-invalid"], "true");
	assert.equal(cell(dlg, 0, 0, 2).attrs["aria-invalid"], "true");
	assert.equal(cell(dlg, 0, 0, 1).attrs["aria-invalid"], undefined);
	assert.match(cell(dlg, 0, 0, 0).attrs["aria-describedby"], /patune-0-0-0-why/);
	// a change elsewhere in the band can't be reviewed while they fail: the radio would refuse it
	const m = cell(dlg, 0, 1, 4);
	m.value = "72";
	m.dispatch("input");
	assert.ok(dlg.textContent.includes('editor.patune.bad_head {"band":"VHF"}'));
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled);
	// one fixed, one left: still blocked
	const a = cell(dlg, 0, 0, 0);
	a.value = "56";
	a.dispatch("input");
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled);
	assert.equal(cell(dlg, 0, 0, 0).attrs["aria-invalid"], undefined);
	const b = cell(dlg, 0, 0, 2);
	b.value = "56";
	b.dispatch("input");
	const review = buttonNamed(dlg, "editor.patune.review");
	assert.ok(!review.disabled, "both fixed: Review");
	review.click();
	buttonNamed(dlg, "editor.patune.store").click();
	await tick();
	assert.equal(calls.length, 1);
	assert.equal(pt.commits, 1, "the simulated radio takes it, as the radio did with 56 in both cells");
	assert.deepEqual(pt.bands[0].own[0], [56, 0xFFFF, 56, 0xFFFF, 0xFFFF]);
	assert.ok(!dlg.textContent.includes("editor.patune.no_tx"), "every level transmits now");
});

test("the simulated radio refuses a band whose first row is under first_min, factory or own", async () => {
	const { link } = radio({ factory: [VHF_REFUSED] });
	const info = await link.patuneInfo();
	assert.deepEqual(info.bands.map((b) => b.first_min), [56, 29]);
	const own = Array.from({ length: 4 }, () => Array(5).fill(null));
	own[1][4] = 72;
	await assert.rejects(link.patuneSet(0, own), (e) => e instanceof LinkError && e.status === 2);
	own[0][0] = 56;
	await assert.rejects(link.patuneSet(0, own), (e) => e instanceof LinkError && e.status === 2, "155 MHz still 54");
	own[0][2] = 56;
	await link.patuneSet(0, own);
});

test("a band left unchanged doesn't block Review on another band", async () => {
	const { dlg } = await open(async () => {}, { factory: [VHF_REFUSED] });
	accept(dlg);
	find(dlg, (e) => e.attrs.role === "tab" && e.textContent.startsWith("UHF")).click();
	const c = cell(dlg, 1, 2, 4);
	c.value = "84";
	c.dispatch("input");
	assert.ok(!buttonNamed(dlg, "editor.patune.review").disabled);
	assert.ok(!dlg.textContent.includes("editor.patune.bad_other"));
});

// ---- rows no level uses (PATUNE INFO unused): a radio whose levels on a band come from some rows only

test("the link reads each band's unused rows; none from a radio that doesn't list them", async () => {
	assert.deepEqual((await radio({ unused: UNUSED_ROWS }).link.patuneInfo()).bands.map((b) => b.unused), [[], [0, 1, 2]]);
	assert.deepEqual((await radio().link.patuneInfo()).bands.map((b) => b.unused), [[], []]);
});

test("the dialog's checks skip unused rows in the order and refuse an own value on one", () => {
	// three rows, the first two feed no level: the top row may go under them
	const band = { hz: [1, 2], min: 55, max: 200, unused: [0, 1] };
	const factory = [[90, 92], [120, 125], [170, 175]];
	assert.ok(!rowUsed(band, 0) && !rowUsed(band, 1) && rowUsed(band, 2) && rowUsed({ hz: [] }, 0));
	assert.equal(checkBand(band, factory, [[null, null], [null, null], [80, null]]).size, 0, "under the unused rows: fine");
	const bad = checkBand(band, factory, [[100, null], [null, null], [null, null]]);
	assert.deepEqual([...bad].map(([k, w]) => [k, w.why]), [["0,0", "unused"]]);
	// with an unused row between two in use, the order compares the rows around it
	const mid = { hz: [1], min: 10, max: 200, unused: [1] };
	assert.equal(checkBand(mid, [[60], [50], [70]], [[null], [null], [null]]).size, 0, "the unused 50 isn't compared");
	assert.deepEqual(checkBand(mid, [[60], [50], [70]], [[null], [null], [60]]).get("2,0"),
		{ why: "order", v: 60, factory: false, prev: 60, lo: 61, hi: 200 });
});

test("the simulated radio refuses an own value on an unused row and doesn't compare those rows", async () => {
	const { link, pt } = radio({ unused: UNUSED_ROWS });
	const own = Array.from({ length: 4 }, () => Array(9).fill(null));
	own[3][4] = 80;	// the top row under the unused 25 W row's factory 93
	await link.patuneSet(1, own);
	assert.equal(pt.bands[1].own[3][4], 80);
	own[1][4] = 60;
	await assert.rejects(link.patuneSet(1, own), (e) => e instanceof LinkError && e.status === 2);
	assert.equal(pt.bands[1].own[1][4], 0xFFFF, "nothing stored");
});

test("a single active row has a band-scale slider and keeps its per-frequency inputs", async () => {
	const { pt, dlg, calls, data } = await open(async () => {}, { fake: { unused: UNUSED_ROWS } });
	accept(dlg);
	assert.ok(!dlg.textContent.includes("editor.patune.unused_note"), "VHF uses every row");
	assert.ok(dlg.textContent.includes("editor.patune.how_first"), "VHF's first row has its minimum");
	assert.ok(!cell(dlg, 0, 0, 0).disabled);
	assert.equal(find(dlg, (e) => e.attrs.type === "range"), null, "VHF keeps the row picker");
	find(dlg, (e) => e.attrs.role === "tab" && e.textContent.startsWith("UHF")).click();
	assert.match(dlg.textContent, /editor\.patune\.how_single \{"band":"UHF","row":"40 W"/);
	assert.ok(dlg.textContent.includes('editor.patune.unused_note {"band":"UHF","rows":"5\u00a0W, 10\u00a0W, 25\u00a0W"}'));
	assert.ok(!dlg.textContent.includes("editor.patune.how_first"), "UHF's first row is unused: no minimum to name");
	assert.match(cell(dlg, 1, 0, 4).attrs["aria-describedby"], /patune-unused-note/, "a screen reader hears why");
	for (let r = 0; r < 3; r++) assert.ok(cell(dlg, 1, r, 4).disabled, `row ${r} off`);
	assert.ok(!cell(dlg, 1, 3, 4).disabled, "the top row is in use");
	const grid = find(dlg, (e) => e.className === "patune-table");
	assert.equal(grid.find((e) => e.tagName === "TBODY").children[0].children[0].textContent, "40 W", "the editable row is first");
	const rows = dlg.all((e) => e.tagName === "TR" && e.className === "patune-unused");
	assert.equal(rows.length, 3);
	assert.ok(rows[0].textContent.includes("editor.patune.unused"), "each off cell says so");
	assert.equal(find(dlg, (e) => e.id === "patune-scale-row"), null, "the active row is already known");
	const slider = find(dlg, (e) => e.attrs.type === "range");
	const pct = find(dlg, (e) => e.id === "patune-scale-pct");
	assert.equal(slider.value, "100");
	pct.value = "95";
	pct.dispatch("input");
	assert.equal(slider.value, "95");
	slider.value = "90";
	slider.dispatch("input");
	assert.equal(pct.value, "90");
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled, "dragging doesn't change the table until Apply");
	buttonNamed(dlg, "editor.apply").click();
	for (const [i, f] of data[1].factory[3].entries()) {
		assert.equal(cell(dlg, 1, 3, i).value, String(Math.round(f * 0.9)));
		assert.equal(cell(dlg, 1, 2, i).value, "");
	}
	assert.deepEqual(calls, [], "Apply only stages the edits");
	// the top row under the unused rows' factory values: no error, Review, Store
	const c = cell(dlg, 1, 3, 4);
	c.value = "80";
	c.dispatch("input");
	assert.ok(!dlg.textContent.includes("editor.patune.why_order"));
	const review = buttonNamed(dlg, "editor.patune.review");
	assert.ok(!review.disabled);
	review.click();
	assert.deepEqual(calls, [], "Review only lists the edits");
	buttonNamed(dlg, "editor.patune.store").click();
	await tick();
	assert.equal(calls.length, 1);
	assert.equal(pt.bands[1].own[3][4], 80);
});

test("a loaded value on an unused row is named, its box stays open to clear it, and Review waits", async () => {
	const { dlg, info, data } = await open(async () => {}, { fake: { unused: UNUSED_ROWS } });
	accept(dlg);
	const file = toFile({ info, data, radio: RADIO });
	file.bands[1].own[1][4] = 60;
	await pick(dlg, JSON.stringify(file));
	assert.ok(dlg.textContent.includes("editor.patune.why_unused"));
	assert.ok(dlg.textContent.includes("editor.patune.fix_clear"));
	const c = cell(dlg, 1, 1, 4);
	assert.ok(!c.disabled, "open, so the value can be cleared");
	assert.equal(c.attrs["aria-invalid"], "true");
	assert.ok(buttonNamed(dlg, "editor.patune.review").disabled);
	c.value = "";
	c.dispatch("input");
	assert.ok(!dlg.textContent.includes("editor.patune.why_unused"));
});

async function levelChoices(dlg) {
	buttonNamed(dlg, "editor.patune.level_choose_frequency").click();
	buttonNamed(dlg, "editor.patune.level_verify_frequency").click();
	await tick();
}

test("exact-frequency calibration uses manual PTT by default and stores only the reviewed level", async () => {
	const { pt, link, dlg } = await open(undefined, { fake: { levelGuide: true } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const input = (id) => find(dlg, (e) => e.id === `pa-level-${id}`);
	accept(dlg, false);
	await tick();
	assert.match(dlg.textContent, /editor.patune.level_tuned_only/);
	assert.equal(find(dlg, (e) => e.attrs.name === "pa-slot"), null);
	await levelChoices(dlg);
	input("scope").value = "0";
	btn("start").click();
	assert.match(dlg.textContent, /"level":"−L","mhz":"446.000"/);
	assert.equal(btn("transmit_now"), null, "computer-controlled auto-keying TX is not shipped in the manual-PTT flow");
	assert.ok(input("watts").disabled);
	input("drive").value = "650";
	input("drive").dispatch("input");
	assert.match(dlg.textContent, /"current":608,"step":"650"/);
	btn("arm_manual").click();
	await tick();
	assert.deepEqual(pt.levelRequests, [{ level: 0, step: 650, pulse: false }]);
	pt.levelTrial.end = Date.now() - 1;
	await new Promise((resolve) => setTimeout(resolve, 250));
	input("watts").value = "1,5";
	btn("record").click();
	btn("review").click();
	assert.match(dlg.textContent, /"current":608,"step":650,"watts":1.5/);
	assert.equal(pt.levelProfiles.size, 0);
	btn("save").click();
	await tick();
	assert.deepEqual((await link.patuneLevelInfo()).levels.map((l) => l.saved), [650, 0, 0, 0, 0]);
	await levelChoices(dlg);
	btn("undo").click();
	assert.deepEqual(pt.levelProfiles.get(446000000), [650, 0, 0, 0, 0]);
	btn("save").click();
	await tick();
	assert.equal(pt.levelProfiles.has(446000000), false);
	pt.levelTuneHz = 146000000;
	assert.deepEqual((await link.patuneLevelInfo()).levels.map((l) => l.current), [965, 1088, 1380, 1692, 2066]);
	dlg.close();
});

test("a change to an untouched level invalidates the review and the radio rejects an outdated save", async () => {
	const { pt, link, dlg } = await open(undefined, { fake: { levelGuide: true } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	accept(dlg, false);
	await tick();
	pt.levelProfiles.set(446000000, [650, 0, 0, 0, 0]);
	btn("read_again").click();
	await tick();
	await levelChoices(dlg);
	find(dlg, (e) => e.id === "pa-level-scope").value = "0";
	btn("restore").click();
	pt.levelProfiles.set(446000000, [650, 1150, 0, 0, 0]);
	btn("save").click();
	await tick();
	assert.match(dlg.textContent, /editor.patune.level_profile_changed/);
	assert.deepEqual(pt.levelProfiles.get(446000000), [650, 1150, 0, 0, 0]);
	await assert.rejects(link.patuneLevelStore(446000000, [0, 0, 0, 0, 0], [650, 0, 0, 0, 0]), { status: 7 });
	dlg.close();
});

test("manual-PTT flow prevents repeat-click queuing, shows ready state, and Cancel stops a single test", async () => {
	const { pt, dlg } = await open(undefined, { fake: { levelGuide: true } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const live = find(dlg, (e) => e.attrs.role === "status");
	assert.equal(live.attrs["aria-live"], "polite");
	accept(dlg, false);
	await tick();
	await levelChoices(dlg);
	find(dlg, (e) => e.id === "pa-level-scope").value = "0";
	btn("start").click();
	assert.equal(btn("transmit_now"), null);
	const arm = btn("arm_manual");
	arm.click();
	arm.click();
	await tick();
	assert.deepEqual(pt.levelRequests, [{ level: 0, step: 608, pulse: false }]);
	assert.match(live.textContent, /editor\.patune\.level_press_ptt .*"step":608/);
	assert.ok(arm.disabled);
	btn("stop_test").click();
	await tick();
	assert.deepEqual(pt.levelRequests[1], { level: 0, step: 0, pulse: false });
	assert.equal(pt.levelTrial.state, 4);
	assert.equal(pt.levelProfiles.size, 0);
	dlg.close();
});

test("slot firmware verifies frequency, confirms an atomic replacement and can restore the previous slot", async () => {
	const { pt, link, dlg } = await open(undefined, { fake: { levelGuide: true, levelSlots: "full" } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const input = (id) => find(dlg, (e) => e.id === `pa-level-${id}`);
	const initial = await link.patuneLevelSlots();
	accept(dlg, false);
	await tick();
	assert.match(dlg.textContent, /436.000/);
	assert.ok(btn("choose_frequency").disabled);
	const slot = find(dlg, (e) => e.attrs.name === "pa-slot" && String(e.value) === "2");
	slot.dispatch("change");
	assert.match(dlg.textContent, /editor.patune.level_saved_adjustments/);
	assert.match(dlg.textContent, /editor.patune.level_saved_drive .*1120/);
	btn("choose_frequency").click();
	input("frequency").value = "custom";
	input("frequency").dispatch("change");
	input("custom").value = "445.500";
	btn("verify_frequency").click();
	await tick();
	assert.match(dlg.textContent, /editor.patune.level_frequency_mismatch/);
	assert.equal(pt.levelRequests.length, 0);
	pt.levelTuneHz = 445500000;
	btn("verify_frequency").click();
	await tick();
	input("scope").value = "0";
	btn("start").click();
	input("goal").value = "2";
	input("goal").dispatch("input");
	btn("arm_manual").click();
	await tick();
	pt.levelTrial.end = Date.now() - 1;
	await new Promise((resolve) => setTimeout(resolve, 250));
	input("watts").value = "1.5";
	btn("record").click();
	assert.ok(btn("try_different"));
	btn("review").click();
	assert.match(dlg.textContent, /editor.patune.level_remove_values/);
	assert.match(dlg.textContent, /editor.patune.level_removed_drive .*1120/);
	assert.ok(btn("save").disabled);
	assert.equal(pt.levelSlotWrites, 0);
	const confirm = find(dlg, (e) => e.id === "pa-confirm-replacement");
	confirm.checked = true;
	confirm.dispatch("change");
	btn("save").click();
	await tick();
	assert.equal(pt.levelSlotWrites, 1);
	const stored = await link.patuneLevelSlots();
	assert.equal(stored[2].hz, 445500000);
	assert.deepEqual(stored.slice(0, 2), initial.slice(0, 2));
	btn("undo").click();
	pt.levelTuneHz = 446000000;
	btn("verify_frequency").click();
	await tick();
	const undoConfirm = find(dlg, (e) => e.id === "pa-confirm-replacement");
	undoConfirm.checked = true;
	undoConfirm.dispatch("change");
	btn("save").click();
	await tick();
	assert.equal(pt.levelSlotWrites, 2);
	assert.deepEqual(await link.patuneLevelSlots(), initial);
	dlg.close();
});

test("saved adjustments use names only when they apply to that frequency and are unique", async () => {
	const { link, dlg } = await open(undefined, { fake: { levelGuide: true, levelSlots: "full" } });
	const read = link.patuneLevelInfo.bind(link);
	link.patuneLevelInfo = async () => {
		const info = await read();
		info.levels[0].name = "45W";
		info.levels[2].name = "45W";
		return info;
	};
	accept(dlg, false);
	await tick();
	const pick = (i) => find(dlg, (e) => e.attrs.name === "pa-slot" && String(e.value) === String(i)).dispatch("change");
	const names = () => dlg.all((e) => e.tagName === "DT").map((e) => e.textContent);
	pick(0);
	assert.deepEqual(names(), ['editor.patune.level_level_number {"level":1}']);
	pick(2);
	assert.deepEqual(names(), ['editor.patune.level_level_number {"level":1}', "L"]);
	dlg.close();
});

test("an empty slot proposes a free frequency and stops offering Save when verification is lost", async () => {
	const { pt, link, dlg } = await open(undefined, { fake: { levelGuide: true, levelSlots: "1" } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const input = (id) => find(dlg, (e) => e.id === `pa-level-${id}`);
	accept(dlg, false);
	await tick();
	find(dlg, (e) => e.attrs.name === "pa-slot" && String(e.value) === "1").dispatch("change");
	btn("choose_frequency").click();
	assert.equal(input("frequency").value, "436000000");
	input("frequency").value = "446000000";
	input("frequency").dispatch("change");
	assert.ok(btn("verify_frequency").disabled);
	input("frequency").value = "436000000";
	input("frequency").dispatch("change");
	pt.levelTuneHz = 436000000;
	btn("verify_frequency").click();
	await tick();
	btn("start").click();
	input("goal").value = "0";
	input("goal").dispatch("input");
	btn("arm_manual").click();
	await tick();
	assert.equal(pt.levelRequests.length, 0);
	input("goal").value = "2.5";
	input("goal").dispatch("input");
	btn("arm_manual").click();
	await tick();
	pt.levelTrial.end = Date.now() - 1;
	await new Promise((resolve) => setTimeout(resolve, 250));
	input("watts").value = "2";
	btn("record").click();
	btn("try_different").click();
	input("drive").value = "660";
	input("drive").dispatch("input");
	assert.ok(btn("review").disabled);
	btn("arm_manual").click();
	await tick();
	btn("stop_test").click();
	await tick();
	assert.equal(String(input("drive").value), "660");
	assert.ok(btn("review").disabled, "stopping a different drive leaves the previous reading ineligible");
	input("drive").value = "608";
	input("drive").dispatch("input");
	btn("review").click();
	assert.match(dlg.textContent, /editor.patune.level_desired_readback .*2.5/);
	const readSlots = link.patuneLevelSlots.bind(link);
	link.patuneLevelSlots = () => pt.levelSlotWrites ? Promise.reject(new Error("readback lost")) : readSlots();
	btn("save").click();
	await tick();
	assert.equal(pt.levelSlotWrites, 1);
	assert.match(dlg.textContent, /editor.patune.level_save_unknown/);
	assert.ok(btn("read_again"));
	assert.equal(btn("save"), null);
	link.patuneLevelSlots = readSlots;
	btn("read_again").click();
	await tick();
	assert.equal((await readSlots())[1].hz, 436000000);
	assert.equal(pt.levelSlotWrites, 1);
	dlg.close();
});

test("undo reviews and confirms that the last adjustment empties its slot", async () => {
	const { pt, link, dlg } = await open(undefined, { fake: { levelGuide: true, levelSlots: "1" } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const before = await link.patuneLevelSlots();
	accept(dlg, false);
	await tick();
	find(dlg, (e) => e.attrs.name === "pa-slot" && String(e.value) === "1").dispatch("change");
	btn("choose_frequency").click();
	pt.levelTuneHz = 436000000;
	btn("verify_frequency").click();
	await tick();
	btn("start").click();
	btn("arm_manual").click();
	await tick();
	pt.levelTrial.end = Date.now() - 1;
	await new Promise((resolve) => setTimeout(resolve, 250));
	find(dlg, (e) => e.id === "pa-level-watts").value = "2";
	btn("record").click();
	btn("review").click();
	btn("save").click();
	await tick();
	assert.equal((await link.patuneLevelSlots())[1].hz, 436000000);
	btn("undo").click();
	btn("verify_frequency").click();
	await tick();
	assert.match(dlg.textContent, /editor.patune.level_slot_will_empty/);
	assert.equal(pt.levelSlotWrites, 1);
	btn("save").click();
	await tick();
	assert.match(dlg.textContent, /editor.patune.level_slot_emptied/);
	assert.doesNotMatch(dlg.textContent, /editor.patune.level_saved /);
	assert.equal(pt.levelSlotWrites, 2);
	assert.deepEqual(await link.patuneLevelSlots(), before);
	dlg.close();
});

test("a missed reading can be repeated without a transmission request or losing earlier levels", async () => {
	const { pt, dlg } = await open(undefined, { fake: { levelGuide: true, levelSlots: "1" } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const input = (id) => find(dlg, (e) => e.id === `pa-level-${id}`);
	const completeTrial = async () => {
		btn("arm_manual").click();
		await tick();
		pt.levelTrial.end = Date.now() - 1;
		await new Promise((resolve) => setTimeout(resolve, 250));
	};
	accept(dlg, false);
	await tick();
	find(dlg, (e) => e.attrs.name === "pa-slot" && String(e.value) === "2").dispatch("change");
	btn("choose_frequency").click();
	btn("verify_frequency").click();
	await tick();
	const [, count] = dlg.all((e) => e.attrs.name === "pa-level-count");
	count.checked = true;
	count.dispatch("change");
	assert.ok(btn("restore_all"));
	btn("start").click();
	await completeTrial();
	input("watts").value = "1.5";
	btn("record").click();
	btn("next").click();
	input("goal").value = "5";
	input("goal").dispatch("input");
	await completeTrial();
	const drive = input("drive").value;
	const requests = pt.levelRequests.length;
	btn("repeat_reading").click();
	assert.equal(pt.levelRequests.length, requests);
	assert.equal(input("drive").value, drive);
	assert.equal(input("goal").value, "5");
	assert.ok(input("watts").disabled);
	await completeTrial();
	input("watts").value = "4";
	btn("record").click();
	btn("next").click();
	for (let i = 2; i < 5; i++) {
		await completeTrial();
		input("watts").value = String(i + 5);
		btn("record").click();
		btn(i === 4 ? "review" : "next").click();
	}
	assert.match(dlg.textContent, /editor.patune.level_change .*1.5/);
	assert.match(dlg.textContent, /editor.patune.level_desired_readback .*5/);
	assert.equal(pt.levelSlotWrites, 0);
	dlg.close();
});

test("zero meter reading offers Check meter and Retry at same drive without auto-increasing drive", async () => {
	assert.equal(nextDrive([{ step: 608, watts: 0 }], 2.5, 450, 1087), null);
	assert.equal(nextDrive([{ step: 608, watts: 0 }], null, 450, 1087), null);
	const { pt, dlg } = await open(undefined, { fake: { levelGuide: true } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const input = (id) => find(dlg, (e) => e.id === `pa-level-${id}`);
	accept(dlg, false);
	await tick();
	await levelChoices(dlg);
	btn("start").click();
	input("goal").value = "2";
	input("goal").dispatch("input");
	btn("arm_manual").click();
	await tick();
	pt.levelTrial.end = Date.now() - 1;
	await new Promise((resolve) => setTimeout(resolve, 250));
	assert.match(dlg.textContent, /editor\.patune\.level_enter_watts/);
	input("watts").value = "0";
	btn("record").click();
	assert.equal(btn("try "), null, "zero output must never auto-suggest increasing drive");
	const checkBtn = btn("check_meter");
	assert.ok(checkBtn);
	const help = find(dlg, (e) => e.className.includes("pa-level-check-meter"));
	assert.equal(help.hidden, true);
	checkBtn.click();
	assert.equal(help.hidden, false);
	const retry = btn("retry_same");
	assert.ok(retry && retry.textContent.includes('"step":608'));
	retry.click();
	await tick();
	assert.deepEqual(pt.levelRequests.at(-1), { level: 0, step: 608, pulse: false });
	assert.equal(pt.levelProfiles.size, 0);
	dlg.close();
});

test("one-click suggestion prepares one manual test, keeps last result visible, and drops stale suggestions", async () => {
	const { pt, dlg } = await open(undefined, { fake: { levelGuide: true } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const input = (id) => find(dlg, (e) => e.id === `pa-level-${id}`);
	accept(dlg, false);
	await tick();
	await levelChoices(dlg);
	btn("start").click();
	input("goal").value = "2.5";
	input("goal").dispatch("input");
	btn("arm_manual").click();
	await tick();
	pt.levelTrial.end = Date.now() - 1;
	await new Promise((resolve) => setTimeout(resolve, 250));
	input("watts").value = "1.5";
	btn("record").click();
	const suggest = btn("try ");
	assert.ok(suggest, "suggested drive appears beside the measured result");
	assert.match(dlg.textContent, /editor\.patune\.level_result .*"step":608,"watts":1\.5/);
	assert.match(dlg.textContent, /editor\.patune\.level_desired_readback .*"target":"2\.5"/);
	// Editing drive manually clears the stale suggestion until drive returns to the measured step.
	input("drive").value = "700";
	input("drive").dispatch("input");
	assert.equal(btn("try "), null, "stale suggestion cleared after manual drive edit");
	input("drive").value = "608";
	input("drive").dispatch("input");
	const freshSuggest = btn("try ");
	assert.ok(freshSuggest);
	const expectedStep = JSON.parse(freshSuggest.textContent.slice(freshSuggest.textContent.indexOf("{"))).step;
	freshSuggest.click();
	await tick();
	assert.deepEqual(pt.levelRequests.at(-1), { level: 0, step: expectedStep, pulse: false });
	assert.equal(pt.levelProfiles.size, 0, "one-click prepare never saves settings");
	assert.match(dlg.textContent, /editor\.patune\.level_result .*"step":608,"watts":1\.5/, "last result stays visible while armed");
	assert.ok(btn("stop_test") && !btn("stop_test").hidden);
	dlg.close();
});

test("dynamic eight-level, aliased four-level, and five-level radios work from radio-reported bounds", async () => {
	// Eight-level radio with a 176-count floor
	const eight = await open(undefined, { fake: {
		levelGuide: true,
		levelTuneHz: 446000000,
		levelModel: () => ({
			names: ["250mW", "500mW", "750mW", "1W", "2W", "3W", "4W", "5W"],
			base: [320, 460, 600, 740, 1020, 1300, 1600, 1950],
			floor: 176,
		}),
	} });
	accept(eight.dlg, false);
	await tick();
	await levelChoices(eight.dlg);
	const opts8 = find(eight.dlg, (e) => e.id === "pa-level-scope").all((e) => e.tagName === "OPTION");
	assert.equal(opts8.length, 8);
	assert.deepEqual(opts8.map((o) => o.textContent), ["250mW", "500mW", "750mW", "1W", "2W", "3W", "4W", "5W"]);
	eight.dlg.close();

	// Four-level radio on 220 MHz where levels 2 and 3 alias to level 1 (10W) — both distinct and repeated alias labels
	const aliased = await open(undefined, { fake: {
		levelGuide: true,
		levelTuneHz: 223500000,
		levelModel: () => ({
			names: ["1W", "10W", "H (10W)", "T (10W)"],
			base: [480, 1440, 1440, 1440],
			floor: 240,
			aliases: [0, 1, 1, 1],
		}),
	} });
	accept(aliased.dlg, false);
	await tick();
	buttonNamed(aliased.dlg, "editor.patune.level_choose_frequency").click();
	buttonNamed(aliased.dlg, "editor.patune.level_verify_frequency").click();
	await tick();
	const opts220 = find(aliased.dlg, (e) => e.id === "pa-level-scope").all((e) => e.tagName === "OPTION");
	assert.deepEqual(opts220.map((o) => o.textContent), ["1W", "10W"]);
	assert.match(aliased.dlg.textContent, /editor\.patune\.level_shared_note .*"name":"10W","shared":"H \(10W\), T \(10W\)"/);
	aliased.dlg.close();

	// Older firmware reporting repeated "10W" alias labels is also disambiguated with level numbers
	const repeated = await open(undefined, { fake: {
		levelGuide: true,
		levelTuneHz: 223500000,
		levelModel: () => ({
			names: ["1W", "10W", "10W", "10W"],
			base: [480, 1440, 1440, 1440],
			floor: 240,
			aliases: [0, 1, 1, 1],
		}),
	} });
	accept(repeated.dlg, false);
	await tick();
	buttonNamed(repeated.dlg, "editor.patune.level_choose_frequency").click();
	buttonNamed(repeated.dlg, "editor.patune.level_verify_frequency").click();
	await tick();
	const optsRep = find(repeated.dlg, (e) => e.id === "pa-level-scope").all((e) => e.tagName === "OPTION");
	assert.deepEqual(optsRep.map((o) => o.textContent), ["1W", "10W"]);
	assert.match(repeated.dlg.textContent, /editor\.patune\.level_duplicate .*name.*10W.*level.*3/);
	assert.match(repeated.dlg.textContent, /editor\.patune\.level_duplicate .*name.*10W.*level.*4/);
	repeated.dlg.close();

	// Five-level radio (L--..H): single-level save leaves the other four levels intact
	const five = await open(undefined, { fake: {
		levelGuide: true,
		levelTuneHz: 446000000,
		levelModel: () => ({
			names: ["L--", "L-", "L", "M", "H"],
			base: [1020, 1104, 1200, 1650, 2100],
			floor: 720,
		}),
	} });
	const btn = (label) => buttonNamed(five.dlg, `editor.patune.level_${label}`);
	accept(five.dlg, false);
	await tick();
	await levelChoices(five.dlg);
	find(five.dlg, (e) => e.id === "pa-level-scope").value = "0";
	btn("start").click();
	find(five.dlg, (e) => e.id === "pa-level-drive").value = "980";
	find(five.dlg, (e) => e.id === "pa-level-drive").dispatch("input");
	btn("arm_manual").click();
	await tick();
	five.pt.levelTrial.end = Date.now() - 1;
	await new Promise((resolve) => setTimeout(resolve, 250));
	find(five.dlg, (e) => e.id === "pa-level-watts").value = "1";
	btn("record").click();
	btn("review").click();
	btn("save").click();
	await tick();
	assert.deepEqual((await five.link.patuneLevelInfo()).levels.map((l) => l.saved), [980, 0, 0, 0, 0]);
	five.dlg.close();
});

test("radios with both legacy guided profiles and level slots open the power table directly from Advanced while older firmware keeps the legacy guide", async () => {
	// Current firmware (both guided and levelGuide): Advanced goes directly to patune-table, not a second guided wizard.
	const modern = await open(undefined, { fake: { guided: true, levelGuide: true } });
	accept(modern.dlg, false);
	await tick();
	buttonNamed(modern.dlg, "editor.patune.advanced").click();
	assert.ok(find(modern.dlg, (e) => e.className === "patune-table"), "Advanced opens the table directly");
	modern.dlg.close();

	// Older firmware (guided only, no levelGuide): falls back cleanly to pa_calibration.js legacy guide.
	const older = await open(undefined, { fake: { guided: true, levelGuide: false } });
	accept(older.dlg, false);
	await tick();
	assert.ok(find(older.dlg, (e) => e.id === "guide-slot"), "older firmware still opens legacy guided calibration");
	older.dlg.close();
});

test("wizard waits for firmware ARMED confirmation before showing ready, and reports refusal cleanly", async () => {
	// Delayed arming: shows level_arming until firmware reports ARMED (state 1).
	const delayed = await open(undefined, { fake: { levelGuide: true } });
	delayed.pt.levelArmDelay = 2;
	const dBtn = (label) => buttonNamed(delayed.dlg, `editor.patune.level_${label}`);
	accept(delayed.dlg, false);
	await tick();
	await levelChoices(delayed.dlg);
	dBtn("start").click();
	dBtn("arm_manual").click();
	await tick();
	assert.match(delayed.dlg.textContent, /editor\.patune\.level_arming/);
	assert.doesNotMatch(delayed.dlg.textContent, /editor\.patune\.level_press_ptt/);
	await new Promise((resolve) => setTimeout(resolve, 180));
	assert.match(delayed.dlg.textContent, /editor\.patune\.level_press_ptt/);
	dBtn("stop_test").click();
	await tick();
	delayed.dlg.close();

	// Firmware refuses to arm (state 4): never claims ready, reports level_trial_failed.
	const denied = await open(undefined, { fake: { levelGuide: true } });
	denied.pt.levelArmState = 4;
	const rBtn = (label) => buttonNamed(denied.dlg, `editor.patune.level_${label}`);
	accept(denied.dlg, false);
	await tick();
	await levelChoices(denied.dlg);
	rBtn("start").click();
	rBtn("arm_manual").click();
	await tick();
	assert.doesNotMatch(denied.dlg.textContent, /editor\.patune\.level_press_ptt/);
	assert.match(denied.dlg.textContent, /editor\.patune\.level_trial_failed/);
	denied.dlg.close();

	// Firmware rejects computer-keyed timed TX (pulse=true) with status 7 (REFUSED).
	const { link } = radio({ levelGuide: true });
	await assert.rejects(() => link.patuneLevelTrial(446000000, 0, 620, 1, true),
		(e) => e instanceof LinkError && e.status === 7);
});

test("uncertain nonzero readings offer Check meter and Retry without auto-increasing drive", async () => {
	assert.equal(isUncertainReading({ step: 608, watts: 0 }, [], 2), true);
	assert.equal(isUncertainReading({ step: 608, watts: 0.03 }, [], null), true);
	assert.equal(isUncertainReading({ step: 608, watts: 0.2 }, [], 5), true);
	assert.equal(isUncertainReading({ step: 700, watts: 1.5 }, [{ step: 608, watts: 1.8 }], 2.5), true);
	assert.equal(isUncertainReading({ step: 608, watts: 1.5 }, [], 2.5), false);
	assert.equal(nextDrive([{ step: 608, watts: 0.15 }], 5, 450, 1087), null);
	assert.equal(nextDrive([{ step: 608, watts: 1.8 }, { step: 700, watts: 1.5 }], 2.5, 450, 1087), null);

	const { pt, dlg } = await open(undefined, { fake: { levelGuide: true } });
	const btn = (label) => buttonNamed(dlg, `editor.patune.level_${label}`);
	const input = (id) => find(dlg, (e) => e.id === `pa-level-${id}`);
	accept(dlg, false);
	await tick();
	await levelChoices(dlg);
	btn("start").click();
	input("goal").value = "5";
	input("goal").dispatch("input");
	btn("arm_manual").click();
	await tick();
	pt.levelTrial.end = Date.now() - 1;
	await new Promise((resolve) => setTimeout(resolve, 250));
	input("watts").value = "0.2";
	btn("record").click();
	assert.match(dlg.textContent, /editor\.patune\.level_uncertain/);
	assert.equal(btn("try "), null, "uncertain reading must never auto-suggest increasing drive");
	const checkBtn = btn("check_meter");
	assert.ok(checkBtn && !checkBtn.hidden);
	const retry = btn("retry_same");
	assert.ok(retry && !retry.hidden && retry.textContent.includes('"step":608'));
	// Nonzero uncertain reading can still be kept if the operator chooses, unlike 0 W.
	assert.equal(btn("review").disabled, false);
	dlg.close();
});

test("tied neighboring presets and all-factory clear over dipping factory levels succeed", async () => {
	const { link } = radio({
		levelGuide: true,
		levelTuneHz: 446000000,
		levelModel: () => ({
			names: ["Low", "Mid", "High"],
			base: [700, 650, 900],
			floor: 500,
		}),
	});
	// Save tied Low=700, Mid=700
	await link.patuneLevelStore(446000000, [700, 700, 0], [0, 0, 0]);
	assert.deepEqual((await link.patuneLevelInfo()).levels.map((l) => l.saved), [700, 700, 0]);
	// Clear all overrides back to dipping factory calibration (700, 650, 900)
	await link.patuneLevelStore(446000000, [0, 0, 0], [700, 700, 0]);
	assert.deepEqual((await link.patuneLevelInfo()).levels.map((l) => l.saved), [0, 0, 0]);
});

test("dipping factory table 600/900/800 rejects worsened dips and overrides above nominal top, while all-zero restore succeeds", async () => {
	const { link } = radio({
		levelGuide: true,
		levelTuneHz: 446000000,
		levelModel: () => ({
			names: ["Low", "Mid", "High"],
			base: [600, 900, 800],
			floor: 400,
		}),
	});
	// Rejects worsening dip (700 following 900) and top drive 900 against nominal top 800.
	await assert.rejects(() => link.patuneLevelTrial(446000000, 2, 700, 1, false),
		(e) => e instanceof LinkError && e.status === 2);
	await assert.rejects(() => link.patuneLevelTrial(446000000, 2, 900, 2, false),
		(e) => e instanceof LinkError && e.status === 2);
	await assert.rejects(() => link.patuneLevelStore(446000000, [0, 0, 700], [0, 0, 0]),
		(e) => e instanceof LinkError && e.status === 2);
	await assert.rejects(() => link.patuneLevelStore(446000000, [0, 0, 900], [0, 0, 0]),
		(e) => e instanceof LinkError && e.status === 2);
	await assert.rejects(() => link.patuneLevelStore(446000000, [0, 750, 900], [0, 0, 0]),
		(e) => e instanceof LinkError && e.status === 2);
	// Monotonic fix within [600, 800] succeeds, and all-zero factory restore always succeeds.
	await link.patuneLevelStore(446000000, [0, 700, 750], [0, 0, 0]);
	assert.deepEqual((await link.patuneLevelInfo()).levels.map((l) => l.saved), [0, 700, 750]);
	await link.patuneLevelStore(446000000, [0, 0, 0], [0, 700, 750]);
	assert.deepEqual((await link.patuneLevelInfo()).levels.map((l) => l.saved), [0, 0, 0]);
});

test("UART silent link loss disarms armed trial on keepalive expiry and wizard recovers cleanly on link drop", async () => {
	// Silent UART link loss: host stops polling LEVEL_INFO(token); keepalive expiry disarms before later PTT.
	const { link, pt } = radio({ levelGuide: true, levelLeaseMs: 80 });
	await link.patuneLevelTrial(446000000, 0, 620, 7, false);
	assert.equal((await link.patuneLevelInfo(7)).trial, 1);
	await new Promise((resolve) => setTimeout(resolve, 40));
	assert.equal((await link.patuneLevelInfo(7)).trial, 1, "keepalive poll renews active lease");
	await new Promise((resolve) => setTimeout(resolve, 110));
	assert.equal(pt.consumeLevelTrial(), 0, "later PTT cannot reuse stale armed trial after silent link loss");
	assert.equal((await link.patuneLevelInfo(7)).trial, 4, "trial is disarmed (REFUSED) on lease expiry");

	// Wizard polling error (unplugged cable): stop() still clears active trial and restores wizard controls.
	const broken = await open(undefined, { fake: { levelGuide: true } });
	const bBtn = (label) => buttonNamed(broken.dlg, `editor.patune.level_${label}`);
	accept(broken.dlg, false);
	await tick();
	await levelChoices(broken.dlg);
	bBtn("start").click();
	let reads = 0;
	const origAnswer = broken.pt.answer.bind(broken.pt);
	broken.pt.answer = (p) => {
		if (p[0] === 8 && p.length === 2 && ++reads >= 2) throw new Error("unplugged");
		if (p[0] === 9 && reads >= 2) throw new Error("unplugged");
		return origAnswer(p);
	};
	bBtn("arm_manual").click();
	await tick();
	assert.match(broken.dlg.textContent, /editor\.patune\.level_press_ptt/);
	await new Promise((resolve) => setTimeout(resolve, 300));
	assert.match(broken.dlg.textContent, /editor\.patune\.level_link_error/);
	assert.equal(bBtn("arm_manual").disabled, false, "wizard controls recover instead of wedging active trial");
	broken.dlg.close();
});

test("editor clears previously saved non-zero overrides on empty-bounds levels via single-level and restore-all", async () => {
	// Dipping factory table 600/900/800 leaves High (level 2) with empty tunable bounds (min=0, max=0).
	// Case A: saved overrides on Low (650) and empty-bounds High (750) -> single-level Restore clears High cleanly.
	const model = () => ({ names: ["Low", "Mid", "High"], base: [600, 900, 800], floor: 400 });
	const single = await open(undefined, { fake: { levelGuide: true, levelModel: model } });
	single.pt.levelProfiles.set(446000000, [650, 0, 750]);
	const sBtn = (label) => buttonNamed(single.dlg, `editor.patune.level_${label}`);
	accept(single.dlg, false);
	await tick();
	await levelChoices(single.dlg);
	const scope = find(single.dlg, (e) => e.id === "pa-level-scope");
	assert.deepEqual(scope.all((e) => e.tagName === "OPTION").map((o) => o.attrs.value), [0, 1, 2],
		"saved empty-bounds level stays selectable for per-level restore");
	scope.value = "2";
	scope.dispatch("change");
	assert.equal(sBtn("start").disabled, true, "cannot start tuning on an empty-bounds level");
	assert.equal(sBtn("restore").disabled, false, "per-level restore stays enabled for saved empty-bounds level");
	sBtn("restore").click();
	assert.match(single.dlg.textContent, /editor\.patune\.level_restore_level/);
	sBtn("save").click();
	await tick();
	assert.deepEqual((await single.link.patuneLevelInfo()).levels.map((l) => l.saved), [650, 0, 0]);
	single.dlg.close();

	// Case B: ONLY empty-bounds High (750) is saved -> Restore all (Back to factory) clears it cleanly.
	const onlyEmpty = await open(undefined, { fake: { levelGuide: true, levelModel: model } });
	onlyEmpty.pt.levelProfiles.set(446000000, [0, 0, 750]);
	const aBtn = (label) => buttonNamed(onlyEmpty.dlg, `editor.patune.level_${label}`);
	accept(onlyEmpty.dlg, false);
	await tick();
	await levelChoices(onlyEmpty.dlg);
	const [oneRadio, allRadio] = onlyEmpty.dlg.all((e) => e.attrs.name === "pa-level-count");
	oneRadio.checked = false;
	allRadio.checked = true;
	allRadio.dispatch("change");
	assert.equal(aBtn("restore_all").disabled, false, "restore-all stays enabled when only empty-bounds level is saved");
	aBtn("restore_all").click();
	aBtn("save").click();
	await tick();
	assert.deepEqual((await onlyEmpty.link.patuneLevelInfo()).levels.map((l) => l.saved), [0, 0, 0]);
	onlyEmpty.dlg.close();
});


// ---- Power tuning where the radio calibrates itself (item 134) ----


const { offersPowerTuning, connPatune, connPatuneRead, patuneKnown, patuneKey } = await import("../static/js/editor/patune.js");
const ROOT = fileURLToPath(new URL("../..", import.meta.url));

// What a build's PATUNE INFO says, as a fake radio: the guide, the menu and whether the menu is its only calibration
// (menuOnly null: a menu build from before patune.menu_only, such as 2e549e418)
const infoOf = (opts) => radio({ levelGuide: true, ...opts }).link.patuneInfo();

test("Power tuning: offered by PATUNE INFO, except where the radio's menu is its only calibration", async () => {
	// a menu build whose menu is its only calibration (menu_only=1)
	assert.equal(offersPowerTuning(await infoOf({ levelMenu: true, menuOnly: 1 })), false);
	// another radio built with the menu (CONFIG_PA_LEVEL_MENU=y, menu_only=0) keeps the page
	assert.equal(offersPowerTuning(await infoOf({ levelMenu: true, menuOnly: 0 })), true);
	// a menu build from before the key (2e549e418): the one radio with the menu then
	assert.equal(offersPowerTuning(await infoOf({ levelMenu: true })), false);
	// the default build of every other radio, and a build with the menu off
	assert.equal(offersPowerTuning(await infoOf({})), true);
	assert.equal(offersPowerTuning(await radio({}).link.patuneInfo()), true);
	// firmware without power tuning
	assert.equal(offersPowerTuning(null), false);
});

// Review of 1ecc8fb16, finding 2: a PATUNE INFO read that times out is asked again at the next codeplug operation,
// never kept as "no power tuning" for the rest of the connection
test("Power tuning: a failed PATUNE INFO read is asked again until the radio answers", async () => {
	const conn = { probe: { features: "FM,PA_TUNE" } };
	const info = await infoOf({});
	let asked = 0, failures = 0, answer = Promise.reject(new Error("timeout"));
	answer.catch(() => {});
	const query = () => { asked++; return answer; };
	assert.equal(await connPatune(conn, query, () => failures++), null);
	assert.equal(conn.patune, undefined);
	assert.equal(offersPowerTuning(conn.patune), false);
	answer = Promise.resolve(info);
	assert.equal(await connPatune(conn, query, () => failures++), info);	// the next operation
	assert.equal(offersPowerTuning(conn.patune), true);
	assert.equal(await connPatune(conn, query), info);	// answered: not asked again
	assert.deepEqual([asked, failures], [2, 1]);
	// a radio's own answer of none is kept, and a radio without PA_TUNE is never asked
	const none = { probe: { features: "FM,PA_TUNE" } };
	assert.equal(await connPatune(none, async () => null), null);
	assert.equal(await connPatune(none, () => assert.fail("asked again")), null);
	const off = { probe: { features: "FM" } };
	assert.equal(await connPatune(off, () => assert.fail("asked")), null);
});

// Review of 7d12921be, the blocker: one programming cable, a menu-only radio swapped for one that offers Power
// tuning and back (app.js onLine: a new chip UID and its own VERSION). Each radio is asked for its own PATUNE INFO,
// so the Radio tab's button follows the radio on the line both ways
test("Power tuning: a radio swapped on the same cable is asked for its own PATUNE INFO", async () => {
	const menuOnly = await infoOf({ levelMenu: true, menuOnly: 1 }), tuning = await infoOf({});
	const radios = {
		A: { probe: { board: "RADIO", git: "aaa", features: "FM,PA_TUNE,PA_LEVEL_MENU" }, info: menuOnly },
		B: { probe: { board: "RADIO", git: "bbb", features: "FM,PA_TUNE" }, info: tuning },
	};
	let online = "A", asked = [];
	const query = async () => { asked.push(online); return radios[online].info; };
	// connect(): the first radio, its UID not read yet
	const c = { probe: radios.A.probe, uid: null };
	assert.equal(offersPowerTuning(await connPatune(c, query)), false);
	// onLine() before the read: the same radio, now with its UID
	c.uid = "uid-A";
	assert.equal(offersPowerTuning(await connPatune(c, query)), false);
	// the radio swapped for one that offers Power tuning, then the read
	online = "B";
	Object.assign(c, { uid: "uid-B", probe: radios.B.probe });
	assert.equal(offersPowerTuning(await connPatune(c, query)), true);
	assert.equal(offersPowerTuning(await connPatune(c, query)), true);	// the next operation: kept
	// and back to the menu-only radio
	online = "A";
	Object.assign(c, { uid: "uid-A", probe: radios.A.probe });
	assert.equal(offersPowerTuning(await connPatune(c, query)), false);
	assert.deepEqual(asked, ["A", "A", "B", "A"]);
	// firmware without a chip UID: the radio's VERSION still tells another build apart
	const n = { probe: radios.B.probe, uid: null };
	online = "B";
	assert.equal(offersPowerTuning(await connPatune(n, query)), true);
	online = "A";
	n.probe = radios.A.probe;
	assert.equal(offersPowerTuning(await connPatune(n, query)), false);
	// app.js: onLine takes the new radio's VERSION and asks for its PATUNE INFO after it has the UID
	const app = readFileSync(new URL("../static/js/editor/app.js", import.meta.url), "utf8");
	const onLine = app.slice(app.indexOf("async function onLine(c)"), app.indexOf("\n}\n", app.indexOf("async function onLine(c)")));
	assert.match(onLine, /c\.probe = c\.transport\.probe;/);
	assert.match(onLine, /c\.uid = uid;\n\tawait askPatune\(c\);/);
});

// app.js's openPowerTuning with what it calls (onLine, askPatune) from the page's source, against a programming
// cable that stays open: the radio on it is swapped, and Power tuning is opened before anything else asks the radio
async function openAfterSwap(from, to, { timeouts = 0 } = {}) {
	const app = readFileSync(new URL("../static/js/editor/app.js", import.meta.url), "utf8");
	const fn = (head) => {
		const at = app.indexOf(head);
		assert.ok(at >= 0, head);
		return app.slice(at, app.indexOf("\n}\n", at) + 3);
	};
	const code = [fn("function openPowerTuning()"), fn("async function onLine(c)"), fn("async function askPatune(c)")].join("\n");
	const { runInNewContext } = await import("node:vm");
	const { usableUid } = await import("../static/js/editor/identity.js");
	let online = from;
	const seen = { said: [], dialog: null, refreshed: 0, asked: [], buttons: [] };
	let late = 0;	// INFO reads that time out after the swap
	const link = {
		patuneInfo: async () => {
			seen.asked.push(online.uid);
			if (late > 0) {
				late--;
				throw new Error("no answer");
			}
			return online.info && structuredClone(online.info);	// a new answer at each read, as the link's
		},
		patuneGet: async () => ({ rows: [] }),
	};
	const tr = {
		link, fast: null, radio: from.radio, probe: from.probe,
		async who() { this.radio = online.radio; this.probe = online.probe; return online.uid; },
	};
	const c = { transport: tr, radio: from.radio, probe: from.probe, image: null, uid: from.uid, cable: true, dbKnown: false };
	await connPatune(c, link.patuneInfo);	// as connect() and the last read left it, for the first radio
	const S = { conn: c, sim: false, radios: [] };
	online = to;	// the swap: nothing has asked the new radio yet
	late = timeouts;
	const ctx = {
		S, usableUid, connPatune, connPatuneRead, offersPowerTuning, LinkError, console,
		exclusive: (go) => go(), connect: async () => S.conn, sizedRadio: (x) => x.radio, loadRadioImage: async () => null,
		diag: { note() {} }, refresh: () => { seen.refreshed++; seen.buttons.push(offersPowerTuning(S.conn.patune)); }, fail: async (stage, e) => { throw e; },
		t: (key, args) => `${key}${args?.radio ? ` ${args.radio}` : ""}`, say: (text) => { seen.said.push(text); },
		patuneDialog: (opts) => { seen.dialog = opts; }, radioError: () => null,
	};
	const open = () => runInNewContext(`${code}\nopenPowerTuning()`, ctx);
	await open();
	return { c, seen, open, radio: to };
}

test("Power tuning: opened right after a swap on the same cable, it is the new radio's", async () => {
	const menuOnly = { uid: "uid-A", radio: { id: "menu", name: "Menu radio" }, probe: { board: "MENU", git: "aaa",
		features: "FM,PA_TUNE,PA_LEVEL_MENU", version: { release: "v1.0.0" } }, info: await infoOf({ levelMenu: true, menuOnly: 1 }) };
	const tuning = { uid: "uid-B", radio: { id: "tune", name: "Tuning radio" }, probe: { board: "TUNE", git: "bbb",
		features: "FM,PA_TUNE", version: { release: "v2.0.0" } }, info: await infoOf({}) };
	// from a radio that offers Power tuning (its button shown) to one whose menu is its only calibration: the page names
	// the new radio, and the button goes with the Radio tab drawn again
	let { c, seen } = await openAfterSwap(tuning, menuOnly);
	assert.deepEqual(seen.said, ["editor.patune.menu_radio Menu radio"]);
	assert.equal(seen.dialog, null);
	assert.ok(seen.refreshed > 0);
	assert.equal(c.radio.name, "Menu radio");
	assert.equal(offersPowerTuning(c.patune), false);
	// the other way: the dialog, and the backup it saves, carry the new radio's board and firmware
	({ c, seen } = await openAfterSwap(menuOnly, tuning));
	assert.deepEqual(seen.said, []);
	assert.deepEqual({ ...seen.dialog?.radio }, { board: "TUNE", name: "Tuning radio", firmware: "v2.0.0" });
	assert.equal(offersPowerTuning(c.patune), true);
	assert.ok(seen.refreshed > 0);
	assert.deepEqual(seen.asked.slice(1), ["uid-B", "uid-B"]);	// its own INFO for the tab's button, then the page's own
});

test("Power tuning: an INFO read that timed out after a swap, then answered, keeps the answer for the Radio tab", async () => {
	const menuOnly = { uid: "uid-A", radio: { id: "menu", name: "Menu radio" }, probe: { board: "MENU", git: "aaa",
		features: "FM,PA_TUNE,PA_LEVEL_MENU", version: { release: "v1.0.0" } }, info: await infoOf({ levelMenu: true, menuOnly: 1 }) };
	const tuning = { uid: "uid-B", radio: { id: "tune", name: "Tuning radio" }, probe: { board: "TUNE", git: "bbb",
		features: "FM,PA_TUNE", version: { release: "v2.0.0" } }, info: await infoOf({}) };
	// onLine's ask times out, the page's own read answers: the dialog opens, and the tab is drawn with the button
	const { c, seen } = await openAfterSwap(menuOnly, tuning, { timeouts: 1 });
	assert.deepEqual(seen.asked.slice(1), ["uid-B", "uid-B"]);
	assert.equal(seen.dialog?.radio?.board, "TUNE");
	assert.equal(offersPowerTuning(c.patune), true);
	assert.equal(seen.buttons.at(-1), true);
	// both reads time out: the page's error, no dialog, and the tab without the button until an answer
	const both = await openAfterSwap(menuOnly, tuning, { timeouts: 2 }).catch((e) => e);
	assert.equal(both?.message, "no answer");
});

// The Radio tab's Power tuning section (app.js powerTuningPart, askPatune, onLine) with the tab shown, the radio on the
// line from: each drawing of the tab is recorded (seen.draws: whether it had the button). swap(to): another radio on
// the same open cable; late: INFO reads that time out from now; clock: Date.now()
async function radioTabOn(from) {
	const app = readFileSync(new URL("../static/js/editor/app.js", import.meta.url), "utf8");
	const fn = (head) => {
		const at = app.indexOf(head);
		assert.ok(at >= 0, head);
		return app.slice(at, app.indexOf("\n}\n", at) + 3);
	};
	const code = [fn("const radioTabSays = "), fn("const PATUNE_RETRY_MS = "), fn("async function onLine(c)"),
		fn("async function askPatune(c)"), fn("let radioBusy = false;")].join("\n");
	const { runInNewContext } = await import("node:vm");
	const { usableUid } = await import("../static/js/editor/identity.js");
	let online = from;
	const seen = { asked: [], draws: [] };
	const state = { late: 0, clock: 1000 };
	const link = {
		patuneInfo: async () => {
			seen.asked.push(online.uid);
			if (state.late > 0) {
				state.late--;
				throw new Error("no answer");
			}
			return online.info && structuredClone(online.info);
		},
	};
	const tr = {
		link, fast: null, radio: from.radio, probe: from.probe,
		async who() { this.radio = online.radio; this.probe = online.probe; return online.uid; },
	};
	const c = { transport: tr, radio: from.radio, probe: from.probe, image: null, uid: from.uid, cable: true, dbKnown: false };
	const S = { conn: c, tab: "radio" };
	const ctx = {
		S, usableUid, connPatune, offersPowerTuning, patuneKnown, patuneKey, console,
		Date: { now: () => state.clock }, sizedRadio: (x) => x.radio, loadRadioImage: async () => null, diag: { note() {} },
		t: (key) => key, h: (tag, attrs, ...kids) => ({ tag, kids }), button: (label) => ({ button: label }),
		openPowerTuning: () => {},
		// one timer at a time, as the tab keeps: run by wait()
		setTimeout: (go, ms) => { state.timer = { go, at: state.clock + ms }; return state.timer; },
		clearTimeout: (id) => { if (id && state.timer === id) state.timer = null; },
	};
	// the tab drawn: its Power tuning section, the button in it or not
	const draw = () => {
		const part = runInNewContext("powerTuningPart()", ctx);
		seen.draws.push(part.some((x) => x.kids?.some((k) => k.button === "editor.patune.open")));
	};
	ctx.refresh = draw;
	runInNewContext(code, ctx);
	// the tab's own ask, started in the background
	const settle = async () => { for (let i = 0; i < 10; i++) await new Promise((r) => setImmediate(r)); };
	// connect() and a codeplug operation, each one radio operation (exclusive)
	// ms pass with the tab shown and nothing drawn: a timer due by then runs
	const wait = async (ms) => {
		state.clock += ms;
		const timer = state.timer;
		if (timer && timer.at <= state.clock) {
			state.timer = null;
			timer.go();
		}
		await settle();
	};
	return {
		c, seen, state, draw, settle, wait,
		busy: (on) => runInNewContext(`radioBusy = ${on}`, ctx),
		leave: () => { S.tab = "channels"; },
		connect: async () => { await settle(); await runInNewContext("exclusive(() => askPatune(S.conn))", ctx); },
		// another radio on the same open cable, noticed by a codeplug operation
		swap: async (to) => { await settle(); online = to; await runInNewContext("exclusive(() => onLine(S.conn))", ctx); },
		// another radio on the same open cable, and nothing else done
		plug: (to) => { online = to; },
	};
}

test("Power tuning: the Radio tab is drawn again for the radio on the line after a swap or a failed INFO", async () => {
	const menuOnly = { uid: "uid-A", radio: { id: "menu", name: "Menu radio" }, probe: { board: "MENU", git: "aaa",
		features: "FM,PA_TUNE,PA_LEVEL_MENU", version: { release: "v1.0.0" } }, info: await infoOf({ levelMenu: true, menuOnly: 1 }) };
	const tuning = { uid: "uid-B", radio: { id: "tune", name: "Tuning radio" }, probe: { board: "TUNE", git: "bbb",
		features: "FM,PA_TUNE", version: { release: "v2.0.0" } }, info: await infoOf({}) };

	// a radio whose menu is its only calibration, then a tuning radio on the same cable: the swap, noticed by a
	// codeplug operation, draws the tab again with the button
	let tab = await radioTabOn(menuOnly);
	await tab.connect();
	tab.draw();
	assert.equal(tab.seen.draws.at(-1), false);
	await tab.swap(tuning);
	await tab.settle();
	assert.equal(tab.seen.draws.at(-1), true);
	// and back: the button goes
	await tab.swap(menuOnly);
	await tab.settle();
	assert.equal(tab.seen.draws.at(-1), false);

	// the same swap with the tab open and nothing else done: the tab asks the cable's radio again, and its new UID gets
	// its own INFO and the button, within one retry window
	tab = await radioTabOn(menuOnly);
	await tab.connect();
	tab.draw();
	await tab.settle();
	assert.equal(tab.seen.draws.at(-1), false);
	const asked = tab.seen.asked.length;
	tab.plug(tuning);
	await tab.wait(5000);
	assert.deepEqual(tab.seen.asked.slice(asked), ["uid-B"]);
	assert.equal(tab.seen.draws.at(-1), true);
	assert.equal(tab.c.uid, "uid-B");
	// and back to the menu radio: the button goes at the next window
	tab.plug(menuOnly);
	await tab.wait(5000);
	assert.equal(tab.seen.draws.at(-1), false);
	// the same radio stays: its INFO is not asked again
	const kept = tab.seen.asked.length;
	await tab.wait(5000);
	assert.equal(tab.seen.asked.length, kept);

	// INFO timed out at the connection: the tab asks again itself, and draws the button with the answer
	tab = await radioTabOn(tuning);
	tab.state.late = 1;
	await tab.connect();
	assert.equal(tab.c.patune, undefined);
	tab.draw();
	await tab.settle();
	assert.deepEqual(tab.seen.asked, ["uid-B", "uid-B"]);
	assert.equal(tab.seen.draws.at(-1), true);
	// once answered, drawing the tab asks nothing
	tab.draw();
	await tab.settle();
	assert.equal(tab.seen.asked.length, 2);

	// the tab's own ask times out too: asked again only after PATUNE_RETRY_MS, never at every drawing
	tab = await radioTabOn(tuning);
	tab.state.late = 2;
	await tab.connect();
	tab.draw();
	await tab.settle();
	tab.draw();
	await tab.settle();
	assert.equal(tab.seen.asked.length, 2);
	assert.equal(tab.seen.draws.at(-1), false);
	tab.state.clock += 5000;
	tab.draw();
	await tab.settle();
	assert.equal(tab.seen.asked.length, 3);
	assert.equal(tab.seen.draws.at(-1), true);

	// both time out and the tab stays open, drawn no more: its timer asks again once the window has passed
	tab = await radioTabOn(tuning);
	tab.state.late = 2;
	await tab.connect();
	tab.draw();
	await tab.settle();
	assert.equal(tab.seen.asked.length, 2);
	const draws = tab.seen.draws.length;
	await tab.wait(4000);
	assert.equal(tab.seen.asked.length, 2);	// not before the window
	await tab.wait(1000);
	assert.equal(tab.seen.asked.length, 3);
	assert.ok(tab.seen.draws.length > draws);
	assert.equal(tab.seen.draws.at(-1), true);
	await tab.wait(10000);
	assert.equal(tab.seen.asked.length, 3);	// answered: nothing more
	// a timer that comes while another operation has the radio waits for the next window
	tab = await radioTabOn(tuning);
	tab.state.late = 2;
	await tab.connect();
	tab.draw();
	await tab.settle();
	tab.busy(true);
	await tab.wait(5000);
	assert.equal(tab.seen.asked.length, 2);
	tab.busy(false);
	await tab.wait(5000);
	assert.equal(tab.seen.asked.length, 3);
	assert.equal(tab.seen.draws.at(-1), true);
	// the tab left: no ask
	tab = await radioTabOn(tuning);
	tab.state.late = 2;
	await tab.connect();
	tab.draw();
	await tab.settle();
	tab.leave();
	await tab.wait(10000);
	assert.equal(tab.seen.asked.length, 2);
});

test("Power tuning: a band the radio ignored is read again after a store or clear, and at each opening", async () => {
	const ignoredInfo = await radio({ ignored: [0] }).link.patuneInfo(), plainInfo = await radio({}).link.patuneInfo();
	assert.equal(ignoredInfo.bands[0].ignored, true);
	assert.equal(plainInfo.bands[0].ignored, false);
	const tuning = { uid: "uid-B", radio: { id: "tune", name: "Tuning radio" }, probe: { board: "TUNE", git: "bbb",
		features: "FM,PA_TUNE", version: { release: "v2.0.0" } }, info: ignoredInfo };
	// the same radio on the line: the page opens with the band ignored
	const { c, seen, open, radio: on } = await openAfterSwap(tuning, tuning);
	assert.equal(seen.dialog.info.bands[0].ignored, true);
	// the dialog's store or clear, then its read of every band: the radio no longer ignores the band
	on.info = plainInfo;
	await seen.dialog.reload();
	assert.equal(seen.dialog.info.bands[0].ignored, false);
	// opening the page again on the same connection asks the radio, not the answer kept from before
	on.info = ignoredInfo;
	await open();
	assert.equal(seen.dialog.info.bands[0].ignored, true);
	on.info = plainInfo;
	await open();
	assert.equal(seen.dialog.info.bands[0].ignored, false);
	assert.equal(c.patune.bands[0].ignored, false);	// kept for the Radio tab
	// an INFO that fails after the store keeps the flags, and the bands are still read
	on.info = null;
	const failing = c.transport.link.patuneInfo;
	c.transport.link.patuneInfo = async () => { throw new Error("no answer"); };
	assert.ok(await seen.dialog.reload());
	assert.equal(seen.dialog.info.bands[0].ignored, false);
	c.transport.link.patuneInfo = failing;
});

test("Power tuning: the Radio tab's button and the page decide from the same PATUNE INFO", () => {
	const app = readFileSync(new URL("../static/js/editor/app.js", import.meta.url), "utf8");
	// read for each connection through connPatune, at the connection and again at each operation until one answer
	assert.match(app, /S\.conn = \{ transport: tr,[^\n]*\n\t\tawait askPatune\(S\.conn\);/);
	assert.match(app, /if \(S\.conn\) \{\n\t\tawait askPatune\(S\.conn\);[^\n]*\n\t\treturn S\.conn;/);
	assert.match(app, /const info = await connPatune\(c, \(\) => c\.transport\.link\.patuneInfo\(\)/);
	// no answer of its own is cached for a failed read
	assert.doesNotMatch(app, /patuneInfo\(\)\.catch\(/);
	assert.match(app, /if \(!patuneKnown\(c\) \|\| !offersPowerTuning\(c\.patune\)\) return \[\];/);
	assert.match(app, /if \(!offersPowerTuning\(info\)\) return say\(t\("editor\.patune\.menu_radio"/);
	// never from VERSION's features, which a menu build before the flag doesn't carry
	assert.doesNotMatch(app, /offersPowerTuning\(p\?\.features\)|includes\("PA_LEVEL_MENU"\)\) .*patune/);
	assert.doesNotMatch(app, /info\.levelMenu\) return/);
});

// A build's switches and its menu-only flag as the compiler gets it (config/crucible.mk print-pa-menu-only), from
// make; null without make
function buildConfig(board, ...vars) {
	const r = spawnSync("make", ["-s", "-C", ROOT, `BOARD=${board}`, ...vars, "print-config", "print-pa-menu-only"], { encoding: "utf8" });
	if (r.status !== 0) return null;
	return new Set(r.stdout.split(/\s+/).filter((kv) => kv.endsWith("=y")).map((kv) => kv.slice(0, -2)));
}

// crucible.toml [pa_menu] boards: the radios whose builds ship the calibration menu, menu only
function menuBoards(toml) {
	const m = toml.match(/^\[pa_menu\]\s*\nboards = (\[[^\]]*\])/m);
	assert.ok(m, "crucible.toml [pa_menu] boards");
	return JSON.parse(m[1]);
}

// The PATUNE INFO that build sends (core/debuglink/debuglink_patune.c, pinned by tests/host paTuneDlTest): the menu
// keys from a build with the guide and the menu, menu_only from the radio's flag
async function buildInfo(on) {
	if (!on.has("PA_TUNE") && !on.has("PA_LEVEL_GUIDE")) return null;
	const menu = on.has("PA_LEVEL_GUIDE") && on.has("PA_LEVEL_MENU");
	return infoOf({ levelGuide: on.has("PA_LEVEL_GUIDE"), levelMenu: menu, menuOnly: menu ? (on.has("PA_MENU_ONLY") ? 1 : 0) : null });
}

test("Power tuning: each Crucible radio, with the menu as built, on and off, by its build's flag", async (t) => {
	const toml = readFileSync(new URL("../../crucible.toml", import.meta.url), "utf8");
	const boards = JSON.parse(toml.match(/^\[radios\]\s*\nboards = (\[[^\]]*\])/m)[1]);
	const hidden = [], menuKept = [], menuDefault = [];
	for (const board of boards) {
		for (const vars of [[], ["CONFIG_PA_LEVEL_MENU=y"], ["CONFIG_PA_LEVEL_MENU=n"]]) {
			const on = buildConfig(board, ...vars);
			if (on === null) return t.skip("make print-config is not available");
			const name = [board, ...vars].join(" ");
			const menuOnly = on.has("PA_LEVEL_MENU") && on.has("PA_MENU_ONLY");
			// every radio has power tuning or the guide: each keeps the page unless its menu build says menu only
			assert.equal(offersPowerTuning(await buildInfo(on)), !menuOnly, name);
			if (vars.length === 0 && menuOnly) hidden.push(board);
			if (vars.length === 0 && on.has("PA_LEVEL_MENU")) menuDefault.push(board);
			if (on.has("PA_LEVEL_MENU") && !on.has("PA_MENU_ONLY")) menuKept.push(name);
			// a build with the menu off keeps the page
			if (vars[0] === "CONFIG_PA_LEVEL_MENU=n") assert.ok(!menuOnly, name);
		}
	}
	// config/crucible.mk marks one radio's menu build menu only, and only that radio's default build loses the page.
	// Which radio is pinned by crucible.toml [pa_menu] (item 134, Dave, 2026-12-23), by board, so the menu or the flag
	// moving to another board in config/crucible.mk alone fails here
	const pinned = menuBoards(toml);
	assert.equal(pinned.length, 1, `[pa_menu] boards: ${pinned.join(", ")}`);
	assert.deepEqual(hidden, pinned, `hidden on ${hidden.join(", ")}`);
	assert.deepEqual(menuDefault, pinned, `the menu by default on ${menuDefault.join(", ")}`);
	// the other radios built with the menu keep the page
	assert.ok(menuKept.length >= 1, "a radio built with the menu keeps the page");
	assert.ok(menuKept.every((n) => !n.startsWith(`${hidden[0]} `)), menuKept.join(", "));
});

// Review of 5a7c0cf66, finding 1: the menu on a radio that doesn't ship it is an explicit override only. Every other
// Crucible radio leaves it off by default and out of its maximal build. A board whose override was measured says so
// in its board.mk, where the override would be made: not shipped, and what the stack check found short. config/crucible.mk
// names each such board, and so does the radio's hardware page
test("Power calibration menu: shipped on its own radios only, a measured override documented as not shipped", (t) => {
	const toml = readFileSync(new URL("../../crucible.toml", import.meta.url), "utf8");
	const boards = JSON.parse(toml.match(/^\[radios\]\s*\nboards = (\[[^\]]*\])/m)[1]);
	const pinned = menuBoards(toml);
	const mk = readFileSync(new URL("../../config/crucible.mk", import.meta.url), "utf8");
	const noted = [];
	for (const board of boards.filter((b) => !pinned.includes(b))) {
		const on = buildConfig(board);
		if (on === null) return t.skip("make print-config is not available");
		assert.ok(!on.has("PA_LEVEL_MENU"), `${board}: the menu by default`);
		const r = spawnSync("make", ["-s", "-C", ROOT, `BOARD=${board}`, "print-maximal-skip"], { encoding: "utf8" });
		assert.equal(r.status, 0, `${board}: print-maximal-skip`);
		assert.ok(r.stdout.split(/\s+/).includes("PA_LEVEL_MENU"), `${board}: the menu in its maximal build`);
		const own = readFileSync(new URL(`../../boards/${board}/board.mk`, import.meta.url), "utf8");
		if (!/CONFIG_PA_LEVEL_MENU=y/.test(own)) continue;
		const m = own.match(/calibration menu \(CONFIG_PA_LEVEL_MENU[^]*?not shipped[^]*?CONFIG_PA_LEVEL_MENU=y[^]*?stack check[^]*?host task is (\d+) bytes short and the UI task (\d+)/);
		assert.ok(m, `${board}/board.mk: the override's note`);
		noted.push(board);
		const short = new RegExp(`\\(${board}\\)[^]*?host task ${m[1]} bytes\\s*\\n?#?\\s*short and the UI task ${m[2]}`);
		assert.match(mk, short, `config/crucible.mk on ${board}`);
		const page = readdirSync(new URL("../../docs/spec/", import.meta.url)).filter((f) => f.startsWith("hardware-"))
			.map((f) => readFileSync(new URL(`../../docs/spec/${f}`, import.meta.url), "utf8"))
			.find((d) => d.includes(`\`${board}\``) && d.includes("explicit `CONFIG_PA_LEVEL_MENU=y`"));
		assert.ok(page && page.includes(`the host task is ${m[1]} bytes short and the UI task ${m[2]}`), `${board}: its hardware page`);
	}
	assert.ok(noted.length >= 1, "a board with a measured override");
});
