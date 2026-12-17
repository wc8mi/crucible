// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Soft version links on a page of releases (update.html?version=v0.16.1): preselect a listed release and show test
// builds for the visit. Distinct from pinned ?test= links and from RadioFoundry's build-service ?version=.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { wantedVersion, findRelease, preferWanted, parseIndex, forRadio, showTests } from "../static/js/flasher/releases.js";

const img = (board, options = {}) => ({ board, options, git: "abc", git_time: 1, size: 1,
	image: `releases/t/${board}.bin`, manifest: `releases/t/${board}.json` });
const ix = parseIndex({ format: "release-index/1", releases: [
	{ tag: "v0.16.1", name: "v0.16.1", prerelease: true, published: "2026-12-17",
		images: [img("board-a"), img("board-a", { POWER: "5w" })] },
	{ tag: "v0.16.0", name: "v0.16.0", prerelease: true, published: "2026-12-16",
		images: [img("board-a"), img("board-a", { POWER: "5w" }), img("board-a", { POWER: "10w" })] },
	{ tag: "v0.15.9", name: "v0.15.9", prerelease: false, published: "2026-12-10",
		images: [img("board-a"), img("board-a", { POWER: "5w" }), img("board-a", { POWER: "10w" }), img("board-b")] },
] });

test("a version link names a listed release with or without a leading v", () => {
	assert.equal(wantedVersion("?version=0.16.1"), "v0.16.1");
	assert.equal(findRelease(ix, wantedVersion("?version=0.16.1"))?.tag, "v0.16.1");
	assert.equal(preferWanted(ix, "board-a", {}, "v0.16.1")?.release.tag, "v0.16.1");
});

test("unknown, malformed, or no image for the radio: no preference (the normal page)", () => {
	assert.equal(wantedVersion("?version=../../../etc/passwd"), "");
	assert.equal(findRelease(ix, "v9.9.9"), null);
	assert.equal(preferWanted(ix, "board-b", {}, "v0.16.1"), null, "board-b has no v0.16.1 image");
	assert.deepEqual(forRadio(ix, "board-b").map((e) => e.release.tag), ["v0.15.9"], "default stays the full release");
	assert.equal(showTests(ix, "board-b"), false);
});

// Specified: a link to a version that does not exist or was pulled from the index is the normal update page —
// current full release selected, no error, no empty selector (never another test build in its place)
test("a missing or pulled version falls back to the current full release", () => {
	const want = wantedVersion("?version=v0.16.0");	// shape ok; absent from a trimmed index below
	assert.equal(want, "v0.16.0");
	const trimmed = parseIndex({ format: "release-index/1", releases: [
		{ tag: "v0.16.1", name: "v0.16.1", prerelease: true, published: "2026-12-17", images: [img("board-a")] },
		{ tag: "v0.15.9", name: "v0.15.9", prerelease: false, published: "2026-12-10", images: [img("board-a")] },
	] });
	assert.equal(findRelease(trimmed, want), null, "pulled: not in the index");
	assert.equal(preferWanted(trimmed, "board-a", {}, want), null);
	const list = forRadio(trimmed, "board-a", {}, { tests: false });
	assert.deepEqual(list.map((e) => e.release.tag), ["v0.15.9"]);
	assert.equal(list[0]?.release.tag, "v0.15.9", "selector has the current full release");
	assert.equal(list.length > 0, true, "selector is not empty");
	assert.equal(showTests(trimmed, "board-a", {}, false), false, "test builds stay hidden");
});

test("preferWanted never invents a release from the query string", () => {
	assert.equal(preferWanted(ix, "board-a", {}, "<img onerror=1>"), null);
	assert.equal(preferWanted(ix, "board-a", {}, "v0.16.1").release.name, "v0.16.1");
});

// When the linked build has no image for the chosen options, the current full release wins — not a newer test build
test("options without the linked image fall back to the current full release, not another test build", () => {
	assert.equal(preferWanted(ix, "board-a", { POWER: "10w" }, "v0.16.1"), null);
	const withTests = forRadio(ix, "board-a", { POWER: "10w" }, { tests: true });
	assert.deepEqual(withTests.map((e) => e.release.tag), ["v0.16.0", "v0.15.9"]);
	const fallback = withTests.find((e) => !e.release.prerelease);
	assert.equal(fallback?.release.tag, "v0.15.9");
});

// app.js: release pages use WANT, not the build-service VERSION_REF, for ?version=
test("a release page keeps ?version= out of the build-service session and applies preferWanted", () => {
	const app = readFileSync(new URL("../static/js/flasher/app.js", import.meta.url), "utf8");
	assert.match(app, /const WANT = RELEASES && !TEST \? rel\.wantedVersion\(location\.search\) : ""/);
	assert.match(app, /if \(RELEASES\) return null;/);
	assert.match(app, /const prefer = !offer && WANT \? rel\.preferWanted\(/);
	assert.match(app, /if \(prefer && S\.wantShown !== WANT\) \{ S\.showTests = true; S\.wantShown = WANT; \}/);
	assert.match(app, /rel\.showTests\(ix, S\.board\.id, opts, !!S\.showTests, variant\)/);
	assert.doesNotMatch(app, /showTests\(ix, S\.board\.id, opts, !!S\.showTests \|\| !!prefer/);
	assert.match(app, /if \(!S\.pick && WANT && !prefer\) S\.pick = list\.find\(\(e\) => !e\.release\.prerelease\)/);
	assert.match(app, /function wantBanner\(/);
	const versionInit = app.slice(app.indexOf("const VERSION_STORE"), app.indexOf("const versionShort"));
	assert.match(versionInit, /if \(RELEASES\) return null;/);
	assert.ok(versionInit.indexOf("if (RELEASES) return null;") < versionInit.indexOf("sessionStorage.setItem"),
		"RELEASES path must not write VERSION_STORE from ?version=");
});

// (1) banner names the linked version only while that release is selected or loaded — not after a manual pick
test("wantBanner hides when the selected or loaded release is not the linked version", () => {
	const app = readFileSync(new URL("../static/js/flasher/app.js", import.meta.url), "utf8");
	const banner = app.slice(app.indexOf("function wantBanner("), app.indexOf("function testOffer("));
	assert.match(banner, /const selected = S\.firmware\?\.tag \|\| S\.pick\?\.release\?\.tag/);
	assert.match(banner, /if \(selected && selected !== named\.tag\) return null/);
});

// (2) append never stringifies a null banner into the page
test("render filters a null wantBanner so the page never shows the word null", () => {
	const app = readFileSync(new URL("../static/js/flasher/app.js", import.meta.url), "utf8");
	assert.match(app, /host\.append\(\.\.\.\[wantBanner\(\)\]\.filter\(Boolean\)\)/);
	assert.doesNotMatch(app, /host\.append\(wantBanner\(\)\)/);
});

// (3) showTests is opened once for the link; the checkbox is not forced every redraw
test("showTests is set once when the link applies and stays under the checkbox", () => {
	const app = readFileSync(new URL("../static/js/flasher/app.js", import.meta.url), "utf8");
	const pick = app.slice(app.indexOf("function releasePick("), app.indexOf("function releaseBuildView("));
	assert.match(pick, /S\.wantShown !== WANT/);
	assert.doesNotMatch(pick, /if \(prefer\) S\.showTests = true;/);
	assert.match(pick, /onchange: \(ev\) => \{ S\.showTests = ev\.target\.checked; S\.pick = null; draw\(\); \}/);
});
