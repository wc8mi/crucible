// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A radio's second images (crucible.toml [[variants]], ADR 013 D6): the flasher's Image choice. Each variant's title and
// note are in every catalog, the English crucible.toml's; the choice is native radios that keep the keyboard focus
// through a redraw; a change of image needs the user's word before the write. No radio is named here: the variants
// come from crucible.toml.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";

const src = (p) => readFileSync(new URL(p, import.meta.url), "utf8");
const toml = src("../../crucible.toml");
const variants = toml.split(/^\[\[variants\]\]$/m).slice(1).map((s) => ({
	id: s.match(/^id = "([^"]+)"/m)?.[1], board: s.match(/^board = "([^"]+)"/m)?.[1],
	title: s.match(/^title = "([^"]+)"/m)?.[1], note: s.match(/^note = "([^"]+)"/m)?.[1] }));
const catalogs = ["en", "es", "it", "zh"].map((l) => [l, JSON.parse(src(`../i18n/${l}.json`))]);
const app = src("../static/js/flasher/app.js");

test("each variant's title and note are in every catalog, the English crucible.toml's", () => {
	assert.ok(variants.length > 0, "crucible.toml has no [[variants]]");
	for (const v of variants) {
		const keys = [[`flash.image.title.${v.id}`, v.title], [`flash.image.note.${v.board}.${v.id}`, v.note]];
		for (const [key, english] of keys) {
			assert.equal(catalogs[0][1][key], english, `en: ${key}`);
			for (const [lang, cat] of catalogs) assert.ok(cat[key], `${lang}: ${key}`);
		}
	}
	for (const [lang, cat] of catalogs) {
		for (const k of ["heading", "help", "normal", "normal_text", "running", "confirm_first"]) assert.ok(cat[`flash.image.${k}`], `${lang}: flash.image.${k}`);
		for (const k of ["warning", "back", "confirm"]) assert.match(cat[`flash.image.${k}`] || "", /\{image\}/, `${lang}: flash.image.${k}`);
	}
});

test("the Image choice is native radios in a labeled group, and a redraw keeps the focus", () => {
	assert.match(app, /h\("input", \{ type: "radio", name: "image", value: id, checked: pick === id, onchange: \(\) => choose\(id\) \}\)/);
	assert.match(app, /role: "radiogroup", "aria-labelledby": "image-heading"/);
	assert.match(app, /const redraw = \(sel\) => \{ draw\(\); document\.querySelector\(sel\)\?\.focus\(\); \};/);
	assert.match(app, /redraw\("\.image-choice input:checked"\)/, "the pick keeps its radio focused");
	assert.match(app, /redraw\("\.image-warning input"\)/, "the box keeps its focus");
	// redrawn with each tick of its box: polite, never an alert announced again each time
	assert.match(app, /class: "notice warn image-warning", "aria-live": "polite"/);
	// the image on the radio: the release list's quiet tag, not the Experimental flag
	assert.match(app, /now === id \? h\("span", \{ class: "release-tag release-tag-installed" \}, t\("flash\.image\.running"\)\)/);
});

test("a change of image blocks the write until the user confirms it, and the write takes the image picked", () => {
	assert.match(app, /const needOk = imageNeedsOk\(\) && !S\.imageOk;/);
	assert.match(app, /const blocked = [^;]*\|\| needOk;/);
	assert.match(app, /needOk \? t\("flash\.image\.confirm_first"\)/);
	assert.match(app, /const variant = imagePicked\(\);/);
	assert.match(app, /rel\.forRadio\(ix, S\.board\.id, opts, \{ tests: withTests, variant \}\)/);
	// a new pick asks again; the release picked stays when the new image has it (releasePick finds it by release)
	assert.match(app, /const choose = \(id\) => \{ S\.image = id; S\.imageOk = false; S\.firmware = null;/);
});
