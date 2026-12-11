// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Whose name, DMR ID and boot text a write sends (editor/identity.js): the editor's own load, read check and write code,
// without a page, against simulated radios. Crucible issue 237: a name changed in the editor wasn't written.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { runInNewContext } from "node:vm";
import { CodeplugImage } from "../static/js/codeplug/image.js";
import { decode, encode, empty, newChannel } from "../static/js/codeplug/model.js";
import { decodeGeneral } from "../static/js/codeplug/records.js";
import { areaForWrite } from "../static/js/codeplug/kv.js";
import { CpsSerial, idDbEnd } from "../static/js/codeplug/transport.js";
import { FakeCpsRadio } from "../static/js/codeplug/fakecps.js";
import { IdentityOwner, planIdentity, usableUid } from "../static/js/editor/identity.js";

const RADIOS = [{ id: "r", name: "Radio", codeplug: { base: 0, end: 0xE00000, names: ["r"] } }];
const app = readFileSync(new URL("../static/js/editor/app.js", import.meta.url), "utf8");
function source(from, to) {
	const a = app.indexOf(from), b = app.indexOf(to, a);
	assert.ok(a >= 0 && b > a, `${from} ... ${to} in app.js`);
	return app.slice(a, b);
}
const code = source("function load(", "// A codeplug made by another editor") +
	source("async function onLine(", "// The radio's bytes as now known kept") +
	source("async function planWrite(", "// The ID database rewritten") +
	source("function keepPref(", "async function dropConnection(");

function codeplug(name, id) {
	const m = empty();
	m.channels.push(newChannel({ name: "One" }));
	Object.assign(m.general, { radioName: name, dmrId: id, bootLine1: name, bootLine2: "" });
	return encode(m);
}
const radio = (name, id, uid) => new FakeCpsRadio({ board: "r", image: codeplug(name, id).bytes, uid });
const A = () => radio("ALPHA", 9990001, 0x11), B = () => radio("BRAVO", 9990002, 0x22);
const identity = (r) => {
	const g = decodeGeneral(r.spi);
	return [g.radioName, g.dmrId, g.bootLine1];
};
const ALPHA = ["ALPHA", 9990001, "ALPHA"], BRAVO = ["BRAVO", 9990002, "BRAVO"];

// The editor with one codeplug open
function editor() {
	const e = { said: null, dialog: null };
	const store = new Map();
	const S = { conn: null, areaSource: null, identity: new IdentityOwner(), history: { reset() {} }, iddbChanged: false };
	const ctx = {
		S, console, areaForWrite, planIdentity, usableUid, encode, idDbEnd, decodeGeneral, CodeplugImage,
		RADIOS, equal: () => false, dbHeader: () => null, readSlots: () => [], keysReview: () => null, estimate: () => 1,
		fmtNum: String, madeFor: () => [], problems: () => [], t: (k) => k, diag: { note() {} },
		sizedRadio: (tr) => tr.radio, loadRadioImage: async () => null, keepRadioImage() {}, otherLayoutNote() {},
		refresh() {}, draftSoon() {}, show() {}, ensureStorage: async () => true, connect: async () => S.conn,
		exclusive: (fn) => fn(), withProgress: (title, fn) => fn({ set() {} }, undefined),
		fail: async (stage, err) => { throw err; },
		say: (text) => { e.said = text; },
		h: (tag, props, ...kids) => ({ tag, ...props, kids, textContent: "" }),
		dialog: (title, body, ok, go) => { e.dialog = { body, go }; },
		sessionStorage: { getItem: (k) => store.get(k) ?? null, setItem: (k, v) => store.set(k, v) },
	};
	S.radios = RADIOS;
	runInNewContext(code, ctx);
	// another connection: to another radio, or to the same one plugged in again
	e.plug = (r) => {
		S.conn = { transport: new CpsSerial(r.stream()), radio: RADIOS[0], image: null, uid: null, cable: false, dbKnown: false };
	};
	e.swap = (r) => {
		S.conn.transport = new CpsSerial(r.stream());
	};
	e.open = (img) => ctx.load(decode(img), "file");
	e.read = async () => {
		const c = S.conn;
		await ctx.onLine(c);
		const img = await c.transport.read({ iddb: false });
		c.image = img.clone();
		ctx.load(decode(img), "radio", { fromRadio: true });
	};
	e.model = () => S.model;
	// Write to Radio: what the dialog shows before anything is picked
	e.ask = async () => {
		e.said = e.dialog = null;
		await ctx.planWrite();
		const box = e.dialog?.body.flatMap((x) => x.kids ?? []).find((x) => x?.type === "checkbox");
		return { open: !!e.dialog, box, ticked: box ? box.checked : null, summary: e.dialog?.body[0].textContent };
	};
	// the box set to keep (as it is when undefined) and Write pressed, or the dialog closed
	e.answer = async (d, { keep, write = true } = {}) => {
		if (keep !== undefined && keep !== d.box.checked) {
			d.box.checked = keep;
			d.box.onchange();
		}
		if (write) {
			e.said = null;
			e.dialog.go(() => {});
			for (let i = 0; i < 500 && !e.said; i++) await new Promise((done) => setTimeout(done, 5));
		}
		return e.said;
	};
	return e;
}

test("another radio written again with its identity kept still keeps it", async () => {
	const e = editor(), b = B();
	e.plug(A());
	await e.read();
	e.plug(b);
	e.model().channels[0].name = "Two";
	await e.answer(await e.ask(), { keep: true });
	assert.deepEqual(identity(b), BRAVO);
	e.model().channels[0].name = "Three";
	const again = await e.ask();
	assert.equal(again.ticked, true);
	await e.answer(again);
	assert.deepEqual(identity(b), BRAVO);
	// and over a new connection to it
	e.plug(b);
	assert.equal((await e.ask()).ticked, true);
});

test("a file written again to one radio with its identity kept still keeps it", async () => {
	const e = editor(), b = B();
	e.open(codeplug("ALPHA", 9990001));
	e.plug(b);
	e.model().channels[0].name = "Two";
	await e.answer(await e.ask(), { keep: true });
	e.model().channels[0].name = "Three";
	await e.answer(await e.ask());
	assert.deepEqual(identity(b), BRAVO);
});

test("in a run of radios, one that already has the codeplug keeps its identity", async () => {
	const e = editor(), b = B();
	e.open(codeplug("ALPHA", 9990001));
	e.plug(b);
	e.model().channels[0].name = "Two";
	await e.answer(await e.ask(), { keep: true });
	const again = await e.ask();
	assert.equal(again.open, true, "the dialog shows why");
	assert.equal(again.ticked, true);
	assert.equal(again.summary, "editor.keep_identity_only");
	const writes = b.writes.length;
	assert.equal(await e.answer(again), "editor.keep_identity_only");
	assert.equal(b.writes.length, writes, "nothing written");
	// the box cleared writes the codeplug's after all, and the radio is then the codeplug's own
	await e.answer(await e.ask(), { keep: false });
	assert.deepEqual(identity(b), ALPHA);
});

test("a name changed for the radio the codeplug came from is written, whatever was kept before", async () => {
	const e = editor(), a = A();
	e.open(codeplug("FLEET", 9990009));
	e.plug(B());
	await e.answer(await e.ask(), { keep: true });
	e.plug(a);
	await e.read();
	e.model().general.radioName = "NEW";
	e.plug(a);	// unplugged and connected again since the read
	const d = await e.ask();
	assert.equal(d.ticked, false);
	await e.answer(d);
	assert.deepEqual(identity(a), ["NEW", 9990001, "ALPHA"]);
	e.model().general.radioName = "NEWER";
	await e.answer(await e.ask());
	assert.equal(identity(a)[0], "NEWER");
});

test("a write that sent the codeplug's identity makes the radio its own", async () => {
	const e = editor(), b = B();
	e.open(codeplug("ALPHA", 9990001));
	e.plug(b);
	await e.answer(await e.ask(), { keep: false });
	assert.deepEqual(identity(b), ALPHA);
	// another radio that kept its own turns the remembered choice on, and leaves this one the codeplug's
	e.plug(radio("CHARLIE", 9990003, 0x33));
	await e.answer(await e.ask(), { keep: true });
	e.plug(b);
	e.model().general.radioName = "NEW";
	assert.equal((await e.ask()).ticked, false);
});

test("a write to the codeplug's own radio doesn't forget the choice for the others", async () => {
	const e = editor(), a = A(), b = B();
	e.plug(a);
	await e.read();
	e.plug(b);
	e.model().channels[0].name = "Two";
	await e.answer(await e.ask(), { keep: true });
	e.plug(a);
	e.model().general.radioName = "NEW";
	const d = await e.ask();
	assert.equal(d.ticked, false);
	await e.answer(d);
	assert.equal(identity(a)[0], "NEW");
	e.plug(b);
	const other = await e.ask();
	assert.equal(other.ticked, true);
	await e.answer(other);
	assert.deepEqual(identity(b), BRAVO);
});

test("two radios whose UID reads blank, swapped on one cable, are not taken for one", async () => {
	for (const blank of [0x00, 0xFF]) {
		const e = editor(), b = radio("BRAVO", 9990002, blank);
		e.plug(radio("ALPHA", 9990001, blank));
		await e.read();
		// the same connection, the other radio on its cable
		e.swap(b);
		const d = await e.ask();
		assert.ok(d.box, "the radio on the line was read: its identity differs");
		await e.answer(d, { keep: true });
		assert.deepEqual(identity(b), BRAVO);
	}
});

test("the choice is remembered by a write, not by a dialog closed", async () => {
	const e = editor();
	e.open(codeplug("ALPHA", 9990001));
	e.plug(B());
	await e.answer(await e.ask(), { keep: true, write: false });
	const d = await e.ask();
	assert.equal(d.ticked, false);
	await e.answer(d, { keep: true });
	e.plug(radio("CHARLIE", 9990003, 0x33));
	assert.equal((await e.ask()).ticked, true);
});

test("a radio that doesn't say which it is never counts as the codeplug's own", () => {
	const o = new IdentityOwner(), uid = "0123456789abcdef01234567";
	for (const none of [null, undefined, "", "0".repeat(24), "f".repeat(24), "00000000" + "f".repeat(16)]) {
		o.loaded(none);
		assert.equal(o.is(none), false);
		o.loaded(uid);
		o.wrote(none, false);
		assert.equal(o.is(uid), false);
		assert.equal(o.is(none), false);
	}
	o.loaded(uid);
	o.wrote("other", true);
	assert.equal(o.is(uid), true, "a write that kept the other radio's");
	o.loaded(null);
	assert.equal(o.is(uid), false, "a file opened");
});
