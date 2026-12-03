// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Power tuning dialog: a radio's own transmit power values in place of its factory calibration (PATUNE,
// docs/spec/debuglink.md 3.31). Offered only for a radio that reports PA_TUNE. The radio's factory values are only read:
// the dialog shows them beside the person's own, stores a whole band of own values, or removes them all (back to
// factory). It goes in four steps in one dialog: the warnings, which a person accepts first; the table of one band at a
// time; a review of every change before anything is stored; and its own confirmation for back to factory. The radio
// checks every value again (range, rows rising at each point) and stores nothing it refuses.
//
// A file keeps a radio's own values as a backup (toFile, fromFile): a versioned JSON with the factory values beside
// them, for reference only. Loading one only fills the boxes; Store in radio is still the only write, and a file's
// factory values are never sent. A file from another kind of radio is refused; one whose factory values differ from
// this radio's (another radio of the same kind) needs a second yes, since its tuning can be wrong for this radio.

import { h, button, download as saveFile } from "../flasher/dom.js";
import { openModal } from "./modal.js";

// The problem with one value, or null: "range" (outside the band's min..max) or "order" (not higher than the row
// below it at that point, with the factory value where there is no own one). own and factory are rows of point
// values; own holds null where the factory value applies
export function checkBand(band, factory, own) {
	const bad = new Map();
	own.forEach((row, r) => row.forEach((v, i) => {
		if (v != null && (!Number.isInteger(v) || v < band.min || v > band.max)) bad.set(`${r},${i}`, "range");
	}));
	for (let i = 0; i < band.hz.length; i++) {
		for (let r = 1; r < factory.length; r++) {
			const lo = own[r - 1][i] ?? factory[r - 1][i], hi = own[r][i] ?? factory[r][i];
			if (lo != null && hi != null && hi <= lo && !bad.has(`${r},${i}`)) bad.set(`${r},${i}`, "order");
		}
	}
	return bad;
}

// A row's own values at pct percent of the factory ones, rounded and kept in the band's range; null where the result
// is the factory value
export function scaleRow(band, factoryRow, pct) {
	return factoryRow.map((f) => {
		if (f == null) return null;
		const v = Math.min(band.max, Math.max(band.min, Math.round((f * pct) / 100)));
		return v === f ? null : v;
	});
}

// Every place the own values differ from those the radio has: [{band, row, point, from, to}] (from and to are null for
// the factory value)
export function changes(before, after) {
	const out = [];
	after.forEach((b, bi) => b.forEach((row, r) => row.forEach((v, i) => {
		const was = before[bi][r][i];
		if (v !== was) out.push({ band: bi, row: r, point: i, from: was, to: v });
	})));
	return out;
}

const mhz = (hz) => (hz / 1e6).toFixed(hz % 1e5 ? 2 : 1);

export const FILE_FORMAT = "crucible-power-tuning";
export const FILE_VERSION = 1;

// The file a radio's values are saved in. radio: {board, name, firmware}; data as the radio has it now (not the
// dialog's unsaved edits), so the file is a backup of the radio
export function toFile({ info, data, radio, now = new Date() }) {
	return {
		format: FILE_FORMAT,
		version: FILE_VERSION,
		saved: now.toISOString().replace(/\.\d{3}Z$/, "Z"),
		board: radio.board,
		radio: radio.name,
		firmware: radio.firmware,
		unit: info.unit,
		rows: [...info.rows],
		bands: info.bands.map((b, bi) => ({ name: b.name, hz: [...b.hz], min: b.min, max: b.max,
			factory: data[bi].factory.map((r) => [...r]), own: data[bi].own.map((r) => [...r]) })),
	};
}

export function fileName(radio, now = new Date()) {
	const slug = String(radio.board || "radio").toLowerCase().replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "") || "radio";
	return `crucible-power-${slug}-${now.toISOString().slice(0, 10)}.json`;
}

const same = (a, b) => Array.isArray(a) && Array.isArray(b) && a.length === b.length && a.every((x, i) => x === b[i]);
const valueOk = (v) => v === null || Number.isInteger(v);
const tableOk = (tab, rows, points) => Array.isArray(tab) && tab.length === rows &&
	tab.every((r) => Array.isArray(r) && r.length === points && r.every(valueOk));

// A file's text read against the radio: {error, params} when it can't be used (the error is a text key under
// editor.patune.), else {own, differ}: own per band in the radio's band order (null where this radio's factory value
// applies, so a value equal to it is no change), differ [{band, n}] for each band whose factory values in the file are
// not this radio's
export function fromFile(text, { info, data, board }) {
	let f;
	try {
		f = JSON.parse(text);
	} catch {
		return { error: "file_bad" };
	}
	if (!f || typeof f !== "object" || f.format !== FILE_FORMAT) return { error: "file_bad" };
	if (f.version !== FILE_VERSION) return { error: "file_version", params: { v: String(f.version) } };
	if (f.board !== board) return { error: "file_board", params: { file: String(f.radio || f.board), board: String(board) } };
	// rows match by position, not by name: the firmware may rename a row ("25 W" became "H (25 W)") and a file from
	// either firmware must still load. The row names in the file are for a person.
	if (f.unit !== info.unit || !Array.isArray(f.rows) || f.rows.length !== info.rows.length ||
	    !Array.isArray(f.bands) || f.bands.length !== info.bands.length) {
		return { error: "file_shape" };
	}
	const own = [], differ = [];
	for (let bi = 0; bi < info.bands.length; bi++) {
		const b = info.bands[bi], fb = f.bands.find((x) => x && x.name === b.name);
		if (!fb || !same(fb.hz, b.hz) || !tableOk(fb.own, info.rows.length, b.hz.length) ||
		    !tableOk(fb.factory, info.rows.length, b.hz.length)) return { error: "file_shape" };
		const factory = data[bi].factory;
		let n = 0;
		fb.factory.forEach((r, ri) => r.forEach((v, i) => { if (v !== factory[ri][i]) n++; }));
		if (n) differ.push({ band: bi, n });
		own.push(fb.own.map((r, ri) => r.map((v, i) => (v === factory[ri][i] ? null : v))));
	}
	return { own, differ };
}

// info: PATUNE INFO (link.js patuneInfo). data: one {factory, own, levels} per band (link.js patuneGet).
// store(band, own) stores a band's own values; clear() removes them all; reload() reads every band again. Each returns
// a promise and throws on a refusal: error(e) turns it into the text shown. radio: {board, name, firmware} for a saved
// file; download(name, bytes) saves one
export function patuneDialog({ info, data, t, store, clear, reload, error = (e) => String(e?.message || e),
	radio = { board: "", name: "", firmware: "" }, download = saveFile }) {
	const dlg = h("dialog", { class: "confirm editor-dialog patune-dialog" });
	const heading = h("h2", {}, t("editor.patune.title"));
	const body = h("div", { class: "patune-body" });
	const acts = h("div", { class: "confirm-actions patune-actions" });
	const live = h("p", { class: "patune-live", role: "status" });
	dlg.append(heading, body, live, acts);
	dlg.addEventListener("close", () => dlg.remove());

	let current = data;
	// the own values as edited: per band, rows of point values (null: factory)
	let edit = current.map((d) => d.own.map((r) => [...r]));
	let band = Math.max(0, info.bands.findIndex((_, bi) => current[bi].own.some((r) => r.some((v) => v != null))));
	let busy = false;

	const say = (text, kind = "") => {
		live.textContent = text || "";
		live.className = `patune-live${kind ? ` notice ${kind}` : ""}`;
	};

	// ---- 1. The warnings: nothing else until a person ticks that they understand them
	function warnings() {
		say("");
		heading.textContent = t("editor.patune.title");
		const ok = h("input", { type: "checkbox", id: "patune-ok" });
		const go = button(t("editor.patune.continue"), () => table(), { primary: true, disabled: true });
		ok.addEventListener("change", () => { go.disabled = !ok.checked; });
		body.replaceChildren(
			h("p", {}, t("editor.patune.intro")),
			h("div", { class: "notice warn patune-warn" },
				h("p", { class: "patune-warn-head" }, t("editor.patune.warn_head")),
				h("ul", {},
					h("li", {}, t("editor.patune.warn_damage")),
					h("li", {}, t("editor.patune.warn_license")),
					h("li", {}, t("editor.patune.warn_warranty")),
					h("li", {}, t("editor.patune.warn_meter")))),
			h("p", { class: "small muted" }, t("editor.patune.factory_kept")),
			h("p", { class: "patune-ack" }, ok, h("label", { for: "patune-ok" }, t("editor.patune.understand"))));
		acts.replaceChildren(button(t("editor.cancel"), () => dlg.close()), go);
		return ok;
	}

	// ---- 2. One band's table: factory and own value at each point, rows lowest drive first
	function bandState(bi) {
		if (info.bands[bi].ignored) return "ignored";
		return current[bi].own.some((r) => r.some((v) => v != null)) ? "own" : "factory";
	}

	// Built once for a band; typing updates the cells, the errors and Review in place, so focus and Tab stay where they
	// are. A box holds only the person's own value (empty: factory), the factory value is under it
	function table() {
		heading.textContent = t("editor.patune.title");
		const b = info.bands[band], d = current[band], own = edit[band];
		const tabs = h("div", { class: "ed-tabs patune-bands", role: "tablist", "aria-label": t("editor.patune.band") },
			...info.bands.map((x, bi) => h("button", { type: "button", role: "tab", "aria-selected": String(bi === band),
				onclick: () => { band = bi; table(); } },
				x.name, " ", h("span", { class: `patune-state patune-${bandState(bi)}` }, t(`editor.patune.state_${bandState(bi)}`)))));
		const cells = [];
		const cell = (r, i) => {
			const f = d.factory[r][i];
			const v = own[r][i];
			const id = `patune-${band}-${r}-${i}`;
			const label = t("editor.patune.cell", { row: info.rows[r], mhz: mhz(b.hz[i]) });
			const input = h("input", { type: "text", inputmode: "numeric", id, class: "patune-in", maxlength: "3", spellcheck: "false",
				value: v == null ? "" : String(v), "aria-label": label, "aria-describedby": `${id}-f`, disabled: f == null });
			input.addEventListener("input", () => {
				const s = input.value.trim();
				own[r][i] = s === "" ? null : /^\d+$/.test(s) ? Number(s) : NaN;
				if (own[r][i] === f) own[r][i] = null;	// the factory value typed in is the factory value
				update();
			});
			const td = h("td", { class: "patune-cell" }, input,
				h("span", { class: "patune-f", id: `${id}-f` }, f == null ? t("editor.patune.no_factory") : t("editor.patune.factory_n", { n: f })));
			cells.push({ r, i, td, input });
			return td;
		};
		const grid = h("table", { class: "patune-table" },
			h("thead", {}, h("tr", {}, h("th", { scope: "col" }, t("editor.patune.row")),
				...b.hz.map((hz) => h("th", { scope: "col" }, t("editor.patune.mhz", { mhz: mhz(hz) }))))),
			h("tbody", {}, ...info.rows.map((name, r) => h("tr", {}, h("th", { scope: "row" }, name),
				...b.hz.map((_, i) => cell(r, i))))));
		const errBox = h("p", { class: "notice bad", "aria-live": "polite", hidden: true });
		const picker = h("input", { type: "file", accept: ".json,application/json", hidden: true, id: "patune-file" });
		picker.addEventListener("change", async () => {
			const file = picker.files?.[0];
			picker.value = "";
			if (file) loadText(await file.text());
		});	// polite: it changes as the person types
		// the scale helper: one row at a percentage of its factory values
		const rowPick = h("select", { id: "patune-scale-row" }, ...info.rows.map((n, r) => h("option", { value: String(r) }, n)));
		const pct = h("input", { type: "text", inputmode: "numeric", id: "patune-scale-pct", class: "patune-pct", value: "100", maxlength: "3" });
		const scale = button(t("editor.apply"), () => {
			const p = Number(pct.value);
			if (!Number.isInteger(p) || p < 1 || p > 200) return say(t("editor.patune.bad_pct"), "bad");
			say("");
			const r = Number(rowPick.value);
			own[r] = scaleRow(b, d.factory[r], p);
			for (const c of cells) if (c.r === r) c.input.value = own[r][c.i] == null ? "" : String(own[r][c.i]);
			update();
		});
		const fixed = new Set(info.fixed || []);
		const levels = h("details", { class: "patune-levels" }, h("summary", {}, t("editor.patune.levels")),
			h("p", { class: "small muted" }, t("editor.patune.levels_help")),
			h("div", { class: "patune-scroll" }, h("table", { class: "patune-table patune-ro" },
				h("thead", {}, h("tr", {}, h("th", { scope: "col" }, t("editor.patune.level")),
					...b.hz.map((hz) => h("th", { scope: "col" }, mhz(hz))))),
				h("tbody", {}, ...d.levels.map((row, l) => h("tr", fixed.has(l) ? { class: "patune-fixed" } : {},
					h("th", { scope: "row" }, String(l + 1),
						fixed.has(l) ? h("span", { class: "patune-fixed-tag" }, t("editor.patune.fixed")) : null),
					...row.map((v) => h("td", {}, v == null ? "–" : String(v)))))))));
		body.replaceChildren(...[
			tabs,
			info.bands[band].ignored ? h("p", { class: "notice warn" }, t("editor.patune.ignored_help")) : null,
			h("p", { class: "small" }, t("editor.patune.how", { min: b.min, max: b.max, unit: info.unit })),
			fixed.size ? h("p", { class: "small muted patune-fixed-note" }, t("editor.patune.fixed_note",
				{ levels: [...fixed].sort((x, y) => x - y).map((l) => String(l + 1)).join(", ") })) : null,
			h("p", { class: "small muted" }, t("editor.patune.caption", { band: b.name })),
			h("div", { class: "patune-scroll" }, grid),
			errBox,
			h("div", { class: "patune-tools" },
				h("label", { for: rowPick.id }, t("editor.patune.scale")), rowPick,
				h("label", { for: pct.id }, t("editor.patune.scale_to")), pct, h("span", {}, "%"), scale,
				button(t("editor.patune.band_factory"), () => {
					edit[band] = d.factory.map((r) => r.map(() => null));
					table();
				}, { quiet: true })),
			h("div", { class: "patune-tools patune-file" },
				h("span", { class: "patune-tools-head" }, t("editor.patune.file")),
				button(t("editor.patune.save"), () => saveToFile(), { quiet: true }),
				button(t("editor.patune.load"), () => picker.click(), { quiet: true }), picker),
			levels,
		].filter(Boolean));
		const review = button(t("editor.patune.review", { n: 0 }), () => confirmStore(changes(current.map((x) => x.own), edit)), { primary: true });
		const anyOwn = current.some((x) => x.own.some((r) => r.some((v) => v != null)));
		acts.replaceChildren(
			button(t("editor.patune.all_factory"), () => confirmClear(), { quiet: true, disabled: !anyOwn }),
			h("span", { class: "patune-gap" }),
			button(t("editor.close"), () => dlg.close()), review);

		function update() {
			const bad = checkBand(b, d.factory, own);
			for (const c of cells) {
				const why = bad.get(`${c.r},${c.i}`);
				c.td.className = `patune-cell${own[c.r][c.i] != null ? " patune-mine" : ""}${why ? " patune-bad" : ""}`;
				if (why) c.input.setAttribute("aria-invalid", "true");
				else c.input.removeAttribute?.("aria-invalid");
			}
			const errs = [...new Set(bad.values())].map((w) => t(`editor.patune.bad_${w}`, { min: b.min, max: b.max }));
			// a problem on another band blocks Review too: say where
			const others = info.bands.filter((x, bi) => bi !== band && checkBand(x, current[bi].factory, edit[bi]).size > 0);
			if (others.length) errs.push(t("editor.patune.bad_other", { bands: others.map((x) => x.name).join(", ") }));
			errBox.textContent = errs.join(" ");
			errBox.hidden = !errs.length;
			const n = changes(current.map((x) => x.own), edit).length;
			review.textContent = t("editor.patune.review", { n });
			review.disabled = !n || edit.some((o, bi) => checkBand(info.bands[bi], current[bi].factory, o).size > 0);
		}
		update();
		return cells.map((c) => c.input);
	}

	// ---- File: save what the radio has now; a loaded file only fills the boxes
	function saveToFile() {
		const now = new Date();
		const name = fileName(radio, now);
		const text = JSON.stringify(toFile({ info, data: current, radio, now }), null, 2) + "\n";
		download(name, new TextEncoder().encode(text), "application/json");
		const pending = changes(current.map((x) => x.own), edit).length;
		say(t(pending ? "editor.patune.saved_pending" : "editor.patune.saved", { name }), "ok");
	}

	function loadText(text) {
		const got = fromFile(text, { info, data: current, board: radio.board });
		if (got.error) return say(t(`editor.patune.${got.error}`, got.params || {}), "bad");
		if (got.differ.length) return confirmFactoryDiffer(got);
		fill(got.own);
	}

	function fill(own) {
		edit = own.map((b) => b.map((r) => [...r]));
		// show the band that needs a look: the first with a problem, else the first the file changed
		const bad = edit.findIndex((o, bi) => checkBand(info.bands[bi], current[bi].factory, o).size > 0);
		const changed = changes(current.map((x) => x.own), edit)[0]?.band ?? -1;
		if (bad >= 0) band = bad;
		else if (changed >= 0) band = changed;
		table();
		const n = changes(current.map((x) => x.own), edit).length;
		say(t(n ? "editor.patune.loaded" : "editor.patune.loaded_same", { n }), "ok");
	}

	// The file's factory values are not this radio's: say how many differ and ask again, Cancel first
	function confirmFactoryDiffer(got) {
		say("");
		heading.textContent = t("editor.patune.differ_title");
		body.replaceChildren(
			h("div", { class: "notice bad patune-warn" },
				h("p", { class: "patune-warn-head" }, t("editor.patune.differ_head")),
				h("ul", {}, ...got.differ.map((d) => h("li", {}, t("editor.patune.differ_band", { band: info.bands[d.band].name, n: d.n }))))),
			h("p", {}, t("editor.patune.differ_text")));
		const cancel = button(t("editor.cancel"), () => table());
		acts.replaceChildren(cancel, button(t("editor.patune.differ_load"), () => fill(got.own), { danger: true }));
		cancel.focus?.();
	}

	// ---- 3. Every change listed before anything is stored
	function confirmStore(ch) {
		say("");
		heading.textContent = t("editor.patune.review_title");
		const val = (v, f) => (v == null ? t("editor.patune.factory_v", { n: f }) : String(v));
		const items = ch.map((c) => {
			const b = info.bands[c.band], f = current[c.band].factory[c.row][c.point];
			return h("li", {}, t("editor.patune.change", { band: b.name, mhz: mhz(b.hz[c.point]), row: info.rows[c.row],
				from: val(c.from, f), to: val(c.to, f) }));
		});
		body.replaceChildren(
			h("p", {}, t("editor.patune.review_intro", { n: ch.length })),
			h("ul", { class: "patune-changes" }, ...items),
			h("p", { class: "notice warn" }, t("editor.patune.review_warn")));
		const go = button(t("editor.patune.store"), () => run(async () => {
			for (const bi of [...new Set(ch.map((c) => c.band))]) await store(bi, edit[bi]);
		}, "editor.patune.stored"), { primary: true });
		acts.replaceChildren(button(t("editor.patune.back"), () => table()), go);
		go.focus?.();
	}

	// ---- 4. Back to factory, with its own confirmation
	function confirmClear() {
		say("");
		heading.textContent = t("editor.patune.clear_title");
		body.replaceChildren(h("p", {}, t("editor.patune.clear_text")));
		const go = button(t("editor.patune.all_factory"), () => run(() => clear(), "editor.patune.cleared"), { primary: true });
		acts.replaceChildren(button(t("editor.patune.back"), () => table()), go);
		go.focus?.();
	}

	// Store or clear, then read every band again: the table shows what the radio has now
	async function run(fn, done) {
		if (busy) return;
		busy = true;
		for (const b of acts.children || []) if (b.tagName === "BUTTON") b.disabled = true;
		say(t("editor.patune.working"));
		try {
			await fn();
			current = await reload();
			edit = current.map((d) => d.own.map((r) => [...r]));
			table();
			say(t(done), "ok");
		} catch (e) {
			// the radio stored nothing it refused: what it has is read again, the person's edits stay
			try {
				current = await reload();
			} catch { /* the error below says what went wrong */ }
			table();
			say(error(e), "bad");
		} finally {
			busy = false;
		}
	}

	const first = warnings();
	return openModal(dlg, heading, first);
}
