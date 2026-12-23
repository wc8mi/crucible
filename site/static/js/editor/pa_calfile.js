// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug page's calibration backup and restore (ADR 017, docs/crucible/adr/017-on-radio-power-calibration.md;
// a radio whose PATUNE INFO says level_menu): the radio calibrates itself, and the page saves its slots to a file
// (crucible-calibration/1, the same as `rfoundry_debug.py patune slots`, tools/crucible_calibration.py), loads one, or
// clears a slot. The slot operations want the radio on the slot's frequency, so the page tunes the VFO there (FM,
// simplex, no tone) and puts it back, its transmit frequency too. Nothing here transmits, and the page asks for no power
// number.

import { h, button, download as saveFile } from "../flasher/dom.js";
import { PATUNE_SLOT } from "../flasher/link.js";

export const CAL_FORMAT = "crucible-calibration/1";
const SLOT_COUNTS = [3, 4], LEVELS = 8;	// a file and a radio hold 3 slots, or 4 with the 10 MHz blocks
const BLOCK_HZ = 10000000;	// a radio with the calibration menu keeps one slot in each 10 MHz block
const HOPS = [145000000, 435000000];	// tuning by way of the other band drops a repeater offset the VFO may have
const blank = () => ({ hz: 0, drives: Array(LEVELS).fill(0) });
const same = (a, b) => a.hz === b.hz && a.drives.every((d, i) => d === b.drives[i]);
export const mhz5 = (hz) => (hz / 1e6).toFixed(5);

// A reason to show the person: a text key under editor.patune.cal_err_, with its values. An error of a run whose VFO
// couldn't be put back carries vfo = true (tuned)
export class CalError extends Error {
	constructor(key, params = {}) {
		super(key);
		this.key = key;
		this.params = params;
	}
}

// The VFO held on the frequencies the slots need. dev: {view(), vfo(on), vfoSet(hz), vfoTx(hz), mode(name), tone(which,
// kind, value), levelInfo()}. note(): "restore" when the VFO couldn't be put back; an error of work then carries vfo
async function tuned(dev, work, { sleep = (ms) => new Promise((r) => setTimeout(r, ms)), tries = 30 } = {}) {
	const wait = async (check, error) => {
		for (let i = 0; i < tries; i++) {
			const got = await check();
			if (got) return got;
			await sleep(100);
		}
		throw error;
	};
	const was = (await dev.view()).vfo === "1";
	if (!was) await dev.vfo(true);
	let before = null, note = null;
	const set = async (hz, mode, rxTone = "none:0", txTone = "none:0") => {
		await dev.vfoSet(hz < 300e6 ? HOPS[1] : HOPS[0]);
		await dev.vfoSet(hz);
		await dev.mode(mode);
		for (const [which, tone] of [[2, rxTone], [1, txTone]]) {	// RADIO_TONE_TX 1, RADIO_TONE_RX 2
			const [kind, value] = String(tone).split(":");
			await dev.tone(which, kind, Number(value || 0));
		}
	};
	const tune = async (hz) => {
		await set(hz, "fm");
		return wait(async () => {
			const info = await dev.levelInfo();
			return info.hz === hz && info.ready ? info : null;
		}, new CalError("tune", { mhz: mhz5(hz) }));
	};
	let failed = null;
	try {
		before = await wait(async () => { const v = await dev.view(); return v.vfo === "1" ? v : null; }, new CalError("vfo"));
		return { result: await work(tune), note: () => note };
	} catch (e) {
		failed = e;
		throw e;
	} finally {
		try {
			if (before) {
				const rx = Number(before.rx_hz), tx = Number(before.tx_hz);
				await set(rx, before["ch.mode"] || "fm", before["ch.rx_tone"], before["ch.tx_tone"]);
				// the hop by the other band left the transmit frequency on the receive one: put the split back
				if (tx !== rx) await dev.vfoTx(tx);
				await wait(async () => {
					const v = await dev.view();
					return v.vfo === "1" && Number(v.rx_hz) === rx && Number(v.tx_hz) === tx;
				}, new CalError("vfo"));
			}
			if (!was) await dev.vfo(false);
		} catch {
			note = "restore";
		}
		// the failure and the VFO's state are shown together
		if (failed && note && typeof failed === "object") failed.vfo = true;
	}
}

// Whether the radio takes drive for level i (LEVEL_INFO's bounds)
const fits = (levels, i, drive) => {
	const l = levels[i];
	return !!l && l.alias === i && !!l.base && drive >= l.min && drive <= l.max;
};

// The first level the radio refuses as lower than the one under it (core/radio/pa_presets.c), or -1
function disorder(levels, drives) {
	if (levels.some((l) => l.free)) return -1;	// the radio leaves its levels to the user
	let prev = 0, prevBase = 0;
	for (let i = 0; i < levels.length && i < LEVELS; i++) {
		const l = levels[i];
		if (l.alias !== i) continue;
		const at = drives[i] || l.base;
		if (i && l.base >= prevBase && at < prev) return i;
		prev = at;
		prevBase = l.base;
	}
	return -1;
}

// A slot's drives as the radio's menu takes them: a value outside the limits or out of order is the radio's own (0).
// Older firmware stored values that newer limits don't allow, and a load refuses them
function usable(levels, drives) {
	const out = drives.map((d, i) => d && fits(levels, i, d) ? d : 0);
	for (let i = 0; i < out.length && disorder(levels, out) >= 0; i++) out[i] = 0;
	return out;
}

// The file's object from the radio's slots. radio: {board, radio (its chip ID), firmware}; step: the board units'
export async function readCalibration(dev, radio, step, now = new Date(), wait) {
	const slots = await dev.slots();
	let out = slots.map(() => ({ hz: 0, levels: [] }));
	let note = null, dropped = false;
	if (slots.some((s) => s.hz)) {
		const done = await tuned(dev, async (tune) => {
			const filled = [];
			for (const slot of slots) {
				if (!slot.hz) {
					filled.push({ hz: 0, levels: [] });
					continue;
				}
				const info = await tune(slot.hz);
				const kept = usable(info.levels, slot.drives);
				dropped ||= kept.some((d, i) => d !== slot.drives[i]);
				filled.push(!kept.some(Boolean) ? { hz: 0, levels: [] } : { hz: slot.hz,
					levels: info.levels.slice(0, LEVELS).map((l, i) =>
						({ name: l.name, drive: kept[i], reference: l.base })) });
			}
			return filled;
		}, wait);
		out = done.result;
		note = done.note();
	}
	return { file: { format: CAL_FORMAT, board: radio.board, radio: radio.radio || null, firmware: radio.firmware,
		saved: now.toISOString().replace(/\.\d{3}Z$/, "Z"), unit_step: step, slots: out }, note, dropped };
}

// A file's text to {board, radio, slots: [{hz, drives, refs}]}, checked
export function parseCalibration(text) {
	const bad = new CalError("file");
	let f;
	try {
		f = JSON.parse(text);
	} catch {
		throw bad;
	}
	const int = (v, hi) => Number.isInteger(v) && v >= 0 && v <= hi;
	if (!f || f.format !== CAL_FORMAT || typeof f.board !== "string" || !Array.isArray(f.slots) || !SLOT_COUNTS.includes(f.slots.length)) throw bad;
	const slots = f.slots.map((s) => {
		if (!s || !int(s.hz, 0xFFFFFFFF) || !Array.isArray(s.levels) || s.levels.length > LEVELS ||
		    !s.levels.every((l) => l && int(l.drive, 0xFFFF) && int(l.reference, 0xFFFF))) throw bad;
		const drives = Array.from({ length: LEVELS }, (_, i) => s.levels[i]?.drive || 0);
		// a slot with every level at the factory's is an empty one, as the radio stores it
		const hz = drives.some(Boolean) ? s.hz : 0;
		return { hz, drives: hz ? drives : Array(LEVELS).fill(0), refs: s.levels.map((l) => l.reference) };
	});
	const used = slots.filter((s) => s.hz).map((s) => s.hz);
	if (new Set(used).size !== used.length) throw new CalError("twice");
	return { board: f.board, radio: f.radio || null, slots };
}

// The slots that keep slot i from taking the frequency hz, as the radio decides (core/settings/settings.c pa_store):
// another slot on hz, and with blocks (the calibration menu's radios) another slot in hz's 10 MHz block, unless slot i
// already holds hz. A clear is never kept back
function blockers(now, i, hz, blocks) {
	if (!hz) return [];
	return now.map((s, j) => j).filter((j) => j !== i && now[j].hz &&
		(now[j].hz === hz || (blocks && now[i].hz !== hz && Math.floor(now[j].hz / BLOCK_HZ) === Math.floor(hz / BLOCK_HZ))));
}

// The writes that turn current into target: [{slot, next, old}]. A slot is written after the slots that keep it from
// its new frequency have let theirs go (blockers); two slots that trade frequencies or blocks need one cleared first
export function planWrites(current, target, blocks = false) {
	const now = current.map((s) => ({ hz: s.hz, drives: s.drives }));
	const ops = [];
	const pending = target.map((_, i) => i).filter((i) => !same(now[i], target[i]));
	while (pending.length) {
		const at = pending.findIndex((i) => !blockers(now, i, target[i].hz, blocks).length);
		if (at < 0) {
			const held = pending.map((i) => blockers(now, i, target[i].hz, blocks)).find((b) => b.length)[0];
			ops.push({ slot: held, next: blank(), old: now[held] });
			now[held] = blank();
			if (!same(now[held], target[held]) && !pending.includes(held)) pending.push(held);
			continue;
		}
		const [slot] = pending.splice(at, 1);
		if (!same(now[slot], target[slot])) {
			ops.push({ slot, next: { hz: target[slot].hz, drives: target[slot].drives }, old: now[slot] });
			now[slot] = target[slot];
		}
	}
	return ops;
}

// One SLOT_STORE, again while the radio refuses (a busy frequency refuses until idle); levels the radio doesn't take
// (status 2) stay refused
async function store(dev, args, { sleep = (ms) => new Promise((r) => setTimeout(r, ms)), retries = 20 } = {}) {
	for (let attempt = 0; ; attempt++) {
		try {
			return await dev.storeSlot(...args);
		} catch (e) {
			if (attempt >= retries - 1 || e?.status === 2) throw e;
			await sleep(250);
		}
	}
}

// A restore's write n of count: with check (level_check) the radio keeps the slots from before it for Undo; with menu
// (level_menu) it shows the restore after the last write
const restoreFlags = ({ menu, check }, n, count) => (menu && n === count - 1 ? PATUNE_SLOT.LAST : 0) |
	(check ? PATUNE_SLOT.RESTORE | (n === 0 ? PATUNE_SLOT.FIRST : 0) : 0);

// Writes ops through the radio already tuned by tune; caps: {menu, check}, for a restore's flags (null: none)
async function write(dev, tune, ops, caps, wait) {
	for (let n = 0; n < ops.length; n++) {
		const { slot, next, old } = ops[n];
		const hz = next.hz || old.hz;	// the radio must be on the frequency the request names
		await tune(hz);
		try {
			await store(dev, [slot, hz, next.drives, old, caps ? restoreFlags(caps, n, ops.length) : 0], wait);
		} catch {
			throw new CalError("write", { n: slot + 1 });
		}
	}
}

// Writes a parsed file to the radio. radio: {board, radio, name}; caps: {menu: the radio shows that a computer wrote
// its slots and keeps them by 10 MHz block (level_menu), check: the radio checks a slot before the writes and keeps the
// slots from before for Undo (level_check)}; true is {menu: true}. Returns {changed, note, differ: [{mhz, level, now,
// then}]}
export async function writeCalibration(dev, parsed, radio, caps, wait) {
	caps = typeof caps === "object" && caps ? { menu: !!caps.menu, check: !!caps.check } : { menu: !!caps, check: false };
	const flag = caps.menu;
	if (parsed.board !== radio.board) throw new CalError("board", { file: parsed.board, radio: radio.name || radio.board });
	const current = await dev.slots();
	// A file with fewer slots than the radio leaves the others empty; one with more needs them empty
	if (parsed.slots.slice(current.length).some((s) => s.hz)) throw new CalError("file");
	parsed = { ...parsed, slots: Array.from({ length: current.length }, (_, i) => parsed.slots[i] || { hz: 0, drives: Array(LEVELS).fill(0), refs: [] }) };
	if (flag) {
		const blocks = parsed.slots.filter((s) => s.hz).map((s) => Math.floor(s.hz / BLOCK_HZ));
		if (new Set(blocks).size !== blocks.length) throw new CalError("block");
	}
	const ops = planWrites(current, parsed.slots, flag);
	const differ = [];
	if (!ops.length) return { changed: false, note: null, differ };
	const done = await tuned(dev, async (tune) => {
		// every frequency is checked before the first write: by the radio, the slot as a whole as the write would be
		// (level_check), else by LEVEL_INFO's bounds
		for (const [index, slot] of parsed.slots.entries()) {
			if (!slot.hz) continue;
			const info = await tune(slot.hz);
			slot.drives.forEach((drive, i) => {
				if (!drive) return;
				const l = info.levels[i];
				const adjustable = !!l && l.alias === i && !!l.base;
				if (!fits(info.levels, i, drive) && !(caps.check && adjustable)) {
					throw new CalError("level", { level: l?.name || String(i), mhz: mhz5(slot.hz) });
				}
				if (slot.refs[i] && slot.refs[i] !== l.base) differ.push({ mhz: mhz5(slot.hz), level: l.name, now: l.base, then: slot.refs[i] });
			});
			if (caps.check) {
				try {
					await store(dev, [index, slot.hz, slot.drives, current[index], PATUNE_SLOT.CHECK], wait);
				} catch {
					throw new CalError("check", { mhz: mhz5(slot.hz) });
				}
				continue;
			}
			const bad = disorder(info.levels, slot.drives);
			if (bad >= 0) throw new CalError("order", { level: info.levels[bad].name, mhz: mhz5(slot.hz) });
		}
		await write(dev, tune, ops, caps, wait);
	}, wait);
	const after = await dev.slots();
	if (!after.every((s, i) => same(s, parsed.slots[i]))) throw new CalError("mismatch");
	return { changed: true, note: done.note(), differ };
}

// Empties one slot: the radio uses its own calibration on that frequency again
export async function clearSlot(dev, slot, wait) {
	const current = await dev.slots();
	const old = current[slot];
	if (!old?.hz) return { note: null };
	const done = await tuned(dev, (tune) => write(dev, tune, [{ slot, next: blank(), old }], null, wait), wait);
	return { note: done.note() };
}

export function calibrationFileName(radio, now = new Date()) {
	const slug = String(radio.board || "radio").toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "") || "radio";
	return `crucible-calibration-${slug}-${now.toISOString().slice(0, 10)}.json`;
}

// The dialog's page for such a radio. heading, body, acts: the dialog's parts; radio: {board, radio, name, firmware};
// close() closes the dialog
export function showCalibrationFiles({ heading, body, acts, dev, radio, step, flag, check = false, t, say, close,
	download = saveFile, wait, busy: running = () => {} }) {
	const tr = (key, params) => t(`editor.patune.cal_${key}`, params);
	let busy = false;

	const notes = (note) => note ? ` ${tr("vfo_restore")}` : "";
	async function run(work) {
		if (busy) return;
		busy = true;
		running(true);
		body.inert = true;
		acts.inert = true;
		say(tr("working"));
		try {
			await work();
		} catch (e) {
			say((e instanceof CalError ? tr(`err_${e.key}`, e.params) : tr("err_link", { why: String(e?.message || e) })) +
				notes(e?.vfo ? "restore" : null), "bad");
		} finally {
			busy = false;
			running(false);
			body.inert = false;
			acts.inert = false;
		}
	}

	async function show(message = "", kind = "") {
		const slots = await dev.slots();
		heading.textContent = tr("title");
		const picker = h("input", { type: "file", accept: ".json,application/json", hidden: true, id: "cal-file" });
		picker.addEventListener("change", async () => {
			const file = picker.files?.[0];
			picker.value = "";
			if (file) run(async () => load(parseCalibration(await file.text())));
		});
		body.replaceChildren(
			h("p", {}, tr("on_radio")),
			h("p", { class: "small muted" }, tr("files")),
			h("ul", { class: "patune-slots" }, ...slots.map((s, i) => h("li", {},
				h("span", {}, s.hz ? tr("slot", { n: i + 1, mhz: mhz5(s.hz) }) : tr("slot_empty", { n: i + 1 })),
				s.hz ? button(tr("clear", { n: i + 1 }), () => confirmClear(i, s.hz), { quiet: true }) : null))),
			picker);
		acts.replaceChildren(
			button(tr("load"), () => picker.click()),
			button(tr("save"), () => run(save)),
			h("span", { class: "patune-gap" }), button(t("editor.close"), close, { primary: true }));
		say(message, kind);
	}

	async function save() {
		const now = new Date();
		const { file, note, dropped } = await readCalibration(dev, radio, step, now, wait);
		const name = calibrationFileName(radio, now);
		download(name, new TextEncoder().encode(`${JSON.stringify(file, null, 1)}\n`));
		await show(tr("saved", { name }) + (dropped ? ` ${tr("dropped")}` : "") + notes(note), "ok");
	}

	async function load(parsed, sure = false) {
		if (parsed.board === radio.board && parsed.radio && radio.radio && parsed.radio !== radio.radio && !sure) {
			body.replaceChildren(h("p", { class: "notice warn" }, tr("other_radio", { radio: radio.name })));
			acts.replaceChildren(button(t("editor.cancel"), () => run(() => show())),
				button(tr("load_anyway"), () => run(() => load(parsed, true)), { primary: true }));
			say("");
			return;
		}
		const { changed, note, differ } = await writeCalibration(dev, parsed, radio, { menu: flag, check }, wait);
		await show([changed ? tr("loaded") : tr("same"), ...differ.map((d) => tr("differs", d))].join(" ") + notes(note), "ok");
	}

	function confirmClear(i, hz) {
		body.replaceChildren(h("p", {}, tr("clear_confirm", { n: i + 1, mhz: mhz5(hz) })));
		acts.replaceChildren(button(t("editor.cancel"), () => run(() => show())),
			button(tr("clear_yes"), () => run(async () => {
				const { note } = await clearSlot(dev, i, wait);
				await show(tr("cleared", { n: i + 1 }) + notes(note), "ok");
			}), { primary: true }));
		say("");
	}

	heading.textContent = tr("title");
	body.replaceChildren();
	acts.replaceChildren(button(t("editor.close"), close));
	return run(() => show());
}
