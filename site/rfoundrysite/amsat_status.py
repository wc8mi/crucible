# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Shared cached aggregate for the AMSAT Satellite Status API v1 (https://status.amsat.org/api/v1/overview.php).

Used by site/rfoundrysite/devserver.py for local preview (/api/amsat-status), and can also run standalone behind a
reverse proxy such as Caddy on a static host:

    python3 -m rfoundrysite.amsat_status --host 127.0.0.1 --port 8089
"""
import argparse
import datetime
import email.utils
import http.server
import json
import threading
import time
import urllib.error
import urllib.request

AMSAT_STATUS_CATALOG_URL = "https://status.amsat.org/api/v1/catalog.php"
AMSAT_STATUS_SUMMARY_URL = "https://status.amsat.org/api/v1/summary.php?hours=24"
AMSAT_STATUS_USER_AGENT = "Crucible-Site/0.16 (+https://github.com/wc8mi/crucible; https://tinker.wc8mi.net/crucible/)"
SUMMARY_HOURS = 24
SUMMARY_TTL_S = 10 * 60
CATALOG_TTL_S = 6 * 60 * 60
BACKOFF_BASE_S = 60
BACKOFF_MAX_S = 30 * 60
MAX_BYTES = 1000000


def _iso_utc(epoch_s):
	return datetime.datetime.fromtimestamp(epoch_s, tz=datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def _parse_retry_after(value, now_s, max_s):
	if not value:
		return 0.0
	text = str(value).strip()
	if text.isdigit():
		return float(min(max_s, int(text)))
	try:
		dt = email.utils.parsedate_to_datetime(text)
		if dt.tzinfo is None:
			dt = dt.replace(tzinfo=datetime.timezone.utc)
		return float(min(max_s, max(0.0, dt.timestamp() - now_s)))
	except Exception:
		return 0.0


def _sanitize_catalog(data):
	out = []
	for row in data:
		if not isinstance(row, dict) or not isinstance(row.get("name"), str) or not row["name"]:
			continue
		display = row.get("display_name")
		norad = row.get("norad_cat_id")
		out.append({
			"name": row["name"],
			"display_name": display if isinstance(display, str) and display else row["name"],
			"norad_cat_id": norad if isinstance(norad, int) and not isinstance(norad, bool) and norad > 0 else None,
		})
	return out


def _sanitize_summary(data):
	out = []
	for row in data:
		if not isinstance(row, dict):
			continue
		name = row.get("name")
		report = row.get("report")
		count = row.get("report_count")
		if not isinstance(name, str) or not name or not isinstance(report, str) or not report:
			continue
		if not isinstance(count, int) or isinstance(count, bool) or count <= 0:
			continue
		latest = row.get("latest_observation_time")
		if not isinstance(latest, str) or not latest:
			fallback = row.get("latest_reported_time")
			latest = fallback if isinstance(fallback, str) and fallback else None
		out.append({
			"name": name,
			"report": report,
			"report_count": count,
			"latest_observation_time": latest,
		})
	return out


def _default_fetch(url, headers):
	request = urllib.request.Request(url, headers=headers)
	with urllib.request.urlopen(request, timeout=20) as response:
		body = response.read(MAX_BYTES + 1)
		if len(body) > MAX_BYTES:
			raise ValueError("AMSAT status response exceeds size limit")
		return response.status, dict(response.headers.items()), body


class AmsatStatusCache:
	"""Thread-safe shared cache for AMSAT status catalog and 24-hour summary aggregates."""

	def __init__(self, fetch=_default_fetch, now=time.time, summary_ttl_s=SUMMARY_TTL_S,
		     catalog_ttl_s=CATALOG_TTL_S, backoff_base_s=BACKOFF_BASE_S, backoff_max_s=BACKOFF_MAX_S,
		     user_agent=AMSAT_STATUS_USER_AGENT):
		self._fetch = fetch
		self._now = now
		self._summary_ttl_s = summary_ttl_s
		self._catalog_ttl_s = catalog_ttl_s
		self._backoff_base_s = backoff_base_s
		self._backoff_max_s = backoff_max_s
		self._user_agent = user_agent
		self._lock = threading.Lock()
		self._catalog = None
		self._catalog_fetched_at = 0.0
		self._summary = None
		self._summary_fetched_at = 0.0
		self._api_version = None
		self._consecutive_errors = 0
		self._backoff_until = 0.0

	def _fetch_json(self, url):
		headers = {"Accept": "application/json", "User-Agent": self._user_agent}
		try:
			status, resp_headers, body = self._fetch(url, headers)
		except urllib.error.HTTPError as err:
			retry_after = err.headers.get("Retry-After") if err.headers else None
			raise _UpstreamError(f"HTTP {err.code}", retry_after=retry_after) from err
		if status != 200:
			retry_after = None
			for k, v in (resp_headers or {}).items():
				if k.lower() == "retry-after":
					retry_after = v
					break
			raise _UpstreamError(f"HTTP {status}", retry_after=retry_after)
		if len(body) > MAX_BYTES:
			raise _UpstreamError("response exceeds size limit")
		parsed = json.loads(body.decode("utf-8"))
		if not isinstance(parsed, dict) or not isinstance(parsed.get("data"), list):
			raise _UpstreamError("malformed payload")
		meta = parsed.get("meta")
		version = meta.get("api_version") if isinstance(meta, dict) and isinstance(meta.get("api_version"), str) else None
		return parsed["data"], version

	def _payload(self, stale):
		fetched_at = max(self._summary_fetched_at, self._catalog_fetched_at)
		return {
			"schema_version": 1,
			"source": "AMSAT",
			"attribution": "Satellite status data: AMSAT, https://status.amsat.org",
			"license": "CC BY 4.0",
			"hours": SUMMARY_HOURS,
			"fetched_at": _iso_utc(fetched_at),
			"summary_fetched_at": _iso_utc(self._summary_fetched_at),
			"catalog_fetched_at": _iso_utc(self._catalog_fetched_at),
			"stale": stale,
			"api_version": self._api_version,
			"catalog": self._catalog,
			"summary": self._summary,
		}

	def get(self):
		"""Returns (status_code, cache_control, body_bytes)."""
		with self._lock:
			current = float(self._now())
			has_snapshot = self._catalog is not None and self._summary is not None
			catalog_fresh = self._catalog is not None and (current - self._catalog_fetched_at) < self._catalog_ttl_s
			summary_fresh = self._summary is not None and (current - self._summary_fetched_at) < self._summary_ttl_s

			if has_snapshot and catalog_fresh and summary_fresh:
				remaining = max(1, int(self._summary_ttl_s - (current - self._summary_fetched_at)))
				body = json.dumps(self._payload(False)).encode("utf-8")
				return 200, f"public, max-age={remaining}", body

			if current < self._backoff_until:
				if has_snapshot:
					retry = max(1, min(60, int(self._backoff_until - current)))
					body = json.dumps(self._payload(True)).encode("utf-8")
					return 200, f"public, max-age={retry}", body
				body = json.dumps({"error": "AMSAT status is temporarily unavailable"}).encode("utf-8")
				return 502, "no-store", body

			need_catalog = not catalog_fresh
			need_summary = not summary_fresh
			try:
				new_catalog = None
				new_summary = None
				version = self._api_version
				if need_catalog:
					data, ver = self._fetch_json(AMSAT_STATUS_CATALOG_URL)
					new_catalog = _sanitize_catalog(data)
					if ver:
						version = ver
				if need_summary:
					data, ver = self._fetch_json(AMSAT_STATUS_SUMMARY_URL)
					new_summary = _sanitize_summary(data)
					if ver:
						version = ver
				done = float(self._now())
				if new_catalog is not None:
					self._catalog = new_catalog
					self._catalog_fetched_at = done
				if new_summary is not None:
					self._summary = new_summary
					self._summary_fetched_at = done
				self._api_version = version
				self._consecutive_errors = 0
				self._backoff_until = 0.0
				remaining = max(1, int(self._summary_ttl_s - max(0.0, done - self._summary_fetched_at)))
				body = json.dumps(self._payload(False)).encode("utf-8")
				return 200, f"public, max-age={remaining}", body
			except Exception as err:
				failed = float(self._now())
				self._consecutive_errors += 1
				exp_delay = min(self._backoff_max_s, self._backoff_base_s * (2 ** (self._consecutive_errors - 1)))
				retry_after = _parse_retry_after(getattr(err, "retry_after", None), failed, self._backoff_max_s)
				self._backoff_until = failed + max(exp_delay, retry_after)
				if self._catalog is not None and self._summary is not None:
					retry = max(1, min(60, int(max(1.0, self._backoff_until - failed))))
					body = json.dumps(self._payload(True)).encode("utf-8")
					return 200, f"public, max-age={retry}", body
				body = json.dumps({"error": "AMSAT status is temporarily unavailable"}).encode("utf-8")
				return 502, "no-store", body


class _UpstreamError(Exception):
	def __init__(self, message, retry_after=None):
		super().__init__(message)
		self.retry_after = retry_after


def _serve_standalone(host, port):
	cache = AmsatStatusCache()

	class StatusHandler(http.server.BaseHTTPRequestHandler):
		def do_GET(self):
			path = self.path.partition("?")[0]
			if path not in ("/api/amsat-status", "/crucible/api/amsat-status", "/"):
				self.send_error(404)
				return
			code, cache_control, body = cache.get()
			self.send_response(code)
			self.send_header("Content-Type", "application/json; charset=utf-8")
			self.send_header("Cache-Control", cache_control)
			self.send_header("X-Content-Type-Options", "nosniff")
			self.send_header("Content-Length", str(len(body)))
			self.end_headers()
			self.wfile.write(body)

	server = http.server.ThreadingHTTPServer((host, port), StatusHandler)
	print(f"serving AMSAT status aggregate on http://{host}:{port}/api/amsat-status", flush=True)
	try:
		server.serve_forever()
	except KeyboardInterrupt:
		pass
	finally:
		server.server_close()


if __name__ == "__main__":
	parser = argparse.ArgumentParser(description="Cached AMSAT status aggregate HTTP server")
	parser.add_argument("--host", default="127.0.0.1")
	parser.add_argument("--port", type=int, default=8089)
	args = parser.parse_args()
	_serve_standalone(args.host, args.port)
