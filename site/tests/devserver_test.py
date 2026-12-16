# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""build.py --serve's parts (site/rfoundrysite/devserver.py, cache.py): what counts as a change, a failed build leaves
the served directory alone, and the cache is off unless asked for, then keyed on all its inputs.

    python3 site/tests/devserver_test.py
"""
import os
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))
from rfoundrysite import amsat_status, cache, devserver  # noqa: E402

# a stand-in for build.py: writes <out>/page, then exits with the given code
FAKE = ("import os, sys; out = sys.argv[sys.argv.index('--out') + 1]; os.makedirs(out); "
	"open(os.path.join(out, 'page'), 'w').write(sys.argv[1]); sys.exit(int(sys.argv[2]))")


def put(path, text):
	os.makedirs(os.path.dirname(path), exist_ok=True)
	with open(path, "w") as f:
		f.write(text)


class Snapshot(unittest.TestCase):
	def test_sources_count_output_does_not(self):
		with tempfile.TemporaryDirectory() as root:
			out = os.path.join(root, "out")
			put(os.path.join(root, "docs", "a.md"), "a")
			before = devserver.snapshot([root], [out])
			for rel in ("out/index.html", "build/x", "docs/.a.md.swp", "docs/a.md~", "site/__pycache__/x.pyc"):
				put(os.path.join(root, rel), "x")
			self.assertEqual(devserver.snapshot([root], [out]), before)
			put(os.path.join(root, "docs", "a.md"), "changed")
			self.assertNotEqual(devserver.snapshot([root], [out]), before)


class Build(unittest.TestCase):
	def test_failure_keeps_the_last_build(self):
		with tempfile.TemporaryDirectory() as tmp:
			out = os.path.join(tmp, "site")
			run = lambda text, code: devserver.build([sys.executable, "-c", FAKE, text, str(code)], out, os.environ)
			page = lambda: open(os.path.join(out, "page")).read()
			self.assertTrue(run("one", 0))
			self.assertTrue(run("two", 0))
			self.assertEqual(page(), "two")
			self.assertFalse(run("broken", 1))
			self.assertEqual(page(), "two")
			self.assertEqual(os.listdir(tmp), ["site"])


class Memo(unittest.TestCase):
	def test_off_by_default(self):
		compute = mock.Mock(return_value=b"x")
		with mock.patch.dict(os.environ):
			os.environ.pop("RFOUNDRY_SITE_CACHE", None)
			cache.memo("k", ["a"], compute)
			cache.memo("k", ["a"], compute)
		self.assertEqual(compute.call_count, 2)

	def test_kept_per_inputs_and_not_on_failure(self):
		with tempfile.TemporaryDirectory() as d, mock.patch.dict(os.environ, RFOUNDRY_SITE_CACHE=d):
			self.assertEqual(cache.memo("k", ["a"], lambda: b"first"), b"first")
			self.assertEqual(cache.memo("k", ["a"], lambda: b"again"), b"first")
			self.assertEqual(cache.memo("k", ["b"], lambda: b"other"), b"other")
			# where one input ends and the next begins counts
			cache.memo("k", [b"ab", b"c"], lambda: b"1")
			self.assertEqual(cache.memo("k", [b"a", b"bc"], lambda: b"2"), b"2")
			with self.assertRaises(ValueError):
				cache.memo("k", ["c"], mock.Mock(side_effect=ValueError))
			self.assertEqual(cache.memo("k", ["c"], lambda: b"later"), b"later")



class TleProxies(unittest.TestCase):
	# the satellite page loads both catalogs through the site (data-amsat-api, data-pe0sat-api); --serve stands in
	def test_both_catalogs_are_proxied(self):
		self.assertEqual(sorted(devserver.TLE_SOURCES), ["/api/amsat-tle", "/api/pe0sat-tle"])
		self.assertTrue(devserver.TLE_SOURCES["/api/pe0sat-tle"][0].startswith("http://tle.pe0sat.nl/"))
		self.assertEqual(devserver.AMSAT_STATUS_PATH, "/api/amsat-status")


class AmsatStatusCacheTests(unittest.TestCase):
	def test_cache_intervals_user_agent_and_error_backoff(self):
		import json

		self.assertEqual(amsat_status.SUMMARY_TTL_S, 600)
		self.assertEqual(amsat_status.CATALOG_TTL_S, 6 * 3600)
		self.assertIn("Crucible-Site", amsat_status.AMSAT_STATUS_USER_AGENT)
		self.assertIn("https://github.com/wc8mi/crucible", amsat_status.AMSAT_STATUS_USER_AGENT)

		now = [1797451200.0]
		calls = []
		summary_status = [200]

		def fake_fetch(url, headers):
			calls.append((url, headers.get("User-Agent")))
			if url == amsat_status.AMSAT_STATUS_CATALOG_URL:
				body = json.dumps({
					"data": [{"name": "ISS_[FM]", "display_name": "ISS [FM]", "norad_cat_id": 25544}],
					"meta": {"api_version": "1.5"},
				}).encode("utf-8")
				return 200, {}, body
			if url == amsat_status.AMSAT_STATUS_SUMMARY_URL:
				if summary_status[0] != 200:
					hdrs = {"Retry-After": "120"} if summary_status[0] == 429 else {}
					return summary_status[0], hdrs, b"unavailable"
				body = json.dumps({
					"data": [{
						"name": "ISS_[FM]", "report": "Heard", "report_count": 7,
						"latest_observation_time": "2026-12-16T19:55:00Z",
						"callsign": "N0CALL",
					}],
					"meta": {"hours": 24, "api_version": "1.5"},
				}).encode("utf-8")
				return 200, {}, body
			raise AssertionError(f"unexpected url {url}")

		c = amsat_status.AmsatStatusCache(fetch=fake_fetch, now=lambda: now[0])

		# 1. Cold start fetches both catalog and summary with descriptive User-Agent
		code, cc, raw = c.get()
		self.assertEqual(code, 200)
		self.assertIn("max-age=", cc)
		payload = json.loads(raw.decode("utf-8"))
		self.assertFalse(payload["stale"])
		self.assertEqual(len(calls), 2)
		self.assertTrue(all(ua == amsat_status.AMSAT_STATUS_USER_AGENT for _, ua in calls))
		self.assertNotIn("callsign", payload["summary"][0])

		# 2. Within 10 minutes: cache hit, zero upstream calls
		now[0] += 540.0
		code, _, _ = c.get()
		self.assertEqual(code, 200)
		self.assertEqual(len(calls), 2)

		# 3. Past 10 minutes: refreshes ONLY summary, keeps catalog
		now[0] += 120.0
		code, _, _ = c.get()
		self.assertEqual(code, 200)
		self.assertEqual(len(calls), 3)
		self.assertEqual(calls[2][0], amsat_status.AMSAT_STATUS_SUMMARY_URL)

		# 4. Upstream 429 with Retry-After: returns stale snapshot and backs off
		now[0] += amsat_status.SUMMARY_TTL_S + 1.0
		summary_status[0] = 429
		code, _, raw = c.get()
		self.assertEqual(code, 200)
		self.assertTrue(json.loads(raw.decode("utf-8"))["stale"])
		self.assertEqual(len(calls), 4)

		now[0] += 90.0
		code, _, raw = c.get()
		self.assertEqual(code, 200)
		self.assertTrue(json.loads(raw.decode("utf-8"))["stale"])
		self.assertEqual(len(calls), 4)

		# 5. Recovery after backoff
		now[0] += 35.0
		summary_status[0] = 200
		code, _, raw = c.get()
		self.assertEqual(code, 200)
		self.assertFalse(json.loads(raw.decode("utf-8"))["stale"])
		self.assertEqual(len(calls), 5)

		# 6. Past 6 hours: refreshes both catalog and summary
		now[0] += amsat_status.CATALOG_TTL_S + 1.0
		code, _, _ = c.get()
		self.assertEqual(code, 200)
		self.assertEqual(len(calls), 7)

		# 7. Cold start error returns 502 and backs off exponentially
		cold_calls = [0]
		cold_now = [1797455000.0]

		def fail_fetch(url, headers):
			cold_calls[0] += 1
			return 503, {}, b"down"

		cold = amsat_status.AmsatStatusCache(fetch=fail_fetch, now=lambda: cold_now[0])
		code, cc, _ = cold.get()
		self.assertEqual(code, 502)
		self.assertEqual(cc, "no-store")
		first_count = cold_calls[0]
		cold_now[0] += amsat_status.BACKOFF_BASE_S - 1.0
		self.assertEqual(cold.get()[0], 502)
		self.assertEqual(cold_calls[0], first_count)
		cold_now[0] += 2.0
		self.assertEqual(cold.get()[0], 502)
		second_count = cold_calls[0]
		self.assertGreater(second_count, first_count)
		cold_now[0] += amsat_status.BACKOFF_BASE_S + 1.0  # < 120s second backoff
		self.assertEqual(cold.get()[0], 502)
		self.assertEqual(cold_calls[0], second_count)

	def test_devserver_handler_serves_amsat_status_endpoint(self):
		import functools
		import http.server
		import json
		import threading
		import urllib.error
		import urllib.request

		fake_cache = mock.Mock()
		fake_cache.get.return_value = (200, "public, max-age=550", json.dumps({"ok": True}).encode("utf-8"))
		with tempfile.TemporaryDirectory() as tmp, mock.patch.object(devserver, "AMSAT_STATUS_CACHE", fake_cache):
			class QuietHandler(devserver.Handler):
				def log_message(self, format, *args):
					pass

			server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(QuietHandler, directory=tmp))
			port = server.server_address[1]
			thread = threading.Thread(target=server.serve_forever, daemon=True)
			thread.start()
			try:
				with urllib.request.urlopen(f"http://127.0.0.1:{port}/api/amsat-status") as resp:
					self.assertEqual(resp.status, 200)
					self.assertEqual(resp.headers.get("Content-Type"), "application/json; charset=utf-8")
					self.assertEqual(resp.headers.get("Cache-Control"), "public, max-age=550")
					self.assertEqual(resp.headers.get("X-Content-Type-Options"), "nosniff")
					self.assertEqual(json.loads(resp.read().decode("utf-8")), {"ok": True})

				fake_cache.get.return_value = (502, "no-store", b'{"error":"down"}')
				with self.assertRaises(urllib.error.HTTPError) as ctx:
					urllib.request.urlopen(f"http://127.0.0.1:{port}/api/amsat-status")
				try:
					self.assertEqual(ctx.exception.code, 502)
					self.assertEqual(ctx.exception.headers.get("Cache-Control"), "no-store")
				finally:
					ctx.exception.close()
			finally:
				server.shutdown()
				server.server_close()


if __name__ == "__main__":
	unittest.main()
