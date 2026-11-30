// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// An ordered list of members (a zone's channels, an RX list's contacts) that the user puts in order: rows picked with
// a click (Ctrl or Cmd adds one, Shift picks a range) or the keyboard (arrows, Space, Shift+arrows), moved by dragging
// a row's handle or with Alt+Up and Alt+Down. The picked rows move as one block, in their order. A listbox for
// assistive technology; pointer events, so a mouse, a pen and a finger on the handle all drag.

import { h } from "../flasher/dom.js";
import { moveRecords, dropIndex, stepIndex } from "../codeplug/order.js";

const SVG = "http://www.w3.org/2000/svg";
const DRAG_START_PX = 4;

function grip() {
	const svg = document.createElementNS(SVG, "svg");
	svg.setAttribute("viewBox", "0 0 10 16");
	svg.setAttribute("aria-hidden", "true");
	svg.setAttribute("class", "grip");
	for (const x of [3, 7]) for (const y of [3, 8, 13]) {
		const c = document.createElementNS(SVG, "circle");
		c.setAttribute("cx", x);
		c.setAttribute("cy", y);
		c.setAttribute("r", "1.3");
		c.setAttribute("fill", "currentColor");
		svg.append(c);
	}
	return svg;
}

// list(): the members now, in order. text(x): a row's text. onMove(next): a new order. onOpen(items): a double-click
// (the dialog removes them). t: the page's translation function
export function orderList({ list, text, onMove, onOpen, label, t }) {
	const el = h("ul", { class: "order-list", role: "listbox", "aria-multiselectable": "true", "aria-label": label, tabindex: 0 });
	let picked = new Set();
	let focus = 0;
	let anchor = null;

	const rows = () => [...el.children];
	const render = () => {
		const items = list();
		picked = new Set([...picked].filter((x) => items.includes(x)));
		focus = Math.max(0, Math.min(items.length - 1, focus));
		el.replaceChildren(...items.map((x, i) => {
			const handle = h("span", { class: "order-handle", title: t("editor.drag.handle"), "aria-hidden": "true" }, grip());
			const li = h("li", { role: "option", id: `${el.id || "ol"}-${i}`, "aria-selected": picked.has(x) ? "true" : "false",
				class: [picked.has(x) ? "picked" : "", i === focus ? "focus" : ""].join(" ").trim() }, handle, h("span", { class: "order-text" }, text(x)));
			li._v = x;
			handle.addEventListener("pointerdown", (e) => press(e, x, handle));
			return li;
		}));
		const cur = el.children[focus];
		if (cur) el.setAttribute("aria-activedescendant", cur.id);
		else el.removeAttribute("aria-activedescendant");
	};
	el.id = `order-${Math.random().toString(36).slice(2, 8)}`;

	const selected = () => list().filter((x) => picked.has(x));
	const pick = (x, { add = false, range = false } = {}) => {
		const items = list();
		if (range && anchor != null && items.includes(anchor)) {
			const a = items.indexOf(anchor), b = items.indexOf(x);
			if (!add) picked.clear();
			for (const y of items.slice(Math.min(a, b), Math.max(a, b) + 1)) picked.add(y);
		} else if (add) {
			picked.has(x) ? picked.delete(x) : picked.add(x);
			anchor = x;
		} else {
			picked = new Set([x]);
			anchor = x;
		}
		focus = items.indexOf(x);
		render();
	};

	// The picked rows (or the focused one) move d places, as one block; at an end they stay
	const step = (d) => {
		const items = list();
		const moving = selected().length ? selected() : items[focus] != null ? [items[focus]] : [];
		if (!moving.length) return;
		const next = items.slice();
		const at = stepIndex(next, moving, d, { numbered: false });
		if (at == null || !moveRecords(next, moving, at, { numbered: false })) return;
		focus = next.indexOf(moving[0]);
		if (!picked.size) picked = new Set(moving);
		onMove(next);
		render();
	};

	el.addEventListener("click", (e) => {
		const li = e.target.closest("li");
		if (li && !e.target.closest(".order-handle")) pick(li._v, { add: e.ctrlKey || e.metaKey, range: e.shiftKey });
	});
	el.addEventListener("dblclick", (e) => {
		const li = e.target.closest("li");
		if (li && !e.target.closest(".order-handle")) onOpen?.([li._v]);
	});
	el.addEventListener("keydown", (e) => {
		const items = list();
		if (!items.length) return;
		if (e.altKey && (e.key === "ArrowUp" || e.key === "ArrowDown")) {
			e.preventDefault();
			return step(e.key === "ArrowUp" ? -1 : 1);
		}
		const go = { ArrowUp: -1, ArrowDown: 1, PageUp: -10, PageDown: 10, Home: -items.length, End: items.length }[e.key];
		if (go) {
			e.preventDefault();
			focus = Math.max(0, Math.min(items.length - 1, focus + go));
			if (e.shiftKey) pick(items[focus], { range: true });
			else render();
			el.children[focus]?.scrollIntoView({ block: "nearest" });
		} else if (e.key === " ") {
			e.preventDefault();
			pick(items[focus], { add: true });
		} else if (e.key === "a" && (e.ctrlKey || e.metaKey)) {
			e.preventDefault();
			picked = new Set(items);
			render();
		}
	});

	// Drag: the picked rows if the handle's row is one of them, else that row alone
	function press(e, x, handle) {
		if (e.button !== 0) return;
		e.preventDefault();
		const x0 = e.clientX, y0 = e.clientY;
		let d = null;
		handle.setPointerCapture?.(e.pointerId);
		const move = (ev) => {
			if (!d) {
				if (Math.hypot(ev.clientX - x0, ev.clientY - y0) < DRAG_START_PX) return;
				const items = picked.has(x) ? selected() : [x];
				if (!picked.has(x)) {
					picked = new Set([x]);
					render();
				}
				el.classList.add("dragging");
				for (const li of rows()) if (items.includes(li._v)) li.classList.add("drag-src");
				const ghost = h("div", { class: "grid-ghost", role: "status" }, t("editor.drag.moving", { n: items.length }));
				// in the dialog: a modal dialog is drawn above everything in the body
				(el.closest("dialog") ?? document.body).append(ghost);
				d = { items, ghost, target: null, after: false, mark: null };
			}
			d.ghost.style.left = `${ev.clientX + 14}px`;
			d.ghost.style.top = `${ev.clientY + 10}px`;
			const box = el.getBoundingClientRect();
			if (ev.clientY < box.top + 20) el.scrollTop -= 10;
			else if (ev.clientY > box.bottom - 20) el.scrollTop += 10;
			const all = rows();
			const li = all.find((r) => r.getBoundingClientRect().bottom > ev.clientY) ?? all.at(-1);
			if (!li) return;
			const r = li.getBoundingClientRect();
			d.mark?.classList.remove("drop-before", "drop-after");
			d.target = li._v;
			d.after = ev.clientY > r.top + r.height / 2;
			d.mark = li;
			li.classList.add(d.after ? "drop-after" : "drop-before");
		};
		const end = (drop) => {
			handle.removeEventListener("pointermove", move);
			handle.removeEventListener("pointerup", up);
			handle.removeEventListener("pointercancel", cancel);
			document.removeEventListener("keydown", esc, true);
			if (!d) return pick(x, { add: e.ctrlKey || e.metaKey, range: e.shiftKey });
			d.ghost.remove();
			el.classList.remove("dragging");
			if (drop && d.target != null) {
				const next = list().slice();
				const at = dropIndex(next, d.items, d.target, d.after, { numbered: false });
				if (at != null && moveRecords(next, d.items, at, { numbered: false })) {
					focus = next.indexOf(d.items[0]);
					onMove(next);
				}
			}
			render();
			el.focus();
		};
		const up = () => end(true);
		const cancel = () => end(false);
		const esc = (ev) => {
			if (ev.key !== "Escape") return;
			ev.preventDefault();
			ev.stopPropagation();
			end(false);
		};
		handle.addEventListener("pointermove", move);
		handle.addEventListener("pointerup", up);
		handle.addEventListener("pointercancel", cancel);
		document.addEventListener("keydown", esc, true);
	}

	render();
	return {
		el, render, selected, step,
		select(items) {
			picked = new Set(items);
			const first = list().findIndex((x) => picked.has(x));
			if (first >= 0) focus = first;
			render();
		},
	};
}
