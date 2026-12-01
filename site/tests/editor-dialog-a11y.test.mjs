// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's dialogs for assistive technology (editor/modal.js, views.js formDialog and membersDialog,
// bulkdialog.js): the heading names the dialog, help text describes its input, notes are announced, focus goes to
// the first field on open and back to the row on close. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

// ---- a small DOM with parents, so isConnected, closest() and querySelector() work as in a browser
class El {
	constructor(tag) {
		this.tagName = tag.toUpperCase();
		this.children = [];
		this.parentElement = null;
		this.attrs = {};
		this.listeners = {};
		this.className = "";
		this.hidden = false;
		this.disabled = false;
		this.checked = false;
		this.value = "";
		this.selectedIndex = -1;
		this.dataset = {};
		this.id = "";
		const el = this;
		this.classList = {
			add: (c) => { if (!el.classList.contains(c)) el.className = `${el.className} ${c}`.trim(); },
			remove: (c) => { el.className = String(el.className).split(/\s+/).filter((x) => x && x !== c).join(" "); },
			contains: (c) => String(el.className).split(/\s+/).includes(c),
			toggle: (c, on = !el.classList.contains(c)) => (on ? el.classList.add(c) : el.classList.remove(c), on),
		};
	}
	append(...cs) {
		for (const c of cs) {
			if (c instanceof El) {
				c.parentElement?.removeChild(c);
				c.parentElement = this;
				this.children.push(c);
			} else this.children.push({ text: String(c) });
		}
	}
	removeChild(c) { this.children = this.children.filter((x) => x !== c); c.parentElement = null; }
	replaceChildren(...cs) {
		for (const c of this.children) if (c instanceof El) c.parentElement = null;
		this.children = [];
		this.append(...cs);
	}
	remove() { this.parentElement?.removeChild(this); }
	setAttribute(k, v) {
		this.attrs[k] = String(v);
		if (k === "value") this.value = v;
		if (k === "id") this.id = v;
	}
	getAttribute(k) { return k === "id" ? this.id || null : this.attrs[k] ?? null; }
	get isConnected() { let n = this; while (n.parentElement) n = n.parentElement; return n === document.body; }
	matches(sel) {
		return sel.split(",").some((one) => {
			const m = one.trim().match(/^([a-z]*)(?:\.([\w-]+))?(?:\[([\w-]+)(?:="([^"]*)")?\])?$/);
			if (!m) throw new Error(`selector ${one}`);
			const [, tag, cls, attr, val] = m;
			if (tag && this.tagName !== tag.toUpperCase()) return false;
			if (cls && !String(this.className).split(/\s+/).includes(cls)) return false;
			if (attr) {
				const v = attr === "hidden" ? (this.hidden ? "" : null) : this.getAttribute(attr);
				if (v == null || (val != null && v !== val)) return false;
			}
			return true;
		});
	}
	closest(sel) { for (let n = this; n; n = n.parentElement) if (n.matches(sel)) return n; return null; }
	querySelectorAll(sel) {
		// descendant selectors ("tr[data-i="2"] .grid-open button"): each part must match an ancestor in order
		const parts = sel.includes(",") ? null : sel.trim().split(/\s+/);
		return this.all((e) => {
			if (!parts) return e.matches(sel);
			if (!e.matches(parts.at(-1))) return false;
			let n = e.parentElement;
			for (let i = parts.length - 2; i >= 0; i--) {
				while (n && n !== this.parentElement && !n.matches(parts[i])) n = n.parentElement;
				if (!n || n === this.parentElement) return false;
				n = n.parentElement;
			}
			return true;
		});
	}
	querySelector(sel) { return this.querySelectorAll(sel)[0] ?? null; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	dispatch(ev) { for (const f of this.listeners[ev] || []) f({ target: this, preventDefault() {} }); }
	click() { if (!this.disabled) this.dispatch("click"); }
	focus() { document.activeElement = this; }
	showModal() { this.open = true; }
	close() { this.open = false; this.dispatch("close"); }
	get textContent() { return this.children.map((c) => (c instanceof El ? c.textContent : c.text)).join(""); }
	set textContent(v) { this.children = [{ text: String(v) }]; }
	find(pick) { return this.all(pick)[0] ?? null; }
	all(pick, out = []) {
		for (const c of this.children) {
			if (!(c instanceof El)) continue;
			if (pick(c)) out.push(c);
			c.all(pick, out);
		}
		return out;
	}
}
globalThis.Node = El;
globalThis.document = { createElement: (t) => new El(t), createElementNS: (_ns, t) => new El(t), body: new El("body"),
	activeElement: null, hasFocus: () => false, getElementById: () => null };

const { formDialog, membersDialog, channelForm, powerOptions } = await import("../static/js/editor/views.js");
const { aprsForm } = await import("../static/js/editor/aprsform.js");
const { bulkDialog } = await import("../static/js/editor/bulkdialog.js");
const { formBulkGroups } = await import("../static/js/editor/bulk.js");
const { empty, newChannel, numberAll } = await import("../static/js/codeplug/model.js");

const t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);
const opened = () => document.body.children.at(-1);
const heading = (dlg) => dlg.find((e) => e.tagName === "H2");
const byId = (dlg, id) => dlg.find((e) => e.id === id);

function codeplug() {
	const m = empty();
	m.channels.push(newChannel({ name: "Ch 1", mode: "fm", rxHz: 146520000, txHz: 146520000 }),
		newChannel({ name: "Ch 2", mode: "dmr", rxHz: 446000000, txHz: 446000000 }));
	numberAll(m);
	return m;
}
const aprs = (fields = {}) => ({ number: 1, name: "APRS", ssid: 7, lat: 0, lon: 0, path1: "WIDE1-1", path2: "", symTable: "/",
	symCode: ">", comment: "", txHz: 0, baud300: false, useFixed: false, qsy: false, silent: false, ambiguity: 0, ...fields });

// Each dialog as app.js opens it, with what the user sees first
const dialogs = {
	channel: () => {
		const m = codeplug();
		formDialog("Channel Ch 1", channelForm(m, t), m.channels[0], t, () => {});
	},
	aprs: () => formDialog("APRS", aprsForm(t), aprs(), t, () => {}),
	members: () => {
		const m = codeplug();
		membersDialog("Zone A", [m.channels[0]], m.channels, 80, t, (c) => c.name, () => {}, { name: "A" });
	},
	bulk: () => {
		const m = codeplug();
		const groups = formBulkGroups(channelForm(m, t), m.channels, { options: (k, list) => (k === "power" ? powerOptions(t, null, {}, list) : null) });
		bulkDialog("Bulk", groups, m.channels, t, { zones: m.zones, onApply: () => null });
	},
};

for (const [name, open] of Object.entries(dialogs)) {
	test(`${name} dialog: its heading names it, and focus goes to its first field`, () => {
		document.body.replaceChildren();
		document.activeElement = null;
		open();
		const dlg = opened();
		const h2 = heading(dlg);
		assert.ok(h2.id, "the heading has an id");
		assert.equal(dlg.getAttribute("aria-labelledby"), h2.id);
		const f = document.activeElement;
		assert.ok(f && dlg.all((e) => e === f).length === 1, "focus is in the dialog");
		assert.ok(["INPUT", "SELECT", "TEXTAREA"].includes(f.tagName), `focus on a field, not ${f.tagName}`);
		assert.ok(!f.disabled && !f.closest("[hidden]"), "the field can take input");
		dlg.close();
	});
}

test("dialog names stay unique when one opens over another", () => {
	document.body.replaceChildren();
	dialogs.aprs();
	dialogs.members();
	const [a, b] = document.body.children;
	assert.notEqual(heading(a).id, heading(b).id);
});

test("formDialog: each help text describes its input", () => {
	document.body.replaceChildren();
	dialogs.aprs();
	const dlg = opened();
	const helped = dlg.all((e) => e.getAttribute("aria-describedby") && e.id?.startsWith("f-"));
	assert.ok(helped.length >= 5, `inputs with help: ${helped.map((e) => e.id).join(", ")}`);
	for (const input of helped) {
		for (const id of input.getAttribute("aria-describedby").split(" ")) {
			const help = byId(dlg, id);
			assert.ok(help, `${input.id}: ${id} is in the dialog`);
			// a live readback (the symbol's) may be empty until there is something to say
			if (!help.getAttribute("aria-live")) assert.ok(help.textContent, `${input.id}: the help has text`);
		}
	}
	// a field with help: the comment
	const comment = byId(dlg, "f-comment");
	assert.equal(byId(dlg, comment.getAttribute("aria-describedby")).textContent, "editor.aprs.comment_help");
	// a field without help gets no dangling reference
	assert.equal(byId(dlg, "f-name").getAttribute("aria-describedby"), null);
	dlg.close();
});

test("formDialog: notes and warnings are announced as they appear; save errors interrupt", () => {
	document.body.replaceChildren();
	formDialog("APRS", aprsForm(t), aprs({ number: 2 }), t, () => {});
	const dlg = opened();
	const notes = dlg.all((e) => String(e.className).includes("form-note"));
	assert.ok(notes.length >= 3);
	for (const n of notes) assert.equal(n.getAttribute("role"), "status", n.className);
	assert.ok(notes.some((n) => !n.hidden && n.textContent.includes("editor.aprs.not_used")), "the warning shows");
	const errs = dlg.find((e) => String(e.className) === "notice bad");
	assert.equal(errs.getAttribute("role"), "alert");
	dlg.close();
});

test("bulk edit: the zone note is announced", () => {
	document.body.replaceChildren();
	const m = codeplug();
	m.zones.push({ name: "Z", channels: [] });
	const groups = formBulkGroups(channelForm(m, t), m.channels, { options: () => null });
	bulkDialog("Bulk", groups, m.channels, t, { zones: m.zones, onApply: () => null });
	const note = opened().find((e) => String(e.className).includes("bulk-zone-note"));
	assert.equal(note?.getAttribute("role"), "status");
	opened().close();
});

test("formDialog: a first field that is hidden or disabled is passed over", () => {
	document.body.replaceChildren();
	formDialog("Form", [
		{ key: "a", label: "A", type: "text", show: () => false },
		{ key: "b", label: "B", type: "text", disabled: () => true },
		{ key: "c", label: "C", type: "text" },
	], { a: "", b: "", c: "" }, t, () => {});
	assert.equal(document.activeElement?.id, "f-c");
	opened().close();
});

// A table as grid.js draws it: rows with data-i and an Edit button in td.grid-open
function table(view, n) {
	const tbody = document.createElement("tbody");
	for (let i = 0; i < n; i++) {
		const tr = document.createElement("tr");
		tr.setAttribute("data-i", String(i));
		const td = document.createElement("td");
		td.className = "grid-open";
		const btn = document.createElement("button");
		td.append(btn);
		tr.append(td);
		tbody.append(tr);
	}
	const tab = document.createElement("table");
	tab.append(tbody);
	view.replaceChildren(tab);
	return tbody;
}
const editButton = (tbody, i) => tbody.children[i].children[0].children[0];

test("on close, focus goes back to the Edit button that opened the dialog", () => {
	document.body.replaceChildren();
	const view = document.createElement("main");
	document.body.append(view);
	const tbody = table(view, 3);
	editButton(tbody, 1).focus();
	formDialog("APRS", aprsForm(t), aprs(), t, () => {});
	assert.notEqual(document.activeElement, editButton(tbody, 1), "focus moved into the dialog");
	opened().find((e) => e.tagName === "BUTTON" && e.textContent === "editor.cancel").click();
	assert.equal(document.activeElement, editButton(tbody, 1));
});

test("after a Save redraws the table, focus goes to the same row's Edit button in the new table", () => {
	document.body.replaceChildren();
	const view = document.createElement("main");
	document.body.append(view);
	const old = table(view, 3);
	editButton(old, 2).focus();
	let fresh = null;
	// as app.js: Save changes the codeplug and the tab redraws before the dialog closes
	formDialog("APRS", aprsForm(t), aprs(), t, () => (fresh = table(view, 3)));
	opened().find((e) => e.tagName === "BUTTON" && e.textContent === "editor.save_record").click();
	assert.ok(fresh, "saved");
	assert.equal(editButton(old, 2).isConnected, false, "the old button is gone");
	assert.equal(document.activeElement, editButton(fresh, 2));
});

test("members dialog: focus goes back to the row on close", () => {
	document.body.replaceChildren();
	const view = document.createElement("main");
	document.body.append(view);
	const tbody = table(view, 2);
	editButton(tbody, 0).focus();
	dialogs.members();
	assert.equal(document.activeElement?.getAttribute("type"), "search", "the filter takes focus");
	opened().find((e) => e.tagName === "BUTTON" && e.textContent === "editor.cancel").click();
	assert.equal(document.activeElement, editButton(tbody, 0));
});
