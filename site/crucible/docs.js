// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The documentation's theme switch and search (tools/crucible_docs.py). The pages read without this file; search
// loads its index (search.json, beside the pages) the first time the field is used, and asks no server but this site.

const root = document.documentElement;
const THEME = "rfoundry-theme";
document.querySelector(".theme-toggle")?.addEventListener("click", () => {
	const dark = root.dataset.theme ? root.dataset.theme === "dark" : !matchMedia("(prefers-color-scheme: light)").matches;
	root.dataset.theme = dark ? "light" : "dark";
	try { localStorage.setItem(THEME, root.dataset.theme); } catch (e) { /* private mode: not remembered */ }
});

const box = document.querySelector(".dx-search");
const input = document.getElementById("dx-q");
const list = document.getElementById("dx-results");
const count = document.getElementById("dx-count");
const MAX = 12;
let entries = null;
let loading = null;

function load() {
	loading ??= fetch(document.body.dataset.search || "search.json")
		.then((r) => (r.ok ? r.json() : Promise.reject(new Error(`HTTP ${r.status}`))))
		.then((data) => {
			entries = data.entries.map((e) => ({ ...e, lp: e.p.toLowerCase(), lh: e.h.toLowerCase(), lt: e.t.toLowerCase() }));
		})
		.catch(() => { count.textContent = "Search is not available. Use the list of pages."; });
	return loading;
}

function terms(q) {
	return [...new Set(q.toLowerCase().split(/\s+/).filter((t) => t.length > 0))];
}

// Every term must be in the page title, the heading or the text; a title or heading hit, and a hit at the start of a
// word, weigh more
function score(e, ts) {
	let s = 0;
	for (const t of ts) {
		const inP = e.lp.includes(t), inH = e.lh.includes(t), inT = e.lt.includes(t);
		if (!inP && !inH && !inT) return 0;
		s += (inH ? 6 : 0) + (inP ? 4 : 0) + (inT ? 1 : 0);
		if (new RegExp(`(^|\\W)${t.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")}`).test(`${e.lh} ${e.lt}`)) s += 2;
	}
	return s + (e.h ? 0 : 1);
}

// The text around the first term, with every term marked, built as nodes (the index is text, never HTML)
function snippet(text, ts) {
	const low = text.toLowerCase();
	const first = Math.min(...ts.map((t) => low.indexOf(t)).filter((i) => i >= 0));
	const start = Number.isFinite(first) ? Math.max(0, first - 60) : 0;
	const part = (start ? "…" : "") + text.slice(start, start + 180) + (text.length > start + 180 ? "…" : "");
	const out = document.createElement("small");
	const re = new RegExp(`(${ts.map((t) => t.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")).join("|")})`, "gi");
	let last = 0;
	for (const m of part.matchAll(re)) {
		out.append(part.slice(last, m.index));
		const mark = document.createElement("mark");
		mark.textContent = m[0];
		out.append(mark);
		last = m.index + m[0].length;
	}
	out.append(part.slice(last));
	return out;
}

function show(q) {
	const ts = terms(q);
	list.replaceChildren();
	if (!ts.length || !entries) {
		list.hidden = true;
		count.textContent = "";
		return;
	}
	const hits = entries.map((e) => [score(e, ts), e]).filter(([s]) => s > 0).sort((a, b) => b[0] - a[0]);
	count.textContent = hits.length ? `${hits.length} ${hits.length === 1 ? "result" : "results"}` : "No result. Try other words.";
	for (const [, e] of hits.slice(0, MAX)) {
		const a = document.createElement("a");
		a.href = e.u;
		const title = document.createElement("b");
		title.textContent = e.h ? `${e.p}: ${e.h}` : e.p;
		a.append(title, snippet(e.t, ts));
		const li = document.createElement("li");
		li.append(a);
		list.append(li);
	}
	list.hidden = !hits.length;
}

if (box && input) {
	box.hidden = false;
	input.addEventListener("focus", load, { once: true });
	input.addEventListener("input", () => load().then(() => show(input.value)));
	input.addEventListener("keydown", (ev) => {
		if (ev.key === "Escape") { input.value = ""; show(""); input.blur(); }
		if (ev.key === "ArrowDown" && !list.hidden) { ev.preventDefault(); list.querySelector("a")?.focus(); }
	});
	list.addEventListener("keydown", (ev) => {
		const links = [...list.querySelectorAll("a")];
		const i = links.indexOf(document.activeElement);
		if (ev.key === "ArrowDown") { ev.preventDefault(); links[Math.min(i + 1, links.length - 1)]?.focus(); }
		if (ev.key === "ArrowUp") { ev.preventDefault(); (i > 0 ? links[i - 1] : input).focus(); }
		if (ev.key === "Escape") { input.focus(); input.value = ""; show(""); }
	});
	document.addEventListener("keydown", (ev) => {
		const typing = /^(input|textarea|select)$/i.test(document.activeElement?.tagName || "");
		if (ev.key === "/" && !typing && !ev.metaKey && !ev.ctrlKey) { ev.preventDefault(); input.focus(); }
	});
	document.addEventListener("click", (ev) => { if (!box.contains(ev.target)) list.hidden = true; });
	input.addEventListener("focus", () => { if (list.children.length) list.hidden = false; });
	const q = new URLSearchParams(location.search).get("q");
	if (q) { input.value = q; load().then(() => show(q)); }
}
