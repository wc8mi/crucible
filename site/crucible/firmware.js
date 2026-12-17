// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Firmware releases page (firmware/index.html): the choice of radio, hardware version, option and image, the
// versions for it, a version's notes, a comparison of two versions, the version's link and the way into the
// installer. The state is the address (firmware-model.js), so every view has a link of its own. It reads this site's
// files only (the release index, the radio list, a release's manifests), sends nothing and stores nothing.
// The links into the installer go through the front page's browser gate and terms (as help.js); the installer then
// reads the radio and asks for each confirmation itself.

import { parseIndex, noteBlocks, checkManifest } from "../static/js/flasher/releases.js";
import { before, canInstall } from "./installer/gate.js";
import { boardsOf, byVersion, dayOf, featureChange, installHref, parseState, radioList, resolve, stateQuery, versionProblem, versionsFor } from "./firmware-model.js";

const TERMS = "crucible-terms";		// as installer.js
const NEXT = "crucible-next";

const app = document.getElementById("fw");
const ROOT = app.dataset.root || "../";
const INDEX_URL = new URL(app.dataset.index, location.href);
let RADIOS = [], INDEX = { releases: [] };
const BASE_TITLE = document.title;
const manifests = new Map();		// image manifest path -> Promise of the manifest (or null when it failed)

function h(tag, attrs = {}, ...kids) {
	const el = document.createElement(tag);
	for (const [k, v] of Object.entries(attrs || {})) {
		if (v === null || v === undefined || v === false) continue;
		if (k.startsWith("on")) el.addEventListener(k.slice(2), v);
		else if (k === "class") el.className = v;
		else el.setAttribute(k, v === true ? "" : v);
	}
	for (const kid of kids.flat(Infinity)) if (kid !== null && kid !== undefined && kid !== false) el.append(kid);
	return el;
}

const $ = (id) => document.getElementById(id);
// replaceChildren with the parts left out (null, false) skipped, as h() does
const put = (el, ...kids) => el.replaceChildren(...kids.flat(Infinity).filter((k) => k !== null && k !== undefined && k !== false));
const state = () => parseState(location.search);

// a change of choice: a new address (Back returns to the one before), then the page again. focus: the id of the
// control to keep the keyboard on after the redraw
function go(next, focus, push = true) {
	const url = location.pathname + stateQuery(next);
	history[push ? "pushState" : "replaceState"](null, "", url);
	render(focus);
}

function radioName(radio) {
	return radio.name;
}

function buildName(radio, build) {
	return radio.builds.length > 1 ? `${radio.model} (${build.cpu.replace(/^(GD32|AT32).*$/, "$1") || build.board})` : radio.name;
}

function optionTitle(build, name, value) {
	const o = build.options.find((x) => x.name === name);
	return o?.values.find((x) => x.id === value)?.title || value;
}

function imageTitle(radio, id) {
	return id === "full" ? "Standard" : radio.images[id]?.title || id;
}

// The exact selection in words: the radio, its option and its image ("Maker Model, 10 W, Hotspot image")
function selectionName(r) {
	if (!r.radio || !r.build) return "";
	const parts = [buildName(r.radio, r.build)];
	for (const [k, v] of Object.entries(r.sel?.options || {})) parts.push(optionTitle(r.build, k, v));
	if (r.sel && r.sel.image !== "full") parts.push(`${imageTitle(r.radio, r.sel.image)} image`);
	return parts.join(", ");
}

function radioNamesOf(release) {
	return boardsOf(release).map((b) => {
		for (const radio of RADIOS) {
			const build = radio.builds.find((x) => x.board === b);
			if (build) return buildName(radio, build);
		}
		return b;
	});
}

// A group of native radio buttons: arrow keys move the choice, as everywhere in the installer
function choices(name, legend, items, picked, onPick, help) {
	return h("fieldset", { class: "fw-choices" },
		h("legend", {}, legend),
		help ? h("p", { class: "small muted fw-help" }, help) : null,
		h("div", { class: "fw-grid" }, items.map((it) => h("label", { class: `fw-choice${it.id === picked ? " picked" : ""}${it.off ? " off" : ""}` },
			h("input", { type: "radio", name, value: it.id, id: `${name}-${it.id}`, checked: it.id === picked, onchange: () => onPick(it.id) }),
			h("span", { class: "fw-choice-text" }, h("strong", {}, it.title, it.flag ? h("span", { class: "radio-flag" }, it.flag) : null),
				it.text ? h("span", { class: "small muted" }, it.text) : null)))));
}

function problemText(p, r) {
	const sel = selectionName(r);
	switch (p.kind) {
	case "malformed": return "This link is not correct, so the page cannot use it. Choose your radio below.";
	case "board": return "This link names a radio that this site does not offer. Choose your radio below.";
	case "option": return `This link names a power or band option that the ${r.radio ? radioName(r.radio) : "radio"} does not have. Choose the option below.`;
	case "image-unknown": return `No release has the ${p.image} image for the ${sel || "radio"}. Choose an image below.`;
	case "unknown": return `${p.tag} is not available on this site. It was withdrawn, or the link is not correct. This page does not show a different version in its place.`;
	case "radio": return `${p.tag} has no image for the ${sel}. It has images for the ${radioNamesOf(p.release).join(", ")}.`;
	case "options": return `${p.tag} has no image for the ${sel}. Make sure that the power or band option is correct.`;
	case "image": return `${p.tag} has no ${imageTitle(r.radio, r.sel.image)} image for the ${buildName(r.radio, r.build)}.`;
	case "test": return `${p.tag} is a test release. Test releases have fewer tests. To see it, select Show test releases.`;
	default: return "This link is not correct.";
	}
}

function problems(r, s) {
	const box = $("fw-problems");
	box.replaceChildren(...r.problems.map((p) => h("div", { class: "notice bad fw-problem" },
		h("p", {}, h("b", {}, "STOP: "), problemText(p, r)),
		p.kind === "test" ? h("p", {}, h("button", { class: "btn", type: "button", onclick: () => go({ ...s, tests: true }, "fw-tests") }, "Show test releases")) : null,
		p.part === "v" || p.part === "vs" ? h("p", {}, h("a", { href: stateQuery({ ...s, v: p.part === "v" ? "" : s.v, vs: "" }) || "?",
			onclick: (e) => { e.preventDefault(); go({ ...s, v: p.part === "v" ? "" : s.v, vs: "" }, "fw-list"); } },
			p.part === "v" ? "Show the versions for this radio" : "Close the comparison")) : null)));
}

// A change of radio, hardware version, option or image while versions show: the versions in the address stay only
// when the new choice has them, so browsing never runs into a STOP. A link that names a version before the radio is
// chosen keeps it, and a radio without it says so
function carry(r, next) {
	if (r.step !== "versions") return next;
	const sel = { board: next.board, options: next.options, image: next.image || "full" };
	const keep = (tag) => tag && next.board && !versionProblem(INDEX, sel, tag, next.tests) ? tag : "";
	return { ...next, v: keep(next.v), vs: keep(next.vs) };
}

// The radio, then its hardware version, its option and its image: each a choice, none guessed
function picker(r, s) {
	const only = r.onlyVersion;
	const radioItems = RADIOS.map((radio) => {
		const has = !only || radio.builds.some((b) => boardsOf(only).includes(b.board));
		return { id: radio.id, title: radio.model, flag: radio.experimental ? "Experimental" : "",
			text: [radio.maker, radio.also.length ? `also ${radio.also.join(", ")}` : "", has ? "" : `no ${only.tag} image`].filter(Boolean).join(" · "), off: !has };
	});
	const pickedRadio = r.radio?.id || "";
	const head = only ? h("p", { class: "fw-only" }, `Choose your radio to see `, h("b", { class: "fw-tag" }, only.tag), ` for it.`) : null;
	$("fw-radio").replaceChildren(head || "", choices("fw-radio", "Radio", radioItems, pickedRadio,
		(id) => {
			const radio = RADIOS.find((x) => x.id === id);
			go(carry(r, { radio: id, board: radio.builds.length === 1 ? radio.builds[0].board : "", options: {}, image: "", v: s.v, vs: "", tests: s.tests }), `fw-radio-${id}`);
		}));
	const parts = [];
	if (r.radio) {
		if (r.radio.note) parts.push(h("div", { class: "notice fw-experimental" }, h("p", {}, h("b", {}, "Experimental. "), r.radio.note)));
		if (r.radio.builds.length > 1) {
			parts.push(choices("fw-build", "Hardware version", r.radio.builds.map((b) => ({ id: b.board, title: buildName(r.radio, b), text: b.cpu })),
				r.build?.board || "", (board) => go(carry(r, { ...s, radio: "", board, options: {}, image: "", vs: "" }), `fw-build-${board}`), r.radio.check));
		}
		if (r.build) {
			for (const o of r.build.options) {
				parts.push(choices(`fw-opt-${o.name}`, o.title, o.values.map((v) => ({ id: v.id, title: v.title, text: v.text })),
					r.sel?.options[o.name] || "", (v) => go(carry(r, { ...s, options: { ...s.options, [o.name]: v } }), `fw-opt-${o.name}-${v}`), o.help));
			}
			if (r.step === "versions" && r.images.length > 1) {
				parts.push(choices("fw-image", "Image", r.images.map((id) => ({ id, title: imageTitle(r.radio, id),
					text: id === "full" ? "All the modes and features of the release, for a radio that you use to talk." : r.radio.images[id]?.note || "" })),
					r.sel.image, (id) => go(carry(r, { ...s, image: id === "full" ? "" : id }), `fw-image-${id}`)));
			}
		}
	}
	$("fw-build").replaceChildren(...parts);
}

function versionRow(e, r, s) {
	const tag = e.release.tag;
	const picked = r.pick?.release.tag === tag;
	const day = dayOf(e.release.published);
	return h("label", { class: `fw-row${picked ? " picked" : ""}` },
		h("input", { type: "radio", name: "fw-version", id: `fw-v-${tag}`, value: tag, checked: picked,
			onchange: () => go({ ...s, v: tag, vs: s.vs === tag ? "" : s.vs }, `fw-v-${tag}`) }),
		h("span", { class: "fw-row-name" }, h("b", { class: "fw-tag" }, tag),
			h("span", { class: "small muted" }, day || "No date")),
		h("span", { class: "fw-row-tags" },
			e === r.list.find((x) => !x.release.prerelease) ? h("span", { class: "fw-flag fw-flag-latest" }, "Newest full release") : null,
			e.release.prerelease ? h("span", { class: "fw-flag fw-flag-test" }, "Test release") : null));
}

function versions(r, s) {
	const list = $("fw-list");
	const testsBox = r.autoTests ? h("p", { class: "small muted fw-auto" }, "No full release has this image yet, so the list shows the test releases.")
		: (r.testsHidden || s.tests) ? h("label", { class: "fw-tests" },
			h("input", { type: "checkbox", id: "fw-tests", checked: s.tests, onchange: (ev) => {
				const on = ev.target.checked;
				const keep = (tag) => !tag || on || !INDEX.releases.find((x) => x.tag === tag)?.prerelease;
				go({ ...s, tests: on, v: keep(s.v) ? s.v : "", vs: keep(s.vs) ? s.vs : "" }, "fw-tests");
			} }),
			h("span", {}, h("b", {}, "Show test releases"), h("span", { class: "small muted" }, s.tests ? " Test releases have fewer tests." : ` ${r.testsHidden} hidden. Test releases have fewer tests.`)))
		: null;
	if (!r.list.length) {
		list.replaceChildren(h("p", { class: "notice info" }, `No release has an image for the ${selectionName(r)}.`), testsBox || "");
		return;
	}
	list.replaceChildren(h("div", { class: "fw-rows", role: "radiogroup", "aria-labelledby": "fw-versions-title" }, r.list.map((e) => versionRow(e, r, s))), testsBox || "");
}

function notesOf(release) {
	const out = [];
	for (const b of noteBlocks(release.notes)) {
		if (b.kind === "li") {
			const last = out.at(-1);
			if (last?.tagName === "UL") last.append(h("li", {}, b.text));
			else out.push(h("ul", {}, h("li", {}, b.text)));
		} else out.push(h("p", {}, b.text));
	}
	return out;
}

// The manifest of an image, checked against the index (board, commit, size, image), or null
function manifest(e) {
	const key = e.image.manifest;
	if (!manifests.has(key)) {
		manifests.set(key, fetch(new URL(key, INDEX_URL)).then((x) => (x.ok ? x.json() : null))
			.then((m) => { if (!m) return null; checkManifest(e.image, m); return m; }).catch(() => null));
	}
	return manifests.get(key);
}

// The features one version turned on or off against another, from their manifests
function changeBlock(older, newer, intro) {
	const box = h("div", { class: "fw-change", "aria-live": "polite" }, h("p", { class: "small muted" }, "Reading the feature lists."));
	Promise.all([manifest(older), manifest(newer)]).then(([a, b]) => {
		if (!a || !b || typeof a.features !== "string" || typeof b.features !== "string") {
			box.replaceChildren(h("p", { class: "small muted" }, "The feature lists of these versions are not available on this site."));
			return;
		}
		const { on, off } = featureChange(a.features, b.features);
		put(box, h("h4", {}, intro),
			!on.length && !off.length ? h("p", {}, "No feature was turned on or off.") : h("ul", { class: "fw-switches" },
				on.length ? h("li", {}, h("b", {}, "On: "), on.map((x, i) => [i ? ", " : "", h("code", {}, x)])) : null,
				off.length ? h("li", {}, h("b", {}, "Off: "), off.map((x, i) => [i ? ", " : "", h("code", {}, x)])) : null),
			h("p", { class: "small muted" }, "These are the build switches in the manifests of the two images. The notes tell you what changed for users."));
	});
	return box;
}

function facts(e) {
	const day = dayOf(e.release.published);
	return h("dl", { class: "fw-facts" },
		h("div", {}, h("dt", {}, "Kind"), h("dd", {}, e.release.prerelease ? "Test release" : "Full release")),
		h("div", {}, h("dt", {}, "Date"), h("dd", {}, day || "Not recorded")),
		e.image.git ? h("div", {}, h("dt", {}, "Commit"), h("dd", {}, h("code", {}, e.image.git.slice(0, 8)))) : null,
		e.image.size ? h("div", {}, h("dt", {}, "Image"), h("dd", {}, `${Math.round(e.image.size / 1024)} KB`)) : null);
}

async function copyLink(url, status, button) {
	let ok = false;
	try { await navigator.clipboard.writeText(url); ok = true; } catch (e) { /* no clipboard: the field below */ }
	if (ok) {
		status.textContent = "The link is copied.";
		button.classList.add("done");
		setTimeout(() => { status.textContent = ""; button.classList.remove("done"); }, 4000);
		return;
	}
	const field = h("input", { type: "text", class: "fw-link-field", readonly: true, value: url, "aria-label": "Link to this version" });
	status.replaceChildren("Copy the link from this field: ", field);
	field.focus();
	field.select();
}

function detail(r, s) {
	const box = $("fw-detail");
	const e = r.pick;
	if (!e) {
		box.replaceChildren(h("h2", { id: "fw-detail-title", class: "visually-hidden" }, "Version"),
			h("p", { class: "muted fw-empty" }, r.list.length ? "Select a version to see its notes." : ""));
		return;
	}
	const tag = e.release.tag;
	const link = new URL(location.pathname + stateQuery({ ...s, radio: "", board: r.sel.board, options: r.sel.options, image: r.sel.image,
		v: tag, vs: r.compare ? r.compare.release.tag : "", tests: s.tests || e.release.prerelease || !!r.compare?.release.prerelease }), location.href).href;
	const status = h("span", { class: "small fw-copied", role: "status" });
	const copy = h("button", { class: "btn", type: "button", onclick: () => copyLink(link, status, copy) }, "Copy link");
	const computer = canInstall();
	const notes = notesOf(e.release);
	const older = r.list[r.list.indexOf(e) + 1] || null;
	const others = r.list.filter((x) => x !== e);
	const compareSel = others.length ? h("label", { class: "fw-compare-pick" }, h("span", {}, "Compare with"),
		h("select", { id: "fw-vs", onchange: (ev) => go({ ...s, v: tag, vs: ev.target.value }, ev.target.value ? "fw-compare-title" : "fw-vs") },
			h("option", { value: "" }, "Choose a version"),
			others.map((x) => h("option", { value: x.release.tag, selected: r.compare === x }, x.release.tag + (x.release.prerelease ? " (test)" : ""))))) : null;
	put(box,
		h("div", { class: "fw-detail-head" },
			h("h2", { id: "fw-detail-title" }, h("span", { class: "fw-tag" }, tag)),
			e.release.prerelease ? h("span", { class: "fw-flag fw-flag-test" }, "Test release") : null),
		h("p", { class: "fw-for" }, `For the ${selectionName(r)}`),
		e.release.prerelease ? h("div", { class: "notice fw-test" }, h("p", {}, h("b", {}, "CAUTION: "),
			"This is a test release. It has fewer tests than a full release. Make a backup before you install it.")) : null,
		facts(e),
		h("div", { class: "fw-actions" },
			h("a", { class: "btn btn-primary", href: installHref(ROOT, r.radio, r.sel, tag, "install"), "data-flow": true }, "Install this version"),
			h("a", { class: "btn", href: installHref(ROOT, r.radio, r.sel, tag, "update"), "data-flow": true }, `Update to ${tag}`),
			copy, status),
		h("p", { class: "small muted fw-how" }, "Install is for a radio with the manufacturer's firmware. Update is for a radio with ",
			"Crucible or RadioFoundry. The installer reads the radio first. It stops if this version is not correct for the radio.",
			computer ? "" : " To install, use Chrome or Edge on a computer. Copy the link and open it on the computer."),
		h("section", { class: "fw-notes", "aria-labelledby": "fw-notes-title" },
			h("h3", { id: "fw-notes-title" }, `Notes for ${tag}`),
			notes.length ? notes : h("p", { class: "muted" }, "This version has no release notes on this site."),
			e.release.url ? h("p", { class: "small" }, h("a", { href: e.release.url, rel: "noopener" }, "View on GitHub")) : null),
		older ? changeBlock(older, e, `Features changed since ${older.release.tag}`) : null,
		compareSel,
		r.compare ? comparison(e, r.compare, r) : null);
}

// Two versions side by side: kind, date, commit, the feature switches between them and each one's notes
function comparison(a, b, r) {
	const [newer, older] = byVersion([a.release, b.release])[0] === a.release ? [a, b] : [b, a];
	const col = (e) => h("div", { class: "fw-col" },
		h("h4", {}, h("span", { class: "fw-tag" }, e.release.tag), e.release.prerelease ? h("span", { class: "fw-flag fw-flag-test" }, "Test release") : null),
		facts(e),
		notesOf(e.release).length ? h("details", { class: "fw-col-notes" }, h("summary", {}, `Notes for ${e.release.tag}`), notesOf(e.release))
			: h("p", { class: "muted fw-col-notes" }, "No release notes on this site."),
		e.release.url ? h("p", { class: "small" }, h("a", { href: e.release.url, rel: "noopener" }, `View ${e.release.tag} on GitHub`)) : null);
	return h("section", { class: "fw-compare", "aria-labelledby": "fw-compare-title" },
		h("h3", { id: "fw-compare-title", tabindex: "-1" }, `${older.release.tag} and ${newer.release.tag}`),
		h("p", { class: "small muted" }, `Both for the ${selectionName(r)}.`),
		changeBlock(older, newer, `Features changed from ${older.release.tag} to ${newer.release.tag}`),
		h("div", { class: "fw-cols" }, col(newer), col(older)));
}

function render(focus) {
	const s = state();
	const r = resolve(s, RADIOS, INDEX);
	problems(r, s);
	picker(r, s);
	$("fw-body").hidden = r.step !== "versions";
	if (r.step === "versions") {
		versions(r, s);
		detail(r, s);
	}
	document.title = r.pick && r.build ? `${r.pick.release.tag} for the ${buildName(r.radio, r.build)} · ${BASE_TITLE}` : BASE_TITLE;
	if (focus) {
		const el = $(focus) || (focus === "fw-list" ? document.querySelector("#fw-list input") : null);
		el?.focus({ preventScroll: false });
	}
}

// Install and Update: the browser gate or the terms first when this computer needs them, then on to the installer
document.addEventListener("click", (e) => {
	const a = e.target.closest?.("a[data-flow]");
	if (!a || e.defaultPrevented || e.button !== 0 || e.metaKey || e.ctrlKey || e.shiftKey || e.altKey) return;
	let termsOk = false;
	try { termsOk = localStorage.getItem(TERMS) === "1"; } catch (err) { /* asked again */ }
	const first = before({ browserOk: canInstall(), termsOk });
	if (!first) return;
	e.preventDefault();
	try { sessionStorage.setItem(NEXT, a.href); } catch (err) { /* private mode: Continue goes home */ }
	location.assign(new URL(`${ROOT}#${first}`, location.href).href);
});

addEventListener("popstate", () => render());

async function start() {
	try {
		const [ix, radios] = await Promise.all([
			fetch(INDEX_URL).then((x) => { if (!x.ok) throw new Error(`HTTP ${x.status}`); return x.json(); }),
			fetch(new URL(app.dataset.radios, location.href)).then((x) => { if (!x.ok) throw new Error(`HTTP ${x.status}`); return x.json(); })]);
		INDEX = parseIndex(ix);
		RADIOS = radioList(radios).filter((radio) => radio.builds.some((b) => INDEX.releases.some((rel) => rel.images.some((i) => i.board === b.board))));
	} catch (e) {
		$("fw-loading").textContent = "The release list did not load. Reload the page to try again.";
		$("fw-loading").className = "notice bad";
		app.hidden = false;
		return;
	}
	$("fw-loading").remove();
	app.hidden = false;
	render();
}

start();
// the tests read what the page offers for a selection without the DOM
export { versionsFor };
