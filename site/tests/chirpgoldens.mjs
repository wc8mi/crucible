// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Writes the Codeplug Editor's golden codeplugs (site/tests/cpgoldens.mjs: synthetic, never a radio's) as flat images,
// one <name>.bin each, into the directory in argv[2]. The CHIRP driver's host test (chirpDriverTest.py) reads them.
import { writeFileSync, mkdirSync } from "node:fs";
import { join } from "node:path";
import { GOLDENS } from "./cpgoldens.mjs";

const out = process.argv[2];
mkdirSync(out, { recursive: true });
for (const [name, build] of Object.entries(GOLDENS)) writeFileSync(join(out, `${name}.bin`), build().bytes);
