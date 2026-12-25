# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""A serial port lost while the run's link is being opened (the shared start-up of the radio and radio_observer
fixtures): the real Radio and DebugLink over a fake port that fails like an unplugged cable. A plain run skips (bench),
a bring-up run fails, the port is closed, and the next healthy call opens the link. No hold is taken on a port that
fails the first ping; one the radio may still have is reported. Other errors are not caught, and neither is a port lost
after the start-up. No radio: these run anywhere."""
import pytest
from _pytest.outcomes import Failed, Skipped

import hil_plugin as H
import rfoundry_debug as D
import test_hil_observe_transport_sim as sim
from rfoundry_hil import skip
from test_hil_round7_sim import UID, RadioPort

wired = sim.wired       # the run's DebugLink settings and serial_for_url on the fake


def gone(kind):
    if kind == "termios":
        if H.termios is None:
            skip("no_hw", "this host has no termios")
        termios = H.termios
        return termios.error(6, "Device not configured")
    return OSError(6, "Device not configured")


class Failing(sim.FakeSerial):
    """Raises error at the first frame of command at (None: at any frame), from then on."""

    def __init__(self, at, error):
        super().__init__()
        self.at, self.error, self.lost = at, error, False

    def write(self, data):
        self.lost = self.lost or self.at is None or data[2] == self.at
        if self.lost:
            raise self.error
        super().write(data)


class Config(sim.Config):
    def __init__(self, bringup=None):
        super().__init__()
        self.bringup = bringup

    def getoption(self, name, default=None):
        return self.bringup if name == "--bringup" else super().getoption(name, default)


def failing_ports(monkeypatch, at, error):
    ports = []

    def serial_for_url(url, baud, timeout=None):
        ports.append(Failing(at, error))
        return ports[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)
    return ports


# where the port is lost, and the fixtures that get there: the observer takes no hold
LOSSES = [(True, None), (True, D.PING), (False, None), (False, D.PING), (False, D.LINK_HOLD)]


@pytest.mark.parametrize("kind", ["oserror", "termios"])
@pytest.mark.parametrize("bringup", [None, "records"])
@pytest.mark.parametrize("observe,at", LOSSES)
def test_a_lost_port_at_start_up_is_no_radio_and_the_next_call_works(wired, monkeypatch, observe, at, bringup, kind):
    cfg = Config(bringup)
    healthy = D.serial.serial_for_url
    ports = failing_ports(monkeypatch, at, gone(kind))
    with pytest.raises(Failed if bringup else Skipped, match="bring-up: " if bringup else "bench"):
        H._radio_object(cfg, observe=observe)
    assert ports and all(p.lost and p.closed for p in ports)
    assert getattr(cfg, "_rfoundry_radio", None) is None

    monkeypatch.setattr(D.serial, "serial_for_url", healthy)
    r = H._radio_object(cfg, observe=observe)
    r.ping()
    assert cfg._rfoundry_radio is r and len(wired) == 1 and not wired[0].closed
    r.close()
    assert wired[0].closed


@pytest.mark.parametrize("error", [ValueError("a test error"), AssertionError("a test error")])
@pytest.mark.parametrize("observe,at", LOSSES)
def test_another_error_at_start_up_is_raised_and_the_port_closed(wired, monkeypatch, observe, at, error):
    ports = failing_ports(monkeypatch, at, error)
    cfg = Config()
    with pytest.raises(type(error), match="a test error"):
        H._radio_object(cfg, observe=observe)
    assert ports and all(p.closed for p in ports)
    assert getattr(cfg, "_rfoundry_radio", None) is None


@pytest.mark.parametrize("observe", [True, False])
def test_a_port_lost_after_start_up_is_an_error(wired, observe):
    cfg = Config()
    r = H._radio_object(cfg, observe=observe)

    def lost(data):
        raise gone("oserror")
    wired[0].write = lost
    with pytest.raises(OSError):
        r.ping()
    with pytest.raises(OSError):
        H._radio_object(cfg, observe=observe).ping()      # the same link: nothing turns this into a skip
    try:
        r.close()
    except OSError:
        pass
    assert wired[0].closed


# ── the port lost around the hold with its link watch: the radio's side is simulated, so what it is left with is known ──

def radios(monkeypatch, *ports):
    """serial_for_url hands out ports in order: writers of this run, holding with the 120 s link watch"""
    left = iter(ports)
    monkeypatch.setattr(D.serial, "serial_for_url", lambda *args, **kwargs: next(left))
    monkeypatch.setattr(D.DebugLink, "hold_session", True)
    monkeypatch.setattr(D.DebugLink, "hold_watch_s", 120)


def lose(port, cmd, nth=1, took_effect=False):
    """port fails at the nth frame of command cmd and stays gone; took_effect: that take still reaches the radio"""
    seen = []

    def on_write(radio, got, payload):
        if got == cmd or len(seen) >= nth:
            seen.append(got)
        if len(seen) >= nth:
            radio.held = radio.held or took_effect
            raise OSError(6, "Device not configured")
    port.on_write = on_write
    return port


@pytest.mark.parametrize("bringup", [None, "records"])
def test_a_port_lost_at_the_first_ping_leaves_no_hold_behind(monkeypatch, bringup):
    lost, healthy = lose(RadioPort(), D.PING), RadioPort()
    radios(monkeypatch, lost, healthy)
    cfg = Config(bringup)
    with pytest.raises(Failed if bringup else Skipped, match="bring-up: " if bringup else "bench"):
        H._radio_object(cfg)
    assert lost.closed and not lost.held and not lost.frames(D.LINK_HOLD)
    assert not lost.frames(D.PTT) and not lost.limit_writes()
    assert H._end_session(cfg) is None
    r = H._radio_object(cfg)
    assert healthy.held, "the next writer holds its port"
    r.close()
    assert healthy.closed and not healthy.held


# the loss after the hold was asked for: during the take itself, and at the fixture's own ping
AFTER_HOLD = [(D.LINK_HOLD, 1, True), (D.PING, 2, False)]


@pytest.mark.parametrize("bringup", [None, "records"])
@pytest.mark.parametrize("cmd,nth,took", AFTER_HOLD)
def test_a_hold_left_behind_by_a_failed_start_up_is_reported(monkeypatch, bringup, cmd, nth, took):
    lost, healthy = lose(RadioPort(), cmd, nth, took), RadioPort()
    radios(monkeypatch, lost, healthy)
    cfg = Config(bringup)
    with pytest.raises(Failed if bringup else Skipped, match="not confirmed let go of") as outcome:
        H._radio_object(cfg)
    assert ("bring-up: " if bringup else "bench") in str(outcome.value)
    assert lost.closed and lost.held and not lost.frames(D.PTT) and not lost.limit_writes()
    assert "not confirmed let go of" in H._end_session(cfg)
    assert H._end_session(cfg) is None, "said once"

    cfg = Config(bringup)                   # the next session starts clean
    r = H._radio_object(cfg)
    r.ping()
    assert H._end_session(cfg) is None
    assert healthy.closed and not healthy.held


@pytest.mark.parametrize("uid,cleared", [(UID, True), ((9, 9, 9, 9), False)])
def test_only_the_same_chip_settles_a_hold_left_behind_in_the_same_run(monkeypatch, uid, cleared):
    lost, later = lose(RadioPort(), D.PING, 2), RadioPort(uid=uid)
    radios(monkeypatch, lost, later)
    cfg = Config()
    with pytest.raises(Skipped):
        H._radio_object(cfg)
    H._radio_object(cfg)
    left = H._end_session(cfg)
    assert later.closed and not later.held
    assert left is None if cleared else "not confirmed let go of" in left
