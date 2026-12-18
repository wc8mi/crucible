// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 RadioFoundry Theme Pack contributors
// Copyright (c) 2026 David Behnke
// Theme packs in the browser (docs/spec/theme-packs.md): the JSON source format, the binary pack, and the transfer over
// the fast codeplug protocol's theme area (cps-fast.md 3.7). The formats are those of RadioFoundry pull request #1221,
// so a pack made there loads here.

import { AREA_THEME, BLOCK, FastError, REASON } from "./codeplug/fastlink.js";
import { crc32, equal } from "./flasher/bytes.js";

export const MAX_THEMES = 10, MAX_NAME_BYTES = 23;
export const HEADER_SIZE = 20, ENTRY_SIZE = 60;
export const SOURCE_FORMAT = "rfoundry-theme-pack", VERSION = 1;
// The pack's order of the 18 colors (core/ui/ui_screens.h ui_colors_t)
export const COLOR_FIELDS = [
	"bg", "fg", "dim", "line", "tx", "rx", "warn", "idle", "pill_fg", "pill_dark_fg", "focus",
	"hint_bg", "priv", "idle_fg", "focus_fg", "chnum", "strip_bg", "strip_warn",
];
// Credit kept in every file this page saves
const SPDX = "MIT";
const COPYRIGHT = "Copyright (c) 2026 The RadioFoundry Authors; Copyright (c) 2026 RadioFoundry Theme Pack contributors";

export class ThemePackError extends Error {
	constructor(translationKey, translationParams = {}, message = translationKey) {
		super(message);
		this.name = "ThemePackError";
		Object.assign(this, { translationKey, translationParams });
	}
}

const fail = (key, params) => { throw new ThemePackError(`tools.theme.err.${key}`, params); };
const enc = new TextEncoder();

export function nameError(name) {
	if (typeof name !== "string" || !name || enc.encode(name).length > MAX_NAME_BYTES) return "name_length";
	// eslint-disable-next-line no-control-regex
	return /[\u0000-\u001f\u007f]/.test(name) ? "name_chars" : null;
}

export const isHex = (s) => typeof s === "string" && /^#[0-9a-fA-F]{6}$/.test(s);

export function toRgb565(hex) {
	const v = parseInt(hex.slice(1), 16);
	return ((v >> 19) << 11) | (((v >> 10) & 0x3F) << 5) | ((v >> 3) & 0x1F);
}

// The color the radio shows, as 8-bit channels (the low bits repeat the high ones)
export function rgbOf565(c) {
	const r = c >> 11, g = (c >> 5) & 0x3F, b = c & 0x1F;
	return [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)];
}

export const hexOf565 = (c) => "#" + rgbOf565(c).map((x) => x.toString(16).padStart(2, "0")).join("").toUpperCase();

function checkThemes(themes) {
	if (!Array.isArray(themes) || themes.length < 1 || themes.length > MAX_THEMES) fail("count", { max: MAX_THEMES });
	const seen = new Set();
	for (const [i, theme] of themes.entries()) {
		const n = i + 1;
		const bad = nameError(theme.name);
		if (bad) fail(bad, { n, max: MAX_NAME_BYTES });
		const key = theme.name.toLocaleLowerCase("en-US");
		if (seen.has(key)) fail("name_twice", { name: theme.name });
		seen.add(key);
		for (const f of COLOR_FIELDS) if (!isHex(theme.colors?.[f])) fail("color", { n, color: f });
	}
	return themes;
}

// A source file's themes: [{name, colors: {field: "#RRGGBB"}}]. Spaces around a name or a color are dropped, as
// RadioFoundry's builder does when it opens a file
export function parseSource(text) {
	let doc;
	try {
		doc = JSON.parse(text);
	} catch {
		fail("json");
	}
	if (doc?.format !== SOURCE_FORMAT || doc.version !== VERSION || !Array.isArray(doc.themes)) fail("format");
	const themes = doc.themes.map((t) => {
		if (Object.keys(t || {}).some((k) => k !== "name" && k !== "colors")) fail("format");
		const keys = Object.keys(t?.colors || {});
		if (keys.length !== COLOR_FIELDS.length || keys.some((k) => !COLOR_FIELDS.includes(k))) fail("colors");
		const name = typeof t.name === "string" ? t.name.trim() : t.name;
		return { name, colors: Object.fromEntries(COLOR_FIELDS.map((f) => [f, String(t.colors[f]).trim().toUpperCase()])) };
	});
	return checkThemes(themes);
}

export function toSource(themes) {
	checkThemes(themes);
	return JSON.stringify({ _spdx: SPDX, _copyright: COPYRIGHT, format: SOURCE_FORMAT, version: VERSION,
		themes: themes.map((t) => ({ name: t.name, colors: Object.fromEntries(COLOR_FIELDS.map((f) => [f, t.colors[f]])) })),
	}, null, 2) + "\n";
}

export function encodePack(themes) {
	checkThemes(themes);
	const out = new Uint8Array(HEADER_SIZE + themes.length * ENTRY_SIZE);
	const view = new DataView(out.buffer);
	for (const [i, t] of themes.entries()) {
		const at = HEADER_SIZE + i * ENTRY_SIZE, name = enc.encode(t.name);
		out[at] = name.length;
		out.set(name, at + 1);
		COLOR_FIELDS.forEach((f, k) => view.setUint16(at + 24 + 2 * k, toRgb565(t.colors[f]), true));
	}
	out.set(enc.encode("RFTP"), 0);
	view.setUint16(4, VERSION, true);
	view.setUint16(6, HEADER_SIZE, true);
	view.setUint32(8, out.length - HEADER_SIZE, true);
	view.setUint16(12, themes.length, true);
	view.setUint32(16, crc32(out.subarray(HEADER_SIZE)), true);
	return out;
}

// A binary pack's themes. exact: a file must end where the pack does; the radio's block goes on with 0xFF
export function decodePack(bytes, { exact = true } = {}) {
	if (bytes.length < HEADER_SIZE || String.fromCharCode(...bytes.subarray(0, 4)) !== "RFTP") fail("not_pack");
	const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	const count = view.getUint16(12, true), len = view.getUint32(8, true);
	if (view.getUint16(4, true) !== VERSION || view.getUint16(6, true) !== HEADER_SIZE || view.getUint16(14, true) !== 0 ||
	    count < 1 || count > MAX_THEMES || len !== count * ENTRY_SIZE || HEADER_SIZE + len > bytes.length ||
	    (exact && HEADER_SIZE + len !== bytes.length)) fail("not_pack");
	if (crc32(bytes.subarray(HEADER_SIZE, HEADER_SIZE + len)) !== view.getUint32(16, true)) fail("damaged");
	const dec = new TextDecoder("utf-8", { fatal: true });
	const themes = [];
	for (let i = 0; i < count; i++) {
		const at = HEADER_SIZE + i * ENTRY_SIZE, n = bytes[at];
		if (n < 1 || n > MAX_NAME_BYTES || bytes.subarray(at + 1 + n, at + 24).some((x) => x !== 0)) fail("damaged");
		let name;
		try {
			name = dec.decode(bytes.subarray(at + 1, at + 1 + n));
		} catch {
			fail("damaged");
		}
		if (nameError(name)) fail("damaged");
		themes.push({ name, colors: Object.fromEntries(COLOR_FIELDS.map((f, k) => [f, hexOf565(view.getUint16(at + 24 + 2 * k, true))])) });
	}
	return themes;
}

// A theme pack area's block: the pack padded with 0xFF, or all 0xFF for no pack
function blockOf(themes) {
	const block = new Uint8Array(BLOCK).fill(0xFF);
	if (themes) block.set(encodePack(themes));
	return block;
}

function area(fast) {
	if (!fast.limits?.theme) fail("no_area");
}

// The themes stored on the radio, [] for none. fast: a FastLink whose info() was read
export async function loadThemes(fast) {
	area(fast);
	const block = await fast.read(0, AREA_THEME);
	if (block.every((x) => x === 0xFF)) return [];
	try {
		return decodePack(block, { exact: false });
	} catch {
		return fail("radio_damaged");
	}
}

// Replace the radio's pack with themes, or remove the pack (null), then read the area back. step(name) says what
// is under way: "writing", then "verifying"
export async function saveThemes(fast, themes, step = () => {}) {
	area(fast);
	if (fast.limits.writable === false) fail("storage");
	const block = blockOf(themes);
	step("writing");
	await fast.begin(false, AREA_THEME);
	try {
		await fast.write(0, block);
		await fast.commit();
	} catch (e) {
		await fast.abort().catch(() => {});
		throw e;
	}
	step("verifying");
	if (!equal(await fast.read(0, AREA_THEME), block)) fail("verify");
}

// What a failed transfer means to the user: the translation key under tools.theme.err. and its parameters, or null
// for an error that is not the radio's (a browser error, a ThemePackError with its own key)
export function transferError(e) {
	if (!(e instanceof FastError)) return null;
	if (e.status === "no answer") return { key: "tools.theme.err.no_answer", params: {} };
	// 1: firmware older than the command; 4: built without the fast protocol (cps-fast.md 3.1)
	if (e.status === 1 || e.status === 4) return { key: "tools.theme.err.firmware", params: {} };
	if (e.status === 3) return { key: "tools.theme.err.busy", params: {} };
	switch (e.reason) {
	case REASON.RANGE: return { key: "tools.theme.err.no_area", params: {} };
	case REASON.DATA: return { key: "tools.theme.err.refused", params: {} };
	case REASON.STORAGE: return { key: "tools.theme.err.storage", params: {} };
	case REASON.FLASH: return { key: "tools.theme.err.flash", params: {} };
	case REASON.STAGE_BUSY: case REASON.STATE: return { key: "tools.theme.err.busy", params: {} };
	default: return { key: "tools.theme.err.radio", params: { code: `${e.what} ${e.status}${e.reason ? `/${e.reason}` : ""}` } };
	}
}
