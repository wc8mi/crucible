# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""A serial port lost while the run's link is being opened (the shared start-up of the radio and radio_observer
fixtures): the real Radio and DebugLink over a fake port that fails like an unplugged cable. A plain run skips (bench),
a bring-up run fails, the port is closed, and the next healthy call opens the link. Other errors are not caught, and
neither is a port lost after the start-up. No radio: these run anywhere."""
import pytest
from _pytest.outcomes import Failed, Skipped

import hil_plugin as H
import rfoundry_debug as D
import test_hil_observe_transport_sim as sim
from rfoundry_hil import skip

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
