// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// CHIRP's CSV channel list (Location, Name, Frequency, Duplex, Offset, Tone, ...) into the editing model (model.js).
// An import adds the file's FM, NFM and air band AM channels to the codeplug in new zones named after the file
// (append, the default), or replaces the codeplug's channels and zones with them (replace), as one change. Rows it
// can't hold are counted in the notes; rows in another mode and rows that didn't fit are listed by row number. The
// export writes what CHIRP's generic CSV driver (chirp/drivers/generic_csv.py) loads without an error.

import { parse } from "./csv.js";
import { listenBand } from "./model.js";
import { LIMITS } from "./records.js";
import { parseTone } from "./fields.js";
import { kindRow } from "./modes.js";

export class ChirpError extends Error {
	constructor(code, params = {}) {
		super(code);
		this.code = code;
		this.params = params;
	}
}

const REQUIRED = ["location", "name", "frequency", "duplex", "offset", "tone", "mode"];

// How an import goes into the codeplug. append keeps the codeplug and adds the file's channels after the last channel,
// in new zones named after the file; replace puts the file's channels and zones in place of the codeplug's. The
// Codeplug Editor offers both and selects DEFAULT_IMPORT
export const IMPORT_MODES = ["append", "replace"];
export const DEFAULT_IMPORT = "append";

// CHIRP's digital modes: the file has none of their settings (color code, DG-ID, NAC, RAN), so their rows are listed
// by row number for the user to add by hand
const DIGITAL = ["DMR", "DN", "P25", "NXDN"];

// Row numbers as short text: "2, 5-9, 12"
export function rowList(rows) {
	const out = [];
	for (let i = 0; i < rows.length; i++) {
		let j = i;
		while (j + 1 < rows.length && rows[j + 1] === rows[j] + 1) j++;
		out.push(j > i + 1 ? `${rows[i]}-${rows[j]}` : j === i + 1 ? `${rows[i]}, ${rows[j]}` : `${rows[i]}`);
		i = j;
	}
	return out.join(", ");
}

// The notes: one per code (and per mode for a mode's rows), {code, n} and, where rows are known, rows (row numbers)
// and mode
class Notes {
	constructor(map = new Map()) {
		this.m = new Map();
		for (const [code, n] of map) this.add(code, n);
	}
	add(code, n = 1, { row, mode } = {}) {
		const k = mode ? `${code}:${mode}` : code;
		const x = this.m.get(k) ?? this.m.set(k, { code, n: 0, ...(mode ? { mode } : {}) }).get(k);
		x.n += n;
		if (row !== undefined) (x.rows ??= []).push(row);
	}
	get size() { return this.m.size; }
	list() { return [...this.m.values()]; }
}

// Power: the channel's power byte (open-firmware-cps.md 7.3.3); 0 takes the radio's setting
const LOW = 3, MID = 6, HIGH = 9;

// True when the file's header row is CHIRP's: the Codeplug Editor's Open File uses it to pick this importer
export function isChirp(text) {
	const head = (parse(text)[0] || []).map((h) => h.trim().toLowerCase());
	return REQUIRED.every((k) => head.includes(k));
}

const mhz = (s) => {
	const v = Number(String(s ?? "").trim());
	return Number.isFinite(v) && v > 0 ? Math.round(v * 1e5) * 10 : null;
};

// CHIRP writes power as "5.0W" or a level name; null when there is none to use
function power(s) {
	s = String(s ?? "").trim().toLowerCase();
	if (!s) return 0;
	const w = /^([0-9]*\.?[0-9]+)\s*w/.exec(s);
	if (w) return Number(w[1]) <= 2 ? LOW : Number(w[1]) <= 5 ? MID : HIGH;
	if (/^(l|low|min)/.test(s)) return LOW;
	if (/^(m|mid|med)/.test(s)) return MID;
	if (/^(h|high|max)/.test(s)) return HIGH;
	return 0;
}

// The radio's TX and RX tones for a row: CHIRP's Tone column says which of its tone columns apply. null if a tone
// the radio can't hold
function tones(r, note) {
	const ctcss = (k) => parseTone(Number(r[k]).toFixed(1));
	// CHIRP marks a reversed DCS polarity R, the model I
	const code = (k, pol) => parseTone(`D${String(r[k] ?? "").trim().padStart(3, "0")}${pol === "R" ? "I" : pol}`);
	const polarity = (r.dtcspolarity || "NN").toUpperCase().padEnd(2, "N");
	const mode = (r.tone || "").trim();
	const cross = (r.crossmode || "").trim();
	let tx = "", rx = "";
	if (mode === "Tone") tx = ctcss("rtonefreq");
	else if (mode === "TSQL") tx = rx = ctcss("ctonefreq");
	else if (mode === "DTCS") {
		tx = code("dtcscode", polarity[0]);
		rx = code("dtcscode", polarity[1]);
	} else if (mode === "Cross") {
		// "Tone->DTCS": the first is sent, the second is needed to hear
		const [a, b] = cross.split("->");
		const one = (x, tonekey, codekey, pol) => (x === "Tone" ? ctcss(tonekey) : x === "DTCS" ? code(codekey, pol) : "");
		tx = one(a, "rtonefreq", "dtcscode", polarity[0]);
		rx = one(b, "ctonefreq", r.rxdtcscode ? "rxdtcscode" : "dtcscode", polarity[1]);
	} else if (mode) {
		note("bad_tone");	// DTCS-R and TSQL-R (reverse tone squelch) among them
	}
	if (tx === null || rx === null) {
		note("bad_tone");
		return { tx: "", rx: "" };
	}
	return { tx, rx };
}

// Bring the file's supported analog channels into m, in zones named zoneName: opts.mode is "append" (DEFAULT_IMPORT)
// or "replace". Returns {counts: {channels, zones}, notes, mode}. A row's number is its row in the file, the header
// row 1. A row that ends before the Mode column, or has a line break in a cell (a quote never closed takes in the rest
// of the file), is counted as unreadable rather than taken for a channel in another mode
export function importChirp(m, textIn, zoneName = "CHIRP", opts = {}) {
	const rows = parse(textIn);
	const head = (rows[0] || []).map((h) => h.trim().toLowerCase());
	if (!REQUIRED.every((k) => head.includes(k))) throw new ChirpError("not_chirp");
	const modeAt = head.indexOf("mode");
	const notes = new Map();
	const good = [];
	rows.slice(1).forEach((cells, i) => {
		if (cells.length > modeAt && !cells.some((c) => /[\r\n]/.test(c))) {
			good.push({ ...Object.fromEntries(head.map((h, k) => [h, (cells[k] ?? "").trim()])), _row: i + 2 });
		} else notes.set("unreadable", (notes.get("unreadable") || 0) + 1);
	});
	return importRows(m, good, zoneName, notes, opts);
}

// The same for rows already split into CHIRP's columns (lower case keys), as the image reader makes them. A row can
// carry the radio's tones directly as _tx and _rx, and its row number as _row
export function importRows(m, rows, zoneName = "CHIRP", notesIn = new Map(), { mode: how = DEFAULT_IMPORT } = {}) {
	if (!IMPORT_MODES.includes(how)) throw new Error(`import mode ${how}`);
	const notes = new Notes(notesIn);
	const note = (code, n = 1) => notes.add(code, n);
	const made = [];
	for (const r of rows) {
		if (!r.frequency && !r.name) continue;
		const mode = (r.mode || "").toUpperCase();
		const rxHz = mhz(r.frequency);
		if (!rxHz) {
			if (mode !== "FM" && mode !== "NFM" && mode !== "AM") {
				notes.add(DIGITAL.includes(mode) ? "digital" : "mode", 1, { row: r._row, mode: DIGITAL.includes(mode) ? mode : undefined });
				continue;
			}
			note("bad_frequency");
			continue;
		}
		// The codeplug stores air band AM as receive-only FM. The receiver chooses AM by frequency.
		const air = listenBand(rxHz) === "air";
		if (mode !== "FM" && mode !== "NFM" && !(mode === "AM" && air)) {
			notes.add(DIGITAL.includes(mode) ? "digital" : "mode", 1, { row: r._row, mode: DIGITAL.includes(mode) ? mode : undefined });
			continue;
		}
		// A repeater channel without a usable transmit frequency is receive only: simplex would transmit on its output
		let txHz = rxHz;
		let rxOnly = air || r.duplex === "off";
		if (!air && (r.duplex === "+" || r.duplex === "-" || r.duplex === "split")) {
			// split: the offset column holds the transmit frequency
			const off = mhz(r.offset);
			const tx = off === null ? null : r.duplex === "split" ? off : r.duplex === "+" ? rxHz + off : rxHz - off;
			if (tx === null || tx <= 0) {
				note("bad_frequency");
				rxOnly = true;
			} else txHz = tx;
		}
		const t = air ? { tx: "", rx: "" } : r._tx !== undefined ? { tx: r._tx, rx: r._rx } : tones(r, note);
		let name = r.name || `${(rxHz / 1e6).toFixed(4)}`;
		if (name.length > LIMITS.name) {
			name = name.slice(0, LIMITS.name);
			note("shortened");
		}
		made.push({
			_row: r._row, number: null, name, rxHz, txHz, mode: "fm", power: power(r.power), tot: 0,
			rxTone: t.rx, txTone: t.tx, bw: mode === "NFM" ? 12.5 : 25, rxOnly, allSkip: r.skip === "S",
			zoneSkip: false, vox: false, squelch: 0, colorCode: 0, timeslot: 1, contact: null, rxList: null, aprs: null,
			dmrId: 0, noBeep: false, noEco: false, dmo: false, roam: false, aliasTs1: 0, aliasTs2: 0, useLocation: false,
			lat: 0, lon: 0, sfr: false, sfrA: 0, sfrB: 0, toneBurst: false, acceptBadCrc: false,
		});
	}
	// Nothing to bring in: the codeplug stays as it is rather than losing its channels to an empty list
	if (!made.length) throw new ChirpError("empty", { notes: notes.list() });
	const append = how === "append";
	const keep = append ? m.channels : [];
	const keepZones = append ? m.zones : [];
	// What fits: the channels the codeplug has room for, and the channels the zones it has room for hold. The rest is
	// left out and listed, never brought in without a zone
	const chanRoom = LIMITS.channels - keep.length;
	const zoneRoom = (LIMITS.zones - keepZones.length) * LIMITS.zoneChannels;
	const fit = Math.min(made.length, chanRoom, zoneRoom);
	if (fit < made.length) {
		const code = chanRoom <= zoneRoom ? "too_many_channels" : "too_many_zones";
		for (const c of made.slice(fit)) notes.add(code, 1, { row: c._row });
		made.length = fit;
	}
	if (!made.length) throw new ChirpError("full", { notes: notes.list() });
	// Channels take numbers in file order, so the radio lists them as CHIRP does: after the codeplug's last channel,
	// then in the gaps below it when the numbers run out
	const used = new Set(keep.map((c) => c.number));
	const last = keep.reduce((a, c) => Math.max(a, c.number), 0);
	const free = [];
	for (let n = last + 1; n <= LIMITS.channels; n++) free.push(n);
	for (let n = 1; n < last; n++) if (!used.has(n)) free.push(n);
	made.forEach((c, i) => {
		c.number = free[i];
		delete c._row;
	});
	// Zones of up to 80 channels: "name", then "name 2", ...; a name a kept zone has takes the next number
	const taken = new Set(keepZones.map((z) => z.name));
	const zones = [];
	for (let i = 0, k = 1; i < made.length; i += LIMITS.zoneChannels) {
		let name;
		do {
			const suffix = k > 1 ? ` ${k}` : "";
			name = zoneName.slice(0, LIMITS.name - suffix.length) + suffix;
			k++;
		} while (taken.has(name));
		taken.add(name);
		zones.push({ name, channels: made.slice(i, i + LIMITS.zoneChannels), slot: null });
	}
	// append: contacts, zones, channels and the VFOs stay. replace: the channels and zones go, so the VFOs lose
	// references into them; contacts and the rest stay
	m.channels = [...keep, ...made];
	m.zones = [...keepZones, ...zones];
	if (!append) for (const v of m.vfo) if (v) Object.assign(v, { contact: null, rxList: null, aprs: null });
	return { counts: { channels: made.length, zones: zones.length }, notes: notes.list(), mode: how };
}

// --- Export ---

const HEAD = ["Location", "Name", "Frequency", "Duplex", "Offset", "Tone", "rToneFreq", "cToneFreq", "DtcsCode", "DtcsPolarity",
	"RxDtcsCode", "CrossMode", "Mode", "TStep", "Skip", "Power", "Comment"];
// CHIRP refuses a row without a power. The power byte (1-10; 0 the radio's setting) as the watts the import reads
// back to the same level group: 1-3 low, 4-6 mid (and the radio's setting), 7-10 high
const watts = (p) => (p >= 1 && p <= 3 ? (p === 1 ? "1.0W" : "2.0W") : p >= 7 ? "10.0W" : "5.0W");
const mhzText = (hz) => (hz / 1e6).toFixed(6);

// CHIRP's tone columns for a channel's two tones
function toneColumns(c) {
	const dcs = (t) => t.startsWith("D");
	const tx = c.txTone, rx = c.rxTone;
	const out = { Tone: "", rToneFreq: "88.5", cToneFreq: "88.5", DtcsCode: "023", DtcsPolarity: "NN", RxDtcsCode: "023", CrossMode: "Tone->Tone" };
	const code = (t) => t.slice(1, 4);
	if (!tx && !rx) return out;
	if (tx && !dcs(tx) && !rx) return { ...out, Tone: "Tone", rToneFreq: tx };
	if (tx && !dcs(tx) && tx === rx) return { ...out, Tone: "TSQL", rToneFreq: tx, cToneFreq: tx };
	if (tx && rx && dcs(tx) && code(tx) === code(rx)) {
		return { ...out, Tone: "DTCS", DtcsCode: code(tx), RxDtcsCode: code(tx), DtcsPolarity: (tx.endsWith("I") ? "R" : "N") + (rx.endsWith("I") ? "R" : "N") };
	}
	// anything else is a cross mode: what is sent, then what is needed to hear
	const kind = (t) => (!t ? "" : dcs(t) ? "DTCS" : "Tone");
	return {
		...out, Tone: "Cross", CrossMode: `${kind(tx)}->${kind(rx)}`,
		rToneFreq: tx && !dcs(tx) ? tx : out.rToneFreq, cToneFreq: rx && !dcs(rx) ? rx : out.cToneFreq,
		DtcsCode: tx && dcs(tx) ? code(tx) : rx && dcs(rx) ? code(rx) : out.DtcsCode,
		RxDtcsCode: rx && dcs(rx) ? code(rx) : out.RxDtcsCode,
		DtcsPolarity: (tx.endsWith("I") ? "R" : "N") + (rx.endsWith("I") ? "R" : "N"),
	};
}

// CHIRP CSV for analog channels: {text, notes}. Report the mode the radio uses in the air band. DMR channels, and
// channels of a mode on the channel-mode layer (P25, NXDN, YSF, M17, ...), have no place in a CHIRP file
export function exportChirp(m) {
	const notes = new Map();
	const rows = [HEAD];
	for (const c of [...m.channels].sort((a, b) => a.number - b.number)) {
		if (c.kind) {
			const mode = kindRow(c.kind)?.short ?? `? ${c.kind}`;
			notes.set(`kind:${mode}`, { code: "kind", mode, n: (notes.get(`kind:${mode}`)?.n || 0) + 1 });
			continue;
		}
		if (c.mode !== "fm") {
			notes.set("dmr", { code: "dmr", n: (notes.get("dmr")?.n || 0) + 1 });
			continue;
		}
		const air = listenBand(c.rxHz) === "air";
		const mode = air ? "AM" : c.bw === 25 ? "FM" : "NFM";
		const diff = air ? 0 : c.txHz - c.rxHz;
		const duplex = diff === 0 ? "" : Math.abs(diff) < 1e8 ? (diff > 0 ? "+" : "-") : "split";
		const t = toneColumns(air ? { txTone: "", rxTone: "" } : c);
		rows.push([c.number, c.name, mhzText(c.rxHz), air || c.rxOnly ? "off" : duplex, duplex === "split" ? mhzText(c.txHz) : mhzText(Math.abs(diff)),
			t.Tone, t.rToneFreq, t.cToneFreq, t.DtcsCode, t.DtcsPolarity, t.RxDtcsCode, t.CrossMode, mode, "5.00",
			c.allSkip ? "S" : "", watts(c.power), ""]);
	}
	const q = (v) => (/[",\r\n]/.test(String(v)) ? `"${String(v).replace(/"/g, '""')}"` : String(v));
	return { text: rows.map((r) => r.map(q).join(",")).join("\r\n") + "\r\n", notes: [...notes.values()] };
}
