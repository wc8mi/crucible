// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Which Crucible radios ship the power calibration menu (docs/spec/ui.md 2.8): each radio's build, from make, against
// crucible.toml [pa_menu]. The menu is the only power calibration: the Codeplug Editor has none (item 134, Dave,
// 2026-12-23). Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { spawnSync } from "node:child_process";
import { readdirSync, readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";

const ROOT = fileURLToPath(new URL("../..", import.meta.url));

// A build's switches that are on, from make; null without make
function buildConfig(board, ...vars) {
	const r = spawnSync("make", ["-s", "-C", ROOT, `BOARD=${board}`, ...vars, "print-config"], { encoding: "utf8" });
	if (r.status !== 0) return null;
	return new Set(r.stdout.split(/\s+/).filter((kv) => kv.endsWith("=y")).map((kv) => kv.slice(0, -2)));
}

// crucible.toml [pa_menu] boards: the radios whose builds ship the calibration menu
function menuBoards(toml) {
	const m = toml.match(/^\[pa_menu\]\s*\nboards = (\[[^\]]*\])/m);
	assert.ok(m, "crucible.toml [pa_menu] boards");
	return JSON.parse(m[1]);
}

// Which radio is pinned by crucible.toml [pa_menu], by board, so the menu moving to another board in config/crucible.mk
// alone fails here
test("Power calibration menu: on by default on the radios crucible.toml names, and on no other", (t) => {
	const toml = readFileSync(new URL("../../crucible.toml", import.meta.url), "utf8");
	const boards = JSON.parse(toml.match(/^\[radios\]\s*\nboards = (\[[^\]]*\])/m)[1]);
	const shipped = [];
	for (const board of boards) {
		const on = buildConfig(board);
		if (on === null) return t.skip("make print-config is not available");
		if (on.has("PA_LEVEL_MENU")) shipped.push(board);
		assert.ok(!buildConfig(board, "CONFIG_PA_LEVEL_MENU=n").has("PA_LEVEL_MENU"), `${board}: the menu switched off`);
	}
	assert.deepEqual(shipped, menuBoards(toml));
});

test("Codeplug Editor: no power calibration left in the page, its strings or the link", () => {
	const read = (p) => readFileSync(new URL(p, import.meta.url), "utf8");
	for (const p of ["../static/js/editor/app.js", "../static/js/flasher/link.js", "../static/js/codeplug/fakecps.js"]) {
		assert.doesNotMatch(read(p), /patune|power tuning/i, p);
	}
	for (const l of ["en", "es", "it", "zh"]) assert.doesNotMatch(read(`../i18n/${l}.json`), /editor\.patune\./, l);
});

// Review of 5a7c0cf66, finding 1: the menu on a radio that doesn't ship it is an explicit override only. Every other
// Crucible radio leaves it off by default and out of its maximal build. A board whose override was measured says so
// in its board.mk, where the override would be made: not shipped, and what the stack check found short. config/crucible.mk
// names each such board, and so does the radio's hardware page
test("Power calibration menu: shipped on its own radios only, a measured override documented as not shipped", (t) => {
	const toml = readFileSync(new URL("../../crucible.toml", import.meta.url), "utf8");
	const boards = JSON.parse(toml.match(/^\[radios\]\s*\nboards = (\[[^\]]*\])/m)[1]);
	const pinned = menuBoards(toml);
	const mk = readFileSync(new URL("../../config/crucible.mk", import.meta.url), "utf8");
	const noted = [];
	for (const board of boards.filter((b) => !pinned.includes(b))) {
		const on = buildConfig(board);
		if (on === null) return t.skip("make print-config is not available");
		assert.ok(!on.has("PA_LEVEL_MENU"), `${board}: the menu by default`);
		const r = spawnSync("make", ["-s", "-C", ROOT, `BOARD=${board}`, "print-maximal-skip"], { encoding: "utf8" });
		assert.equal(r.status, 0, `${board}: print-maximal-skip`);
		assert.ok(r.stdout.split(/\s+/).includes("PA_LEVEL_MENU"), `${board}: the menu in its maximal build`);
		const own = readFileSync(new URL(`../../boards/${board}/board.mk`, import.meta.url), "utf8");
		if (!/CONFIG_PA_LEVEL_MENU=y/.test(own)) continue;
		const m = own.match(/calibration menu \(CONFIG_PA_LEVEL_MENU[^]*?not shipped[^]*?CONFIG_PA_LEVEL_MENU=y[^]*?stack check[^]*?host task is (\d+) bytes short and the UI task (\d+)/);
		assert.ok(m, `${board}/board.mk: the override's note`);
		noted.push(board);
		const short = new RegExp(`\\(${board}\\)[^]*?host task ${m[1]} bytes\\s*\\n?#?\\s*short and the UI task ${m[2]}`);
		assert.match(mk, short, `config/crucible.mk on ${board}`);
		const page = readdirSync(new URL("../../docs/spec/", import.meta.url)).filter((f) => f.startsWith("hardware-"))
			.map((f) => readFileSync(new URL(`../../docs/spec/${f}`, import.meta.url), "utf8"))
			.find((d) => d.includes(`\`${board}\``) && d.includes("explicit `CONFIG_PA_LEVEL_MENU=y`"));
		assert.ok(page && page.includes(`the host task is ${m[1]} bytes short and the UI task ${m[2]}`), `${board}: its hardware page`);
	}
	assert.ok(noted.length >= 1, "a board with a measured override");
});
