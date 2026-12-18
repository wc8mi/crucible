// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Theme editor's formats and transfer (static/js/theme-pack.js, docs/spec/theme-packs.md): the same packs as
// tools/theme_pack.py makes from themes/, saved to and read from the theme area of tests/host/cpsSim, the radio's own
// CPS-fast code on the host, through codeplug/fastlink.js.

import { test } from "node:test";
import assert from "node:assert/strict";
import { execFileSync, spawn } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

import {
	COLOR_FIELDS, ThemePackError, decodePack, encodePack, hexOf565, loadThemes, parseSource, saveThemes, toRgb565, toSource,
	transferError,
} from "../static/js/theme-pack.js";
import { FastError, FastLink, REASON } from "../static/js/codeplug/fastlink.js";
import { Link } from "../static/js/flasher/link.js";
import { concat } from "../static/js/flasher/bytes.js";

const DIR = process.env.RFOUNDRY_SITE_FIXTURES || "build/site-tests";
const fx = JSON.parse(readFileSync(join(DIR, "codeplug.json"), "utf8"));
const presets = readFileSync("themes/radio-theme-presets.json", "utf8");
const themes = parseSource(presets);

test("the pack is the one tools/theme_pack.py builds", () => {
	const d = mkdtempSync(join(tmpdir(), "rfoundry-theme-"));
	try {
		const out = join(d, "p.rftheme");
		execFileSync("python3", ["tools/theme_pack.py", "build", "themes/radio-theme-presets.json", out]);
		assert.deepEqual(encodePack(themes), new Uint8Array(readFileSync(out)));
	} finally {
		rmSync(d, { recursive: true });
	}
});

test("a pack and a source file come back as they were", () => {
	assert.deepEqual(parseSource(toSource(themes)), themes);
	const back = decodePack(encodePack(themes));
	assert.deepEqual(back.map((t) => t.name), themes.map((t) => t.name));
	for (const [i, t] of back.entries())
		for (const f of COLOR_FIELDS) assert.equal(t.colors[f], hexOf565(toRgb565(themes[i].colors[f])), `${t.name} ${f}`);
	// a second trip changes nothing
	assert.deepEqual(decodePack(encodePack(back)), back);
});

test("bad files are refused", () => {
	const pack = encodePack(themes);
	const flipped = pack.slice();
	flipped[30] ^= 1;
	for (const bad of [pack.subarray(0, pack.length - 1), concat(pack, new Uint8Array(1)), flipped, new Uint8Array(8)])
		assert.throws(() => decodePack(bad), ThemePackError);
	const doc = JSON.parse(presets);
	const source = (edit) => {
		const d = structuredClone(doc);
		edit(d);
		return JSON.stringify(d);
	};
	for (const edit of [
		(d) => { d.version = 2; },
		(d) => { d.themes = []; },
		(d) => { d.themes = Array.from({ length: 11 }, (_, i) => ({ ...d.themes[0], name: `T${i}` })); },
		(d) => { d.themes[0].name = "é".repeat(12); },
		(d) => { d.themes[1].name = d.themes[0].name.toUpperCase(); },
		(d) => { delete d.themes[0].colors.bg; },
		(d) => { d.themes[0].colors.bg = "red"; },
		(d) => { d.themes[0].colors.extra = "#000000"; },
		(d) => { d.themes[0].extra = 1; },
	]) assert.throws(() => parseSource(source(edit)), ThemePackError);
	assert.throws(() => parseSource("{"), ThemePackError);
});

// cpsSim on its stdin and stdout as a serial stream
function simRadio() {
	const p = spawn(fx.cpssim, ["--populate"], { stdio: ["pipe", "pipe", "inherit"] });
	const s = {
		buf: new Uint8Array(0),
		clear() { this.buf = new Uint8Array(0); },
		take(n) { this.buf = this.buf.slice(n); },
		async write(bytes) { p.stdin.write(Buffer.from(bytes)); },
		async waitFor(find, timeout) {
			const until = Date.now() + timeout;
			for (;;) {
				const got = find(this.buf);
				if (got !== undefined) return got;
				if (Date.now() >= until) return null;
				await new Promise((r) => setTimeout(r, 2));
			}
		},
	};
	p.stdout.on("data", (d) => { s.buf = concat(s.buf, new Uint8Array(d)); });
	return { fast: new FastLink(new Link(s)), close: () => new Promise((r) => { p.on("close", r); p.stdin.end(); }) };
}

test("themes are saved to the radio, read back and removed", async () => {
	const radio = simRadio();
	try {
		assert.equal((await radio.fast.info()).theme, 4096);
		assert.deepEqual(await loadThemes(radio.fast), []);
		await saveThemes(radio.fast, themes);
		assert.deepEqual(await loadThemes(radio.fast), decodePack(encodePack(themes)));
		await saveThemes(radio.fast, themes.slice(0, 1));
		assert.equal((await loadThemes(radio.fast)).length, 1);
		await saveThemes(radio.fast, null);
		assert.deepEqual(await loadThemes(radio.fast), []);
	} finally {
		await radio.close();
	}
});

test("a radio without a theme area says so", async () => {
	const fast = { limits: { theme: 0 } };
	await assert.rejects(loadThemes(fast), ThemePackError);
});

test("source files drop spaces around names and colors, as RadioFoundry does", () => {
	const doc = JSON.parse(presets);
	doc.themes = doc.themes.slice(0, 1).map((t) => ({
		name: ` ${t.name} `,
		colors: Object.fromEntries(COLOR_FIELDS.map((f) => [f, ` ${t.colors[f]} `])),
	}));
	const got = parseSource(JSON.stringify(doc));
	assert.equal(got[0].name, themes[0].name);
	for (const f of COLOR_FIELDS) assert.equal(got[0].colors[f], themes[0].colors[f].toUpperCase());
});

test("a damaged pack on the radio is named as radio_damaged", async () => {
	const bad = new Uint8Array(4096).fill(0xFF);
	bad.set(encodePack(themes));
	bad[30] ^= 1;
	const fast = { limits: { theme: 4096, writable: true }, read: async () => bad };
	await assert.rejects(loadThemes(fast), (e) => e instanceof ThemePackError && e.translationKey === "tools.theme.err.radio_damaged");
});

test("a read-only radio refuses a save", async () => {
	const fast = { limits: { theme: 4096, writable: false } };
	await assert.rejects(saveThemes(fast, themes), (e) => e instanceof ThemePackError && e.translationKey === "tools.theme.err.storage");
});

test("saveThemes reports writing then verifying", async () => {
	const radio = simRadio();
	const steps = [];
	try {
		await radio.fast.info();
		await saveThemes(radio.fast, themes.slice(0, 1), (s) => steps.push(s));
		assert.deepEqual(steps, ["writing", "verifying"]);
	} finally {
		await radio.close();
	}
});

test("transferError maps FastError statuses the editor shows", () => {
	assert.deepEqual(transferError(new FastError("info", "no answer")), { key: "tools.theme.err.no_answer", params: {} });
	assert.deepEqual(transferError(new FastError("begin", 3)), { key: "tools.theme.err.busy", params: {} });
	assert.deepEqual(transferError(new FastError("write", 5, REASON.DATA)), { key: "tools.theme.err.refused", params: {} });
	assert.deepEqual(transferError(new FastError("write", 5, REASON.FLASH)), { key: "tools.theme.err.flash", params: {} });
	assert.equal(transferError(new Error("other")), null);
	assert.equal(transferError(new ThemePackError("tools.theme.err.verify")), null);
});
