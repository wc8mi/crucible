// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke

import {
	AMSAT_BULLETIN, amsatActivityState, amsatEndpoint, amsatEntryState, amsatStatusEndpoint, buildAmsatActivity,
	buildTleBundle, DEFAULT_SELECTED_IDS, filterFmSatellites, filterSatellitesByActivity, MAX_SELECTED_PROFILES,
	mergeNewest, parseTleCatalog, pe0satEndpoint, SATELLITES, tleEpochMilliseconds,
} from "./satellite-tle.js";
import { pushSatelliteBundle } from "./satellite-radio.js";
import {
	Link, SerialStream, RFOUNDRY_USB, CABLES, browserErrorKey, probe, serialApi, serialSupported,
} from "./flasher/link.js";
import { page } from "./i18n.js";

const { t } = page;
const fileInput = document.getElementById("satellite-tle-file");
const latestButton = document.getElementById("tle-latest");
const options = document.getElementById("satellite-tle-options");
const buildButton = document.getElementById("satellite-tle-build");
const pushButton = document.getElementById("satellite-tle-push");
const status = document.getElementById("satellite-tle-status");
const providerInput = document.getElementById("tle-provider");
const searchInput = document.getElementById("satellite-tle-search");
const fmHeardFilter = document.getElementById("satellite-tle-fm-heard");
const activityStatus = document.getElementById("satellite-tle-activity-status");
const activityRefresh = document.getElementById("satellite-tle-activity-refresh");
const form = document.getElementById("satellite-tle");
// The online catalogs, each read through this site's own proxy. AMSAT comes first: on a tie its lines are kept, and
// its names are the ones shown.
const SOURCES = [
	{ name: "AMSAT", api: amsatEndpoint(form?.dataset.amsatApi), failed: "tools.satellite.status.fetch_failed",
		notFound: "tools.satellite.status.api_not_found" },
	{ name: "PE0SAT", api: pe0satEndpoint(form?.dataset.pe0satApi), failed: "tools.satellite.status.pe0sat_fetch_failed",
		notFound: "tools.satellite.status.pe0sat_api_not_found" },
];
const statusApi = amsatStatusEndpoint(form?.dataset.amsatStatusApi);
const profileById = new Map(SATELLITES.map((satellite) => [satellite.id, satellite]));
const RADIO_PORT_FILTERS = [RFOUNDRY_USB, ...CABLES];
const PICKS_KEY = "satellite-tle-picks";
let catalog = null;
let live = false; // the online lists are loaded, and fetched again before a bundle is made
let sourceNotice = ""; // why only one list is in use
let activity = null; // cached AMSAT status aggregate joined by exact name, NORAD ID, and mode
let activityLoading = false;
let activitySeq = 0; // guards overlapping activity requests
let pageBusy = false; // true while fetching TLEs, building a bundle, or pushing to a radio
let pendingActivityRender = false; // defers activity option re-renders until pageBusy clears
let renderedIds = []; // catalog IDs currently rendered in #satellite-tle-options
const rowRefs = new Map(); // catalog_id -> { row, checkbox, activityBox, badge, other }
const selected = new Set(storedPicks() ?? DEFAULT_SELECTED_IDS);

// The boxes checked on the last visit; none stored (or no storage, as in a private window) gives the defaults
function storedPicks() {
	try {
		const ids = JSON.parse(globalThis.localStorage?.getItem(PICKS_KEY) ?? "null");
		return Array.isArray(ids) ? ids.filter((id) => profileById.has(id)).slice(0, MAX_SELECTED_PROFILES) : null;
	} catch {
		return null;
	}
}

function storePicks() {
	try {
		globalThis.localStorage?.setItem(PICKS_KEY, JSON.stringify(selectedIds()));
	} catch {
		// private window or storage turned off: the picks last for this visit only
	}
}

// A bundle names one HTTPS provider. Merged lists name this page, which put them together; a plain HTTP preview names
// AMSAT so the bundle check still passes there.
function pageProvider() {
	try {
		const url = new URL(globalThis.location.href);
		url.search = "";
		url.hash = "";
		return url.protocol === "https:" ? url.href : AMSAT_BULLETIN;
	} catch {
		return AMSAT_BULLETIN;
	}
}

function selectedIds() {
	return [...selected];
}

function profileValues(selected) {
	return selected.map((id) => {
		const satellite = profileById.get(id);
		if (!satellite) throw new Error(`NORAD ${id}: no FM frequency profile is available`);
		return { catalog_id: id, rx_hz: satellite.rxHz, tx_hz: satellite.txHz, tx_tone_tenths: satellite.toneHz };
	});
}

function makeBundle(source = catalog) {
	const provider = new URL(providerInput.value.trim());
	if (provider.protocol !== "https:" || provider.username || provider.password || provider.hash)
		throw new Error("Catalog URL must use HTTPS and contain no credentials or fragment");
	return buildTleBundle(source, selectedIds(), { provider: provider.href, profiles: profileValues(selectedIds()) });
}

function showReadyState() {
	const selected = selectedIds();
	buildButton.disabled = true;
	pushButton.disabled = true;
	if (!catalog) {
		status.textContent = t("tools.satellite.status.pick");
		return;
	}
	if (!selected.length) {
		status.textContent = t("tools.satellite.status.none");
		return;
	}
	if (selected.length > MAX_SELECTED_PROFILES) {
		status.textContent = t("tools.satellite.status.limit");
		return;
	}
	try {
		makeBundle();
		buildButton.disabled = false;
		pushButton.disabled = false;
		status.textContent = t("tools.satellite.status.ready", { n: selected.length }) +
			(sourceNotice ? ` ${sourceNotice}` : "");
	} catch (error) {
		status.textContent = t("tools.satellite.status.invalid", { error: error.message });
	}
}

function ageDays(record) {
	try {
		return (Date.now() - tleEpochMilliseconds(record.line1, record.catalog_id)) / 86400000;
	} catch {
		return null;
	}
}

// The list's name when it holds the page's own ("ISS (ZARYA)"), else both: PE0SAT, for one, calls IO-86 LAPAN-A2,
// and a box or search under that name alone would hide it
function profileLabel(record) {
	const own = profileById.get(record.catalog_id)?.name || record.name;
	if (!record.name || record.name.toLocaleLowerCase().includes(own.toLocaleLowerCase())) return record.name || own;
	return `${own} (${record.name})`;
}

function formatAge(timestampMs, nowMs) {
	if (!Number.isFinite(timestampMs)) return t("tools.satellite.activity.age_just_now");
	const diffMin = Math.max(0, Math.floor((nowMs - timestampMs) / 60000));
	if (diffMin < 1) return t("tools.satellite.activity.age_just_now");
	if (diffMin < 60) return t("tools.satellite.activity.age_minutes", { n: diffMin });
	if (diffMin < 48 * 60) return t("tools.satellite.activity.age_hours", { n: Math.floor(diffMin / 60) });
	return t("tools.satellite.activity.age_days", { n: Math.floor(diffMin / 1440) });
}

function modeText(kind) {
	switch (kind) {
	case "fm": return t("tools.satellite.activity.mode_fm");
	case "sstv": return t("tools.satellite.activity.mode_sstv");
	case "beacon": return t("tools.satellite.activity.mode_beacon");
	case "digital": return t("tools.satellite.activity.mode_digital");
	default: return t("tools.satellite.activity.mode_other");
	}
}

function formatPrimaryActivity(entry, hours, nowMs, isStale = false) {
	if (!entry || entry.linkState !== "linked") return t("tools.satellite.activity.state_unlinked");
	const mode = modeText(entry.modeKind);
	const age = formatAge(entry.latestObservationMs, nowMs);
	if (isStale || entry.stale) {
		if (entry.baseState === "no_recent") return t("tools.satellite.activity.state_stale_empty", { mode });
		const detail = formatBaseDetail(entry, hours, age);
		return t("tools.satellite.activity.state_stale", { mode, detail });
	}
	if (entry.baseState === "heard") return t("tools.satellite.activity.state_heard", { mode, age });
	if (entry.baseState === "mixed")
		return t("tools.satellite.activity.state_mixed", {
			mode, heard: entry.heardCount, not_heard: entry.notHeardCount, age,
		});
	if (entry.baseState === "telemetry_only") return t("tools.satellite.activity.state_telemetry_only", { mode, age });
	if (entry.baseState === "not_heard")
		return t("tools.satellite.activity.state_not_heard", { mode, not_heard: entry.notHeardCount, age });
	return t("tools.satellite.activity.state_no_recent", { mode, hours });
}

function formatBaseDetail(entry, hours, age) {
	if (entry.baseState === "heard") return t("tools.satellite.activity.detail_heard", { age });
	if (entry.baseState === "mixed")
		return t("tools.satellite.activity.detail_mixed", {
			heard: entry.heardCount, not_heard: entry.notHeardCount, age,
		});
	if (entry.baseState === "telemetry_only") return t("tools.satellite.activity.detail_telemetry_only", { age });
	if (entry.baseState === "not_heard")
		return t("tools.satellite.activity.detail_not_heard", { not_heard: entry.notHeardCount, age });
	return t("tools.satellite.activity.detail_no_recent", { hours });
}

function formatOtherModes(otherModes, nowMs) {
	if (!otherModes?.length) return "";
	const items = otherModes.map((item) => {
		const age = formatAge(item.latestObservationMs, nowMs);
		const label = item.modeLabel || modeText(item.modeKind);
		if (item.state === "mixed")
			return t("tools.satellite.activity.other_item_mixed", {
				label, heard: item.heardCount, not_heard: item.notHeardCount, age,
			});
		if (item.state === "telemetry_only")
			return t("tools.satellite.activity.other_item_telemetry", { label, age });
		if (item.state === "not_heard")
			return t("tools.satellite.activity.other_item_not_heard", { label, age });
		return t("tools.satellite.activity.other_item_heard", { label, age });
	});
	return t("tools.satellite.activity.other_modes", { list: items.join("; ") });
}

function updateActivityUi(nowMs = Date.now()) {
	if (!activityStatus) return;
	if (activityLoading) {
		activityStatus.textContent = t("tools.satellite.activity.loading");
		activityStatus.dataset.state = "loading";
		if (activityRefresh) activityRefresh.disabled = true;
		if (fmHeardFilter) fmHeardFilter.disabled = true;
		return;
	}
	if (activityRefresh) activityRefresh.disabled = pageBusy;
	const state = amsatActivityState(activity, nowMs);
	if (state === "unavailable") {
		activityStatus.textContent = t("tools.satellite.activity.unavailable");
		activityStatus.dataset.state = "unavailable";
		if (fmHeardFilter) fmHeardFilter.disabled = true;
		return;
	}
	if (state === "stale") {
		activityStatus.textContent = Number.isFinite(activity.summaryFetchedAtMs)
			? t("tools.satellite.activity.stale", { age: formatAge(activity.summaryFetchedAtMs, nowMs) })
			: t("tools.satellite.activity.stale_unknown");
		activityStatus.dataset.state = "stale";
		if (fmHeardFilter) fmHeardFilter.disabled = true;
		return;
	}
	activityStatus.textContent = t("tools.satellite.activity.updated", {
		age: formatAge(activity.summaryFetchedAtMs ?? nowMs, nowMs),
		hours: activity.hours,
	});
	activityStatus.dataset.state = "ok";
	if (fmHeardFilter) fmHeardFilter.disabled = pageBusy;
}

function matchingRecords(nowMs = Date.now()) {
	const records = filterFmSatellites(catalog || SATELLITES.map((satellite) => ({
		catalog_id: satellite.id, name: satellite.name,
	})));
	const query = searchInput.value.trim().toLocaleLowerCase();
	const byQuery = records.filter((record) => `${profileLabel(record)} ${record.catalog_id}`.toLocaleLowerCase()
		.includes(query));
	const fmHeardOnly = Boolean(fmHeardFilter?.checked);
	const matching = filterSatellitesByActivity(byQuery, activity, { fmHeardOnly, now: nowMs });
	return { query, fmHeardOnly, matching };
}

function updateRowActivity(ref, catalogId, activityState, nowMs) {
	if (!activity) return;
	if (activityState === "unavailable") {
		ref.row.dataset.activityState = "unavailable";
		if (ref.activityBox) {
			if (typeof ref.activityBox.remove === "function") ref.activityBox.remove();
			else if (Array.isArray(ref.row.children)) {
				const idx = ref.row.children.indexOf(ref.activityBox);
				if (idx >= 0) ref.row.children.splice(idx, 1);
			}
			ref.activityBox = null;
			ref.badge = null;
			ref.other = null;
		}
		return;
	}
	const entry = activity.byId.get(catalogId);
	const entryState = amsatEntryState(entry, activity, nowMs);
	ref.row.dataset.activityState = entryState;
	if (!ref.activityBox) {
		ref.activityBox = document.createElement("div");
		ref.activityBox.className = "tle-profile-activity";
		ref.badge = document.createElement("span");
		ref.activityBox.append(ref.badge);
		ref.row.append(ref.activityBox);
	}
	ref.activityBox.dataset.state = entryState;
	ref.badge.className = `tle-activity-badge tle-activity-${entryState}`;
	ref.badge.textContent = formatPrimaryActivity(entry, activity.hours, nowMs, activityState === "stale");
	const otherText = formatOtherModes(entry?.otherModes, nowMs);
	if (otherText) {
		if (!ref.other) {
			ref.other = document.createElement("small");
			ref.other.className = "tle-activity-other";
			ref.activityBox.append(ref.other);
		}
		ref.other.textContent = otherText;
	} else if (ref.other) {
		ref.activityBox.replaceChildren(ref.badge);
		ref.other = null;
	}
}

function captureOptionFocus() {
	const active = document.activeElement;
	if (!active) return null;
	for (let i = 0; i < renderedIds.length; i++) {
		const id = renderedIds[i];
		if (rowRefs.get(id)?.checkbox === active) return { id, index: i };
	}
	return null;
}

function restoreOptionFocus(saved) {
	if (!saved) return;
	const exact = rowRefs.get(saved.id);
	if (exact) {
		exact.checkbox.focus?.();
		return;
	}
	if (renderedIds.length) {
		const nearest = renderedIds[Math.min(saved.index, renderedIds.length - 1)];
		rowRefs.get(nearest)?.checkbox.focus?.();
	}
}

function sameIdOrder(a, b) {
	if (a.length !== b.length) return false;
	for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
	return true;
}

function renderOptions(nowMs = Date.now()) {
	if (activity) updateActivityUi(nowMs);
	const activityState = amsatActivityState(activity, nowMs);
	const { query, fmHeardOnly, matching } = matchingRecords(nowMs);
	rowRefs.clear();
	renderedIds = [];
	for (const record of matching) {
		const satellite = profileById.get(record.catalog_id);
		const row = document.createElement("div");
		row.className = satellite.txHz ? "tle-profile" : "tle-profile tle-profile-listen";
		row.dataset.id = String(record.catalog_id);
		const checkbox = document.createElement("input");
		checkbox.type = "checkbox";
		checkbox.value = String(record.catalog_id);
		checkbox.id = `tle-satellite-${record.catalog_id}`;
		checkbox.checked = selected.has(record.catalog_id);
		checkbox.disabled = pageBusy;
		checkbox.addEventListener("change", () => {
			if (pageBusy) return;
			if (checkbox.checked && selected.size >= MAX_SELECTED_PROFILES) {
				checkbox.checked = false;
				status.textContent = t("tools.satellite.status.limit");
				return;
			}
			if (checkbox.checked) selected.add(record.catalog_id);
			else selected.delete(record.catalog_id);
			storePicks();
			showReadyState();
		});
		const name = document.createElement("label");
		name.className = "tle-profile-name";
		name.htmlFor = checkbox.id;
		name.textContent = profileLabel(record);
		const detail = document.createElement("small");
		detail.className = "tle-profile-detail";
		const rx = (satellite.rxHz / 1e6).toFixed(3);
		detail.textContent = satellite.txHz ?
			t("tools.satellite.option", { id: record.catalog_id, rx, tx: (satellite.txHz / 1e6).toFixed(3) }) :
			t("tools.satellite.option_listen", { id: record.catalog_id, rx });
		const age = record.line1 ? ageDays(record) : null;
		if (age !== null)
			detail.textContent += ` · ${t("tools.satellite.option_age", { age: age < 1 ? "<1" : Math.round(age),
				source: record.source || t("tools.satellite.file") })}`;
		row.append(checkbox, name, detail);
		const ref = { row, checkbox, activityBox: null, badge: null, other: null };
		rowRefs.set(record.catalog_id, ref);
		renderedIds.push(record.catalog_id);
		updateRowActivity(ref, record.catalog_id, activityState, nowMs);
		options.append(row);
	}
	if (!matching.length) {
		const empty = document.createElement("p");
		empty.className = "small muted";
		empty.textContent = fmHeardOnly && !query && activityState === "ok"
			? t("tools.satellite.activity.no_fm_heard")
			: t("tools.satellite.no_matches");
		options.append(empty);
	}
}

// Update activity banner, row badges, and ages in place when the visible list has not changed so keyboard and
// screen-reader focus inside the picker is never lost; if the visible list changes, rebuild and restore focus.
function refreshActivityInPlace(nowMs = Date.now()) {
	updateActivityUi(nowMs);
	const activityState = amsatActivityState(activity, nowMs);
	const { matching } = matchingRecords(nowMs);
	const nextIds = matching.map((record) => record.catalog_id);
	if (renderedIds.length > 0 && sameIdOrder(renderedIds, nextIds)) {
		for (const id of renderedIds) {
			const ref = rowRefs.get(id);
			if (ref) updateRowActivity(ref, id, activityState, nowMs);
		}
		return;
	}
	const savedFocus = captureOptionFocus();
	options.replaceChildren();
	renderOptions(nowMs);
	restoreOptionFocus(savedFocus);
}

async function loadActivity({ bypassBrowserCache = false } = {}) {
	if (!activityStatus) return;
	const seq = ++activitySeq;
	activityLoading = true;
	updateActivityUi();
	let nextActivity = null;
	try {
		const response = await fetch(statusApi, {
			cache: bypassBrowserCache ? "no-cache" : "default",
			headers: { Accept: "application/json" },
		});
		if (!response.ok) {
			nextActivity = buildAmsatActivity(null);
		} else {
			const payload = await response.json();
			nextActivity = buildAmsatActivity(payload, { now: Date.now() });
		}
	} catch {
		nextActivity = buildAmsatActivity(null);
	} finally {
		if (seq !== activitySeq) return;
		activity = nextActivity;
		activityLoading = false;
		if (pageBusy) {
			pendingActivityRender = true;
			updateActivityUi();
			return;
		}
		refreshActivityInPlace();
	}
}

function loadCatalog(records, provider, online) {
	catalog = records;
	live = online;
	providerInput.value = provider;
	const available = new Set(filterFmSatellites(catalog).map((record) => record.catalog_id));
	for (const id of selected) if (!available.has(id)) selected.delete(id);
	storePicks();
	options.replaceChildren();
	renderOptions();
	showReadyState();
}

async function fetchSourceText(source) {
	let response;
	try {
		response = await fetch(source.api, { cache: "no-store", headers: { Accept: "text/plain" } });
	} catch (error) {
		throw new Error(t(source.failed, { status: error.message }));
	}
	if (!response.ok)
		throw new Error(response.status === 404 ? t(source.notFound) : t(source.failed, { status: response.status }));
	const text = await response.text();
	if (new TextEncoder().encode(text).length > 1000000)
		throw new Error(t("tools.satellite.status.too_large"));
	return text;
}

// Both lists, merged newest-first per satellite. One that fails is left out and named in sourceNotice; both failing
// is an error with both reasons.
async function fetchLatest() {
	const results = await Promise.allSettled(SOURCES.map(async (source) =>
		({ source: source.name, records: parseTleCatalog(await fetchSourceText(source)) })));
	const loaded = results.filter((result) => result.status === "fulfilled").map((result) => result.value);
	const failures = results.map((result, i) => result.status === "rejected" ?
		{ source: SOURCES[i].name, error: result.reason.message } : null).filter(Boolean);
	if (!loaded.length) throw new Error(failures.map((failure) => failure.error).join(" "));
	sourceNotice = failures.length ? t("tools.satellite.status.latest_one",
		{ source: loaded.map((list) => list.source).join(", "), error: failures.map((f) => f.error).join(" ") }) : "";
	return mergeNewest(loaded);
}

async function refreshSource() {
	if (!live) return;
	status.textContent = t("tools.satellite.status.latest_fetching");
	const refreshed = await fetchLatest();
	makeBundle(refreshed);
	catalog = refreshed;
}

function setPushProgress(step) {
	status.textContent = t(`tools.satellite.status.radio_${step}`);
}

function setBusy(busy) {
	pageBusy = busy;
	for (const control of [latestButton, fileInput, providerInput, searchInput, fmHeardFilter, activityRefresh,
		buildButton, pushButton, ...options.querySelectorAll("input")])
		if (control) control.disabled = busy;
	if (!busy) {
		if (pendingActivityRender) {
			pendingActivityRender = false;
			refreshActivityInPlace();
		} else {
			updateActivityUi();
		}
	}
}

latestButton.addEventListener("click", async () => {
	setBusy(true);
	status.textContent = t("tools.satellite.status.latest_fetching");
	try {
		loadCatalog(await fetchLatest(), pageProvider(), true);
	} catch (error) {
		catalog = null;
		buildButton.disabled = true;
		pushButton.disabled = true;
		status.textContent = error.message;
	} finally {
		setBusy(false);
		const result = status.textContent;
		showReadyState();
		status.textContent = result;
	}
});

fileInput.addEventListener("change", async () => {
	const file = fileInput.files?.[0];
	if (!file) return;
	if (file.size > 1000000) {
		catalog = null;
		buildButton.disabled = true;
		pushButton.disabled = true;
		status.textContent = t("tools.satellite.status.too_large");
		return;
	}
	try {
		sourceNotice = "";
		loadCatalog(parseTleCatalog(await file.text()), providerInput.value.trim() || AMSAT_BULLETIN, false);
	} catch (error) {
		catalog = null;
		buildButton.disabled = true;
		pushButton.disabled = true;
		status.textContent = t("tools.satellite.status.read_failed", { error: error.message });
	}
});

providerInput.addEventListener("input", showReadyState);

buildButton.addEventListener("click", async () => {
	setBusy(true);
	try {
		await refreshSource();
		const bundle = makeBundle();
		const filename = `satellites-${new Date().toISOString().slice(0, 10)}.json`;
		const url = URL.createObjectURL(new Blob([`${JSON.stringify(bundle, null, 2)}\n`], { type: "application/json" }));
		const link = Object.assign(document.createElement("a"), { href: url, download: filename });
		link.click();
		setTimeout(() => URL.revokeObjectURL(url), 10000);
		status.textContent = t("tools.satellite.status.done", { name: filename });
	} catch (error) {
		status.textContent = t("tools.satellite.status.invalid", { error: error.message });
	} finally {
		setBusy(false);
		const result = status.textContent;
		showReadyState();
		status.textContent = result;
	}
});

renderOptions();

pushButton.addEventListener("click", async () => {
	let stream;
	let succeeded = false;
	setBusy(true);
	try {
		setPushProgress("connecting");
		if (!serialSupported()) throw new Error(t("flash.err.no_serial"));
		const port = await serialApi().requestPort({ filters: RADIO_PORT_FILTERS });
		await refreshSource();
		const bundle = makeBundle();
		stream = await SerialStream.open(port);
		const link = new Link(stream);
		setPushProgress("checking");
		if (!await probe(link)) throw new Error(t("tools.satellite.status.radio_not_found"));
		await pushSatelliteBundle(link, bundle, setPushProgress);
		succeeded = true;
	} catch (error) {
		const browserError = browserErrorKey(error);
		status.textContent = t("tools.satellite.status.push_failed", {
			error: error.translationKey ? t(error.translationKey, error.translationParams) : browserError ? t(browserError) : error.message,
		});
	} finally {
		if (stream) await stream.close();
		setBusy(false);
		if (succeeded) {
			buildButton.disabled = false;
			pushButton.disabled = false;
		} else {
			const failure = status.textContent;
			showReadyState();
			status.textContent = failure;
		}
	}
});
showReadyState();
searchInput.addEventListener("input", () => {
	if (pageBusy) return;
	options.replaceChildren();
	renderOptions();
	showReadyState();
});
fmHeardFilter?.addEventListener("change", () => {
	if (pageBusy) return;
	options.replaceChildren();
	renderOptions();
});
activityRefresh?.addEventListener("click", () => {
	if (pageBusy || activityLoading) return;
	loadActivity({ bypassBrowserCache: true });
});
if (activityStatus) {
	loadActivity();
	const activityTimer = globalThis.setInterval?.(() => {
		if (pageBusy || activityLoading || !activity) return;
		refreshActivityInPlace();
	}, 60000);
	activityTimer?.unref?.();
	document.addEventListener?.("visibilitychange", () => {
		if (document.visibilityState !== "visible" || pageBusy || activityLoading || !activity) return;
		const nowMs = Date.now();
		if (amsatActivityState(activity, nowMs) === "stale") {
			loadActivity();
		} else {
			refreshActivityInPlace(nowMs);
		}
	});
}
