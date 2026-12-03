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
		{ key: "ur", label: "editor.dstar.ur", type: "text", help: "editor.dstar.ur_help" },
		{ key: "rpt1", label: "editor.dstar.rpt1", type: "text", help: "editor.dstar.rpt_help" },
		{ key: "rpt2", label: "editor.dstar.rpt2", type: "text", help: "editor.dstar.rpt_help" },
	],
	validate(_c, p, problem) {
		if (packField(p?.ur, true) === null) problem.err("ur", "dstar_route");
		else if (!routeOk(p)) problem.err("rpt1", "dstar_route");
	},
};
