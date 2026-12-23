// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Prints what the Codeplug Editor's layout check (detect.js classify) says of each flat image named on the command
// line, as one JSON object per file: {layout, good, bad}. The CHIRP driver's host test (chirpDriverTest.py) compares the
// driver's layout lock with it, so the oracle is the editor's code and not the driver's.
import { readFileSync } from "node:fs";
import { classify } from "../static/js/codeplug/detect.js";

const out = {};
for (const path of process.argv.slice(2)) {
	const c = classify(new Uint8Array(readFileSync(path)));
	out[path] = { layout: c.layout, good: c.good, bad: c.bad };
}
console.log(JSON.stringify(out));
