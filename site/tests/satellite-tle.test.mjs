// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke

import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import test from "node:test";

import { AMSAT_API, AMSAT_STATUS_API, AMSAT_STATUS_STALE_MS, amsatActivityState, amsatEndpoint, amsatEntryState,
	amsatStatusEndpoint, buildAmsatActivity, buildTleBundle, CATALOG_ID_MAX, DEFAULT_SELECTED_IDS,
	filterFmSatellites, filterSatellitesByActivity, FM_HEARD_WINDOW_MS, isAmsatActivityStale, isFmHeardWithinWindow,
	MAX_SELECTED_PROFILES, mergeNewest, parseAmsatMode, parseTleCatalog, PE0SAT_API, PE0SAT_CATALOG,
	pe0satEndpoint, SATELLITES, tleCatalogField, tleCatalogId } from "../static/js/satellite-tle.js";

const SAMPLE = `ISS (ZARYA)\n1 25544U 98067A   26317.20662175  .00008559  00000+0  16132-3 0  9990\n2 25544  51.6325 282.6584 0007349  20.2588 339.8690 15.49346920594859\nSO-50\n1 27607U 02058C   26316.49281663  .00001582  00000+0  20311-3 0  9999\n2 27607  64.5539  30.0380 0068124 235.0518 124.4178 14.83333417286454\nAO-91\n1 43017U 17073E   26317.60524444  .00008151  00000+0  33970-3 0  9990\n2 43017  97.4443 181.7665 0144887 171.0350 189.3523 15.14807395487992\n`;

test("site satellite profiles match the firmware frequency table", async () => {
	const source = await readFile(new URL("../../core/satellite/frequency.c", import.meta.url), "utf8");
	const firmware = [...source.matchAll(/\{\s*(\d+)u,\s*"[^"]+",\s*(\d+)u,\s*(\d+)u,\s*(\d+)u\s*\}/g)]
		.map((m) => m.slice(1).map(Number));
	assert.deepEqual(SATELLITES.map(({ id, rxHz, txHz, toneHz }) => [id, rxHz, txHz, toneHz]), firmware);
	assert.deepEqual(DEFAULT_SELECTED_IDS, [25544, 27607, 43017]);
});

test("the AMSAT button uses the page's same-origin proxy path, or the default", async () => {
	assert.equal(AMSAT_API, "/api/amsat-tle");
	const page = "https://tinker.example/crucible/tools/satellite/index.html";
	for (const none of [undefined, null, "", "  "]) assert.equal(amsatEndpoint(none, page), AMSAT_API);
	assert.equal(amsatEndpoint("../../api/amsat-tle", page), "../../api/amsat-tle");
	assert.equal(amsatEndpoint("/crucible/api/amsat-tle", page), "/crucible/api/amsat-tle");
	assert.equal(amsatEndpoint("https://tinker.example/crucible/api/amsat-tle", page), "https://tinker.example/crucible/api/amsat-tle");
	for (const other of ["https://www.amsat.org/tle/daily-bulletin.txt", "//evil.example/x", "javascript:alert(1)",
		"data:text/plain,x", "/\\evil.example/x", "/\t/evil.example/x", "/\n/evil.example/x", "\\\\evil.example/x",
		"http://tinker.example/crucible/api/amsat-tle", "https://tinker.example:8443/x"])
		assert.equal(amsatEndpoint(other, page), AMSAT_API, JSON.stringify(other));
	for (const ws of ["\u00a0", "\ufeff", "\u2028"])
		assert.equal(amsatEndpoint(ws + "//evil.example/x", page), AMSAT_API, "a leading space that trim() strips");
	assert.equal(amsatEndpoint("../../api/amsat-tle", undefined), AMSAT_API, "no page to compare with: the default");
	const tool = await readFile(new URL("../static/js/tletool.js", import.meta.url), "utf8");
	assert.match(tool, /amsatEndpoint\(form\?\.dataset\.amsatApi\)/);
	assert.match(tool, /pe0satEndpoint\(form\?\.dataset\.pe0satApi\)/);
	assert.match(tool, /fetch\(source\.api, /);
	assert.doesNotMatch(tool, /fetch\("/, "every fetch goes through the endpoint");
});

test("only known FM satellites are included in the selectable catalog", () => {
	const records = [...SATELLITES.map(({ id, name }) => ({ catalog_id: id, name })),
		{ catalog_id: 99001, name: "Non-FM test object" }];
	assert.deepEqual(filterFmSatellites(records).map(({ catalog_id }) => catalog_id), SATELLITES.map(({ id }) => id));
});

test("AMSAT proxy requests and serves uncached bulletins", async () => {
	const source = await readFile(new URL("../../functions/api/amsat-tle.js", import.meta.url), "utf8");
	const { onRequestGet } = await import(`data:text/javascript;base64,${Buffer.from(source).toString("base64")}`);
	const oldFetch = globalThis.fetch;
	try {
		globalThis.fetch = async (url, options) => {
			assert.equal(url, "https://www.amsat.org/tle/daily-bulletin.txt");
			assert.equal(options.cache, "no-store");
			return new Response(SAMPLE);
		};
		const response = await onRequestGet();
		assert.equal(response.headers.get("cache-control"), "no-store");
		assert.equal(await response.text(), SAMPLE);
		globalThis.fetch = async () => new Response("", { status: 503 });
		assert.equal((await onRequestGet()).status, 502);
	} finally {
		globalThis.fetch = oldFetch;
	}
});

test("the PE0SAT endpoint takes a same-origin path only", () => {
	const page = "https://tinker.example/crucible/tools/satellite/index.html";
	assert.equal(PE0SAT_API, "/api/pe0sat-tle");
	assert.equal(pe0satEndpoint("../../api/pe0sat-tle", page), "../../api/pe0sat-tle");
	for (const other of [PE0SAT_CATALOG, "//evil.example/x", "http://tinker.example/crucible/api/pe0sat-tle"])
		assert.equal(pe0satEndpoint(other, page), PE0SAT_API, other);
	assert.equal(pe0satEndpoint("", page), PE0SAT_API);
});

test("PE0SAT proxy requests and serves uncached lists", async () => {
	const source = await readFile(new URL("../../functions/api/pe0sat-tle.js", import.meta.url), "utf8");
	const { onRequestGet } = await import(`data:text/javascript;base64,${Buffer.from(source).toString("base64")}`);
	const oldFetch = globalThis.fetch;
	try {
		globalThis.fetch = async (url, options) => {
			assert.equal(url, PE0SAT_CATALOG);
			assert.equal(options.cache, "no-store");
			return new Response(SAMPLE);
		};
		const response = await onRequestGet();
		assert.equal(response.headers.get("cache-control"), "no-store");
		assert.equal(await response.text(), SAMPLE);
		globalThis.fetch = async () => new Response("", { status: 503 });
		assert.equal((await onRequestGet()).status, 502);
	} finally {
		globalThis.fetch = oldFetch;
	}
});

test("the page refreshes AMSAT before export and retains checked satellites through search", async () => {
	class Element {
		constructor() { this.children = []; this.listeners = {}; this.value = ""; this.dataset = {}; }
		addEventListener(type, handler) { this.listeners[type] = handler; }
		async fire(type) { return this.listeners[type]?.({ target: this }); }
		append(...children) { this.children.push(...children); }
		replaceChildren(...children) { this.children = children; }
		querySelectorAll(selector) {
			const descendants = this.children.flatMap((child) => [child, ...child.querySelectorAll("*")]);
			return selector === "*" ? descendants : descendants.filter((child) =>
				child.type === "checkbox" && (selector !== "input:checked" || child.checked));
		}
		click() {}
	}
	const ids = ["satellite-tle-file", "tle-latest", "satellite-tle-options", "satellite-tle-build",
		"satellite-tle-push", "satellite-tle-status", "tle-provider", "satellite-tle-search"];
	const elements = Object.fromEntries(ids.map((id) => [id, new Element()]));
	const strings = await readFile(new URL("../i18n/en.json", import.meta.url), "utf8");
	const oldDocument = globalThis.document, oldFetch = globalThis.fetch;
	const oldCreate = URL.createObjectURL, oldRevoke = URL.revokeObjectURL, oldTimeout = globalThis.setTimeout;
	const navigatorDescriptor = Object.getOwnPropertyDescriptor(globalThis, "navigator");
	const downloads = [], requests = [];
	const storage = new Map();
	const storageDescriptor = Object.getOwnPropertyDescriptor(globalThis, "localStorage");
	let linkModule, savedLink;
	let responseText;
	const catalogAt = (daysAgo) => {
		const date = new Date(Date.now() - daysAgo * 86400000);
		const day = Math.floor((Date.UTC(date.getUTCFullYear(), date.getUTCMonth(), date.getUTCDate()) -
			Date.UTC(date.getUTCFullYear(), 0, 1)) / 86400000) + 1;
		const epoch = `${String(date.getUTCFullYear() % 100).padStart(2, "0")}${String(day).padStart(3, "0")}.00000000`;
		return SAMPLE.split("\n").map((line) => {
			if (!line.startsWith("1 ")) return line;
			const body = line.slice(0, 18) + epoch + line.slice(32, 68);
			const sum = [...body].reduce((total, char) =>
				total + (char >= "0" && char <= "9" ? Number(char) : char === "-" ? 1 : 0), 0);
			return body + sum % 10;
		}).join("\n");
	};
	try {
		globalThis.document = {
			getElementById: (id) => id === "i18n" ? { textContent: strings } : elements[id] || null,
			createElement: () => new Element(),
		};
		globalThis.fetch = async (url, options) => {
			requests.push({ url, options });
			return new Response(responseText);
		};
		URL.createObjectURL = (blob) => { downloads.push(blob); return "blob:test"; };
		URL.revokeObjectURL = () => {};
		globalThis.setTimeout = (fn) => { fn(); return 0; };
		Object.defineProperty(globalThis, "localStorage", { configurable: true, value: {
			getItem: (key) => storage.get(key) ?? null, setItem: (key, value) => storage.set(key, value),
		} });
		await import("../static/js/tletool.js");
		const startRows = elements["satellite-tle-options"].children;
		const row = (id) => startRows.find((item) => item.dataset.id === String(id));
		assert.equal(startRows.length, SATELLITES.length, "before a list loads, every built-in satellite is offered");
		assert.match(row(59112).className, /tle-profile-listen/);
		assert.match(row(59112).children[2].textContent, /RX 145\.880 MHz · listen only, no TX/);
		assert.doesNotMatch(row(25544).className, /tle-profile-listen/);
		assert.match(row(25544).children[2].textContent, /TX 145\.990 MHz/);
		responseText = catalogAt(8);
		const fetchCatalog = globalThis.fetch;
		const pending = [];
		globalThis.fetch = (...args) => new Promise((resolve) => {
			pending.push(async () => resolve(await fetchCatalog(...args)));
		});
		const loading = elements["tle-latest"].fire("click");
		assert.ok(elements["satellite-tle-build"].disabled && elements["satellite-tle-push"].disabled &&
			elements["satellite-tle-file"].disabled);
		assert.equal(pending.length, 2, "both lists are fetched at once");
		for (const resolve of pending) await resolve();
		await loading;
		globalThis.fetch = fetchCatalog;
		elements["satellite-tle-search"].value = "ISS";
		await elements["satellite-tle-search"].fire("input");
		responseText = catalogAt(0);
		await elements["satellite-tle-build"].fire("click");
		const bundle = JSON.parse(await downloads[0].text());
		assert.deepEqual(bundle.profile_ids, [25544, 27607, 43017]);
		assert.equal(bundle.records[0].line1, parseTleCatalog(responseText)[0].line1);
		assert.equal(requests.length, 4);
		assert.deepEqual(requests.map(({ url }) => url), [AMSAT_API, PE0SAT_API, AMSAT_API, PE0SAT_API]);
		assert.ok(requests.every(({ options }) => options.cache === "no-store"));

		responseText = catalogAt(0).split("AO-91\n")[0];
		await elements["satellite-tle-build"].fire("click");
		assert.equal(downloads.length, 1);
		assert.match(elements["satellite-tle-status"].textContent, /missing selected IDs: 43017/);

		elements["satellite-tle-search"].value = "";
		await elements["satellite-tle-search"].fire("input");
		for (const checkbox of elements["satellite-tle-options"].querySelectorAll("input")) {
			if (checkbox.value !== "25544") {
				checkbox.checked = false;
				await checkbox.fire("change");
			}
		}
		linkModule = await import("../static/js/flasher/link.js");
		savedLink = { open: linkModule.SerialStream.open, version: linkModule.Link.prototype.version,
			chip: linkModule.Link.prototype.chip, request: linkModule.Link.prototype.request };
		let opened = 0, transferred = [];
		Object.defineProperty(globalThis, "navigator", { configurable: true, value: {
			serial: { requestPort: async () => ({}) },
		} });
		linkModule.SerialStream.open = async () => { opened++; return { close: async () => {} }; };
		linkModule.Link.prototype.version = async () => ({ board: "test" });
		linkModule.Link.prototype.chip = async () => null;
		linkModule.Link.prototype.request = async (command, payload) => {
			if (command === 0x09) {
				const text = new TextEncoder().encode("section=board\nboard.bands=136000000-174000000,400000000-480000000\n");
				const reply = new Uint8Array(5 + text.length);
				reply[4] = 1;
				reply.set(text, 5);
				return reply;
			}
			switch (payload[0]) {
			case 0: return new Uint8Array([7, 10, 0, 1, 0]);
			case 9: return new Uint8Array([1, 0]);
			case 3: {
				transferred.push(...payload.slice(5));
				return new Uint8Array([transferred.length & 255, transferred.length >> 8]);
			}
			case 12: case 4: return new Uint8Array(0);
			case 1: {
				const reply = new Uint8Array(9), view = new DataView(reply.buffer);
				reply[0] = 1;
				view.setUint32(1, 25544, true);
				const date = new Date();
				view.setUint32(5, Date.UTC(date.getUTCFullYear(), date.getUTCMonth(), date.getUTCDate()) / 1000, true);
				return reply;
			}
			case 11: {
				const reply = new Uint8Array(15), view = new DataView(reply.buffer);
				reply[0] = 1;
				view.setUint32(1, 25544, true);
				view.setUint32(5, 437800000, true);
				view.setUint32(9, 145990000, true);
				view.setUint16(13, 670, true);
				return reply;
			}
			default: throw new Error(`unexpected operation ${payload[0]}`);
			}
		};
		responseText = catalogAt(0);
		await elements["satellite-tle-push"].fire("click");
		assert.equal(opened, 1);
		assert.match(elements["satellite-tle-status"].textContent, /profiles synced/);
		assert.ok(new TextDecoder().decode(Uint8Array.from(transferred)).includes(parseTleCatalog(responseText)[0].line1));
		assert.equal(requests.length, 8);

		globalThis.fetch = async () => new Response("", { status: 404 });
		await elements["satellite-tle-build"].fire("click");
		assert.equal(downloads.length, 1);
		assert.match(elements["satellite-tle-status"].textContent, /AMSAT API route was not found/);
		await elements["satellite-tle-push"].fire("click");
		assert.equal(opened, 1);
		assert.match(elements["satellite-tle-status"].textContent, /AMSAT API route was not found/);
		const fileText = catalogAt(1);
		elements["satellite-tle-file"].files = [{ size: fileText.length, text: async () => fileText }];
		await elements["satellite-tle-file"].fire("change");
		await elements["satellite-tle-build"].fire("click");
		assert.equal(downloads.length, 2);
		assert.equal(JSON.parse(await downloads[1].text()).records[0].line1, parseTleCatalog(fileText)[0].line1);

		// Merged: per satellite the newest lines, AMSAT's name where it has one, the page as the bundle's provider
		const amsatText = catalogAt(8).split("AO-91\n")[0];
		// PE0SAT names some objects differently (IO-86 is LAPAN-A2 there): the box shows both names, search finds either
		const pe0satText = catalogAt(0).replace("SO-50\n", "SAUDISAT 1C\n").replace("AO-91\n", "FOX-1B\n");
		const listFetch = (amsat, pe0sat) => async (url) => {
			const reply = url === AMSAT_API ? amsat : pe0sat;
			return typeof reply === "number" ? new Response("", { status: reply }) : new Response(reply);
		};
		globalThis.fetch = listFetch(amsatText, pe0satText);
		const page = "https://tinker.example/crucible/tools/satellite/index.html";
		const locationDescriptor = Object.getOwnPropertyDescriptor(globalThis, "location");
		Object.defineProperty(globalThis, "location", { configurable: true, value: { href: `${page}?x=1#top` } });
		try {
			await elements["tle-latest"].fire("click");
		} finally {
			if (locationDescriptor) Object.defineProperty(globalThis, "location", locationDescriptor);
			else delete globalThis.location;
		}
		assert.equal(elements["tle-provider"].value, page);
		const rows = () => elements["satellite-tle-options"].children.filter((row) => row.dataset?.id);
		const labels = () => rows().map((row) => row.children[1].textContent);
		assert.deepEqual(labels(), ["ISS (ZARYA)", "SO-50", "AO-91 (FOX-1B)"]);
		assert.ok(rows().every((row) => /TLE <1 d old \(PE0SAT\)$/.test(row.children[2].textContent)),
			rows().map((row) => row.children[2].textContent).join("; "));
		for (const query of ["ao-91", "fox", "43017"]) {
			elements["satellite-tle-search"].value = query;
			elements["satellite-tle-options"].replaceChildren();
			await elements["satellite-tle-search"].fire("input");
			assert.deepEqual(labels(), ["AO-91 (FOX-1B)"], query);
		}
		elements["satellite-tle-search"].value = "";
		await elements["satellite-tle-search"].fire("input");
		for (const checkbox of elements["satellite-tle-options"].querySelectorAll("input")) {
			if (checkbox.value === "43017" && !checkbox.checked) {
				checkbox.checked = true;
				await checkbox.fire("change");
			}
		}
		assert.deepEqual(JSON.parse(storage.get("satellite-tle-picks")).sort(), [25544, 43017]);
		await elements["satellite-tle-build"].fire("click");
		assert.equal(downloads.length, 3, elements["satellite-tle-status"].textContent);
		const merged = JSON.parse(await downloads[2].text());
		assert.equal(merged.provider, page);
		assert.equal(merged.records[0].line1, parseTleCatalog(pe0satText)[0].line1, "the newer lines");
		assert.equal(merged.records[0].name, "ISS (ZARYA)");

		// one list down: the other is used, and the status says so
		globalThis.fetch = listFetch(503, pe0satText);
		await elements["tle-latest"].fire("click");
		assert.match(elements["satellite-tle-status"].textContent, /Using PE0SAT only\. Could not fetch the AMSAT bulletin: 503/);
		assert.ok(!elements["satellite-tle-build"].disabled);
		globalThis.fetch = listFetch(404, 404);
		await elements["tle-latest"].fire("click");
		assert.match(elements["satellite-tle-status"].textContent, /AMSAT API route was not found.*PE0SAT API route was not found/);
		assert.ok(elements["satellite-tle-build"].disabled);
	} finally {
		if (savedLink) {
			linkModule.SerialStream.open = savedLink.open;
			linkModule.Link.prototype.version = savedLink.version;
			linkModule.Link.prototype.chip = savedLink.chip;
			linkModule.Link.prototype.request = savedLink.request;
		}
		if (navigatorDescriptor) Object.defineProperty(globalThis, "navigator", navigatorDescriptor);
		else delete globalThis.navigator;
		if (storageDescriptor) Object.defineProperty(globalThis, "localStorage", storageDescriptor);
		else delete globalThis.localStorage;
		globalThis.document = oldDocument;
		globalThis.fetch = oldFetch;
		URL.createObjectURL = oldCreate;
		URL.revokeObjectURL = oldRevoke;
		globalThis.setTimeout = oldTimeout;
	}
});

test("parses a named TLE catalog and builds the selected JSON bundle", () => {
	const catalog = parseTleCatalog(`Daily bulletin\n\n${SAMPLE}`);
	const now = new Date("2026-11-14T00:00:00Z");
	const bundle = buildTleBundle(catalog, [43017, 25544], { now });
	assert.deepEqual(Object.keys(bundle), ["schema_version", "provider", "fetched_at", "profile_ids", "profiles", "records"]);
	assert.equal(bundle.schema_version, 3);
	assert.deepEqual(bundle.profile_ids, [25544, 43017]);
	assert.deepEqual(bundle.profiles.map(({ catalog_id }) => catalog_id), [25544, 43017]);
	assert.equal(bundle.fetched_at, "2026-11-14T00:00:00Z");
	assert.deepEqual(bundle.records.map((record) => record.catalog_id), [25544, 43017]);
	assert.equal(bundle.records[0].name, "ISS (ZARYA)");
	assert.equal(SATELLITES.find(({ id }) => id === 25544).name, "ISS");
});

test("rejects malformed, stale, and unselected catalog data", () => {
	const catalog = parseTleCatalog(SAMPLE);
	assert.throws(() => buildTleBundle(catalog, []), /Select at least one satellite/);
	assert.throws(() => buildTleBundle(catalog, [40908]), /missing selected IDs/);
	assert.equal(MAX_SELECTED_PROFILES, 18);
	assert.throws(() => buildTleBundle(catalog, [...SATELLITES.map(({ id }) => id), 99001, 99002],
		{ now: new Date("2026-11-14T00:00:00Z") }), /no more than 18/);
	const badChecksum = catalog.map((record) => ({ ...record }));
	badChecksum[0].line1 = badChecksum[0].line1.slice(0, 68) + (badChecksum[0].line1[68] === "0" ? "1" : "0");
	assert.throws(() => buildTleBundle(badChecksum, [25544], { now: new Date("2026-11-14T00:00:00Z") }), /checksum/);
	assert.throws(() => buildTleBundle(catalog, [25544], { now: new Date("2027-01-01T00:00:00Z") }), /30-day age limit/);
	assert.throws(() => parseTleCatalog("Name\n1 25544\n"), /incomplete TLE pair/);
});

test("a repeated catalog ID keeps the first of identical lines and leaves out differing ones", () => {
	const [iss1, iss2, so50Name, so501, so502] = SAMPLE.split("\n").slice(1, 6);
	// two objects published under one element set, as in PE0SAT's list
	const shared = parseTleCatalog(`${SAMPLE}ISS COPY\n${iss1}\n${iss2}\n`);
	assert.deepEqual(shared.map(({ catalog_id }) => catalog_id), [25544, 27607, 43017]);
	assert.equal(shared[0].name, "ISS (ZARYA)");
	// two element sets for one ID: that ID is left out, the rest stays usable
	const other = iss2.replace("51.6325", "51.6326");
	const conflict = parseTleCatalog(`${SAMPLE}ISS OTHER\n${iss1}\n${other}\n`);
	assert.deepEqual(conflict.map(({ catalog_id }) => catalog_id), [27607, 43017]);
	assert.throws(() => buildTleBundle(conflict, [25544], { now: new Date("2026-11-14T00:00:00Z") }), /missing selected IDs: 25544/);
	assert.throws(() => parseTleCatalog(`ISS\n${iss1}\n${iss2}\nISS B\n${iss1}\n${other}\n`), /No TLE records/);
	assert.equal(so50Name, "SO-50");
	assert.ok(so501 && so502);
});

test("merging keeps each satellite's newest lines, the first list's name, and the source", () => {
	const [name, line1, line2] = SAMPLE.split("\n");
	const newer = parseTleCatalog(`ISS NEW NAME\n${line1.replace("26317.20662175", "26318.20662175").slice(0, 68)}0\n${line2}\n`);
	newer[0].line1 = newer[0].line1.slice(0, 68) + [...newer[0].line1.slice(0, 68)].reduce((sum, c) =>
		sum + (c >= "0" && c <= "9" ? Number(c) : c === "-" ? 1 : 0), 0) % 10;
	const merged = mergeNewest([{ source: "AMSAT", records: parseTleCatalog(SAMPLE) }, { source: "PE0SAT", records: newer }]);
	assert.deepEqual(merged.map(({ catalog_id, source }) => [catalog_id, source]),
		[[25544, "PE0SAT"], [27607, "AMSAT"], [43017, "AMSAT"]]);
	assert.equal(merged[0].name, name);
	assert.equal(merged[0].line1, newer[0].line1);
	const older = mergeNewest([{ source: "AMSAT", records: newer }, { source: "PE0SAT", records: parseTleCatalog(SAMPLE) }]);
	assert.equal(older[0].source, "AMSAT", "an older copy does not replace a newer one");
});

test("an Alpha-5 catalog number reads as six digits, a malformed one is rejected", () => {
	const alpha = "NEW OBJECT\n1 A0240U 26179A   26331.58728273  .00000456  00000-0  42087-4 0  9998\n" +
		"2 A0240  97.4000 100.0000 0010000  90.0000 270.0000 15.00000000  1234\n";
	assert.deepEqual(parseTleCatalog(alpha + SAMPLE).map(({ catalog_id }) => catalog_id), [100240, 25544, 27607, 43017]);
	assert.throws(() => parseTleCatalog(alpha.replaceAll("A0240", "I0240") + SAMPLE), /invalid NORAD catalog ID/);
	assert.throws(() => parseTleCatalog(alpha.replaceAll("A0240", "O0240") + SAMPLE), /invalid NORAD catalog ID/);
	for (const [field, id] of [["00005", 5], ["A1101", 101101], ["H9999", 179999], ["J0000", 180000],
		["P0000", 230000], ["Z9999", CATALOG_ID_MAX]]) {
		assert.equal(tleCatalogId(field), id);
		assert.equal(tleCatalogField(id), field);
	}
	assert.equal(tleCatalogId("I0000"), null);
});

test("a six-digit, listen-only satellite builds a bundle; a listen-only profile can't carry a tone", () => {
	const line = (text) => {
		const body = text.padEnd(68).slice(0, 68);
		let sum = 0;
		for (const char of body) sum += char >= "0" && char <= "9" ? Number(char) : char === "-" ? 1 : 0;
		return body + (sum % 10);
	};
	const catalog = [{ catalog_id: 101102, name: "HADES-L",
		line1: line("1 A1102U 25135BV  26317.20662175  .00008559  00000+0  16132-3 0  999"),
		line2: line("2 A1102  97.4325 282.6584 0007349  20.2588 339.8690 15.4934692059485") }];
	assert.deepEqual(parseTleCatalog(`HADES-L\n${catalog[0].line1}\n${catalog[0].line2}\n`), catalog);
	const now = new Date("2026-11-14T00:00:00Z");
	const bundle = buildTleBundle(catalog, [101102], { now });
	assert.deepEqual(bundle.profiles, [{ catalog_id: 101102, rx_hz: 436665000, tx_hz: 0, tx_tone_tenths: 0 }]);
	assert.throws(() => buildTleBundle(catalog, [101102], { now,
		profiles: [{ catalog_id: 101102, rx_hz: 436665000, tx_hz: 0, tx_tone_tenths: 670 }] }), /enter valid RX/);
	const listen = SATELLITES.filter((satellite) => satellite.txHz === 0);
	assert.ok(listen.length >= 10 && listen.every((satellite) => satellite.toneHz === 0));
});

test("accepts bulletin satellites with manually supplied frequency profiles", () => {
	const customText = `Manual satellite\n1 99001U 26001A   26317.20662175  .00008559  00000+0  16132-3 0  9998\n2 99001  51.6325 282.6584 0007349  20.2588 339.8690 15.49346920594858\n`;
	const catalog = parseTleCatalog(customText);
	const profile = { catalog_id: 99001, rx_hz: 145900000, tx_hz: 435100000, tx_tone_tenths: 885 };
	const now = new Date("2026-11-14T00:00:00Z");
	const bundle = buildTleBundle(catalog, [99001], { now, profiles: [profile] });
	assert.deepEqual(bundle.profiles, [profile]);
	assert.throws(() => buildTleBundle(catalog, [99001], { now, profiles: [] }), /enter valid RX/);
	assert.throws(() => buildTleBundle(catalog, [99001], {
		now, profiles: [{ ...profile, tx_hz: 1000000000 }],
	}), /enter valid RX/);
});

test("the AMSAT status endpoint takes a same-origin path only", async () => {
	const page = "https://tinker.example/crucible/tools/satellite/index.html";
	assert.equal(AMSAT_STATUS_API, "/api/amsat-status");
	assert.equal(amsatStatusEndpoint("../../api/amsat-status", page), "../../api/amsat-status");
	assert.equal(amsatStatusEndpoint("/crucible/api/amsat-status", page), "/crucible/api/amsat-status");
	for (const other of ["https://status.amsat.org/api/v1/summary.php", "//evil.example/api/amsat-status",
		"javascript:alert(1)", "http://tinker.example/crucible/api/amsat-status", "/\\evil.example/x"])
		assert.equal(amsatStatusEndpoint(other, page), AMSAT_STATUS_API, other);
	assert.equal(amsatStatusEndpoint("", page), AMSAT_STATUS_API);
	const tool = await readFile(new URL("../static/js/tletool.js", import.meta.url), "utf8");
	assert.match(tool, /amsatStatusEndpoint\(form\?\.dataset\.amsatStatusApi\)/);
	assert.match(tool, /fetch\(statusApi, /);
	const tpl = await readFile(new URL("../templates/satellite_tle.html", import.meta.url), "utf8");
	assert.match(tpl, /id="satellite-tle-fm-heard"/);
	assert.doesNotMatch(tpl, /id="satellite-tle-fm-heard"[^>]*checked/, "2-hour FM filter starts off");
	assert.match(tpl, /https:\/\/status\.amsat\.org"/);
	assert.match(tpl, /https:\/\/creativecommons\.org\/licenses\/by\/4\.0\//);
	assert.match(tpl, /https:\/\/status\.amsat\.org\/api\/v1\/overview\.php/);
	assert.match(tpl, /tools\.satellite\.activity\.note/);
});

test("AMSAT mode parser separates FM voice from beacon, digital, SSTV, linear, and other modes", () => {
	for (const name of ["ISS_[FM]", "SO-50_[FM]", "SO-131_[V/u_FM]", "SO-132_[A/u_FM]"])
		assert.equal(parseAmsatMode(name).kind, "fm", name);
	for (const name of ["UO-11_[TLM]", "FO-126_[UHF_TLM]", "FO-126_[5.8G_TLM]", "TEST_[CW_Beacon]"])
		assert.equal(parseAmsatMode(name).kind, "beacon", name);
	for (const name of ["ISS_[UHF_Digi]", "IO-86_[VHF_Digi]", "AO-129_[U/u_Digi]", "AO-123_[SSDV]",
		"ISS_[DATV]", "CO-128_[DVB-S2]", "SO-127_[CODEC2]", "SO-127_[FSK]"])
		assert.equal(parseAmsatMode(name).kind, "digital", name);
	for (const name of ["RS40S_[SSTV]", "SONATE-2_[SSTV]", "ISS_[SSTV]"])
		assert.equal(parseAmsatMode(name).kind, "sstv", name);
	for (const name of ["AO-73_[U/v]", "RS-44_[V/u]", "AO-7_[V/a]", "QO-100_[NB]", "QO-100_[WB]"])
		assert.equal(parseAmsatMode(name).kind, "linear", name);
	assert.equal(parseAmsatMode("ISS_[Crew]").kind, "other");
	assert.equal(parseAmsatMode("NO-MODE").kind, "unknown");
});

test("AMSAT activity joins by exact AMSAT name, matches NORAD + mode, and leaves missing or ambiguous rows unlinked", () => {
	const now = Date.parse("2026-12-16T20:00:00Z");
	const payload = {
		hours: 24,
		fetched_at: "2026-12-16T19:55:00Z",
		summary_fetched_at: "2026-12-16T19:55:00Z",
		catalog_fetched_at: "2026-12-16T18:00:00Z",
		stale: false,
		catalog: [
			{ name: "ISS_[FM]", display_name: "ISS [FM]", norad_cat_id: 25544 },
			{ name: "ISS_[UHF_Digi]", display_name: "ISS [UHF Digi]", norad_cat_id: 25544 },
			{ name: "ISS_[TLM]", display_name: "ISS [TLM]", norad_cat_id: 25544 },
			{ name: "SO-50_[FM]", display_name: "SO-50 [FM]", norad_cat_id: 27607 },
			{ name: "IO-86_[FM]", display_name: "IO-86 [FM]", norad_cat_id: 40931 },
			{ name: "IO-86_[VHF_Digi]", display_name: "IO-86 [VHF Digi]", norad_cat_id: 40931 },
			{ name: "AO-91_[FM]", display_name: "AO-91 [FM]", norad_cat_id: 43017 },
			{ name: "PO-101_[FM]", display_name: "PO-101 [FM]", norad_cat_id: 43678 },
			{ name: "SO-131_[V/u_FM]", display_name: "SO-131 [V/u FM]", norad_cat_id: 101101 },
			{ name: "CAS-3H_[FM]", display_name: "CAS-3H [FM]", norad_cat_id: null },
			{ name: "SO-132_[A/u_FM]", display_name: "SO-132 [A/u FM]", norad_cat_id: null },
			{ name: "AO-73_[U/v]", display_name: "AO-73 [U/v]", norad_cat_id: 39444 },
			{ name: "RS40S_[SSTV]", display_name: "RS40S [SSTV]", norad_cat_id: 57172 },
			{ name: "SONATE-2_[SSTV]", display_name: "SONATE-2 [SSTV]", norad_cat_id: 59112 },
			{ name: "SONATE-2_[VHF_Digi]", display_name: "SONATE-2 [VHF Digi]", norad_cat_id: 59112 },
			// Ambiguous: two FM catalog entries sharing the same NORAD ID (AO-123)
			{ name: "AO-123_[V/u_FM]", display_name: "AO-123 [V/u FM]", norad_cat_id: 61781 },
			{ name: "AO-123_[U/v_FM]", display_name: "AO-123 [U/v FM]", norad_cat_id: 61781 },
		],
		summary: [
			// Exact name join: lowercase or whitespace variant MUST NOT join to ISS_[FM] or AO-91_[FM]
			{ name: "ao-91_[fm]", report: "Heard", report_count: 9, latest_observation_time: "2026-12-16T19:50:00Z" },
			{ name: "AO-91_[FM] ", report: "Heard", report_count: 9, latest_observation_time: "2026-12-16T19:50:00Z" },
			// ISS FM: mixed Heard (15 min ago) + Not Heard (12 h ago) + separate digital & beacon reports
			{ name: "ISS_[FM]", report: "Heard", report_count: 27, latest_observation_time: "2026-12-16T19:45:00Z" },
			{ name: "ISS_[FM]", report: "Not Heard", report_count: 1, latest_observation_time: "2026-12-16T08:00:00Z" },
			{ name: "ISS_[UHF_Digi]", report: "Heard", report_count: 7, latest_observation_time: "2026-12-16T19:50:00Z" },
			{ name: "ISS_[TLM]", report: "Telemetry Only", report_count: 2, latest_observation_time: "2026-12-16T19:52:00Z" },
			// SO-50 FM: Heard 3 hours ago (outside 2-hour filter)
			{ name: "SO-50_[FM]", report: "Heard", report_count: 4, latest_observation_time: "2026-12-16T16:59:59Z" },
			// IO-86 FM: Telemetry Only (and separate VHF Digi Heard 5 min ago must NOT make FM heard!)
			{ name: "IO-86_[FM]", report: "Telemetry Only", report_count: 1, latest_observation_time: "2026-12-16T19:40:00Z" },
			{ name: "IO-86_[VHF_Digi]", report: "Heard", report_count: 5, latest_observation_time: "2026-12-16T19:55:00Z" },
			// PO-101 FM: mixed with OLD Heard (3h ago) and RECENT Not Heard (10m ago) -> must NOT qualify for 2h FM Heard!
			{ name: "PO-101_[FM]", report: "Heard", report_count: 1, latest_observation_time: "2026-12-16T17:00:00Z" },
			{ name: "PO-101_[FM]", report: "Not Heard", report_count: 3, latest_observation_time: "2026-12-16T19:50:00Z" },
			// SO-131 V/u FM: Heard 1h 59m ago (inside 2-hour filter)
			{ name: "SO-131_[V/u_FM]", report: "Heard", report_count: 14, latest_observation_time: "2026-12-16T18:01:00Z" },
			// Non-FM modes: linear AO-73, SSTV UMKA-1, digital SONATE-2
			{ name: "AO-73_[U/v]", report: "Heard", report_count: 6, latest_observation_time: "2026-12-16T19:50:00Z" },
			{ name: "RS40S_[SSTV]", report: "Heard", report_count: 10, latest_observation_time: "2026-12-16T19:50:00Z" },
			{ name: "SONATE-2_[VHF_Digi]", report: "Heard", report_count: 6, latest_observation_time: "2026-12-16T19:50:00Z" },
			// Ambiguous AO-123 entries
			{ name: "AO-123_[V/u_FM]", report: "Heard", report_count: 5, latest_observation_time: "2026-12-16T19:50:00Z" },
		],
	};

	const activity = buildAmsatActivity(payload, { now });
	assert.equal(activity.state, "ok");

	// ISS: linked to ISS_[FM], mixed state, qualifies for 2h FM filter, digital + beacon kept separate
	const iss = activity.byId.get(25544);
	assert.equal(iss.linkState, "linked");
	assert.equal(iss.amsatName, "ISS_[FM]");
	assert.equal(iss.state, "mixed");
	assert.equal(iss.heardCount, 27);
	assert.equal(iss.notHeardCount, 1);
	assert.equal(iss.fmHeard2h, true);
	assert.deepEqual(iss.otherModes.map((m) => [m.amsatName, m.modeKind, m.state]),
		[["ISS_[UHF_Digi]", "digital", "heard"], ["ISS_[TLM]", "beacon", "telemetry_only"]]);

	// AO-91: exact-name join rejects mismatched case/whitespace -> no_recent
	const ao91 = activity.byId.get(43017);
	assert.equal(ao91.linkState, "linked");
	assert.equal(ao91.state, "no_recent");
	assert.equal(ao91.fmHeard2h, false);

	// IO-86: telemetry only on FM; recent VHF_Digi Heard stays separate and does NOT qualify for 2h FM
	const io86 = activity.byId.get(40931);
	assert.equal(io86.state, "telemetry_only");
	assert.equal(io86.fmHeard2h, false);
	assert.equal(io86.otherModes.length, 1);
	assert.equal(io86.otherModes[0].amsatName, "IO-86_[VHF_Digi]");

	// SO-50: Heard 3h ago -> heard state, NOT in 2h filter
	const so50 = activity.byId.get(27607);
	assert.equal(so50.state, "heard");
	assert.equal(so50.fmHeard2h, false);

	// PO-101: mixed with Heard 3h ago + Not Heard 10m ago -> NOT in 2h filter (checks Heard observation_time!)
	const po101 = activity.byId.get(43678);
	assert.equal(po101.state, "mixed");
	assert.equal(po101.fmHeard2h, false);

	// SO-131: V/u FM Heard 1h59m ago -> qualifies for 2h FM filter
	const so131 = activity.byId.get(101101);
	assert.equal(so131.amsatName, "SO-131_[V/u_FM]");
	assert.equal(so131.state, "heard");
	assert.equal(so131.fmHeard2h, true);

	// Null norad_cat_id (CAS-3H / LILACSAT-2, SO-132): left unlinked, no name-guessing
	assert.equal(activity.byId.get(40908).linkState, "unlinked");
	assert.equal(activity.byId.get(101102).linkState, "unlinked");

	// Ambiguous AO-123 (two FM catalog entries for same NORAD): left unlinked
	assert.equal(activity.byId.get(61781).linkState, "ambiguous");
	assert.equal(activity.byId.get(61781).state, "unlinked");
	assert.equal(activity.byId.get(61781).fmHeard2h, false);

	// Verified mapping can explicitly disambiguate when supplied
	const verified = buildAmsatActivity(payload, { now, verifiedMappings: { 61781: "AO-123_[V/u_FM]" } });
	assert.equal(verified.byId.get(61781).linkState, "linked");
	assert.equal(verified.byId.get(61781).amsatName, "AO-123_[V/u_FM]");
	assert.equal(verified.byId.get(61781).fmHeard2h, true);

	// Non-FM modes: AO-73 linear U/v does NOT link to AO-73 beacon profile; UMKA-1 SSTV & SONATE-2 SSTV never qualify for FM filter
	assert.equal(activity.byId.get(39444).linkState, "unlinked");
	assert.equal(activity.byId.get(57172).amsatName, "RS40S_[SSTV]");
	assert.equal(activity.byId.get(57172).state, "heard");
	assert.equal(activity.byId.get(57172).fmHeard2h, false);
	assert.equal(activity.byId.get(59112).amsatName, "SONATE-2_[SSTV]");
	assert.equal(activity.byId.get(59112).state, "no_recent");
	assert.equal(activity.byId.get(59112).otherModes[0].amsatName, "SONATE-2_[VHF_Digi]");

	// 2-hour FM filter returns only ISS (25544) and SO-131 (101101)
	const allRecords = SATELLITES.map(({ id, name }) => ({ catalog_id: id, name }));
	assert.deepEqual(
		filterSatellitesByActivity(allRecords, activity, { fmHeardOnly: true, now }).map((r) => r.catalog_id),
		[25544, 101101],
	);
	assert.equal(filterSatellitesByActivity(allRecords, activity, { fmHeardOnly: false, now }).length, allRecords.length);

	// Stale & unavailable fallback: returns full list without hiding rows
	const staleByFlag = buildAmsatActivity({ ...payload, stale: true }, { now });
	assert.equal(staleByFlag.state, "stale");
	assert.equal(staleByFlag.byId.get(25544).state, "stale");
	assert.equal(isFmHeardWithinWindow(staleByFlag.byId.get(25544), now, FM_HEARD_WINDOW_MS), false);
	assert.equal(filterSatellitesByActivity(allRecords, staleByFlag, { fmHeardOnly: true, now }).length, allRecords.length);

	const staleByAge = buildAmsatActivity({ ...payload, summary_fetched_at: "2026-12-16T19:00:00Z" }, { now });
	assert.equal(staleByAge.state, "stale");

	// A snapshot that was fresh at load time dynamically becomes stale once evaluated past AMSAT_STATUS_STALE_MS
	const threeHoursLater = now + 3 * 60 * 60 * 1000;
	assert.equal(isAmsatActivityStale(activity, now), false);
	assert.equal(isAmsatActivityStale(activity, threeHoursLater), true);
	assert.equal(amsatActivityState(activity, threeHoursLater), "stale");
	assert.equal(amsatEntryState(activity.byId.get(25544), activity, threeHoursLater), "stale");
	assert.equal(amsatEntryState(activity.byId.get(40908), activity, threeHoursLater), "unlinked");
	assert.equal(
		filterSatellitesByActivity(allRecords, activity, { fmHeardOnly: true, now: threeHoursLater }).length,
		allRecords.length,
	);

	const unavailable = buildAmsatActivity(null, { now });
	assert.equal(unavailable.state, "unavailable");
	assert.equal(filterSatellitesByActivity(allRecords, unavailable, { fmHeardOnly: true, now }).length, allRecords.length);
});

test("AMSAT status proxy caches summary 10 min, catalog 6 h, identifies User-Agent, and backs off on errors", async () => {
	const source = await readFile(new URL("../../functions/api/amsat-status.js", import.meta.url), "utf8");
	const mod = await import(`data:text/javascript;base64,${Buffer.from(source).toString("base64")}`);
	const {
		AMSAT_STATUS_CATALOG_URL, AMSAT_STATUS_SUMMARY_URL, AMSAT_STATUS_USER_AGENT,
		BACKOFF_BASE_MS, CATALOG_TTL_MS, createAmsatStatusHandler, SUMMARY_TTL_MS,
	} = mod;
	assert.equal(SUMMARY_TTL_MS, 10 * 60 * 1000);
	assert.equal(CATALOG_TTL_MS, 6 * 60 * 60 * 1000);
	assert.match(AMSAT_STATUS_USER_AGENT, /Crucible-Site/);
	assert.match(AMSAT_STATUS_USER_AGENT, /https:\/\/github\.com\/wc8mi\/crucible/);

	let clock = Date.parse("2026-12-16T20:00:00Z");
	const calls = [];
	let summaryMode = "ok";
	let catalogMode = "ok";
	const fakeFetch = async (url, options) => {
		calls.push({ url, ua: options?.headers?.["User-Agent"], at: clock });
		if (url === AMSAT_STATUS_CATALOG_URL) {
			if (catalogMode !== "ok") return new Response("err", { status: catalogMode });
			return new Response(JSON.stringify({
				data: [{ id: 7, name: "ISS_[FM]", display_name: "ISS [FM]", norad_cat_id: 25544, website: "https://example" }],
				meta: { api_version: "1.5" },
			}), { status: 200 });
		}
		if (url === AMSAT_STATUS_SUMMARY_URL) {
			if (summaryMode !== "ok") {
				const headers = summaryMode === 429 ? { "Retry-After": "120" } : {};
				return new Response("err", { status: summaryMode, headers });
			}
			return new Response(JSON.stringify({
				data: [{
					name: "ISS_[FM]", report: "Heard", report_count: 5,
					latest_observation_time: new Date(clock - 5 * 60 * 1000).toISOString().replace(/\.\d{3}Z$/, "Z"),
					callsign: "N0CALL", grid_square: "EM48", // must be stripped
				}],
				meta: { hours: 24, api_version: "1.5" },
			}), { status: 200 });
		}
		throw new Error(`unexpected url ${url}`);
	};

	const handle = createAmsatStatusHandler({ fetchImpl: fakeFetch, now: () => clock });

	// 1. Cold start fetches both catalog and summary with descriptive User-Agent
	const r1 = await handle();
	assert.equal(r1.status, 200);
	const body1 = await r1.json();
	assert.equal(body1.stale, false);
	assert.equal(body1.catalog.length, 1);
	assert.equal(body1.summary.length, 1);
	assert.equal("callsign" in body1.summary[0], false, "operator callsigns are never forwarded");
	assert.equal("grid_square" in body1.summary[0], false, "grid squares are never forwarded");
	assert.equal(calls.length, 2);
	assert.ok(calls.every((c) => c.ua === AMSAT_STATUS_USER_AGENT));

	// 2. Within 10 minutes: served from cache with ZERO upstream calls
	clock += 9 * 60 * 1000;
	const r2 = await handle();
	assert.equal(r2.status, 200);
	assert.equal(calls.length, 2);

	// 3. After 10 minutes: refreshes ONLY summary, keeps cached catalog!
	clock += 2 * 60 * 1000;
	const r3 = await handle();
	assert.equal(r3.status, 200);
	assert.equal(calls.length, 3);
	assert.equal(calls[2].url, AMSAT_STATUS_SUMMARY_URL);

	// 4. Upstream error (429 with Retry-After: 120): returns stale cached snapshot & backs off for 120s
	clock += SUMMARY_TTL_MS + 1000;
	summaryMode = 429;
	const r4 = await handle();
	assert.equal(r4.status, 200);
	assert.equal((await r4.json()).stale, true);
	assert.equal(calls.length, 4);

	// Inside 120s Retry-After backoff: does NOT call upstream again
	clock += 90 * 1000;
	const r5 = await handle();
	assert.equal(r5.status, 200);
	assert.equal((await r5.json()).stale, true);
	assert.equal(calls.length, 4);

	// After backoff expires and upstream recovers: refreshes cleanly and clears stale
	clock += 35 * 1000;
	summaryMode = "ok";
	const r6 = await handle();
	assert.equal(r6.status, 200);
	assert.equal((await r6.json()).stale, false);
	assert.equal(calls.length, 5);

	// 5. After 6 hours: refreshes BOTH catalog and summary
	clock += CATALOG_TTL_MS + 1000;
	const r7 = await handle();
	assert.equal(r7.status, 200);
	assert.equal(calls.length, 7);
	assert.deepEqual(calls.slice(5).map((c) => c.url).sort(),
		[AMSAT_STATUS_CATALOG_URL, AMSAT_STATUS_SUMMARY_URL].sort());

	// 6. HTTP-date Retry-After computes delta relative to now (NOT raw epoch ms capped to 30 min)
	let dateClock = Date.parse("2026-12-16T21:00:00Z");
	let dateCalls = 0;
	let dateRetryHeader = new Date(dateClock + 180 * 1000).toUTCString();
	let dateStatus = 429;
	const dateHandle = createAmsatStatusHandler({
		fetchImpl: async (url) => {
			dateCalls++;
			if (dateStatus !== 200) return new Response("slow down", { status: dateStatus, headers: { "Retry-After": dateRetryHeader } });
			if (url === AMSAT_STATUS_CATALOG_URL) {
				return new Response(JSON.stringify({ data: [{ name: "ISS_[FM]", norad_cat_id: 25544 }], meta: { api_version: "1.5" } }), { status: 200 });
			}
			return new Response(JSON.stringify({ data: [{ name: "ISS_[FM]", report: "Heard", report_count: 1, latest_observation_time: "2026-12-16T21:00:00Z" }], meta: { api_version: "1.5" } }), { status: 200 });
		},
		now: () => dateClock,
	});
	assert.equal((await dateHandle()).status, 502);
	const afterDateFail = dateCalls;
	// Still inside the 180s HTTP-date backoff: no retry yet
	dateClock += 170 * 1000;
	assert.equal((await dateHandle()).status, 502);
	assert.equal(dateCalls, afterDateFail);
	// Just past 180s (well below 30 min!): retries and recovers immediately
	dateClock += 15 * 1000;
	dateStatus = 200;
	const recovered = await dateHandle();
	assert.equal(recovered.status, 200);
	assert.equal((await recovered.json()).stale, false);
	assert.ok(dateCalls > afterDateFail);

	// 7. Cold-start failure returns 502 and backs off exponentially
	let coldClock = Date.parse("2026-12-16T21:00:00Z");
	let coldCalls = 0;
	const coldHandle = createAmsatStatusHandler({
		fetchImpl: async () => { coldCalls++; return new Response("down", { status: 503 }); },
		now: () => coldClock,
	});
	assert.equal((await coldHandle()).status, 502);
	const afterFirstFail = coldCalls;
	assert.ok(afterFirstFail >= 1);
	// Inside initial backoff (60s): no upstream call
	coldClock += BACKOFF_BASE_MS - 1000;
	assert.equal((await coldHandle()).status, 502);
	assert.equal(coldCalls, afterFirstFail);
	// After 1st backoff (60s): retries and enters 2nd backoff (120s)
	coldClock += 2000;
	assert.equal((await coldHandle()).status, 502);
	const afterSecondFail = coldCalls;
	assert.ok(afterSecondFail > afterFirstFail);
	coldClock += BACKOFF_BASE_MS + 1000; // 61s < 120s -> still backing off!
	assert.equal((await coldHandle()).status, 502);
	assert.equal(coldCalls, afterSecondFail);
});

test("satellite picker displays all 5 AMSAT activity states, keeps FM 2h filter off by default, and preserves selections across filter, refresh, and fallback", async () => {
	class Element {
		constructor() { this.children = []; this.listeners = {}; this.value = ""; this.dataset = {}; this.checked = false; this.disabled = false; }
		addEventListener(type, handler) { this.listeners[type] = handler; }
		async fire(type) { return this.listeners[type]?.({ target: this }); }
		append(...children) { this.children.push(...children); }
		replaceChildren(...children) { this.children = children; }
		querySelectorAll(selector) {
			const descendants = this.children.flatMap((child) => [child, ...child.querySelectorAll("*")]);
			return selector === "*" ? descendants : descendants.filter((child) =>
				child.type === "checkbox" && (selector !== "input:checked" || child.checked));
		}
		click() {}
	}
	const ids = [
		"satellite-tle", "satellite-tle-file", "tle-latest", "satellite-tle-options", "satellite-tle-build",
		"satellite-tle-push", "satellite-tle-status", "tle-provider", "satellite-tle-search",
		"satellite-tle-fm-heard", "satellite-tle-activity-status", "satellite-tle-activity-refresh",
	];
	const elements = Object.fromEntries(ids.map((id) => [id, new Element()]));
	elements["satellite-tle"].dataset.amsatStatusApi = "/api/amsat-status";
	const strings = await readFile(new URL("../i18n/en.json", import.meta.url), "utf8");
	const oldDocument = globalThis.document, oldFetch = globalThis.fetch;
	const oldCreate = URL.createObjectURL, oldRevoke = URL.revokeObjectURL, oldTimeout = globalThis.setTimeout;
	const storage = new Map();
	const storageDescriptor = Object.getOwnPropertyDescriptor(globalThis, "localStorage");
	const downloads = [];

	const isoAgo = (minutesAgo) => new Date(Date.now() - minutesAgo * 60 * 1000).toISOString().replace(/\.\d{3}Z$/, "Z");
	const makeStatusPayload = ({ stale = false } = {}) => ({
		schema_version: 1,
		hours: 24,
		fetched_at: isoAgo(stale ? 45 : 3),
		summary_fetched_at: isoAgo(stale ? 45 : 3),
		catalog_fetched_at: isoAgo(60),
		stale,
		catalog: [
			{ name: "ISS_[FM]", display_name: "ISS [FM]", norad_cat_id: 25544 },
			{ name: "ISS_[UHF_Digi]", display_name: "ISS [UHF Digi]", norad_cat_id: 25544 },
			{ name: "SO-50_[FM]", display_name: "SO-50 [FM]", norad_cat_id: 27607 },
			{ name: "IO-86_[FM]", display_name: "IO-86 [FM]", norad_cat_id: 40931 },
			{ name: "AO-91_[FM]", display_name: "AO-91 [FM]", norad_cat_id: 43017 },
			{ name: "RS40S_[SSTV]", display_name: "RS40S [SSTV]", norad_cat_id: 57172 },
		],
		summary: [
			{ name: "ISS_[FM]", report: "Mixed_ignored", report_count: 1, latest_observation_time: isoAgo(5) },
			{ name: "ISS_[FM]", report: "Heard", report_count: 12, latest_observation_time: isoAgo(15) },
			{ name: "ISS_[FM]", report: "Not Heard", report_count: 2, latest_observation_time: isoAgo(180) },
			{ name: "ISS_[UHF_Digi]", report: "Heard", report_count: 4, latest_observation_time: isoAgo(20) },
			{ name: "SO-50_[FM]", report: "Heard", report_count: 6, latest_observation_time: isoAgo(30) },
			{ name: "IO-86_[FM]", report: "Telemetry Only", report_count: 2, latest_observation_time: isoAgo(90) },
			{ name: "RS40S_[SSTV]", report: "Heard", report_count: 8, latest_observation_time: isoAgo(10) },
		],
	});

	let statusMode = "ok";
	const catalogToday = () => {
		const date = new Date();
		const day = Math.floor((Date.UTC(date.getUTCFullYear(), date.getUTCMonth(), date.getUTCDate()) -
			Date.UTC(date.getUTCFullYear(), 0, 1)) / 86400000) + 1;
		const epoch = `${String(date.getUTCFullYear() % 100).padStart(2, "0")}${String(day).padStart(3, "0")}.00000000`;
		return SAMPLE.split("\n").map((line) => {
			if (!line.startsWith("1 ")) return line;
			const body = line.slice(0, 18) + epoch + line.slice(32, 68);
			const sum = [...body].reduce((total, char) =>
				total + (char >= "0" && char <= "9" ? Number(char) : char === "-" ? 1 : 0), 0);
			return body + sum % 10;
		}).join("\n");
	};

	const waitTick = () => new Promise((resolve) => oldTimeout(resolve, 10));

	try {
		globalThis.document = {
			getElementById: (id) => id === "i18n" ? { textContent: strings } : elements[id] || null,
			createElement: () => new Element(),
		};
		globalThis.fetch = async (url) => {
			if (url === "/api/amsat-status") {
				if (statusMode === "unavailable") return new Response("down", { status: 502 });
				return new Response(JSON.stringify(makeStatusPayload({ stale: statusMode === "stale" })), { status: 200 });
			}
			return new Response(catalogToday(), { status: 200 });
		};
		URL.createObjectURL = (blob) => { downloads.push(blob); return "blob:test"; };
		URL.revokeObjectURL = () => {};
		globalThis.setTimeout = (fn) => { fn(); return 0; };
		Object.defineProperty(globalThis, "localStorage", { configurable: true, value: {
			getItem: (key) => storage.get(key) ?? null, setItem: (key, value) => storage.set(key, value),
		} });

		await import("../static/js/tletool.js?activity-test=1");
		await waitTick();

		// Filter starts OFF by default
		assert.equal(elements["satellite-tle-fm-heard"].checked, false);
		assert.equal(elements["satellite-tle-fm-heard"].disabled, false);
		assert.equal(elements["satellite-tle-activity-status"].dataset.state, "ok");

		const row = (id) => elements["satellite-tle-options"].children.find((item) => item.dataset?.id === String(id));
		// Check distinct display states: mixed, heard (with age), telemetry_only, no_recent, and non-FM separation
		assert.equal(row(25544).dataset.activityState, "mixed");
		assert.match(row(25544).children[3].children[0].textContent, /FM · Mixed \(12 heard, 2 not heard\) · 15 min ago/);
		assert.match(row(25544).children[3].children[1].textContent, /Separate non-FM: UHF Digi heard 20 min ago/);
		assert.equal(row(27607).dataset.activityState, "heard");
		assert.match(row(27607).children[3].children[0].textContent, /FM · Heard 30 min ago/);
		assert.equal(row(40931).dataset.activityState, "telemetry_only");
		assert.match(row(40931).children[3].children[0].textContent, /FM · Telemetry only · 1 h ago/);
		assert.equal(row(43017).dataset.activityState, "no_recent");
		assert.match(row(43017).children[3].children[0].textContent, /FM · No recent reports \(24 h\)/);
		assert.equal(row(57172).dataset.activityState, "heard");
		assert.match(row(57172).children[3].children[0].textContent, /SSTV · Heard 10 min ago/);

		// Load TLEs (default selection is [25544, 27607, 43017], where 43017 has NO recent reports)
		await elements["tle-latest"].fire("click");
		assert.equal(elements["satellite-tle-options"].children.length, 3);

		// Turn ON "FM heard in the last 2 hours": hides AO-91 (43017) & non-FM, but preserves 43017 in selection!
		elements["satellite-tle-fm-heard"].checked = true;
		await elements["satellite-tle-fm-heard"].fire("change");
		assert.deepEqual(
			elements["satellite-tle-options"].children.map((r) => Number(r.dataset.id)),
			[25544, 27607],
		);
		// Creating a bundle while filtered keeps all 3 selected satellites intact
		await elements["satellite-tle-build"].fire("click");
		assert.deepEqual(JSON.parse(await downloads[0].text()).profile_ids, [25544, 27607, 43017]);

		// Refresh into STALE state: shows stale state, disables filter, falls back to full list, keeps selections intact!
		statusMode = "stale";
		await elements["satellite-tle-activity-refresh"].fire("click");
		await waitTick();
		assert.equal(elements["satellite-tle-activity-status"].dataset.state, "stale");
		assert.match(elements["satellite-tle-activity-status"].textContent, /stale/i);
		assert.equal(elements["satellite-tle-fm-heard"].disabled, true);
		assert.deepEqual(
			elements["satellite-tle-options"].children.map((r) => Number(r.dataset.id)),
			[25544, 27607, 43017],
		);
		assert.equal(row(25544).dataset.activityState, "stale");
		assert.match(row(25544).children[3].children[0].textContent, /FM · Stale/);
		// Normal TLE loading & bundling still work while stale
		await elements["satellite-tle-build"].fire("click");
		assert.deepEqual(JSON.parse(await downloads[1].text()).profile_ids, [25544, 27607, 43017]);

		// Refresh into UNAVAILABLE state: shows unavailable state, keeps full list & selections & TLE loading usable!
		statusMode = "unavailable";
		await elements["satellite-tle-activity-refresh"].fire("click");
		await waitTick();
		assert.equal(elements["satellite-tle-activity-status"].dataset.state, "unavailable");
		assert.match(elements["satellite-tle-activity-status"].textContent, /unavailable/i);
		assert.equal(elements["satellite-tle-fm-heard"].disabled, true);
		assert.deepEqual(
			elements["satellite-tle-options"].children.map((r) => Number(r.dataset.id)),
			[25544, 27607, 43017],
		);
		await elements["satellite-tle-build"].fire("click");
		assert.deepEqual(JSON.parse(await downloads[2].text()).profile_ids, [25544, 27607, 43017]);
	} finally {
		if (storageDescriptor) Object.defineProperty(globalThis, "localStorage", storageDescriptor);
		else delete globalThis.localStorage;
		globalThis.document = oldDocument;
		globalThis.fetch = oldFetch;
		URL.createObjectURL = oldCreate;
		URL.revokeObjectURL = oldRevoke;
		globalThis.setTimeout = oldTimeout;
	}
});

test("late AMSAT activity response does not interrupt an active push or overwrite finished status", async () => {
	class Element {
		constructor() { this.children = []; this.listeners = {}; this.value = ""; this.dataset = {}; this.checked = false; this.disabled = false; }
		addEventListener(type, handler) { this.listeners[type] = handler; }
		async fire(type) { return this.listeners[type]?.({ target: this }); }
		append(...children) { this.children.push(...children); }
		replaceChildren(...children) { this.children = children; }
		querySelectorAll(selector) {
			const descendants = this.children.flatMap((child) => [child, ...child.querySelectorAll("*")]);
			return selector === "*" ? descendants : descendants.filter((child) =>
				child.type === "checkbox" && (selector !== "input:checked" || child.checked));
		}
		click() {}
	}
	const ids = [
		"satellite-tle", "satellite-tle-file", "tle-latest", "satellite-tle-options", "satellite-tle-build",
		"satellite-tle-push", "satellite-tle-status", "tle-provider", "satellite-tle-search",
		"satellite-tle-fm-heard", "satellite-tle-activity-status", "satellite-tle-activity-refresh",
	];
	const elements = Object.fromEntries(ids.map((id) => [id, new Element()]));
	elements["satellite-tle"].dataset.amsatStatusApi = "/api/amsat-status";
	const strings = await readFile(new URL("../i18n/en.json", import.meta.url), "utf8");
	const oldDocument = globalThis.document, oldFetch = globalThis.fetch, oldTimeout = globalThis.setTimeout;
	const oldNavigator = Object.getOwnPropertyDescriptor(globalThis, "navigator");
	const storage = new Map();
	const storageDescriptor = Object.getOwnPropertyDescriptor(globalThis, "localStorage");

	let resolveActivity;
	let activityFetches = 0;
	let rejectPort;
	const isoNow = () => new Date().toISOString().replace(/\.\d{3}Z$/, "Z");
	const statusResponse = () => new Response(JSON.stringify({
		schema_version: 1,
		hours: 24,
		fetched_at: isoNow(),
		summary_fetched_at: isoNow(),
		catalog_fetched_at: isoNow(),
		stale: false,
		catalog: [{ name: "ISS_[FM]", display_name: "ISS [FM]", norad_cat_id: 25544 }],
		summary: [{ name: "ISS_[FM]", report: "Heard", report_count: 5, latest_observation_time: isoNow() }],
	}), { status: 200 });

	const catalogToday = () => {
		const date = new Date();
		const day = Math.floor((Date.UTC(date.getUTCFullYear(), date.getUTCMonth(), date.getUTCDate()) -
			Date.UTC(date.getUTCFullYear(), 0, 1)) / 86400000) + 1;
		const epoch = `${String(date.getUTCFullYear() % 100).padStart(2, "0")}${String(day).padStart(3, "0")}.00000000`;
		return SAMPLE.split("\n").map((line) => {
			if (!line.startsWith("1 ")) return line;
			const body = line.slice(0, 18) + epoch + line.slice(32, 68);
			const sum = [...body].reduce((total, char) =>
				total + (char >= "0" && char <= "9" ? Number(char) : char === "-" ? 1 : 0), 0);
			return body + sum % 10;
		}).join("\n");
	};
	const waitTick = () => new Promise((resolve) => oldTimeout(resolve, 10));

	try {
		globalThis.document = {
			getElementById: (id) => id === "i18n" ? { textContent: strings } : elements[id] || null,
			createElement: () => new Element(),
			addEventListener: () => {},
		};
		Object.defineProperty(globalThis, "navigator", {
			configurable: true,
			value: {
				serial: {
					requestPort: () => new Promise((_, reject) => { rejectPort = reject; }),
				},
			},
		});
		globalThis.fetch = async (url) => {
			if (url === "/api/amsat-status") {
				activityFetches++;
				if (activityFetches === 1) return new Promise((resolve) => { resolveActivity = resolve; });
				return statusResponse();
			}
			return new Response(catalogToday(), { status: 200 });
		};
		Object.defineProperty(globalThis, "localStorage", { configurable: true, value: {
			getItem: (key) => storage.get(key) ?? null, setItem: (key, value) => storage.set(key, value),
		} });

		await import("../static/js/tletool.js?race-test=1");
		// Load TLEs while initial activity fetch is still pending
		await elements["tle-latest"].fire("click");
		assert.equal(elements["satellite-tle-push"].disabled, false);

		// Start pushing to the radio (pauses on requestPort)
		const pushPromise = elements["satellite-tle-push"].fire("click");
		await waitTick();
		const progressStatus = elements["satellite-tle-status"].textContent;
		assert.equal(elements["satellite-tle-push"].disabled, true);
		assert.equal(elements["satellite-tle-build"].disabled, true);
		assert.ok(elements["satellite-tle-options"].querySelectorAll("input").every((box) => box.disabled));

		// Late initial activity response arrives MID-PUSH
		resolveActivity(statusResponse());
		await waitTick();

		// Must NOT re-enable Push/Create/filter/refresh/checkboxes or overwrite push progress!
		assert.equal(elements["satellite-tle-push"].disabled, true);
		assert.equal(elements["satellite-tle-build"].disabled, true);
		assert.equal(elements["satellite-tle-fm-heard"].disabled, true);
		assert.equal(elements["satellite-tle-activity-refresh"].disabled, true);
		assert.ok(elements["satellite-tle-options"].querySelectorAll("input").every((box) => box.disabled));
		assert.equal(elements["satellite-tle-status"].textContent, progressStatus);

		// Push finishes (cancels/fails): deferred activity badges render cleanly and error status is preserved
		rejectPort(new Error("user cancelled port chooser"));
		await pushPromise;
		const finishedStatus = elements["satellite-tle-status"].textContent;
		assert.match(finishedStatus, /user cancelled port chooser/);
		assert.equal(elements["satellite-tle-push"].disabled, false);
		assert.equal(elements["satellite-tle-fm-heard"].disabled, false);
		assert.equal(elements["satellite-tle-activity-refresh"].disabled, false);
		assert.ok(elements["satellite-tle-options"].querySelectorAll("input").every((box) => !box.disabled));
		const issRow = elements["satellite-tle-options"].children.find((item) => item.dataset?.id === "25544");
		assert.equal(issRow.dataset.activityState, "heard");

		// Manual activity refresh after push completes must NOT overwrite the finished push status text
		await elements["satellite-tle-activity-refresh"].fire("click");
		await waitTick();
		assert.equal(elements["satellite-tle-status"].textContent, finishedStatus);
	} finally {
		if (oldNavigator) Object.defineProperty(globalThis, "navigator", oldNavigator);
		else delete globalThis.navigator;
		if (storageDescriptor) Object.defineProperty(globalThis, "localStorage", storageDescriptor);
		else delete globalThis.localStorage;
		globalThis.document = oldDocument;
		globalThis.fetch = oldFetch;
		globalThis.setTimeout = oldTimeout;
	}
});

test("loaded AMSAT activity snapshot transitions to stale and recalculates ages over time", async () => {
	class Element {
		constructor() { this.children = []; this.listeners = {}; this.value = ""; this.dataset = {}; this.checked = false; this.disabled = false; }
		addEventListener(type, handler) { this.listeners[type] = handler; }
		async fire(type) { return this.listeners[type]?.({ target: this }); }
		append(...children) { this.children.push(...children); }
		replaceChildren(...children) { this.children = children; }
		querySelectorAll(selector) {
			const descendants = this.children.flatMap((child) => [child, ...child.querySelectorAll("*")]);
			return selector === "*" ? descendants : descendants.filter((child) =>
				child.type === "checkbox" && (selector !== "input:checked" || child.checked));
		}
		click() {}
	}
	const ids = [
		"satellite-tle", "satellite-tle-file", "tle-latest", "satellite-tle-options", "satellite-tle-build",
		"satellite-tle-push", "satellite-tle-status", "tle-provider", "satellite-tle-search",
		"satellite-tle-fm-heard", "satellite-tle-activity-status", "satellite-tle-activity-refresh",
	];
	const elements = Object.fromEntries(ids.map((id) => [id, new Element()]));
	elements["satellite-tle"].dataset.amsatStatusApi = "/api/amsat-status";
	const strings = await readFile(new URL("../i18n/en.json", import.meta.url), "utf8");
	const oldDocument = globalThis.document, oldFetch = globalThis.fetch, oldTimeout = globalThis.setTimeout;
	const oldDateNow = Date.now;
	const storage = new Map();
	const storageDescriptor = Object.getOwnPropertyDescriptor(globalThis, "localStorage");

	let fakeNow = Date.parse("2026-12-16T20:00:00Z");
	const isoAt = (ms) => new Date(ms).toISOString().replace(/\.\d{3}Z$/, "Z");
	const waitTick = () => new Promise((resolve) => oldTimeout(resolve, 10));

	try {
		Date.now = () => fakeNow;
		globalThis.document = {
			getElementById: (id) => id === "i18n" ? { textContent: strings } : elements[id] || null,
			createElement: () => new Element(),
			addEventListener: () => {},
		};
		globalThis.fetch = async (url) => {
			if (url === "/api/amsat-status") {
				return new Response(JSON.stringify({
					schema_version: 1,
					hours: 24,
					fetched_at: isoAt(fakeNow - 2 * 60 * 1000),
					summary_fetched_at: isoAt(fakeNow - 2 * 60 * 1000),
					catalog_fetched_at: isoAt(fakeNow - 10 * 60 * 1000),
					stale: false,
					catalog: [
						{ name: "ISS_[FM]", display_name: "ISS [FM]", norad_cat_id: 25544 },
						{ name: "AO-91_[FM]", display_name: "AO-91 [FM]", norad_cat_id: 43017 },
					],
					summary: [
						{ name: "ISS_[FM]", report: "Heard", report_count: 8, latest_observation_time: isoAt(fakeNow - 10 * 60 * 1000) },
					],
				}), { status: 200 });
			}
			throw new Error(`unexpected fetch ${url}`);
		};
		Object.defineProperty(globalThis, "localStorage", { configurable: true, value: {
			getItem: (key) => storage.get(key) ?? null, setItem: (key, value) => storage.set(key, value),
		} });

		await import("../static/js/tletool.js?stale-age-test=1");
		await waitTick();

		// Fresh right after load: status is ok ("2 min ago"), filter works and keeps only ISS
		assert.equal(elements["satellite-tle-activity-status"].dataset.state, "ok");
		assert.match(elements["satellite-tle-activity-status"].textContent, /2 min ago/);
		assert.equal(elements["satellite-tle-fm-heard"].disabled, false);
		elements["satellite-tle-fm-heard"].checked = true;
		await elements["satellite-tle-fm-heard"].fire("change");
		assert.deepEqual(elements["satellite-tle-options"].children.map((r) => Number(r.dataset.id)), [25544]);

		// Advance clock 3 hours (well past AMSAT_STATUS_STALE_MS = 30 min) without reloading
		fakeNow += 3 * 60 * 60 * 1000;
		assert.ok(3 * 60 * 60 * 1000 > AMSAT_STATUS_STALE_MS);

		// Interacting with the filter or search immediately transitions to stale, recalculates age ("3 h ago"),
		// disables the filter, falls back to the full satellite list, and marks linked rows stale
		await elements["satellite-tle-fm-heard"].fire("change");
		assert.equal(elements["satellite-tle-activity-status"].dataset.state, "stale");
		assert.match(elements["satellite-tle-activity-status"].textContent, /3 h ago/);
		assert.equal(elements["satellite-tle-fm-heard"].disabled, true);
		assert.equal(elements["satellite-tle-options"].children.length, SATELLITES.length);
		const issRow = elements["satellite-tle-options"].children.find((item) => item.dataset?.id === "25544");
		assert.equal(issRow.dataset.activityState, "stale");
		assert.match(issRow.children[3].children[0].textContent, /FM · Stale.*3 h ago/);
	} finally {
		Date.now = oldDateNow;
		if (storageDescriptor) Object.defineProperty(globalThis, "localStorage", storageDescriptor);
		else delete globalThis.localStorage;
		globalThis.document = oldDocument;
		globalThis.fetch = oldFetch;
		globalThis.setTimeout = oldTimeout;
	}
});

test("periodic and visibility refreshes update badges in place and preserve checkbox focus", async () => {
	let activeElement = null;
	class Element {
		constructor() { this.children = []; this.listeners = {}; this.value = ""; this.dataset = {}; this.checked = false; this.disabled = false; }
		addEventListener(type, handler) { this.listeners[type] = handler; }
		async fire(type) { return this.listeners[type]?.({ target: this }); }
		append(...children) { this.children.push(...children); }
		replaceChildren(...children) { this.children = children; }
		focus() { activeElement = this; }
		querySelectorAll(selector) {
			const descendants = this.children.flatMap((child) => [child, ...child.querySelectorAll("*")]);
			return selector === "*" ? descendants : descendants.filter((child) =>
				child.type === "checkbox" && (selector !== "input:checked" || child.checked));
		}
		click() {}
	}
	const ids = [
		"satellite-tle", "satellite-tle-file", "tle-latest", "satellite-tle-options", "satellite-tle-build",
		"satellite-tle-push", "satellite-tle-status", "tle-provider", "satellite-tle-search",
		"satellite-tle-fm-heard", "satellite-tle-activity-status", "satellite-tle-activity-refresh",
	];
	const elements = Object.fromEntries(ids.map((id) => [id, new Element()]));
	elements["satellite-tle"].dataset.amsatStatusApi = "/api/amsat-status";
	const strings = await readFile(new URL("../i18n/en.json", import.meta.url), "utf8");
	const oldDocument = globalThis.document, oldFetch = globalThis.fetch;
	const oldTimeout = globalThis.setTimeout, oldInterval = globalThis.setInterval, oldDateNow = Date.now;
	const storage = new Map();
	const storageDescriptor = Object.getOwnPropertyDescriptor(globalThis, "localStorage");

	let fakeNow = Date.parse("2026-12-16T20:00:00Z");
	const isoAt = (ms) => new Date(ms).toISOString().replace(/\.\d{3}Z$/, "Z");
	const waitTick = () => new Promise((resolve) => oldTimeout(resolve, 10));
	let intervalCallback = null;
	let visibilityCallback = null;

	try {
		Date.now = () => fakeNow;
		globalThis.setInterval = (fn) => { intervalCallback = fn; return { unref() {} }; };
		globalThis.document = {
			get activeElement() { return activeElement; },
			visibilityState: "visible",
			getElementById: (id) => id === "i18n" ? { textContent: strings } : elements[id] || null,
			createElement: () => new Element(),
			addEventListener: (type, fn) => { if (type === "visibilitychange") visibilityCallback = fn; },
		};
		globalThis.fetch = async (url) => {
			if (url === "/api/amsat-status") {
				return new Response(JSON.stringify({
					schema_version: 1,
					hours: 24,
					fetched_at: isoAt(fakeNow - 2 * 60 * 1000),
					summary_fetched_at: isoAt(fakeNow - 2 * 60 * 1000),
					catalog_fetched_at: isoAt(fakeNow - 10 * 60 * 1000),
					stale: false,
					catalog: [
						{ name: "ISS_[FM]", display_name: "ISS [FM]", norad_cat_id: 25544 },
						{ name: "SO-50_[FM]", display_name: "SO-50 [FM]", norad_cat_id: 27607 },
					],
					summary: [
						{ name: "ISS_[FM]", report: "Heard", report_count: 8, latest_observation_time: isoAt(fakeNow - 10 * 60 * 1000) },
						{ name: "SO-50_[FM]", report: "Heard", report_count: 2, latest_observation_time: isoAt(fakeNow - 115 * 60 * 1000) },
					],
				}), { status: 200 });
			}
			throw new Error(`unexpected fetch ${url}`);
		};
		Object.defineProperty(globalThis, "localStorage", { configurable: true, value: {
			getItem: (key) => storage.get(key) ?? null, setItem: (key, value) => storage.set(key, value),
		} });

		await import("../static/js/tletool.js?focus-test=1");
		await waitTick();
		assert.equal(typeof intervalCallback, "function");
		assert.equal(typeof visibilityCallback, "function");

		// 1. Focus ISS checkbox and trigger a periodic refresh + visibility refresh when visible list hasn't changed:
		//    must update ages in place without replacing the checkbox DOM node or dropping focus.
		const findRow = (id) => elements["satellite-tle-options"].children.find((item) => item.dataset?.id === String(id));
		const issRowBefore = findRow(25544);
		const issCheckboxBefore = issRowBefore.children[0];
		issCheckboxBefore.focus();
		assert.equal(document.activeElement, issCheckboxBefore);

		fakeNow += 5 * 60 * 1000; // +5 min (snapshot 7 min old, ISS heard 15 min ago)
		intervalCallback();
		assert.equal(findRow(25544), issRowBefore, "row element stays mounted in place");
		assert.equal(findRow(25544).children[0], issCheckboxBefore, "checkbox node is not recreated");
		assert.equal(document.activeElement, issCheckboxBefore, "focus stays on the exact checkbox");
		assert.match(elements["satellite-tle-activity-status"].textContent, /7 min ago/);
		assert.match(issRowBefore.children[3].children[0].textContent, /15 min ago/);

		fakeNow += 2 * 60 * 1000; // +2 min (snapshot 9 min old, ISS heard 17 min ago)
		visibilityCallback();
		assert.equal(findRow(25544).children[0], issCheckboxBefore);
		assert.equal(document.activeElement, issCheckboxBefore);
		assert.match(elements["satellite-tle-activity-status"].textContent, /9 min ago/);
		assert.match(issRowBefore.children[3].children[0].textContent, /17 min ago/);

		// 2. When the FM 2h filter is on and a focused row (SO-50) ages out of the 2-hour window, the rebuild
		//    restores focus to the nearest remaining row (ISS).
		fakeNow = Date.parse("2026-12-16T20:02:00Z"); // SO-50 is 117 min ago -> both ISS & SO-50 qualify
		elements["satellite-tle-fm-heard"].checked = true;
		await elements["satellite-tle-fm-heard"].fire("change");
		assert.deepEqual(elements["satellite-tle-options"].children.map((r) => Number(r.dataset.id)), [25544, 27607]);
		findRow(27607).children[0].focus();
		assert.equal(document.activeElement.id, "tle-satellite-27607");
		fakeNow += 5 * 60 * 1000; // SO-50 is now 122 min ago -> drops out of 2h filter, ISS remains
		intervalCallback();
		assert.deepEqual(elements["satellite-tle-options"].children.map((r) => Number(r.dataset.id)), [25544]);
		assert.equal(document.activeElement, findRow(25544).children[0], "focus moves to nearest remaining row");

		// 3. Advancing 3 hours makes snapshot stale and expands back to all rows: focus returns to same satellite (ISS).
		fakeNow += 3 * 60 * 60 * 1000;
		intervalCallback();
		assert.equal(elements["satellite-tle-activity-status"].dataset.state, "stale");
		assert.equal(elements["satellite-tle-options"].children.length, SATELLITES.length);
		assert.equal(document.activeElement, findRow(25544).children[0], "focus restored to same satellite after rebuild");
	} finally {
		Date.now = oldDateNow;
		globalThis.setInterval = oldInterval;
		if (storageDescriptor) Object.defineProperty(globalThis, "localStorage", storageDescriptor);
		else delete globalThis.localStorage;
		globalThis.document = oldDocument;
		globalThis.fetch = oldFetch;
		globalThis.setTimeout = oldTimeout;
	}
});
