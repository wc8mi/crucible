# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""A BUSY answer never lets DebugLink.request start another frame past the bound of the work it belongs to (round 21):
wire-level, on a fake clock. Boundary controls: a retransmission inside the bound still goes out, and a normal call works."""
import pytest

import rfoundry_debug as D
from test_hil_round18_sim import _candidate
from test_hil_round7_sim import ports, secured_radio
from test_hil_wait_link_deadline_sim import clock, dead


@pytest.mark.parametrize("cmd", [D.PING, D.INFO_CHIP, D.GET_VIEW])
@pytest.mark.parametrize("separate_caller", [False, True])
def test_busy_reply_cannot_start_another_frame_past_bound(cmd, separate_caller, ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    start = clock.now
    boundary = start + 0.1
    link_view = bytes([D.VIEW_SECTIONS.index("link")])
    matched = []

    def busy_at_boundary(port, command, payload):
        if command != cmd or (cmd == D.GET_VIEW and payload != link_view):
            return
        matched.append(clock.now)
        if len(matched) == 1:
            port.answers[cmd] = [D.ST_BUSY]
            clock.now = boundary + 0.01

    candidate.on_write = busy_at_boundary
    kwargs = dict(timeout=1, deadline=boundary) if separate_caller else dict(timeout=0.1)
    with pytest.raises(AssertionError):
        radio.reconnect(**kwargs)
    assert len(matched) == 1, matched


@pytest.mark.parametrize("cmd", [D.PING, D.INFO_CHIP, D.GET_VIEW])
def test_later_caller_deadline_does_not_extend_attempt_for_busy_retries(cmd, ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    start = clock.now
    attempt_end = start + 0.1
    link_view = bytes([D.VIEW_SECTIONS.index("link")])
    matched = []

    def busy_at_boundary(port, command, payload):
        if command != cmd or (cmd == D.GET_VIEW and payload != link_view):
            return
        matched.append(clock.now)
        if len(matched) == 1:
            port.answers[cmd] = [D.ST_BUSY]
            clock.now = attempt_end + 0.01

    candidate.on_write = busy_at_boundary
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=0.1, deadline=start + 10)
    assert len(matched) == 1, matched


def test_mic_gain_wait_does_not_accept_response_to_late_retry(ports, clock):
    from test_mic_gain import wait_link

    radio, original = secured_radio(ports)
    deadline = clock.now + 0.1
    pings = []

    def busy_at_boundary(port, cmd, payload):
        if cmd == D.PING:
            pings.append(clock.now)
            if len(pings) == 1:
                port.answers[cmd] = [D.ST_BUSY]
                clock.now = deadline + 0.01

    original.on_write = busy_at_boundary
    with pytest.raises(AssertionError):
        wait_link(radio, timeout=0.1)
    assert len(pings) == 1, pings


@pytest.mark.parametrize("cmd", [D.PING, D.INFO_CHIP, D.GET_VIEW])
def test_busy_retry_inside_bound_still_goes_out(cmd, ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    link_view = bytes([D.VIEW_SECTIONS.index("link")])
    seen = []

    def busy_once(port, command, payload):
        if command != cmd or (cmd == D.GET_VIEW and payload != link_view):
            return
        seen.append(clock.now)
        if len(seen) == 1:
            port.answers[cmd] = [D.ST_BUSY]

    candidate.on_write = busy_once
    radio.reconnect(timeout=1)
    assert len(seen) >= 2, seen


def test_mic_gain_wait_normal_call_and_retry_inside_deadline(ports, clock):
    from test_mic_gain import wait_link

    radio, original = secured_radio(ports)
    pings = []

    def busy_once(port, cmd, payload):
        if cmd == D.PING:
            pings.append(clock.now)
            if len(pings) == 1:
                port.answers[cmd] = [D.ST_BUSY]

    original.on_write = busy_once
    wait_link(radio, timeout=5)
    assert len(pings) == 2, pings
