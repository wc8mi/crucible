// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A version chosen before the radio is connected: the Firmware releases page sends the visitor to
//   update.html?release=<tag>&board=<board>[&<OPTION>=<value>...][&image=<variant>]
// and the release list then offers that one image of that one release, or nothing. The address names a release of the
// page's own index (releases/index.json) and never a file: the image comes from the index, as for any release. Every
// other step stays as it is (the radio read, the image choice and its confirmation, the older-version confirmation,
// the write's own checks). A version that is not in the index, or is not for the connected radio, its options or the
// image picked, stops the install with the reason. Nothing is stored: leaving the link removes it from the address.
// No DOM, so the Node tests can use it.

import { optionsMatch } from "./releases.js";

const ID = /^[a-z0-9][a-z0-9_-]{0,31}$/;
const OPTION = /^[A-Z][A-Z0-9_]{0,31}$/;
const VALUE = /^[A-Za-z0-9][A-Za-z0-9_.-]{0,31}$/;
const TAG = /^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$/;
// the other parts an installer address may carry (reporting, a build version link, a serial read mode, a test
// link); a test link and a version link are two choices of version, so the two together stop
const OTHER = new Set(["reporting", "version", "serialread", "test"]);

// null without ?release=; else {tag, board, options, image} or {bad: <part>}
export function readPin(search) {
	const q = new URLSearchParams(search || "");
	if (!q.has("release")) return null;
	const pin = { tag: "", board: "", options: {}, image: "full" };
	const seen = new Set();
	for (const [k, v] of q) {
		if (seen.has(k)) return { bad: k };
		seen.add(k);
		if (k === "release") { if (!TAG.test(v)) return { bad: k }; pin.tag = v; }
		else if (k === "board") { if (!ID.test(v)) return { bad: k }; pin.board = v; }
		else if (k === "image") { if (!ID.test(v)) return { bad: k }; pin.image = v; }
		else if (k === "test") return { bad: k };
		else if (OTHER.has(k)) continue;
		else if (OPTION.test(k)) { if (!VALUE.test(v)) return { bad: k }; pin.options[k] = v; }
		else return { bad: k };
	}
	if (!pin.board) return { bad: "board" };
	return pin;
}

// The pinned release's image for the radio as it is now: {entry: {release, image}} or {problem, ...}. problem:
//   bad      the address is malformed           unknown  the index has no such release (withdrawn, never listed)
//   board    the radio is another build          options  the radio's options differ from the link's
//   image    the image picked is not the link's  missing  the release has no image for this exact selection
export function pinMatch(pin, index, board, options = {}, image = "full") {
	if (!pin) return null;
	if (pin.bad) return { problem: "bad", part: pin.bad };
	const release = index.releases.find((r) => r.tag === pin.tag);
	if (!release) return { problem: "unknown", tag: pin.tag };
	if (board !== pin.board) return { problem: "board", tag: pin.tag, want: pin.board, got: board };
	if (!optionsMatch(pin.options, options || {})) return { problem: "options", tag: pin.tag, want: pin.options, got: options || {} };
	if ((image || "full") !== pin.image) return { problem: "image", tag: pin.tag, want: pin.image, got: image || "full" };
	const img = release.images.find((i) => i.board === board && optionsMatch(i.options, options || {}) && (i.variant || "full") === pin.image);
	if (!img) return { problem: "missing", tag: pin.tag };
	return { entry: { release, image: img } };
}

// The address without the version link's parts, so the normal list comes back
export function withoutPin(href) {
	const u = new URL(href);
	const pin = readPin(u.search);
	for (const k of ["release", "board", "image", ...Object.keys(pin?.options || {})]) u.searchParams.delete(k);
	for (const k of [...u.searchParams.keys()]) if (OPTION.test(k)) u.searchParams.delete(k);
	return u.pathname + u.search + u.hash;
}
