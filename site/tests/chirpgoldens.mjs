// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Writes the Codeplug Editor's golden codeplugs (site/tests/cpgoldens.mjs: synthetic, never a radio's) as flat images,
// one <name>.bin each, into the directory in argv[2], and beside each a <name>.json: the channels the editor itself
// decodes from it (number, name, mode, kind). The CHIRP driver's host test (chirpDriverTest.py) reads them, so what
// it expects to be locked comes from the editor's model and not from the driver.
import { writeFileSync, mkdirSync } from "node:fs";
import { join } from "node:path";
import { GOLDENS } from "./cpgoldens.mjs";
import { decode, encode, newChannel } from "../static/js/codeplug/model.js";
import { setKind } from "../static/js/codeplug/channelmodes.js";
import { CodeplugImage } from "../static/js/codeplug/image.js";

// Channels either side of each bank edge (1/128/129, 256/257, 512, and 1024), plain FM, DMR and P25, numbered by hand:
// the driver must find each one at the address the editor writes it to
function banks() {
	const m = decode(CodeplugImage.blank());
	const plan = [[1, "fm"], [128, "fm"], [129, "dmr"], [130, "fm"], [256, "fm"], [257, "p25"], [258, "fm"], [512, "dmr"],
		[1023, "fm"], [1024, "p25"]];
	for (const [number, kind] of plan) {
		const c = newChannel({ name: `B${number}`, rxHz: 146000000 + number * 5000, txHz: 146000000 + number * 5000,
			mode: kind === "fm" ? "fm" : "dmr", rxOnly: kind !== "fm" });
		c.number = number;
		m.channels.push(c);
		if (kind === "p25") setKind(m, c, 2);
	}
	return encode(m);
}

const out = process.argv[2];
mkdirSync(out, { recursive: true });
for (const [name, build] of Object.entries({ ...GOLDENS, banks })) {
	const img = build();
	writeFileSync(join(out, `${name}.bin`), img.bytes);
	const channels = decode(img).channels.map((c) => ({
		number: c.number, name: c.name, mode: c.mode, kind: c.kind || 0, opaque: !!c.opaque,
	}));
	writeFileSync(join(out, `${name}.json`), JSON.stringify(channels));
}
