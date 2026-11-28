// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The M17 mode module of the Codeplug Editor (docs/spec/m17-codeplug.md): kind 7 on the channel-mode layer
// (channelmodes.js). Bytes to fields and back, the fields the pages show, as data, and the radio-wide source callsign
// record. Text reads as the firmware reads it (core/m17/m17_codeplug.c): up to the first NUL, trailing spaces dropped,
// lower case as upper case, and a field with a character outside the M17 address alphabet as unset.

import { u8, grow } from "./modebytes.js";

export const CAN_MAX = 15, DEST_LEN = 9, CALL_LEN = 9;
const HEAR_ANY = 0x10, CAN_MASK = 0x0F;
// The base-40 address alphabet (m17.md 3): a destination may hold all of it, a callsign not '.' or space
export const DEST_RE = /^[0-9A-Z \-/.]*$/;
export const CALL_RE = /^[0-9A-Z\-/]*$/;

// A stored text field of n bytes as the radio reads it; "" when any character is outside re
function textGet(b, from, n, re) {
	let s = "";
	for (let i = from; i < from + n && b && i < b.length && b[i] !== 0; i++) s += String.fromCharCode(b[i]);
	s = s.replace(/ +$/, "").toUpperCase();
	return re.test(s) ? s : "";
}

// Byte 0: the CAN in bits 0-3, hear every CAN in bit 4, bits 5-7 reserved. Bytes 1-9: the destination, nine ASCII
// characters padded with spaces; blank or ALL is broadcast
export function decodeChan(b) {
	const b0 = u8(b, 0);
	const dest = textGet(b, 1, DEST_LEN, DEST_RE);
	return { can: b0 & CAN_MASK, hearAny: !!(b0 & HEAR_ANY), dest: dest === "ALL" ? "" : dest };
}

// The reserved bits of byte 0 stay as read, as grow keeps the bytes past the block
export function encodeChan(p, prev = null) {
	const v = grow(prev, 1 + DEST_LEN);
	const can = p.can >= 0 && p.can <= CAN_MAX ? p.can : 0;
	v[0] = (prev && prev.length ? prev[0] & ~(CAN_MASK | HEAR_ANY) & 0xFF : 0) | can | (p.hearAny ? HEAR_ANY : 0);
	const dest = String(p.dest ?? "").trim().toUpperCase();
	for (let i = 0; i < DEST_LEN; i++) v[1 + i] = i < dest.length ? dest.charCodeAt(i) : 0x20;
	return v;
}

// --- The radio-wide record (2): the source callsign, "" = unset (the YSF record's, else the radio name's) ---

export function decodeRadio(b) {
	return { callsign: textGet(b, 0, CALL_LEN, CALL_RE) };
}

export function encodeRadio(s, prev = null) {
	const call = String(s.callsign ?? "").trim().toUpperCase();
	if (!call) return null;
	const v = grow(prev, CALL_LEN);
	v.fill(0, 0, CALL_LEN);
	for (let i = 0; i < call.length && i < CALL_LEN; i++) v[i] = call.charCodeAt(i);
	return v;
}

export const m17Kind = {
	id: 7,
	feature: "M17",
	systemType: null,
	contacts: false,
	ownFreqs: true,
	defaultTx: true,
	recordFields: [],
	flags: {},
	newParams: () => ({ can: 0, hearAny: false, dest: "" }),
	decode: decodeChan,
	encode: encodeChan,
	fields: () => [
		{ key: "can", label: "editor.m17.can", type: "int", min: 0, max: CAN_MAX, blank: 0 },
		{ key: "hearAny", label: "editor.m17.hear_any", type: "bool", help: "editor.m17.hear_any_help" },
		// typed in lower case reads as upper case; blank is broadcast
		{ key: "dest", label: "editor.m17.dest", type: "text", upper: true, maxLength: DEST_LEN, pattern: DEST_RE,
			error: "editor.m17.dest_bad", help: "editor.m17.dest_help" },
	],
	validate(c, p, problem) {
		if (!p) return;
		if (!(Number.isInteger(p.can) && p.can >= 0 && p.can <= CAN_MAX)) problem.err("can", "range", { min: 0, max: CAN_MAX });
		const dest = String(p.dest ?? "");
		if (dest.length > DEST_LEN || !DEST_RE.test(dest)) problem.err("dest", "m17_dest", { max: DEST_LEN });
	},
	settings: {
		key: "m17",
		decode: decodeRadio,
		encode: encodeRadio,
		fields: [{ key: "callsign", label: "editor.m17.callsign", type: "text", upper: true, maxLength: CALL_LEN, pattern: CALL_RE,
			error: "editor.m17.callsign_bad", help: "editor.m17.callsign_help" }],
		validate(s, problem) {
			const call = String(s?.callsign ?? "").trim().toUpperCase();
			if (call.length > CALL_LEN || !CALL_RE.test(call)) problem.err("callsign", "m17_callsign", { max: CALL_LEN });
		},
	},
};
