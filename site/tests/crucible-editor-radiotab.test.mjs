// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Radio tab's connected radio (editor/app.js connectedRadio, askWhoIsThere): a radio swapped on an open programming
// cable shows without a Read or a Write. The functions run from the page's source, against a cable whose radio the test
// swaps and a clock it moves. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { createContext, runInContext } from "node:vm";
import { usableUid } from "../static/js/editor/identity.js";

const app = readFileSync(new URL("../static/js/editor/app.js", import.meta.url), "utf8");
const cut = (from, last = from) => {
	const at = app.indexOf(from), end = app.indexOf("\n}\n", app.indexOf(last));
	assert.ok(at >= 0 && end > at, from);
	return app.slice(at, end + 3);
};
const code = [cut("function connectedRadio(c)", "function askWhoIsThere(c)"), cut("let radioBusy = false;", "async function exclusive(fn)"),
	cut("async function onLine(c)")].join("\n");
const settle = () => new Promise((r) => setImmediate(r));

const A = { uid: "uid-A", radio: { id: "a", name: "Radio A" }, git: "aaa" };
const B = { uid: "uid-B", radio: { id: "b", name: "Radio B" }, git: "bbb" };

// The tab open on this radio. shown: the tab's text; tick(ms): time passes; seen.asked: who was asked
function tabOn(first, { cable = true } = {}) {
	const seen = { asked: [], notes: [], draws: 0, blurred: 0 };
	let now = 1e6, timer = null, shown = "", hold = null;
	const line = { on: first };
	const transport = {
		lost: false, fast: null, radio: first.radio, probe: { git: first.git },
		async who() {
			seen.asked.push(line.on?.uid);
			if (hold) await hold;
			if (!line.on) throw new Error("no answer");
			this.radio = line.on.radio;
			this.probe = { git: line.on.git };
			return line.on.uid;
		},
	};
	const c = { transport, radio: first.radio, probe: { git: first.git }, image: { bytes: [] }, uid: first.uid, cable, dbKnown: true };
	const S = { conn: c, tab: "radio", radios: [], areaSource: c };
	const document = { hidden: false, activeElement: { blur: () => seen.blurred++ } };
	const text = (x) => (Array.isArray(x) ? x.map(text).join("|") : String(x));
	const ctx = createContext({
		S, document, usableUid, console, t: (k) => k, h: (tag, attrs, ...kids) => kids.map(text).join("|"),
		sizedRadio: (tr) => tr.radio, loadRadioImage: async () => null, diag: { note: (what) => seen.notes.push(what) },
		Date: { now: () => now }, clearTimeout: () => { timer = null; },
		setTimeout: (f, ms) => { timer = { f, at: now + ms }; return timer; },
		refresh: () => draw(),
	});
	runInContext(code, ctx);
	const draw = () => {
		seen.draws++;
		shown = S.tab === "radio" && S.conn ? text(ctx.connectedRadio(S.conn)) : "";
	};
	const tick = async (ms) => {
		now += ms;
		if (timer && timer.at <= now) {
			const { f } = timer;
			timer = null;
			f();
		}
		await settle();
	};
	return { S, c, seen, line, document, draw, tick, exclusive: (fn) => ctx.exclusive(fn), shown: () => shown,
		holdAnswers: () => { let go; hold = new Promise((r) => { go = r; }); return () => { hold = null; go(); }; } };
}

test("Radio tab: a radio swapped on the cable shows its model and firmware, with no Read or Write", async () => {
	const p = tabOn(A);
	p.line.on = B;	// before the tab is drawn
	p.draw();
	assert.match(p.shown(), /Radio A.*aaa/);
	await settle();
	assert.match(p.shown(), /Radio B.*bbb/);
	assert.equal(p.c.image, null);	// a write reads the new radio first
	assert.equal(p.seen.draws, 2);
	// and with the tab left open
	p.line.on = A;
	await p.tick(5000);
	assert.match(p.shown(), /Radio A.*aaa/);
	assert.equal(p.seen.blurred, 2);	// a field being typed in is kept before each new drawing
	// the same model with other firmware
	p.line.on = { ...A, git: "ccc" };
	await p.tick(5000);
	assert.match(p.shown(), /Radio A.*ccc/);
});

test("Radio tab: the same radio is asked at most every 5 s and nothing is drawn again", async () => {
	const p = tabOn(A);
	for (let i = 0; i < 10; i++) p.draw();	// edits draw the tab
	await settle();
	assert.equal(p.seen.asked.length, 1);
	for (let i = 0; i < 6; i++) await p.tick(2500);
	assert.equal(p.seen.asked.length, 4);
	assert.equal(p.seen.draws, 10);
	assert.ok(p.c.image);
});

test("Radio tab: nothing is asked in another tab, in a hidden page, over the radio's own USB port or on a lost line", async () => {
	const p = tabOn(A);
	p.draw();
	await settle();
	p.document.hidden = true;
	await p.tick(5000);
	assert.equal(p.seen.asked.length, 1);
	p.document.hidden = false;
	await p.tick(5000);
	assert.equal(p.seen.asked.length, 2);
	p.S.tab = "channels";
	await p.tick(5000);
	await p.tick(5000);
	assert.equal(p.seen.asked.length, 2);
	p.S.tab = "radio";
	p.draw();
	await settle();
	p.c.transport.lost = true;
	await p.tick(5000);
	assert.equal(p.seen.asked.length, 3);
	const usb = tabOn(A, { cable: false });
	usb.draw();
	await usb.tick(5000);
	assert.equal(usb.seen.asked.length, 0);
});

test("Radio tab: no radio on the cable keeps the tab, and the next one shows", async () => {
	const p = tabOn(A);
	p.line.on = null;
	p.draw();
	await settle();
	assert.match(p.shown(), /Radio A/);
	assert.deepEqual(p.seen.notes, ["radio tab: no answer"]);
	p.line.on = B;
	await p.tick(5000);
	assert.match(p.shown(), /Radio B/);
});

test("Radio tab: one radio operation at a time, and a click on Read is never lost to the tab's question", async () => {
	const p = tabOn(A);
	// a read runs: the tab asks nothing
	let done;
	const read = p.exclusive(() => new Promise((r) => { done = r; }));
	p.draw();
	await p.tick(5000);
	assert.equal(p.seen.asked.length, 0);
	done();
	await read;
	// the tab's question runs: the click waits for it, and a second click is ignored as before
	const answer = p.holdAnswers();
	await p.tick(5000);
	assert.equal(p.seen.asked.length, 1);
	let reads = 0;
	const clicks = [p.exclusive(async () => { reads++; await settle(); }), p.exclusive(async () => { reads++; })];
	await settle();
	assert.equal(reads, 0);
	answer();
	await Promise.all(clicks);
	assert.equal(reads, 1);
	assert.deepEqual(p.seen.notes, ["radio busy: click ignored"]);
});
