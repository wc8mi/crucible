// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Opens an editor dialog the same way for every form: its heading names it (aria-labelledby), focus goes to its first
// field, and on close focus goes back to what opened it. A Save redraws the table, so the button that opened the
// dialog is often gone by then: focus then goes to the same row's Edit button in the new table.

let next = 0;

// dlg: the <dialog>, already holding heading. first: the control to focus, else the browser's own pick
export function openModal(dlg, heading, first = null) {
	heading.id ||= `ed-dlg-${++next}`;
	dlg.setAttribute("aria-labelledby", heading.id);
	const opener = document.activeElement;
	const row = opener?.closest?.("tr[data-i]");
	const i = row?.getAttribute("data-i");
	// the row's ancestors as they are now: the nearest one still in the page after a redraw holds the new row
	const scopes = [];
	for (let n = row?.parentElement; n; n = n.parentElement) scopes.push(n);
	dlg.addEventListener("close", () => {
		if (opener?.isConnected) return opener.focus?.();
		if (i == null) return;
		const scope = scopes.find((n) => n.isConnected);
		scope?.querySelector?.(`tr[data-i="${i}"] .grid-open button`)?.focus?.();
	});
	document.body.append(dlg);
	dlg.showModal();
	first?.focus?.();
	return dlg;
}

// The first control a user can type in: visible and not disabled
export function firstControl(els) {
	return els.find((e) => e && !e.disabled && !e.hidden && !e.closest?.("[hidden]")) ?? null;
}
