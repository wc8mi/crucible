// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What the Write to Radio dialog shows (editor/writedialog.js): each box's line as it is ticked, which boxes can be
// ticked, when Write can be pressed, and what the message after it names. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

// ---- just enough DOM for dom.js h() and the form
class El {
	constructor(tag) {
		this.tag = tag;
		this.children = [];
		this.attrs = {};
		this.listeners = {};
		this.classes = new Set();
		this.classList = { toggle: (c, on) => { if (on) this.classes.add(c); else this.classes.delete(c); } };
		this.textContent = "";
	}
	append(...cs) { this.children.push(...cs); }
	setAttribute(k, v) {
		this.attrs[k] = v;
		if (k === "checked") this.checked = true;
		if (k === "disabled") this.disabled = true;
		if (k === "id") this.id = v;
	}
	addEventListener(ev, f) { this.listeners[ev] = f; }
}
globalThis.Node = El;
globalThis.document = { createElement: (t) => new El(t), body: { dataset: {} }, getElementById: () => null };

const { writeForm, partNames } = await import("../static/js/editor/writedialog.js");
const DIFF = { differs: true }, SAME = { differs: false };
const IDS = { radio: { radioName: "BRAVO", dmrId: 2 }, file: { radioName: "ALPHA", dmrId: 1 } };
const DB = { state: "unknown", offered: true };

function form(o = {}) {
	const f = { radio: "Radio", parts: { other: DIFF, radio: DIFF, keys: DIFF }, db: DB, header: { count: 2 }, general: IDS,
		channels: { radio: 5, file: 1 }, keyLines: new El("div"), ticked: { other: true }, choose: () => ({ want: {}, seconds: 2 }), ...o };
	const w = writeForm(f), go = new El("button");
	const d = new El("dialog");
	d.querySelector = () => go;
	w.bind(d);
	const row = (p) => w.rows.find((r) => r.part === p);
	return { ...w, f, d, go, box: (p) => row(p).box, line: (p) => row(p).line, set(p, on) {
		row(p).box.checked = on;
		row(p).box.listeners.change();
	} };
}

test("a box's line says what it does, ticked or not", () => {
	const x = form({ keyLines: null });
	const want = { other: ["other_help", "keeps"], radio: ["id_becomes", "id_keeps"], keys: ["keys_sent", "keeps_keys"], iddb: ["iddb_sent", "iddb_keep"] };
	for (const [p, texts] of Object.entries(want)) {
		for (const on of [true, false]) {
			x.set(p, on);
			assert.equal(x.f.ticked[p], on);
			assert.ok(x.line(p).textContent.includes(`editor.write.${texts[on ? 0 : 1]}`), `${p} ${on}: ${x.line(p).textContent}`);
		}
	}
});

test("the keys' list stands in for the keys' line while ticked", () => {
	const x = form();
	for (const on of [true, false]) {
		x.set("keys", on);
		assert.equal(x.f.keyLines.hidden, !on);
		assert.equal(x.line("keys").textContent, on ? "" : "editor.write.keeps_keys");
	}
});

test("a DMR ID the radio loses, or lacks, is a warning", () => {
	for (const [radio, file, on, key] of [[2, 0, true, "id_lost"], [0, 1, false, "no_id"]]) {
		const x = form({ general: { radio: { radioName: "B", dmrId: radio }, file: { radioName: "A", dmrId: file } }, ticked: { radio: on } });
		assert.equal(x.line("radio").textContent, `editor.write.${key}`);
		assert.ok(x.line("radio").classes.has("ed-write-warn"));
	}
});

test("a codeplug with no channels over a radio with some is a warning", () => {
	const x = form({ channels: { radio: 5, file: 0 } });
	assert.equal(x.line("other").textContent, "editor.write.other_erase");
	assert.ok(x.line("other").classes.has("ed-write-warn"));
});

test("a part the radio has already can't be ticked", () => {
	const x = form({ parts: { other: SAME, radio: DIFF, keys: SAME }, db: { state: "same", offered: false }, ticked: { other: true, iddb: true } });
	for (const p of ["other", "keys", "iddb"]) {
		assert.ok(x.box(p).disabled, p);
		assert.ok(!x.f.ticked[p], p);
		assert.equal(x.line(p).textContent, "editor.write.same");
	}
	assert.ok(!x.box("radio").disabled);
});

test("Write waits for something to write that fits, and goes on when the database doesn't", () => {
	for (const [choice, off, label] of [[{ nothing: true }, true, "editor.write"], [{ want: null }, true, "editor.write"],
		[{ want: {}, tooBig: true }, false, "editor.write.continue"], [{ want: {}, seconds: 2 }, false, "editor.write"]]) {
		const x = form({ choose: () => choice });
		assert.deepEqual([!!x.go.disabled, x.go.textContent], [off, label]);
	}
});

test("the dialog says what it is about to do to a screen reader, and the keys' box what it changes", () => {
	const x = form();
	assert.equal(x.d.attrs["aria-describedby"], x.body[0].id);
	assert.match(x.box("keys").attrs["aria-describedby"], /ed-write-keys-d ed-write-keys-l/);
});

test("the message names what was written and what wasn't, not what was the same", () => {
	const names = partNames({ parts: { other: DIFF, radio: DIFF, keys: SAME }, db: DB, ticked: { other: true } });
	assert.deepEqual(names, { sent: ["editor.write.name.other"], kept: ["editor.write.name.radio", "editor.write.name.iddb"] });
});
