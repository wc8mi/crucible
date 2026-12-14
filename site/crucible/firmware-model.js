// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Firmware releases page (firmware/index.html), without the DOM, so the Node tests can run it. It reads the two
// catalogs the site already has: the release index (releases/index.json, release-index/1, parsed by the installer's
// own releases.js) and the radio list (data/radios.json). It adds no catalog of its own.
//
// A selection is exact: a board (one build of a radio: a radio with two hardware versions has two), the radio's build
// options (a power or band) and an image (the standard one, "full", or a crucible.toml [[variants]] image). The address holds it:
//   ?board=<id>[&<OPTION>=<value>...][&image=<id>][&v=<tag>][&vs=<tag>][&tests=1]
// A version in the address that is not offered for that selection fails closed: the page says why and shows no other
// version in its place. A test release (a pre-release of the index) shows only with tests=1. A release the index does
// not hold (a link-only test, a withdrawn or unknown version) is unknown here, never guessed. ?radio=<id> alone names a
// radio of two builds whose hardware version is still to choose.

import { optionsMatch } from "../static/js/flasher/releases.js";

const ID = /^[a-z0-9][a-z0-9_-]{0,31}$/;
const OPTION = /^[A-Z][A-Z0-9_]{0,31}$/;
const VALUE = /^[A-Za-z0-9][A-Za-z0-9_.-]{0,31}$/;
const TAG = /^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/;
const KNOWN = new Set(["radio", "board", "image", "v", "vs", "tests"]);

// A Crucible version's sort key (crucible.py parse_tag: vMAJOR.MINOR.PATCH), or null
export function versionKey(tag) {
	const m = /^v(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)$/.exec(tag || "");
	return m ? [+m[1], +m[2], +m[3]] : null;
}

// Newest first by version, as the compatibility page orders them: a local package has no publication date, so the
// date alone would put a newer version last. A tag that is no version follows the versions, by date, then in the
// index's own order
export function byVersion(releases) {
	return releases.map((r, i) => [r, i]).sort(([a, i], [b, j]) => {
		const x = versionKey(a.tag), y = versionKey(b.tag);
		if (x && y) for (let k = 0; k < 3; k++) if (x[k] !== y[k]) return y[k] - x[k];
		if (!!x !== !!y) return x ? -1 : 1;
		return (b.published || "").localeCompare(a.published || "") || i - j;
	}).map(([r]) => r);
}

// The radios of radios.json, each with its builds (its own board, then each hardware version that takes another
// build), in the order of the front page's list
export function radioList(json) {
	return (json?.radios || []).filter((r) => r && ID.test(r.id) && r.flash?.board)
		.sort((a, b) => (a.order || 0) - (b.order || 0)).map((r) => ({
			id: r.id, name: r.name || r.id, maker: r.maker || "", model: r.model || r.name || r.id, also: r.also || [],
			note: r.experimental?.note || r.paused?.note || "", experimental: !!(r.experimental || r.paused),
			check: r.variant_check || "",
			images: Object.fromEntries((r.images || []).map((i) => [i.id, { title: i.title || i.id, note: i.note || "" }])),
			builds: [{ board: r.flash.board, cpu: r.cpu || "", options: r.flash.build_options || [] },
				...(r.variant_boards || []).map((v) => ({ board: v.id, cpu: v.cpu || "", options: v.flash?.build_options || r.flash.build_options || [] }))],
		}));
}

export function findBoard(radios, board) {
	for (const radio of radios) {
		const build = radio.builds.find((b) => b.board === board);
		if (build) return { radio, build };
	}
	return null;
}

// The address as a selection: {board, options, image, v, vs, tests, bad}. bad names the first part that is not
// well formed (a value of the wrong form, a name given twice, a name the page does not know); such an address
// selects nothing
export function parseState(search) {
	const q = new URLSearchParams(search || "");
	const out = { radio: "", board: "", options: {}, image: "", v: "", vs: "", tests: false, bad: "" };
	const seen = new Set();
	for (const [k, v] of q) {
		if (seen.has(k)) { out.bad ||= k; continue; }
		seen.add(k);
		if (k === "board" || k === "radio") ID.test(v) ? (out[k] = v) : (out.bad ||= k);
		else if (k === "image") ID.test(v) ? (out.image = v) : (out.bad ||= k);
		else if (k === "v" || k === "vs") TAG.test(v) ? (out[k] = v) : (out.bad ||= k);
		else if (k === "tests") v === "1" ? (out.tests = true) : (out.bad ||= k);
		else if (OPTION.test(k) && !KNOWN.has(k)) VALUE.test(v) ? (out.options[k] = v) : (out.bad ||= k);
		else out.bad ||= k;
	}
	return out;
}

// The address of a selection, its parts always in the same order
export function stateQuery(s) {
	const q = new URLSearchParams();
	if (s.board) q.set("board", s.board);
	else if (s.radio) q.set("radio", s.radio);
	for (const k of Object.keys(s.options || {}).sort()) q.set(k, s.options[k]);
	if (s.image && s.image !== "full") q.set("image", s.image);
	if (s.v) q.set("v", s.v);
	if (s.vs) q.set("vs", s.vs);
	if (s.tests) q.set("tests", "1");
	const t = q.toString();
	return t ? `?${t}` : "";
}

// The images a board has in some release of the index: the standard one first
export function imagesOf(index, board) {
	const ids = new Set();
	for (const r of index.releases) for (const i of r.images) if (i.board === board) ids.add(i.variant || "full");
	return ["full", ...[...ids].filter((x) => x !== "full").sort()].filter((x) => ids.has(x) || x === "full");
}

// The releases with an image for exactly this selection, newest first: [{release, image}]. Test releases only with
// tests
export function versionsFor(index, sel, tests = false) {
	const out = [];
	for (const release of byVersion(index.releases)) {
		if (release.prerelease && !tests) continue;
		const image = release.images.find((i) => i.board === sel.board && optionsMatch(i.options, sel.options)
			&& (i.variant || "full") === (sel.image || "full"));
		if (image) out.push({ release, image });
	}
	return out;
}

// Why a version named in the address is not offered for this selection: null when it is
export function versionProblem(index, sel, tag, tests) {
	const release = index.releases.find((r) => r.tag === tag);
	if (!release) return { kind: "unknown", tag };
	const boards = release.images.filter((i) => i.board === sel.board);
	if (!boards.length) return { kind: "radio", tag, release };
	if (!boards.some((i) => optionsMatch(i.options, sel.options))) return { kind: "options", tag, release };
	if (!boards.some((i) => optionsMatch(i.options, sel.options) && (i.variant || "full") === (sel.image || "full")))
		return { kind: "image", tag, release };
	if (release.prerelease && !tests) return { kind: "test", tag, release };
	return null;
}

// The whole page state from the address and the two catalogs:
//   step       "radio" (no radio chosen), "build" (a radio of two builds, its hardware version still to choose),
//              "options" (a build option still to choose), "versions"
//   problems   [{kind, part, ...}]: each reason the address selects less than it asks for; nothing is substituted
//   list       the versions offered, newest first; testsHidden how many test releases the list leaves out
//   pick       the version shown: the one in the address, else the newest full release (never a test release by
//              default); compare the second version in the address, if offered
export function resolve(state, radios, index) {
	const problems = [];
	const out = { step: "radio", problems, radio: null, build: null, sel: null, list: [], testsHidden: 0, images: [],
		pick: null, compare: null, tests: state.tests, autoTests: false };
	if (state.bad) { problems.push({ kind: "malformed", part: state.bad }); return out; }
	if (!state.board) {
		if (state.radio) {
			const radio = radios.find((r) => r.id === state.radio);
			if (!radio) problems.push({ kind: "board", part: "radio", board: state.radio });
			else if (radio.builds.length === 1) state = { ...state, board: radio.builds[0].board };
			else { out.radio = radio; out.step = "build"; }
		}
	}
	if (!state.board) {
		if (state.v || state.vs || state.image || Object.keys(state.options).length) {
			// a version alone (a news post's release): the radios that have it, the radio still to choose
			const r = state.v && index.releases.find((x) => x.tag === state.v);
			if (state.v && !r) problems.push({ kind: "unknown", part: "v", tag: state.v });
			out.onlyVersion = r || null;
		}
		return out;
	}
	const found = findBoard(radios, state.board);
	if (!found) { problems.push({ kind: "board", part: "board", board: state.board }); return out; }
	out.radio = found.radio;
	out.build = found.build;
	// every option of the build, with a value it has; an unknown option or value is refused, a missing one is asked
	const options = {};
	for (const [k, v] of Object.entries(state.options)) {
		const o = found.build.options.find((x) => x.name === k);
		if (!o || !o.values.some((x) => x.id === v)) { problems.push({ kind: "option", part: k, value: v }); return out; }
		options[k] = v;
	}
	out.sel = { board: state.board, options, image: state.image || "full" };
	if (found.build.options.some((o) => !(o.name in options))) { out.step = "options"; return out; }
	out.images = imagesOf(index, state.board);
	if (!out.images.includes(out.sel.image)) { problems.push({ kind: "image-unknown", part: "image", image: out.sel.image }); out.step = "options"; return out; }
	out.step = "versions";
	const full = versionsFor(index, out.sel, false);
	// as the installer: a selection with no full release lists its test releases at once
	out.autoTests = !full.length;
	const tests = state.tests || out.autoTests;
	out.list = versionsFor(index, out.sel, tests);
	out.testsHidden = tests ? 0 : versionsFor(index, out.sel, true).length - full.length;
	const at = (tag) => out.list.find((e) => e.release.tag === tag) || null;
	if (state.v) {
		const p = versionProblem(index, out.sel, state.v, tests);
		if (p) problems.push({ ...p, part: "v" });
		out.pick = p ? null : at(state.v);
	} else {
		out.pick = out.list.find((e) => !e.release.prerelease) || null;
	}
	if (state.vs) {
		const p = versionProblem(index, out.sel, state.vs, tests);
		if (p) problems.push({ ...p, part: "vs" });
		else if (state.vs !== out.pick?.release.tag) out.compare = at(state.vs);
	}
	return out;
}

// The radios that have an image of this release, for a link that names a version only
export function boardsOf(release) {
	return [...new Set(release.images.map((i) => i.board))];
}

// The installer's address for this exact image (releasepin.js reads it): update.html with the version, the board,
// its options and the image. task "install" opens a first install of the radio (#install&radio=<radio>), else the
// update. The installer still reads the radio, asks for the terms and every confirmation, and writes nothing on its own
export function installHref(root, radio, sel, tag, task) {
	const q = new URLSearchParams({ release: tag, board: sel.board });
	for (const k of Object.keys(sel.options).sort()) q.set(k, sel.options[k]);
	if (sel.image && sel.image !== "full") q.set("image", sel.image);
	return `${root}update.html?${q}` + (task === "install" ? `#install&radio=${radio.id}` : "");
}

// The features (manifest "features", the build's switches) that one version has and the other has not
export function featureChange(older, newer) {
	const a = new Set(String(older || "").split(",").filter(Boolean)), b = new Set(String(newer || "").split(",").filter(Boolean));
	return { on: [...b].filter((x) => !a.has(x)).sort(), off: [...a].filter((x) => !b.has(x)).sort() };
}

// A date as the page shows it (UTC, day month year), or "" for none
export function dayOf(iso) {
	const d = iso ? new Date(iso) : null;
	if (!d || Number.isNaN(d.getTime())) return "";
	return d.toLocaleDateString("en-GB", { day: "numeric", month: "short", year: "numeric", timeZone: "UTC" });
}
