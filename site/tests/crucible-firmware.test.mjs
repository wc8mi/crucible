// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Firmware releases page (site/crucible/firmware-model.js) and the installer's version link
// (site/static/js/flasher/releasepin.js): an exact selection, the stable default, test releases only on request,
// versions by number (a local package has no date), and every unknown, malformed or incompatible choice refused
// with no other version in its place.
import { test } from "node:test";
import assert from "node:assert/strict";
import { parseIndex } from "../static/js/flasher/releases.js";
import { byVersion, featureChange, installHref, parseState, radioList, resolve, stateQuery, versionKey } from "../crucible/firmware-model.js";
import { pinMatch, readPin, withoutPin } from "../static/js/flasher/releasepin.js";

const img = (board, extra = {}) => ({ board, options: {}, image: `x/${board}.bin`, manifest: `x/${board}.json`, git: "abcdef12", git_time: 1, size: 1024, ...extra });
// the live shape: two local packages first (no date, one radio each), then the GitHub releases
const INDEX = parseIndex({ format: "release-index/1", repo: "o/r", releases: [
	{ tag: "v0.15.1", name: "v0.15.1", prerelease: true, published: "", url: "", notes: "", images: [img("za"), img("za", { variant: "hotspot" })] },
	{ tag: "v0.15.2", name: "v0.15.2", prerelease: true, published: "", url: "", notes: "", images: [img("zb"), img("zb", { variant: "hotspot" })] },
	{ tag: "v0.15.0", name: "Crucible v0.15.0", prerelease: true, published: "2026-12-14T05:46:49Z", url: "https://github.com/o/r/releases/tag/v0.15.0",
		notes: "**TESTING**", images: [img("za"), img("zb"), img("zd"), img("zda"), img("zc", { options: { POWER: "5w" } }), img("zc", { options: { POWER: "10w" } })] },
	{ tag: "v0.14.0", name: "Crucible v0.14.0", prerelease: false, published: "2026-12-13T06:12:05Z", url: "https://github.com/o/r/releases/tag/v0.14.0",
		notes: "Crucible v0.14.0.\n\n- one\n- two", images: [img("za"), img("za", { variant: "hotspot" }), img("zb"), img("zd"), img("zda"),
			img("zc", { options: { POWER: "5w" } }), img("zc", { options: { POWER: "10w" } }), img("zc", { options: { POWER: "10w" }, variant: "hotspot" })] },
	{ tag: "v0.13.3", name: "Crucible v0.13.3", prerelease: false, published: "2026-12-12T21:46:53Z", url: "https://github.com/o/r/releases/tag/v0.13.3",
		notes: "", images: [img("za"), img("zb"), img("zd")] },
] });
const POWER = [{ name: "POWER", title: "Power", values: [{ id: "5w", title: "5 W" }, { id: "10w", title: "10 W" }] }];
const RADIOS = radioList({ radios: [
	{ id: "za", name: "Maker A1", maker: "Maker", model: "A1", order: 1, flash: { board: "za", build_options: [] },
		images: [{ id: "hotspot", title: "Hotspot", note: "For a hotspot." }] },
	{ id: "zb", name: "Maker B1", maker: "Maker", model: "B1", order: 2, flash: { board: "zb", build_options: [] } },
	{ id: "zc", name: "Maker C1", maker: "Maker", model: "C1", order: 6, flash: { board: "zc", build_options: POWER },
		images: [{ id: "hotspot", title: "Hotspot", note: "" }] },
	{ id: "zd", name: "Maker D1", maker: "Maker", model: "D1", order: 10, cpu: "GD32F303", flash: { board: "zd", build_options: [] },
		variant_boards: [{ id: "zda", cpu: "AT32F435", flash: { board: "zda", build_options: [] } }], experimental: { note: "In testing." } },
] });
const at = (q) => resolve(parseState(q), RADIOS, INDEX);
const tags = (r) => r.list.map((e) => e.release.tag);

test("versions sort by number, so a local package without a date is not last", () => {
	assert.deepEqual(byVersion(INDEX.releases).map((r) => r.tag), ["v0.15.2", "v0.15.1", "v0.15.0", "v0.14.0", "v0.13.3"]);
	assert.deepEqual(versionKey("v0.10.1"), [0, 10, 1]);
	assert.equal(versionKey("crucible-3ebdbe50-62445a3e-261127-1"), null);
	assert.deepEqual(byVersion([{ tag: "crucible-a", published: "2026-11-27" }, { tag: "v0.3.0", published: "2026-11-29" }, { tag: "v0.10.0", published: "" }]).map((r) => r.tag),
		["v0.10.0", "v0.3.0", "crucible-a"]);
});

test("the stable default: the newest full release, test releases only on request", () => {
	const r = at("?board=za");
	assert.equal(r.step, "versions");
	assert.deepEqual(tags(r), ["v0.14.0", "v0.13.3"]);
	assert.equal(r.pick.release.tag, "v0.14.0", "never a test release by default");
	assert.equal(r.testsHidden, 2);
	const t = at("?board=za&tests=1");
	assert.deepEqual(tags(t), ["v0.15.1", "v0.15.0", "v0.14.0", "v0.13.3"]);
	assert.equal(t.pick.release.tag, "v0.14.0", "with tests shown the default stays the full release");
});

test("partial board coverage: a release for one radio shows for that radio only", () => {
	assert.deepEqual(tags(at("?board=zb&tests=1")), ["v0.15.2", "v0.15.0", "v0.14.0", "v0.13.3"]);
	assert.ok(!tags(at("?board=zda&tests=1")).includes("v0.15.1"));
	const r = at("?board=zb&v=v0.15.1&tests=1");
	assert.equal(r.pick, null, "no other version in its place");
	assert.equal(r.problems[0].kind, "radio");
});

test("standard and hotspot images are separate lists", () => {
	assert.deepEqual(tags(at("?board=za&image=hotspot&tests=1")), ["v0.15.1", "v0.14.0"]);
	assert.deepEqual(at("?board=za").images, ["full", "hotspot"]);
	const r = at("?board=za&image=hotspot&v=v0.13.3");
	assert.equal(r.problems[0].kind, "image");
	assert.equal(r.pick, null);
	assert.equal(at("?board=zb&image=hotspot").problems[0]?.kind, undefined, "zb has a hotspot image in a test release");
	assert.equal(at("?board=zb&image=hotspot").autoTests, true, "no full release with it: the test releases show, as in the installer");
	assert.equal(at("?board=zd&image=hotspot").problems[0].kind, "image-unknown");
});

test("an option is chosen, never guessed; an option the radio lacks is refused", () => {
	assert.equal(at("?board=zc").step, "options");
	assert.deepEqual(tags(at("?board=zc&POWER=10w")), ["v0.14.0"]);
	assert.deepEqual(tags(at("?board=zc&POWER=10w&image=hotspot")), ["v0.14.0"]);
	assert.deepEqual(tags(at("?board=zc&POWER=5w&image=hotspot")), []);
	assert.equal(at("?board=zc&POWER=50w").problems[0].kind, "option");
	assert.equal(at("?board=za&POWER=10w").problems[0].kind, "option");
});

test("a radio of two builds asks for its hardware version", () => {
	const r = at("?radio=zd");
	assert.equal(r.step, "build");
	assert.equal(r.radio.builds.length, 2);
	assert.equal(at("?radio=za").step, "versions", "one build: no question");
	assert.equal(at("?board=zda").radio.id, "zd");
});

test("unknown, withdrawn, test and malformed versions fail closed", () => {
	const u = at("?board=za&v=v0.15.3");
	assert.equal(u.problems[0].kind, "unknown");
	assert.equal(u.pick, null);
	const t = at("?board=za&v=v0.15.1");
	assert.equal(t.problems[0].kind, "test", "a listed test release needs tests=1");
	assert.equal(t.pick, null);
	assert.equal(at("?board=za&v=v0.15.1&tests=1").pick.release.tag, "v0.15.1");
	for (const q of ["?board=../x", "?board=za&board=zb", "?board=za&v=%3Cscript%3E", "?board=za&tests=yes", "?board=za&image=https://x", "?board=za&src=https://evil/x.bin"])
		assert.equal(at(q).problems[0].kind, "malformed", q);
	assert.equal(at("?board=zz").problems[0].kind, "board");
	assert.equal(at("?radio=zz").problems[0].kind, "board");
});

test("a comparison takes two offered versions only", () => {
	const r = at("?board=za&v=v0.14.0&vs=v0.13.3");
	assert.equal(r.compare.release.tag, "v0.13.3");
	assert.equal(at("?board=za&v=v0.14.0&vs=v0.15.1").problems[0].kind, "test");
	assert.equal(at("?board=za&v=v0.14.0&vs=v0.15.1").compare, null);
	assert.equal(at("?board=za&v=v0.14.0&vs=v0.14.0").compare, null);
	assert.deepEqual(featureChange("A,B,C", "A,C,TX_AGC2"), { on: ["TX_AGC2"], off: ["B"] });
});

test("a link names its version only: the radios that have it", () => {
	const r = at("?v=v0.15.1");
	assert.equal(r.step, "radio");
	assert.equal(r.onlyVersion.tag, "v0.15.1");
	assert.equal(at("?v=v9.9.9").problems[0].kind, "unknown");
});

test("the address round trip is stable and holds the exact selection", () => {
	const q = "?board=zc&POWER=10w&image=hotspot&v=v0.14.0&tests=1";
	assert.equal(stateQuery(parseState(q)), q);
	assert.equal(stateQuery(parseState("?v=v0.14.0&board=za&image=full")), "?board=za&v=v0.14.0");
});

test("the installer link: one version, one board, its options and image; a first install names the radio", () => {
	const radio = RADIOS.find((r) => r.id === "zc");
	const href = installHref("../", radio, { board: "zc", options: { POWER: "10w" }, image: "hotspot" }, "v0.14.0", "install");
	assert.equal(href, "../update.html?release=v0.14.0&board=zc&POWER=10w&image=hotspot#install&radio=zc");
	const pin = readPin(new URL(href, "https://x/a/b").search);
	assert.deepEqual(pin, { tag: "v0.14.0", board: "zc", options: { POWER: "10w" }, image: "hotspot" });
	assert.equal(pinMatch(pin, INDEX, "zc", { POWER: "10w" }, "hotspot").entry.release.tag, "v0.14.0");
	assert.equal(installHref("../", RADIOS[0], { board: "za", options: {}, image: "full" }, "v0.14.0", "update"), "../update.html?release=v0.14.0&board=za");
});

test("the installer refuses a version link that does not fit the radio, and offers no other", () => {
	const pin = readPin("?release=v0.14.0&board=zc&POWER=10w&image=hotspot");
	assert.equal(pinMatch(pin, INDEX, "za", {}, "full").problem, "board");
	assert.equal(pinMatch(pin, INDEX, "zc", { POWER: "5w" }, "hotspot").problem, "options");
	assert.equal(pinMatch(pin, INDEX, "zc", { POWER: "10w" }, "full").problem, "image");
	assert.equal(pinMatch(readPin("?release=v0.15.3&board=za"), INDEX, "za", {}, "full").problem, "unknown", "a version this site does not list");
	assert.equal(pinMatch(readPin("?release=v0.13.3&board=za&image=hotspot"), INDEX, "za", {}, "hotspot").problem, "missing");
	assert.equal(pinMatch(readPin("?release=v0.15.1&board=za"), INDEX, "za", {}, "full").entry.release.tag, "v0.15.1", "a listed test release the visitor chose");
	assert.equal(readPin("?version=abc"), null, "no version link: the normal list");
	assert.equal(readPin("?test=v0.15.1/za"), null, "a test link alone is not a version link");
	for (const q of ["?release=v0.14.0", "?release=../x&board=za", "?release=v0.14.0&board=za&board=zb", "?release=v0.14.0&board=za&image=https://evil",
		"?release=v0.14.0&board=za&url=https://evil/x.bin", "?release=v0.14.0&board=za&test=v0.15.1/za", "?release=v0.14.0&board=za&POWER=<b>"])
		assert.equal(pinMatch(readPin(q), INDEX, "za", {}, "full").problem, "bad", q);
	assert.equal(withoutPin("https://x/update.html?release=v0.14.0&board=zc&POWER=10w&image=hotspot&reporting=0#install&radio=zc"),
		"/update.html?reporting=0#install&radio=zc");
});

test("the page and the installer keep nothing: no storage in either module", async () => {
	const fs = await import("node:fs");
	for (const f of ["site/crucible/firmware-model.js", "site/static/js/flasher/releasepin.js"]) {
		const src = fs.readFileSync(new URL(`../../${f}`, import.meta.url), "utf8");
		assert.ok(!/localStorage|sessionStorage|indexedDB|document\.cookie/.test(src), f);
	}
});
