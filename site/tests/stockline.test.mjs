// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke

import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";
import { runInNewContext } from "node:vm";

import { powerCheck, stockPower } from "../static/js/flasher/stockline.js";

const dir = process.env.RFOUNDRY_SITE_FIXTURES || "build/site-tests";
const radios = JSON.parse(readFileSync(join(dir, "radios.json"), "utf8")).radios;
const radio = radios.find((r) => r.flash.build_options?.some((o) => o.name === "POWER"));
const option = radio.flash.build_options.find((o) => o.name === "POWER");
const versions = radio.flash.stock_versions;
const manifest = (power) => ({ build_options: { POWER: power }, image: { sha256: "image" } });
const power = (chosen, stockVersion, more) => powerCheck(option, { chosen, stockVersion, versions, manifest: manifest(chosen), ...more });

test("POWER: known stock versions advise both ways and Plus covers both power ratings", () => {
	assert.equal(power("5w", "10W V19.74 CSV").mismatch, true);
	assert.equal(power("10w", "V19.74 CSV").mismatch, true);
	assert.equal(power("5w", "V119.33 CSV AES 256").mismatch, false);
	assert.equal(power("10w", "10W V219.74 CSV AES 255").mismatch, false);
	assert.equal(power("5w", "unlisted").hint, null);
	assert.equal(power("5w", null).hint, null);
	assert.equal(stockPower(versions, "10W V119.33 CSV AES 256"), null, "an unlisted 10 W version cannot match the 5 W suffix");
});

test("POWER: verify the final manifest for packaged images and keep recovery evidence advisory", () => {
	assert.equal(power("5w", "V19.74 CSV", { manifest: manifest("10w") }).wrongImage, true);
	assert.equal(power("5w", null, { manifest: {} }).wrongImage, true);
	assert.equal(power("5w", null, { manifest: { dev_build: true } }).wrongImage, false);
	assert.equal(power("5w", null, { manifest: { dev_build: true } }).verified, false);
	assert.equal(power(null, null, { manifest: manifest("10w") }).wrongImage, true);
	const restore = power(null, null, { restore: true, restoreVersion: "MD-UV380 10 W V19.74 CSV" });
	assert.equal(restore.power, "10 W");
	assert.equal(restore.verified, false);
	assert.equal(restore.wrongImage, false);
	assert.equal(power(null, null, { restore: true }).power, null);
	assert.equal(powerCheck(null, {}), null);
});

test("POWER: final confirmation can honor the physical label and is scoped to unchanged write inputs", () => {
	const src = readFileSync(new URL("../static/js/flasher/app.js", import.meta.url), "utf8");
	const keys = [];
	const S = { radio, board: {}, now: { kind: "stock", version: "10W V19.74 CSV" }, buildOptions: { POWER: "5w" },
		firmware: { manifest: manifest("5w") } };
	let answer = true;
	const app = runInNewContext([src.slice(src.indexOf("const powerOption"), src.indexOf("// connections (real or simulated)")),
		"({ powerProof, samePowerProof, confirmPower })"].join("\n"), {
		S, buildOptions: () => S.radio.flash.build_options || [], powerCheck,
		t: (key, args) => { keys.push([key, args]); return key; },
		window: { confirm: () => answer },
	});
	const install = { task: "install" };
	const proof = app.powerProof(install);
	assert.ok(app.confirmPower(proof));
	assert.deepEqual(keys.map(([key]) => key), ["flash.power.confirm", "flash.power.stock_hint"]);
	answer = false;
	assert.equal(app.confirmPower(proof), false);
	assert.ok(app.samePowerProof(proof, install));

	for (const [key, newValue] of [["radio", { ...radio }], ["firmware", { manifest: manifest("5w") }],
		["now", { kind: "stock", version: "V19.74 CSV" }], ["buildOptions", { POWER: "10w" }],
		["stock", { info: { known: "V19.74 CSV" } }]]) {
		const previous = S[key];
		S[key] = newValue;
		assert.equal(app.samePowerProof(proof, install), false, key);
		S[key] = previous;
	}
	S.firmware.manifest.build_options.POWER = "10w";
	assert.equal(app.samePowerProof(proof, install), false, "in-place change of the final manifest invalidates confirmation");
	assert.throws(() => app.confirmPower(app.powerProof(install)), /flash.power.wrong_image/);
	const restore = { task: "restore", source: "stock" };
	S.stock = { info: { known: "MD-UV380 10 W V19.74 CSV" } };
	assert.equal(app.powerProof(restore).check.power, "10 W");
	const re = app.powerProof(restore);
	S.stock.info.known = "MD-UV380 V19.74 CSV";
	assert.ok(!app.samePowerProof(re, restore));
});
