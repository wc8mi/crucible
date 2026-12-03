// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// A connected firmware's actual power levels, including build variants and frequency-dependent labels.

export function powerProfile(text) {
	const kv = Object.fromEntries(text.split(/\r?\n/).filter((line) => line.includes("=")).map((line) => {
		const at = line.indexOf("=");
		return [line.slice(0, at), line.slice(at + 1)];
	}));
	const count = Number(kv.power_count), defaultLevel = Number(kv.power_default);
	const names = (kv.power_base_names || "").split("/");
	if (!Number.isInteger(count) || count < 1 || count > 10 || names.length !== count || names.some((n) => !n)) return null;
	const bands = [];
	for (const entry of (kv.power_bands || "").split(",").filter(Boolean)) {
		const match = /^(\d+)-(\d+):(.+)$/.exec(entry);
		if (!match) return null;
		const lo = Number(match[1]), hi = Number(match[2]), labels = match[3].split("/");
		if (lo > hi || labels.length !== count || labels.some((n) => !n)) return null;
		bands.push({ lo, hi, names: labels });
	}
	const profile = { names, bands, defaultLevel: Number.isInteger(defaultLevel) && defaultLevel >= 0 && defaultLevel < count ? defaultLevel : null };
	if (kv.power_bytes) {
		const bytes = kv.power_bytes.split("/").map(Number);
		if (!validBytes(bytes, count)) return null;
		profile.bytes = bytes;
	}
	return profile;
}

// A board's own power scale (board_t.power_bytes, radios.json profile "bytes"): one byte 1-10 per level, rising
export function validBytes(bytes, count) {
	return Array.isArray(bytes) && bytes.length === count && bytes.every((b, i) => Number.isInteger(b) && b >= 1 && b <= 10 && (i === 0 || b > bytes[i - 1]));
}

// Match hal/board.h board_power_byte / board_power_level: the stored byte is a portable ten-step scale, spread over
// boards with fewer than nine levels. bytes (a board's power_bytes): each level's byte, and a byte reads as the highest
// level whose byte is not above it, so a board whose levels changed keeps stored channels at their power or lower.
export function powerByte(level, count, bytes = null) {
	if (bytes && level < bytes.length) return bytes[level];
	return count < 2 || count >= 9 ? level + 1 : Math.floor((level * 9 + Math.floor((count - 1) / 2)) / (count - 1)) + 1;
}
export function powerLevel(byte, count, bytes = null) {
	if (bytes && bytes.length) {
		let level = 0;
		while (level + 1 < bytes.length && bytes[level + 1] <= byte) level++;
		return level;
	}
	return count >= 9 ? Math.min(byte - 1, count - 1) : Math.floor(((Math.min(byte, 10) - 1) * (count - 1) + 4) / 9);
}

export function powerNames(profile, hz) {
	return profile.bands.find((b) => hz >= b.lo && hz <= b.hi)?.names || profile.names;
}

export function radioPowerOptions(t, profile, row = {}, rows = null) {
	const count = profile.names.length;
	const names = (rows || [row]).map((r) => powerNames(profile, r.txHz));
	const label = (level) => [...new Set(names.map((n) => n[level]))].join(" / ");
	const inherited = profile.defaultLevel == null ? "" : ` (${label(profile.defaultLevel)})`;
	const opts = [[0, t("editor.power.default") + inherited]];
	for (let level = 0; level < count; level++) {
		// Keep an imported equivalent byte intact when opening or saving a form without changing Power.
		const current = !rows && Number.isInteger(row.power) && row.power > 0 && row.power <= 10 && powerLevel(row.power, count, profile.bytes) === level;
		opts.push([current ? row.power : powerByte(level, count, profile.bytes), label(level)]);
	}
	return opts;
}
