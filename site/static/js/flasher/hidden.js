// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Crucible's hidden radios (crucible.toml [[hidden]], radios.json "hidden"): radios Crucible packages but never lists.
// Each rides on a listed radio (hidden.under): when the radio connected for that one turns out to be a hidden one
// (c7000ui.js, before anything is written), the install goes on with the hidden radio's image. Which image: the one
// from the release the user picked, else from the newest release that has one (a full release before a test
// release), else none, and the install stops. No DOM, so the Node tests can use it.
import { optionsMatch } from "./releases.js";

// The hidden radio under the picked one that a check found: by its board (the loader ID's model), or by a debug link
// board= name. fb: flash-boards.json. Null for none
export function hiddenUnder(hidden, picked, fb, { board = null, name = null } = {}) {
	return (hidden || []).find((r) => r.hidden?.under === picked?.id
		&& (board ? r.flash.board === board : !!name && !!fb.boards[r.flash.board]?.debuglink_names.includes(name))) || null;
}

// The release and image for a hidden radio: {release, image, same} (same: the release is the one picked, tag), or
// {stop: "none"} when no release has an image for it, {stop: "options"} when none has one for the options chosen.
// options: the build options chosen for the picked radio; the ones the hidden radio has must match, and an option
// only it has is taken from its one image in a release (two or more: the page can't tell which, so that release
// doesn't fit)
export function hiddenRelease(index, radio, { tag = null, options = {} } = {}) {
	const board = radio.flash.board;
	const names = new Set((radio.flash.build_options || []).map((o) => o.name));
	const want = Object.fromEntries(Object.entries(options || {}).filter(([k]) => names.has(k)));
	const fit = (rel) => {
		const mine = rel.images.filter((i) => i.board === board);
		const exact = mine.find((i) => optionsMatch(i.options, want));
		if (exact) return exact;
		const near = mine.filter((i) => Object.entries(want).every(([k, v]) => i.options?.[k] === v));
		return near.length === 1 ? near[0] : null;
	};
	const has = (index?.releases || []).filter((r) => r.images.some((i) => i.board === board));
	if (!has.length) return { stop: "none" };
	const picked = has.find((r) => r.tag === tag);
	const order = [picked, ...has.filter((r) => !r.prerelease), ...has.filter((r) => r.prerelease)].filter(Boolean);
	for (const release of order) {
		const image = fit(release);
		if (image) return { release, image, same: release === picked };
	}
	return { stop: "options" };
}

// The chosen image's options in words ("Band: VHF"), from the hidden radio's build options; "" for none
export function optionWords(radio, options) {
	return Object.entries(options || {}).map(([k, v]) => {
		const o = (radio.flash.build_options || []).find((x) => x.name === k);
		return `${o?.title || k}: ${o?.values.find((x) => x.id === v)?.title || v}`;
	}).join(", ");
}
