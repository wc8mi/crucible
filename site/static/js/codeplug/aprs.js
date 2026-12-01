// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// An APRS configuration's rules (docs/spec/aprs.md 3, 11; open-firmware-cps.md 7.3.8) and the symbols the editor
// names. Pure, with no import that leads back to model.js: the editor's form (editor/aprsform.js) and validate()
// (model.js) both use it.

import { LIMITS } from "./records.js";
import { nameBytes } from "./fields.js";

// One path entry: a callsign of up to 6 letters and digits, an optional SSID 0-15
export const PATH_RE = /^[A-Z0-9]{1,6}(-([0-9]|1[0-5]))?$/;

// The paths the radio takes from record 1 (core/aprs/aprs_ax25.c path_texts); another is left alone and the radio
// keeps its own
export const RADIO_PATHS = ["", "WIDE1-1", "WIDE1-1,WIDE2-1", "WIDE2-1", "WIDE2-2"];

// The radio sends only on amateur frequencies (aprs.md 3), in Hz
export const AMATEUR_BANDS = [[144e6, 148e6], [222e6, 225e6], [420e6, 450e6], [902e6, 928e6]];

// The symbols the picker names (APRS101 appendix 2, the two tables): [table, code, key]. "editor.aprs.sym.<key>" is
// the name. A symbol of the alternate table may carry an overlay (0-9, A-Z) in place of the backslash
export const SYMBOLS = [
	["/", ">", "car"], ["/", "[", "person"], ["/", "-", "house"], ["/", "y", "house_yagi"], ["/", "b", "bicycle"],
	["/", "<", "motorcycle"], ["/", "j", "jeep"], ["/", "v", "van"], ["/", "k", "truck"], ["/", "u", "semi"],
	["/", "R", "rv"], ["/", "U", "bus"], ["/", "=", "train"], ["/", "s", "boat"], ["/", "Y", "sailboat"],
	["/", "'", "small_aircraft"], ["/", "^", "large_aircraft"], ["/", "X", "helicopter"], ["/", "O", "balloon"],
	["/", "a", "ambulance"], ["/", "f", "fire_truck"], ["/", "!", "police"], ["/", "h", "hospital"],
	["/", "o", "eoc"], ["/", "K", "school"], ["/", ";", "campground"], ["/", "#", "digi"], ["/", "r", "antenna"],
	["/", "&", "hf_gateway"], ["/", "_", "weather"], ["/", "l", "laptop"], ["/", "$", "phone"],
	["\\", "!", "emergency"], ["\\", "a", "ares"], ["\\", "k", "suv"], ["\\", ">", "car_overlay"],
	["\\", "#", "digi_overlay"], ["\\", "&", "gateway_overlay"],
];

// The table byte is '/' (primary), '\' (alternate) or an overlay on the alternate table
export const validTable = (c) => c === "/" || c === "\\" || /^[0-9A-Z]$/.test(c ?? "");
// The firmware drops a symbol whose code is not printable ASCII (codeplug.c codeplug_aprs)
export const validCode = (c) => typeof c === "string" && c.length === 1 && c >= "!" && c <= "~";

// The named symbol for a table and code: an overlay names the alternate table's symbol. null when not named
export function symbolOf(table, code) {
	const tab = /^[0-9A-Z]$/.test(table ?? "") ? "\\" : table;
	return SYMBOLS.find(([t, c]) => t === tab && c === code) ?? null;
}

export const amateur = (hz) => AMATEUR_BANDS.some(([lo, hi]) => hz >= lo && hz <= hi);

// The problems of one configuration, through validate()'s err and warn
export function validateAprs(a, err, warn) {
	if (!a.name) err("aprs", a, "name", "no_name");
	if (nameBytes(a.name) > LIMITS.aprsName) err("aprs", a, "name", "too_long", { max: LIMITS.aprsName });
	if (nameBytes(a.comment) > LIMITS.aprsComment) err("aprs", a, "comment", "too_long", { max: LIMITS.aprsComment });
	if (!(Number.isInteger(a.ssid) && a.ssid >= 0 && a.ssid <= 15)) err("aprs", a, "ssid", "range", { min: 0, max: 15 });
	for (const k of ["path1", "path2"]) if (a[k] && !PATH_RE.test(a[k])) err("aprs", a, k, "aprs_bad_path");
	const path = [a.path1, a.path2].filter(Boolean).join(",");
	if (!a.path1 && a.path2) warn("aprs", a, "path2", "aprs_path_gap");
	else if (!RADIO_PATHS.includes(path)) warn("aprs", a, "path1", "aprs_path_other");
	if (!(Math.abs(a.lat) <= 90)) err("aprs", a, "lat", "range", { min: -90, max: 90 });
	if (!(Math.abs(a.lon) <= 180)) err("aprs", a, "lon", "range", { min: -180, max: 180 });
	if (a.useFixed && !a.lat && !a.lon) warn("aprs", a, "lat", "aprs_no_position");
	if (!validTable(a.symTable)) err("aprs", a, "symTable", "aprs_bad_table");
	if (!validCode(a.symCode)) err("aprs", a, "symCode", "aprs_bad_code");
	if (!(Number.isInteger(a.ambiguity) && a.ambiguity >= 0 && a.ambiguity <= 4)) err("aprs", a, "ambiguity", "range", { min: 0, max: 4 });
	if (a.txHz && !amateur(a.txHz)) warn("aprs", a, "txHz", "aprs_not_amateur");
}
