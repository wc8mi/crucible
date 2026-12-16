// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke

// The firmware's built-in profiles, in its order (core/satellite/frequency.c). txHz 0 is listen only: SSTV and
// telemetry downlinks, and satellites whose uplink the radio can't use; the radio refuses PTT while tracking one.
// mode records the verified operating mode used when matching AMSAT status catalog entries by NORAD ID and mode
// (null when no verified AMSAT mode mapping exists, leaving the row unlinked rather than guessing).
export const SATELLITES = Object.freeze([
	{ id: 25544, name: "ISS", rxHz: 437800000, txHz: 145990000, toneHz: 670, mode: "fm" },
	{ id: 27607, name: "SO-50", rxHz: 436795000, txHz: 145850000, toneHz: 670, mode: "fm" },
	{ id: 39444, name: "AO-73", rxHz: 145935000, txHz: 0, toneHz: 0, mode: "beacon" },
	{ id: 40908, name: "LILACSAT-2", rxHz: 437200000, txHz: 144350000, toneHz: 0, mode: "fm" },
	{ id: 40931, name: "IO-86", rxHz: 435880000, txHz: 145880000, toneHz: 885, mode: "fm" },
	{ id: 43017, name: "AO-91", rxHz: 145960000, txHz: 435250000, toneHz: 670, mode: "fm" },
	{ id: 43678, name: "PO-101", rxHz: 145900000, txHz: 437500000, toneHz: 1413, mode: "fm" },
	{ id: 43770, name: "AO-95", rxHz: 145920000, txHz: 0, toneHz: 0, mode: null },
	{ id: 48274, name: "CSS", rxHz: 436510000, txHz: 145875000, toneHz: 0, mode: "fm" },
	{ id: 57172, name: "UMKA-1", rxHz: 437625000, txHz: 0, toneHz: 0, mode: "sstv" },
	{ id: 57180, name: "MONITOR-3", rxHz: 435290000, txHz: 0, toneHz: 0, mode: null },
	{ id: 57182, name: "MONITOR-4", rxHz: 436080000, txHz: 0, toneHz: 0, mode: null },
	{ id: 57189, name: "VIZARD-METEO", rxHz: 437825000, txHz: 0, toneHz: 0, mode: "sstv" },
	{ id: 57203, name: "UTMN-2", rxHz: 436125000, txHz: 0, toneHz: 0, mode: null },
	{ id: 59112, name: "SONATE-2", rxHz: 145880000, txHz: 0, toneHz: 0, mode: "sstv" },
	{ id: 61781, name: "AO-123", rxHz: 435400000, txHz: 145850000, toneHz: 670, mode: "fm" },
	{ id: 63213, name: "TEVEL2-4", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 63214, name: "TEVEL2-5", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 63215, name: "TEVEL2-6", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 63217, name: "TEVEL2-1", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 63218, name: "TEVEL2-3", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 63219, name: "TEVEL2-2", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 63237, name: "TEVEL2-9", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 63238, name: "TEVEL2-7", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 63239, name: "TEVEL2-8", rxHz: 436400000, txHz: 145970000, toneHz: 0, mode: "fm" },
	{ id: 67287, name: "LUCA-1", rxHz: 437180000, txHz: 0, toneHz: 0, mode: null },
	{ id: 67291, name: "RS95S", rxHz: 436950000, txHz: 145920000, toneHz: 670, mode: "fm" },
	{ id: 101101, name: "SO-131", rxHz: 436888000, txHz: 145925000, toneHz: 0, mode: "fm" },
	{ id: 101102, name: "SO-132", rxHz: 436665000, txHz: 0, toneHz: 0, mode: "fm" },
].map(Object.freeze));

export const DEFAULT_SELECTED_IDS = Object.freeze([25544, 27607, 43017]);
export const AMSAT_BULLETIN = "https://www.amsat.org/tle/daily-bulletin.txt";
// PE0SAT's amateur list serves plain HTTP only; the page reads it through PE0SAT_API, over this site's HTTPS
export const PE0SAT_CATALOG = "http://tle.pe0sat.nl/kepler/amateur.txt";
// The most a protocol-v9 radio keeps; the push checks the connected radio's own limit from INFO
export const MAX_SELECTED_PROFILES = 18;
// The same-origin proxies for AMSAT_BULLETIN, PE0SAT_CATALOG, and AMSAT status aggregates (functions/api/*.js). A page
// served from another path names its own in data-amsat-api, data-pe0sat-api, and data-amsat-status-api; only a
// same-origin path is taken, so a page cannot point a button at another site.
export const AMSAT_API = "/api/amsat-tle";
export const PE0SAT_API = "/api/pe0sat-tle";
export const AMSAT_STATUS_API = "/api/amsat-status";
export const AMSAT_STATUS_STALE_MS = 30 * 60 * 1000;
export const FM_HEARD_WINDOW_MS = 2 * 60 * 60 * 1000;
const MAX_FUTURE_OBSERVATION_MS = 15 * 60 * 1000;

export function sameOriginEndpoint(value, fallback, base = globalThis.location?.href) {
	const v = typeof value === "string" ? value.trim() : "";
	if (!v || !base) return fallback;
	try {
		// the browser's own parse of the very string returned, so a tab, newline, backslash or a space that trim()
		// strips cannot turn the path into another host
		return new URL(v, base).origin === new URL(base).origin ? v : fallback;
	} catch {
		return fallback;
	}
}

export function amsatEndpoint(value, base = globalThis.location?.href) {
	return sameOriginEndpoint(value, AMSAT_API, base);
}

export function pe0satEndpoint(value, base = globalThis.location?.href) {
	return sameOriginEndpoint(value, PE0SAT_API, base);
}

export function amsatStatusEndpoint(value, base = globalThis.location?.href) {
	return sameOriginEndpoint(value, AMSAT_STATUS_API, base);
}

// Parse the trailing bracketed operating-mode suffix of an AMSAT catalog API name (for example "SO-131_[V/u_FM]",
// "ISS_[UHF_Digi]", "UO-11_[TLM]", "RS40S_[SSTV]"). Keeps FM voice strictly separate from beacon, digital, SSTV, and
// linear modes.
export function parseAmsatMode(amsatName) {
	if (typeof amsatName !== "string") return { raw: "", label: "", kind: "unknown" };
	const match = /_\[([^\]]+)\]$/.exec(amsatName);
	if (!match) return { raw: "", label: "", kind: "unknown" };
	const raw = match[1];
	const label = raw.replace(/_/g, " ").trim();
	if (/^(?:.+\s+)?FM$/i.test(label)) return { raw, label, kind: "fm" };
	if (/(?:^|\s)(?:TLM|Beacon)$/i.test(label)) return { raw, label, kind: "beacon" };
	if (/(?:^|\s)(?:Digi|SSDV|DATV|DVB-S2|CODEC2|FSK|APRS|Packet|BPSK|GMSK|LoRa)$/i.test(label))
		return { raw, label, kind: "digital" };
	if (/^(?:.+\s+)?SSTV$/i.test(label)) return { raw, label, kind: "sstv" };
	if (/^(?:[VUACLS]\/[VUACLS]|NB|WB)$/i.test(label)) return { raw, label, kind: "linear" };
	return { raw, label, kind: "other" };
}

function parseTimestampMs(value) {
	if (typeof value !== "string" || !value.trim()) return null;
	const ms = Date.parse(value);
	return Number.isFinite(ms) ? ms : null;
}

function classifyActivityCounts({ heardCount, notHeardCount, telemetryCount }) {
	if (heardCount > 0 && notHeardCount > 0) return "mixed";
	if (heardCount > 0) return "heard";
	if (notHeardCount > 0) return "not_heard";
	if (telemetryCount > 0) return "telemetry_only";
	return "no_recent";
}

function maxMs(a, b) {
	if (a === null) return b;
	if (b === null) return a;
	return Math.max(a, b);
}

// True when a snapshot's summary has passed its staleness threshold relative to `now` (or was already marked stale).
export function isAmsatActivityStale(activity, now = Date.now(), staleAfterMs = AMSAT_STATUS_STALE_MS) {
	if (!activity || activity.state === "unavailable") return false;
	if (activity.stale || activity.payloadStale) return true;
	if (!Number.isFinite(activity.summaryFetchedAtMs)) return true;
	const nowMs = now instanceof Date ? now.getTime() : Number(now);
	const threshold = Number.isFinite(activity.staleAfterMs) ? activity.staleAfterMs : staleAfterMs;
	return Number.isFinite(nowMs) && (nowMs - activity.summaryFetchedAtMs) > threshold;
}

export function amsatActivityState(activity, now = Date.now()) {
	if (!activity || activity.state === "unavailable") return "unavailable";
	return isAmsatActivityStale(activity, now) ? "stale" : "ok";
}

export function amsatEntryState(entry, activity, now = Date.now()) {
	const globalState = amsatActivityState(activity, now);
	if (globalState === "unavailable") return "unavailable";
	if (!entry || entry.linkState !== "linked") return entry?.baseState || "unlinked";
	return globalState === "stale" || entry.stale ? "stale" : entry.baseState;
}

// True when a linked FM profile has a fresh "Heard" observation within the rolling window (default 2 hours), based on
// the operator's observation timestamp. Non-FM modes (beacon, digital, SSTV, linear) and stale/unavailable data never
// qualify.
export function isFmHeardWithinWindow(entry, now = Date.now(), windowMs = FM_HEARD_WINDOW_MS) {
	const nowMs = now instanceof Date ? now.getTime() : Number(now);
	if (!Number.isFinite(nowMs) || !entry || entry.linkState !== "linked" || entry.stale || entry.state === "unavailable")
		return false;
	if (entry.modeKind !== "fm" || entry.heardCount <= 0 || !Number.isFinite(entry.latestHeardMs)) return false;
	const ageMs = nowMs - entry.latestHeardMs;
	return ageMs <= windowMs && ageMs >= -MAX_FUTURE_OBSERVATION_MS;
}

// Join AMSAT summary rows to AMSAT catalog rows by exact AMSAT name, then match each satellite profile by NORAD catalog
// number and specific operating mode. Missing or ambiguous matches stay unlinked unless a verified mapping names one
// exact AMSAT catalog entry. Beacon, digital, and other non-FM modes on the same spacecraft are returned separately so
// they never mix with FM voice status.
export function buildAmsatActivity(payload, {
	now = Date.now(),
	satellites = SATELLITES,
	verifiedMappings = {},
	staleAfterMs = AMSAT_STATUS_STALE_MS,
	fmHeardWindowMs = FM_HEARD_WINDOW_MS,
} = {}) {
	const nowMs = now instanceof Date ? now.getTime() : Number(now);
	const empty = (state = "unavailable") => ({
		state,
		stale: state === "stale",
		payloadStale: state === "stale",
		staleAfterMs,
		hours: 24,
		fetchedAtMs: null,
		summaryFetchedAtMs: null,
		catalogFetchedAtMs: null,
		byId: new Map(),
	});
	if (!payload || typeof payload !== "object" || !Array.isArray(payload.catalog) || !Array.isArray(payload.summary))
		return empty("unavailable");

	const hours = Number.isInteger(payload.hours) && payload.hours > 0 ? payload.hours : 24;
	const fetchedAtMs = parseTimestampMs(payload.fetched_at);
	const summaryFetchedAtMs = parseTimestampMs(payload.summary_fetched_at) ?? fetchedAtMs;
	const catalogFetchedAtMs = parseTimestampMs(payload.catalog_fetched_at) ?? fetchedAtMs;
	const payloadStale = Boolean(payload.stale) ||
		!Number.isFinite(summaryFetchedAtMs) ||
		(payload.catalog.length > 0 && payload.summary.length === 0);
	const stale = payloadStale || (Number.isFinite(nowMs) && (nowMs - summaryFetchedAtMs) > staleAfterMs);
	const globalState = stale ? "stale" : "ok";

	// 1. Index catalog by exact AMSAT name; drop names with conflicting NORAD IDs.
	const catalogByName = new Map();
	const conflictingNames = new Set();
	for (const row of payload.catalog) {
		if (!row || typeof row.name !== "string" || !row.name) continue;
		const noradCatId = Number.isInteger(row.norad_cat_id) && row.norad_cat_id > 0 ? row.norad_cat_id : null;
		const earlier = catalogByName.get(row.name);
		if (earlier) {
			if (earlier.noradCatId !== noradCatId) conflictingNames.add(row.name);
			continue;
		}
		catalogByName.set(row.name, {
			name: row.name,
			displayName: typeof row.display_name === "string" && row.display_name ? row.display_name : row.name,
			noradCatId,
			mode: parseAmsatMode(row.name),
		});
	}
	for (const bad of conflictingNames) catalogByName.delete(bad);

	// 2. Join summary rows strictly by exact AMSAT name.
	const summaryByName = new Map();
	for (const row of payload.summary) {
		if (!row || typeof row.name !== "string" || !catalogByName.has(row.name)) continue;
		const count = Number.isInteger(row.report_count) && row.report_count > 0 ? row.report_count : 0;
		if (!count || typeof row.report !== "string") continue;
		const obsMs = parseTimestampMs(row.latest_observation_time) ?? parseTimestampMs(row.latest_reported_time);
		let agg = summaryByName.get(row.name);
		if (!agg) {
			agg = {
				heardCount: 0, notHeardCount: 0, telemetryCount: 0, crewCount: 0,
				latestObservationMs: null, latestHeardMs: null,
			};
			summaryByName.set(row.name, agg);
		}
		const report = row.report.trim().toLowerCase();
		if (report === "heard") {
			agg.heardCount += count;
			agg.latestHeardMs = maxMs(agg.latestHeardMs, obsMs);
			agg.latestObservationMs = maxMs(agg.latestObservationMs, obsMs);
		} else if (report === "not heard") {
			agg.notHeardCount += count;
			agg.latestObservationMs = maxMs(agg.latestObservationMs, obsMs);
		} else if (report === "telemetry only") {
			agg.telemetryCount += count;
			agg.latestObservationMs = maxMs(agg.latestObservationMs, obsMs);
		} else if (report === "crew active") {
			agg.crewCount += count;
			agg.latestObservationMs = maxMs(agg.latestObservationMs, obsMs);
		}
	}

	// 3. Index valid catalog entries by NORAD catalog number.
	const entriesByNorad = new Map();
	for (const entry of catalogByName.values()) {
		if (entry.noradCatId === null) continue;
		const list = entriesByNorad.get(entry.noradCatId);
		if (list) list.push(entry);
		else entriesByNorad.set(entry.noradCatId, [entry]);
	}

	// 4. Match each built-in satellite by NORAD + specific operating mode (or verified exact mapping).
	const byId = new Map();
	for (const sat of satellites) {
		const noradEntries = entriesByNorad.get(sat.id) || [];
		const verifiedName = verifiedMappings?.[sat.id] ?? verifiedMappings?.[String(sat.id)] ?? null;
		let matched = null;
		let linkState = "unlinked";
		if (typeof verifiedName === "string" && verifiedName) {
			const candidate = catalogByName.get(verifiedName);
			if (candidate && (candidate.noradCatId === null || candidate.noradCatId === sat.id) &&
				(!sat.mode || candidate.mode.kind === sat.mode)) {
				matched = candidate;
				linkState = "linked";
			}
		} else if (sat.mode) {
			const candidates = noradEntries.filter((entry) => entry.mode.kind === sat.mode);
			if (candidates.length === 1) {
				matched = candidates[0];
				linkState = "linked";
			} else if (candidates.length > 1) {
				linkState = "ambiguous";
			}
		}

		const agg = matched ? (summaryByName.get(matched.name) || {
			heardCount: 0, notHeardCount: 0, telemetryCount: 0, crewCount: 0,
			latestObservationMs: null, latestHeardMs: null,
		}) : {
			heardCount: 0, notHeardCount: 0, telemetryCount: 0, crewCount: 0,
			latestObservationMs: null, latestHeardMs: null,
		};

		const otherModes = [];
		for (const entry of noradEntries) {
			if (matched && entry.name === matched.name) continue;
			if (entry.mode.kind !== "beacon" && entry.mode.kind !== "digital" && entry.mode.kind !== "sstv") continue;
			const otherAgg = summaryByName.get(entry.name);
			if (!otherAgg) continue;
			const otherState = classifyActivityCounts(otherAgg);
			if (otherState === "no_recent") continue;
			otherModes.push({
				amsatName: entry.name,
				displayName: entry.displayName,
				modeKind: entry.mode.kind,
				modeLabel: entry.mode.label || entry.displayName,
				state: otherState,
				heardCount: otherAgg.heardCount,
				notHeardCount: otherAgg.notHeardCount,
				telemetryCount: otherAgg.telemetryCount,
				latestObservationMs: otherAgg.latestObservationMs,
			});
		}

		const baseState = matched ? classifyActivityCounts(agg) : "unlinked";
		const entry = {
			catalogId: sat.id,
			linkState,
			baseState,
			state: stale && matched ? "stale" : baseState,
			stale,
			amsatName: matched ? matched.name : null,
			amsatDisplayName: matched ? matched.displayName : null,
			modeKind: matched ? matched.mode.kind : (sat.mode || null),
			modeLabel: matched ? matched.mode.label : null,
			heardCount: agg.heardCount,
			notHeardCount: agg.notHeardCount,
			telemetryCount: agg.telemetryCount,
			crewCount: agg.crewCount,
			latestObservationMs: agg.latestObservationMs,
			latestHeardMs: agg.latestHeardMs,
			fmHeard2h: false,
			otherModes,
		};
		entry.fmHeard2h = isFmHeardWithinWindow(entry, nowMs, fmHeardWindowMs);
		byId.set(sat.id, entry);
	}

	return {
		state: globalState,
		stale,
		payloadStale,
		staleAfterMs,
		hours,
		fetchedAtMs,
		summaryFetchedAtMs,
		catalogFetchedAtMs,
		byId,
	};
}

export function filterSatellitesByActivity(records, activity, {
	fmHeardOnly = false,
	now = Date.now(),
	windowMs = FM_HEARD_WINDOW_MS,
} = {}) {
	if (!fmHeardOnly) return records;
	const state = amsatActivityState(activity, now);
	if (state === "unavailable" || state === "stale") return records;
	return records.filter((record) => isFmHeardWithinWindow(activity.byId.get(record.catalog_id), now, windowMs));
}

// One catalog from several: for each catalog ID, the lines with the newest epoch. The name stays the one from the first
// catalog that has the ID (AMSAT's names are the familiar ones), and each record notes the source its lines came from.
export function mergeNewest(catalogs) {
	const byId = new Map();
	const epoch = (record) => {
		try {
			return tleEpochMilliseconds(record.line1, record.catalog_id);
		} catch {
			return -Infinity;
		}
	};
	for (const { source, records } of catalogs) {
		for (const record of records) {
			const earlier = byId.get(record.catalog_id);
			if (!earlier) byId.set(record.catalog_id, { ...record, source });
			else if (epoch(record) > epoch(earlier))
				byId.set(record.catalog_id, { ...earlier, line1: record.line1, line2: record.line2, source });
		}
	}
	return [...byId.values()];
}

export function filterFmSatellites(records) {
	const fmIds = new Set(SATELLITES.map((satellite) => satellite.id));
	return records.filter((record) => fmIds.has(record.catalog_id));
}

// Six-digit catalog numbers need satellite protocol 8 on the radio, as listen-only profiles do
export const CATALOG_ID_MAX = 339999;
const ALPHA5_LETTERS = "ABCDEFGHJKLMNPQRSTUVWXYZ";	// 10..33: Alpha-5 skips I and O

// Columns 3-7 of a TLE line: five digits, or Alpha-5 (a letter for the leading two digits) past 99999
export function tleCatalogId(field) {
	if (/^\d{5}$/.test(field)) return Number(field);
	if (/^[A-HJ-NP-Z]\d{4}$/.test(field)) return (10 + ALPHA5_LETTERS.indexOf(field[0])) * 10000 + Number(field.slice(1));
	return null;
}

export function tleCatalogField(id) {
	return id < 100000 ? String(id).padStart(5, "0") :
		ALPHA5_LETTERS[Math.floor(id / 10000) - 10] + String(id % 10000).padStart(4, "0");
}

const DAY_MS = 86400000;
const MAX_AGE_DAYS = 30;

export function parseTleCatalog(text) {
	if (typeof text !== "string") throw new Error("TLE catalog must be text");
	const lines = text.replace(/^\uFEFF/, "").split(/\r?\n/);
	const records = [];
	// Published lists can repeat an ID: two objects sharing one element set (the same lines under two names), or two
	// element sets for one object. A repeat with the same lines keeps the first; with other lines the page cannot tell
	// which is right, so that ID is left out (a selected one is then reported missing) instead of the whole list.
	const seen = new Map();
	const conflicting = new Set();
	let name = "";
	for (let i = 0; i < lines.length;) {
		const line = lines[i];
		if (!line.trim()) {
			i++;
			continue;
		}
		if (line.startsWith("2 ")) throw new Error("Catalog contains an unpaired TLE line 2");
		if (!line.startsWith("1 ")) {
			name = (line.startsWith("0 ") ? line.slice(2) : line).trim();
			i++;
			continue;
		}
		let line2Index = i + 1;
		while (line2Index < lines.length && !lines[line2Index].trim()) line2Index++;
		const line2 = lines[line2Index];
		if (!line2?.startsWith("2 ")) throw new Error("Catalog contains an incomplete TLE pair");
		const catalogId = tleCatalogId(line.slice(2, 7));
		if (catalogId === null) throw new Error("Catalog contains an invalid NORAD catalog ID");
		if (!name) throw new Error(`Catalog ID ${catalogId} has no satellite name`);
		const earlier = seen.get(catalogId);
		if (!earlier) {
			const record = { catalog_id: catalogId, name, line1: line, line2 };
			records.push(record);
			seen.set(catalogId, record);
		} else if (earlier.line1 !== line || earlier.line2 !== line2) {
			conflicting.add(catalogId);
		}
		name = "";
		i = line2Index + 1;
	}
	const kept = records.filter((record) => !conflicting.has(record.catalog_id));
	if (!kept.length) throw new Error("No TLE records found in the selected file");
	return kept;
}

function checksumValid(line) {
	if (line.length !== 69 || !/^\d$/.test(line[68])) return false;
	let sum = 0;
	for (const char of line.slice(0, 68)) {
		if (char >= "0" && char <= "9") sum += Number(char);
		else if (char === "-") sum++;
	}
	return sum % 10 === Number(line[68]);
}

export function tleEpochMilliseconds(line1, id) {
	const match = /^(\d{2})(\d{3})\.(\d{8})$/.exec(line1.slice(18, 32));
	if (!match) throw new Error(`NORAD ${id}: invalid TLE epoch`);
	const shortYear = Number(match[1]);
	const year = shortYear >= 57 ? 1900 + shortYear : 2000 + shortYear;
	const dayOfYear = Number(match[2]);
	const leap = year % 4 === 0 && (year % 100 !== 0 || year % 400 === 0);
	if (dayOfYear < 1 || dayOfYear > (leap ? 366 : 365)) throw new Error(`NORAD ${id}: invalid TLE epoch day`);
	return Date.UTC(year, 0, 1) + (dayOfYear - 1 + Number(`0.${match[3]}`)) * DAY_MS;
}

function validateRecord(record, now) {
	const { catalog_id: id, name, line1, line2 } = record;
	if (!Number.isInteger(id) || id < 1 || id > CATALOG_ID_MAX || !name || /[\x00-\x1f\x7f]/.test(name) ||
		new TextEncoder().encode(name).length > 48) throw new Error("Invalid satellite ID or name");
	if (line1.length !== 69 || line2.length !== 69 || !line1.startsWith("1 ") || !line2.startsWith("2 ") ||
		!checksumValid(line1) || !checksumValid(line2)) throw new Error(`NORAD ${id}: invalid TLE length or checksum`);
	if (tleCatalogId(line1.slice(2, 7)) !== id || tleCatalogId(line2.slice(2, 7)) !== id)
		throw new Error(`NORAD ${id}: TLE catalog IDs do not match`);
	if (!"UCS".includes(line1[7]) || line1[8] !== " " || line1[17] !== " " || line1[32] !== " " ||
		!/^[ 0-9A-Za-z]{8}$/.test(line1.slice(9, 17)) || !/^[ +-]\.\d{8}$/.test(line1.slice(33, 43)) ||
		!/^[ +-]\d{5}[+-]\d$/.test(line1.slice(44, 52)) || !/^[ +-]\d{5}[+-]\d$/.test(line1.slice(53, 61)) ||
		line1[43] !== " " || line1[52] !== " " || line1[61] !== " " || !/^\d$/.test(line1[62]) ||
		line1[63] !== " " || !/^\d{1,4}$/.test(line1.slice(64, 68).trim()))
		throw new Error(`NORAD ${id}: malformed TLE line 1`);
	if ([7, 16, 25, 33, 42, 51].some((index) => line2[index] !== " ") ||
		!/^(?: *\d{1,3}\.\d{4})$/.test(line2.slice(8, 16)) ||
		!/^(?: *\d{1,3}\.\d{4})$/.test(line2.slice(17, 25)) || !/^\d{7}$/.test(line2.slice(26, 33)) ||
		!/^(?: *\d{1,3}\.\d{4})$/.test(line2.slice(34, 42)) ||
		!/^(?: *\d{1,3}\.\d{4})$/.test(line2.slice(43, 51)) ||
		!/^(?:\d{2}| \d)\.\d{8}$/.test(line2.slice(52, 63)) || !/^ *\d{1,5}$/.test(line2.slice(63, 68)))
		throw new Error(`NORAD ${id}: malformed TLE line 2`);
	const epochMs = tleEpochMilliseconds(line1, id);
	const ageDays = (now - epochMs) / DAY_MS;
	if (ageDays < -1 || ageDays > MAX_AGE_DAYS) throw new Error(`NORAD ${id}: TLE is outside the 30-day age limit`);
	const angles = [line2.slice(8, 16), line2.slice(17, 25), line2.slice(34, 42), line2.slice(43, 51)].map(Number);
	const eccentricity = Number(`0.${line2.slice(26, 33)}`);
	const meanMotion = Number(line2.slice(52, 63));
	if (angles.some((value, i) => !Number.isFinite(value) || value < 0 || value >= (i === 0 ? 180 : 360)) ||
		eccentricity < 0 || eccentricity >= 1 || !Number.isFinite(meanMotion) || meanMotion <= 0)
		throw new Error(`NORAD ${id}: orbital value is outside its valid range`);
}

export function buildTleBundle(catalog, selectedIds,
	{ now = new Date(), provider = AMSAT_BULLETIN, profiles: suppliedProfiles = [] } = {}) {
	const selected = [...new Set(selectedIds)].sort((a, b) => a - b);
	if (!selected.length) throw new Error("Select at least one satellite");
	if (selected.length > MAX_SELECTED_PROFILES) throw new Error(`Select no more than ${MAX_SELECTED_PROFILES} satellites`);
	const byId = new Map(catalog.map((record) => [record.catalog_id, record]));
	const missing = selected.filter((id) => !byId.has(id));
	if (missing.length) throw new Error(`Catalog is missing selected IDs: ${missing.join(", ")}`);
	const catalogProfiles = new Map(SATELLITES.map((satellite) => [satellite.id, {
	catalog_id: satellite.id, rx_hz: satellite.rxHz, tx_hz: satellite.txHz, tx_tone_tenths: satellite.toneHz,
	}]));
	const profileOverrides = new Map(suppliedProfiles.map((profile) => [profile.catalog_id, profile]));
	const time = now instanceof Date ? now.getTime() : Number(now);
	if (!Number.isFinite(time)) throw new Error("Invalid bundle timestamp");
	const records = selected.map((id) => {
		const record = byId.get(id);
		validateRecord(record, time);
		return { catalog_id: record.catalog_id, name: record.name, line1: record.line1, line2: record.line2 };
	});
	const profiles = selected.map((id) => {
		const profile = profileOverrides.get(id) || catalogProfiles.get(id);
		if (!profile || profile.catalog_id !== id || !Number.isInteger(profile.rx_hz) || profile.rx_hz <= 0 ||
		    profile.rx_hz >= 1000000000 || !Number.isInteger(profile.tx_hz) || profile.tx_hz < 0 ||
		    profile.tx_hz >= 1000000000 || !Number.isInteger(profile.tx_tone_tenths) ||
		    profile.tx_tone_tenths < 0 ||
		    (profile.tx_tone_tenths !== 0 && (profile.tx_hz === 0 || profile.tx_tone_tenths < 600 ||
		     profile.tx_tone_tenths > 2600)))
			throw new Error(`NORAD ${id}: enter valid RX, TX, and tone frequencies`);
		return { catalog_id: id, rx_hz: profile.rx_hz, tx_hz: profile.tx_hz,
			tx_tone_tenths: profile.tx_tone_tenths };
	});
	return {
		schema_version: 3,
		provider,
		fetched_at: new Date(time).toISOString().replace(/\.\d{3}Z$/, "Z"),
		profile_ids: selected,
		profiles,
		records,
	};
}