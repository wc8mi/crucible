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

// ---- a radio that calibrates itself (level_menu, ADR 017): the page keeps the files of its slots ----

const { readCalibration, writeCalibration, parseCalibration, planWrites, clearSlot, showCalibrationFiles, CalError } =
	await import("../static/js/editor/pa_calfile.js");

const calDev = (link) => ({
	slots: () => link.patuneLevelSlots(),
	storeSlot: (...args) => link.patuneLevelStoreSlot(...args),
	levelInfo: () => link.patuneLevelInfo(),
	view: async () => ({ ...await link.viewKeys(0), ...await link.viewKeys(1) }),
	vfo: (on) => link.vfo(on),
	vfoSet: (hz) => link.vfoSet(hz),
	mode: (mode) => link.radioMode(mode),
	tone: (...args) => link.radioTone(...args),
});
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
	assert.equal(note, "offset");	// the VFO had a repeater offset, which tuning drops: said, not hidden
	assert.equal(pt.vfo.on, false);
	assert.equal(pt.vfo.hz, 446000000);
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
	// both inside their limits, but the second lower than the first: refused before any write
	const unordered = structuredClone(file);
	unordered.slots[0].levels[0].drive = 1080;
	unordered.slots[0].levels[1].drive = 970;
	const other = calFake();
	emptied(other.pt);
	await assert.rejects(writeCalibration(calDev(other.link), parseCalibration(JSON.stringify(unordered)), CAL_RADIO,
		true, quick), (e) => e instanceof CalError && e.key === "order");
	// a radio that leaves its levels to the user takes them in any order
	const free = calFake();
	const dev = calDev(free.link);
	await writeCalibration({ ...dev, levelInfo: async () => {
		const info = await dev.levelInfo();
		return { ...info, levels: info.levels.map((l) => ({ ...l, free: true })) };
	} }, parseCalibration(JSON.stringify(unordered)), CAL_RADIO, true, quick);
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
	assert.deepEqual(info, { levelSlots: true, levelStep: 16, levelMenu: true });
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
