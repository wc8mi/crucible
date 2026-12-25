// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Prints what the Codeplug Editor's own code says of each flat image named on the command line, one JSON object per
// file. The CHIRP driver's host test (chirpDriverTest.py) builds its expected locks from these facts and its own
// literal ones, so the oracle is the editor's code and not the driver's:
//   layout, good, bad    detect.js classify: the editor's layout verdict and its evidence
//   sub                  openfwEvidence of the radio's own subset (channels, zones, RX group lists): the same image
//                        with the general settings and contacts erased
//   zone80, zonesInUse   records.js zoneLayout, and whether any zone bitmap bit is set
//   generalId, stockId   fields.js getBcdId of the general settings, stock_tyt.js stockDmrId
//   area                 kv.js decodeArea (state, keys and tag values in order) and the raw header bytes
//   systems              channelmodes.js decodeSystemRecord of each system key (0x0100-0x01FF): its fallback channel
//                        and check, or null where the editor reads no system
//   channels             for every slot whose in-use bit is set or that has an entry at its tag key: the editor's
//                        decodeChannel, latinName of the name, listenBand of each frequency, getTone of each tone word
// Pass --facts for all of it; without it only {layout, good, bad} is printed. --csv prints, for each file, the
// editor's own CHIRP CSV export of it (chirp.js exportChirp over model.js decode): {path: {number: {column: text}}}.
import { readFileSync } from "node:fs";
import { classify, openfwEvidence, latinName } from "../static/js/codeplug/detect.js";
import {
	LIMITS, CH_SIZE, bankBitmap, channelAddr, decodeChannel, zoneLayout, ZONE_BITMAP, GENERAL, CONTACTS, CONTACT_SIZE,
} from "../static/js/codeplug/records.js";
import { getBcdId, getTone, listenBand } from "../static/js/codeplug/fields.js";
import { decodeArea } from "../static/js/codeplug/kv.js";
import { stockDmrId, stockBytes } from "../static/js/codeplug/stock_tyt.js";
import { decodeSystemRecord } from "../static/js/codeplug/channelmodes.js";
import { decode } from "../static/js/codeplug/model.js";
import { exportChirp } from "../static/js/codeplug/chirp.js";
import { CodeplugImage } from "../static/js/codeplug/image.js";

const hex = (u) => Buffer.from(u).toString("hex");

function facts(b) {
	const c = classify(b);
	const out = { layout: c.layout, good: c.good, bad: c.bad };
	const sub = b.slice();
	sub.fill(0xFF, GENERAL, GENERAL + 12);
	sub.fill(0xFF, CONTACTS, Math.min(sub.length, CONTACTS + LIMITS.contacts * CONTACT_SIZE));
	out.sub = openfwEvidence(sub);
	out.zone80 = zoneLayout(b) === 80;
	out.zonesInUse = b.subarray(ZONE_BITMAP, ZONE_BITMAP + Math.ceil(LIMITS.zones / 8)).some((x) => x !== 0);
	out.generalId = getBcdId(b, GENERAL + 8);
	out.stockId = stockDmrId(stockBytes(b));
	const area = decodeArea(b);
	out.area = {
		state: area.state, keys: area.entries.map((e) => e.key), values: area.entries.map((e) => hex(e.value)),
		header: hex(b.subarray(0xE000, 0xE010)), sector: hex(b.subarray(0xE000, 0xF000)),
	};
	out.systems = area.entries.filter((e) => e.key >= 0x0100 && e.key <= 0x01FF).map((e) => {
		const r = decodeSystemRecord(e.value);
		return { key: e.key, fbChan: r ? r.fbChan : null, fbCheck: r ? r.fbCheck : null };
	});
	const tagged = new Set(area.entries.map((e) => e.key - 0x0400 + 1).filter((n) => n >= 1 && n <= LIMITS.channels));
	out.channels = {};
	for (let n = 1; n <= LIMITS.channels; n++) {
		const bank = Math.floor((n - 1) / 128), k = (n - 1) % 128;
		const used = (b[bankBitmap(bank) + (k >> 3)] & (1 << (k & 7))) !== 0;
		if (!used && !tagged.has(n)) continue;
		const r = b.subarray(channelAddr(n), channelAddr(n) + CH_SIZE);
		const d = decodeChannel(r);
		out.channels[n] = {
			used, erased: r.every((x) => x === 0xFF), decoded: !!d, name: latinName(r, 0, 16), modeByte: r[0x18],
			power: r[0x19], rxHz: d ? d.rxHz : null, txHz: d ? d.txHz : null,
			rxBand: d ? listenBand(d.rxHz) : null, txBand: d ? listenBand(d.txHz) : null,
			rxWord: r[0x20] | (r[0x21] << 8), txWord: r[0x22] | (r[0x23] << 8), rxTone: getTone(r, 0x20), txTone: getTone(r, 0x22),
		};
	}
	return out;
}

function csv(b) {
	const lines = exportChirp(decode(CodeplugImage.from(b))).text.trim().split("\r\n").map((l) => l.split(","));
	const head = lines[0], rows = {};
	for (const l of lines.slice(1)) rows[l[0]] = Object.fromEntries(head.map((h, i) => [h, l[i]]));
	return rows;
}

const args = process.argv.slice(2);
const mode = args[0] === "--facts" || args[0] === "--csv" ? args[0] : "";
const out = {};
for (const path of mode ? args.slice(1) : args) {
	const b = new Uint8Array(readFileSync(path));
	if (mode === "--facts") out[path] = facts(b);
	else if (mode === "--csv") out[path] = csv(b);
	else {
		const c = classify(b);
		out[path] = { layout: c.layout, good: c.good, bad: c.bad };
	}
}
console.log(JSON.stringify(out));
