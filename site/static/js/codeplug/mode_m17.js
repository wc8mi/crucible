// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The M17 mode module of the Codeplug Editor (docs/spec/m17-codeplug.md): kind 7 on the channel-mode layer
// (channelmodes.js). Bytes to fields and back, and the fields the pages show, as data. M17 names its caller and us
// by callsign: no contacts. The block is the one other M17 firmware writes (m17-codeplug.md), so a channel made in either editor reads in the other.

import { u8, grow } from "./modebytes.js";

export const CAN_MAX = 15, DEST_LEN = 9, CALL_LEN = 9;
const HEAR_ANY = 0x10, CAN_MASK = 0x0F;
// A destination, as the radio's address code takes it (m17_addr_encode; ADR 009 5): a callsign or a reflector and its
// module ("M17-M17 A"), a "#" address of up to 8 more characters, or blank, ALL or @ALL for BROADCAST (m17.md 3)
const BROADCAST = new Set(["", "ALL", "@ALL"]);
export function destOk(s) {
	const v = String(s ?? "").trim().toUpperCase();
	if (BROADCAST.has(v)) return true;
	return /^#[0-9A-Z/. -]{1,8}$/.test(v) || /^[0-9A-Z/. -]{1,9}$/.test(v);
}
const CALL_RE = /^[0-9A-Z/-]{0,9}$/;

// The text of n bytes from i: up to a NUL, trailing spaces dropped, upper case
function text(b, i, n) {
	let s = "";
	for (let k = i; k < i + n && b && k < b.length && b[k] !== 0; k++) s += String.fromCharCode(b[k]);
	return s.replace(/ +$/, "").toUpperCase();
}

// --- Channel (2) ---

// Byte 0: the CAN in bits 0-3, hear every CAN in bit 4 (Crucible's), bits 5-7 reserved. Bytes 1-9: the destination,
// nine ASCII characters padded with spaces; blank or ALL is BROADCAST, read as "". A destination with a character out
// of the set reads as BROADCAST, as the radio reads it
export function decodeChan(b) {
	const b0 = u8(b, 0);
	const dest = text(b, 1, DEST_LEN).trimStart();
	return { can: b0 & CAN_MASK, hearAny: !!(b0 & HEAR_ANY), dest: BROADCAST.has(dest) || !destOk(dest) ? "" : dest };
}

// The reserved bits of byte 0 stay as read, as grow keeps the bytes past the block. BROADCAST is written "ALL", as
// the fork's editor writes it
export function encodeChan(p, prev = null) {
	const v = grow(prev, 1 + DEST_LEN);
	const can = Number.isInteger(p.can) && p.can >= 0 && p.can <= CAN_MAX ? p.can : 0;
	v[0] = (prev && prev.length ? prev[0] & ~(CAN_MASK | HEAR_ANY) & 0xFF : 0) | can | (p.hearAny ? HEAR_ANY : 0);
	const typed = String(p.dest ?? "").trim().toUpperCase();
	const dest = !BROADCAST.has(typed) && destOk(typed) ? typed : "ALL";
	for (let i = 0; i < DEST_LEN; i++) v[1 + i] = i < dest.length ? dest.charCodeAt(i) : 0x20;
	return v;
}

// --- The radio-wide record (3): the source callsign, "" = the YSF callsign's, else the radio name's ---

export function decodeRadio(b) {
	const s = text(b, 0, CALL_LEN);
	return { callsign: CALL_RE.test(s) ? s : "" };
}

// NUL padded, as the YSF record; blank: no record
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
		{ key: "can", label: "editor.m17.can", type: "int", min: 0, max: CAN_MAX, help: "editor.m17.can_help" },
		{ key: "dest", label: "editor.m17.dest", type: "text", help: "editor.m17.dest_help" },
		{ key: "hearAny", label: "editor.m17.hear_any", type: "bool", help: "editor.m17.hear_any_help" },
	],
	validate(_c, p, problem) {
		const dest = String(p?.dest ?? "").trim().toUpperCase();
		if (!destOk(dest)) problem.err("dest", "m17_dest");
	},
	settings: {
		key: "m17",
		decode: decodeRadio,
		encode: encodeRadio,
		fields: [{ key: "callsign", label: "editor.m17.callsign", type: "text", help: "editor.m17.callsign_help" }],
		validate(s, problem) {
			const call = String(s?.callsign ?? "").trim().toUpperCase();
			if (call && !CALL_RE.test(call)) problem.err("callsign", "m17_callsign");
		},
	},
};
