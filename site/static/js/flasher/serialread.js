// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// How big a reply the page may ask a radio for over Web Serial: {how: "read" | "escape" | "peek", n, why, bad}.
//
// Chrome on macOS opens the port with PARMRK set and IGNBRK clear, so the Mac's tty keeps every data 0xFF twice in its
// 1,024 slots, and IOSerialBSDClient's unsigned count of the free slots then wraps: from there the tty drops whatever
// the page has not read yet (described in lightplayer's defect write-ups, CREDITS.md). A reply of a few KB of raw
// flash, padding 0xFF and all, arrives over native USB in a few ms: the page always reads it late, and loses a run of
// bytes from it. Without a 0xFF on the wire the driver's count stays exact and it holds the radio back instead.
//
// escape (macOS): the STM32F4 stub from protocol 7 escapes 0xFE and 0xFF (f4stub.js unescaping), so its replies come
// at full size. Everything else (an older stub, the running firmware's codeplug and memory reads, link.js) reads in
// pieces of n bytes.
// peek: pieces of n bytes, one request at a time. 384 bytes are at most 780 slots with a header, under what the tty
// holds with no reader at all, and the page asks for the next piece only once it has this one. Linux and Windows read
// at full size.
//
// search: the page's query; ?serialread=read, escape or peek[:<bytes>] overrides the platform's choice for a test.
// platform: navigator's platform name. bad: an override the page did not understand (the default is used)

export const PIECE_SMALL = 384, PIECE_MAX = 4096;

export function readMode(search = "", platform = "") {
	const q = new URLSearchParams(search).get("serialread");
	const v = q?.trim().toLowerCase() ?? null;
	if (v === "read") return { how: "read", n: PIECE_MAX, why: `?serialread=${q}`, bad: null };
	if (v === "escape") return { how: "escape", n: PIECE_SMALL, why: `?serialread=${q}`, bad: null };
	const m = v && /^peek(?::(\d{1,5}))?$/.exec(v);
	const n = m ? (m[1] ? Number(m[1]) : PIECE_SMALL) : 0;
	if (n >= 1 && n <= PIECE_MAX) return { how: "peek", n, why: `?serialread=${q}`, bad: null };
	const bad = q === null ? null : q;
	return /mac/i.test(platform) ? { how: "escape", n: PIECE_SMALL, why: "macOS", bad } : { how: "read", n: PIECE_MAX, why: "default", bad };
}

// The browser's read mode: its query and platform. Outside a page (the host tests) the default
export function pageReadMode() {
	if (!globalThis.location) return readMode();
	return readMode(location.search, globalThis.navigator?.userAgentData?.platform || globalThis.navigator?.platform || "");
}

// The most bytes one reply may carry where only the stub can escape: null for no limit
export const pieceLimit = (mode) => (mode.how === "read" ? null : mode.n);
