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
	clearText, refused, exposedBlock } = await import("../static/js/editor/pa_calfile.js");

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
// a firmware with level_menu, level_check and level_restore: the radio checks a slot, keeps the slots from before for
// Undo, and holds a restore's writes until its last one
const CAPS = { menu: true, check: true, restore: true, held: true };
// the same on a three-slot fake: the calibration menu's firmware keeps four, and these tests keep the fake's three
const CAPS3 = { ...CAPS, slots: 3 }, MENU3 = { menu: true, slots: 3 };
const SLOT = { LAST: 1, CHECK: 2, RESTORE: 4, FIRST: 8, BLOCK: 16 };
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
	const done = await writeCalibration(calDev(target.link), parsed, CAL_RADIO, MENU3, quick);
	assert.equal(done.changed, true);
	assert.deepEqual(await target.link.patuneLevelSlots(), await source.link.patuneLevelSlots());
	assert.equal(target.pt.levelSlotWrites, 2);
	assert.equal(target.pt.restored, 1);
	const again = await writeCalibration(calDev(target.link), parsed, CAL_RADIO, MENU3, quick);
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
			await writeCalibration(calDev(link), parseCalibration(JSON.stringify(f)), radioIs, MENU3, quick);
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
	await writeCalibration(calDev(target.link), parseCalibration(JSON.stringify(file)), CAL_RADIO, MENU3, quick);
	assert.equal(target.pt.levelSlotWrites, 1);
	// both inside their limits, but the second lower than the first: without the radio's check, 0.15's rule refuses it
	// before any write, where the factory drives rise
	const unordered = structuredClone(file);
	unordered.slots[0].levels[0].drive = 1080;
	unordered.slots[0].levels[1].drive = 970;
	const other = calFake();
	emptied(other.pt);
	await assert.rejects(writeCalibration(calDev(other.link), parseCalibration(JSON.stringify(unordered)), CAL_RADIO,
		MENU3, quick), (e) => e instanceof CalError && e.key === "order" && e.params.level === "L");
	// an override over a factory dip below it loads: the rule refuses no more than the firmware does
	const dipped = radio({ base: [1200, 1000, 1400, 2600, 2600], check: false });
	emptied(dipped.pt);
	const under = { format: "crucible-calibration/1", board: "Test", slots: [{ hz: 446000000, levels: [
		{ name: "l0", drive: 0, reference: 1200 }, { name: "l1", drive: 0, reference: 1000 },
		{ name: "l2", drive: 1300, reference: 1400 }] }, { hz: 0, levels: [] }, { hz: 0, levels: [] }] };
	dipped.pt.levelSlots[0] = null;
	await writeCalibration(calDev(dipped.link), parseCalibration(JSON.stringify(under)), CAL_RADIO, MENU3, quick);
	assert.equal(dipped.pt.levelSlotWrites, 1);
	// the radio's own check (level_check) refuses it too, before any write
	await assert.rejects(writeCalibration(calDev(other.link), parseCalibration(JSON.stringify(unordered)), CAL_RADIO,
		CAPS3, quick), (e) => e instanceof CalError && e.key === "check");
	// a radio that leaves its levels to the user takes them in any order
	const free = radio({ free: true });
	await writeCalibration(calDev(free.link), parseCalibration(JSON.stringify(unordered)), CAL_RADIO, MENU3, quick);
	assert.deepEqual((await free.link.patuneLevelSlots())[0].drives.slice(0, 2), [1080, 970]);
	assert.equal(other.pt.levelSlotWrites, 0);
});

test("calibration on the radio: clearing one slot leaves the others", async () => {
	const { pt, link } = calFake();
	const before = await link.patuneLevelSlots();
	await clearSlot(calDev(link), 2, before, quick, CAPS);
	const after = await link.patuneLevelSlots();
	assert.equal(after[2].hz, 0);
	assert.deepEqual(after[0], before[0]);
	assert.equal(pt.restored, 0);
});

test("calibration backup: the dialog offers the files, and nothing to tune", async () => {
	const { pt, link } = calFake();
	const info = await link.patuneInfo();
	assert.deepEqual(info, { levelSlots: true, levelStep: 16, levelMenu: true, levelCheck: true, levelRestore: true,
		slotCheck: false });
	const files = [];
	const dlg = calibrationDialog({ t,
		onRadio: { dev: calDev(link), radio: CAL_RADIO, step: 16, flag: true, caps: CAPS3, wait: quick },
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
	await showCalibrationFiles({ heading, body, acts, dev: calDev(link), radio: CAL_RADIO, step: 16, flag: true, caps: MENU3, t,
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
	const done = await writeCalibration(calDev(link), parseCalibration(FILE_15_10), CAL_RADIO, MENU3, quick);
	assert.equal(done.changed, true);
	assert.deepEqual((await link.patuneLevelSlots()).map((s) => s.hz), [146000000, 0, 446000000]);
	assert.equal(pt.restored, 1);
	const writes = pt.levelSlotWrites;
	assert.equal((await writeCalibration(calDev(link), parseCalibration(FILE_15_10), CAL_RADIO, MENU3, quick)).changed, false);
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
	await assert.rejects(writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO, MENU3, quick),
		(e) => e instanceof CalError && e.key === "file");
	assert.equal(pt.levelSlotWrites, 0);
	// with the fourth slot empty the same file is a three-slot file
	file.slots[3] = { hz: 0, levels: [] };
	assert.equal((await writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO, MENU3, quick)).changed, true);
});

// ---- the review of PR #582: the VFO's split, blocks, the radio's own check, a restore's Undo, Escape ----

const d8 = (...v) => [...v, 0, 0, 0, 0, 0, 0, 0, 0].slice(0, 8);

test("calibration on the radio: a load puts the VFO's split back, and a VFO not put back is said", async () => {
	const source = calFake();
	const { file } = await readCalibration(calDev(source.link), CAL_RADIO, 16, new Date(), quick);
	const target = calFake();
	emptied(target.pt);
	const parsed = parseCalibration(JSON.stringify(file));
	const done = await writeCalibration(calDev(target.link), parsed, CAL_RADIO, CAPS3, quick);
	assert.equal(done.note, null);
	assert.deepEqual([target.pt.vfo.hz, target.pt.vfo.tx], [446000000, 441000000]);
	// a radio that ignores the transmit frequency: the load says so
	const stuck = calFake();
	emptied(stuck.pt);
	stuck.pt.txStuck = true;
	assert.equal((await writeCalibration(calDev(stuck.link), parsed, CAL_RADIO, CAPS3, quick)).note, "restore");
	// and a load that fails says it together with the failure
	const both = calFake();
	emptied(both.pt);
	both.pt.txStuck = true;
	both.pt.transmitting = true;
	await assert.rejects(writeCalibration(calDev(both.link), parsed, CAL_RADIO, CAPS3, quick),
		(e) => e instanceof CalError && e.vfo === "restore");
	const shown = calFake();
	emptied(shown.pt);
	shown.pt.txStuck = true;
	shown.pt.transmitting = true;
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	const said = [];
	await showCalibrationFiles({ heading, body, acts, dev: calDev(shown.link), radio: CAL_RADIO, step: 16, flag: true,
		caps: CAPS3, t, say: (m) => said.push(m), close: () => {}, wait: quick });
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
	await assert.rejects(writeCalibration(calDev(link), parsed, CAL_RADIO, CAPS3, quick),
		(e) => e instanceof CalError && e.key === "check" && e.params.mhz === "446.00000");
	assert.equal(pt.levelSlotWrites, 0);
	assert.deepEqual(pt.checks, [0]);
	// a radio that leaves the order to the user takes the same file
	const free = radio({ base: dip, free: true });
	free.pt.levelSlots = structuredClone(pt.levelSlots);
	await writeCalibration(calDev(free.link), parsed, CAL_RADIO, CAPS3, quick);
	assert.deepEqual(free.pt.checks, [0, 1]);
	assert.equal(free.pt.levelSlotWrites, 2);
	// a firmware without the check gets the flags it knows: LAST alone
	const older = radio({ check: false });
	emptied(older.pt);
	await writeCalibration(calDev(older.link), parseCalibration(FILE_15_10), CAL_RADIO, { menu: true, slots: 3, check: false }, quick);
	assert.deepEqual(older.pt.stores.map((w) => w.flags), [0, SLOT.LAST]);
	assert.deepEqual(older.pt.checks, []);
});

test("calibration on the radio: a restore's writes are one restore, which Undo on the radio puts back together", async () => {
	const { pt, link } = calFake();
	pt.levelSlots = [{ hz: 446000000, drives: [660, 0, 0, 0, 0] }, { hz: 146000000, drives: [985, 0, 0, 0, 0] }, null];
	const file = { format: "crucible-calibration/1", board: "Test", slots: [
		{ hz: 146000000, levels: [{ name: "−L", drive: 990, reference: 965 }] },
		{ hz: 446000000, levels: [{ name: "−L", drive: 650, reference: 608 }] }, { hz: 0, levels: [] }] };
	await writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO, CAPS3, quick);
	assert.deepEqual(pt.stores.map((w) => w.flags),
		[SLOT.RESTORE | SLOT.FIRST, SLOT.RESTORE, SLOT.RESTORE | SLOT.LAST]);
	assert.equal(pt.restored, 1);
	// clearing one slot from the dialog is no restore
	const one = calFake();
	await clearSlot(calDev(one.link), 2, await one.link.patuneLevelSlots(), quick, CAPS);
	assert.deepEqual(one.pt.stores.map((w) => w.flags), [SLOT.BLOCK]);
});

test("calibration backup: Escape doesn't close the dialog while the radio is being written", async () => {
	const { link } = calFake();
	const dlg = calibrationDialog({ t, onRadio: { dev: calDev(link), radio: CAL_RADIO, step: 16, flag: true, caps: CAPS3,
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
			writeCalibration(calDev(link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS3, quick);
		await assert.rejects(run, (e) => e instanceof CalError && e.key === "split" && e.params.tx === "441.00000");
		assert.deepEqual([pt.vfo.on, pt.vfo.hz, pt.vfo.tx, pt.vfo.mode], [false, 446000000, 441000000, "dmr"]);
		assert.equal(pt.levelSlotWrites, 0);
	}
	// simplex: nothing to put back
	const simplex = calFake();
	simplex.pt.noVfoTx = true;
	simplex.pt.vfo.tx = 446000000;
	emptied(simplex.pt);
	assert.equal((await writeCalibration(calDev(simplex.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS3, quick)).note, null);
	assert.equal(simplex.pt.vfo.on, false);
	// memory mode comes back when the split doesn't, and a radio left in its VFO is said
	const stuck = calFake();
	emptied(stuck.pt);
	stuck.pt.txStuck = true;
	await writeCalibration(calDev(stuck.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS3, quick);
	assert.equal(stuck.pt.vfo.on, false);
	const vfo = calFake();
	emptied(vfo.pt);
	vfo.pt.modeStuck = true;
	assert.equal((await writeCalibration(calDev(vfo.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS3, quick)).note, "mode");
	// a load the radio doesn't hold afterward says the VFO with the mismatch
	const lost = calFake();
	emptied(lost.pt);
	lost.pt.txStuck = true;
	lost.pt.lose = 0;
	await assert.rejects(writeCalibration(calDev(lost.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS3, quick),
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
	const plain = calFake(4);
	emptied(plain.pt);
	await assert.rejects(writeCalibration(calDev(plain.link), parseCalibration(text), CAL_RADIO, { menu: true, check: false }, quick),
		(e) => e instanceof CalError && e.key === "block");
});

test("calibration on the radio: without the radio's check, 0.15's own rule decides before any write", async () => {
	// blocker 7, round 3 finding 8: factory 1200/1000/1400. The file's 1100/0/0 is one 0.15 takes (the factory drives dip
	// at the second level, so no order applies there): it loads
	const dip = [1200, 1000, 1400, 2600, 2600];
	const { pt, link } = radio({ base: dip, check: false });
	pt.levelSlots = [{ hz: 146000000, drives: [0, 0, 1420, 0, 0] }, { hz: 446000000, drives: [0, 1090, 0, 0, 0] }, null];
	const file = { format: "crucible-calibration/1", board: "Test", slots: [
		{ hz: 146000000, levels: [0, 0, 1450].map((drive, i) => ({ name: `l${i}`, drive, reference: dip[i] })) },
		{ hz: 446000000, levels: [{ name: "l0", drive: 1100, reference: 1200 }] }, { hz: 0, levels: [] }] };
	await writeCalibration(calDev(link), parseCalibration(JSON.stringify(file)), CAL_RADIO, { menu: true, slots: 3 }, quick);
	assert.deepEqual((await link.patuneLevelSlots()).map((s) => s.drives.slice(0, 3)), [[0, 0, 1450], [1100, 0, 0], [0, 0, 0]]);
	const levels = dip.map((base, i) => ({ name: `l${i}`, base, min: Math.max(1, base - 100), max: base + 100, alias: i }));
	assert.equal(refused(levels, d8(1100)), null);
	assert.deepEqual(refused(levels, d8(0, 1200)), { at: 1, kind: "level" });	// over its own maximum, 1100
	assert.deepEqual(refused(levels, d8(0, 0, 2700)), { at: 2, kind: "level" });
	assert.deepEqual(refused([{ base: 1000, min: 900, max: 1100, alias: 0 }, { base: 1200, min: 1000, max: 1300, alias: 1 }],
		d8(0, 900)), { at: 1, kind: "level" });
	// factory 1000/1500/2000, the first level's bounds 900-1100: a second slot at 1150/1550 is inside its neighbors' drives
	// but over the first level's own maximum. Refused before the first slot is written
	const rising = radio({ base: [1000, 1500, 2000, 2600, 2600], check: false });
	emptied(rising.pt);
	const over = { format: "crucible-calibration/1", board: "Test", slots: [
		{ hz: 146000000, levels: [{ name: "l0", drive: 1050, reference: 1000 }] },
		{ hz: 446000000, levels: [{ name: "l0", drive: 1150, reference: 1000 }, { name: "l1", drive: 1550, reference: 1500 }] },
		{ hz: 0, levels: [] }] };
	await assert.rejects(writeCalibration(calDev(rising.link), parseCalibration(JSON.stringify(over)), CAL_RADIO,
		{ menu: true, slots: 3 }, quick), (e) => e instanceof CalError && e.key === "level" && e.params.mhz === "446.00000");
	assert.equal(rising.pt.levelSlotWrites, 0);
	// a firmware without the check whose rule is unknown (not a 0.15 release): refused before any write
	const unknown = radio({ check: false });
	emptied(unknown.pt);
	await assert.rejects(writeCalibration(calDev(unknown.link), parseCalibration(FILE_15_10), { ...CAL_RADIO, firmware: "abc123" },
		{ menu: true, slots: 3 }, quick), (e) => e instanceof CalError && e.key === "rule");
	assert.equal(unknown.pt.levelSlotWrites, 0);
	// a 0.15 test build with CHECK alone (slot_check): checked on the radio, written slot by slot
	const sc = radio({ check: false, slotCheck: true });
	emptied(sc.pt);
	await writeCalibration(calDev(sc.link), parseCalibration(FILE_15_10), { ...CAL_RADIO, firmware: "abc123" },
		{ menu: true, slots: 3, check: true }, quick);
	assert.deepEqual(sc.pt.checks, [0, 2]);
	assert.deepEqual(sc.pt.stores.map((w) => w.flags), [0, SLOT.LAST]);
});

// ---- PR #582 round 3 ----

const PAIR = [{ hz: 446000000, drives: [660, 0, 0, 0, 0] }, { hz: 449000000, drives: [650, 0, 0, 0, 0] }, null, null];
const pairFile = async () => {
	const source = calFake(4);
	source.pt.levelSlots = structuredClone(PAIR);
	return (await readCalibration(calDev(source.link), CAL_RADIO, 16, new Date(), quick)).file;
};
const hzOf = async (link) => (await link.patuneLevelSlots()).map((s) => s.hz);

test("round 3, finding 2: a pair onto an empty radio is stored together", async () => {
	const file = await pairFile();
	assert.equal(file.pairs, "marked");
	// the second frequency stops tuning after the first write: the radio holds the restore's writes, so nothing is stored
	const cut = calFake(4);
	emptied(cut.pt);
	cut.pt.onStore = (pt) => pt.untunable.add(449000000);
	await assert.rejects(writeCalibration(calDev(cut.link), parseCalibration(JSON.stringify(file)), CAL_RADIO, CAPS, quick),
		(e) => e instanceof CalError && e.key === "tune" && e.done?.key === "nothing_written");
	assert.deepEqual(await hzOf(cut.link), [0, 0, 0, 0]);
	// the answer to the last write is lost, and the retry is refused: the slots read back say the restore is stored
	const lost = calFake(4);
	emptied(lost.pt);
	lost.pt.loseReply = (flags) => !!(flags & SLOT.LAST);
	const done = await writeCalibration(calDev(lost.link), parseCalibration(JSON.stringify(file)), CAL_RADIO, CAPS,
		{ ...quick, retries: 2 });
	assert.equal(done.changed, true);
	assert.deepEqual(await hzOf(lost.link), [446000000, 449000000, 0, 0]);
	// a three-slot file's slot served its own frequency only: here it serves its block, and the load says so
	const four = calFake(4);
	emptied(four.pt);
	const widened = (await writeCalibration(calDev(four.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS, quick)).widened;
	assert.deepEqual(widened.map((w) => [w.mhz, w.lo, w.hi]), [["146.00000", "140.00000", "149.99999"],
		["446.00000", "440.00000", "449.99999"]]);
});

test("round 3, finding 5: a clear writes the slot the person confirmed, or asks again", async () => {
	// the confirmation shows 446 MHz in slot 3; before Clear, another computer puts 146.52 MHz there
	const { pt, link } = calFake();
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	const said = [];
	await showCalibrationFiles({ heading, body, acts, dev: calDev(link), radio: CAL_RADIO, step: 16, flag: true, caps: CAPS3,
		t, say: (m) => said.push(m), close: () => {}, wait: quick });
	buttonNamed(body, "editor.patune.cal_clear {\"n\":3}").click();
	assert.match(body.textContent, /editor\.patune\.cal_clear_confirm_block .*"lo":"440\.00000"/);
	pt.levelSlots[2] = { hz: 146520000, drives: [990, 0, 0, 0, 0] };
	pt.levelSlots[0] = null;
	buttonNamed(acts, "editor.patune.cal_clear_yes").click();
	for (let i = 0; i < 5; i++) await tick();
	assert.equal(pt.levelSlotWrites, 0);
	assert.match(said.at(-1), /editor\.patune\.cal_clear_changed/);
	// asked again, on what the slot holds now: alone in the 140-149 MHz block
	assert.match(body.textContent, /editor\.patune\.cal_clear_confirm_block .*"lo":"140\.00000"/);
	buttonNamed(acts, "editor.patune.cal_clear_yes").click();
	for (let i = 0; i < 5; i++) await tick();
	assert.equal(pt.levelSlotWrites, 1);
	assert.equal(pt.levelSlots[2], null);
	// a slot that came into the block since changes what the clear leaves: nothing is written
	const peer = calFake(4);
	const shown = await peer.link.patuneLevelSlots();
	peer.pt.levelSlots[3] = { hz: 449000000, drives: [650, 0, 0, 0, 0] };
	const r = await clearSlot(calDev(peer.link), 2, shown, quick, CAPS);
	assert.ok(r.changed);
	assert.equal(peer.pt.levelSlotWrites, 0);
	// the write expects the record shown: a change between the last read and the write is refused by the radio, and
	// the page asks again on what the slot holds now
	const race = calFake();
	const seen = await race.link.patuneLevelSlots();
	const dev = calDev(race.link);
	const storeSlot = dev.storeSlot;
	dev.storeSlot = (...args) => {
		race.pt.levelSlots[2] = { hz: 446000000, drives: [700, 0, 0, 0, 0] };
		dev.storeSlot = storeSlot;
		return storeSlot(...args);
	};
	const again = await clearSlot(dev, 2, seen, quick, CAPS);
	assert.equal(again.changed?.[2].drives[0], 700);
	assert.deepEqual(race.pt.levelSlots[2].drives.slice(0, 1), [700]);
	assert.equal(race.pt.levelSlotWrites, 0);
});

test("round 3, finding 7: every write's frequency is tuned before the first, and a stop says what was written", async () => {
	const u1 = { hz: 446000000, drives: [660, 0, 0, 0, 0] }, w2 = { hz: 436000000, drives: [640, 0, 0, 0, 0] };
	const swapFile = { format: "crucible-calibration/1", board: "Test", pairs: "marked", slots: [
		{ hz: 436500000, levels: [{ name: "−L", drive: 650, reference: 608 }] },
		{ hz: 446500000, levels: [{ name: "−L", drive: 655, reference: 608 }] }, { hz: 0, levels: [] }, { hz: 0, levels: [] }] };
	const parsed = () => parseCalibration(JSON.stringify(swapFile));
	const ops = planWrites([u1, w2, { hz: 0, drives: d8() }, { hz: 0, drives: d8() }], parsed().slots, true);
	assert.equal(ops[0].next.hz, 0);
	// the temporary clear's frequency doesn't tune: found before any write
	const r = calFake(4);
	r.pt.levelSlots = [structuredClone(u1), structuredClone(w2), null, null];
	r.pt.untunable.add(ops[0].old.hz);
	await assert.rejects(writeCalibration(calDev(r.link), parsed(), CAL_RADIO, CAPS, quick),
		(e) => e instanceof CalError && e.key === "tune");
	assert.equal(r.pt.levelSlotWrites, 0);
	// a frequency that stops tuning after the first write: held, nothing is stored; not held, the writes made are named
	for (const held of [true, false]) {
		const x = calFake(4);
		x.pt.held = held;
		x.pt.levelSlots = [structuredClone(u1), structuredClone(w2), null, null];
		x.pt.onStore = (pt) => pt.untunable.add(ops[1].next.hz || ops[1].old.hz);
		await assert.rejects(writeCalibration(calDev(x.link), parsed(), CAL_RADIO, { ...CAPS, held }, quick),
			(e) => e instanceof CalError && e.key === "tune" &&
				(held ? e.done.key === "nothing_written" : e.done.key === "some_written_undo" && e.done.params.n === 1));
		assert.deepEqual(await hzOf(x.link), held ? [446000000, 436000000, 0, 0] : ops[0].slot === 0 ?
			[0, 436000000, 0, 0] : [446000000, 0, 0, 0]);
	}
});

test("round 3, finding 9: a four-slot file 0.15.10 saved loads, its pair as a pair, and as a no-op on its radio", async () => {
	const legacy = await pairFile();
	delete legacy.pairs;
	for (const sl of legacy.slots) delete sl.exact;
	const text = JSON.stringify(legacy);
	assert.deepEqual(parseCalibration(text).slots.map((s) => s.exact), [true, true, false, false]);
	const same = calFake(4);
	same.pt.levelSlots = structuredClone(PAIR);
	assert.equal((await writeCalibration(calDev(same.link), parseCalibration(text), CAL_RADIO, CAPS, quick)).changed, false);
	const old = radio({ slotCount: 4, check: false });
	old.pt.levelSlots = structuredClone(PAIR);
	assert.equal((await writeCalibration(calDev(old.link), parseCalibration(text), CAL_RADIO, { menu: true }, quick)).changed,
		false);
	const empty = calFake(4);
	emptied(empty.pt);
	await writeCalibration(calDev(empty.link), parseCalibration(text), CAL_RADIO, CAPS, quick);
	assert.deepEqual(await hzOf(empty.link), [446000000, 449000000, 0, 0]);
	assert.throws(() => parseCalibration(JSON.stringify({ ...legacy, pairs: "other" })), CalError);
});

test("round 3, finding 10: a backup keeps the VFO's tones and mode, and leaves a channel with temporary changes alone", async () => {
	// a VFO in DMR with tones: the radio takes tones in FM only, so they are put back before the mode
	const { pt, link } = calFake();
	Object.assign(pt.vfo, { on: true, mode: "dmr", tones: { 1: "ctcss:885", 2: "ctcss:1000" } });
	const { note } = await readCalibration(calDev(link), CAL_RADIO, 16, new Date(), quick);
	assert.equal(note, null);
	assert.deepEqual([pt.vfo.on, pt.vfo.mode, pt.vfo.tones], [true, "dmr", { 1: "ctcss:885", 2: "ctcss:1000" }]);
	// a channel with temporary changes: refused before the radio leaves it
	for (const job of ["save", "load"]) {
		const r = calFake();
		r.pt.temporary = true;
		if (job === "load") emptied(r.pt);
		const run = job === "save" ? readCalibration(calDev(r.link), CAL_RADIO, 16, new Date(), quick) :
			writeCalibration(calDev(r.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS3, quick);
		await assert.rejects(run, (e) => e instanceof CalError && e.key === "temporary");
		assert.deepEqual([r.pt.vfo.on, r.pt.vfo.hz, r.pt.vfo.mode], [false, 446000000, "dmr"]);
		assert.equal(r.pt.levelSlotWrites, 0);
	}
	// a tone that doesn't come back is said
	const tone = calFake();
	const dev = calDev(tone.link);
	const set = dev.tone;
	dev.tone = (which, kind, value) => (which === 1 && kind === "ctcss" ? Promise.resolve() : set(which, kind, value));
	assert.equal((await readCalibration(dev, CAL_RADIO, 16, new Date(), quick)).note, "restore");
});

test("round 3, finding 11: a slot read that fails after the writes keeps the VFO's warning and the result", async () => {
	const r = calFake();
	emptied(r.pt);
	r.pt.txStuck = true;
	r.pt.listFail = true;
	await assert.rejects(writeCalibration(calDev(r.link), parseCalibration(FILE_15_10), CAL_RADIO, CAPS3, quick),
		(e) => e instanceof CalError && e.key === "read" && e.vfo === "restore");
	// the dialog shows a clear's result, then the slot list that couldn't be read
	const c = calFake();
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	const said = [];
	await showCalibrationFiles({ heading, body, acts, dev: calDev(c.link), radio: CAL_RADIO, step: 16, flag: true, caps: CAPS3,
		t, say: (m) => said.push(m), close: () => {}, wait: quick });
	buttonNamed(body, "editor.patune.cal_clear {\"n\":3}").click();
	c.pt.listFail = true;	// once the clear is written
	buttonNamed(acts, "editor.patune.cal_clear_yes").click();
	await new Promise((r) => setTimeout(r, 600));	// past the link's time-out
	assert.match(said.at(-1), /editor\.patune\.cal_cleared.*editor\.patune\.cal_err_link/);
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

// ---- PR #600 review ----

const storeBytes = (slot, hz, drives, old, flags, token, sum = 0) => {
	const p = new Uint8Array(51), v = new DataView(p.buffer);
	p.set([12, slot]);
	v.setUint32(2, hz, true);
	v.setUint32(6, old.hz, true);
	for (let i = 0; i < 8; i++) {
		v.setUint16(10 + 2 * i, drives[i] || 0, true);
		v.setUint16(26 + 2 * i, old.drives[i] || 0, true);
	}
	p[42] = flags;
	v.setUint32(43, token, true);
	v.setUint32(47, sum, true);
	return p;
};

test("PR #600 finding 1: a held load's writes carry one token, and another restore's write is refused", async () => {
	const file = parseCalibration(JSON.stringify(await pairFile()));
	const a = calFake(4), b = calFake(4);
	emptied(a.pt);
	emptied(b.pt);
	await writeCalibration(calDev(a.link), file, CAL_RADIO, CAPS, quick);
	await writeCalibration(calDev(b.link), file, CAL_RADIO, CAPS, quick);
	assert.equal(a.pt.tokens.length, 2);
	assert.ok(a.pt.tokens[0] && a.pt.tokens[0] === a.pt.tokens[1]);
	assert.notEqual(a.pt.tokens[0], b.pt.tokens[0]);
	assert.ok(a.pt.requests.includes(51));
	// a delayed LAST of another restore, between this restore's writes: refused, and this restore stores whole
	const c = calFake(4);
	emptied(c.pt);
	const late = [];
	c.pt.onStore = (pt) => {
		if (late.length) return;
		late.push(pt.store(storeBytes(3, pt.vfo.tx, [655], { hz: 0, drives: d8() }, SLOT.RESTORE | SLOT.LAST,
			(pt.stageToken ^ 1) >>> 0))[0]);
	};
	await writeCalibration(calDev(c.link), file, CAL_RADIO, CAPS, quick);
	assert.deepEqual(late, [7]);
	assert.deepEqual(await hzOf(c.link), [446000000, 449000000, 0, 0]);
});

test("PR #600 finding 2: a pair loads only where the radio holds the restore's writes", async () => {
	const file = await pairFile();
	for (const text of [JSON.stringify(file), JSON.stringify({ ...file, slots: file.slots.slice(0, 3) })]) {
		const r = calFake(4);
		emptied(r.pt);
		r.pt.held = false;
		await assert.rejects(writeCalibration(calDev(r.link), parseCalibration(text), CAL_RADIO, { ...CAPS, held: false }, quick),
			(e) => e instanceof CalError && e.key === "pair_held" && e.params.lo === "440.00000");
		assert.equal(r.pt.levelSlotWrites, 0);
	}
	// the radio that holds the pair already: nothing to write, on such a firmware too
	const same = calFake(4);
	same.pt.levelSlots = structuredClone(PAIR);
	same.pt.held = false;
	assert.equal((await writeCalibration(calDev(same.link), parseCalibration(JSON.stringify(file)), CAL_RADIO,
		{ ...CAPS, held: false }, quick)).changed, false);
});

test("PR #600 finding 3: a clear whose block changed after the confirmation writes nothing and asks again", async () => {
	// held: the radio compares the block's checksum (BLOCK); a peer added just before the write is refused
	const r = calFake(4);
	const shown = await r.link.patuneLevelSlots();
	const dev = calDev(r.link);
	const storeSlot = dev.storeSlot;
	dev.storeSlot = (...args) => {
		r.pt.levelSlots[3] = { hz: 449000000, drives: [650, 0, 0, 0, 0] };
		dev.storeSlot = storeSlot;
		return storeSlot(...args);
	};
	const res = await clearSlot(dev, 2, shown, quick, CAPS);
	assert.equal(res.changed?.[3].hz, 449000000);
	assert.equal(r.pt.levelSlots[2].hz, 446000000);
	assert.equal(r.pt.levelSlotWrites, 0);
	assert.ok(r.pt.requests.includes(51));
	// the block as shown: the clear goes through with the checksum
	const ok = calFake(4);
	const seen = await ok.link.patuneLevelSlots();
	assert.equal((await clearSlot(calDev(ok.link), 2, seen, quick, CAPS)).changed, undefined);
	assert.equal(ok.pt.levelSlots[2], null);
	// a change while tuning asks again before the write
	const tuning = calFake(4);
	const before = await tuning.link.patuneLevelSlots();
	const d = calDev(tuning.link);
	const vfoSet = d.vfoSet;
	d.vfoSet = (hz) => {
		tuning.pt.levelSlots[3] = { hz: 449000000, drives: [650, 0, 0, 0, 0] };
		return vfoSet(hz);
	};
	assert.equal((await clearSlot(d, 2, before, quick, CAPS)).changed?.[3].hz, 449000000);
	assert.equal(tuning.pt.levelSlotWrites, 0);
	// in the dialog: asked again, on the block as it is now
	const ui = calFake(4);
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	const said = [];
	await showCalibrationFiles({ heading, body, acts, dev: calDev(ui.link), radio: CAL_RADIO, step: 16, flag: true, caps: CAPS,
		t, say: (m) => said.push(m), close: () => {}, wait: quick });
	buttonNamed(body, "editor.patune.cal_clear {\"n\":3}").click();
	assert.match(body.textContent, /editor\.patune\.cal_clear_confirm_block /);
	ui.pt.onStore = null;
	const real = ui.pt.store.bind(ui.pt);
	ui.pt.store = (p) => {
		ui.pt.levelSlots[3] = { hz: 449000000, drives: [650, 0, 0, 0, 0] };
		ui.pt.store = real;
		return real(p);
	};
	buttonNamed(acts, "editor.patune.cal_clear_yes").click();
	for (let i = 0; i < 8; i++) await tick();
	assert.equal(ui.pt.levelSlots[2].hz, 446000000);
	assert.match(said.at(-1), /editor\.patune\.cal_clear_changed/);
	assert.match(body.textContent, /editor\.patune\.cal_clear_confirm_other .*"m":4,"other":"449\.00000"/);
});

test("PR #600 finding 4: a clear the radio refuses after a write is found before the first write", async () => {
	// the radio's slots 146, 436 and 446 MHz; the file changes 146 and clears 436, in that order
	const file = JSON.stringify({ format: "crucible-calibration/1", board: "Test", pairs: "marked", slots: [
		{ hz: 146000000, levels: [{ name: "−L", drive: 990, reference: 0 }] }, { hz: 0, levels: [] },
		{ hz: 446000000, levels: [{ name: "−L", drive: 660, reference: 0 }, { name: "L", drive: 1120, reference: 0 }] }] });
	const plan = planWrites(radio({ levelSlots: "full" }).pt.levelSlots.map((s) => s ? { hz: s.hz, drives: d8(...s.drives) } :
		{ hz: 0, drives: d8() }), parseCalibration(file).slots, false);
	assert.deepEqual(plan.map((o) => [o.slot, o.next.hz]), [[0, 146000000], [1, 0]]);
	for (const held of [false, true]) {
		const r = radio({ levelSlots: "full", held });
		r.pt.refuseAt.add(436000000);	// tunes and says ready, and refuses a write (a trial, a transmission)
		await assert.rejects(writeCalibration(calDev(r.link), parseCalibration(file), CAL_RADIO, { ...CAPS, menu: false, held },
			quick), (e) => e instanceof CalError && e.key === "clear" && e.params.n === 2 && e.params.mhz === "436.00000");
		assert.equal(r.pt.levelSlotWrites, 0);
	}
	const ok = radio({ levelSlots: "full" });
	await writeCalibration(calDev(ok.link), parseCalibration(file), CAL_RADIO, { ...CAPS, menu: false }, quick);
	assert.deepEqual(ok.pt.checks.sort(), [0, 1]);
	assert.equal(ok.pt.levelSlots[1], null);
});

test("PR #600 finding 5: a held last write whose answer and read back are lost is unknown, not unwritten", async () => {
	const file = parseCalibration(JSON.stringify(await pairFile()));
	const r = calFake(4);
	emptied(r.pt);
	r.pt.loseReply = (flags) => !!(flags & SLOT.LAST);
	r.pt.listFailAfterLast = true;
	await assert.rejects(writeCalibration(calDev(r.link), file, CAL_RADIO, CAPS, { ...quick, retries: 1 }),
		(e) => e instanceof CalError && e.key === "unconfirmed" && !e.done);
	assert.deepEqual(r.pt.levelSlots.map((s) => s?.hz || 0), [446000000, 449000000, 0, 0]);	// the radio stored the pair
	// a reply that isn't slots is as unknown
	const bad = calFake(4);
	emptied(bad.pt);
	bad.pt.loseReply = (flags) => !!(flags & SLOT.LAST);
	bad.pt.listBad = true;
	await assert.rejects(writeCalibration(calDev(bad.link), file, CAL_RADIO, CAPS, { ...quick, retries: 1 }),
		(e) => e instanceof CalError && e.key === "unconfirmed");
});

test("PR #600 finding 6: a load stopped part way names the writes made", async () => {
	const u1 = { hz: 446000000, drives: [660, 0, 0, 0, 0] }, w2 = { hz: 436000000, drives: [640, 0, 0, 0, 0] };
	const swapFile = JSON.stringify({ format: "crucible-calibration/1", board: "Test", pairs: "marked", slots: [
		{ hz: 436500000, levels: [{ name: "−L", drive: 650, reference: 608 }] },
		{ hz: 446500000, levels: [{ name: "−L", drive: 655, reference: 608 }] }, { hz: 0, levels: [] }, { hz: 0, levels: [] }] });
	const x = calFake(4);
	x.pt.held = false;
	x.pt.levelSlots = [structuredClone(u1), structuredClone(w2), null, null];
	const ops = planWrites([u1, w2, { hz: 0, drives: d8() }, { hz: 0, drives: d8() }].map((s) => ({ hz: s.hz, drives: d8(...s.drives) })),
		parseCalibration(swapFile).slots, true);
	x.pt.onStore = (pt) => pt.untunable.add(ops[1].next.hz || ops[1].old.hz);
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	const said = [];
	await showCalibrationFiles({ heading, body, acts, dev: calDev(x.link), radio: CAL_RADIO, step: 16, flag: true,
		caps: { ...CAPS, held: false }, t, say: (m) => said.push(m), close: () => {}, wait: quick });
	const picker = body.find((e) => e.tagName === "INPUT");
	picker.files = [{ text: async () => swapFile }];
	picker.dispatch("change");
	for (let i = 0; i < 20; i++) await tick();
	const first = ops[0];
	assert.match(said.at(-1), new RegExp(`cal_some_written_undo .*"made":"editor\\.patune\\.cal_made_clear .*\\\\"n\\\\":${
		first.slot + 1},\\\\"mhz\\\\":\\\\"${(first.old.hz / 1e6).toFixed(5)}`));
});

// ---- PR #600 review, round 2 ----

const fourFile = (...slots) => JSON.stringify({ format: "crucible-calibration/1", board: "Test", pairs: "marked",
	slots: [0, 1, 2, 3].map((i) => slots[i] ? { hz: slots[i].hz, levels: slots[i].drives.map((drive) => ({ name: "−L", drive,
		reference: 0 })) } : { hz: 0, levels: [] }) });
const slotsOf = (pt) => pt.levelSlots.map((s) => s ? { hz: s.hz, drives: d8(...s.drives) } : { hz: 0, drives: d8() });

test("PR #600 round 2, finding 2: a load that clears both slots of the radio's pair needs held writes", async () => {
	// the radio holds 446 and 449 MHz in one block; the file clears both: written one at a time, a load that stopped
	// after the first clear (the second refused, say) would leave 449 MHz serving the whole block
	const file = fourFile();
	const stuck = calFake(4);
	stuck.pt.levelSlots = structuredClone(PAIR);
	const ops = planWrites(slotsOf(stuck.pt), parseCalibration(file).slots, true);
	assert.deepEqual(ops.map((o) => [o.slot, o.next.hz]), [[0, 0], [1, 0]]);
	assert.equal(exposedBlock(slotsOf(stuck.pt), parseCalibration(file).slots, ops), 44);
	stuck.pt.held = false;
	const dev = calDev(stuck.link);
	const storeSlot = dev.storeSlot;
	dev.storeSlot = (...args) => (args[4] & SLOT.CHECK) || args[0] !== 1 ? storeSlot(...args) :
		Promise.reject(Object.assign(new Error("refused"), { status: 2 }));
	await assert.rejects(writeCalibration(dev, parseCalibration(file), CAL_RADIO, { ...CAPS, held: false }, quick),
		(e) => e instanceof CalError && e.key === "pair_split" && e.params.lo === "440.00000" && e.params.hi === "449.99999");
	assert.equal(stuck.pt.levelSlotWrites, 0);
	assert.deepEqual(await hzOf(stuck.link), [446000000, 449000000, 0, 0]);
	// one write that leaves the block as the file has it is safe; held writes clear both together
	const one = calFake(4);
	one.pt.levelSlots = structuredClone(PAIR);
	one.pt.held = false;
	await writeCalibration(calDev(one.link), parseCalibration(fourFile(PAIR[0])), CAL_RADIO, { ...CAPS, held: false }, quick);
	assert.deepEqual(await hzOf(one.link), [446000000, 0, 0, 0]);
	const held = calFake(4);
	held.pt.levelSlots = structuredClone(PAIR);
	await writeCalibration(calDev(held.link), parseCalibration(file), CAL_RADIO, CAPS, quick);
	assert.deepEqual(await hzOf(held.link), [0, 0, 0, 0]);
});

test("PR #600 round 2, finding 5: a read back short of the radio's slots never confirms a load", async () => {
	// a four-slot radio with 145 MHz in slot 4; the file clears slot 4 alone. The held last write gets no answer and
	// isn't stored, and the read back holds three slots that match the file
	const keep = { hz: 446000000, drives: [660, 0, 0, 0, 0] }, other = { hz: 145000000, drives: [990, 0, 0, 0, 0] };
	const file = parseCalibration(fourFile(keep));
	const r = calFake(4);
	r.pt.levelSlots = [structuredClone(keep), null, null, structuredClone(other)];
	const dev = calDev(r.link);
	const storeSlot = dev.storeSlot;
	dev.storeSlot = (...args) => {
		if (args[4] & SLOT.CHECK) return storeSlot(...args);
		r.pt.listShort = true;
		return Promise.reject(new Error("no answer"));
	};
	await assert.rejects(writeCalibration(dev, file, CAL_RADIO, CAPS, { ...quick, retries: 1 }),
		(e) => e instanceof CalError && e.key === "unconfirmed");
	assert.equal(r.pt.levelSlots[3].hz, 145000000);
	// the read after the writes: a radio that wrote one slot and lost the clear of slot 4, read back short
	const w = calFake(4);
	w.pt.held = false;
	w.pt.levelSlots = [{ hz: 446000000, drives: [640, 0, 0, 0, 0] }, null, null, structuredClone(other)];
	const d = calDev(w.link);
	const real = d.storeSlot;
	d.storeSlot = (...args) => {
		if (!(args[4] & SLOT.CHECK) && args[0] === 3) {
			w.pt.listShort = true;
			return Promise.resolve();
		}
		return real(...args);
	};
	await assert.rejects(writeCalibration(d, file, CAL_RADIO, { ...CAPS, held: false }, quick),
		(e) => e instanceof CalError && e.key === "mismatch");
	assert.equal(w.pt.levelSlots[3].hz, 145000000);
});

// ---- PR #600 review, round 3 ----

test("PR #600 round 3, finding 3: a clear needs the radio's block guard, on every try", async () => {
	// BLOCK: the first try is refused (a busy frequency), and the peer 449 MHz leaves the block before the retry. The
	// retry carries the block as confirmed, so the radio refuses the clear and the page asks again
	const PEERED = [null, null, { hz: 446000000, drives: [660, 0, 0, 0, 0] }, { hz: 449000000, drives: [650, 0, 0, 0, 0] }];
	const r = calFake(4);
	r.pt.levelSlots = structuredClone(PEERED);
	const shown = await r.link.patuneLevelSlots();
	const dev = calDev(r.link);
	const storeSlot = dev.storeSlot;
	let tries = 0;
	dev.storeSlot = (...args) => {
		if (++tries === 1) return Promise.reject(Object.assign(new Error("busy"), { status: 7 }));
		r.pt.levelSlots[3] = null;
		return storeSlot(...args);
	};
	const res = await clearSlot(dev, 2, shown, quick, CAPS);
	assert.equal(tries, 2);
	assert.equal(res.changed?.[3].hz, 0);
	assert.equal(r.pt.levelSlots[2].hz, 446000000);
	assert.equal(r.pt.levelSlotWrites, 0);
	// without BLOCK the page can't tell what the block holds at the write: the clear is refused before anything is tuned
	const old = calFake(4);
	old.pt.held = false;
	old.pt.levelSlots = structuredClone(PEERED);
	const seen = await old.link.patuneLevelSlots();
	// every call the page makes to the radio is counted: the refusal comes before any tuning, read or write
	const calls = [];
	const counted = Object.fromEntries(Object.entries(calDev(old.link)).map(([name, f]) =>
		[name, (...args) => { calls.push(name); return f(...args); }]));
	await assert.rejects(clearSlot(counted, 2, seen, quick, { held: false }),
		(e) => e instanceof CalError && e.key === "clear_guard");
	assert.deepEqual(calls, []);
	assert.equal(old.pt.levelSlotWrites, 0);
	assert.deepEqual(old.pt.stores, []);
	assert.equal(old.pt.vfo.on, false);
	// and the dialog offers no Clear, and says why
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	await showCalibrationFiles({ heading, body, acts, dev: calDev(old.link), radio: CAL_RADIO, step: 16, flag: true,
		caps: { ...CAPS, held: false }, t, say: () => {}, close: () => {}, wait: quick });
	assert.equal(buttonNamed(body, "editor.patune.cal_clear "), null);
	assert.match(body.textContent, /editor\.patune\.cal_err_clear_guard/);
});

test("PR #600 round 3, finding 5: the slot count comes from the radio's firmware, from the first read on", async () => {
	// a four-slot radio with 145 MHz in slot 4 answers three slots from the first read: the load plans nothing
	const other = { hz: 145000000, drives: [990, 0, 0, 0, 0] };
	const r = calFake(4);
	r.pt.levelSlots = [null, null, null, structuredClone(other)];
	r.pt.listShort = true;
	await assert.rejects(writeCalibration(calDev(r.link), parseCalibration(fourFile()), CAL_RADIO, CAPS, quick),
		(e) => e instanceof CalError && e.key === "slot_count" && e.params.got === 3);
	assert.equal(r.pt.levelSlotWrites, 0);
	assert.equal(r.pt.levelSlots[3].hz, 145000000);
	// the dialog lists no slots, so offers no Clear on them, and saves no file
	const heading = new El("h2"), body = new El("div"), acts = new El("div");
	const said = [];
	await showCalibrationFiles({ heading, body, acts, dev: calDev(r.link), radio: CAL_RADIO, step: 16, flag: true, caps: CAPS,
		t, say: (m) => said.push(m), close: () => {}, wait: quick });
	assert.match(said.at(-1), /editor\.patune\.cal_err_slot_count/);
	assert.equal(buttonNamed(body, "editor.patune.cal_clear "), null);
	assert.equal(buttonNamed(acts, "editor.patune.cal_save"), null);
	// the dialog opened on four slots, then Save reads three: the count is refused on that read, and Save makes no other
	// call to the radio (no tuning, no VFO put back, no write) and saves no file. 146 MHz in slot 1 is one a Save that
	// read the three slots unchecked would tune to
	const s = calFake(4);
	s.pt.levelSlots = [{ hz: 146000000, drives: [985, 0, 0, 0, 0] }, null, null, structuredClone(other)];
	const files = [], told = [], calls = [];
	const counted = Object.fromEntries(Object.entries(calDev(s.link)).map(([name, f]) =>
		[name, (...args) => { calls.push(name); return f(...args); }]));
	const shown = new El("h2"), list = new El("div"), row = new El("div");
	await showCalibrationFiles({ heading: shown, body: list, acts: row, dev: counted, radio: CAL_RADIO, step: 16,
		flag: true, caps: CAPS, t, say: (m, kind) => told.push([m, kind]), close: () => {}, wait: quick,
		download: (name, bytes) => files.push([name, bytes]) });
	assert.ok(buttonNamed(list, "editor.patune.cal_clear {\"n\":4}"));
	s.pt.listShort = true;
	calls.length = 0;
	told.length = 0;
	buttonNamed(row, "editor.patune.cal_save").click();
	for (let i = 0; i < 8; i++) await tick();
	assert.deepEqual(calls, ["slots"]);
	assert.deepEqual(told, [["editor.patune.cal_working", undefined],
		["editor.patune.cal_err_slot_count {\"got\":3}", "bad"]]);
	assert.deepEqual(files, []);
	assert.equal(s.pt.vfo.on, false);
	assert.equal(s.pt.levelSlotWrites, 0);
	assert.deepEqual(s.pt.stores, []);
});
