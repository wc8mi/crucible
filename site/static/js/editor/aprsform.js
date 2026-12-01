// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The full form of an APRS configuration (views.js formDialog): every field the model holds, the fixed position as
// degrees and as a Maidenhead locator kept in step, and a symbol picker that names the common symbols. The rules are
// codeplug/aprs.js's, which validate() reports on the Problems tab too.

import { h } from "../flasher/dom.js";
import { parseFreq, mhz, nameBytes } from "../codeplug/fields.js";
import { LIMITS } from "../codeplug/records.js";
import { fromLocator, toLocator } from "../codeplug/qdmr.js";
import { PATH_RE, RADIO_PATHS, SYMBOLS, symbolOf, validCode, validTable, amateur } from "../codeplug/aprs.js";

const text = (max, required) => (t) => (r, k, v) => {
	const s = String(v).trim();
	if (required && !s) return t("editor.err.no_name");
	if (nameBytes(s) > max) return t("editor.err.too_long", { max });
	r[k] = s;
};

const path = (t) => (r, k, v) => {
	const s = String(v).trim().toUpperCase();
	if (s && !PATH_RE.test(s)) return t("editor.err.bad_path");
	r[k] = s;
};

// Empty or 0: the radio's own APRS frequency
const freq = (t) => (r, k, v) => {
	const s = String(v).trim();
	if (!s || s === "0") return void (r[k] = 0);
	const hz = parseFreq(s);
	if (hz == null) return t("editor.err.bad_freq");
	r[k] = hz;
};

// A latitude or longitude in decimal degrees; null when not one
const degrees = (v, max) => {
	const s = String(v).trim();
	if (!/^[-+]?\d+(\.\d+)?$/.test(s)) return null;
	const n = Number(s);
	return Math.abs(n) <= max ? Math.round(n * 10000) / 10000 : null;
};

const labeled = (id, label, input, hint) => h("div", { class: "form-row" }, h("label", { for: id }, label), input,
	hint ? h("span", { class: "small muted", id: `${id}-hint` }, hint) : null);

// The fixed position: latitude and longitude, and the locator of the square they fall in. Typing either side
// rewrites the other; a locator gives the center of its square
function positionField(t) {
	const input = (id, describedBy) => h("input", { type: "text", id, spellcheck: "false", inputmode: "decimal", autocomplete: "off", "aria-describedby": describedBy });
	const lat = input("f-lat", "f-lat-hint"), lon = input("f-lon", "f-lon-hint");
	const loc = h("input", { type: "text", id: "f-locator", spellcheck: "false", autocomplete: "off", maxlength: 8, "aria-describedby": "f-locator-hint" });
	let started = false;
	const toLoc = () => {
		const a = degrees(lat.value, 90), o = degrees(lon.value, 180);
		if (a != null && o != null) loc.value = toLocator(a, o);
	};
	lat.addEventListener("input", toLoc);
	lon.addEventListener("input", toLoc);
	loc.addEventListener("input", () => {
		const p = fromLocator(loc.value);
		if (!p) return;
		lat.value = p.lat.toFixed(4);
		lon.value = p.lon.toFixed(4);
	});
	return {
		type: "custom", key: "position",
		render: () => h("div", { class: "aprs-position" },
			labeled("f-lat", t("editor.col.lat"), lat, t("editor.aprs.lat_help")),
			labeled("f-lon", t("editor.col.lon"), lon, t("editor.aprs.lon_help")),
			labeled("f-locator", t("editor.aprs.locator"), loc, t("editor.aprs.locator_help"))),
		// the first sync fills the inputs from the form's copy of the record; the position is kept, greyed, while
		// the fixed position is off
		sync: (w) => {
			if (!started) {
				started = true;
				lat.value = (w.lat ?? 0).toFixed(4);
				lon.value = (w.lon ?? 0).toFixed(4);
				toLoc();
			}
			for (const el of [lat, lon, loc]) el.disabled = !w.useFixed;
		},
		parse: (w) => {
			const bad = [];
			const a = degrees(lat.value, 90), o = degrees(lon.value, 180);
			if (a == null) bad.push(`${t("editor.col.lat")}: ${t("editor.aprs.err_lat")}`);
			if (o == null) bad.push(`${t("editor.col.lon")}: ${t("editor.aprs.err_lon")}`);
			const typed = loc.value.trim();
			if (typed && !fromLocator(typed)) bad.push(`${t("editor.aprs.locator")}: ${t("editor.aprs.err_locator")}`);
			if (!bad.length) Object.assign(w, { lat: a, lon: o });
			return bad;
		},
	};
}

// The symbol: a list of the named ones, and the table and code characters for any other. The two stay in step: a
// pick fills the characters, typed characters pick their name or Other
function symbolField(t) {
	const name = ([, , key]) => t(`editor.aprs.sym.${key}`);
	const option = (s, i) => h("option", { value: String(i) }, `${name(s)} (${s[0]}${s[1]})`);
	const group = (tab, label) => h("optgroup", { label }, ...SYMBOLS.map((s, i) => (s[0] === tab ? option(s, i) : null)).filter(Boolean));
	const pick = h("select", { id: "f-symbol" },
		group("/", t("editor.aprs.sym_primary")), group("\\", t("editor.aprs.sym_alternate")),
		h("option", { value: "other" }, t("editor.aprs.sym_other")));
	const char = (id) => h("input", { type: "text", id, maxlength: 1, spellcheck: "false", autocomplete: "off", class: "aprs-char", "aria-describedby": "f-symbol-shown" });
	const table = char("f-symTable"), code = char("f-symCode");
	const shown = h("span", { class: "small muted", id: "f-symbol-shown", "aria-live": "polite" });
	let started = false;
	// the name and the two characters as they are now
	const show = () => {
		const s = symbolOf(table.value, code.value);
		pick.value = s ? String(SYMBOLS.indexOf(s)) : "other";
		const overlay = /^[0-9A-Z]$/.test(table.value) ? table.value : "";
		shown.textContent = !validTable(table.value) ? t("editor.aprs.err_table")
			: !validCode(code.value) ? t("editor.aprs.err_code")
			: s ? (overlay ? t("editor.aprs.sym_overlay", { name: name(s), overlay }) : "")
			: t("editor.aprs.sym_unnamed");
		shown.hidden = !shown.textContent;
	};
	pick.addEventListener("change", () => {
		const s = SYMBOLS[Number(pick.value)];
		if (!s) return;
		// a pick on the alternate table keeps an overlay already typed
		table.value = s[0] === "\\" && /^[0-9A-Z]$/.test(table.value) ? table.value : s[0];
		code.value = s[1];
		show();
	});
	table.addEventListener("input", () => {
		table.value = table.value.toUpperCase();
		show();
	});
	code.addEventListener("input", show);
	return {
		type: "custom", key: "symbol",
		render: () => h("div", { class: "aprs-symbol" },
			labeled("f-symbol", t("editor.aprs.symbol"), pick),
			h("div", { class: "aprs-chars" },
				labeled("f-symTable", t("editor.aprs.sym_table"), table),
				labeled("f-symCode", t("editor.aprs.sym_code"), code)),
			shown),
		sync: (w) => {
			if (started) return;
			started = true;
			table.value = w.symTable ?? "/";
			code.value = w.symCode ?? ">";
			show();
		},
		parse: (w) => {
			const bad = [];
			if (!validTable(table.value)) bad.push(`${t("editor.aprs.sym_table")}: ${t("editor.aprs.err_table")}`);
			if (!validCode(code.value)) bad.push(`${t("editor.aprs.sym_code")}: ${t("editor.aprs.err_code")}`);
			if (!bad.length) Object.assign(w, { symTable: table.value, symCode: code.value });
			return bad;
		},
	};
}

export function aprsForm(t) {
	const sel = (key, label, options) => ({ key, label: t(label), type: "select", options });
	const chk = (key, label, help) => ({ key, label: t(label), type: "bool", help: help && t(help) });
	const txt = (key, label, parse, format, help) => ({ key, label: t(label), type: "text", parse: parse(t), format, help: help && t(help) });
	const typed = (value) => [value("path1"), value("path2")].map((v) => String(v ?? "").trim().toUpperCase());
	// the path list's choice: one of the radio's paths, or "other" for the two entries typed. Kept here, not in the
	// record, so Save copies nothing extra into it; the entries are taken from the inputs only on Other
	let choice = null;
	const other = () => choice === "other";
	const entry = (key, label) => ({ ...txt(key, label, (t) => (r, k, v) => (other() ? path(t)(r, k, v) : undefined), (v) => v), show: other });
	return [
		// the radio reads record 1 only (aprs.md 11): the others are for other CPS programs, which a callout says
		{ type: "note", key: "uses", text: (value, w) => (w?.number > 1 ? "" : t("editor.aprs.uses")) },
		{ type: "note", key: "notUsed", notice: "warn", text: (value, w) => (w?.number > 1 ? t("editor.aprs.not_used", { n: w.number }) : "") },
		{ group: t("editor.aprs.group_station") },
		txt("name", "editor.col.name", text(LIMITS.aprsName, true), (v) => v),
		sel("ssid", "editor.col.ssid", () => [...Array(16).keys()].map((n) => [n, String(n)])),
		txt("comment", "editor.col.comment", text(LIMITS.aprsComment, false), (v) => v, "editor.aprs.comment_help"),
		txt("txHz", "editor.aprs.freq", freq, (v) => (v ? mhz(v) : ""), "editor.aprs.freq_help"),
		{ type: "note", key: "freqNote", notice: "warn", text: (value) => {
			const hz = parseFreq(value("txHz"));
			return hz && !amateur(hz) ? t("editor.problem.aprs_not_amateur") : "";
		} },
		chk("baud300", "editor.aprs.baud300", "editor.aprs.baud300_help"),
		{ group: t("editor.aprs.group_path") },
		{ key: "path", label: t("editor.aprs.path"), type: "select",
			options: () => [...RADIO_PATHS.map((p) => [p, p || t("editor.none")]), ["other", t("editor.aprs.path_other")]],
			get: (w) => {
				const p = [w.path1, w.path2].filter(Boolean).join(",");
				return (choice ??= RADIO_PATHS.includes(p) && !(!w.path1 && w.path2) ? p : "other");
			},
			set: (w, v) => {
				choice = v;
				if (v === "other") return;
				[w.path1 = "", w.path2 = ""] = v ? v.split(",") : [];
			} },
		entry("path1", "editor.col.path1"),
		entry("path2", "editor.col.path2"),
		{ type: "note", key: "pathNote", notice: "warn", text: (value) => {
			if (!other()) return "";
			const [a, b] = typed(value);
			if (!a && b) return t("editor.problem.aprs_path_gap");
			return RADIO_PATHS.includes([a, b].filter(Boolean).join(",")) ? "" : t("editor.problem.aprs_path_other");
		} },
		{ group: t("editor.form.location") },
		chk("useFixed", "editor.aprs.use_fixed", "editor.aprs.use_fixed_help"),
		positionField(t),
		sel("ambiguity", "editor.aprs.ambiguity", () => [0, 1, 2, 3, 4].map((n) => [n, t(`editor.aprs.amb${n}`)])),
		{ group: t("editor.aprs.symbol") },
		symbolField(t),
		{ group: t("editor.aprs.group_beacon") },
		chk("qsy", "editor.aprs.qsy", "editor.aprs.qsy_help"),
		chk("silent", "editor.aprs.silent"),
	];
}
