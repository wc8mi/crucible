# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The HIL fixtures (hil_plugin.py) around a test marked observe_only, with a fake Radio: from the start-up of the
radio_observer fixture, through the board check, to the teardown. For such a test no write reaches the radio (no auto
lock or language reset, no TX gate, no snapshot, restore or PTT release), and the radio fixture's own start-up and
restore are unchanged for every other test. No radio: these run anywhere."""
import glob
import os
import struct
import subprocess
import sys
import types

import pytest
from _pytest.outcomes import Skipped

import hil_plugin as H
import rfoundry_debug as D
import rfoundry_hil

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
# The board's observation test is found by its place and name, never by a radio's name here
BOARD_TEST = sorted(glob.glob(os.path.join(ROOT, "boards", "*", "hil", "test_*_p25_filter.py")))[0]
BOARD_ID = os.path.basename(os.path.dirname(os.path.dirname(BOARD_TEST)))
TEST_NAME = os.path.splitext(os.path.basename(BOARD_TEST))[0]


def plain(fixture):
    """The function under @pytest.fixture"""
    return getattr(fixture, "__wrapped__", None) or fixture._get_wrapped_function()


class FakeLink:
    air = False

    def __init__(self, radio):
        self.radio = radio

    def __getattr__(self, name):
        def call(*a, **k):
            self.radio.calls.append("link." + name)
        return call

    def ptt(self, on):
        self.radio.calls.append("link.ptt")

    def chip_reg(self, chip, reg):
        return 0x3048


class FakeRadio:
    """Every call is recorded; READS are the ones an observation may make."""
    READS = {"ping", "version", "view", "features", "close", "link.chip_reg"}
    made = []
    tx_limit_on = False             # an observer never sets the test TX limit: the session's end has nothing to clear

    def __init__(self, port=None, observe=False, board=None):
        self.calls, self.board, self.closed = [], board or BOARD_ID, False
        self.observe = observe
        self.link = FakeLink(self)
        FakeRadio.made.append(self)

    def _c(self, name, ret=None):
        self.calls.append(name)
        return ret

    def ping(self):
        return self._c("ping")

    def version(self):
        return self._c("version", {"board": self.board, "features": "P25"})

    def close(self):
        self.closed = True
        return self._c("close")

    def hold_session(self):
        return self._c("hold_session")

    def release_hold(self):
        return self._c("release_hold")

    def observing(self, on):
        pass

    def auto_lock_off(self):
        return self._c("auto_lock_off", False)

    def language_english(self):
        return self._c("language_english", None)

    tx_limit_supported = True

    def tx_gate(self, on, confirm=False):
        self.tx_limit_on = True
        return self._c("tx_gate", True)

    def grant(self):
        return self._c("grant")

    def tx_gate_end(self):
        self.tx_limit_on = False
        return self._c("tx_gate_end")

    def snapshot(self):
        return self._c("snapshot", {"vfo": "0"})

    def restore(self, snap):
        return self._c("restore")

    def writes(self):
        return [c for c in self.calls if c not in self.READS]


class FakeConfig:
    def __init__(self):
        self.pluginmanager = types.SimpleNamespace(get_plugin=lambda name: None)

    def getoption(self, name, default=None):
        return {"--radio-port": "/dev/crucci-no-radio", "--bringup": None}.get(name, default)


@pytest.fixture(autouse=True)
def fake_radio(monkeypatch):
    FakeRadio.made = []
    monkeypatch.setattr(H, "Radio", FakeRadio)
    monkeypatch.setattr(H.bringup_plugin, "remember_firmware", lambda config, radio: None)


def run(gen_fixture, *a):
    g = plain(gen_fixture)(*a)
    value = next(g)
    return g, value


def finish(g):
    with pytest.raises(StopIteration):
        next(g)


def request_for(path, observe, radio=None):
    marker = types.SimpleNamespace(name="observe_only") if observe else None
    node = types.SimpleNamespace(path=path, get_closest_marker=lambda n: marker if n == "observe_only" else None)
    names = ["radio_observer"] if observe else ["radio"]
    values = {"radio": radio, "radio_observer": radio}
    return types.SimpleNamespace(node=node, config=types.SimpleNamespace(), fixturenames=names, keywords={}, getfixturevalue=lambda n: values[n])


def test_observer_startup_to_teardown_writes_nothing():
    cfg = FakeConfig()
    g, r = run(H.observer_link, cfg)
    assert isinstance(r, FakeRadio) and r.calls == ["ping"] and r.observe
    finish(g)
    assert r.writes() == [] and r.closed, r.calls
    assert not any(c in r.calls for c in ("auto_lock_off", "language_english", "tx_gate", "tx_gate_end"))


def test_board_check_for_an_observe_only_test_reads_the_version_only():
    cfg = FakeConfig()
    g, r = run(H.observer_link, cfg)
    plain(H.board_only)(request_for(BOARD_TEST, True, r))
    assert r.writes() == [], r.calls
    finish(g)


def test_wrong_board_skips_without_a_write():
    cfg = FakeConfig()
    g, r = run(H.observer_link, cfg)
    r.board = "some-other-radio"
    with pytest.raises(Skipped, match="other_board"):
        plain(H.board_only)(request_for(BOARD_TEST, True, r))
    assert r.writes() == []
    finish(g)


def test_a_failing_or_skipping_observation_leaves_nothing_to_restore():
    # What the observation test does on a failure or a skip: the exception leaves the test, and the fixture side has
    # nothing to undo (restore_radio only wraps tests that take the radio fixture)
    cfg = FakeConfig()
    g, r = run(H.observer_link, cfg)
    req = request_for(BOARD_TEST, True, r)
    assert "radio" not in req.fixturenames
    plain(H.board_only)(req)
    gen = plain(H.restore_radio)(req)
    next(gen)
    finish(gen)         # passes through: no snapshot, no TX gate, no PTT release
    assert r.writes() == []
    finish(g)


def test_the_radio_fixture_still_does_its_start_up_and_restore_for_other_tests():
    cfg = FakeConfig()
    g, r = run(H.radio, cfg)
    # the PTT is released and the block confirmed, and the port granted, before anything else: the settings reset sends keys
    assert r.calls == ["ping", "hold_session", "link.ptt", "tx_gate", "grant", "auto_lock_off", "language_english", "grant"]
    finish(g)
    assert r.calls[-2:] == ["tx_gate_end", "close"]
    # and the per-test guard: gate, snapshot, PTT release, restore
    cfg2 = FakeConfig()
    g2, r2 = run(H.radio, cfg2)
    req = request_for("tests/hil/test_x.py", False, r2)
    req.fixturenames = ["radio"]
    r2.calls.clear()
    gen = plain(H.restore_radio)(req)
    next(gen)
    with pytest.raises(StopIteration):
        next(gen)
    # after the test: the PTT released and the block read back fresh, the port granted, and only then the restore
    assert r2.calls == ["tx_gate", "snapshot", "link.ptt", "tx_gate", "grant", "restore"], r2.calls


def test_the_two_fixtures_share_one_link_in_a_run():
    cfg = FakeConfig()
    go, ro = run(H.observer_link, cfg)
    gr, rr = run(H.radio, cfg)
    assert ro is rr and len(FakeRadio.made) == 1
    assert "auto_lock_off" in rr.calls      # the start-up work ran, for the tests that use the radio fixture
    finish(gr)
    finish(go)
    assert len(FakeRadio.made) == 1


def test_documented_invocation_selects_exactly_the_board_test():
    env = dict(os.environ, RFOUNDRY_PORT="/dev/crucci-no-radio", RFOUNDRY_HIL_RADIO_PORT="/dev/crucci-no-radio",
               RFOUNDRY_HIL_PORT="/dev/crucci-no-radio")
    out = subprocess.run([sys.executable, "-m", "pytest", "tests/hil", "-k", TEST_NAME, "--collect-only",
                          "-q", "--radio-port", "/dev/crucci-no-radio"], cwd=ROOT, env=env, capture_output=True,
                         text=True, timeout=120).stdout
    ids = [line for line in out.splitlines() if "::" in line]
    assert ids == [f"boards/{BOARD_ID}/hil/{TEST_NAME}.py::{TEST_NAME}"], out
    alone = subprocess.run([sys.executable, "-m", "pytest", BOARD_TEST, "--collect-only", "-q"], cwd=ROOT, env=env,
                           capture_output=True, text=True, timeout=120)
    assert alone.returncode != 0, "a standalone run imports without the plugin: the docs must not give it"


@pytest.mark.parametrize("error", [rfoundry_hil.DebugLinkError("busy", status=D.ST_BUSY),
                                   rfoundry_hil.DebugLinkError("no answer"), OSError("port gone"),
                                   struct.error("short reply"), {}], ids=["busy", "no-answer", "port-gone", "short", "no-board"])
def test_an_observe_only_board_check_that_cannot_read_the_version_skips_as_state(error):
    def version():
        if isinstance(error, BaseException):
            raise error
        return dict(error)
    g, r = run(H.observer_link, FakeConfig())
    r.version = version
    with pytest.raises(Skipped, match=r"\[state\]"):
        plain(H.board_only)(request_for(BOARD_TEST, True, r))
    assert r.writes() == [], r.calls
    finish(g)
