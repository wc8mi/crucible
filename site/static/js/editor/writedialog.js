// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What the Write to Radio dialog holds: the radio about to be written, a box for each part of the codeplug
// (writeparts.js) with what it changes there, and how long the choice takes.

import { h, t, num as fmtNum } from "../flasher/dom.js";
import { PARTS } from "./writeparts.js";

const label = (part) => `editor.write.part.${part}`;

// The parts as the message after a write names them, as i18n keys: {sent, kept}. A part the radio already had the
// same is in neither
export function partNames({ parts, db, ticked }) {
	const open = PARTS.filter((p) => parts[p].differs);
	if (db.offered) open.push("iddb");
	const name = (part) => `editor.write.name.${part}`;
	return { sent: open.filter((p) => ticked[p]).map(name), kept: open.filter((p) => !ticked[p]).map(name) };
}

const identity = (g) => g.radioName && g.dmrId ? t("editor.write.id_both", { name: g.radioName, id: g.dmrId })
	: g.radioName || (g.dmrId ? t("editor.write.id_only", { id: g.dmrId }) : t("editor.write.id_none"));

const duration = (s) => s < 90 ? t("editor.write.seconds", { n: s }) : t("editor.write.minutes", { n: Math.ceil(s / 60) });

// A part's line for its box as it stands: {text, warn}
function detail(part, on, { db, header, general, parts, channels, keyLines }) {
	if (part === "iddb") {
		if (db.state === "same") return { text: t("editor.write.same") };
		if (db.state === "none") return { text: t("editor.write.iddb_none") };
		if (db.state === "unread") return { text: t("editor.write.iddb_unread") };
		if (db.state === "erase") return on ? { text: t("editor.write.iddb_erase"), warn: true } : { text: t("editor.write.iddb_keep") };
		const what = t("editor.write.iddb_count", { n: header.count });
		return { text: `${what} ${t(on ? "editor.write.iddb_sent" : "editor.write.iddb_keep")}` };
	}
	if (!parts[part].differs) return { text: t("editor.write.same") };
	if (part === "other") {
		if (!on) return { text: t("editor.write.keeps") };
		const n = (k) => t("editor.write.channels", { n: k });
		if (channels.radio && !channels.file) return { text: t("editor.write.other_erase", { channels: n(channels.radio) }), warn: true };
		const count = channels.radio && channels.radio !== channels.file ? ` ${t("editor.write.other_count", { radio: n(channels.radio), file: n(channels.file) })}` : "";
		return { text: t("editor.write.other_help") + count };
	}
	if (part === "keys" && on && keyLines) return { text: "" };	// the list says it
	if (part === "keys") return { text: t(on ? "editor.write.keys_sent" : "editor.write.keeps_keys") };
	const { radio, file } = general;
	const differ = radio.radioName !== file.radioName || radio.dmrId !== file.dmrId;
	if (on && radio.dmrId && !file.dmrId) return { text: t("editor.write.id_lost"), warn: true };
	if (!on && !radio.dmrId && file.dmrId) return { text: t("editor.write.no_id"), warn: true };
	if (!differ) return { text: t(on ? "editor.write.radio_sent" : "editor.write.keeps_settings") };
	return { text: on ? (radio.radioName || radio.dmrId ? t("editor.write.id_becomes", { from: identity(radio), to: identity(file) }) : t("editor.write.id_set", { to: identity(file) })) : t("editor.write.id_keeps", { id: identity(radio) }) };
}

// ticked: {other, radio, keys, iddb}, changed here as the boxes are; choose(): what they send (app.js planWrite)
export function writeForm({ radio, parts, db, header, general, channels, keyLines, ticked, choose, fast }) {
	const facts = { db, header, general, parts, channels, keyLines };
	const known = general.radio.radioName || general.radio.dmrId;
	const intro = h("p", { id: "ed-write-intro" }, t(known ? "editor.write.intro_id" : "editor.write.intro", { radio, id: identity(general.radio) }));
	// the list is announced as it appears: it stands in a live region of its own, named in the keys box's description
	const keyList = keyLines && h("div", { id: "ed-write-keys-l", "aria-live": "polite" }, keyLines);
	const sum = h("p", { class: "ed-write-sum", "aria-live": "polite" });
	let go = null;
	const rows = [...PARTS, "iddb"].map((part) => {
		const offered = part === "iddb" ? db.offered : parts[part].differs;
		if (!offered) ticked[part] = false;
		const id = `ed-write-${part}`;
		const line = h("p", { class: "small muted", id: `${id}-d`, "aria-live": "polite" });
		const box = h("input", { type: "checkbox", id, checked: !!ticked[part], disabled: !offered, "aria-describedby": part === "keys" && keyList ? `${line.id} ${keyList.id}` : line.id, onchange: () => {
			ticked[part] = box.checked;
			show();
		} });
		const body = h("div", {}, h("label", { for: id }, t(label(part))), line, part === "keys" && offered ? keyList : null);
		return { part, line, box, el: h("div", { class: offered ? "ed-write-row" : "ed-write-row ed-write-off" }, box, body) };
	});
	function show() {
		for (const { part, line } of rows) {
			const d = detail(part, ticked[part], facts);
			if (line.textContent !== d.text) line.textContent = d.text;
			line.classList.toggle("ed-write-warn", !!d.warn);
		}
		if (keyLines) keyLines.hidden = !ticked.keys;
		const x = choose();
		const bad = !x.nothing && !x.want;
		const text = [];
		if (x.nothing) text.push(t("editor.write.nothing"));
		else if (bad) text.push(t("editor.write.area_full"));
		else if (x.tooBig) text.push(t("editor.write.too_big"));
		else {
			text.push(t(x.iddb && fast ? "editor.write.time_most" : "editor.write.time", { time: duration(x.seconds) }));
			if (x.older) text.push(t("editor.write_iddb_older"));
			if (x.older?.dropped) text.push(t("editor.write_iddb_cut", { dropped: fmtNum(x.older.dropped) }));
		}
		if (sum.textContent !== text.join(" ")) sum.textContent = text.join(" ");
		sum.classList.toggle("ed-write-bad", bad);
		if (go) {
			go.disabled = x.nothing || bad;
			go.textContent = t(x.tooBig ? "editor.write.continue" : "editor.write");
		}
	}
	const body = [intro,
		h("fieldset", { class: "ed-write" }, h("legend", {}, t("editor.write.choose")), ...rows.map((r) => r.el)), sum];
	// d: the dialog holding body, whose last button writes
	return { body, rows, show, bind(d) {
		d.setAttribute("aria-describedby", intro.id);
		go = d.querySelector(".confirm-actions .btn-primary");
		show();
	} };
}
