// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Portable power bytes select the same actual level that firmware resolves, without rewriting imported aliases.
import { test } from "node:test";
import assert from "node:assert/strict";
import { powerProfile, powerByte, powerLevel, radioPowerOptions } from "../static/js/codeplug/power.js";
import { columns, powerOptions } from "../static/js/editor/views.js";
import { CpsSerial } from "../static/js/codeplug/transport.js";
import { FakeCpsRadio } from "../static/js/codeplug/fakecps.js";
import { empty } from "../static/js/codeplug/model.js";
const t = (key) => key;
const profile = powerProfile("power_count=5\npower_default=2\npower_base_names=100mW/1W/5W/25W/45W\npower_bands=136000000-174000000:250mW/1W/5W/25W/50W,400000000-480000000:100mW/1W/5W/25W/45W\n");

test("complete runtime metadata is required; older and malformed replies fall back", () => {
	assert.equal(powerProfile("power_count=5\npower_names=L-/L/M/M+/H"), null);
	assert.equal(powerProfile("power_count=2\npower_base_names=L/H\npower_bands=9-1:L/H"), null);
	assert.equal(powerProfile("power_count=2\npower_base_names=L/H\npower_bands=1-9:L"), null);
	assert.equal(powerOptions(t).length, 11);
	assert.equal(profile.names.length, 5);
});

test("canonical bytes round-trip every supported level for one through ten levels", () => {
	for (let count = 1; count <= 10; count++) {
		for (let level = 0; level < count; level++) {
			const byte = powerByte(level, count);
			assert.ok(byte >= 1 && byte <= 10);
			assert.equal(powerLevel(byte, count), level);
		}
	}
	assert.deepEqual([0, 1, 2, 3, 4].map((level) => powerByte(level, 5)), [1, 3, 6, 8, 10]);
});

test("channel choices use TX-band labels and resolve the configured radio default", () => {
	const vhf = radioPowerOptions(t, profile, { txHz: 145000000 });
	const uhf = radioPowerOptions(t, profile, { txHz: 435000000 });
	assert.deepEqual(vhf[0], [0, "editor.power.default (5W)"]);
	assert.deepEqual(vhf.at(-1), [10, "50W"]);
	assert.deepEqual(uhf.at(-1), [10, "45W"]);
	assert.equal(vhf[1][1], "250mW");
	assert.equal(uhf[1][1], "100mW");
	const col = columns("channels", empty(), t, { power: profile }).find((c) => c.key === "power");
	assert.equal(col.format(10, { power: 10, txHz: 145000000, rxOnly: false }), "50W");
	assert.equal(col.format(10, { power: 10, txHz: 435000000, rxOnly: false }), "45W");
});

test("an imported noncanonical byte remains selected without duplicate level choices", () => {
	for (let byte = 1; byte <= 10; byte++) {
		const options = radioPowerOptions(t, profile, { txHz: 435000000, power: byte });
		assert.equal(options.length, 6);
		assert.equal(options.filter(([value]) => value === byte).length, 1);
		assert.equal(new Set(options.slice(1).map(([, label]) => label)).size, 5);
	}
});

test("mixed-band bulk editing labels both outputs and uses canonical bytes", () => {
	const col = columns("channels", empty(), t, { power: profile }).find((c) => c.key === "power");
	const options = col.bulkOptions([{ txHz: 145000000, power: 2 }, { txHz: 435000000, power: 4 }]);
	assert.deepEqual(options[1], [1, "250mW / 100mW"]);
	assert.deepEqual(options.at(-1), [10, "50W / 45W"]);
});


const testRadios = [{ id: "test", codeplug: { names: ["Test"], base: 0, end: 0xE00000 } }];
const powerView = "section=power\npower_count=2\npower_default=1\npower_base_names=L/H\npower_bands=\n";
const identifyPower = async (views) => {
	const radio = new FakeCpsRadio({ board: "Test", views });
	const tr = new CpsSerial(radio.stream());
	await tr.identify(testRadios);
	await tr.link.s.close();
	return tr.power;
};

test("CPS identification discovers the dedicated power view on main and after fork extras", async () => {
	for (const views of [
		{ 39: { text: powerView } },
		{ 39: { text: "section=dmr_tx_audio\npower_count=9\n", next: 40 }, 40: { text: powerView } },
	]) assert.deepEqual(await identifyPower(views), { names: ["L", "H"], bands: [], defaultLevel: 1 });
});

test("legacy BAD_ARG, unrelated sections and invalid next links keep generic power choices", async () => {
	for (const views of [
		{},
		{ 39: { text: powerView.replace("section=power", "section=other") } },
		{ 39: { text: "section=other\n", next: 39 } },
		{ 39: { text: "section=other\n", next: 0 } },
	]) assert.equal(await identifyPower(views), null);
});

test("optional power discovery stops after eight appended sections", async () => {
	const views = {};
	for (let section = 39; section <= 47; section++) views[section] = { text: section === 47 ? powerView : "section=other\n", next: section + 1 };
	assert.equal(await identifyPower(views), null);
});

test("a sixth level: each level keeps its own byte, and an older five-level byte lands on a sensible level", () => {
	const six = ["100mW", "1W", "5W", "10W", "25W", "45W"];
	assert.deepEqual(six.map((_, l) => powerByte(l, 6)), [1, 3, 5, 6, 8, 10]);
	for (let l = 0; l < 6; l++) assert.equal(powerLevel(powerByte(l, 6), 6), l);
	// what a five-level build wrote (100mW 1W 5W 25W 45W): only 5 W moves, one step up to 10 W
	assert.deepEqual([0, 1, 2, 3, 4].map((l) => six[powerLevel(powerByte(l, 5), 6)]), ["100mW", "1W", "10W", "25W", "45W"]);
	// qdmr's min, low, mid, high, max
	assert.deepEqual([1, 3, 6, 9, 10].map((b) => six[powerLevel(b, 6)]), ["100mW", "1W", "10W", "25W", "45W"]);
});

// A board's own scale (board_t.power_bytes): five levels over the bytes its earlier six were stored with
test("power_bytes: every byte reads as the highest level not above it, and a level writes its own byte", () => {
	const bytes = [1, 5, 6, 8, 10];
	const want = [null, 0, 0, 0, 0, 1, 2, 2, 3, 3, 4];
	for (let b = 1; b <= 10; b++) assert.equal(powerLevel(b, 5, bytes), want[b], `byte ${b}`);
	assert.equal(powerLevel(0xff, 5, bytes), 4);
	assert.deepEqual([0, 1, 2, 3, 4].map((l) => powerByte(l, 5, bytes)), bytes);
	// the old six levels (1, 3, 5, 6, 8, 10): 1 W (byte 3) goes down to -L, the rest keep their level
	assert.deepEqual([1, 3, 5, 6, 8, 10].map((b) => powerLevel(b, 5, bytes)), [0, 0, 1, 2, 3, 4]);
	// without a table, the spread as before
	assert.deepEqual([1, 3, 5, 6, 8, 10].map((b) => powerLevel(b, 5)), [0, 1, 2, 2, 3, 4]);
});

test("power_bytes from the radio: parsed, and refused when not one rising byte 1-10 per level", () => {
	const p = powerProfile("power_count=5\npower_default=1\npower_base_names=-L/L/M/H/H+\npower_bands=\npower_bytes=1/5/6/8/10\n");
	assert.deepEqual(p.bytes, [1, 5, 6, 8, 10]);
	assert.deepEqual(p.names, ["-L", "L", "M", "H", "H+"]);
	assert.equal(powerProfile("power_count=5\npower_base_names=-L/L/M/H/H+\npower_bytes=1/5/5/8/10\n"), null);
	assert.equal(powerProfile("power_count=5\npower_base_names=-L/L/M/H/H+\npower_bytes=1/5/6/8\n"), null);
	assert.equal(powerProfile("power_count=5\npower_base_names=-L/L/M/H/H+\n").bytes, undefined);
	// the editor's choices write the table's bytes, and keep an imported byte that reads as the same level
	const opts = radioPowerOptions((k) => k, p, { power: 3, txHz: 446000000 });
	assert.deepEqual(opts.slice(1).map(([b]) => b), [3, 5, 6, 8, 10]);
	assert.deepEqual(opts.slice(1).map(([, l]) => l), ["-L", "L", "M", "H", "H+"]);
});
