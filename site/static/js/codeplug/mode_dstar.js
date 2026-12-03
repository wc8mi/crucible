// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The D-STAR mode module of the Codeplug Editor (docs/spec/dstar.md 8): kind 9 on the channel-mode layer
// (channelmodes.js). Bytes to fields and back, and the fields the pages show, as data. The block is the one the
// source fork's editor writes (UR, RPT1, RPT2: 8 characters each, space padded), so a channel made in either editor
// reads in the other. D-STAR names its caller and us by callsign: no contacts.

import { grow } from "./modebytes.js";

export const CALL_LEN = 8;
const FIELDS = ["ur", "rpt1", "rpt2"];
const UR_RE = /^[0-9A-Z/ ]{0,8}$/, RPT_RE = /^[0-9A-Z ]{0,8}$/;

// A field as stored: 8 bytes from i, trailing spaces dropped; "" when a character is one the radio can't send
function field(b, i, re) {
	if (!b || b.length < i + CALL_LEN) return "";
	let s = "";
	for (let k = i; k < i + CALL_LEN; k++) s += String.fromCharCode(b[k]);
	s = s.replace(/ +$/, "").toUpperCase();
	return re.test(s) ? s : "";
}

// --- Channel ---

export function decodeChan(b) {
	return { ur: field(b, 0, UR_RE), rpt1: field(b, CALL_LEN, RPT_RE), rpt2: field(b, 2 * CALL_LEN, RPT_RE) };
}

// A field as the radio packs it (dstar_route_pack): a one-letter UR command in the last column, a repeater's module in
// the last column ("N0ABC B" is "N0ABC  B"). Null: one the radio refuses
export function packField(s, ur) {
	const v = String(s ?? "").trim().toUpperCase();
	if (!v) return " ".repeat(CALL_LEN);
	if (v.length > CALL_LEN || !(ur ? UR_RE : RPT_RE).test(v)) return null;
	if (ur) return v.length === 1 && "EIU".includes(v) ? v.padStart(CALL_LEN) : v.padEnd(CALL_LEN);
	const m = /^([0-9A-Z]+)( +([A-Z]))?$/.exec(v);
	if (!m || (m[3] === undefined && v.length < CALL_LEN)) return null;
	const call = m[3] === undefined ? v.slice(0, CALL_LEN - 1) : m[1];
	const module = m[3] ?? v[CALL_LEN - 1];
	if (call.length > CALL_LEN - 1 || module < "A" || module > "Z") return null;
	return call.padEnd(CALL_LEN - 1) + module;
}

export const routeOk = (p) => {
	const r1 = packField(p?.rpt1, false), r2 = packField(p?.rpt2, false), u = packField(p?.ur, true);
	return u !== null && r1 !== null && r2 !== null && (r1.trim() === "") === (r2.trim() === "");
};

// A route the radio would refuse is written blank (simplex, CQ), as the radio reads a field it can't send
export function encodeChan(p, prev = null) {
	const v = grow(prev, 3 * CALL_LEN);
	const ok = routeOk(p);
	FIELDS.forEach((k, n) => {
		const s = ok ? packField(p[k], k === "ur") : " ".repeat(CALL_LEN);
		for (let i = 0; i < CALL_LEN; i++) v[n * CALL_LEN + i] = s.charCodeAt(i);
	});
	return v;
}

// --- The radio-wide record (key 0x0A09, dstar.md 8.2): MY, suffix, the slow-data message, flags ---

export const MY_LEN = 8, SUFFIX_LEN = 4, MSG_LEN = 20;
const MSG_AT = MY_LEN + SUFFIX_LEN, FLAGS_AT = MSG_AT + MSG_LEN, FLAG_DPRS = 0x01;
// What the radio sends (dstar_my_ok and the others): MY has no space inside it, the suffix may, the message is
// printable ASCII
export const MY_RE = /^[0-9A-Z/]{0,8}$/, SUFFIX_RE = /^[0-9A-Z ]{0,4}$/, MSG_RE = /^[ -~]{0,20}$/;

// n bytes from i as the radio reads them: up to a NUL, trailing spaces dropped
function text(b, i, n) {
	let s = "";
	for (let k = i; k < i + n && k < b.length && b[k] !== 0; k++) s += String.fromCharCode(b[k]);
	return s.replace(/ +$/, "");
}
const ok = (s, re) => (re.test(s) ? s : "");

// A record of 20 bytes or fewer is the source fork's: its message alone. A shorter record leaves the rest blank
// and D-PRS off; a field the radio can't send reads blank
export function decodeRadio(b) {
	const out = { my: "", suffix: "", message: "", dprs: false };
	if (!b || !b.length) return out;
	if (b.length <= MSG_LEN) return { ...out, message: ok(text(b, 0, b.length), MSG_RE) };
	out.my = ok(text(b, 0, MY_LEN).toUpperCase(), MY_RE);
	out.suffix = ok(text(b, MY_LEN, SUFFIX_LEN).toUpperCase(), SUFFIX_RE);
	out.message = ok(text(b, MSG_AT, MSG_LEN), MSG_RE);
	out.dprs = b.length > FLAGS_AT && (b[FLAGS_AT] & FLAG_DPRS) !== 0;
	return out;
}

// Space padded, as the radio writes it (dstar_radio_encode), always with the flags byte; the other flag bits stay as
// read. Nothing set and no other flag read: no record (all blank, D-PRS off, the radio's own reading of none)
export function encodeRadio(s, prev = null) {
	const my = String(s.my ?? "").trim().toUpperCase(), suffix = String(s.suffix ?? "").trimEnd().toUpperCase();
	const message = String(s.message ?? "").trimEnd();
	const old = prev && prev.length > FLAGS_AT ? prev[FLAGS_AT] & ~FLAG_DPRS & 0xFF : 0;
	if (!my && !suffix && !message && !s.dprs && !old) return null;
	const v = grow(prev, FLAGS_AT + 1);
	const put = (at, n, str, re) => {
		const w = re.test(str) ? str : "";
		for (let i = 0; i < n; i++) v[at + i] = i < w.length ? w.charCodeAt(i) : 0x20;
	};
	put(0, MY_LEN, my, MY_RE);
	put(MY_LEN, SUFFIX_LEN, suffix, SUFFIX_RE);
	put(MSG_AT, MSG_LEN, message, MSG_RE);
	v[FLAGS_AT] = old | (s.dprs ? FLAG_DPRS : 0);
	return v;
}

// The UR pick list (combo.js): blank is CQCQCQ; the one-letter commands an outside hotspot or repeater takes. A
// reflector link (REF001CL) is typed, as its name and module vary
export const UR_COMMANDS = ["E", "I", "U"];
export function urAccept(s) {
	const v = String(s ?? "").trim().toUpperCase();
	if (v === "CQCQCQ") return "";
	return packField(v, true) === null ? null : v;
}

export const dstarKind = {
	id: 9,
	feature: "DSTAR",
	systemType: null,
	contacts: false,
	ownFreqs: true,
	defaultTx: true,
	recordFields: [],
	flags: {},
	newParams: () => ({ ur: "", rpt1: "", rpt2: "" }),
	decode: decodeChan,
	encode: encodeChan,
	fields: () => [
		{ key: "ur", label: "editor.dstar.ur", type: "text", upper: true, maxLength: CALL_LEN, pattern: UR_RE, error: "editor.problem.dstar_route", help: "editor.dstar.ur_help",
			combo: (t) => ({ values: UR_COMMANDS, accept: urAccept, none: t("editor.dstar.ur_cq"),
				label: (v) => t(`editor.dstar.ur_${v.toLowerCase()}`), use: (v) => t("editor.dstar.ur_use", { ur: v || "CQCQCQ" }), noMatch: t("editor.problem.dstar_route") }) },
		{ key: "rpt1", label: "editor.dstar.rpt1", type: "text", upper: true, help: "editor.dstar.rpt1_help" },
		{ key: "rpt2", label: "editor.dstar.rpt2", type: "text", upper: true, help: "editor.dstar.rpt2_help" },
	],
	validate(_c, p, problem) {
		if (packField(p?.ur, true) === null) problem.err("ur", "dstar_route");
		else if (!routeOk(p)) problem.err("rpt1", "dstar_route");
	},
	settings: {
		key: "dstar",
		decode: decodeRadio,
		encode: encodeRadio,
		fields: [
			{ key: "my", label: "editor.dstar.my", type: "text", upper: true, maxLength: MY_LEN, pattern: MY_RE, error: "editor.problem.dstar_my", help: "editor.dstar.my_help" },
			{ key: "suffix", label: "editor.dstar.suffix", type: "text", upper: true, maxLength: SUFFIX_LEN, pattern: SUFFIX_RE, error: "editor.problem.dstar_suffix", help: "editor.dstar.suffix_help" },
			{ key: "message", label: "editor.dstar.message", type: "text", maxLength: MSG_LEN, pattern: MSG_RE, error: "editor.problem.dstar_message", help: "editor.dstar.message_help" },
			{ key: "dprs", label: "editor.dstar.dprs", type: "bool", help: "editor.dstar.dprs_help" },
		],
		validate(s, problem) {
			if (!MY_RE.test(String(s?.my ?? "").trim().toUpperCase())) problem.err("my", "dstar_my");
			if (!SUFFIX_RE.test(String(s?.suffix ?? "").trimEnd().toUpperCase())) problem.err("suffix", "dstar_suffix");
			if (!MSG_RE.test(String(s?.message ?? "").trimEnd())) problem.err("message", "dstar_message");
		},
	},
};
