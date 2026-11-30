// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's APRS form (editor/aprsform.js in views.js formDialog) against a small stand-in for the DOM:
// every field the model holds, the locator kept in step with the degrees, the symbol picker, and the rules
// (codeplug/aprs.js) on the Problems tab. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

// ---- just enough DOM for dom.js h() and formDialog (as editor-form.test.mjs)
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
		this.selectedIndex = -1;
		this.dataset = {};
	}
	append(...cs) { for (const c of cs) this.children.push(c instanceof El ? c : { text: String(c) }); }
	replaceChildren(...cs) { this.children = []; this.append(...cs); }
	setAttribute(k, v) {
		this.attrs[k] = v;
		if (k === "value") this.value = v;
		if (k === "id") this.id = v;
	}
	getAttribute(k) { return this.attrs[k] ?? null; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	dispatch(ev) { for (const f of this.listeners[ev] || []) f({ target: this, preventDefault() {} }); }
	click() { if (!this.disabled) this.dispatch("click"); }
	showModal() { this.open = true; }
	close() { this.open = false; this.dispatch("close"); }
	remove() { document.body.children = document.body.children.filter((c) => c !== this); }
	get textContent() { return this.children.map((c) => (c instanceof El ? c.textContent : c.text)).join(""); }
	set textContent(v) { this.children = [{ text: String(v) }]; }
	find(pick) {
		for (const c of this.children) {
			if (!(c instanceof El)) continue;
			if (pick(c)) return c;
			const deeper = c.find(pick);
			if (deeper) return deeper;
		}
		return null;
	}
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
	hasFocus: () => false, getElementById: () => null };

const { formDialog } = await import("../static/js/editor/views.js");
const { aprsForm } = await import("../static/js/editor/aprsform.js");
const { decode, encode, empty, numberAll, validate } = await import("../static/js/codeplug/model.js");
const { decodeAprs, encodeAprs } = await import("../static/js/codeplug/records.js");
const { fromLocator, toLocator } = await import("../static/js/codeplug/qdmr.js");
const { SYMBOLS } = await import("../static/js/codeplug/aprs.js");

const t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);

// as app.js blank("aprs") makes one
const blank = (fields = {}) => ({ number: null, name: "APRS", ssid: 7, lat: 0, lon: 0, path1: "WIDE1-1", path2: "", symTable: "/",
	symCode: ">", comment: "", txHz: 0, baud300: false, useFixed: false, qsy: false, silent: false, ambiguity: 0, ...fields });

// The open dialog: its inputs by id, typing and picking as the user does, and Save
function openForm(record, onSave) {
	formDialog("APRS", aprsForm(t), record, t, onSave);
	const dlg = document.body.children.at(-1);
	const body = dlg.find((e) => e.tagName === "DIV" && String(e.className).startsWith("form-grid"));
	const input = (key) => {
		const el = dlg.find((e) => e.id === `f-${key}`);
		assert.ok(el, `field ${key} in the form`);
		return el;
	};
	const type = (key, v) => {
		const el = input(key);
		el.value = v;
		el.dispatch("input");
		body.dispatch("input");
	};
	const check = (key, on) => {
		input(key).checked = on;
		body.dispatch("change");
	};
	// a select formDialog draws: options in order, picked by label
	const pick = (key, label) => {
		const el = input(key);
		const labels = el.children.map((o) => o.textContent);
		const i = labels.indexOf(label);
		assert.ok(i >= 0, `${key} offers ${label} (offers ${labels.join(", ")})`);
		el.selectedIndex = i;
		body.dispatch("change");
	};
	// the symbol list: options inside groups, picked by value as a browser select does
	const pickSymbol = (value) => {
		const el = input("symbol");
		el.value = value;
		el.dispatch("change");
	};
	const errors = () => dlg.find((e) => e.tagName === "P" && String(e.className).includes("notice bad"));
	const save = () => dlg.find((e) => e.tagName === "BUTTON" && e.textContent === t("editor.save_record")).click();
	return { dlg, input, type, check, pick, pickSymbol, errors, save };
}

test("APRS form: an input for every field of the model", () => {
	const keys = Object.keys(decodeAprs(encodeAprs(blank(), new Uint8Array(64))));
	assert.ok(keys.length >= 15, `the record's fields: ${keys}`);
	const form = openForm(blank(), () => {});
	for (const k of keys) form.input(k);
	form.dlg.close();
});

test("APRS form: every field round trips through Save and the codeplug image", () => {
	const m = empty();
	const a = blank();
	m.aprs.push(a);
	numberAll(m);
	let saved = null, saves = 0;
	const form = openForm(a, (work) => {
		saved = work;
		saves++;
	});
	form.type("name", "MOBILE");
	form.pick("ssid", "9");
	form.type("comment", "Crucible test");
	form.type("txHz", "144.390");
	form.check("baud300", true);
	form.pick("path", "WIDE2-1");
	form.check("useFixed", true);
	form.type("lat", "42.3314");
	form.type("lon", "-83.0458");
	form.pick("ambiguity", "editor.aprs.amb2");
	form.pickSymbol(String(SYMBOLS.findIndex(([, , k]) => k === "gateway_overlay")));
	form.type("symTable", "i");
	form.check("qsy", true);
	form.check("silent", true);
	form.save();
	assert.equal(saves, 1, "one save, so one undo step in app.js");

	// as app.js stores a saved APRS form
	Object.assign(a, saved);
	const back = decode(encode(m)).aprs[0];
	assert.deepEqual({ ...back, number: undefined }, {
		number: undefined, name: "MOBILE", ssid: 9, lat: 42.3314, lon: -83.0458, path1: "WIDE2-1", path2: "", symTable: "I",
		symCode: "&", comment: "Crucible test", txHz: 144390000, baud300: true, useFixed: true, qsy: true, silent: true, ambiguity: 2,
	});
});

test("APRS form: Cancel keeps the record as it was", () => {
	const a = blank();
	let saves = 0;
	const form = openForm(a, () => saves++);
	form.type("name", "OTHER");
	form.dlg.find((e) => e.tagName === "BUTTON" && e.textContent === t("editor.cancel")).click();
	assert.equal(saves, 0);
	assert.equal(a.name, "APRS");
});

test("locator: to and from decimal degrees", () => {
	assert.equal(toLocator(42.3314, -83.0458), "EN82lh");
	assert.equal(toLocator(-33.8688, 151.2093), "QF56od");
	assert.equal(toLocator(0, 0), "JJ00aa");
	assert.deepEqual(fromLocator("EN82"), { lat: 42.5, lon: -83 });
	assert.deepEqual(fromLocator("en82lh"), { lat: 42.3125, lon: -83.0417 });
	assert.deepEqual(fromLocator("EN82lh45"), { lat: 42.3146, lon: -83.0458 });
	assert.equal(fromLocator("EN8"), null);
	assert.equal(fromLocator("ZZ99"), null);
	// the center of a square is inside it, so the locator of the center is the square's
	for (const loc of ["AA00aa", "RR99xx", "EN82lh", "IO91wm"]) assert.equal(toLocator(fromLocator(loc).lat, fromLocator(loc).lon).toUpperCase(), loc.toUpperCase());
});

test("APRS form: the locator follows the degrees, and the degrees follow a typed locator", () => {
	const a = blank({ lat: 42.3314, lon: -83.0458 });
	let saved = null;
	const form = openForm(a, (w) => (saved = w));
	assert.equal(form.input("locator").value, "EN82lh", "filled from the record");
	form.type("lat", "-33.8688");
	form.type("lon", "151.2093");
	assert.equal(form.input("locator").value, "QF56od");
	form.type("locator", "IO91wm");
	assert.equal(form.input("lat").value, "51.5208");
	assert.equal(form.input("lon").value, "-0.1250");
	form.type("locator", "IO9");	// part way: the degrees stay
	assert.equal(form.input("lat").value, "51.5208");
	form.save();
	assert.equal(saved, null, "a locator that isn't one blocks Save");
	assert.match(form.errors().textContent, /editor\.aprs\.err_locator/);
	form.type("locator", "IO91wm");
	form.save();
	assert.equal(saved.lat, 51.5208);
	assert.equal(saved.lon, -0.125);
});

test("APRS form: degrees out of range block Save", () => {
	let saved = null;
	const form = openForm(blank(), (w) => (saved = w));
	form.type("lat", "91");
	form.type("lon", "east");
	form.save();
	assert.equal(saved, null);
	assert.match(form.errors().textContent, /editor\.aprs\.err_lat/);
	assert.match(form.errors().textContent, /editor\.aprs\.err_lon/);
});

test("APRS form: the symbol list and the two characters stay in step", () => {
	const form = openForm(blank({ symTable: "/", symCode: "[" }), () => {});
	const person = String(SYMBOLS.findIndex(([, , k]) => k === "person"));
	assert.equal(form.input("symbol").value, person, "the record's symbol is named");
	form.pickSymbol(String(SYMBOLS.findIndex(([, , k]) => k === "weather")));
	assert.equal(form.input("symTable").value, "/");
	assert.equal(form.input("symCode").value, "_");
	form.type("symCode", "Q");
	assert.equal(form.input("symbol").value, "other", "an unnamed symbol");
	form.type("symTable", "\\");
	form.type("symCode", "k");
	assert.equal(form.input("symbol").value, String(SYMBOLS.findIndex(([, , k]) => k === "suv")));
	form.type("symTable", "3");
	assert.equal(form.input("symbol").value, String(SYMBOLS.findIndex(([, , k]) => k === "suv")), "an overlay names the alternate symbol");
	assert.match(form.input("symbol-shown").textContent, /editor\.aprs\.sym_overlay/);
	// a pick on the alternate table keeps the overlay
	form.pickSymbol(String(SYMBOLS.findIndex(([, , k]) => k === "digi_overlay")));
	assert.equal(form.input("symTable").value, "3");
	// the named symbols: no two the same, each a valid table and code
	const seen = new Set(SYMBOLS.map(([tab, code]) => tab + code));
	assert.equal(seen.size, SYMBOLS.length);
	form.dlg.close();
});

test("APRS form: a bad symbol blocks Save", () => {
	let saved = null;
	const form = openForm(blank(), (w) => (saved = w));
	form.type("symTable", "*");
	form.type("symCode", "");
	form.save();
	assert.equal(saved, null);
	assert.match(form.errors().textContent, /editor\.aprs\.err_table/);
	assert.match(form.errors().textContent, /editor\.aprs\.err_code/);
});

test("APRS form: bad paths, frequency and name block Save", () => {
	let saved = null;
	const form = openForm(blank(), (w) => (saved = w));
	form.pick("path", "editor.aprs.path_other");
	form.type("path1", "WIDE1-16");
	form.type("txHz", "abc");
	form.type("name", "");
	form.save();
	assert.equal(saved, null);
	for (const k of ["editor.err.bad_path", "editor.err.bad_freq", "editor.err.no_name"]) assert.ok(form.errors().textContent.includes(k), k);
});

test("APRS form: an empty frequency is the radio's own", () => {
	let saved = null;
	const form = openForm(blank({ txHz: 144390000 }), (w) => (saved = w));
	assert.equal(form.input("txHz").value, "144.390");
	form.type("txHz", "");
	form.save();
	assert.equal(saved.txHz, 0);
});

test("APRS form: the frequency and path notes show as they are typed", () => {
	const form = openForm(blank(), () => {});
	const note = (k) => form.dlg.all((e) => e.tagName === "P" && String(e.className).includes("form-note")).map((e) => e.textContent).filter((s) => s.includes(k));
	assert.deepEqual(note("aprs_not_amateur"), []);
	form.type("txHz", "146.520");
	assert.deepEqual(note("aprs_not_amateur"), []);
	form.type("txHz", "162.550");
	assert.equal(note("aprs_not_amateur").length, 1);
	assert.deepEqual(note("aprs_path"), [], "no path note for one of the radio's paths");
	form.pick("path", "editor.aprs.path_other");
	form.type("path1", "");
	form.type("path2", "WIDE2-1");
	assert.equal(note("aprs_path_gap").length, 1);
	form.type("path1", "RELAY");
	assert.equal(note("aprs_path_other").length, 1);
	form.dlg.close();
});

test("validate: an APRS configuration's rules on the Problems tab", () => {
	const m = empty();
	const good = blank({ name: "GOOD", path1: "WIDE1-1", path2: "WIDE2-1", txHz: 144390000 });
	const bad = blank({ name: "", ssid: 16, path1: "WIDE1-99", lat: 95, lon: -200, symTable: "x", symCode: " ", ambiguity: 5,
		comment: "x".repeat(30) });
	const warns = blank({ name: "WARN", path1: "", path2: "WIDE2-1", useFixed: true, txHz: 162550000 });
	const other = blank({ name: "OTHER", path1: "RELAY" });
	m.aprs.push(good, bad, warns, other);
	numberAll(m);
	const of = (a) => validate(m).filter((p) => p.item === a).map((p) => `${p.level}:${p.field}:${p.code}`).sort();
	assert.deepEqual(of(good), []);
	assert.deepEqual(of(bad), [
		"error:ambiguity:range", "error:comment:too_long", "error:lat:range", "error:lon:range", "error:name:no_name",
		"error:path1:aprs_bad_path", "error:ssid:range", "error:symCode:aprs_bad_code", "error:symTable:aprs_bad_table",
		"warning:path1:aprs_path_other",
	]);
	assert.deepEqual(of(warns), ["warning:lat:aprs_no_position", "warning:path2:aprs_path_gap", "warning:txHz:aprs_not_amateur"]);
	assert.deepEqual(of(other), ["warning:path1:aprs_path_other"]);
	// an overlay is a valid table
	m.aprs = [blank({ name: "OVL", symTable: "I", symCode: "&" })];
	numberAll(m);
	assert.deepEqual(validate(m).filter((p) => p.table === "aprs"), []);
});

test("APRS form: the path list sets both entries; Other takes the two typed", () => {
	let saved = null;
	const form = openForm(blank({ path1: "WIDE1-1", path2: "WIDE2-1" }), (w) => (saved = w));
	const sel = form.input("path");
	assert.equal(sel.children[sel.selectedIndex].textContent, "WIDE1-1,WIDE2-1", "the record's path is picked");
	form.pick("path", "editor.none");
	form.save();
	assert.deepEqual([saved.path1, saved.path2], ["", ""]);

	saved = null;
	const again = openForm(blank({ path1: "RELAY", path2: "WIDE2-2" }), (w) => (saved = w));
	const s2 = again.input("path");
	assert.equal(s2.children[s2.selectedIndex].textContent, "editor.aprs.path_other", "a path the radio does not take is Other");
	again.type("path1", "wide1-1");
	again.save();
	assert.deepEqual([saved.path1, saved.path2], ["WIDE1-1", "WIDE2-2"]);
});

test("APRS form: configurations past 1 say the radio does not use them; the position greys out with the fixed position off", () => {
	const form = openForm(blank({ number: 3 }), () => {});
	const notes = form.dlg.all((e) => e.tagName === "P" && String(e.className).includes("form-note")).map((e) => e.textContent).filter(Boolean);
	assert.ok(notes.some((n) => n.includes("editor.aprs.not_used")), notes.join(" | "));
	assert.ok(!notes.some((n) => n === "editor.aprs.uses"));
	assert.equal(form.input("lat").disabled, true, "fixed position off");
	form.check("useFixed", true);
	assert.equal(form.input("lat").disabled, false);
	form.dlg.close();
	const first = openForm(blank({ number: 1 }), () => {});
	const n1 = first.dlg.all((e) => e.tagName === "P" && String(e.className).includes("form-note")).map((e) => e.textContent);
	assert.ok(n1.includes("editor.aprs.uses"));
	assert.ok(!n1.some((n) => n.includes("not_used")));
	first.dlg.close();
});
