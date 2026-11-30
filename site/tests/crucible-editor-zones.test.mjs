// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Zone membership in the Codeplug Editor (static/js/codeplug/zones.js). Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";

import { joinZone, leaveZone, zoneFull } from "../static/js/codeplug/zones.js";
import { newChannel } from "../static/js/codeplug/model.js";

const channels = (n) => Array.from({ length: n }, (_, i) => newChannel({ name: `C${i + 1}`, number: i + 1 }));

test("joinZone: after a member, else at the end; never twice", () => {
	const [a, b, c] = channels(3);
	const z = { name: "Z", channels: [a, b] };
	assert.equal(joinZone(z, c, a), true);
	assert.deepEqual(z.channels, [a, c, b]);
	assert.equal(joinZone(z, c), false, "already in");
	assert.deepEqual(z.channels, [a, c, b]);
	const y = { name: "Y", channels: [] };
	assert.equal(joinZone(y, a, b), true, "after a channel not in the zone: at the end");
	assert.deepEqual(y.channels, [a]);
});

test("joinZone: a zone of 80 channels is full and takes no more", () => {
	const all = channels(81);
	const z = { name: "F", channels: all.slice(0, 79) };
	assert.equal(zoneFull(z), false);
	assert.equal(joinZone(z, all[79]), true);
	assert.equal(zoneFull(z), true);
	assert.equal(joinZone(z, all[80]), false);
	assert.equal(z.channels.length, 80);
});

test("leaveZone: takes the channel out, false when it was not in", () => {
	const [a, b] = channels(2);
	const z = { name: "Z", channels: [a, b] };
	assert.equal(leaveZone(z, a), true);
	assert.deepEqual(z.channels, [b]);
	assert.equal(leaveZone(z, a), false);
	assert.deepEqual(z.channels, [b]);
});
