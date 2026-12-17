// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Soft version links on a page of releases (update.html?version=v0.16.1): preselect a listed release and show test
// builds for the visit. Distinct from pinned ?test= links and from RadioFoundry's build-service ?version=.
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { wantedVersion, findRelease, preferWanted, parseIndex, forRadio, showTests } from "../static/js/flasher/releases.js";

const img = (board) => ({ board, options: {}, git: "abc", git_time: 1, size: 1,
	image: `releases/t/${board}.bin`, manifest: `releases/t/${board}.json` });
const ix = parseIndex({ format: "release-index/1", releases: [
	{ tag: "v0.16.1", name: "v0.16.1", prerelease: true, published: "2026-12-17", images: [img("dm32")] },
	{ tag: "v0.15.9", name: "v0.15.9", prerelease: false, published: "2026-12-10", images: [img("dm32"), img("dm1701")] },
] });

test("a version link names a listed release with or without a leading v", () => {
	assert.equal(wantedVersion("?version=0.16.1"), "v0.16.1");
	assert.equal(findRelease(ix, wantedVersion("?version=0.16.1"))?.tag, "v0.16.1");
	assert.equal(preferWanted(ix, "dm32", {}, "v0.16.1")?.release.tag, "v0.16.1");
});

test("unknown, malformed, or no image for the radio: no preference (the normal page)", () => {
	assert.equal(wantedVersion("?version=../../../etc/passwd"), "");
	assert.equal(findRelease(ix, "v9.9.9"), null);
	assert.equal(preferWanted(ix, "dm1701", {}, "v0.16.1"), null, "dm1701 has no v0.16.1 image");
	assert.deepEqual(forRadio(ix, "dm1701").map((e) => e.release.tag), ["v0.15.9"], "default stays the full release");
	assert.equal(showTests(ix, "dm1701"), false);
});

// Specified: a link to a version that does not exist or was pulled from the index is the normal update page —
// current full release selected, no error, no empty selector (never another test build in its place)
test("a missing or pulled version falls back to the current full release", () => {
	const want = wantedVersion("?version=v0.16.0");	// once published, now absent from this index
	assert.equal(want, "v0.16.0");
	assert.equal(findRelease(ix, want), null, "pulled: not in the index");
	assert.equal(preferWanted(ix, "dm32", {}, want), null);
	const list = forRadio(ix, "dm32", {}, { tests: !!preferWanted(ix, "dm32", {}, want) });
	assert.deepEqual(list.map((e) => e.release.tag), ["v0.15.9"]);
	assert.equal(list[0]?.release.tag, "v0.15.9", "selector has the current full release");
	assert.equal(list.length > 0, true, "selector is not empty");
	assert.equal(showTests(ix, "dm32", {}, false), false, "test builds stay hidden");
	// app.js: prefer null → normal showTests/list/pick; no STOP banner for soft links
	const app = readFileSync(new URL("../static/js/flasher/app.js", import.meta.url), "utf8");
	const pick = app.slice(app.indexOf("function releasePick("), app.indexOf("function releaseBuildView("));
	assert.match(pick, /const prefer = !offer && WANT \? rel\.preferWanted\(/);
	assert.match(pick, /S\.pick \|\|= list\[0\] \|\| null/);
	assert.doesNotMatch(pick, /prefer.*stop|stop.*prefer/);
});

test("preferWanted never invents a release from the query string", () => {
	assert.equal(preferWanted(ix, "dm32", {}, "<img onerror=1>"), null);
	assert.equal(preferWanted(ix, "dm32", {}, "v0.16.1").release.name, "v0.16.1");
});

// app.js: release pages use WANT, not the build-service VERSION_REF, for ?version=
test("a release page keeps ?version= out of the build-service session and applies preferWanted", () => {
	const app = readFileSync(new URL("../static/js/flasher/app.js", import.meta.url), "utf8");
	assert.match(app, /const WANT = RELEASES && !TEST \? rel\.wantedVersion\(location\.search\) : ""/);
	assert.match(app, /if \(RELEASES\) return null;/);
	assert.match(app, /const prefer = !offer && WANT \? rel\.preferWanted\(/);
	assert.match(app, /if \(prefer\) S\.showTests = true;/);
	assert.match(app, /if \(prefer && !S\.pick\) S\.pick = list\.find/);
	assert.match(app, /function wantBanner\(/);
	const versionInit = app.slice(app.indexOf("const VERSION_STORE"), app.indexOf("const versionShort"));
	assert.match(versionInit, /if \(RELEASES\) return null;/);
	assert.ok(versionInit.indexOf("if (RELEASES) return null;") < versionInit.indexOf("sessionStorage.setItem"),
		"RELEASES path must not write VERSION_STORE from ?version=");
});
