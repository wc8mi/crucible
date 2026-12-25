// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The site has no transmit power calibration: a radio that reports PA_TUNE or PA_LEVEL_GUIDE is offered nothing, and no
// site script knows the debug link's PATUNE command. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { readdirSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";

import { CMD } from "../static/js/flasher/link.js";

const site = new URL("../", import.meta.url);
const walk = (dir) => readdirSync(new URL(dir, site), { recursive: true })
	.map((f) => join(fileURLToPath(new URL(dir, site)), f));

test("no script, style or string of the site is about power tuning", () => {
	const files = [...walk("static/js/"), ...walk("static/css/"), ...walk("i18n/")].filter((f) => /\.(m?js|css|json)$/.test(f));
	assert.ok(files.length > 50, `${files.length} files`);
	const found = files.filter((f) => /patune|pa_tune|pa_level|pa-level|power tuning/i.test(readFileSync(f, "utf8")));
	assert.deepEqual(found, []);
});

test("the site's debug link has no PATUNE command", () => {
	assert.ok(!Object.values(CMD).includes(0x29));
});
