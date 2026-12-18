// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Theme editor page (templates/theme_pack.html, docs/spec/theme-packs.md): up to ten themes, a preview drawn from
// the radio's own screens, JSON import and export, and the pack saved to and loaded from the radio over USB. The work
// is kept in this browser only.
//
// The preview masks (img/theme-preview, tests/host/uiSim.c --theme-preview) hold, for each pixel of a screen, the two
// theme colors it is made of: red and green are their places in COLOR_FIELDS, blue the share of the first.

import {
	COLOR_FIELDS, MAX_THEMES, ThemePackError, decodePack, encodePack, hexOf565, isHex, loadThemes, nameError,
	parseSource, rgbOf565, saveThemes, toRgb565, toSource, transferError,
} from "./theme-pack.js";
import { FastLink } from "./codeplug/fastlink.js";
import {
	Link, SerialStream, RFOUNDRY_USB, CABLES, browserErrorKey, probe, serialApi, serialSupported,
} from "./flasher/link.js";
import { page } from "./i18n.js";

const { t } = page;
const $ = (id) => document.getElementById(id);
const RADIO_PORT_FILTERS = [RFOUNDRY_USB, ...CABLES];
const STORE = "rfoundry-theme-pack";
const SCREENS = ["home", "home_plain", "home_monitor", "rx_group", "rx_private", "tx", "menu", "channels", "settings_display"];
const GROUPS = [
	["screen", ["bg", "fg", "dim", "line", "hint_bg"]],
	["select", ["focus", "focus_fg", "chnum"]],
	["status", ["tx", "rx", "priv", "warn", "idle", "idle_fg", "pill_fg", "pill_dark_fg"]],
	["strip", ["strip_bg", "strip_warn"]],
];
// The radio's four built-in themes (core/ui/ui_screens.c theme_colors), in COLOR_FIELDS order, as starting points
const PRESETS = [
	["dark", "000000 FFFFFF A8A8A8 484848 E02020 28B848 F0A800 606060 FFFFFF 000000 2060C8 202020 408CFF FFFFFF FFFFFF A8A8A8 D8D8D8 884400"],
	["light", "FFFFFF 000000 585858 B0B0B0 C80000 008828 B06000 808080 FFFFFF 000000 4080E8 E0E0E0 0048C8 FFFFFF 000000 585858 D8D8D8 884400"],
	["contrast", "000000 FFFFFF FFFFFF FFFFFF FF0000 00FF00 FFFF00 FFFFFF FFFFFF 000000 0000FF 000000 00FFFF FFFFFF FFFFFF FFFFFF FFFFFF 884400"],
	["night", "000000 FF0000 B00000 700000 FF0000 B00000 FF0000 380000 000000 000000 FF0000 380000 B00000 FF0000 000000 FF0000 FF0000 000000"],
].map(([id, hexes]) => ({ id, colors: Object.fromEntries(hexes.split(" ").map((h, i) => [COLOR_FIELDS[i], `#${h}`])) }));
// Pairs that must stay readable: text on the screen, on the selected row, and on the status strip
const PAIRS = [["fg", "bg"], ["focus_fg", "focus"], ["idle_fg", "idle"]];

const DEFAULT_GALLERY = "240x320i10x5";

let themes = [], current = 0, dirty = false, busy = false;
let gallery = DEFAULT_GALLERY, radioId = "";
let previewRadios = [];	// color-screen radios from data/radios.json: {id, name, gallery, packs}
const masks = new Map();	// `${gallery}/${screen}` -> {data, width, height, roles} or a promise of it
const rows = {};		// field -> {swatch, hex}
const canSerial = serialSupported();

const fromPreset = (preset, name) => ({ name, colors: { ...preset.colors } });
const presetName = (id) => t(`tools.theme.preset.${id}`);
const errorText = (e) => {
	const xfer = transferError(e);
	if (xfer) return t(xfer.key, xfer.params);
	return e.translationKey ? t(e.translationKey, e.translationParams) :
		browserErrorKey(e) ? t(browserErrorKey(e)) : e.message;
};
const isColorDisplay = (display) => typeof display === "string" && /\bcolor\b/i.test(display);
// THEME_PACKS on: not in unsupported, not_written or default_off (radios.json)
const themePacksReady = (radio) => ![radio.unsupported, radio.not_written, radio.default_off]
	.some((list) => Array.isArray(list) && list.includes("THEME_PACKS"));
const genericPreview = () => ({ id: DEFAULT_GALLERY, name: t("tools.theme.preview_generic"), gallery: DEFAULT_GALLERY, packs: false });
const optionLabel = (radio) => radio.packs ? radio.name : t("tools.theme.preview_only", { name: radio.name });

// A name no other theme has: "Dark", "Dark 2", ...
function freeName(base) {
	const used = new Set(themes.map((x) => x.name.toLocaleLowerCase("en-US")));
	const enc = new TextEncoder();
	for (let n = 1; ; n++) {
		const tail = n === 1 ? "" : ` ${n}`;
		let head = base;
		while (enc.encode(head + tail).length > 23) head = [...head].slice(0, -1).join("");
		if (!used.has((head + tail).toLocaleLowerCase("en-US"))) return head + tail;
	}
}

function store() {
	try {
		localStorage.setItem(STORE, JSON.stringify({ themes, current, dirty, radio: radioId }));
	} catch { /* private window: the work lasts as long as the page */ }
}

function restore() {
	try {
		const s = JSON.parse(localStorage.getItem(STORE));
		const ok = Array.isArray(s?.themes) && s.themes.length >= 1 && s.themes.length <= MAX_THEMES &&
			s.themes.every((x) => typeof x.name === "string" && COLOR_FIELDS.every((f) => isHex(x.colors?.[f])));
		if (ok) {
			themes = s.themes;
			current = Math.min(Math.max(0, s.current | 0), themes.length - 1);
			dirty = !!s.dirty;
			if (typeof s.radio === "string") radioId = s.radio;
			return;
		}
	} catch { /* nothing stored, or not readable */ }
	themes = [fromPreset(PRESETS[0], t("tools.theme.first_name"))];
}

function setPreviewRadio(id) {
	const r = previewRadios.find((x) => x.id === id) || previewRadios[0];
	radioId = r?.id || DEFAULT_GALLERY;
	gallery = r?.gallery || DEFAULT_GALLERY;
	masks.clear();
	if ($("te-radio") && $("te-radio").value !== radioId) $("te-radio").value = radioId;
}

async function loadPreviewRadios() {
	const root = document.body.dataset.root || "../../";
	try {
		const r = await fetch(new URL(`${root}data/radios.json`, document.baseURI));
		if (!r.ok) throw new Error(`HTTP ${r.status}`);
		const doc = await r.json();
		previewRadios = (doc.radios || []).filter((x) => isColorDisplay(x.display) && x.gallery)
			.map((x) => ({ id: x.id, name: x.name, gallery: x.gallery, packs: themePacksReady(x), order: x.order }))
			.sort((a, b) => (a.order ?? 99) - (b.order ?? 99) || a.name.localeCompare(b.name, "en"));
	} catch {
		previewRadios = [];
	}
	if (!previewRadios.length) previewRadios = [genericPreview()];
	$("te-radio").replaceChildren(...previewRadios.map((x) => new Option(optionLabel(x), x.id)));
	// Prefer a radio that can load packs, else the first color radio from the data, else the generic class
	if (!previewRadios.some((x) => x.id === radioId)) {
		radioId = (previewRadios.find((x) => x.packs) || previewRadios[0]).id;
	}
	setPreviewRadio(radioId);
	$("te-radio").addEventListener("change", () => {
		setPreviewRadio($("te-radio").value);
		store();
		drawPreview();
	});
}

function showDirty() {
	const el = $("te-dirty");
	if (!el) return;
	el.hidden = !dirty;
	el.textContent = dirty ? t("tools.theme.status.unsaved") : "";
}

function changed() {
	dirty = true;
	store();
	showDirty();
}

// Why the pack can't be saved as it is, or null
function problem() {
	try {
		encodePack(themes);
		return null;
	} catch (e) {
		return errorText(e);
	}
}

function renderList() {
	const list = $("te-themes");
	list.replaceChildren(...themes.map((theme, i) => {
		const label = document.createElement("label");
		label.className = "te-theme";
		const input = Object.assign(document.createElement("input"), { type: "radio", name: "te-theme", checked: i === current });
		const name = Object.assign(document.createElement("span"), { className: "te-theme-name", textContent: theme.name || "—" });
		const chips = Object.assign(document.createElement("span"), { className: "te-chips" });
		chips.setAttribute("aria-hidden", "true");
		for (const f of ["bg", "fg", "focus", "rx"]) {
			const chip = document.createElement("i");
			chip.style.background = theme.colors[f];
			chips.append(chip);
		}
		input.addEventListener("change", () => { current = i; store(); renderCurrent(); });
		label.append(input, name, chips);
		return label;
	}));
	$("te-count").textContent = t("tools.theme.count", { n: themes.length, max: MAX_THEMES });
	$("te-add").disabled = busy || themes.length >= MAX_THEMES;
	$("te-duplicate").disabled = busy || themes.length >= MAX_THEMES;
	$("te-up").disabled = busy || current === 0;
	$("te-down").disabled = busy || current === themes.length - 1;
	$("te-delete").disabled = busy || themes.length === 1;
	showDirty();
}

// The list's row for the current theme, kept in step while it is edited (rebuilding the list would drop the focus)
function updateListRow() {
	const row = $("te-themes").children[current];
	if (!row) return;
	row.querySelector(".te-theme-name").textContent = themes[current].name || "—";
	const chips = row.querySelectorAll("i");
	["bg", "fg", "focus", "rx"].forEach((f, i) => { chips[i].style.background = themes[current].colors[f]; });
}

function showNameError() {
	const bad = nameError(themes[current].name);
	const name = themes[current].name.toLocaleLowerCase("en-US");
	const twice = !bad && themes.some((x, i) => i !== current && x.name.toLocaleLowerCase("en-US") === name);
	const note = $("te-name-error");
	note.textContent = bad ? t(`tools.theme.err.${bad}`, { n: current + 1, max: 23 }) :
		twice ? t("tools.theme.err.name_twice", { name: themes[current].name }) : "";
	note.hidden = !note.textContent;
	$("te-name").setAttribute("aria-invalid", String(!note.hidden));
}

function renderCurrent() {
	const theme = themes[current];
	$("te-name").value = theme.name;
	showNameError();
	for (const f of COLOR_FIELDS) {
		rows[f].swatch.value = hexOf565(toRgb565(theme.colors[f]));
		rows[f].hex.value = theme.colors[f];
		rows[f].hex.removeAttribute("aria-invalid");
	}
	renderList();
	drawPreview();
}

function setColor(field, hex, from) {
	themes[current].colors[field] = hex.toUpperCase();
	if (from !== rows[field].swatch) rows[field].swatch.value = hexOf565(toRgb565(hex));
	if (from !== rows[field].hex) rows[field].hex.value = themes[current].colors[field];
	rows[field].hex.removeAttribute("aria-invalid");
	changed();
	updateListRow();
	drawPreview();
}

function buildFields() {
	for (const [group, fields] of GROUPS) {
		const set = document.createElement("fieldset");
		set.className = "te-group";
		set.append(Object.assign(document.createElement("legend"), { textContent: t(`tools.theme.group.${group}`) }));
		for (const f of fields) {
			const row = document.createElement("div");
			row.className = "te-color";
			const swatch = Object.assign(document.createElement("input"), { type: "color", id: `te-c-${f}` });
			const text = document.createElement("div");
			const label = Object.assign(document.createElement("label"), { htmlFor: swatch.id, textContent: t(`tools.theme.color.${f}`) });
			const hint = Object.assign(document.createElement("span"), { className: "te-hint", id: `te-h-${f}`, textContent: t(`tools.theme.hint.${f}`) });
			swatch.setAttribute("aria-describedby", hint.id);
			text.append(label, hint);
			const hex = Object.assign(document.createElement("input"), { type: "text", className: "te-hex", maxLength: 7, spellcheck: false, autocomplete: "off" });
			hex.setAttribute("aria-label", t("tools.theme.hex", { name: t(`tools.theme.color.${f}`) }));
			swatch.addEventListener("input", () => setColor(f, swatch.value, swatch));
			hex.addEventListener("input", () => {
				const v = hex.value.startsWith("#") ? hex.value : `#${hex.value}`;
				if (isHex(v)) setColor(f, v, hex);
				else hex.setAttribute("aria-invalid", "true");
			});
			hex.addEventListener("change", () => {
				hex.value = themes[current].colors[f];
				hex.removeAttribute("aria-invalid");
			});
			row.append(swatch, text, hex);
			set.append(row);
			rows[f] = { swatch, hex };
		}
		$("te-fields").append(set);
	}
}

async function readMask(name) {
	const r = await fetch(new URL(`../img/theme-preview/${gallery}/${name}.png`, import.meta.url));
	if (!r.ok) throw new Error(`HTTP ${r.status}`);
	// the pixel values are data: no color management on the way in
	const bitmap = await createImageBitmap(await r.blob(), { colorSpaceConversion: "none", premultiplyAlpha: "none" });
	const canvas = Object.assign(document.createElement("canvas"), { width: bitmap.width, height: bitmap.height });
	const ctx = canvas.getContext("2d", { willReadFrequently: true });
	ctx.drawImage(bitmap, 0, 0);
	const data = ctx.getImageData(0, 0, canvas.width, canvas.height).data;
	const roles = new Set();
	for (let i = 0; i < data.length; i += 4) {
		if (data[i + 2] > 0) roles.add(data[i]);
		if (data[i + 2] < 255) roles.add(data[i + 1]);
	}
	return { data, width: canvas.width, height: canvas.height, roles };
}

function mask(name) {
	const key = `${gallery}/${name}`;
	if (!masks.has(key)) masks.set(key, readMask(name).catch((e) => { masks.delete(key); throw e; }));
	return masks.get(key);
}

// WCAG contrast of two colors as the radio shows them
function contrast(a, b) {
	const lum = (hex) => {
		const [r, g, bl] = rgbOf565(toRgb565(hex)).map((v) => {
			const s = v / 255;
			return s <= 0.04045 ? s / 12.92 : ((s + 0.055) / 1.055) ** 2.4;
		});
		return 0.2126 * r + 0.7152 * g + 0.0722 * bl;
	};
	const [x, y] = [lum(a), lum(b)].sort((m, n) => n - m);
	return (x + 0.05) / (y + 0.05);
}

function showWarnings() {
	const colors = themes[current].colors;
	$("te-warnings").replaceChildren(...PAIRS.filter(([a, b]) => contrast(colors[a], colors[b]) < 3).map(([a, b]) =>
		Object.assign(document.createElement("li"), {
			textContent: t("tools.theme.low_contrast", { a: t(`tools.theme.color.${a}`), b: t(`tools.theme.color.${b}`) }),
		})));
}

let drawing = 0;
async function drawPreview() {
	showWarnings();
	const mine = ++drawing;
	const screen = $("te-screen").value;
	const key = `${gallery}/${screen}`;
	const note = $("te-preview-note");
	if (!masks.has(key)) note.textContent = t("tools.theme.preview_loading");
	let m;
	try {
		m = await mask(screen);
	} catch (e) {
		if (mine !== drawing) return;
		$("te-preview-note").textContent = t("tools.theme.no_preview", { error: errorText(e) });
		return;
	}
	if (mine !== drawing) return;	// a later change draws
	const canvas = $("te-canvas");
	if (canvas.width !== m.width || canvas.height !== m.height) Object.assign(canvas, { width: m.width, height: m.height });
	const ctx = canvas.getContext("2d");
	const out = ctx.createImageData(m.width, m.height);
	const pal = COLOR_FIELDS.map((f) => rgbOf565(toRgb565(themes[current].colors[f])));
	for (let i = 0; i < out.data.length; i += 4) {
		const a = pal[m.data[i]], b = pal[m.data[i + 1]], k = m.data[i + 2] / 255;
		for (let c = 0; c < 3; c++) out.data[i + c] = a[c] * k + b[c] * (1 - k);
		out.data[i + 3] = 255;
	}
	ctx.putImageData(out, 0, 0);
	const radio = previewRadios.find((x) => x.id === radioId);
	const size = t("tools.theme.preview_size", { w: m.width, h: m.height });
	$("te-preview-note").textContent = radio
		? `${t("tools.theme.preview_note")} ${radio.name} · ${size}`
		: t("tools.theme.preview_note");
}

// Replacing the themes asks first when there are edits that were not saved anywhere
function mayReplace() {
	return !dirty || window.confirm(t("tools.theme.replace_confirm"));
}

function replace(next) {
	themes = next;
	current = 0;
	dirty = false;
	store();
	showDirty();
	renderCurrent();
}

function setRadioEnabled(on) {
	for (const id of ["te-save", "te-load", "te-remove"]) $(id).disabled = !on || busy;
}

function setBusy(on) {
	busy = on;
	for (const id of ["te-file", "te-export-json", "te-export-pack"]) $(id).disabled = on;
	for (const el of $("theme-editor").querySelectorAll("input, select, button")) el.disabled = on;
	setRadioEnabled(canSerial && !on);
	if (!on) renderList();
	$("theme-editor").dataset.busy = on ? "1" : "0";
	$("theme-transfer").dataset.busy = on ? "1" : "0";
}

function idleRadioStatus() {
	if (!canSerial) return t("tools.theme.status.no_serial");
	return t("tools.theme.status.pick");
}

// Open the radio, run work(fast), close it. The port is asked for first, while the click still counts
async function withRadio(work, ask = () => true) {
	const status = $("te-status");
	const say = (key, params) => { status.textContent = t(key, params); };
	let stream;
	setBusy(true);
	try {
		if (!canSerial) throw new Error(t("flash.err.no_serial"));
		say("tools.theme.status.connecting");
		const port = await serialApi().requestPort({ filters: RADIO_PORT_FILTERS });
		if (!ask()) return say("tools.theme.status.pick");
		stream = await SerialStream.open(port);
		const link = new Link(stream);
		say("tools.theme.status.checking");
		const p = await probe(link);
		if (!p) throw new Error(t("tools.theme.err.no_radio"));
		if (!p.features.split(",").includes("THEME_PACK")) throw new Error(t("tools.theme.err.firmware"));
		const fast = new FastLink(link);
		if (!await fast.info()) throw new Error(t("tools.theme.err.firmware"));
		await work(fast, say);
	} catch (e) {
		say("tools.theme.status.failed", { error: errorText(e) });
	} finally {
		if (stream) await stream.close();
		setBusy(false);
	}
}

function leaving(e) {
	// Warn for unsaved edits and while a radio transfer is under way
	if (!dirty && !busy) return;
	e.preventDefault();
	e.returnValue = "";
}

window.addEventListener("beforeunload", leaving);

$("te-save").addEventListener("click", () => {
	const bad = problem();
	if (bad) {
		$("te-status").textContent = t("tools.theme.status.failed", { error: bad });
		return;
	}
	withRadio(async (fast, say) => {
		await saveThemes(fast, themes, (step) => say(`tools.theme.status.${step}`));
		dirty = false;
		store();
		showDirty();
		say("tools.theme.status.saved", { n: themes.length });
	}, () => window.confirm(t("tools.theme.save_confirm", { n: themes.length })));
});

$("te-load").addEventListener("click", () => {
	withRadio(async (fast, say) => {
		say("tools.theme.status.reading");
		const got = await loadThemes(fast);
		if (!got.length) return say("tools.theme.status.none");
		replace(got);
		say("tools.theme.status.loaded", { n: got.length });
	}, mayReplace);
});

$("te-remove").addEventListener("click", () => {
	withRadio(async (fast, say) => {
		await saveThemes(fast, null, (step) => say(`tools.theme.status.${step}`));
		say("tools.theme.status.removed");
	}, () => window.confirm(t("tools.theme.remove_confirm")));
});

$("te-file").addEventListener("change", async () => {
	const f = $("te-file").files?.[0];
	$("te-file").value = "";
	if (!f) return;
	const status = $("te-file-status");
	try {
		if (f.size > 64 * 1024) throw new ThemePackError("tools.theme.err.format");
		const bytes = new Uint8Array(await f.arrayBuffer());
		const got = String.fromCharCode(...bytes.subarray(0, 4)) === "RFTP" ? decodePack(bytes) :
			parseSource(new TextDecoder().decode(bytes));
		if (!mayReplace()) return;
		replace(got);
		status.textContent = t("tools.theme.imported", { n: got.length, file: f.name });
	} catch (e) {
		status.textContent = t("tools.theme.import_failed", { file: f.name, error: errorText(e) });
	}
});

function exportFile(name, make, type) {
	const status = $("te-file-status");
	try {
		const url = URL.createObjectURL(new Blob([make(themes)], { type }));
		const a = Object.assign(document.createElement("a"), { href: url, download: name });
		a.click();
		setTimeout(() => URL.revokeObjectURL(url), 10000);
		dirty = false;
		store();
		showDirty();
		status.textContent = t("tools.theme.exported", { file: name });
	} catch (e) {
		status.textContent = errorText(e);
	}
}

$("te-export-json").addEventListener("click", () => exportFile("themes.json", toSource, "application/json"));
$("te-export-pack").addEventListener("click", () => exportFile("themes.rftheme", encodePack, "application/octet-stream"));

$("te-name").addEventListener("input", () => {
	themes[current].name = $("te-name").value;
	changed();
	updateListRow();
	showNameError();
});

function add(theme, at) {
	if (themes.length >= MAX_THEMES) return;
	themes.splice(at, 0, theme);
	current = at;
	changed();
	renderCurrent();
}

$("te-add").addEventListener("click", () => {
	const preset = PRESETS.find((p) => p.id === $("te-preset").value) || PRESETS[0];
	add(fromPreset(preset, freeName(presetName(preset.id))), themes.length);
});
$("te-duplicate").addEventListener("click", () => {
	const src = themes[current];
	add({ name: freeName(src.name), colors: { ...src.colors } }, current + 1);
});
function move(by) {
	const to = current + by;
	if (to < 0 || to >= themes.length) return;
	[themes[current], themes[to]] = [themes[to], themes[current]];
	current = to;
	changed();
	renderCurrent();
}
$("te-up").addEventListener("click", () => move(-1));
$("te-down").addEventListener("click", () => move(1));
$("te-delete").addEventListener("click", () => {
	if (themes.length === 1 || !window.confirm(t("tools.theme.delete_confirm", { name: themes[current].name }))) return;
	themes.splice(current, 1);
	current = Math.min(current, themes.length - 1);
	changed();
	renderCurrent();
});

$("te-preset").append(...PRESETS.map((p) => new Option(presetName(p.id), p.id)));
$("te-screen").append(...SCREENS.map((s) => new Option(t(`tools.theme.screens.${s}`), s)));
$("te-screen").addEventListener("change", drawPreview);
buildFields();
restore();
$("te-status").textContent = idleRadioStatus();
setRadioEnabled(canSerial);
loadPreviewRadios().then(() => renderCurrent());
