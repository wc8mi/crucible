// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's calibration backup and restore (editor/pa_calfile.js, editor/cal_backup.js): the radio's
// slots saved to a crucible-calibration/1 file and loaded back, against a simulated radio (codeplug/fakepatune.js) that
// keeps the firmware's rules for a slot write. Three slots, or four with the 10 MHz blocks; a file from Crucible
// 0.15.10 loads; a file with a fourth slot in use is refused by a three-slot radio. Run with site/tests/run.sh.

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

const { Link } = await import("../static/js/flasher/link.js");
const { FakeCpsRadio } = await import("../static/js/codeplug/fakecps.js");
const { FakePaTune } = await import("../static/js/codeplug/fakepatune.js");
const { calibrationDialog } = await import("../static/js/editor/cal_backup.js");

const t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);

function radio(opts = {}) {
	const pt = new FakePaTune(opts);
	const link = new Link(new FakeCpsRadio({ board: "Test", patune: pt }).stream(), { timeout: 200 });
	return { pt, link };
}

const buttonNamed = (dlg, key) => dlg.find((e) => e.tagName === "BUTTON" && e.textContent.startsWith(key));
const tick = async () => { for (let i = 0; i < 20; i++) await new Promise((r) => setTimeout(r, 0)); };

// ---- a radio that calibrates itself (level_menu, docs/spec/ui.md 2.8): the page keeps the files of its slots ----

const { readCalibration, writeCalibration, parseCalibration, planWrites, clearSlot, showCalibrationFiles, CalError,
	clearText, refused } = await import("../static/js/editor/pa_calfile.js");

const calDev = (link) => ({
	slots: () => link.patuneLevelSlots(),
	storeSlot: (...args) => link.patuneLevelStoreSlot(...args),
	levelInfo: () => link.patuneLevelInfo(),
	view: async () => ({ ...await link.viewKeys(0), ...await link.viewKeys(1) }),
	vfo: (on) => link.vfo(on),
	vfoSet: (hz) => link.vfoSet(hz),
	vfoTx: (hz) => link.vfoTx(hz),
	mode: (mode) => link.radioMode(mode),
	tone: (...args) => link.radioTone(...args),
});
const CAPS = { menu: true, check: true };	// a firmware with level_menu and level_check
const SLOT = { LAST: 1, CHECK: 2, RESTORE: 4, FIRST: 8 };
const CAL_RADIO = { board: "Test", name: "Test Radio", firmware: "v0.15.10", radio: "aa".repeat(12) };
const quick = { sleep: async () => {}, tries: 3, retries: 2 };
const calFake = (slotCount = 3) => radio({ slotCount });
const emptied = (pt) => { pt.levelSlots = pt.levelSlots.map(() => null); return pt; };

test("calibration on the radio: the slots save to a file and the VFO is put back", async () => {
	const { pt, link } = calFake();
	const before = await link.patuneLevelSlots();
	const { file, note } = await readCalibration(calDev(link), CAL_RADIO, 16, new Date("2026-12-20T10:11:12.345Z"), quick);
	assert.equal(file.format, "crucible-calibration/1");
	assert.equal(file.saved, "2026-12-20T10:11:12Z");
	assert.equal(file.unit_step, 16);
	assert.equal(file.board, "Test");
	assert.deepEqual(file.slots.map((s) => s.hz), before.map((s) => s.hz));
	assert.deepEqual(file.slots[0].levels[0], { name: "−L", drive: 985, reference: 965 });
	assert.deepEqual(file.slots[1], { hz: 0, levels: [] });
	assert.equal(note, null);	// the VFO had a repeater offset, which tuning drops: put back
	assert.equal(pt.vfo.on, false);
	assert.equal(pt.vfo.hz, 446000000);
	assert.equal(pt.vfo.tx, 441000000);
	assert.equal(pt.vfo.mode, "dmr");
	assert.equal(pt.vfo.tones[1], "ctcss:885");
	assert.equal(pt.levelSlotWrites, 0);
});

test("calibration on the radio: a file loads, only the last write says restored, a second load writes nothing", async () => {
	const source = calFake();
	const { file } = await readCalibration(calDev(source.link), CAL_RADIO, 16, new Date(), quick);
	const target = calFake();
	emptied(target.pt);
	const parsed = parseCalibration(JSON.stringify(file));
	const done = await writeCalibration(calDev(target.link), parsed, CAL_RADIO, true, quick);
	assert.equal(done.changed, true);
	assert.deepEqual(await target.link.patuneLevelSlots(), await source.link.patuneLevelSlots());
	assert.equal(target.pt.levelSlotWrites, 2);
	assert.equal(target.pt.restored, 1);
	const again = await writeCalibration(calDev(target.link), parsed, CAL_RADIO, true, quick);
	assert.equal(again.changed, false);
	assert.equal(target.pt.levelSlotWrites, 2);
});

test("calibration on the radio: slots that trade frequencies need one cleared first", () => {
	const d = (x) => [x, 0, 0, 0, 0, 0, 0, 0];
	const a = { hz: 1000, drives: d(1) }, b = { hz: 2000, drives: d(2) }, none = { hz: 0, drives: d(0) };
	assert.deepEqual(planWrites([a, none, none], [a, none, none]), []);
	const swap = planWrites([a, b, none], [b, a, none]);
	assert.deepEqual(swap.map((o) => [o.slot, o.next.hz]), [[1, 0], [0, 2000], [1, 1000]]);
	// a frequency that moves to another slot: its old slot lets it go first
	const moved = planWrites([a, none, none], [none, a, none]);
	assert.deepEqual(moved.map((o) => [o.slot, o.next.hz]), [[0, 0], [1, 1000]]);
});

test("calibration on the radio: a file for another board, outside the bounds, or broken writes nothing", async () => {
	const source = calFake();
	const { file } = await readCalibration(calDev(source.link), CAL_RADIO, 16, new Date(), quick);
	const { pt, link } = calFake();
	emptied(pt);
	const key = async (change, radioIs = CAL_RADIO) => {
		const f = structuredClone(file);
		change(f);
		try {
			await writeCalibration(calDev(link), parseCalibration(JSON.stringify(f)), radioIs, true, quick);
		} catch (e) {
			assert.ok(e instanceof CalError, e.message);
			return e.key;
		}
		return "written";
	};
	assert.equal(await key((f) => { f.board = "Other"; }), "board");
	assert.equal(await key((f) => { f.format = "other/1"; }), "file");
	assert.equal(await key((f) => { f.slots.pop(); }), "file");
	assert.equal(await key((f) => { f.slots[1] = f.slots[0]; }), "twice");
	assert.equal(await key((f) => { f.slots[2].levels[1].drive = 4000; }), "level");
	assert.equal(pt.levelSlotWrites, 0);
});

test("calibration on the radio: stored values the radio doesn't take are left out, and the file loads", async () => {
	const source = calFake();
	source.pt.levelSlots = [{ hz: 146000000, drives: [1200, 1100, 0, 0, 0] },	// -L over its limit
		{ hz: 436000000, drives: [2000, 0, 0, 0, 0] }, null];
	const { file, dropped } = await readCalibration(calDev(source.link), CAL_RADIO, 16, new Date(), quick);
	assert.equal(dropped, true);
	assert.deepEqual(file.slots[0].levels.map((l) => l.drive), [0, 1100, 0, 0, 0]);
	assert.deepEqual(file.slots[1], { hz: 0, levels: [] });
	const target = calFake();
	emptied(target.pt);
	await writeCalibration(calDev(target.link), parseCalibration(JSON.stringify(file)), CAL_RADIO, true, quick);
	assert.equal(target.pt.levelSlotWrites, 1);
	// both inside their limits, but the second lower than the first: refused before any write. As the firmware decides,
	// the first level's drive is over the second's, its upper limit in this slot
	const unordered = structuredClone(file);
	unordered.slots[0].levels[0].drive = 1080;
	unordered.slots[0].levels[1].drive = 970;
	const other = calFake();
	emptied(other.pt);
	await assert.rejects(writeCalibration(calDev(other.link), parseCalibration(JSON.stringify(unordered)), CAL_RADIO,
		true, quick), (e) => e instanceof CalError && e.key === "level" && e.params.level === "−L");
	// an override over a factory dip below it loads: the rule refuses no more than the firmware does
	const dipped = radio({ base: [1200, 1000, 1400, 2600, 2600], check: false });
	emptied(dipped.pt);
	const under = { format: "crucible-calibration/1", board: "Test", slots: [{ hz: 446000000, levels: [
		{ name: "l0", drive: 0, reference: 1200 }, { name: "l1", drive: 0, reference: 1000 },
		{ name: "l2", drive: 1300, reference: 1400 }] }, { hz: 0, levels: [] }, { hz: 0, levels: [] }] };
	dipped.pt.levelSlots[0] = null;
	await writeCalibration(calDev(dipped.link), parseCalibration(JSON.stringify(under)), CAL_RADIO, true, quick);
	assert.equal(dipped.pt.levelSlotWrites, 1);
	// the radio's own check (level_check) refuses it too, before any write
	await assert.rejects(writeCalibration(calDev(other.link), parseCalibration(JSON.stringify(unordered)), CAL_RADIO,
		CAPS, quick), (e) => e instanceof CalError && e.key === "check");
	// a radio that leaves its levels to the user takes them in any order
	const free = radio({ free: true });
	await writeCalibration(calDev(free.link), parseCalibration(JSON.stringify(unordered)), CAL_RADIO, true, quick);
	assert.deepEqual((await free.link.patuneLevelSlots())[0].drives.slice(0, 2), [1080, 970]);
	assert.equal(other.pt.levelSlotWrites, 0);
});

test("calibration on the radio: clearing one slot leaves the others", async () => {
	const { pt, link } = calFake();
	const before = await link.patuneLevelSlots();
	await clearSlot(calDev(link), 2, quick);
	const after = await link.patuneLevelSlots();
	assert.equal(after[2].hz, 0);
	assert.deepEqual(after[0], before[0]);
	assert.equal(pt.restored, 0);
});

test("calibration backup: the dialog offers the files, and nothing to tune", async () => {
	const { pt, link } = calFake();
	const info = await link.patuneInfo();
	assert.deepEqual(info, { levelSlots: true, levelStep: 16, levelMenu: true, levelCheck: true });
	const files = [];
	const dlg = calibrationDialog({ t,
		onRadio: { dev: calDev(link), radio: CAL_RADIO, step: 16, flag: true, wait: quick },
		download: (name, bytes) => files.push([name, new TextDecoder().decode(bytes)]) });
	await tick();
	assert.match(dlg.textContent, /editor\.patune\.cal_on_radio/);
	assert.doesNotMatch(dlg.textContent, /editor\.patune\.(level_|guide_|advanced|warn_)/);
	buttonNamed(dlg, "editor.patune.cal_save").click();
	await tick();
	await tick();
	assert.equal(files.length, 1);
	assert.match(files[0][0], /^crucible-calibration-test-\d{4}-\d{2}-\d{2}\.json$/);
	assert.equal(parseCalibration(files[0][1]).slots.length, 3);
	buttonNamed(dlg, "editor.patune.cal_clear ").click();
	assert.match(dlg.textContent, /editor\.patune\.cal_clear_confirm/);
	assert.equal(pt.levelSlotWrites, 0);
	buttonNamed(dlg, "editor.patune.cal_clear_yes").click();
	await tick();
	await tick();
	assert.equal(pt.levelSlotWrites, 1);
	assert.match(dlg.textContent, /editor\.patune\.cal_cleared/);
	dlg.close();
});

test("calibration on the radio: another radio's file asks first", async () => {
	const { pt, link } = calFake();
	const source = calFake();
	const { file } = await readCalibration(calDev(source.link), { ...CAL_RADIO, radio: "bb".repeat(12) }, 16, new Date(), quick);
	emptied(pt);
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	const said = [];
	await showCalibrationFiles({ heading, body, acts, dev: calDev(link), radio: CAL_RADIO, step: 16, flag: true, t,
		say: (m) => said.push(m), close: () => {}, wait: quick });
	const picker = body.find((e) => e.id === "cal-file");
	picker.files = [{ text: async () => JSON.stringify(file) }];
	picker.dispatch("change");
	await tick();
	await tick();
	assert.match(body.textContent, /editor\.patune\.cal_other_radio/);
	assert.equal(pt.levelSlotWrites, 0);
	buttonNamed(acts, "editor.patune.cal_load_anyway").click();
	await tick();
	await tick();
	assert.equal(pt.levelSlotWrites, 2);
	assert.match(said.at(-1), /editor\.patune\.cal_loaded/);
});

test("calibration file: three slots, or four with the radio's 10 MHz blocks", () => {
	const slot = (hz) => ({ hz, levels: hz ? [{ name: "L", drive: 1100, reference: 1000 }] : [] });
	const file = (n) => JSON.stringify({ format: "crucible-calibration/1", board: "Test",
		slots: Array.from({ length: n }, (_, i) => slot(i < 2 ? 436000000 + i * 10000000 : 0)) });
	assert.equal(parseCalibration(file(3)).slots.length, 3);
	assert.equal(parseCalibration(file(4)).slots.length, 4);
	assert.throws(() => parseCalibration(file(2)), CalError);
	assert.throws(() => parseCalibration(file(5)), CalError);
});

// A file as Crucible 0.15.10 writes it (three slots, tools/crucible_calibration.py and the page's save): it restores.
const FILE_15_10 = JSON.stringify({ format: "crucible-calibration/1", board: "Test", radio: "aa".repeat(12), firmware: "v0.15.10",
	saved: "2026-12-20T10:11:12Z", unit_step: 16, slots: [
		{ hz: 146000000, levels: [{ name: "−L", drive: 985, reference: 965 }, { name: "L", drive: 1100, reference: 1088 }] },
		{ hz: 0, levels: [] },
		{ hz: 446000000, levels: [{ name: "−L", drive: 660, reference: 608 }, { name: "L", drive: 1120, reference: 1088 }] },
	] });

test("calibration file: a file saved by 0.15.10 restores on a three-slot radio, and again writes nothing", async () => {
	const { pt, link } = calFake();
	emptied(pt);
	const done = await writeCalibration(calDev(link), parseCalibration(FILE_15_10), CAL_RADIO, true, quick);
	assert.equal(done.changed, true);
	assert.deepEqual((await link.patuneLevelSlots()).map((s) => s.hz), [146000000, 0, 446000000]);
	assert.equal(pt.restored, 1);
	const writes = pt.levelSlotWrites;
	assert.equal((await writeCalibration(calDev(link), parseCalibration(FILE_15_10), CAL_RADIO, true, quick)).changed, false);
	assert.equal(pt.levelSlotWrites, writes);
});

test("calibration file: a four-slot radio saves and restores four slots, one in each 10 MHz block", async () => {
	const source = calFake(4);
	source.pt.levelSlots[3] = { hz: 436000000, drives: [640, 0, 0, 0, 0] };
	const { file } = await readCalibration(calDev(source.link), CAL_RADIO, 16, new Date(), quick);
	assert.equal(file.slots.length, 4);
	const target = calFake(4);
	emptied(target.pt);
	const done = await writeCalibration(calDev(target.link), parseCalibration(JSON.stringify(file)), CAL_RADIO, true, quick);
	assert.equal(done.changed, true);
	assert.deepEqual(await target.link.patuneLevelSlots(), await source.link.patuneLevelSlots());
	assert.equal(target.pt.restored, 1);
	// a three-slot file has an empty fourth slot on this radio
	const three = calFake(4);
	await writeCalibration(calDev(three.link), parseCalibration(FILE_15_10), CAL_RADIO, true, quick);
	assert.equal((await three.link.patuneLevelSlots()).length, 4);
	// two slots in one block are refused before any write
	const clash = structuredClone(file);
	clash.slots[3] = { hz: 436500000, levels: file.slots[3].levels };
	clash.slots[1] = { hz: 436000000, levels: file.slots[3].levels };
	const other = calFake(4);
	emptied(other.pt);
	await assert.rejects(writeCalibration(calDev(other.link), parseCalibration(JSON.stringify(clash)), CAL_RADIO, true, quick),
		(e) => e instanceof CalError && e.key === "block");
	assert.equal(other.pt.levelSlotWrites, 0);
});

test("calibration file: a four-slot file with the fourth slot in use is refused by a three-slot radio", async () => {
	const file = JSON.parse(FILE_15_10);
	file.slots.push({ hz: 436000000, levels: [{ name: "−L", drive: 640, reference: 608 }] });
	const { pt, link } = calFake(3);
	emptied(pt);
	await assert.rejects(writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO, true, quick),
		(e) => e instanceof CalError && e.key === "file");
	assert.equal(pt.levelSlotWrites, 0);
	// with the fourth slot empty the same file is a three-slot file
	file.slots[3] = { hz: 0, levels: [] };
	assert.equal((await writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO, true, quick)).changed, true);
});

// ---- the review of PR #582: the VFO's split, blocks, the radio's own check, a restore's Undo, Escape ----

const d8 = (...v) => [...v, 0, 0, 0, 0, 0, 0, 0, 0].slice(0, 8);

test("calibration on the radio: a load puts the VFO's split back, and a VFO not put back is said", async () => {
	const source = calFake();
	const { file } = await readCalibration(calDev(source.link), CAL_RADIO, 16, new Date(), quick);
	const target = calFake();
	emptied(target.pt);
	const parsed = parseCalibration(JSON.stringify(file));
	const done = await writeCalibration(calDev(target.link), parsed, CAL_RADIO, CAPS, quick);
	assert.equal(done.note, null);
	assert.deepEqual([target.pt.vfo.hz, target.pt.vfo.tx], [446000000, 441000000]);
	// a radio that ignores the transmit frequency: the load says so
	const stuck = calFake();
	emptied(stuck.pt);
	stuck.pt.txStuck = true;
	assert.equal((await writeCalibration(calDev(stuck.link), parsed, CAL_RADIO, CAPS, quick)).note, "restore");
	// and a load that fails says it together with the failure
	const both = calFake();
	emptied(both.pt);
	both.pt.txStuck = true;
	both.pt.transmitting = true;
	await assert.rejects(writeCalibration(calDev(both.link), parsed, CAL_RADIO, CAPS, quick),
		(e) => e instanceof CalError && e.vfo === "restore");
	const shown = calFake();
	emptied(shown.pt);
	shown.pt.txStuck = true;
	shown.pt.transmitting = true;
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	const said = [];
	await showCalibrationFiles({ heading, body, acts, dev: calDev(shown.link), radio: CAL_RADIO, step: 16, flag: true,
		check: true, t, say: (m) => said.push(m), close: () => {}, wait: quick });
	const picker = body.find((e) => e.id === "cal-file");
	picker.files = [{ text: async () => JSON.stringify(file) }];
	picker.dispatch("change");
	for (let i = 0; i < 10; i++) await tick();
	assert.match(said.at(-1), /editor\.patune\.cal_err_\w+.*editor\.patune\.cal_vfo_restore/);
});

test("calibration on the radio: a frequency that moves in its 10 MHz block is written after the block's clear", async () => {
	// slot 3 at 446.000 MHz; the file puts 446.500 MHz in slot 2, clears slot 3 and changes slot 1
	const { pt, link } = calFake(4);
	pt.levelSlots = [{ hz: 146000000, drives: [985, 0, 0, 0, 0] }, null, { hz: 446000000, drives: [660, 0, 0, 0, 0] }, null];
	const file = { format: "crucible-calibration/1", board: "Test", slots: [
		{ hz: 146000000, levels: [{ name: "−L", drive: 990, reference: 965 }] },
		{ hz: 446500000, levels: [{ name: "−L", drive: 650, reference: 608 }] },
		{ hz: 0, levels: [] }, { hz: 0, levels: [] }] };
	await writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO, CAPS, quick);
	assert.deepEqual((await link.patuneLevelSlots()).map((s) => s.hz), [146000000, 446500000, 0, 0]);
	const order = pt.stores.map((w) => w.slot);
	assert.ok(order.indexOf(2) < order.indexOf(1), "the block's clear goes first");
	const a = { hz: 435000000, drives: d8(1) }, u1 = { hz: 446000000, drives: d8(2) }, u2 = { hz: 446500000, drives: d8(3) };
	const none = { hz: 0, drives: d8() };
	assert.deepEqual(planWrites([a, none, u1], [a, u2, none], true).map((o) => [o.slot, o.next.hz]), [[2, 0], [1, 446500000]]);
	assert.deepEqual(planWrites([a, none, u1], [a, u2, none]).map((o) => [o.slot, o.next.hz]), [[1, 446500000], [2, 0]]);
	// two slots that trade blocks: one is cleared first
	const w2 = { hz: 436000000, drives: d8(4) }, x1 = { hz: 436500000, drives: d8(5) };
	const swap = planWrites([u1, w2], [x1, u2], true);
	assert.equal(swap.length, 3);
	assert.equal(swap[0].next.hz, 0);
	// a slot an older firmware left in a block another slot holds may change on its own frequency
	const old = { hz: 449000000, drives: d8(6) }, changed = { hz: 449000000, drives: d8(7) };
	assert.deepEqual(planWrites([u1, old], [u1, changed], true).map((o) => [o.slot, o.next.hz]), [[1, 449000000]]);
});

test("calibration on the radio: the radio checks every slot's levels together before the first write", async () => {
	// factory drives 1200/1000/1400: a file's 1150 for the first level leaves the second at 1000, under it. LEVEL_INFO's
	// bounds take 1150; the radio's check of the slot as a whole doesn't
	const dip = [1200, 1000, 1400, 2600, 2600];
	const { pt, link } = radio({ base: dip });
	pt.levelSlots = [{ hz: 146000000, drives: [0, 0, 1420, 0, 0] }, { hz: 446000000, drives: [0, 1050, 0, 0, 0] }, null];
	const file = { format: "crucible-calibration/1", board: "Test", slots: [
		{ hz: 146000000, levels: [0, 0, 1450].map((drive, i) => ({ name: `l${i}`, drive, reference: dip[i] })) },
		{ hz: 446000000, levels: [{ name: "l0", drive: 1150, reference: 1200 }] }, { hz: 0, levels: [] }] };
	const parsed = parseCalibration(JSON.stringify(file));
	await assert.rejects(writeCalibration(calDev(link), parsed, CAL_RADIO, CAPS, quick),
		(e) => e instanceof CalError && e.key === "check" && e.params.mhz === "446.00000");
	assert.equal(pt.levelSlotWrites, 0);
	assert.deepEqual(pt.checks, [0]);
	// a radio that leaves the order to the user takes the same file
	const free = radio({ base: dip, free: true });
	free.pt.levelSlots = structuredClone(pt.levelSlots);
	await writeCalibration(calDev(free.link), parsed, CAL_RADIO, CAPS, quick);
	assert.deepEqual(free.pt.checks, [0, 1]);
	assert.equal(free.pt.levelSlotWrites, 2);
	// a firmware without the check gets the flags it knows: LAST alone
	const older = radio({ check: false });
	emptied(older.pt);
	await writeCalibration(calDev(older.link), parseCalibration(FILE_15_10), CAL_RADIO, { menu: true, check: false }, quick);
	assert.deepEqual(older.pt.stores.map((w) => w.flags), [0, SLOT.LAST]);
	assert.deepEqual(older.pt.checks, []);
});

test("calibration on the radio: a restore's writes are one restore, which Undo on the radio puts back together", async () => {
	const { pt, link } = calFake();
	pt.levelSlots = [{ hz: 446000000, drives: [660, 0, 0, 0, 0] }, { hz: 146000000, drives: [985, 0, 0, 0, 0] }, null];
	const file = { format: "crucible-calibration/1", board: "Test", slots: [
		{ hz: 146000000, levels: [{ name: "−L", drive: 990, reference: 965 }] },
		{ hz: 446000000, levels: [{ name: "−L", drive: 650, reference: 608 }] }, { hz: 0, levels: [] }] };
	await writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO, CAPS, quick);
	assert.deepEqual(pt.stores.map((w) => w.flags),
		[SLOT.RESTORE | SLOT.FIRST, SLOT.RESTORE, SLOT.RESTORE | SLOT.LAST]);
	assert.equal(pt.restored, 1);
	// clearing one slot from the dialog is no restore
	const one = calFake();
	await clearSlot(calDev(one.link), 2, quick);
	assert.deepEqual(one.pt.stores.map((w) => w.flags), [0]);
});

test("calibration backup: Escape doesn't close the dialog while the radio is being written", async () => {
	const { link } = calFake();
	const dlg = calibrationDialog({ t, onRadio: { dev: calDev(link), radio: CAL_RADIO, step: 16, flag: true, check: true,
		wait: quick }, download: () => {} });
	await tick();
	const cancel = () => {
		const ev = { prevented: false, key: "Escape", preventDefault() { this.prevented = true; } };
		for (const f of dlg.listeners.cancel || []) f(ev);
		return ev.prevented;
	};
	buttonNamed(dlg, "editor.patune.cal_save").click();
	assert.equal(cancel(), true);
	await tick();
	await tick();
	assert.equal(cancel(), false);
	dlg.close();
});

// ---- PR #582 round 2 ----

test("calibration on the radio: a split this firmware can't put back is refused before anything is tuned", async () => {
	// blocker 2: a firmware without VFO_TX (0.15.10), the radio in memory mode, a 446/441 MHz VFO
	for (const job of ["save", "load"]) {
		const { pt, link } = calFake();
		pt.noVfoTx = true;
		if (job === "load") emptied(pt);
		const run = job === "save" ? readCalibration(calDev(link), CAL_RADIO, 16, new Date(), quick) :
			writeCalibration(calDev(link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS, quick);
		await assert.rejects(run, (e) => e instanceof CalError && e.key === "split" && e.params.tx === "441.00000");
		assert.deepEqual([pt.vfo.on, pt.vfo.hz, pt.vfo.tx, pt.vfo.mode], [false, 446000000, 441000000, "dmr"]);
		assert.equal(pt.levelSlotWrites, 0);
	}
	// simplex: nothing to put back
	const simplex = calFake();
	simplex.pt.noVfoTx = true;
	simplex.pt.vfo.tx = 446000000;
	emptied(simplex.pt);
	assert.equal((await writeCalibration(calDev(simplex.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS, quick)).note, null);
	assert.equal(simplex.pt.vfo.on, false);
	// memory mode comes back when the split doesn't, and a radio left in its VFO is said
	const stuck = calFake();
	emptied(stuck.pt);
	stuck.pt.txStuck = true;
	await writeCalibration(calDev(stuck.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS, quick);
	assert.equal(stuck.pt.vfo.on, false);
	const vfo = calFake();
	emptied(vfo.pt);
	vfo.pt.modeStuck = true;
	assert.equal((await writeCalibration(calDev(vfo.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS, quick)).note, "mode");
	// a load the radio doesn't hold afterward says the VFO with the mismatch
	const lost = calFake();
	emptied(lost.pt);
	lost.pt.txStuck = true;
	lost.pt.lose = 0;
	await assert.rejects(writeCalibration(calDev(lost.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS, quick),
		(e) => e instanceof CalError && e.key === "mismatch" && e.vfo === "restore");
});

test("calibration on the radio: an older firmware's pair in one block saves and loads back", async () => {
	// blocker 5: 446 and 449 MHz in one block, marked exact in the file, back on its own radio and on an empty one
	const pair = [{ hz: 446000000, drives: [660, 0, 0, 0, 0] }, { hz: 449000000, drives: [650, 0, 0, 0, 0] }, null, null];
	const source = calFake(4);
	source.pt.levelSlots = structuredClone(pair);
	const { file } = await readCalibration(calDev(source.link), CAL_RADIO, 16, new Date(), quick);
	assert.deepEqual(file.slots.map((s) => s.exact), [true, true, undefined, undefined]);
	const text = JSON.stringify(file);
	assert.equal((await writeCalibration(calDev(source.link), parseCalibration(text), CAL_RADIO, CAPS, quick)).changed, false);
	const empty = calFake(4);
	emptied(empty.pt);
	await writeCalibration(calDev(empty.link), parseCalibration(text), CAL_RADIO, CAPS, quick);
	assert.deepEqual((await empty.link.patuneLevelSlots()).map((s) => s.hz), [446000000, 449000000, 0, 0]);
	assert.ok(empty.pt.stores.every((w) => w.flags & SLOT.RESTORE));
	// over other slots, one of them in the block
	const other = calFake(4);
	other.pt.levelSlots = [null, null, { hz: 449000000, drives: [640, 0, 0, 0, 0] }, { hz: 435000000, drives: [600, 0, 0, 0, 0] }];
	await writeCalibration(calDev(other.link), parseCalibration(text), CAL_RADIO, CAPS, quick);
	assert.deepEqual((await other.link.patuneLevelSlots()).map((s) => s.hz), [446000000, 449000000, 0, 0]);
	// a four-slot pair the file doesn't mark is a new one: refused, before any write
	const unmarked = JSON.parse(text);
	for (const sl of unmarked.slots) delete sl.exact;
	const r = calFake(4);
	emptied(r.pt);
	await assert.rejects(writeCalibration(calDev(r.link), parseCalibration(JSON.stringify(unmarked)), CAL_RADIO, CAPS, quick),
		(e) => e instanceof CalError && e.key === "block");
	assert.equal(r.pt.levelSlotWrites, 0);
	// a three-slot file's slots were each on their own frequency: its pair loads
	unmarked.slots = unmarked.slots.slice(0, 3);
	const three = calFake(4);
	emptied(three.pt);
	await writeCalibration(calDev(three.link), parseCalibration(JSON.stringify(unmarked)), CAL_RADIO, CAPS, quick);
	assert.deepEqual((await three.link.patuneLevelSlots()).map((s) => s.hz), [446000000, 449000000, 0, 0]);
	// and only with the restore's writes
	await assert.rejects(writeCalibration(calDev(three.link), parseCalibration(text), CAL_RADIO, { menu: true, check: false }, quick),
		(e) => e instanceof CalError && e.key === "block");
});

test("calibration on the radio: without the radio's check, the firmware's slot rule refuses a file before any write", async () => {
	// blocker 7: factory 1200/1000/1400, stored 0/1200/0; the file's 1100/0/0 leaves the second level at 1000, under 1100
	const dip = [1200, 1000, 1400, 2600, 2600];
	const { pt, link } = radio({ base: dip, check: false });
	pt.levelSlots = [{ hz: 146000000, drives: [0, 0, 1420, 0, 0] }, { hz: 446000000, drives: [0, 1200, 0, 0, 0] }, null];
	const file = { format: "crucible-calibration/1", board: "Test", slots: [
		{ hz: 146000000, levels: [0, 0, 1450].map((drive, i) => ({ name: `l${i}`, drive, reference: dip[i] })) },
		{ hz: 446000000, levels: [{ name: "l0", drive: 1100, reference: 1200 }] }, { hz: 0, levels: [] }] };
	await assert.rejects(writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO,
		{ menu: true, check: false }, quick), (e) => e instanceof CalError && e.key === "level" && e.params.mhz === "446.00000");
	assert.equal(pt.levelSlotWrites, 0);
	const levels = dip.map((base, i) => ({ name: `l${i}`, base, min: Math.max(1, base - 100), max: base + 100, alias: i }));
	assert.deepEqual(refused(levels, d8(1100)), { at: 0, kind: "level" });	// over the next level's factory 1000
	assert.equal(refused(levels, d8(0, 1200)), null);
	assert.deepEqual(refused(levels, d8(0, 0, 2700)), { at: 2, kind: "level" });	// over the top level's
	assert.deepEqual(refused([{ base: 1000, min: 900, max: 1100, alias: 0 }, { base: 1200, min: 1000, max: 1300, alias: 1 }],
		d8(0, 900)), { at: 1, kind: "level" });
});

test("calibration on the radio: a clear's confirmation says what serves the block afterward", () => {
	// blocker 4: alone in its block, beside one other slot, beside two, and on a radio without blocks
	const tr = (k, p) => `${k} ${JSON.stringify(p)}`;
	const slots = [{ hz: 446000000 }, { hz: 146000000 }, { hz: 0 }, { hz: 0 }];
	assert.match(clearText(slots, 0, true, tr), /^clear_confirm_block .*"lo":"440\.00000","hi":"449\.99999"/);
	slots[2] = { hz: 449000000 };
	assert.match(clearText(slots, 2, true, tr), /^clear_confirm_other .*"m":1,"other":"446\.00000"/);
	slots[3] = { hz: 441000000 };
	assert.match(clearText(slots, 2, true, tr), /^clear_confirm .*"mhz":"449\.00000"/);
	assert.match(clearText(slots, 1, false, tr), /^clear_confirm /);
});
