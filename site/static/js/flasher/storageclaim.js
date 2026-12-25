// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// After an update, a radio whose storage area still holds another firmware's data (docs/spec/settings-store.md 5):
// until that area is claimed the radio keeps no settings and refuses every codeplug write. A plain update never claimed
// it, so a radio could arrive that way and fail every channel and zone edit. The claim erases that data, so this step
// explains, offers a full backup first, and claims only with the user's OK. Going on without a backup is a choice of
// its own (a button that says so), never the default. "Not now" leaves the area as it is.
//
// The caller gives what this step can't own: the serial link, the backup panel (app.js backupNow, which must not claim
// on its own here), the step's button bar (S.forward) and what comes after.

import { h, t, notice, button, spinner } from "./dom.js";
import * as diag from "../diag.js";

// The storage region the radio reports (link.js storageInfo), or null when it didn't answer
export async function storageRegion(link) {
	const st = await link.storageInfo().catch(() => null);
	return st?.region ?? null;
}

// The step, in the done view's status. link: async () => the open Link. backup({ onDone, onFail, actions }): the backup
// panel, the whole memory only. forward(buttons): the step's button bar. next(): what comes after (the claim done,
// refused or put off)
export function storageClaimStep({ link, backup, forward, next }) {
	// the explanation (plain: the step card is its box), then the backup panel when asked for, then what happened
	const box = h("div", { class: "storage-claim" });
	const slot = h("div");
	const status = h("div", { "aria-live": "polite" });
	// what changed sits under the panels: bring it into view, or a phone shows only the button bar's next action
	const show = () => status.scrollIntoView?.({ block: "nearest" });
	let claiming = false;
	const notNow = () => button(t("flash.storage.claim.not_now"), () => {
		diag.note("storage claim: not now");
		status.replaceChildren(notice(t("flash.storage.claim.later"), "info"));
		next();
	}, { quiet: true });
	const claim = async () => {
		if (claiming) return;
		claiming = true;
		forward(button([spinner(), t("flash.storage.claim.working")], null, { primary: true, disabled: true }));
		status.replaceChildren(notice(t("flash.storage.claim.working_text"), "info"));
		show();
		let ok = false;
		try {
			ok = await (await link()).storageClaim();
		} catch (e) {
			diag.error("flash/storage claim", e);
		}
		claiming = false;
		diag.note("storage claim", { ok });
		if (ok) {
			// done: the explanation and the backup panel have said their part
			box.replaceChildren(status);
			status.replaceChildren(notice(t("flash.storage.done"), "ok"));
			show();
			next();
			return;
		}
		// the radio could not read the area again before the erase: no claim until its next start, so no second try here
		if (await link().then(storageRegion).catch(() => null) === "unreadable") {
			box.replaceChildren(status);
			status.replaceChildren(notice(t("flash.storage.unread"), "bad"));
			show();
			next();
			return;
		}
		status.replaceChildren(notice(t("flash.storage.failed"), "bad"));
		show();
		forward([notNow(), button(t("flash.storage.claim.retry"), claim, { primary: true })]);
	};
	// the claim erases: the button says so, in the danger style, apart from the quiet "Not now"
	const skip = () => button(t("flash.storage.claim.skip_backup"), () => {
		diag.note("storage claim: without a backup");
		claim();
	}, { danger: true });
	// After the backup: the claim still waits for the OK, and the warning comes again where the button is
	const backedUp = () => {
		status.replaceChildren(notice(t("flash.storage.claim.backed_up")));
		show();
		forward([notNow(), button(t("flash.storage.claim.run"), claim, { primary: true })]);
	};
	const backupFirst = () => {
		diag.note("storage claim: backup first");
		status.replaceChildren();
		let run = null, saved = false;
		const choices = () => forward([notNow(), skip(), run]);
		slot.replaceChildren(backup({
			onDone: () => { saved = true; backedUp(); },
			onFail: choices,
			// while the backup reads, nothing else may talk to the radio: the bar holds only the running backup
			actions: (b) => { run = b; b.addEventListener("click", () => { if (!saved) forward(b); }); choices(); },
		}));
	};
	box.append(h("div", { class: "storage-claim-why" }, h("h3", {}, t("flash.storage.claim.title")),
		h("p", {}, t("flash.storage.claim.lead")),
		notice(t("flash.storage.claim.erases"))),
		slot, status);
	forward([notNow(), skip(), button(t("flash.storage.claim.backup_first"), backupFirst, { primary: true })]);
	return box;
}
