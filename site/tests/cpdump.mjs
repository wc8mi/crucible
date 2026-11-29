// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The codeplug dump's JavaScript twin (cpdump, docs/dev/cps-and-codeplug.md): what tests/host/cpsSim --detail prints for
// a codeplug, the radio's own reading (core/codeplug), computed from the Codeplug Editor's model. The tests compare
// the two on the same image: a field one side reads differently from the other is a regression.

import { refNumber } from "../static/js/codeplug/model.js";
import { decodeTag } from "../static/js/codeplug/channelmodes.js";
import { decodeConv as p25Conv } from "../static/js/codeplug/mode_p25.js";
import { decodeConv as nxdnConv, unitFallback } from "../static/js/codeplug/mode_nxdn.js";
import { decodeChan as m17Chan } from "../static/js/codeplug/mode_m17.js";

const OTHER = 0xFE;		// codeplug_tag.h CODEPLUG_KIND_OTHER: another editor's channel
const BLOCK_MAX = 64;		// cpsSim prints a block's first 64 octets
const NXDN_UNIT_MAX = 65519, NXDN_KEY_IDS = 64;
const K = { aes: 5, p25: 2, nxdn: 4, m17: 7 };

const hex = (b) => (b && b.length ? [...b.subarray(0, BLOCK_MAX)].map((x) => x.toString(16).padStart(2, "0")).join("") : "-");
const h3 = (n) => n.toString(16).padStart(3, "0");

// A tagged channel's mode line (cpsSim.c mode_line). built: the kind ids the build runs (cpsSim --kinds), whose fields
// it prints
function modeLine(m, c, built) {
	const kind = c.opaque ? OTHER : c.kind;
	const t = c.opaque ? null : decodeTag(c.tagRaw);
	const b = t?.params ?? null;
	const has = (k) => kind === k && built.has(k);
	let s = `mode ${c.number} kind ${kind} runs ${kind !== OTHER && built.has(kind) ? 1 : 0}` +
		` sys ${c.system ? c.system.number - 1 : 0xFF} rxonly ${c.tagTx ? 0 : 1} block ${hex(b)}`;
	if (has(K.aes)) s += ` ref ${b && b.length >= 2 && b[0] === 0x25 ? 1 + b[1] : 0}`;
	if (has(K.p25)) {
		const p = p25Conv(b);
		s += ` rxnac ${h3(p.rxNac)} txnac ${h3(p.txNac)} squelch ${p.squelch} encrypted ${p.encrypted ? 1 : 0}`;
	}
	if (has(K.nxdn)) {
		const x = nxdnConv(b);
		const unit = c.dmrId >= 1 && c.dmrId <= NXDN_UNIT_MAX ? c.dmrId : nxdnUnit(m);
		s += ` rate ${x.rate9600 ? 9600 : 4800} rxran ${x.rxRan} txran ${x.txRan} squelch ${x.squelch} unit ${unit}` +
			` cipher ${b && b.length >= 4 ? b[3] : 0} key ${b && b.length >= 5 ? b[4] : NXDN_KEY_IDS}`;
	}
	if (has(K.m17)) {
		const x = m17Chan(b);
		s += ` can ${x.can} hearany ${x.hearAny ? 1 : 0} dest "${x.dest}"`;
	}
	return s;
}

const nxdnUnit = (m) => m.modeSettings[K.nxdn]?.unitId || unitFallback(m.general.dmrId);

// The radio-wide mode records and another editor's signs (cpsSim.c mode_records)
function modeRecords(m, built) {
	const o = m.otherLayout;
	let s = `modes other ${o ? 1 : 0} tags ${o?.tags ?? 0}`;
	if (built.has(K.p25)) s += ` p25unit ${m.modeSettings[K.p25]?.unitId || m.general.dmrId}`;
	if (built.has(K.nxdn)) s += ` nxdnunit ${nxdnUnit(m)}`;
	if (built.has(K.m17)) s += ` m17call "${m.modeSettings[K.m17]?.callsign ?? ""}"`;
	return s;
}

// What cpsSim --detail prints for a model (power levels: its board's). opts.built: the kind ids the build runs (cpsSim
// --kinds), every kind the editor knows when left out
export function detail(m, ids = [], db = [], { powerLevels = 9, built = null } = {}) {
	const runs = built ?? new Set([1, 2, 3, 4, 5, 7, 103]);
	const out = [];
	const g = m.general;
	out.push(`general name "${g.radioName}" id ${g.dmrId} boot "${g.bootLine1}" "${g.bootLine2}"`);
	const tone = (t) => t || "-";
	const used = new Set(m.channels.map((c) => c.number));
	for (const c of [...m.channels].sort((a, b) => a.number - b.number)) {
		const power = c.power === 0 ? 255 : Math.min(c.power - 1, powerLevels - 1);
		const alias = (c.aliasTs1 & 2 ? 1 : 0) | (c.aliasTs2 & 2 ? 2 : 0) | (c.aliasTs1 & 1 ? 4 : 0) | (c.aliasTs2 & 1 ? 8 : 0);
		const b = (x) => (x ? 1 : 0);
		const rxOnly = c.kind ? !c.tagTx : c.rxOnly;	// a tagged channel's is the tag's
		out.push(`channel ${c.number} "${c.name}" rx ${c.rxHz} tx ${c.txHz} mode ${b(c.mode === "dmr")} bw ${b(c.bw === 25)}` +
			` power ${power} tot ${c.tot} rxtone ${tone(c.rxTone)} txtone ${tone(c.txTone)} cc ${c.colorCode} ts ${c.timeslot}` +
			` contact ${refNumber(c.contact)} list ${refNumber(c.rxList)} id ${c.dmrId} dmo ${b(c.dmo)} rxonly ${b(rxOnly)}` +
			` skip ${b(c.zoneSkip)} vox ${b(c.vox)} nobeep ${b(c.noBeep)} noeco ${b(c.noEco)} roam ${b(c.roam)}` +
			` burst ${b(c.toneBurst)} alias ${alias} badcrc ${b(c.acceptBadCrc)}`);
		if (c.kind === 103 && !c.opaque && runs.has(103) && c.params) {
			const y = c.params;
			out.push(`ysf ${c.number} txdgid ${y.txDgid} rxdgid ${y.rxDgid} voice ${["dn", "vw", "vd1"].indexOf(y.voice)} narrow ${b(y.narrow)}`);
		}
		if (c.kind) out.push(modeLine(m, c, runs));
	}
	out.push(modeRecords(m, runs));
	m.zones.forEach((z, i) => {
		const chs = z.channels.map(refNumber).filter((n) => used.has(n));
		out.push(`zone ${i} "${z.name}":` + chs.map((n) => " " + n).join(""));
	});
	// no zone stored: the radio's one virtual zone of every channel (codeplug.h codeplug_zone_count)
	if (!m.zones.length && used.size) out.push(`zone 0 "All channels":` + [...used].sort((a, b) => a - b).map((n) => " " + n).join(""));
	const types = { group: 0, private: 1, all: 2 };
	for (const c of [...m.contacts].sort((a, b) => a.number - b.number)) {
		out.push(`contact ${c.number} "${c.name}" id ${c.type === "all" ? 0xFFFFFF : c.id} type ${types[c.type]} ts ${c.timeslot}`);
	}
	for (const l of [...m.rxLists].sort((a, b) => a.number - b.number)) {
		out.push(`list ${l.number} "${l.name}":` + l.contacts.map((c) => " " + refNumber(c)).join(""));
	}
	out.push(`iddb count ${db.length}`);
	const byId = new Map(db.map((r) => [r.id, r.text]));
	for (const id of ids) out.push(byId.has(id) ? `iddb ${id} "${byId.get(id)}"` : `iddb ${id} -`);
	return out.join("\n") + "\n";
}
