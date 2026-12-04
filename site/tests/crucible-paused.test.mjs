// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Crucible's paused radios (crucible.toml [[paused]], radios.json "paused"): radios whose development is paused. CI
// and new releases leave them out; the site still lists them. The flasher offers one only the releases that hold its
// image (tools/crucible_site.py stops those at its last version) and says it is experimental; the Codeplug Editor
// keeps it, with a note that some features might be broken. The radios come from crucible.toml and the fixtures
// (site/tests/fixtures.py marks them with tools/crucible.py mark_paused), so no radio is named here.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { parseIndex, forRadio, showTests } from "../static/js/flasher/releases.js";

const DIR = process.env.RFOUNDRY_SITE_FIXTURES || "build/site-tests";
const data = JSON.parse(readFileSync(join(DIR, "radios.json"), "utf8"));
const toml = readFileSync(new URL("../../crucible.toml", import.meta.url), "utf8");
const shipped = JSON.parse(toml.match(/^\[radios\]\nboards = (\[[^\]]*\])/m)[1]);
// each [[paused]] table's id, last and note, as crucible.toml writes them
const tables = toml.split(/^\[\[paused\]\]$/m).slice(1).map((s) => ({
	id: s.match(/^id = "([^"]+)"/m)?.[1], last: s.match(/^last = "([^"]+)"/m)?.[1], note: s.match(/^note = "([^"]+)"/m)?.[1] }));
const PAUSED = data.radios.filter((r) => r.paused);
const src = (p) => readFileSync(new URL(p, import.meta.url), "utf8");
const catalogs = ["en", "es", "it", "zh"].map((l) => [l, JSON.parse(src(`../i18n/${l}.json`))]);

test("crucible.toml pauses radios that radios.json still lists, each with its last version and note", () => {
	// none while every radio Crucible lists is in [radios] (0.6.0: the last paused one, experimental again)
	assert.deepEqual(PAUSED.map((r) => r.id).sort(), tables.map((x) => x.id).sort());
	for (const x of tables) {
		const r = PAUSED.find((y) => y.id === x.id);
		assert.ok(!shipped.includes(x.id), `${x.id}: paused and in [radios]`);
		assert.match(x.last, /^\d+\.\d+\.\d+$/, `${x.id}: last`);
		assert.deepEqual(r.paused, { last: x.last, note: x.note }, `${x.id}: radios.json paused`);
		assert.ok(r.flash?.board, `${x.id}: still has a flasher entry for its older releases`);
		assert.ok(r.codeplug?.profiles?.length, `${x.id}: the editor still makes codeplugs for it`);
	}
	assert.ok(data.radios.filter((r) => shipped.includes(r.id)).every((r) => !r.paused), "a shipped radio is never paused");
});

// An index as the site build writes it once a radio is paused: its image in the releases up to its last, none after
test("the flasher offers a paused radio its own releases only, never a newer one", () => {
	for (const r of PAUSED) {
		const other = data.radios.find((x) => shipped.includes(x.id)).flash.board;
		const img = (board, tag) => ({ board, options: {}, image: `${tag}/${board}.bin`, manifest: `${tag}/${board}.json`, git: "a", git_time: 1, size: 1 });
		const [a, b, c] = r.paused.last.split(".").map(Number);
		const older = `v${a}.${b}.${Math.max(0, c - 1)}`, last = `v${r.paused.last}`, newer = `v${a}.${b}.${c + 1}`;
		const ix = parseIndex({ format: "release-index/1", releases: [
			{ tag: newer, published: "2026-12-03", images: [img(other, newer)] },
			{ tag: last, published: "2026-12-02", images: [img(other, last), img(r.flash.board, last)] },
			{ tag: older, published: "2026-12-01", images: [img(other, older), img(r.flash.board, older)] }] });
		assert.deepEqual(forRadio(ix, r.flash.board).map((e) => e.release.tag), [last, older], r.id);
		assert.equal(forRadio(ix, r.flash.board)[0].release.tag, last, `${r.id}: its offer is its last release`);
		assert.equal(forRadio(ix, other)[0].release.tag, newer, "the other radios go on to the newer release");
		assert.equal(showTests(ix, r.flash.board), false, `${r.id}: has full releases, so no test builds are forced`);
	}
});

test("the flasher marks a paused radio experimental and names its last release", () => {
	const app = src("../static/js/flasher/app.js");
	assert.match(app, /r\.paused \? t\("flash\.radio\.paused"\)/, "the radio card");
	assert.match(app, /if \(r\.paused\) g\.dev = \[\];/, "no variants \"in development\" on a paused radio");
	assert.match(app, /S\.radio\.paused \? notice\(t\("flash\.release\.paused", \{ version: `v\$\{S\.radio\.paused\.last\}` \}\), "warn"\)/,
		"the release step's notice");
	for (const [lang, cat] of catalogs) {
		assert.ok(cat["flash.radio.paused"], `${lang}: flash.radio.paused`);
		assert.match(cat["flash.release.paused"] || "", /\{version\}/, `${lang}: flash.release.paused`);
	}
});

test("the Codeplug Editor keeps a paused radio, with a note that some features might be broken", () => {
	const ed = src("../static/js/editor/app.js");
	assert.match(ed, /const pausedRadio = \(x\) => S\.radios\.find\(\(r\) => r\.id === x\?\.radio && \(r\.paused \|\| r\.experimental\)\)/);
	assert.match(ed, /targetPicker\(\) \?\? "",\n\t\tpausedNote\(\) \?\? "",/, "the note under the toolbar");
	assert.match(ed, /t\("editor\.target\.paused", \{ radio: r\.name \}\)/);
	for (const [lang, cat] of catalogs) {
		assert.match(cat["editor.target.paused"] || "", /\{radio\}/, `${lang}: editor.target.paused`);
		assert.match(cat["editor.target.paused_name"] || "", /\{name\}/, `${lang}: editor.target.paused_name`);
		assert.ok(cat["editor.target.experimental"], `${lang}: editor.target.experimental`);
	}
	assert.match(catalogs[0][1]["editor.target.paused"], /some features might be broken/);
});
