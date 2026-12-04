// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Zone membership in the Codeplug Editor: the one place a channel joins a zone, so every editor action keeps the
// radio's limit of LIMITS.zoneChannels (80) channels in a zone (records.js).

import { LIMITS } from "./records.js";

// A zone's priority channel (docs/spec/codeplug-settings.md, key 0x1E00): key 0x1E00 + the zone's record slot, the
// channel's number as 2 bytes little-endian. In the model a zone's `priority` is one of its channels, or null
export const ZONE_PRIO_KEY = 0x1E00;
export const ZONE_PRIO_SLOTS = 0x100;
const isPrioKey = (key) => key >= ZONE_PRIO_KEY && key < ZONE_PRIO_KEY + ZONE_PRIO_SLOTS;

// The zones' priority channels from the settings area's entries, once the zones are read with their slots. A key
// whose channel is not in its zone is no priority, as on the radio
export function readZonePriority(zones, entries) {
	for (const z of zones) {
		const e = entries.find((x) => x.key === ZONE_PRIO_KEY + z.slot);
		const n = e && e.value.length >= 2 ? e.value[0] | (e.value[1] << 8) : 0;
		z.priority = (n && z.channels.find((c) => c && c.number === n)) || null;
	}
}

// The priority keys the model's zones need, written with set(key, value) and removed with del(key): zones are
// written packed in model order (model.js), so zone i's key is 0x1E00 + i
export function writeZonePriority(zones, entries, set, del) {
	const want = new Map();
	zones.slice(0, LIMITS.zones).forEach((z, i) => {
		const c = z.priority;
		if (c && c.number && z.channels.includes(c)) want.set(ZONE_PRIO_KEY + i, new Uint8Array([c.number & 0xFF, c.number >> 8]));
	});
	for (const e of entries) if (isPrioKey(e.key) && !want.has(e.key)) del(e.key);
	for (const [key, v] of want) set(key, v);
}

export const zoneFull = (zone) => zone.channels.length >= LIMITS.zoneChannels;

// Put `channel` in `zone`, right after `after` when that is in the zone, else at the end. False, and no change, when
// the channel is in the zone already or the zone is full
export function joinZone(zone, channel, after = null) {
	if (zone.channels.includes(channel) || zoneFull(zone)) return false;
	const i = after == null ? -1 : zone.channels.indexOf(after);
	if (i < 0) zone.channels.push(channel);
	else zone.channels.splice(i + 1, 0, channel);
	return true;
}

// Take `channel` out of `zone`. False when it was not in it
export function leaveZone(zone, channel) {
	const i = zone.channels.indexOf(channel);
	if (i < 0) return false;
	zone.channels.splice(i, 1);
	if (zone.priority === channel) zone.priority = null;
	return true;
}
