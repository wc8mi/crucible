// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Codeplug Editor's CHIRP import dialog (static/js/editor/chirppart.js) against a small stand-in for the DOM:
// Append is selected first, Replace is the other choice, an empty codeplug takes the file with no question, and the
// import is one undoable change. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

// ---- just enough DOM for dom.js h()
class El {
	constructor(tag) {
		this.tagName = tag.toUpperCase();
		this.children = [];
		this.attrs = {};
		this.listeners = {};
		this.className = "";
		this.dataset = {};
	}
	append(...cs) { for (const c of cs) this.children.push(c instanceof El ? c : { text: String(c) }); }
	setAttribute(k, v) { this.attrs[k] = v; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	dispatch(ev) { for (const f of this.listeners[ev] || []) f({ target: this }); }
	get textContent() { return this.children.map((c) => (c instanceof El ? c.textContent : c.text)).join(""); }
	all(pick, out = []) {
		for (const c of this.children) if (c instanceof El) { if (pick(c)) out.push(c); c.all(pick, out); }
		return out;
	}
}
globalThis.Node = El;
globalThis.document = { createElement: (t) => new El(t), createElementNS: (ns, t) => new El(t), body: new El("body"), getElementById: () => null };

const { h } = await import("../static/js/flasher/dom.js");
const { extensions } = await import("../static/js/editor/extensions.js");
await import("../static/js/editor/chirppart.js");
const { empty, newChannel } = await import("../static/js/codeplug/model.js");

const HEAD = "Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment";
const FILE = { kind: "chirp", text: `${HEAD}\r\n0,New,146.520000,,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,FM,5.00,,5.0W,\r\n` };

// The editor's api, recording dialogs, messages and undo steps
function api(model) {
	const a = { model, h, dialogs: [], said: [], changes: [] };
	a.t = (k, p) => (p ? `${k} ${JSON.stringify(p)}` : k);
	a.say = (text, kind) => a.said.push([text, kind]);
	a.change = (label, fn) => {
		a.changes.push(label);
		return fn();
	};
	a.dialog = (title, body, okLabel, onOk) => {
		const d = { title, body: h("div", {}, body), okLabel, ok: () => onOk(() => {}) };
		a.dialogs.push(d);
		return d;
	};
	return a;
}

function codeplug() {
	const m = empty();
	m.channels.push(newChannel({ number: 1, name: "Old" }));
	m.zones.push({ name: "Home", channels: [...m.channels], slot: null });
	return m;
}

const radios = (d) => d.body.all((e) => e.tagName === "INPUT" && e.attrs.type === "radio");

test("the import dialog offers Append and Replace, with Append selected", async () => {
	const a = api(codeplug());
	assert.ok(await extensions.openText(FILE, "Repeaters.csv", a));
	assert.equal(a.dialogs.length, 1);
	const r = radios(a.dialogs[0]);
	assert.deepEqual(r.map((x) => [x.attrs.value, "checked" in x.attrs]), [["append", true], ["replace", false]]);
	assert.equal(a.changes.length, 0, "nothing changes before Import");
	a.dialogs[0].ok();
	assert.deepEqual(a.model.channels.map((c) => c.name), ["Old", "New"]);
	assert.deepEqual(a.model.zones.map((z) => z.name), ["Home", "Repeaters"]);
	assert.equal(a.changes.length, 1);
	assert.match(a.said[0][0], /^editor\.chirp\.imported_append /);
});

test("picking Replace replaces the channels and zones", async () => {
	const a = api(codeplug());
	await extensions.openText(FILE, "Repeaters.csv", a);
	radios(a.dialogs[0])[1].dispatch("change");
	a.dialogs[0].ok();
	assert.deepEqual(a.model.channels.map((c) => c.name), ["New"]);
	assert.deepEqual(a.model.zones.map((z) => z.name), ["Repeaters"]);
	assert.match(a.said[0][0], /^editor\.chirp\.imported_replace /);
});

test("an empty codeplug takes the file without asking", async () => {
	const a = api(empty());
	await extensions.openText(FILE, "Repeaters.csv", a);
	assert.equal(a.dialogs.length, 0);
	assert.deepEqual(a.model.zones.map((z) => z.name), ["Repeaters"]);
	assert.equal(a.changes.length, 1);
});

test("left-out rows are listed by number in the report", async () => {
	const a = api(empty());
	const text = FILE.text + "1,Dmr,441.000000,,0.000000,,88.5,88.5,023,NN,023,Tone->Tone,DMR,5.00,,5.0W,\r\n";
	await extensions.openText({ kind: "chirp", text }, "Mix.csv", a);
	assert.equal(a.dialogs.length, 1);
	assert.match(a.dialogs[0].body.textContent, /editor\.chirp\.note\.digital \{"n":1,"mode":"DMR"\} editor\.chirp\.rows \{"rows":"3"\}/);
});
