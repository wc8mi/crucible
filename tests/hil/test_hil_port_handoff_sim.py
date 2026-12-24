# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The fixtures that leave the admitted debug link, run as written on fake ports: the PPP fixture's port handoff and
reacquisition, and the over-the-air debug link test's two refusals. No radio."""
import pytest
from _pytest.outcomes import Failed

import rfoundry_debug as D
import serial
import test_debuglink_dmrip as dmrip
import test_hil_fixture_observe_sim as fixtures
import test_ppp_link as ppp
from test_hil_round7_sim import RadioPort, ports, secured_radio  # noqa: F401


class Line:
    """The serial port as PPP gets it, once the debug link let go of it"""

    def __init__(self):
        self.closed, self.written = False, []

    def write(self, data):
        self.written.append(bytes(data))
        return len(data)

    def reset_input_buffer(self):
        pass

    def close(self):
        self.closed = True


class Peer:
    """A PppClient that sends one frame each way of its life, and fails where a test says"""
    fail = None

    def __init__(self, port):
        self.port, self.bad_frames = port, 0
        self.local_ip, self.peer_ip = "13.0.4.210", "12.0.4.210"

    def open(self):
        self.port.write(b"\x7eopen\x7e")
        if self.fail == "open":
            raise ppp.PppError("LCP did not open")
        if self.fail == "lost":
            raise OSError("the port went away")

    def close(self):
        self.port.write(b"\x7eterminate\x7e")
        if self.fail == "close":
            raise OSError("the port went away")
        return self.fail != "unanswered"


def rig(ports, monkeypatch, fail=None):
    radio, port = secured_radio(ports)
    line = Line()
    held_at_open = []

    def open_line(name, baud, timeout=None):
        held_at_open.append((port.closed, port.held))
        if fail == "serial":
            raise OSError("the port is busy")
        return line
    real = D.serial.serial_for_url
    opened = iter([True])

    def serial_for_url(name, baud, timeout=None):
        # the first open after the handoff is PPP's; the ones after it are the debug link's reacquisition
        if port.closed and next(opened, False):
            return open_line(name, baud, timeout)
        return real(name, baud, timeout)
    monkeypatch.setattr(serial, "serial_for_url", serial_for_url)
    monkeypatch.setattr(Peer, "fail", fail)
    monkeypatch.setattr(ppp, "PppClient", Peer)
    monkeypatch.setattr(radio, "features", lambda: {"NET_PPP"})
    monkeypatch.setattr(radio, "version", lambda *a, **k: {"board": "DM-36"})
    monkeypatch.setattr(radio, "view", lambda sections: {"dmr.own_id": "1234", "ppp.running": "0"})
    return radio, port, line, held_at_open


def reacquired(radio, port):
    """The radio is back on a new link that holds the port, its TX block confirmed, and answers"""
    assert port.closed
    assert radio.link.s._port is not port and radio.link._held
    assert radio.link.secured and radio.link._proof["txlim"] == "block"
    assert radio.ping() is not None


def test_ppp_gets_the_port_only_after_the_handback_and_the_radio_comes_back(ports, monkeypatch):
    radio, port, line, held_at_open = rig(ports, monkeypatch)
    fixture = fixtures.plain(ppp.ppp)(radio)
    assert next(fixture)["ppp"].port is line
    assert held_at_open == [(True, False)]        # the debug link closed and the hold let go of, then PPP's open
    assert line.written == [b"\x7eopen\x7e"] and not line.closed
    with pytest.raises(StopIteration):
        next(fixture)
    assert line.written[-1] == b"\x7eterminate\x7e" and line.closed
    reacquired(radio, port)


@pytest.mark.parametrize("fail,error", [("serial", OSError), ("open", Failed), ("lost", OSError), ("close", OSError),
                                        ("unanswered", AssertionError)])
def test_the_radio_is_reacquired_however_ppp_fails(ports, monkeypatch, fail, error):
    radio, port, line, _ = rig(ports, monkeypatch, fail)
    fixture = fixtures.plain(ppp.ppp)(radio)
    with pytest.raises(error):
        next(fixture)
        next(fixture)
    assert line.closed or fail == "serial"
    reacquired(radio, port)
    with radio.released():                      # and the next operation that takes the port can
        pass


def test_the_air_link_refuses_the_limit_itself_and_the_radio_refuses_the_uid(monkeypatch):
    """test_dmrip_over_the_air as written: the air link is a DebugLink on a fake port"""
    wires = []

    class Air(D.DebugLink):
        def __init__(self, spec, dmrip_key=None, **kw):
            wrong = dmrip_key == bytes(range(16)).hex()
            wire = RadioPort(answers={D.INFO_CHIP: [D.ST_REFUSED]})
            wires.append(wire)
            super().__init__("fake-air", s=wire, hold=False)
            self.air, self.wrong = True, wrong

        def ping(self, data=b"ping", **kw):
            if self.wrong:
                raise D.DebugLinkError("no answer")
            return data

        def version(self, **kw):
            return {"features": "DEBUGLINK_DMRIP"}

        def view_prefix(self, *a):
            return {"rx_hz": "146520000"}

    class Cable:
        answered = 0

        def chip(self):
            return {"uid": [1, 2, 3]}

        def dmrip_status(self):
            Cable.answered += 4
            return {"answered": Cable.answered}

    class Radio:
        link = Cable()

        def features(self):
            return {"DEBUGLINK_DMRIP"}

        def go_home(self):
            pass

        def find_channel(self, *a):
            pass

        def lowest_power(self):
            pass

        def core(self):
            return {"tx_hz": "146520000", "rx_hz": "146520000"}

        def view(self, sections):
            return {"dmrip.id": "1234", "dmrip.key": "uid"}

    class Config:
        def getoption(self, name):
            return "route"
    monkeypatch.setattr(dmrip, "DebugLink", Air)
    monkeypatch.setattr(dmrip, "rig", lambda config, name: 146.52)
    monkeypatch.setattr(D, "dmrip_module", lambda: type("M", (), {"kdf": staticmethod(lambda uid: bytes(16))}))
    dmrip.test_dmrip_over_the_air(Radio(), Config())
    assert [D.RADIO in w.cmds() for w in wires] == [False, False]       # the TX limit never left the host
    assert D.INFO_CHIP in wires[0].cmds()
