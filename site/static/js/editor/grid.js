// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The codeplug editor's table: one row per record, cells shown as text and edited in place (double-click, Enter or
// typing on a focused cell), sorting by a column, filters, row selection for bulk edits, and keyboard movement
// between cells. Only the cell being edited holds an input, so a table of 1024 channels stays light.
//
// Selection works as in a file list: Shift-click selects every shown row from the last row clicked, Ctrl-click (Cmd
// on a Mac) adds or takes away one row, and Shift with Up or Down extends it from the keyboard.
//
// Filters: the text (in every column, or in the one `column` names), and named conditions the page sets
// (setWhere: the channels' Mode and Zone). A row is shown when it passes all of them. The selection never holds a
// row the filters hide (render drops it), so selection(), select-all and every action see the shown rows only.
//
// With onDrop, each row has a handle that drags the row, or the selection it is part of, to a new place (pointer
// events, so a mouse, a pen and a finger on the handle all work); Alt+Up and Alt+Down call onStep. Neither works while
// a sort or the filter shows rows in another order than the table's.

import { h } from "../flasher/dom.js";
import { combo, comboValue } from "./combo.js";

// The row's edit button icon: a pencil drawn in the text color, so it follows the theme.
const SVG = "http://www.w3.org/2000/svg";
function pencil() {
	const svg = document.createElementNS(SVG, "svg");
	svg.setAttribute("viewBox", "0 0 16 16");
	svg.setAttribute("aria-hidden", "true");
	svg.setAttribute("class", "pencil");
	const path = document.createElementNS(SVG, "path");
	path.setAttribute("d", "M11.5 1.5l3 3L5 14H2v-3l9.5-9.5zM10 3l3 3");
	path.setAttribute("fill", "none");
	path.setAttribute("stroke", "currentColor");
	path.setAttribute("stroke-width", "1.4");
	path.setAttribute("stroke-linejoin", "round");
	svg.append(path);
	return svg;
}

// The drag handle's icon: two columns of dots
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

// How far the pointer moves on a handle before a press becomes a drag
const DRAG_START_PX = 4;

// A column: {key, label, type: "text" | "number" | "select" | "bool", get(row), set(row, value) -> error string or
// undefined, format(value), options(row) -> [[value, label]], width, readOnly}
export class Grid {
	// onDrop(items, target, after): move the rows in items next to the row target. onStep(d): move the targets d places
	// onView(): the sort changed (the filter bar refreshes the page itself)
	constructor({ columns, rows, onChange, onSelect, onOpen, onDrop, onStep, onView, t, empty = "" }) {
		Object.assign(this, { columns, rows, onChange, onSelect, onOpen, onDrop, onStep, onView, t, empty });
		this.filter = "";
		this.column = "";	// the key of the one column the text filter looks in; "" every column
		this.where = new Map();	// name -> make(): a row test, made once per pass over the rows
		this.sort = null;	// {key, dir}
		this.selected = new Set();
		this.anchor = null;	// the row a Shift-click's range starts from: the last row clicked or toggled
		this.kb = null;	// a Shift with Up or Down range under way: {from, before: the selection it started on}
		this.focus = { row: 0, col: 0 };
		this.el = h("div", { class: "grid-wrap" });
		this.table = h("table", { class: "grid", role: "grid" });
		this.el.append(this.table);
		this.table.addEventListener("keydown", (e) => this.key(e));
		this.table.addEventListener("dblclick", (e) => {
			const td = e.target.closest("td[data-col]");
			if (td) this.edit(td);
		});
		this.table.addEventListener("click", (e) => {
			const td = e.target.closest("td[data-col]");
			if (!td || td.querySelector("input, select")) return;
			const i = Number(td.parentNode.dataset.i);
			if (e.shiftKey) {
				if (!this.selectRange(i)) this.toggleRow(i, true);
			}
			else if (e.ctrlKey || e.metaKey) this.toggleRow(i);
			else {
				this.anchor = this.view[i] ?? null;
				this.kb = null;
			}
			this.moveTo(i, Number(td.dataset.col));
		});
		// a Shift-click selects rows, not the text between two clicks
		this.table.addEventListener("mousedown", (e) => {
			if (e.shiftKey && e.target.closest("tbody")) e.preventDefault();
		});
		this.render();
	}

	setRows(rows) {
		this.rows = rows;
		for (const r of [...this.selected]) if (!rows.includes(r)) this.selected.delete(r);
		this.render();
	}

	// Whether any filter is on (the page shows the count and the Clear button then)
	filtering() {
		return !!this.filter || !!this.where?.size;
	}

	// The rows the filters let through, in the table's own order
	filtered() {
		let list = this.rows;
		if (this.filter) {
			const f = this.filter.toLowerCase();
			const cols = this.column ? this.columns.filter((c) => c.key === this.column) : this.columns;
			list = list.filter((r) => cols.some((c) => this.text(c, r).toLowerCase().includes(f)));
		}
		for (const make of this.where?.values() ?? []) {
			const test = make();
			list = list.filter(test);
		}
		return list;
	}

	// The rows as shown: filtered, then sorted
	shown() {
		let list = this.filtered();
		if (this.sort) {
			const c = this.columns.find((x) => x.key === this.sort.key);
			const val = (r) => {
				const v = c.sortValue ? c.sortValue(r) : c.get(r);
				return typeof v === "number" ? v : this.text(c, r).toLowerCase();
			};
			list = [...list].sort((a, b) => {
				const x = val(a), y = val(b);
				return (x < y ? -1 : x > y ? 1 : 0) * this.sort.dir;
			});
		}
		return list;
	}

	// always a string: a column's format may hand back the value itself (a record number), and the filter and sort
	// compare text
	text(c, r) {
		const v = c.get(r);
		if (c.format) return String(c.format(v, r) ?? "");
		if (c.type === "bool") return v ? "✓" : "";
		if (c.type === "select") {
			const o = c.options(r).find(([k]) => k === v);
			return o ? o[1] : String(v ?? "");
		}
		return v == null ? "" : String(v);
	}

	render() {
		this.view = this.shown();
		const shown = new Set(this.view);
		// a hidden row leaves the selection, so an action never reaches a row the user can't see; dropped counts them
		// until the filter bar reads it (takeDropped) and tells the user
		for (const r of [...this.selected]) if (!shown.has(r)) { this.selected.delete(r); this.dropped = (this.dropped || 0) + 1; }
		const all = h("input", {
			type: "checkbox", "aria-label": this.t("editor.grid.select_all"),
			onchange: (e) => {
				for (const r of this.view) e.target.checked ? this.selected.add(r) : this.selected.delete(r);
				this.render();
				this.onSelect?.(this.selection());
			},
		});
		all.checked = this.view.length > 0 && this.view.every((r) => this.selected.has(r));
		all.indeterminate = !all.checked && this.view.some((r) => this.selected.has(r));
		const drag = this.onDrop ? h("th", { class: "grid-drag" }, h("span", { class: "sr" }, this.t("editor.drag.column"))) : null;
		const head = h("tr", {}, drag, h("th", { class: "grid-check" }, all), this.onOpen ? h("th", { class: "grid-open" }) : null, ...this.columns.map((c) => {
			const dir = this.sort?.key === c.key ? (this.sort.dir > 0 ? "ascending" : "descending") : "none";
			return h("th", { scope: "col", "aria-sort": dir, style: c.width ? `width:${c.width}` : null },
				h("button", { type: "button", class: "grid-sort", onclick: () => this.sortBy(c.key) }, c.label));
		}));
		const body = h("tbody");
		this.view.forEach((r, i) => {
			const check = h("input", {
				type: "checkbox", "aria-label": this.t("editor.grid.select_row"),
				// click, not change: it carries Shift. The box has already flipped; a range takes the state it flipped to
				onclick: (e) => {
					if (e.shiftKey && this.selectRange(i, e.target.checked)) return;
					e.target.checked ? this.selected.add(r) : this.selected.delete(r);
					this.anchor = r;
					this.kb = null;
					tr.classList.toggle("selected", e.target.checked);
					tr.setAttribute("aria-selected", String(e.target.checked));
					this.onSelect?.(this.selection());
				},
			});
			check.checked = this.selected.has(r);
			const tr = h("tr", { "data-i": i, class: this.selected.has(r) ? "selected" : "", "aria-selected": String(this.selected.has(r)) }, this.onDrop ? h("td", { class: "grid-drag" }, this.handle(r)) : null, h("td", { class: "grid-check" }, check));
			if (this.onOpen) tr.append(h("td", { class: "grid-open" }, h("button", { type: "button", class: "btn-quiet", "aria-label": this.t("editor.grid.open"), title: this.t("editor.grid.open"), onclick: () => this.onOpen(r) }, pencil())));
			this.columns.forEach((c, j) => {
				// locked for this row only (another mode's field, a system's frequencies): grayed as not applying
				const na = typeof c.readOnly === "function" && c.readOnly(r);
				const cls = [c.type === "bool" ? "c-bool" : "", c.type === "number" || c.numeric ? "c-num" : "", this.locked(c, r) ? "c-ro" : "", na ? "c-na" : ""].join(" ");
				tr.append(h("td", { "data-col": j, tabindex: -1, class: cls.trim(), title: c.title ? c.title(r) : null }, this.text(c, r)));
			});
			body.append(tr);
		});
		const cols = this.columns.length + 1 + (this.onOpen ? 1 : 0) + (this.onDrop ? 1 : 0);
		if (!this.view.length) body.append(h("tr", {}, h("td", { colspan: cols, class: "muted grid-empty" }, this.rows.length ? this.t("editor.grid.no_match") : this.empty)));
		this.table.replaceChildren(h("thead", {}, head), body);
		const cell = this.cell(this.focus.row, this.focus.col);
		if (cell) cell.tabIndex = 0;
		else this.cell(0, 0)?.setAttribute("tabindex", "0");
	}

	sortBy(key) {
		this.sort = this.sort?.key === key ? (this.sort.dir > 0 ? { key, dir: -1 } : null) : { key, dir: 1 };
		this.render();
		this.onView?.();
	}

	setFilter(text, column = this.column) {
		this.filter = text;
		this.column = this.columns.some((c) => c.key === column) ? column : "";
		this.render();
	}

	// Select (or, with on false, clear) every shown row from the anchor to row i, and make i the anchor. False, with
	// nothing changed, when there is no anchor among the shown rows (none yet, or the filter hid it)
	selectRange(i, on = true) {
		const a = this.anchor == null ? -1 : this.view.indexOf(this.anchor);
		const r = this.view[i];
		if (a < 0 || !r) return false;
		const [lo, hi] = a < i ? [a, i] : [i, a];
		for (let k = lo; k <= hi; k++) on ? this.selected.add(this.view[k]) : this.selected.delete(this.view[k]);
		this.anchor = r;
		this.kb = null;
		this.reselect();
		return true;
	}

	// Add row i to the selection or take it away (on: force one), and make it the anchor
	toggleRow(i, on = null) {
		const r = this.view[i];
		if (!r) return;
		if (on ?? !this.selected.has(r)) this.selected.add(r);
		else this.selected.delete(r);
		this.anchor = r;
		this.kb = null;
		this.reselect();
	}

	// Show the selection on the rows drawn, without drawing them again (that would take the focus away)
	reselect() {
		for (const tr of this.table.querySelectorAll("tbody tr[data-i]")) {
			const on = this.selected.has(this.view[Number(tr.dataset.i)]);
			tr.classList.toggle("selected", on);
			tr.setAttribute("aria-selected", String(on));
			const box = tr.querySelector(".grid-check input");
			if (box) box.checked = on;
		}
		const all = this.table.querySelector("thead .grid-check input");
		if (all) {
			all.checked = this.view.length > 0 && this.view.every((x) => this.selected.has(x));
			all.indeterminate = !all.checked && this.view.some((x) => this.selected.has(x));
		}
		this.onSelect?.(this.selection());
	}

	// A named condition: make() returns a row test, or null takes the condition away
	setWhere(name, make) {
		if (make) this.where.set(name, make);
		else this.where.delete(name);
		this.render();
	}

	clearFilters() {
		this.filter = "";
		this.column = "";
		this.where.clear();
		this.render();
	}

	// True when the rows shown are not the stored rows in their stored order: a sort or a filter is on, so moving a
	// row next to the one shown beside it would not move it next to that row in the table
	reordered() {
		return !!this.sort || this.filtering();
	}

	// Takes the sort and every filter away. The editor's filter bar holds its own state: from app.js call
	// S.grid.clearView(), which also resets the bar
	clearView() {
		this.sort = null;
		this.clearFilters();
	}

	// The number of selected rows a filter has hidden (and unchecked) since the last call
	takeDropped() {
		const n = this.dropped || 0;
		this.dropped = 0;
		return n;
	}

	selection() {
		return this.rows.filter((r) => this.selected.has(r));
	}

	// The rows an action applies to: the selection, or the focused row
	targets() {
		const s = this.selection();
		if (s.length) return s;
		const r = this.view[this.focus.row];
		return r ? [r] : [];
	}

	// readOnly: a column's, or per row (a function)
	locked(c, r) {
		return typeof c.readOnly === "function" ? c.readOnly(r) : !!c.readOnly;
	}

	cell(i, j) {
		return this.table.querySelector(`tr[data-i="${i}"] td[data-col="${j}"]`);
	}

	moveTo(i, j) {
		i = Math.max(0, Math.min(this.view.length - 1, i));
		j = Math.max(0, Math.min(this.columns.length - 1, j));
		this.cell(this.focus.row, this.focus.col)?.setAttribute("tabindex", "-1");
		this.focus = { row: i, col: j };
		const td = this.cell(i, j);
		if (td) {
			td.tabIndex = 0;
			td.focus();
		}
	}

	focusRow(row) {
		const i = this.view.indexOf(row);
		if (i >= 0) this.moveTo(i, 0);
	}

	key(e) {
		if (e.target.closest("input, select")) return;
		if (e.altKey && (e.key === "ArrowUp" || e.key === "ArrowDown") && this.onStep) {
			e.preventDefault();
			if (!this.reordered()) this.onStep(e.key === "ArrowUp" ? -1 : 1);
			return;
		}
		const td = e.target.closest("td[data-col]");
		if (!td) return;
		const i = Number(td.parentNode.dataset.i), j = Number(td.dataset.col);
		const moves = { ArrowUp: [-1, 0], ArrowDown: [1, 0], ArrowLeft: [0, -1], ArrowRight: [0, 1], PageUp: [-15, 0], PageDown: [15, 0] };
		if (e.shiftKey && (e.key === "ArrowUp" || e.key === "ArrowDown")) {
			// Shift with Up or Down: the rows selected before, plus every row from where it started (the anchor, else
			// this row) to the row moved to. Moving back shrinks the range again
			e.preventDefault();
			if (!this.kb || !this.view.includes(this.kb.from)) {
				const from = this.anchor != null && this.view.includes(this.anchor) ? this.anchor : this.view[i];
				this.kb = { from, before: new Set(this.selected) };
			}
			const to = Math.max(0, Math.min(this.view.length - 1, i + moves[e.key][0]));
			const a = this.view.indexOf(this.kb.from);
			this.selected = new Set(this.kb.before);
			for (let k = Math.min(a, to); k <= Math.max(a, to); k++) this.selected.add(this.view[k]);
			this.reselect();
			this.moveTo(to, j);
		} else if (moves[e.key]) {
			e.preventDefault();
			this.kb = null;
			this.moveTo(i + moves[e.key][0], j + moves[e.key][1]);
		} else if (e.key === "Enter" || e.key === "F2") {
			e.preventDefault();
			this.edit(td);
		} else if (e.key === " " && this.columns[j].type === "bool" && !this.locked(this.columns[j], this.view[i])) {
			e.preventDefault();
			this.commit(this.view[i], this.columns[j], !this.columns[j].get(this.view[i]));
			this.moveTo(i, j);
		} else if (e.key.length === 1 && !e.ctrlKey && !e.metaKey && !e.altKey && this.columns[j].type !== "bool") {
			this.edit(td, e.key);
			e.preventDefault();
		}
	}

	edit(td, typed = null) {
		const j = Number(td.dataset.col), i = Number(td.parentNode.dataset.i);
		const c = this.columns[j], r = this.view[i];
		if (!c || !r || this.locked(c, r)) return;
		if (c.type === "bool") {
			this.commit(r, c, !c.get(r));
			this.moveTo(i, j);
			return;
		}
		let input;
		if (c.type === "select") {
			// options by position: a value can be a record, which has no text form
			const opts = c.options(r);
			input = h("select", {}, ...opts.map(([, label], k) => h("option", { value: String(k) }, label)));
			input.selectedIndex = Math.max(0, opts.findIndex(([v]) => v === c.get(r)));
			input._opts = opts;
		} else {
			input = h("input", { type: "text", value: typed ?? (c.editValue ? c.editValue(c.get(r), r) : this.text(c, r)), spellcheck: "false" });
		}
		td.replaceChildren(input);
		td.classList.add("editing");
		// a long list of usual values (the tones): a searchable list, any other valid value still taken
		const spec = c.combo?.(r);
		if (spec) {
			input.value = c.editValue ? c.editValue(c.get(r), r) : this.text(c, r);
			const { ts } = combo(input, spec, { floating: true, typed });
			if (ts) return this.editCombo(td, i, j, r, c, ts, spec);
			if (typed !== null) input.value = typed;
		}
		input.focus();
		// a value from the attribute leaves the caret at 0 (Chromium), before the key that started the edit: the next
		// key would land ahead of it ("461" became "614")
		// (a select has neither)
		if (typed === null) input.select?.();
		else input.setSelectionRange?.(typed.length, typed.length);
		let done = false;
		const finish = (save, move = null) => {
			if (done) return;
			done = true;
			if (save) {
				let v = input.value;
				if (c.type === "select") v = input._opts[input.selectedIndex]?.[0];
				const err = this.commit(r, c, v);
				if (err) {
					done = false;
					input.setCustomValidity?.(err);
					input.reportValidity?.();
					input.title = err;
					return;
				}
			}
			this.render();
			if (move) this.moveTo(i + move[0], j + move[1]);
			else this.moveTo(i, j);
		};
		input.addEventListener("keydown", (e) => {
			if (e.key === "Enter") {
				e.preventDefault();
				finish(true, [e.shiftKey ? -1 : 1, 0]);
			} else if (e.key === "Escape") {
				e.preventDefault();
				finish(false);
			} else if (e.key === "Tab") {
				e.preventDefault();
				finish(true, [0, e.shiftKey ? -1 : 1]);
			}
		});
		input.addEventListener("input", () => input.setCustomValidity?.(""));
		input.addEventListener("blur", () => finish(true));
		if (c.type === "select") input.addEventListener("change", () => finish(true));
	}

	// A cell edited through a searchable list (combo.js): Enter and Tab take the highlighted row (or the valid text typed)
	// and move on as in a plain cell, Escape leaves the cell as it was, a click on a row takes it, and leaving the cell
	// takes what is typed or selected. The list lives in <body>, so it follows the table when the table scrolls.
	editCombo(td, i, j, r, c, ts, spec) {
		const wrap = td.closest(".grid-wrap");
		const follow = () => ts.positionDropdown();
		wrap?.addEventListener("scroll", follow);
		let done = false;
		const finish = (save, move, v) => {
			if (done) return;
			if (save && v == null) return;	// typed text that isn't a valid value: keep editing (the list says so)
			// done before the commit: it redraws the table, which takes the list's input away, and that blur comes back
			// here at once with the old value
			done = true;
			if (save) {
				const err = this.commit(r, c, v);
				if (err) {
					done = false;
					ts.control_input.title = err;
					return;
				}
			}
			wrap?.removeEventListener("scroll", follow);
			ts.close();
			// destroyed after its own handlers return: they still use it
			setTimeout(() => ts.destroy());
			this.render();
			if (move) this.moveTo(i + move[0], j + move[1]);
			else this.moveTo(i, j);
		};
		ts.wrapper.addEventListener("keydown", (e) => {
			if (e.key === "Escape") {
				e.preventDefault();
				e.stopPropagation();
				finish(false);
			} else if (e.key === "Enter" || e.key === "Tab") {
				e.preventDefault();
				e.stopPropagation();
				const move = e.key === "Enter" ? [e.shiftKey ? -1 : 1, 0] : [0, e.shiftKey ? -1 : 1];
				finish(true, move, comboValue(ts, spec));
			}
		}, true);
		ts.on("item_add", () => finish(true, null, ts.getValue()));
		// leaving the cell: combo() has already taken a valid typed value as the item (that finished the edit). Text
		// that isn't a valid value leaves the cell as it was: an edit started by typing has no item, so getValue()
		// would be the empty value and clear the cell. A valid value not yet taken (the window lost focus) is saved
		ts.on("blur", () => {
			const text = ts.textOnBlur;
			const v = text ? spec.accept(text) : ts.getValue();
			if (v == null) finish(false);
			else finish(true, null, v);
		});
		ts.focus();
		ts.open();
	}

	// The handle of row r. A press that moves becomes a drag; a click alone focuses the row for Alt+arrows
	handle(r) {
		const off = this.reordered();
		const b = h("button", {
			type: "button", class: "grid-handle", "aria-disabled": off ? "true" : null,
			"aria-label": this.t(off ? "editor.drag.off" : "editor.drag.handle"), title: this.t(off ? "editor.drag.off" : "editor.drag.handle"),
		}, grip());
		b.addEventListener("pointerdown", (e) => this.press(e, r, b));
		b.addEventListener("click", () => this.focusRow(r));
		return b;
	}

	// The rows a drag from row r carries: the selection if r is in it, else r alone, in table order
	dragged(r) {
		return this.selected.has(r) ? this.selection() : [r];
	}

	press(e, r, b) {
		if (e.button !== 0 || this.reordered()) return;
		const x0 = e.clientX, y0 = e.clientY;
		let drag = null;
		b.setPointerCapture?.(e.pointerId);
		const move = (ev) => {
			if (!drag) {
				if (Math.hypot(ev.clientX - x0, ev.clientY - y0) < DRAG_START_PX) return;
				drag = this.dragStart(r);
			}
			this.dragOver(drag, ev.clientX, ev.clientY);
		};
		const end = (ev, drop) => {
			b.removeEventListener("pointermove", move);
			b.removeEventListener("pointerup", up);
			b.removeEventListener("pointercancel", cancel);
			document.removeEventListener("keydown", esc, true);
			b.releasePointerCapture?.(ev.pointerId);
			if (drag) this.dragEnd(drag, drop);
		};
		const up = (ev) => end(ev, true);
		const cancel = (ev) => end(ev, false);
		const esc = (ev) => {
			if (ev.key !== "Escape") return;
			ev.preventDefault();
			ev.stopPropagation();
			end(e, false);
		};
		b.addEventListener("pointermove", move);
		b.addEventListener("pointerup", up);
		b.addEventListener("pointercancel", cancel);
		document.addEventListener("keydown", esc, true);
		e.preventDefault();
	}

	dragStart(r) {
		const items = this.dragged(r);
		const set = new Set(items);
		for (const tr of this.table.tBodies[0]?.rows ?? []) if (set.has(this.view[Number(tr.dataset.i)])) tr.classList.add("drag-src");
		this.table.classList.add("dragging");
		const ghost = h("div", { class: "grid-ghost", role: "status" }, this.t("editor.drag.moving", { n: items.length }));
		document.body.append(ghost);
		return { items, set, ghost, target: null, after: false, mark: null, scroll: 0, timer: null, x: 0, y: 0 };
	}

	// The row under the pointer and which half of it: where the block would go. The table scrolls when the pointer
	// is near its top or bottom edge, and keeps scrolling while it stays there
	dragOver(d, x, y) {
		Object.assign(d, { x, y });
		d.ghost.style.left = `${x + 14}px`;
		d.ghost.style.top = `${y + 10}px`;
		const box = this.el.getBoundingClientRect();
		const edge = 28;
		d.scroll = y < box.top + edge ? -1 : y > box.bottom - edge ? 1 : 0;
		if (d.scroll && !d.timer) {
			d.timer = setInterval(() => {
				if (!d.scroll) return;
				this.el.scrollTop += d.scroll * 12;
				this.dragAim(d);
			}, 30);
		}
		this.dragAim(d);
	}

	dragAim(d) {
		const rows = [...(this.table.tBodies[0]?.rows ?? [])].filter((tr) => tr.dataset.i != null);
		const head = this.table.tHead?.getBoundingClientRect().bottom ?? -Infinity;
		const y = Math.max(d.y, head + 1);
		let tr = rows.find((x) => x.getBoundingClientRect().bottom > y) ?? rows.at(-1);
		if (!tr) return;
		const rect = tr.getBoundingClientRect();
		const after = y > rect.top + rect.height / 2;
		d.mark?.classList.remove("drop-before", "drop-after");
		d.target = this.view[Number(tr.dataset.i)];
		d.after = after;
		d.mark = tr;
		tr.classList.add(after ? "drop-after" : "drop-before");
	}

	dragEnd(d, drop) {
		clearInterval(d.timer);
		d.ghost.remove();
		d.mark?.classList.remove("drop-before", "drop-after");
		this.table.classList.remove("dragging");
		for (const tr of this.table.querySelectorAll("tr.drag-src")) tr.classList.remove("drag-src");
		if (drop && d.target) this.onDrop(d.items, d.target, d.after);
	}

	commit(row, c, value) {
		const err = this.onChange(row, c, value);
		return err || null;
	}
}
