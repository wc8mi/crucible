// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Crucible's codeplug-only radios (crucible.toml [[editor.radios]], radios.json "editor"): radios the Codeplug Editor
// reads and writes that Crucible builds no image for. Each reuses a shipped radio's codeplug profile with its own
// names and codeplug end. The editor lists it in Made for and finds it on the line by the name it reports; the
// flasher, which reads radios.json "radios" only, never sees it. The radios come from the fixtures (site/tests/
// fixtures.py writes them with tools/crucible.py editor_radios), so no radio is named here.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { CpsSerial } from "../static/js/codeplug/transport.js";
import { FakeCpsRadio } from "../static/js/codeplug/fakecps.js";
import { decode, encode, empty, newChannel } from "../static/js/codeplug/model.js";
import { radioTargets, targetFor } from "../static/js/codeplug/targets.js";

const DIR = process.env.RFOUNDRY_SITE_FIXTURES || "build/site-tests";
const data = JSON.parse(readFileSync(join(DIR, "radios.json"), "utf8"));
const fb = JSON.parse(readFileSync(join(DIR, "flash-boards.json"), "utf8"));
const toml = readFileSync(new URL("../../crucible.toml", import.meta.url), "utf8");
const shipped = JSON.parse(toml.match(/^\[radios\]\nboards = (\[[^\]]*\])/m)[1]);
const EDITOR = data.editor || [];
// each [[editor.radios]] table's id and end, as crucible.toml writes them
const tables = toml.split(/^\[\[editor\.radios\]\]$/m).slice(1).map((s) => ({
	id: s.match(/^id = "([^"]+)"/m)?.[1], end: s.match(/^end = (0x[0-9A-Fa-f]+|\d+)/m)?.[1] }));
const ALL = [...data.radios, ...EDITOR];
// the shipped radio a codeplug-only one is like: the same codeplug base and default profile but for its own name
const strip = (p) => ({ ...p, board_name: "" });
const like = (e) => data.radios.find((r) => shipped.includes(r.id) && r.codeplug?.base === e.codeplug.base
	&& JSON.stringify(strip(r.codeplug.profiles[0])) === JSON.stringify(strip(e.codeplug.profiles[0])));
const app = readFileSync(new URL("../static/js/editor/app.js", import.meta.url), "utf8");

// none while every radio the editor offers is one Crucible ships (0.6.0: the last one became a listed radio)
test("crucible.toml's codeplug-only radios, if any, are each like a shipped radio", () => {
	assert.deepEqual(EDITOR.map((e) => e.id), tables.map((x) => x.id));
	for (const e of EDITOR) {
		const l = like(e);
		assert.ok(l, `${e.id}: no shipped radio with its profile`);
		assert.ok(e.editor_only && !shipped.includes(e.id), e.id);
		assert.ok(e.codeplug.end > e.codeplug.base && e.codeplug.end <= l.codeplug.end, `${e.id}: codeplug end`);
		const own = tables.find((x) => x.id === e.id);
		assert.ok(own, `${e.id}: not in crucible.toml`);
		assert.equal(e.codeplug.end, own.end ? Number(own.end) : l.codeplug.end, `${e.id}: crucible.toml's end`);
		assert.ok(e.codeplug.names.includes(e.codeplug.profiles[0].board_name), `${e.id}: its image's name`);
		assert.ok(!e.codeplug.names.some((n) => l.codeplug.names.includes(n)), `${e.id}: a name of ${l.id}'s`);
		// its features are the other radio's, less the ones its build turns off: never a mode the other lacks
		assert.ok(e.config.full.every((f) => l.config.full.includes(f)), e.id);
	}
});

// crucible.toml [[hidden]]: radios Crucible packages but never lists. One may also be codeplug-only: its image and
// flasher data then exist, and tools/crucible_site.py keeps them out of radios.json "radios" (its own "hidden" key)
const HIDDEN = toml.split(/^\[\[hidden\]\]$/m).slice(1).map((s) => s.match(/^id = "([^"]+)"/m)?.[1]);

test("no image, flasher entry or install card for a codeplug-only radio", () => {
	for (const e of EDITOR.filter((x) => !HIDDEN.includes(x.id))) {
		assert.equal(e.flash, undefined);
		assert.equal(e.backup, undefined);
		assert.equal(e.image, undefined);
		assert.ok(!data.radios.some((r) => r.id === e.id || r.flash?.board === e.id), `${e.id} in radios.json radios`);
		assert.ok(!(e.id in (fb.boards || {})), `${e.id} in flash-boards.json`);
	}
});

test("the editor reads both lists and offers each codeplug-only radio in Made for", () => {
	assert.match(app, /S\.radios = \[\.\.\.\(j\.radios \|\| \[\]\), \.\.\.\(j\.editor \|\| \[\]\)\]/);
	const targets = radioTargets(ALL);
	for (const e of EDITOR) {
		const t = targets.find((x) => x.key === e.id);
		assert.ok(t, `${e.id}: no Made for target`);
		const l = targets.find((x) => x.key === like(e).id);
		assert.equal(t.name, e.name);
		assert.deepEqual(t.ranges, l.ranges);
		assert.deepEqual(t.power, l.power);
		assert.equal(targetFor(targets, e.codeplug.profiles[0].board_name), t);
		assert.equal(targetFor(targets, l.boardName), l, "the other radio keeps its own target");
	}
});

test("a radio that reports a codeplug-only identity reads and writes inside its own codeplug room", async () => {
	for (const e of EDITOR) {
		const cp = e.codeplug, board = cp.profiles[0].board_name;
		const radio = new FakeCpsRadio({ board, base: cp.base, end: like(e).codeplug.end, image: encode(empty()).bytes, cable: true });
		const tr = new CpsSerial(radio.stream(), { cable: true });
		const { radio: r, probe } = await tr.identify(ALL);
		assert.equal(r.id, e.id);
		assert.equal(probe.board, board);
		assert.equal(tr.base, cp.base);
		// the room ends at its own end, not the other radio's: the ID database stays out of what its map reserves
		assert.equal(tr.end, cp.end - cp.base);
		const read = await tr.read();
		const m = decode(read);
		m.channels.push(newChannel({ name: "Simplex 1" }));
		const want = encode(m);
		const res = await tr.write(want, read);
		await tr.verify(want, res.plan);
		await tr.finish();
		assert.ok(radio.writes.length && radio.writes.every(([a]) => a >= cp.base && a < cp.end), "every write in its room");
		assert.deepEqual(decode(await tr.read()).channels.map((c) => c.name), m.channels.map((c) => c.name));
		await tr.close();
	}
});

test("the shipped radio it is like is still found as itself", async () => {
	for (const e of EDITOR) {
		const l = like(e);
		const tr = new CpsSerial(new FakeCpsRadio({ board: l.codeplug.profiles[0].board_name, base: l.codeplug.base, end: l.codeplug.end }).stream());
		assert.equal((await tr.identify(ALL)).radio.id, l.id);
		await tr.close();
	}
});
