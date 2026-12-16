// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke

// Shared cached aggregate for AMSAT Satellite Status API v1 (https://status.amsat.org/api/v1/overview.php).
// Polls gently from the server with a descriptive User-Agent, refreshes the 24-hour summary every ~10 minutes,
// refreshes the catalog every 6 hours, backs off exponentially on upstream errors, and serves only aggregate
// catalog + summary fields (no operator callsigns or grid squares).
export const AMSAT_STATUS_CATALOG_URL = "https://status.amsat.org/api/v1/catalog.php";
export const AMSAT_STATUS_SUMMARY_URL = "https://status.amsat.org/api/v1/summary.php?hours=24";
export const AMSAT_STATUS_USER_AGENT = "Crucible-Site/0.16 (+https://github.com/wc8mi/crucible; https://tinker.wc8mi.net/crucible/)";
export const SUMMARY_HOURS = 24;
export const SUMMARY_TTL_MS = 10 * 60 * 1000;
export const CATALOG_TTL_MS = 6 * 60 * 60 * 1000;
export const BACKOFF_BASE_MS = 60 * 1000;
export const BACKOFF_MAX_MS = 30 * 60 * 1000;
const MAX_BYTES = 1000000;

function isoUtc(ms) {
	return new Date(ms).toISOString().replace(/\.\d{3}Z$/, "Z");
}

function parseRetryAfterMs(headerValue, maxMs) {
	if (!headerValue) return 0;
	const text = String(headerValue).trim();
	if (/^\d+$/.test(text)) return Math.min(maxMs, Number(text) * 1000);
	const when = Date.parse(text);
	return Number.isFinite(when) ? Math.min(maxMs, Math.max(0, when)) : 0;
}

function sanitizeCatalog(data) {
	const out = [];
	for (const row of data) {
		if (!row || typeof row.name !== "string" || !row.name) continue;
		out.push({
			name: row.name,
			display_name: typeof row.display_name === "string" && row.display_name ? row.display_name : row.name,
			norad_cat_id: Number.isInteger(row.norad_cat_id) && row.norad_cat_id > 0 ? row.norad_cat_id : null,
		});
	}
	return out;
}

function sanitizeSummary(data) {
	const out = [];
	for (const row of data) {
		if (!row || typeof row.name !== "string" || !row.name || typeof row.report !== "string" || !row.report) continue;
		if (!Number.isInteger(row.report_count) || row.report_count <= 0) continue;
		const latest = typeof row.latest_observation_time === "string" && row.latest_observation_time
			? row.latest_observation_time
			: (typeof row.latest_reported_time === "string" && row.latest_reported_time ? row.latest_reported_time : null);
		out.push({
			name: row.name,
			report: row.report,
			report_count: row.report_count,
			latest_observation_time: latest,
		});
	}
	return out;
}

export function createAmsatStatusHandler({
	fetchImpl = (...args) => fetch(...args),
	now = () => Date.now(),
	summaryTtlMs = SUMMARY_TTL_MS,
	catalogTtlMs = CATALOG_TTL_MS,
	backoffBaseMs = BACKOFF_BASE_MS,
	backoffMaxMs = BACKOFF_MAX_MS,
	userAgent = AMSAT_STATUS_USER_AGENT,
} = {}) {
	let catalog = null;
	let catalogFetchedAt = 0;
	let summary = null;
	let summaryFetchedAt = 0;
	let apiVersion = null;
	let consecutiveErrors = 0;
	let backoffUntil = 0;
	let inflight = null;

	async function fetchUpstreamJson(url) {
		const response = await fetchImpl(url, {
			cache: "no-store",
			headers: {
				Accept: "application/json",
				"User-Agent": userAgent,
			},
		});
		if (!response.ok) {
			const error = new Error(`AMSAT status upstream returned HTTP ${response.status}`);
			error.status = response.status;
			error.retryAfter = response.headers?.get?.("retry-after") || null;
			throw error;
		}
		const buf = await response.arrayBuffer();
		if (buf.byteLength > MAX_BYTES) throw new Error("AMSAT status response exceeds size limit");
		const parsed = JSON.parse(new TextDecoder().decode(buf));
		if (!parsed || typeof parsed !== "object" || !Array.isArray(parsed.data))
			throw new Error("AMSAT status response is malformed");
		const version = typeof parsed.meta?.api_version === "string" ? parsed.meta.api_version : null;
		return { data: parsed.data, apiVersion: version };
	}

	function buildPayload(stale) {
		const fetchedAt = Math.max(summaryFetchedAt, catalogFetchedAt);
		return {
			schema_version: 1,
			source: "AMSAT",
			attribution: "Satellite status data: AMSAT, https://status.amsat.org",
			license: "CC BY 4.0",
			hours: SUMMARY_HOURS,
			fetched_at: isoUtc(fetchedAt),
			summary_fetched_at: isoUtc(summaryFetchedAt),
			catalog_fetched_at: isoUtc(catalogFetchedAt),
			stale,
			api_version: apiVersion,
			catalog,
			summary,
		};
	}

	function jsonResponse(payload, maxAgeSeconds) {
		return new Response(JSON.stringify(payload), {
			status: 200,
			headers: {
				"Content-Type": "application/json; charset=utf-8",
				"Cache-Control": `public, max-age=${Math.max(1, Math.floor(maxAgeSeconds))}`,
				"X-Content-Type-Options": "nosniff",
			},
		});
	}

	function unavailableResponse() {
		return new Response(JSON.stringify({ error: "AMSAT status is temporarily unavailable" }), {
			status: 502,
			headers: {
				"Content-Type": "application/json; charset=utf-8",
				"Cache-Control": "no-store",
				"X-Content-Type-Options": "nosniff",
			},
		});
	}

	async function refresh(currentMs) {
		const needCatalog = !catalog || (currentMs - catalogFetchedAt) >= catalogTtlMs;
		const needSummary = !summary || (currentMs - summaryFetchedAt) >= summaryTtlMs;
		try {
			const tasks = [];
			if (needCatalog) tasks.push(fetchUpstreamJson(AMSAT_STATUS_CATALOG_URL).then((res) => ({ kind: "catalog", res })));
			if (needSummary) tasks.push(fetchUpstreamJson(AMSAT_STATUS_SUMMARY_URL).then((res) => ({ kind: "summary", res })));
			const results = await Promise.all(tasks);
			const doneMs = now();
			for (const item of results) {
				if (item.res.apiVersion) apiVersion = item.res.apiVersion;
				if (item.kind === "catalog") {
					catalog = sanitizeCatalog(item.res.data);
					catalogFetchedAt = doneMs;
				} else {
					summary = sanitizeSummary(item.res.data);
					summaryFetchedAt = doneMs;
				}
			}
			consecutiveErrors = 0;
			backoffUntil = 0;
			return true;
		} catch (error) {
			const failedMs = now();
			consecutiveErrors += 1;
			const expDelay = Math.min(backoffMaxMs, backoffBaseMs * (2 ** (consecutiveErrors - 1)));
			const retryAfterRaw = parseRetryAfterMs(error?.retryAfter, backoffMaxMs);
			const retryAfterDelay = retryAfterRaw > failedMs ? Math.min(backoffMaxMs, retryAfterRaw - failedMs) : retryAfterRaw;
			backoffUntil = failedMs + Math.max(expDelay, retryAfterDelay);
			return false;
		}
	}

	return async function handleGet() {
		const currentMs = now();
		const hasSnapshot = catalog !== null && summary !== null;
		const catalogFresh = catalog !== null && (currentMs - catalogFetchedAt) < catalogTtlMs;
		const summaryFresh = summary !== null && (currentMs - summaryFetchedAt) < summaryTtlMs;

		if (hasSnapshot && catalogFresh && summaryFresh) {
			const remainingSec = Math.max(1, Math.ceil((summaryTtlMs - (currentMs - summaryFetchedAt)) / 1000));
			return jsonResponse(buildPayload(false), remainingSec);
		}

		if (currentMs < backoffUntil) {
			if (hasSnapshot) {
				const retrySec = Math.max(1, Math.min(60, Math.ceil((backoffUntil - currentMs) / 1000)));
				return jsonResponse(buildPayload(true), retrySec);
			}
			return unavailableResponse();
		}

		if (!inflight) {
			inflight = refresh(currentMs).finally(() => {
				inflight = null;
			});
		}
		const ok = await inflight;
		if (ok && catalog !== null && summary !== null) {
			const remainingSec = Math.max(1, Math.ceil((summaryTtlMs - Math.max(0, now() - summaryFetchedAt)) / 1000));
			return jsonResponse(buildPayload(false), remainingSec);
		}
		if (catalog !== null && summary !== null) {
			const retrySec = Math.max(1, Math.min(60, Math.ceil(Math.max(0, backoffUntil - now()) / 1000)));
			return jsonResponse(buildPayload(true), retrySec);
		}
		return unavailableResponse();
	};
}

const defaultHandler = createAmsatStatusHandler();

export async function onRequestGet() {
	return defaultHandler();
}
