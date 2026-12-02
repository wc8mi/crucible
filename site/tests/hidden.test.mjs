// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Crucible's hidden radios (site/static/js/flasher/hidden.js): which hidden radio a check found, and which release
// and image its install takes
import { test } from "node:test";
import assert from "node:assert/strict";
import { hiddenUnder, hiddenRelease, optionWords } from "../static/js/flasher/hidden.js";

const picked = { id: "a", flash: { board: "a" } };
const plain = { id: "h", name: "Maker H", flash: { board: "h", build_options: [] }, hidden: { under: "a" } };
const banded = { id: "h", name: "Maker H", hidden: { under: "a" }, flash: { board: "h", build_options: [
	{ name: "BAND", title: "Band", values: [{ id: "uhf", title: "UHF" }, { id: "vhf", title: "VHF" }] }] } };
const fb = { boards: { a: { debuglink_names: ["Maker A"] }, h: { debuglink_names: ["Maker H", "h"] } } };
const img = (board, options = {}) => ({ board, options, image: `${board}.bin`, manifest: `${board}.json` });
const rel = (tag, images, prerelease = false) => ({ tag, name: tag, prerelease, images });

test("hiddenUnder: the hidden radio under the one picked, by its board or a debug link name; none for another radio", () => {
	assert.equal(hiddenUnder([plain], picked, fb, { board: "h" }), plain);
	assert.equal(hiddenUnder([plain], picked, fb, { name: "Maker H" }), plain);
	assert.equal(hiddenUnder([plain], picked, fb, { board: "a" }), null, "the picked radio itself is no hidden one");
	assert.equal(hiddenUnder([plain], picked, fb, { name: "Maker A" }), null);
	assert.equal(hiddenUnder([plain], { id: "b", flash: { board: "b" } }, fb, { board: "h" }), null, "under another radio");
	assert.equal(hiddenUnder(undefined, picked, fb, { board: "h" }), null, "a page with no hidden radios");
	assert.equal(hiddenUnder([plain], picked, fb, {}), null);
});

test("hiddenRelease: the picked release when it has the radio's image", () => {
	const index = { releases: [rel("v3", [img("a"), img("h")]), rel("v2", [img("a"), img("h")])] };
	const got = hiddenRelease(index, plain, { tag: "v2" });
	assert.equal(got.release.tag, "v2");
	assert.equal(got.image.board, "h");
	assert.equal(got.same, true);
});

test("hiddenRelease: else the newest release that has one, a full release before a test release", () => {
	const index = { releases: [rel("v4", [img("a"), img("h")], true), rel("v3", [img("a")]), rel("v2", [img("a"), img("h")]),
		rel("v1", [img("a"), img("h")])] };
	const got = hiddenRelease(index, plain, { tag: "v3" });
	assert.equal(got.release.tag, "v2");
	assert.equal(got.same, false);
	const tests = { releases: [rel("v4", [img("a"), img("h")], true), rel("v3", [img("a")])] };
	assert.equal(hiddenRelease(tests, plain, { tag: "v3" }).release.tag, "v4", "only a test release has one");
	assert.equal(hiddenRelease(index, plain, { tag: "v4" }).release.tag, "v4", "a test release picked is kept");
});

test("hiddenRelease: none when no release has the radio's image, and nothing else is chosen", () => {
	assert.deepEqual(hiddenRelease({ releases: [rel("v3", [img("a")])] }, plain, { tag: "v3" }), { stop: "none" });
	assert.deepEqual(hiddenRelease({ releases: [] }, plain, {}), { stop: "none" });
	assert.deepEqual(hiddenRelease(null, plain, {}), { stop: "none" });
});

test("hiddenRelease: options: the ones the radio has must match, the picked radio's others are dropped", () => {
	const index = { releases: [rel("v2", [img("h", { BAND: "uhf" }), img("h", { BAND: "vhf" })])] };
	assert.equal(hiddenRelease(index, banded, { tag: "v2", options: { BAND: "vhf" } }).image.options.BAND, "vhf");
	// an option only the picked radio has means nothing to the hidden one
	assert.equal(hiddenRelease({ releases: [rel("v2", [img("h")])] }, plain, { tag: "v2", options: { POWER: "10w" } }).image.board, "h");
	// one the user chose that no image has: stop, not another band
	const uhfOnly = { releases: [rel("v2", [img("h", { BAND: "uhf" })])] };
	assert.deepEqual(hiddenRelease(uhfOnly, banded, { tag: "v2", options: { BAND: "vhf" } }), { stop: "options" });
});

test("hiddenRelease: an option the user wasn't asked: the one image a release has, never a guess between two", () => {
	const one = { releases: [rel("v2", [img("h", { BAND: "uhf" })])] };
	assert.equal(hiddenRelease(one, banded, { tag: "v2" }).image.options.BAND, "uhf");
	const two = { releases: [rel("v2", [img("h", { BAND: "uhf" }), img("h", { BAND: "vhf" })])] };
	assert.deepEqual(hiddenRelease(two, banded, { tag: "v2" }), { stop: "options" });
	// a newer release with two images, an older one with one: the older one fits
	const mixed = { releases: [two.releases[0], rel("v1", [img("h", { BAND: "vhf" })])] };
	assert.equal(hiddenRelease(mixed, banded, { tag: "v2" }).release.tag, "v1");
});

test("optionWords: the chosen image's options in the radio's words", () => {
	assert.equal(optionWords(banded, { BAND: "vhf" }), "Band: VHF");
	assert.equal(optionWords(plain, {}), "");
	assert.equal(optionWords(plain, { X: "y" }), "X: y");
});
