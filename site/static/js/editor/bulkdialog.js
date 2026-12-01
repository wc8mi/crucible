// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Bulk Edit dialog: every field of the groups (bulk.js) with a box to change it. A field whose box is clear stays
// as each record has it; typing or picking a value ticks the box. Under each ticked field the dialog says how many
// of the selected records it skips (a DMR field on FM channels), counted by a dry run each time something changes, so
// a Mode picked in the same dialog counts too. On the channels table it also adds the channels to a zone or takes
// them out of one.

import { h, button } from "../flasher/dom.js";
import { openModal, firstControl } from "./modal.js";
import { combo, comboText } from "./combo.js";
import { runBulk, zonePlan } from "./bulk.js";
import { LIMITS } from "../codeplug/records.js";

// the value of a select whose rows differ, until a value is picked
const MIXED = Symbol("mixed");

// groups: [{group, fields}] (bulk.js). opts.zones: the codeplug's zones, for the zone actions (channels only).
// opts.onApply(picks, zoneOps) makes the change and returns an error text, or null when it was made
export function bulkDialog(title, groups, rows, t, { zones = null, onApply }) {
	const entries = [];
	// a group none of whose fields applies to any selected row (P25 fields on FM channels) starts folded; it opens
	// itself when a Mode picked here makes one of its fields apply
	const folded = [];
	const body = h("div", { class: "form-grid bulk-grid" });
	let n = 0;
	for (const g of groups) {
		const live = g.fields.some((f) => rows.some((r) => f.applies(r)));
		if (g.group) body.append(h("h3", { class: "form-group" }, g.group));
		if (live) for (const f of g.fields) body.append(fieldRow(f));
		else {
			const inner = h("div", { class: "form-grid bulk-grid" }, ...g.fields.map(fieldRow));
			const d = h("details", { class: "bulk-more" }, h("summary", {}, t("editor.bulk.none_apply", { n: g.fields.length })), inner);
			folded.push({ d, fields: g.fields });
			body.append(d);
		}
	}
	let zoneJoin = null, zoneLeave = null, zoneNote = null;
	if (zones) {
		const opts = [[null, t("editor.none")], ...zones.map((z) => [z, z.name])];
		const pick = (label) => {
			const s = h("select", { id: `bulk-${++n}` }, ...opts.map(([, l], i) => h("option", { value: String(i) }, l)));
			s.selectedIndex = 0;
			s._opts = opts;
			return s;
		};
		zoneJoin = pick(t("editor.bulk.zone_add"));
		zoneLeave = pick(t("editor.bulk.zone_remove"));
		zoneNote = h("p", { class: "small muted bulk-zone-note", role: "status", hidden: true });
		body.append(h("h3", { class: "form-group" }, t("editor.bulk.zones")),
			h("div", { class: "form-row bulk-row" }, h("label", { for: zoneJoin.id }, t("editor.bulk.zone_add")), zoneJoin),
			h("div", { class: "form-row bulk-row" }, h("label", { for: zoneLeave.id }, t("editor.bulk.zone_remove")), zoneLeave),
			zoneNote);
	}
	const intro = h("p", { class: "small muted" }, t("editor.bulk.intro"));
	const errs = h("p", { class: "notice bad", hidden: true, role: "alert" });
	const summary = h("p", { class: "small bulk-summary" });
	const apply = button(t("editor.apply"), () => go(), { primary: true });

	// Rows whose values differ show Mixed, never one of the values: a select gets a first Mixed choice (picking it
	// clears the box), a text input the placeholder
	function fieldRow(f) {
		let input;
		const same = common(f);
		const id = `bulk-${++n}`;
		const status = h("span", { class: "small muted bulk-status", id: `${id}-st`, hidden: true });
		if (f.type === "select" || f.type === "bool") {
			const opts = [...(same === undefined ? [[MIXED, t("editor.bulk.mixed")]] : []),
				...(f.type === "bool" ? [[true, t("editor.yes")], [false, t("editor.no")]] : f.options)];
			input = h("select", { id, "aria-describedby": status.id }, ...opts.map(([, l], i) => h("option", { value: String(i) }, l)));
			input._opts = opts;
			input.selectedIndex = Math.max(0, same == null ? 0 : opts.findIndex(([v]) => v === same));
		} else {
			input = h("input", { type: "text", id, "aria-describedby": status.id, spellcheck: "false", value: same == null ? "" : f.text(same),
				placeholder: same === undefined ? t("editor.bulk.mixed") : null });
		}
		const box = h("input", { type: "checkbox", "aria-label": t("editor.bulk.change", { field: f.label }) });
		const row = h("div", { class: "form-row bulk-row" }, h("div", { class: "bulk-pick" }, box, h("label", { for: id }, f.label)), input, status);
		if (f.combo && input.tagName === "INPUT") combo(input, f.combo({}));
		const e = { f, box, input, status, row };
		entries.push(e);
		// a value typed or picked is a value to set: tick the box (the box alone can be cleared again)
		input.addEventListener("input", () => pickedValue(e));
		input.addEventListener("change", () => pickedValue(e));
		box.addEventListener("change", () => {
			// ticked on Mixed: take the first real value, so what is set is on screen
			if (box.checked && value(e) === MIXED) input.selectedIndex = 1;
			update();
		});
		return row;
	}
	function pickedValue(e) {
		e.box.checked = value(e) !== MIXED;
		update();
	}

	// The value every record it applies to has now, or undefined when they differ. A field that applies to none of
	// them has nothing to differ: its first choice is shown (null)
	function common(f) {
		const list = rows.filter((r) => f.applies(r)).map((r) => f.get(r));
		if (!list.length) return null;
		return list.every((v) => v === list[0]) ? list[0] : undefined;
	}

	const value = (e) => {
		if (e.f.type === "select" || e.f.type === "bool") return e.input._opts[e.input.selectedIndex]?.[0];
		return e.f.combo ? comboText(e.input) : e.input.value;
	};
	const picks = () => entries.filter((e) => e.box.checked).map((e) => ({ field: e.f, value: value(e), e }));
	const zoneOps = () => ({ join: zoneJoin?._opts[zoneJoin.selectedIndex][0] ?? null, leave: zoneLeave?._opts[zoneLeave.selectedIndex][0] ?? null });

	// Counts and errors from a dry run; null when Apply may go ahead
	function update() {
		const p = picks();
		const { counts, error, rows: after } = runBulk(rows, p, { dry: true });
		for (const g of folded) if (!g.d.open && g.fields.some((f) => after.some((r) => f.applies(r)))) g.d.open = true;
		p.forEach(({ e }, i) => {
			const { applied, skipped } = counts[i];
			e.row.classList.add("bulk-on");
			e.status.hidden = !skipped;
			e.status.textContent = !applied ? t("editor.bulk.skips_all") : t("editor.bulk.skips", { n: skipped, of: rows.length });
			e.status.classList.toggle("bad", !applied);
		});
		for (const e of entries) if (!e.box.checked) {
			e.row.classList.remove("bulk-on");
			e.status.hidden = true;
		}
		const z = zoneOps();
		let zerr = null;
		if (zoneNote) {
			const plan = zonePlan(rows, z);
			const lines = [];
			if (z.join && z.join === z.leave) zerr = t("editor.bulk.zone_same");
			else {
				if (plan.join) {
					lines.push(t("editor.bulk.zone_adds", { n: plan.join.adds, zone: plan.join.zone.name }));
					if (plan.join.already) lines.push(t("editor.bulk.zone_already", { n: plan.join.already }));
				}
				if (plan.leave) lines.push(t("editor.bulk.zone_removes", { n: plan.leave.removes, zone: plan.leave.zone.name }));
			}
			zoneNote.textContent = lines.join(" ");
			zoneNote.hidden = !lines.length;
			const full = plan.join?.full && !zerr ? t("editor.bulk.zone_full", { zone: plan.join.zone.name, max: LIMITS.zoneChannels, n: plan.join.full }) : null;
			zoneNote.classList.toggle("notice", !!full);
			zoneNote.classList.toggle("warn", !!full);
			if (full) {
				zoneNote.textContent = [full, ...lines].join(" ");
				zoneNote.hidden = false;
			}
		}
		const err = error || zerr;
		errs.hidden = !err;
		errs.textContent = err || "";
		const names = [...p.map(({ field }) => field.label),
			...(z.join && !zerr ? [t("editor.bulk.zone_add_name", { zone: z.join.name })] : []),
			...(z.leave && !zerr ? [t("editor.bulk.zone_remove_name", { zone: z.leave.name })] : [])];
		summary.textContent = names.length ? t("editor.bulk.summary", { fields: names.join(", "), count: rows.length }) : t("editor.bulk.nothing");
		apply.disabled = !names.length || !!err;
		return err;
	}

	function go() {
		if (update()) return;
		const err = onApply(picks().map(({ field, value: v }) => ({ field, value: v })), zoneOps());
		if (err) {
			errs.hidden = false;
			errs.textContent = err;
			return;
		}
		dlg.close();
	}

	zoneJoin?.addEventListener("change", update);
	zoneLeave?.addEventListener("change", update);
	const dlg = h("dialog", { class: "confirm editor-dialog bulk-dialog" });
	const heading = h("h2", {}, title);
	dlg.append(heading, intro, body, errs, h("div", { class: "confirm-actions bulk-actions" }, summary,
		button(t("editor.cancel"), () => dlg.close()), apply));
	dlg.addEventListener("close", () => dlg.remove());
	update();
	return openModal(dlg, heading, firstControl([...(body.querySelectorAll?.("input, select, textarea") ?? [])]));
}
