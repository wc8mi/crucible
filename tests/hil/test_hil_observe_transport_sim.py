# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The real Radio and DebugLink over a fake serial port, through the HIL fixtures' set-up and teardown: the frames that
reach the port. An observation-only run sends no LINK_HOLD (not the 120 s link watch at open, not the release at
close) and no write; the radio fixture's session still holds the port with its link watch, and a mix of the two in one
run keeps that. No radio: these run anywhere."""
import struct
import types

import pytest
from _pytest.outcomes import Skipped

import hil_plugin as H
import rfoundry_debug as D
import rfoundry_hil

PORT = "/dev/crucci-no-radio"
READ_ONLY = {D.PING, D.INFO_CHIP, D.VERSION, D.GET_VIEW}


class FakeSerial:
    """A port-like object that answers frames: LINK_HOLD and PING like the firmware, INFO_CHIP as unavailable."""

    def __init__(self, answers=None):
        self.sent, self.out, self.closed = [], bytearray(), False
        self.answers = answers or {}       # cmd -> a list of statuses, one per request (default OK)

    @property
    def in_waiting(self):
        return len(self.out)

    def write(self, data):
        cmd, seq = data[2], data[3]
        n = data[4] | (data[5] << 8)
        payload = bytes(data[6:6 + n])
        self.sent.append((cmd, payload))
        st = self.answers.get(cmd, [])
        status = st.pop(0) if st else (D.ST_UNAVAILABLE if cmd == D.INFO_CHIP else D.ST_OK)
        body = payload if cmd == D.PING else b""
        self.out += D.frame(cmd | 0x80, seq, bytes([status]) + body)

    def read(self, n=1):
        data, self.out = bytes(self.out[:n]), self.out[n:]
        return data

    def close(self):
        self.closed = True

    def cmds(self):
        return [c for c, _ in self.sent]


class Config:
    def __init__(self):
        self.pluginmanager = types.SimpleNamespace(get_plugin=lambda name: None)

    def getoption(self, name, default=None):
        return {"--radio-port": PORT, "--bringup": None}.get(name, default)


@pytest.fixture(autouse=True)
def wired(monkeypatch):
    monkeypatch.setattr(D.DebugLink, "hold_session", True)      # as rfoundry_hil sets it for every HIL run
    monkeypatch.setattr(D.DebugLink, "hold_watch_s", 120)
    assert rfoundry_hil.DebugLink is D.DebugLink
    monkeypatch.setattr(H.bringup_plugin, "remember_firmware", lambda config, radio: None)
    monkeypatch.setattr(H.Radio, "auto_lock_off", lambda self: False)       # the radio fixture's own settings writes
    monkeypatch.setattr(H.Radio, "language_english", lambda self: None)     # are covered in the fixture sim
    monkeypatch.setattr(H.Radio, "tx_gate", lambda self, on: True)
    monkeypatch.setattr(H.Radio, "tx_gate_end", lambda self: None)
    ports = []

    def serial_for_url(url, baud, timeout=None):
        ports.append(FakeSerial())
        return ports[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)
    return ports


def plain(fixture):
    return getattr(fixture, "__wrapped__", None) or fixture._get_wrapped_function()


def start(fixture, cfg):
    g = plain(fixture)(cfg)
    return g, next(g)


def end(g):
    with pytest.raises(StopIteration):
        next(g)


def test_the_observer_sends_no_hold_and_no_write_from_open_to_close(wired):
    cfg = Config()
    g, r = start(H.radio_observer, cfg)
    r.ping()
    r.version()    # a read the board check makes (the fake answers it empty)
    end(g)
    s = wired[0]
    assert D.LINK_HOLD not in s.cmds(), s.sent
    assert set(s.cmds()) <= READ_ONLY, s.sent
    assert s.closed and len(wired) == 1


def test_the_observer_does_not_hold_even_when_it_reads_late(wired):
    # request() re-sends a hold after 20 s only on a held link: an observer's link is never held
    cfg = Config()
    g, r = start(H.radio_observer, cfg)
    assert r.link._held is False
    r.link._hold_t = -1e9
    r.ping()
    end(g)
    assert D.LINK_HOLD not in wired[0].cmds()


def test_the_radio_session_still_holds_with_its_link_watch_and_lets_go(wired):
    cfg = Config()
    g, r = start(H.radio, cfg)
    s = wired[0]
    assert s.sent[0][0] == D.LINK_HOLD and s.sent[0][1] == bytes([1]) + struct.pack("<H", 120), s.sent
    assert r.link._held
    end(g)
    assert s.sent[-1] == (D.LINK_HOLD, bytes([0])) and s.closed, s.sent


def test_a_radio_session_after_the_observer_holds_once_and_lets_go_once(wired):
    cfg = Config()
    go, ro = start(H.radio_observer, cfg)
    assert D.LINK_HOLD not in wired[0].cmds()
    gr, rr = start(H.radio, cfg)
    assert ro is rr and len(wired) == 1
    holds = [p for c, p in wired[0].sent if c == D.LINK_HOLD]
    assert holds == [bytes([1]) + struct.pack("<H", 120)], holds
    end(gr)
    end(go)         # the observer's teardown after the radio's: nothing more to do
    holds = [p for c, p in wired[0].sent if c == D.LINK_HOLD]
    assert holds == [bytes([1]) + struct.pack("<H", 120), bytes([0])], holds
    assert len(wired) == 1


def test_a_radio_session_before_the_observer_keeps_its_hold_to_its_own_teardown(wired):
    cfg = Config()
    gr, rr = start(H.radio, cfg)
    go, ro = start(H.radio_observer, cfg)
    assert ro is rr
    ro.ping()
    end(go)         # the observer must not close a link the radio fixture owns
    assert not wired[0].closed and wired[0].cmds().count(D.LINK_HOLD) == 1
    end(gr)
    assert wired[0].sent[-1] == (D.LINK_HOLD, bytes([0])) and wired[0].closed


def test_an_observer_whose_ping_fails_closes_without_a_hold(wired, monkeypatch):
    ports = wired

    def serial_for_url(url, baud, timeout=None):
        ports.append(FakeSerial({D.PING: [D.ST_UNAVAILABLE]}))
        return ports[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)
    with pytest.raises(Skipped, match="doesn't answer"):
        start(H.radio_observer, Config())
    s = ports[0]
    assert s.closed and D.LINK_HOLD not in s.cmds(), s.sent


def test_a_failing_observation_test_leaves_no_write_behind(wired):
    cfg = Config()
    g, r = start(H.radio_observer, cfg)
    with pytest.raises(AssertionError):
        try:
            r.ping()
            assert False, "the observation failed"
        finally:
            pass
    end(g)          # teardown after the failure
    assert D.LINK_HOLD not in wired[0].cmds() and set(wired[0].cmds()) <= READ_ONLY


def test_reopening_an_observer_link_stays_without_a_hold(wired, monkeypatch):
    cfg = Config()
    g, r = start(H.radio_observer, cfg)
    r.link.close()
    link = D.DebugLink(PORT, timeout=1.5, hold=r._hold)
    link.close()
    assert [D.LINK_HOLD in s.cmds() for s in wired] == [False, False]
    end(g)


def test_a_reopened_radio_session_link_holds(wired):
    cfg = Config()
    gr, rr = start(H.radio, cfg)
    rr.link.close()
    link = D.DebugLink(PORT, timeout=1.5, hold=rr._hold)
    link.close()
    assert wired[1].sent[0][0] == D.LINK_HOLD
