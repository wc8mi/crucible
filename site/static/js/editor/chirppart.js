// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// CHIRP CSV in the Codeplug Editor: Open File takes a channel list CHIRP saved (CSV, or an image of a supported radio)
// and asks how it goes in: added to the codeplug in a new zone named after the file (selected first), or in place of
// the codeplug's channels and zones. Save exports FM, NFM and air band AM to CHIRP CSV. Both list what was left out,
// rows by number. One undoable change.

import { register } from "./extensions.js";
import { importChirp, exportChirp, ChirpError, IMPORT_MODES, DEFAULT_IMPORT, rowList } from "../codeplug/chirp.js";
import { importChirpImg } from "../codeplug/chirp_img.js";
import { datedName } from "./files.js";

register({
	saveItems(api) {
		return [[api.t("editor.chirp.save"), () => save(api)]];
	},

	async openText(f, name, api) {
		if (f.kind !== "chirp" && f.kind !== "chirp-img") return false;
		open(api, name, f);
		return true;
	},
});

function save(api) {
	const { text, notes } = exportChirp(api.model);
	api.download(`${datedName(api.fileName)}-chirp.csv`, new TextEncoder().encode(text));
	if (notes.length) report(api, api.t("editor.chirp.saved_title"), api.t("editor.chirp.saved_notes"), notes);
}

// How the file goes in: a codeplug with no channels takes it as it is; else the user picks append or replace
function open(api, name, f) {
	if (!api.model.channels.length && !api.model.zones.length) return load(api, name, f, DEFAULT_IMPORT);
	const { t, h } = api;
	let mode = DEFAULT_IMPORT;
	const choice = (k) => h("label", { class: "toggle" },
		h("input", { type: "radio", name: "chirp-mode", value: k, checked: k === DEFAULT_IMPORT, onchange: () => (mode = k) }),
		h("span", {}, h("b", {}, t(`editor.chirp.mode.${k}`)), h("span", { class: "why" }, t(`editor.chirp.mode.${k}_help`, { zone: zoneOf(name) }))));
	api.dialog(t("editor.chirp.mode_title", { name }), [h("p", {}, t("editor.chirp.mode_lead")), ...IMPORT_MODES.map(choice)],
		t("editor.chirp.import"), (close) => {
			close();
			load(api, name, f, mode);
		});
}

const zoneOf = (name) => name.replace(/\.[^.]*$/, "");

function load(api, name, f, mode) {
	const { t } = api;
	let result = null, error = null;
	const zone = zoneOf(name);
	api.change(t("editor.chirp.undo", { name }), () => {
		try {
			result = f.kind === "chirp-img" ? importChirpImg(api.model, f.bytes, zone, { mode }) : importChirp(api.model, f.text, zone, { mode });
		} catch (e) {
			if (!(e instanceof ChirpError)) throw e;
			error = e;
			return false;
		}
	});
	if (error) {
		api.say(t(`editor.chirp.err.${error.code}`, { name, ...error.params }), "bad");
		// nothing was imported: say why, row by row kind
		if (error.params.notes?.length) report(api, t("editor.chirp.report_title", { name }), t("editor.chirp.empty_notes"), error.params.notes);
		return;
	}
	const { channels, zones } = result.counts;
	api.say(t(`editor.chirp.imported_${result.mode}`, { name, channels, zones }), result.notes.length ? "warn" : "ok");
	if (!result.notes.length) return;
	report(api, t("editor.chirp.report_title", { name }), t("editor.chirp.import_notes"), result.notes, true);
}

function report(api, title, lead, notes, undo = false) {
	const { h, t } = api;
	const item = (x) => h("li", {}, t(`editor.chirp.note.${x.code}`, { n: x.n, mode: x.mode ?? "" }),
		x.rows ? [" ", t("editor.chirp.rows", { rows: rowList(x.rows) })] : null);
	const body = [h("p", {}, lead), h("ul", {}, ...notes.map(item))];
	if (undo) body.push(h("p", { class: "small muted" }, t("editor.chirp.undo_hint")));
	api.dialog(title, body, null, null, () => {}, { cancel: t("editor.close") });
}
