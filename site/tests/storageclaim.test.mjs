// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The update's storage step (storageclaim.js) against a fake radio whose settings area still holds another firmware's
// data, and a small stand-in for the DOM: the backup is offered first, the claim waits for the user's OK, going on
// without a backup is a button of its own, and "Not now" leaves the area alone. Run with site/tests/run.sh.

import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { fileURLToPath } from "node:url";

// ---- just enough DOM for dom.js h()
class El {
	constructor(tag) {
		this.tagName = tag.toUpperCase();
		this.children = [];
		this.attrs = {};
		this.listeners = {};
		this.className = "";
		this.style = {};
		this.dataset = {};
	}
	append(...cs) { for (const c of cs) this.children.push(c instanceof El ? c : { text: String(c) }); }
	replaceChildren(...cs) { this.children = []; this.append(...cs); }
	replaceWith() {}
	setAttribute(k, v) { this.attrs[k] = v; if (k === "disabled") this.disabled = true; }
	addEventListener(ev, f) { (this.listeners[ev] ||= []).push(f); }
	click() { if (!this.disabled) for (const f of this.listeners.click || []) f({ preventDefault() {} }); }
	get textContent() { return this.children.map((c) => (c instanceof El ? c.textContent : c.text)).join(""); }
}
const strings = readFileSync(fileURLToPath(new URL("../i18n/en.json", import.meta.url)), "utf8");
const en = JSON.parse(strings);
globalThis.Node = El;
globalThis.document = { createElement: (t) => new El(t), createElementNS: (_ns, t) => new El(t), body: new El("body"),
	getElementById: (id) => (id === "i18n" ? { textContent: strings } : null) };

const { storageClaimStep, storageRegion } = await import("../static/js/flasher/storageclaim.js");
const { Link } = await import("../static/js/flasher/link.js");
const { FakeRadio, simulation } = await import("../static/js/flasher/fake.js");

const DIR = process.env.RFOUNDRY_SITE_FIXTURES || "build/site-tests";
const fb = JSON.parse(readFileSync(join(DIR, "flash-boards.json"), "utf8"));
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
// a radio on the family the fake radio models, whichever it is (the step only talks the debug link)
const board0 = Object.values(fb.boards).filter((b) => b.family === "usb-dfu" && b.releasable).sort((a, b) => a.id.localeCompare(b.id))[0];

// A radio fresh from an update, its settings area still foreign, and the step on it. bar: the buttons the step put in
// the button bar last; backups: what the backup panel was asked for
// backupResult: what the stub backup does when pressed, after a short read: "ok" or "fail"
async function setup({ backupResult = "ok" } = {}) {
	const sim = await simulation(fb, board0.id, 7);
	const radio = new FakeRadio(sim, { state: "rfoundry", spiSize: 0x200000 });
	const link = new Link(radio.serialStream());
	const s = { radio, link, bar: [], backups: [], nexts: 0 };
	s.box = storageClaimStep({
		link: async () => link,
		forward: (b) => { s.bar = [b].flat(); },
		next: () => { s.nexts++; },
		backup: ({ onDone, onFail, actions }) => {
			const run = new El("button");
			run.append("Back Up Now");
			run.addEventListener("click", () => {
				s.backups.push("all");
				s.reading = true;
				setTimeout(() => { s.reading = false; (backupResult === "ok" ? onDone : onFail)("all"); }, 100);
			});
			actions(run);
			return new El("div");
		},
	});
	return s;
}
const press = (s, key) => {
	const b = s.bar.find((x) => x.textContent === (key ? en[key] : "Back Up Now"));
	assert.ok(b, `no button ${key} in ${s.bar.map((x) => x.textContent).join(" | ")}`);
	b.click();
};
const until = async (f, ms = 25000) => {
	for (const end = Date.now() + ms; Date.now() < end; await sleep(50)) if (f()) return;
	throw new Error("timed out");
};

test("update on a foreign area: explained, backup offered first, claimed only after the OK", async () => {
	const s = await setup();
	assert.equal(await storageRegion(s.link), "foreign");
	assert.match(s.box.textContent, /Storage not set up/);
	// the backup is the main action; going on without one is a button of its own
	assert.deepEqual(s.bar.map((b) => b.textContent),
		[en["flash.storage.claim.not_now"], en["flash.storage.claim.skip_backup"], en["flash.storage.claim.backup_first"]]);
	assert.ok(s.bar.at(-1).className.includes("btn-primary"));
	press(s, "flash.storage.claim.backup_first");
	press(s, null);
	assert.deepEqual(s.backups, ["all"]);
	// while it reads, the bar holds only the running backup: no claim can start beside it
	assert.ok(s.reading);
	assert.deepEqual(s.bar.map((b) => b.textContent), ["Back Up Now"]);
	await until(() => !s.reading);
	// the backup alone claims nothing: the step waits for the OK
	assert.equal(await storageRegion(s.link), "foreign");
	assert.ok(!s.radio.events.includes("storage claimed"));
	assert.match(s.box.textContent, /Backup saved/);
	press(s, "flash.storage.claim.run");
	await until(() => s.nexts === 1);
	assert.equal(await storageRegion(s.link), "ours");
	assert.ok(s.radio.events.includes("storage claimed"));
	assert.match(s.box.textContent, /settings area is prepared/);
});

test("without a backup: only by its own button, then claimed", async () => {
	const s = await setup();
	await sleep(200);
	assert.equal(await storageRegion(s.link), "foreign");	// nothing happens on its own
	press(s, "flash.storage.claim.skip_backup");
	await until(() => s.nexts === 1);
	assert.deepEqual(s.backups, []);
	assert.equal(await storageRegion(s.link), "ours");
});

test("the skip is offered beside the backup's own button too", async () => {
	const s = await setup();
	press(s, "flash.storage.claim.backup_first");
	press(s, "flash.storage.claim.skip_backup");
	await until(() => s.nexts === 1);
	assert.deepEqual(s.backups, []);
	assert.equal(await storageRegion(s.link), "ours");
});

test("not now: the area stays as it was and the flow goes on", async () => {
	const s = await setup();
	press(s, "flash.storage.claim.not_now");
	assert.equal(s.nexts, 1);
	assert.equal(await storageRegion(s.link), "foreign");
	assert.ok(!s.radio.events.includes("storage claimed"));
});

test("a refused claim says so and offers it again", async () => {
	const s = await setup();
	s.link.storageClaim = async () => false;
	press(s, "flash.storage.claim.skip_backup");
	await until(() => s.bar.some((b) => b.textContent === en["flash.storage.claim.retry"]));
	assert.equal(s.nexts, 0);
	assert.match(s.box.textContent, /did not prepare/);
	delete s.link.storageClaim;
	press(s, "flash.storage.claim.retry");
	await until(() => s.nexts === 1);
	assert.equal(await storageRegion(s.link), "ours");
});

test("a failed backup gives the choices back, the claim still not made", async () => {
	const s = await setup({ backupResult: "fail" });
	press(s, "flash.storage.claim.backup_first");
	press(s, null);
	await until(() => !s.reading);
	assert.deepEqual(s.bar.map((b) => b.textContent),
		[en["flash.storage.claim.not_now"], en["flash.storage.claim.skip_backup"], "Back Up Now"]);
	assert.equal(await storageRegion(s.link), "foreign");
});

test("a claim that finds the area unreadable says restart, offers no second try and goes on", async () => {
	const s = await setup();
	s.radio.storageUnread = "claim";
	press(s, "flash.storage.claim.skip_backup");
	await until(() => s.nexts === 1);
	assert.equal(await storageRegion(s.link), "unreadable");
	assert.ok(!s.radio.events.includes("storage claimed"));
	assert.equal(s.box.textContent, en["flash.storage.unread"]);
	assert.ok(!s.bar.some((b) => b.textContent === en["flash.storage.claim.retry"]));
});
