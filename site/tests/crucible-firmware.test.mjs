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
	{ tag: "v0.15.1", name: "v0.15.1", prerelease: true, published: "", url: "", notes: "", images: [img("dm32"), img("dm32", { variant: "hotspot" })] },
	{ tag: "v0.15.2", name: "v0.15.2", prerelease: true, published: "", url: "", notes: "", images: [img("dm1701"), img("dm1701", { variant: "hotspot" })] },
	{ tag: "v0.15.0", name: "Crucible v0.15.0", prerelease: true, published: "2026-12-14T05:46:49Z", url: "https://github.com/o/r/releases/tag/v0.15.0",
		notes: "**TESTING**", images: [img("dm32"), img("dm1701"), img("d578uv"), img("d578uva"), img("mduv380", { options: { POWER: "5w" } }), img("mduv380", { options: { POWER: "10w" } })] },
	{ tag: "v0.14.0", name: "Crucible v0.14.0", prerelease: false, published: "2026-12-13T06:12:05Z", url: "https://github.com/o/r/releases/tag/v0.14.0",
		notes: "Crucible v0.14.0.\n\n- one\n- two", images: [img("dm32"), img("dm32", { variant: "hotspot" }), img("dm1701"), img("d578uv"), img("d578uva"),
			img("mduv380", { options: { POWER: "5w" } }), img("mduv380", { options: { POWER: "10w" } }), img("mduv380", { options: { POWER: "10w" }, variant: "hotspot" })] },
	{ tag: "v0.13.3", name: "Crucible v0.13.3", prerelease: false, published: "2026-12-12T21:46:53Z", url: "https://github.com/o/r/releases/tag/v0.13.3",
		notes: "", images: [img("dm32"), img("dm1701"), img("d578uv")] },
] });
const POWER = [{ name: "POWER", title: "Power", values: [{ id: "5w", title: "5 W" }, { id: "10w", title: "10 W" }] }];
const RADIOS = radioList({ radios: [
	{ id: "dm32", name: "Baofeng DM-32UV", maker: "Baofeng", model: "DM-32UV", order: 1, flash: { board: "dm32", build_options: [] },
		images: [{ id: "hotspot", title: "Hotspot", note: "For a hotspot." }] },
	{ id: "dm1701", name: "Baofeng DM-1701", maker: "Baofeng", model: "DM-1701", order: 2, flash: { board: "dm1701", build_options: [] } },
	{ id: "mduv380", name: "TYT MD-UV380", maker: "TYT", model: "MD-UV380", order: 6, flash: { board: "mduv380", build_options: POWER },
		images: [{ id: "hotspot", title: "Hotspot", note: "" }] },
	{ id: "d578uv", name: "AnyTone AT-D578UV", maker: "AnyTone", model: "AT-D578UV", order: 10, cpu: "GD32F303", flash: { board: "d578uv", build_options: [] },
		variant_boards: [{ id: "d578uva", cpu: "AT32F435", flash: { board: "d578uva", build_options: [] } }], experimental: { note: "In testing." } },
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
	const r = at("?board=dm32");
	assert.equal(r.step, "versions");
	assert.deepEqual(tags(r), ["v0.14.0", "v0.13.3"]);
	assert.equal(r.pick.release.tag, "v0.14.0", "never a test release by default");
	assert.equal(r.testsHidden, 2);
	const t = at("?board=dm32&tests=1");
	assert.deepEqual(tags(t), ["v0.15.1", "v0.15.0", "v0.14.0", "v0.13.3"]);
	assert.equal(t.pick.release.tag, "v0.14.0", "with tests shown the default stays the full release");
});

test("partial board coverage: a release for one radio shows for that radio only", () => {
	assert.deepEqual(tags(at("?board=dm1701&tests=1")), ["v0.15.2", "v0.15.0", "v0.14.0", "v0.13.3"]);
	assert.ok(!tags(at("?board=d578uva&tests=1")).includes("v0.15.1"));
	const r = at("?board=dm1701&v=v0.15.1&tests=1");
	assert.equal(r.pick, null, "no other version in its place");
	assert.equal(r.problems[0].kind, "radio");
});

test("standard and hotspot images are separate lists", () => {
	assert.deepEqual(tags(at("?board=dm32&image=hotspot&tests=1")), ["v0.15.1", "v0.14.0"]);
	assert.deepEqual(at("?board=dm32").images, ["full", "hotspot"]);
	const r = at("?board=dm32&image=hotspot&v=v0.13.3");
	assert.equal(r.problems[0].kind, "image");
	assert.equal(r.pick, null);
	assert.equal(at("?board=dm1701&image=hotspot").problems[0]?.kind, undefined, "dm1701 has a hotspot image in a test release");
	assert.equal(at("?board=dm1701&image=hotspot").autoTests, true, "no full release with it: the test releases show, as in the installer");
	assert.equal(at("?board=d578uv&image=hotspot").problems[0].kind, "image-unknown");
});

test("an option is chosen, never guessed; an option the radio lacks is refused", () => {
	assert.equal(at("?board=mduv380").step, "options");
	assert.deepEqual(tags(at("?board=mduv380&POWER=10w")), ["v0.14.0"]);
	assert.deepEqual(tags(at("?board=mduv380&POWER=10w&image=hotspot")), ["v0.14.0"]);
	assert.deepEqual(tags(at("?board=mduv380&POWER=5w&image=hotspot")), []);
	assert.equal(at("?board=mduv380&POWER=50w").problems[0].kind, "option");
	assert.equal(at("?board=dm32&POWER=10w").problems[0].kind, "option");
});

test("a radio of two builds asks for its hardware version", () => {
	const r = at("?radio=d578uv");
	assert.equal(r.step, "build");
	assert.equal(r.radio.builds.length, 2);
	assert.equal(at("?radio=dm32").step, "versions", "one build: no question");
	assert.equal(at("?board=d578uva").radio.id, "d578uv");
});

test("unknown, withdrawn, test and malformed versions fail closed", () => {
	const u = at("?board=dm32&v=v0.15.3");
	assert.equal(u.problems[0].kind, "unknown");
	assert.equal(u.pick, null);
	const t = at("?board=dm32&v=v0.15.1");
	assert.equal(t.problems[0].kind, "test", "a listed test release needs tests=1");
	assert.equal(t.pick, null);
	assert.equal(at("?board=dm32&v=v0.15.1&tests=1").pick.release.tag, "v0.15.1");
	for (const q of ["?board=../x", "?board=dm32&board=dm1701", "?board=dm32&v=%3Cscript%3E", "?board=dm32&tests=yes", "?board=dm32&image=https://x", "?board=dm32&src=https://evil/x.bin"])
		assert.equal(at(q).problems[0].kind, "malformed", q);
	assert.equal(at("?board=zz").problems[0].kind, "board");
	assert.equal(at("?radio=zz").problems[0].kind, "board");
});

test("a comparison takes two offered versions only", () => {
	const r = at("?board=dm32&v=v0.14.0&vs=v0.13.3");
	assert.equal(r.compare.release.tag, "v0.13.3");
	assert.equal(at("?board=dm32&v=v0.14.0&vs=v0.15.1").problems[0].kind, "test");
	assert.equal(at("?board=dm32&v=v0.14.0&vs=v0.15.1").compare, null);
	assert.equal(at("?board=dm32&v=v0.14.0&vs=v0.14.0").compare, null);
	assert.deepEqual(featureChange("A,B,C", "A,C,TX_AGC2"), { on: ["TX_AGC2"], off: ["B"] });
});

test("a link names its version only: the radios that have it", () => {
	const r = at("?v=v0.15.1");
	assert.equal(r.step, "radio");
	assert.equal(r.onlyVersion.tag, "v0.15.1");
	assert.equal(at("?v=v9.9.9").problems[0].kind, "unknown");
});

test("the address round trip is stable and holds the exact selection", () => {
	const q = "?board=mduv380&POWER=10w&image=hotspot&v=v0.14.0&tests=1";
	assert.equal(stateQuery(parseState(q)), q);
	assert.equal(stateQuery(parseState("?v=v0.14.0&board=dm32&image=full")), "?board=dm32&v=v0.14.0");
});

test("the installer link: one version, one board, its options and image; a first install names the radio", () => {
	const radio = RADIOS.find((r) => r.id === "mduv380");
	const href = installHref("../", radio, { board: "mduv380", options: { POWER: "10w" }, image: "hotspot" }, "v0.14.0", "install");
	assert.equal(href, "../update.html?release=v0.14.0&board=mduv380&POWER=10w&image=hotspot#install&radio=mduv380");
	const pin = readPin(new URL(href, "https://x/a/b").search);
	assert.deepEqual(pin, { tag: "v0.14.0", board: "mduv380", options: { POWER: "10w" }, image: "hotspot" });
	assert.equal(pinMatch(pin, INDEX, "mduv380", { POWER: "10w" }, "hotspot").entry.release.tag, "v0.14.0");
	assert.equal(installHref("../", RADIOS[0], { board: "dm32", options: {}, image: "full" }, "v0.14.0", "update"), "../update.html?release=v0.14.0&board=dm32");
});

test("the installer refuses a version link that does not fit the radio, and offers no other", () => {
	const pin = readPin("?release=v0.14.0&board=mduv380&POWER=10w&image=hotspot");
	assert.equal(pinMatch(pin, INDEX, "dm32", {}, "full").problem, "board");
	assert.equal(pinMatch(pin, INDEX, "mduv380", { POWER: "5w" }, "hotspot").problem, "options");
	assert.equal(pinMatch(pin, INDEX, "mduv380", { POWER: "10w" }, "full").problem, "image");
	assert.equal(pinMatch(readPin("?release=v0.15.3&board=dm32"), INDEX, "dm32", {}, "full").problem, "unknown", "a version this site does not list");
	assert.equal(pinMatch(readPin("?release=v0.13.3&board=dm32&image=hotspot"), INDEX, "dm32", {}, "hotspot").problem, "missing");
	assert.equal(pinMatch(readPin("?release=v0.15.1&board=dm32"), INDEX, "dm32", {}, "full").entry.release.tag, "v0.15.1", "a listed test release the visitor chose");
	assert.equal(readPin("?version=abc"), null, "no version link: the normal list");
	assert.equal(readPin("?test=v0.15.1/dm32"), null, "a test link alone is not a version link");
	for (const q of ["?release=v0.14.0", "?release=../x&board=dm32", "?release=v0.14.0&board=dm32&board=dm1701", "?release=v0.14.0&board=dm32&image=https://evil",
		"?release=v0.14.0&board=dm32&url=https://evil/x.bin", "?release=v0.14.0&board=dm32&test=v0.15.1/dm32", "?release=v0.14.0&board=dm32&POWER=<b>"])
		assert.equal(pinMatch(readPin(q), INDEX, "dm32", {}, "full").problem, "bad", q);
	assert.equal(withoutPin("https://x/update.html?release=v0.14.0&board=mduv380&POWER=10w&image=hotspot&reporting=0#install&radio=mduv380"),
		"/update.html?reporting=0#install&radio=mduv380");
});

test("the page and the installer keep nothing: no storage in either module", async () => {
	const fs = await import("node:fs");
	for (const f of ["site/crucible/firmware-model.js", "site/static/js/flasher/releasepin.js"]) {
		const src = fs.readFileSync(new URL(`../../${f}`, import.meta.url), "utf8");
		assert.ok(!/localStorage|sessionStorage|indexedDB|document\.cookie/.test(src), f);
	}
});
