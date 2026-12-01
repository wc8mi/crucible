// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Zone membership in the Codeplug Editor: the one place a channel joins a zone, so every editor action keeps the
// radio's limit of LIMITS.zoneChannels (80) channels in a zone (records.js).

import { LIMITS } from "./records.js";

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
	return true;
}
