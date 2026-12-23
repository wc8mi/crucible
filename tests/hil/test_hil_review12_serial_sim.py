# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 12's findings 3 and 5 on #594, over the admission sim's strict serial stand-in (test_hil_admission_sim: its
autouse fixtures patch the serial port, so these are apart from test_hil_review12_sim.py):
3. A local serial link is recognized through the admission wrapper.
5. A gated link's ordinary writes are whole, valid frames; raw bytes only through the constrained diagnostic mode."""
import os

import pytest

import rfoundry_debug as D
from test_hil_admission_sim import Strict, radio as admitted_radio, end, strict, clock, wired  # noqa: F401

HERE = os.path.dirname(os.path.abspath(__file__))


def test_local_serial_recognizes_the_wrapped_device_and_writes_through_the_wrapper(strict, monkeypatch):    # noqa: F811
    monkeypatch.setattr(D.serial, "Serial", Strict)
    g, r = admitted_radio()
    s = r.link.local_serial()
    assert s is r.link.s and isinstance(s, D._AdmittedPort)
    with pytest.raises(D.DebugLinkError):
        s.write(b"\x55")                        # still judged: not one frame, no diagnostic mode
    end(g)


def test_local_serial_is_none_for_a_url_a_udp_link_and_a_stand_in(strict):    # noqa: F811
    g, r = admitted_radio()                     # the stand-in is not a serial.Serial
    assert r.link.local_serial() is None
    end(g)


def test_the_noise_test_uses_the_predicate_and_the_diagnostic_mode():
    text = open(os.path.join(HERE, "test_ptt_host_traffic.py")).read()
    body = text[text.index("def test_line_noise_no_ptt"):]
    assert "isinstance(s, serial.Serial)" not in body and "local_serial" in body and "diagnostic_raw" in body


# ── 5. complete frames, and a constrained diagnostic mode ──────────────────────────────────────────────────────────

def test_a_partial_frame_is_not_admitted_on_a_gated_link(strict):          # noqa: F811
    g, r = admitted_radio()
    whole = D.frame(D.PING, 9, b"")
    for part in (whole[:4], whole[3:], whole + b"\x00", b"\x00" + whole, b"", b"\xa5"):
        with pytest.raises(D.DebugLinkError):
            r.link.s.write(part)
    assert getattr(strict[0], "raw", []) == []
    end(g)


def test_one_whole_frame_still_goes_out(strict):          # noqa: F811
    g, r = admitted_radio()
    r.link.ping()
    end(g)


@pytest.fixture
def serial_standin(monkeypatch):
    monkeypatch.setattr(D.serial, "Serial", Strict)


def test_the_diagnostic_mode_is_explicit_bounded_and_ends_with_its_block(strict, serial_standin):          # noqa: F811
    g, r = admitted_radio()
    s = strict[0]
    with r.link.diagnostic_raw(6):
        r.link.s.write(b"\x55\x55\x55\x55")
        r.link.s.write(b"\x55\x55")
        with pytest.raises(D.DebugLinkError, match="budget"):
            r.link.s.write(b"\x55")             # the budget is spent
    assert s.raw == [b"\x55" * 4, b"\x55" * 2]
    with pytest.raises(D.DebugLinkError, match="exactly one complete frame"):
        r.link.s.write(b"\x55")
    end(g)


@pytest.mark.parametrize("data", [bytes([D.SOF1]), b"\x55" + bytes([D.SOF1]), bytes([D.SOF1, D.SOF2]),
                                   D.frame(D.PING, 3, b"")[:5]])
def test_a_diagnostic_write_can_never_begin_or_continue_a_frame(strict, serial_standin, data):          # noqa: F811
    g, r = admitted_radio()
    with r.link.diagnostic_raw(64):
        with pytest.raises(D.DebugLinkError):
            r.link.s.write(data)
    assert getattr(strict[0], "raw", []) == []
    end(g)


@pytest.mark.parametrize("budget", [0, -1, D.DebugLink.DIAG_RAW_MAX + 1, None, 1.5])
def test_the_budget_is_bounded(strict, serial_standin, budget):          # noqa: F811
    g, r = admitted_radio()
    with pytest.raises(D.DebugLinkError, match="budget"):
        with r.link.diagnostic_raw(budget):
            pass
    end(g)


def test_diagnostic_raw_is_for_local_serial_only(strict):          # noqa: F811
    g, r = admitted_radio()                     # a stand-in port is not the local device
    with pytest.raises(D.DebugLinkError, match="local serial"):
        with r.link.diagnostic_raw(8):
            pass
    end(g)


def test_diagnostic_raw_needs_a_secured_link_with_the_block(strict, serial_standin):          # noqa: F811
    g, r = admitted_radio()
    r.link.secure(False)
    with pytest.raises(D.DebugLinkError):
        with r.link.diagnostic_raw(8):
            pass
    end(g)


def test_an_ungated_link_takes_no_diagnostic_mode():
    with pytest.raises(D.DebugLinkError, match="gated"):
        with D.DebugLink.diagnostic_raw(type("L", (), {"gated": False})(), 8):
            pass
