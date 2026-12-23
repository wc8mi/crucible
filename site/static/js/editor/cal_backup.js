// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Calibration backup dialog: the page's only part of power calibration. The radio calibrates itself, through its own
// menu (ADR 017, docs/crucible/adr/017-on-radio-power-calibration.md); this dialog saves the radio's calibration slots
// to a crucible-calibration/1 file and loads one back (pa_calfile.js). It asks for no power number and transmits
// nothing. Offered for a radio whose PATUNE INFO reports level_menu and level_slots (Crucible 0.15.10 and later).

import { h, button, download as saveFile } from "../flasher/dom.js";
import { openModal } from "./modal.js";
import { showCalibrationFiles } from "./pa_calfile.js";

// onRadio: {dev, radio: {board, radio, name, firmware}, step, flag, check?, wait?} as pa_calfile.js takes it; download(name,
// bytes) saves a file
export function calibrationDialog({ t, onRadio, download = saveFile }) {
	const dlg = h("dialog", { class: "confirm editor-dialog patune-dialog" });
	const heading = h("h2", {}, t("editor.patune.title"));
	const body = h("div", { class: "patune-body" });
	const acts = h("div", { class: "confirm-actions patune-actions" });
	const live = h("p", { class: "patune-live", role: "status" });
	dlg.append(heading, body, live, acts);
	dlg.addEventListener("close", () => dlg.remove());
	// Escape doesn't close the dialog while the radio is being written: its result stays on screen
	let running = false;
	dlg.addEventListener("cancel", (e) => { if (running) e.preventDefault(); });
	dlg.addEventListener("keydown", (e) => { if (running && e.key === "Escape") e.preventDefault(); });
	const say = (text, kind = "") => {
		live.textContent = text || "";
		live.className = `patune-live${kind ? ` notice ${kind}` : ""}`;
	};
	showCalibrationFiles({ heading, body, acts, ...onRadio, t, say, download, close: () => dlg.close(),
		busy: (on) => { running = on; } });
	return openModal(dlg, heading, acts.firstElementChild);
}
