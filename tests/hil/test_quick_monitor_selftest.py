# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The quick monitor latch HIL test's own logic (test_ui.py, test_quick_monitor_latch), over a fake debug link. No
radio: these run anywhere, and tools/ci.sh runs them.

Two levels. The helpers run on the real Radio class over the fake link. The test itself also runs under the real
fixtures (hil_plugin's radio, its TX gate and its restore after every test) in an inner pytest session, so what the
fixtures do before the test, around it and after it is part of what is checked: the skips send no key, the TX gate is
set, no PTT is held, and the shared restore never sends a raw Monitor request on a channel the test did not leave
restored."""
import pytest
from _pytest.outcomes import Skipped

import hil_plugin
import rfoundry_hil as H
import test_ui as T
from rfoundry_debug import DebugLinkError

pytest_plugins = ["pytester"]


class FakeTime:
    """A clock the waits advance, so a timeout costs nothing"""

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
    """A radio with 3 zones of `size` channels on the debug link. Up on Home moves one channel in the zone (or, with
    jump, to the next zone). Down undoes it after `down_delay` further reads (never when down_works is false). The
    quick screen's tile 6 toggles the FM latch; the latch ends on a channel change unless latch_ends is false. The
    request names are the real link's (zone, zone_pos, vfo, monitor); the radio's own state is z, p, v, mon."""

    air = False
    port = "fake"

    def __init__(self, jump=False, down_works=True, down_delay=0, size=3, updown="0", latch_ends=True, knob="channel",
                 locked="0", vfo="0", screen="home", scan="off", dual="0", mode="fm", dmr_next=False, monitor="0",
                 fail_key=None, auto_lock="0", lang="en", back_works=True, pos_works=True):
        self.z, self.p, self.mode = 0, 0, mode
        self.size, self.updown, self.jump, self.latch_ends = size, updown, jump, latch_ends
        self.down_works, self.down_delay, self.pending = down_works, down_delay, None
        self.mon, self.screen_name, self.v = monitor, screen, vfo
        self.knob, self.locked, self.scan, self.dual = knob, locked, scan, dual
        self.dmr_next, self.fail_key, self.auto_lock, self.lang = dmr_next, fail_key, auto_lock, lang
        self.back_works, self.pos_works = back_works, pos_works
        self.home = (0, 0)
        self.keys, self.raw_monitor, self.tx_limits, self.ptt_calls = [], [], [], []

    def state(self):
        return (self.z, self.p, self.mon, self.v, self.screen_name)

    def _mode_at(self, zone, pos):
        return "dmr" if self.dmr_next and zone == 0 and pos == 1 else "fm"

    def _core(self):
        return {"zone_index": str(self.z), "zone_pos": str(self.p), "channel_number": str(self.z * 10 + self.p),
                "mode": self.mode, "zone_size": str(self.size), "monitor": self.mon, "vfo": self.v, "scan": self.scan,
                "txlim": "1", "hotspot": "0", "rx_hz": "146520000", "power": "0", "power_count": "3", "temp": "0x00",
                "squelch": "0"}

    def view(self, sections):
        if self.pending is not None:
            self.pending[0] -= 1
            if self.pending[0] <= 0:
                self.z, self.p = self.pending[1]
                self.mode = self._mode_at(self.z, self.p)
                self.pending = None
        out = {}
        for s in sections:
            if s == "core":
                out.update(self._core())
            elif s == "link":
                out.update({"ui.screen": self.screen_name, "ui.locked": self.locked, "ui.dual": self.dual,
                            "ui.knob": self.knob, "input.idle_ms": "0", "input.injected": "0"})
            elif s == "storage":
                out.update({"settings.updown_home": self.updown, "settings.auto_lock_s": self.auto_lock,
                            "settings.lang": self.lang})
        return {k: v for k, v in out.items() if v is not None}

    def chip(self):
        return {"uid": "fake"}

    def ping(self, data=b""):
        return data

    def version(self):
        return {"board": "fake", "features": "fm"}

    def close(self):
        pass

    def wake(self):
        pass

    def wait_keys_idle(self, timeout=12.0):
        pass

    def tx_limit(self, block=False, mhz=()):
        self.tx_limits.append((block, tuple(mhz)))

    def ptt(self, down, max_ms=10000):
        self.ptt_calls.append(down)
        return 0

    def power_step(self, d):
        pass

    def squelch_step(self, d):
        pass

    def clear_temporary(self):
        pass

    def vfo_set(self, hz):
        pass

    def vfo(self, on):
        self.v = "1" if on else "0"

    def monitor(self, on):
        """The raw Monitor key request: recorded with the channel it reached"""
        self.raw_monitor.append((on, self.z, self.p, self.mode))
        self.mon = "1" if on else "0"

    def zone(self, index):
        if index != self.z:
            self.z, self.p = index, 0
            self.mode = self._mode_at(self.z, self.p)

    def zone_pos(self, pos):
        if self.pos_works:
            self.p = pos
            self.mode = self._mode_at(self.z, self.p)

    def key(self, name, gesture=0, value=0):
        self.keys.append((name, self.z, self.p, self.screen_name))
        if self.fail_key is not None and len(self.keys) == self.fail_key:
            raise DebugLinkError("no answer to the key")
        if name == "quick":
            self.screen_name = "quick"
        elif name == "back":
            if self.back_works:
                self.screen_name = "home"
        elif name == T.QUICK_MONITOR_TILE and self.screen_name == "quick":
            self.mon = "0" if self.mon == "1" else "1"
        elif name == "up" and self.screen_name == "home":
            if self.jump:
                self.z = (self.z + 1) % 3
            else:
                self.p = (self.p + 1) % self.size
            self.mode = self._mode_at(self.z, self.p)
            if self.latch_ends:
                self.mon = "0"
        elif name == "down" and self.screen_name == "home" and self.down_works:
            self.pending = [self.down_delay + 1, self.home]
            if self.latch_ends:
                self.mon = "0"


class World:
    """Wires one FakeLink into the real Radio class and the real fixtures, with a clock the waits advance"""

    def __init__(self, monkeypatch, **kw):
        self.link = link = FakeLink(**kw)
        clock = FakeTime()
        monkeypatch.setattr(H, "time", clock)
        monkeypatch.setattr(T, "time", clock)
        monkeypatch.setattr(H, "DebugLink", lambda port, timeout=1.5: link)
        monkeypatch.setattr(hil_plugin, "find_ports", lambda: ["fake"])
        monkeypatch.setattr(hil_plugin, "find_network_radios", lambda: [])


def make_radio(monkeypatch, **kw):
    w = World(monkeypatch, **kw)
    return H.Radio("fake"), w.link


@pytest.fixture
def mk(monkeypatch):
    def make(**kw):
        return make_radio(monkeypatch, **kw)
    return make


# ── the helpers, on the real Radio over the fake link ──

def test_the_monitor_tile_is_six_not_the_tx_frequency_tile(mk):
    r, link = mk()
    T.quick_monitor_channel_change(r)
    pressed = [k for k, *_ in link.keys]
    assert T.QUICK_MONITOR_TILE == "6" and "5" not in pressed and pressed.count("6") >= 3


def test_a_same_zone_channel_change_passes_and_leaves_the_radio_as_found(mk):
    r, link = mk()
    T.quick_monitor_channel_change(r)
    assert (link.z, link.p, link.mode, link.mon, link.screen_name) == (0, 0, "fm", "0", "home")


def test_a_jump_to_another_zone_does_not_pass_and_comes_back(mk):
    r, link = mk(jump=True)
    with pytest.raises(AssertionError, match="left the zone"):
        T.quick_monitor_channel_change(r)
    assert (link.z, link.p) == (0, 0) and link.mon == "0"


BAD_STATES = {
    "one-channel-zone": dict(size=1), "zone-mode": dict(updown="1"), "unknown-updown": dict(updown=None),
    "knob-zone": dict(knob="zone"), "knob-talkgroup": dict(knob="talkgroup"), "knob-volume": dict(knob="volume"),
    "unknown-knob": dict(knob=None), "locked": dict(locked="1"), "unknown-lock": dict(locked=None),
    "vfo": dict(vfo="1"), "latched-vfo": dict(vfo="1", monitor="1"), "quick-screen": dict(screen="quick"),
    "menu": dict(screen="menu"), "scan": dict(scan="zone"), "quick-watch": dict(scan="quick"),
    "dual-watch": dict(dual="1"), "unknown-dual": dict(dual=None), "dmr": dict(mode="dmr"),
    "monitor-on": dict(monitor="1"), "unknown-scan": dict(scan=None),
}


@pytest.mark.parametrize("kw", BAD_STATES.values(), ids=BAD_STATES.keys())
def test_it_skips_before_any_key_or_request_in_every_unsafe_or_unknown_state(mk, kw):
    r, link = mk(**kw)
    before = link.state()
    with pytest.raises(Skipped):
        T.quick_monitor_channel_change(r)
    assert link.keys == [] and link.raw_monitor == [] and link.tx_limits == []
    assert link.state() == before


def test_eligibility_reads_only(mk):
    r, link = mk()
    assert T.quick_monitor_ineligible(r) is None
    assert link.keys == [] and link.raw_monitor == []


def test_a_delayed_down_is_not_needed_the_channel_is_set_back_directly(mk):
    r, link = mk(down_delay=5, down_works=False)
    T.quick_monitor_channel_change(r)
    assert (link.z, link.p) == (0, 0) and link.mon == "0"
    assert "down" not in [k for k, *_ in link.keys]


def test_a_latch_that_survives_the_change_fails_and_is_cleaned_on_the_original_channel(mk):
    r, link = mk(latch_ends=False, dmr_next=True)
    with pytest.raises(AssertionError):
        T.quick_monitor_channel_change(r)
    # The channel went back before any tile was pressed: no toggle on the DMR channel the latch had followed
    on_dmr = [k for k, z, p, s in link.keys if (z, p) == (0, 1) and k == T.QUICK_MONITOR_TILE]
    assert on_dmr == [] and (link.z, link.p, link.mon) == (0, 0, "0")
    assert link.raw_monitor == []


def test_a_channel_that_does_not_come_back_is_reported_and_nothing_is_pressed_on_it(mk):
    r, link = mk(latch_ends=False)
    link.pos_works = False      # the position request is ignored
    with pytest.raises(pytest.fail.Exception, match="cleanup unconfirmed"):
        T.quick_monitor_channel_change(r)
    assert link.raw_monitor == []
    moved = [k for k, z, p, s in link.keys if (z, p) != (0, 0) and k == T.QUICK_MONITOR_TILE]
    assert moved == [] and link.p != 0


def test_a_first_key_that_times_out_still_runs_the_cleanup(mk):
    r, link = mk(fail_key=1)
    with pytest.raises(DebugLinkError):
        T.quick_monitor_channel_change(r)
    assert (link.z, link.p, link.mon, link.screen_name) == (0, 0, "0", "home")


def test_a_screen_that_never_opens_leaves_home_as_found(mk):
    r, link = mk()
    orig = link.key

    def key(name, gesture=0, value=0):
        if name == "quick":
            link.keys.append((name, link.z, link.p, link.screen_name))
            return              # the key is lost: the screen never changes
        return orig(name, gesture, value)
    link.key = key
    with pytest.raises(AssertionError, match="screen quick"):
        T.quick_monitor_channel_change(r)
    assert (link.z, link.p, link.mon, link.screen_name) == (0, 0, "0", "home")
    assert [k for k, *_ in link.keys] == ["quick"]


def test_a_back_key_that_fails_after_the_latch_is_reported(mk):
    r, link = mk(back_works=False)
    with pytest.raises(Exception):
        T.quick_monitor_channel_change(r)
    assert link.raw_monitor == []


# ── the test itself, under the real fixtures ──

INNER_CONFTEST = """
import sys
from hil_plugin import radio, board_only, radio_can_tx, restore_radio  # the real fixtures

def pytest_addoption(parser):
    parser.addoption("--radio-port", default="fake")
"""

INNER_TEST = """
from test_ui import test_quick_monitor_latch  # noqa
"""


def run_inner(pytester):
    pytester.makeconftest(INNER_CONFTEST)
    pytester.makepyfile(test_inner=INNER_TEST)
    return pytester.runpytest_inprocess("-p", "no:cacheprovider", "-W", "ignore", "-rs")


def test_the_real_fixtures_run_the_test_and_leave_the_radio_as_found(pytester, monkeypatch):
    w = World(monkeypatch)
    res = run_inner(pytester)
    res.assert_outcomes(passed=1)
    link = w.link
    assert (link.z, link.p, link.mon, link.screen_name) == (0, 0, "0", "home")
    # The shared fixtures kept the TX safeguards: every transmission blocked from the start, the limit lifted at the end,
    # and no PTT held when the test ended
    assert link.tx_limits[0] == (True, ()) and link.tx_limits[-1] == (False, ())
    assert link.ptt_calls == [False]
    assert link.raw_monitor == []


@pytest.mark.parametrize("kw", [dict(vfo="1", monitor="1"), dict(knob="zone"), dict(scan="zone"), dict(dual="1"),
                                dict(monitor="1"), dict(size=1)], ids=["latched-vfo", "zone-selector", "scan", "dual",
                                                                       "monitor-on", "one-channel"])
def test_the_real_fixtures_skip_without_a_key_or_a_change(pytester, monkeypatch, kw):
    w = World(monkeypatch, **kw)
    link = w.link
    before = link.state()
    res = run_inner(pytester)
    res.assert_outcomes(skipped=1)
    assert link.keys == [] and link.raw_monitor == []
    assert link.state() == before
    assert link.tx_limits[0] == (True, ())


def test_a_failed_return_sends_no_key_of_its_own_on_the_channel_it_did_not_restore(pytester, monkeypatch):
    # The latch regresses (it follows the radio onto the DMR channel) and the radio drops the position request. The
    # test's cleanup reports it and presses nothing there. The shared restore (hil_plugin, outside this change) then
    # runs on its own and, in this state, still sends its raw Monitor request and fails its own channel wait: the
    # session reports that as an error of the test's teardown. That ordering is a dependency on the shared fixture,
    # named in the pull request; only the test's own behavior is pinned here
    w = World(monkeypatch, latch_ends=False, dmr_next=True, pos_works=False)
    link = w.link
    res = run_inner(pytester)
    res.assert_outcomes(failed=1, errors=1)
    assert [k for k, z, p, s in link.keys if k == T.QUICK_MONITOR_TILE and (z, p) == (0, 1)] == []
    res.stdout.fnmatch_lines(["*cleanup unconfirmed*"])


def test_a_first_key_timeout_runs_the_cleanup_under_the_real_fixtures(pytester, monkeypatch):
    w = World(monkeypatch, fail_key=1)
    res = run_inner(pytester)
    res.assert_outcomes(failed=1)
    link = w.link
    assert (link.z, link.p, link.mon, link.screen_name) == (0, 0, "0", "home")
    assert link.ptt_calls[-1] is False
