# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The opt-in fixture for a test that owns the radio from its first key (hil_plugin.radio_preflighted, marker
radio_preflight(check)), run under the real fixtures in an inner pytest session over a fake debug link. No radio: these
run anywhere.

What is checked, through setup, the first key and teardown:
  - a radio that is not eligible skips the test with nothing written: no key, no auto lock or language reset, no TX
    limit, no PTT request, no Monitor request (the link refuses writes while the check runs);
  - an eligible radio is started once, keeps the ordinary TX safeguards (blocked from the start, lifted at the end, PTT
    released) and is restored channel first;
  - a failed return to the channel sends no Monitor, power, squelch or key request on the channel the radio is on, and
    a latch left behind is reported, never released by a raw request;
  - an ordinary test with the radio fixture behaves as before."""
import pytest

import hil_plugin
import rfoundry_hil as H
from rfoundry_debug import DebugLinkError

pytest_plugins = ["pytester"]


class FakeTime:
    def __init__(self):
        self.now = 1000.0

    def monotonic(self):
        return self.now

    def sleep(self, s):
        self.now += s

    def time(self):
        return self.now

    def __getattr__(self, name):
        import time
        return getattr(time, name)


class FakeLink:
    """A radio with 3 zones of 3 channels. Up on Home goes to the next channel of the zone; the quick screen's tile 6
    toggles the FM latch, which ends on a channel change unless latch_ends is false. While read_only, every write
    raises (as the real link's port does) and is counted in attempts."""

    air = False
    port = "fake"

    def __init__(self, knob="channel", locked="0", vfo="0", screen="home", scan="off", dual="0", monitor="0",
                 auto_lock="0", lang="en", latch_ends=True, dmr_next=False, pos_works=True, fail_key=None,
                 has_txlim=True, txlim_stuck=False):
        self.z, self.p, self.mon, self.v, self.screen_name = 0, 0, monitor, vfo, screen
        self.knob, self.locked, self.scan, self.dual = knob, locked, scan, dual
        self.auto_lock, self.lang = auto_lock, lang
        self.txlim_stuck = txlim_stuck      # the radio takes the request and shows no block
        self.latch_ends, self.dmr_next, self.pos_works, self.fail_key = latch_ends, dmr_next, pos_works, fail_key
        self.read_only = False
        self.txlim, self.has_txlim, self.txlim_n = "off", has_txlim, 0
        self.keys, self.raw_monitor, self.tx_limits, self.ptt_calls, self.attempts = [], [], [], [], []

    # state the tests compare
    def state(self):
        return (self.z, self.p, self.mon, self.v, self.screen_name, self.auto_lock, self.lang)

    def _mode(self):
        return "dmr" if self.dmr_next and (self.z, self.p) == (0, 1) else "fm"

    def _write(self, what):
        self.attempts.append(what)
        if self.read_only:
            raise DebugLinkError(f"{what} not sent: this link is read-only")

    # reads
    def view(self, sections):
        out = {}
        for s in sections:
            if s == "core":
                out.update({"zone_index": str(self.z), "zone_pos": str(self.p), "channel_number": str(self.z * 10 + self.p),
                            "mode": self._mode(), "zone_size": "3", "monitor": self.mon, "vfo": self.v,
                            "scan": self.scan, "hotspot": "0", "rx_hz": "146520000", "power": "0",
                            "power_count": "3", "temp": "0x00", "squelch": "0", "vfo_index": "0"})
                if self.has_txlim:
                    out["txlim"] = self.txlim
                    out["txlim.n"] = str(self.txlim_n)
                    out["txlim.refused"] = out["txlim.last_hz"] = "0"       # the limit's closing counters, as the firmware writes them
            elif s == "link":
                out.update({"ui.screen": self.screen_name, "ui.locked": self.locked, "ui.dual": self.dual,
                            "ui.knob": self.knob, "input.idle_ms": "0", "input.injected": "0"})
            elif s == "storage":
                out.update({"settings.updown_home": "0", "settings.auto_lock_s": self.auto_lock,
                            "settings.lang": self.lang})
        return out

    def chip(self):
        return {"uid": "fake"}

    def ping(self, data=b""):
        return data

    def version(self):
        return {"board": "fake", "features": "fm"}

    def close(self):
        pass

    def release(self):
        """the hold handed back (a stand-in link holds nothing: confirmed)"""
        return True

    def wake(self):
        pass

    def wait_keys_idle(self, timeout=12.0):
        pass

    # writes
    def set_read_only(self, on):
        self.read_only = bool(on)

    def tx_limit(self, block=False, mhz=()):
        self._write("tx_limit")
        self.tx_limits.append((block, tuple(mhz)))
        if not self.txlim_stuck:
            self.txlim = "block" if block else "list" if mhz else "off"
            self.txlim_n = len(mhz)

    def ptt(self, down, max_ms=10000):
        self._write("ptt")
        self.ptt_calls.append(down)
        return 0

    def power_step(self, d):
        self._write("power_step")

    def squelch_step(self, d):
        self._write("squelch_step")

    def clear_temporary(self):
        self._write("clear_temporary")

    def vfo_set(self, hz):
        self._write("vfo_set")

    def vfo(self, on):
        self._write("vfo")
        self.v = "1" if on else "0"

    def monitor(self, on):
        self._write("monitor")
        self.raw_monitor.append((on, self.z, self.p, self._mode()))
        self.mon = "1" if on else "0"

    def zone(self, index):
        self._write("zone")
        if index != self.z:
            self.z, self.p = index, 0

    def zone_pos(self, pos):
        self._write("zone_pos")
        if self.pos_works:
            self.p = pos

    def key(self, name, gesture=0, value=0):
        self._write("key")
        self.keys.append((name, self.z, self.p, self.screen_name))
        if self.fail_key is not None and len(self.keys) == self.fail_key:
            raise DebugLinkError("no answer to the key")
        if name == "quick" and self.screen_name == "home":
            self.screen_name = "quick"
        elif name == "back":
            self.screen_name = "home"
        elif name == "6" and self.screen_name == "quick":
            self.mon = "0" if self.mon == "1" else "1"
        elif name == "ok" and self.auto_lock != "0":
            self.auto_lock = "0"
        elif name == "up" and self.screen_name == "home":
            self.p = (self.p + 1) % 3
            if self.latch_ends:
                self.mon = "0"


def world(monkeypatch, **kw):
    link = FakeLink(**kw)
    clock = FakeTime()
    monkeypatch.setattr(H, "time", clock)
    monkeypatch.setattr(H, "DebugLink", lambda port, timeout=1.5, **opts: link)
    monkeypatch.setattr(hil_plugin, "find_ports", lambda: ["fake"])
    monkeypatch.setattr(hil_plugin, "find_network_radios", lambda: [])
    monkeypatch.setattr(hil_plugin.bringup_plugin, "remember_firmware", lambda config, radio: None)
    return link


BLOCK_THEN_CLEAR = [(True, ()), (False, ())]      # the test's own reblock, then the session's end

INNER_CONFTEST = """
from hil_plugin import pytest_runtest_setup    # the real hook: nothing starts while the TX protection is unconfirmed
from hil_plugin import pytest_sessionfinish    # the real hook: the run's link is ended even when no fixture's teardown ran
from hil_plugin import (radio, observer_link, radio_preflighted, board_only, radio_can_tx,
                        restore_radio)  # the real fixtures


def pytest_addoption(parser):
    parser.addoption("--radio-port", default="fake")


def pytest_configure(config):
    config.addinivalue_line("markers", "radio_preflight(check=function): preflight")
    config.addinivalue_line("markers", "radio_tx: transmits")
"""

INNER_TESTS = '''
import pytest


def eligible(r):
    core, link = r.core(), r.view(["link"])
    if link.get("ui.screen") != "home":
        return "not on Home"
    if link.get("ui.locked") != "0":
        return "locked"
    if core.get("vfo") != "0" or core.get("mode") != "fm":
        return "not an FM channel"
    if core.get("monitor") != "0" or core.get("scan") != "off" or link.get("ui.dual") != "0":
        return "monitor, scan or Dual Watch"
    if link.get("ui.knob") != "channel":
        return "Up and Down are not the channel"
    return None


def latch(r, on):
    r.press("quick")
    r.wait_for(lambda v: v.get("ui.screen") == "quick", sections=("link",), what="quick")
    r.press("6")
    r.press("back")


@pytest.mark.radio_preflight(check=eligible)
def test_clean(radio_preflighted):
    r = radio_preflighted
    latch(r, True)
    r.press("up")           # the latch ends with the channel change; the test puts the channel back itself below
    r.link.zone_pos(0)


@pytest.mark.radio_preflight(check=eligible)
def test_leaves_the_quick_screen_open(radio_preflighted):
    r = radio_preflighted
    r.press("quick")
    raise AssertionError("the test stopped after its first key")


@pytest.mark.radio_preflight(check=eligible)
def test_follows_the_latch_and_stops(radio_preflighted):
    r = radio_preflighted
    latch(r, True)
    r.press("up")           # the latch follows the radio (a regression): the test stops there
    raise AssertionError("the latch did not end")


@pytest.mark.radio_preflight(check=eligible)
def test_leaves_the_latch_on(radio_preflighted):
    latch(radio_preflighted, True)


def test_ordinary(radio):
    pass
'''


def run_inner(pytester, *names):
    pytester.makeconftest(INNER_CONFTEST)
    pytester.makepyfile(test_inner=INNER_TESTS)
    return pytester.runpytest_inprocess("-p", "no:cacheprovider", "-W", "ignore", "-rsfE", *[f"test_inner.py::{n}" for n in names])


@pytest.mark.parametrize("kw", [dict(auto_lock="30", knob="zone"), dict(lang="de", locked="1"),
                                dict(screen="menu", auto_lock="30"), dict(vfo="1", monitor="1"), dict(scan="zone"),
                                dict(dual="1", auto_lock="30"), dict(monitor="1", lang="de")],
                         ids=["zone-selector", "lang-and-locked", "menu", "latched-vfo",
                              "scan", "dual", "monitor-on"])
def test_an_ineligible_radio_skips_with_nothing_written(pytester, monkeypatch, kw):
    link = world(monkeypatch, **kw)
    before = link.state()
    res = run_inner(pytester, "test_clean")
    res.assert_outcomes(skipped=1)
    assert link.attempts == [] and link.keys == [] and link.tx_limits == [] and link.ptt_calls == []
    assert link.raw_monitor == [] and link.state() == before


def test_an_eligible_radio_is_started_once_and_restored(pytester, monkeypatch):
    link = world(monkeypatch, auto_lock="30")
    res = run_inner(pytester, "test_clean")
    res.assert_outcomes(passed=1)
    assert (link.z, link.p, link.mon, link.screen_name) == (0, 0, "0", "home")
    assert link.auto_lock == "0"            # normalized, but only after the check passed
    assert link.tx_limits[0] == (True, ()) and link.tx_limits[-2:] == BLOCK_THEN_CLEAR  # blocked first, again after the test, cleared at the session's end
    assert link.ptt_calls and link.ptt_calls[-1] is False
    assert link.raw_monitor == []


def test_the_tx_block_comes_before_any_key_even_the_settings_reset(pytester, monkeypatch):
    link = world(monkeypatch, auto_lock="30")
    res = run_inner(pytester, "test_clean")
    res.assert_outcomes(passed=1)
    assert link.attempts.index("tx_limit") < link.attempts.index("key")


def test_a_first_key_that_fails_runs_the_teardown(pytester, monkeypatch):
    link = world(monkeypatch, fail_key=1)
    res = run_inner(pytester, "test_leaves_the_quick_screen_open")
    res.assert_outcomes(failed=1)
    assert (link.z, link.p, link.mon, link.screen_name) == (0, 0, "0", "home")
    assert link.ptt_calls[-1] is False and link.raw_monitor == [] and link.tx_limits[-2:] == BLOCK_THEN_CLEAR


def test_the_fixture_presses_no_key_of_its_own_in_teardown(pytester, monkeypatch):
    # the screen the test left open is the test's to close (its own cleanup); the fixture owns the channel and the TX block
    link = world(monkeypatch)
    res = run_inner(pytester, "test_leaves_the_quick_screen_open")
    res.assert_outcomes(failed=1)
    assert [k for k, *_ in link.keys] == ["quick"] and link.raw_monitor == []
    assert link.tx_limits[-2:] == BLOCK_THEN_CLEAR and link.ptt_calls[-1] is False


def test_a_failed_return_sends_nothing_on_the_channel_it_did_not_restore(pytester, monkeypatch):
    link = world(monkeypatch, latch_ends=False, dmr_next=True, pos_works=False)
    res = run_inner(pytester, "test_follows_the_latch_and_stops")
    res.assert_outcomes(failed=1, errors=1)
    res.stdout.fnmatch_lines(["*cleanup unconfirmed*"])
    assert (link.z, link.p) == (0, 1)           # the radio is on the DMR channel, where it was left
    assert link.raw_monitor == []
    assert [k for k, z, p, s in link.keys if (z, p) == (0, 1) and k in ("6", "ok", "back", "quick")] == [], link.keys
    n = len(link.keys)
    assert link.ptt_calls[-1] is False and len(link.keys) == n
    assert link.tx_limits[-2:] == BLOCK_THEN_CLEAR     # the TX block is set again although the restore raised


def test_a_latch_left_on_is_reported_and_not_released_by_a_raw_request(pytester, monkeypatch):
    link = world(monkeypatch)
    res = run_inner(pytester, "test_leaves_the_latch_on")
    res.assert_outcomes(passed=1, errors=1)
    res.stdout.fnmatch_lines(["*monitor latch*"])
    assert link.raw_monitor == [] and link.mon == "1"


def test_an_ordinary_test_is_unchanged(pytester, monkeypatch):
    link = world(monkeypatch, auto_lock="30")
    res = run_inner(pytester, "test_ordinary")
    res.assert_outcomes(passed=1)
    assert link.auto_lock == "0" and link.tx_limits[0] == (True, ())     # the session's normalization and TX gate


def test_after_an_ordinary_test_the_same_writer_is_used_and_still_checked_read_only(pytester, monkeypatch):
    link = world(monkeypatch)
    res = run_inner(pytester, "test_ordinary", "test_clean")
    res.assert_outcomes(passed=2)
    link2 = world(monkeypatch, knob="zone")
    res = run_inner(pytester, "test_ordinary", "test_clean")
    res.assert_outcomes(passed=1, skipped=1)
    assert link2.raw_monitor == [] and link.raw_monitor == []
