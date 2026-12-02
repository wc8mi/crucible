// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Crucible's experimental radios (crucible.toml [[experimental]], radios.json "experimental"): radios in [radios],
// built and released as the others, that every list of radios marks Experimental with what is known to be wrong. The
// flasher shows the mark and the note in its radio picker and on every step after a radio is picked, the write's
// too; the Codeplug Editor under its toolbar. The radios come from crucible.toml and the fixtures (site/tests/
// fixtures.py marks them with tools/crucible.py mark_experimental), so no radio is named here.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";

const DIR = process.env.RFOUNDRY_SITE_FIXTURES || "build/site-tests";
const data = JSON.parse(readFileSync(join(DIR, "radios.json"), "utf8"));
const toml = readFileSync(new URL("../../crucible.toml", import.meta.url), "utf8");
const shipped = JSON.parse(toml.match(/^\[radios\]\nboards = (\[[^\]]*\])/m)[1]);
// each [[experimental]] table's id and note, as crucible.toml writes them
const tables = toml.split(/^\[\[experimental\]\]$/m).slice(1).map((s) => ({
	id: s.match(/^id = "([^"]+)"/m)?.[1], note: s.match(/^note = "([^"]+)"/m)?.[1] }));
const EXP = data.radios.filter((r) => r.experimental);
const src = (p) => readFileSync(new URL(p, import.meta.url), "utf8");
const catalogs = ["en", "es", "it", "zh"].map((l) => [l, JSON.parse(src(`../i18n/${l}.json`))]);

test("crucible.toml marks radios it ships experimental, each with its note", () => {
	assert.deepEqual(EXP.map((r) => r.id).sort(), tables.map((x) => x.id).sort());
	for (const x of tables) {
		const r = EXP.find((y) => y.id === x.id);
		assert.ok(shipped.includes(x.id), `${x.id}: experimental but not in [radios]`);
		assert.deepEqual(r.experimental, { note: x.note }, `${x.id}: radios.json experimental`);
		assert.ok(!r.paused, `${x.id}: experimental, not paused: it gets every release`);
	}
});

test("each experimental radio's note is in every catalog, the English crucible.toml's", () => {
	for (const x of tables) {
		const key = `flash.experimental.note.${x.id}`;
		assert.equal(catalogs[0][1][key], x.note, `en: ${key}`);
		for (const [lang, cat] of catalogs) assert.ok(cat[key], `${lang}: ${key}`);
	}
	for (const [lang, cat] of catalogs) {
		assert.ok(cat["flash.radio.experimental"] && cat["editor.target.flag"], `${lang}: the mark`);
		assert.match(cat["flash.experimental.title"] || "", /\{radio\}/, `${lang}: flash.experimental.title`);
		assert.ok(cat["flash.experimental.accept"], `${lang}: flash.experimental.accept`);
		assert.match(cat["editor.target.experimental_note"] || "", /\{radio\}.*\{note\}|\{note\}.*\{radio\}/s, `${lang}: editor note`);
	}
});

test("the flasher marks an experimental radio in its picker and on every step after it, before the write", () => {
	const app = src("../static/js/flasher/app.js");
	assert.match(app, /r\.experimental && ok \? h\("span", \{ class: "flag" \}, t\("flash\.radio\.experimental"\)\)/, "the picker's mark");
	assert.match(app, /r\.experimental && ok \? h\("span", \{ class: "small choice-note" \}, experimentalNote\(r\)\)/, "the picker's note");
	assert.match(app, /if \(S\.radio && S\.radio\.experimental && S\.step > 0\) host\.append\(experimentalNotice\(\)\);/, "every step");
	assert.match(app, /tOr\(`flash\.experimental\.note\.\$\{r\.id\}`, r\.experimental\.note\)/, "the note in the page's language");
});

test("the Codeplug Editor names an experimental radio's problems under its toolbar", () => {
	const ed = src("../static/js/editor/app.js");
	assert.match(ed, /const pausedRadio = \(x\) => S\.radios\.find\(\(r\) => r\.id === x\?\.radio && \(r\.paused \|\| r\.experimental\)\)/);
	assert.match(ed, /t\("editor\.target\.experimental_note", \{ radio: r\.name, note: tOr\(`flash\.experimental\.note\.\$\{r\.id\}`/);
});
