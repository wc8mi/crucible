# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 22: a hold renewed by request admission is part of the request, so it starts no frame past the request's bound
(identity read, take, BUSY retry), with positive controls that renew inside the bound"""
import pytest
import rfoundry_debug as D
from test_hil_round18_sim import _candidate
from test_hil_round7_sim import ports, secured_radio
from test_hil_wait_link_deadline_sim import clock, dead
from test_mic_gain import wait_link

@pytest.mark.parametrize("late_at", [D.INFO_CHIP, D.LINK_HOLD])
def test_mic_wait_bounds_hold_renewal(ports, clock, late_at):
    radio, port = secured_radio(ports)
    clock.now += radio.link.HOLD_REFRESH_S + 1
    deadline = clock.now + 0.1
    sent = []
    def delay(port, cmd, payload):
        sent.append((cmd, payload.hex(), clock.now - deadline))
        if len([x for x in sent if x[0] == late_at]) == 1 and cmd == late_at:
            clock.now = deadline + 0.01
            if cmd == D.LINK_HOLD:
                port.answers[cmd] = [D.ST_BUSY]
    port.on_write = delay
    with pytest.raises(AssertionError):
        wait_link(radio, timeout=0.1)
    late = [(hex(cmd), payload, t) for cmd, payload, t in sent if t >= 0]
    assert not late, late
from test_hil_wait_link_deadline_sim import clock, dead

@pytest.mark.parametrize("separate_caller", [False, True])
def test_later_splash_probe_cannot_renew_hold_past_attempt(ports, clock, separate_caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=0)
    timeout = radio.link.HOLD_REFRESH_S + 2
    end = clock.now + timeout
    link = bytes([D.VIEW_SECTIONS.index("link")])
    sent = []
    def delay(port, cmd, payload):
        sent.append((cmd, payload.hex(), clock.now - end))
        if cmd == D.GET_VIEW and payload == link:
            clock.now = max(clock.now, end - 0.25)
        if cmd == D.INFO_CHIP and end - 0.1 < clock.now < end:
            clock.now = end + 0.01
    candidate.on_write = delay
    opts = {"deadline": end + 10} if separate_caller else {}
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=timeout, **opts)
    late_takes = [x for x in sent if x[0] == D.LINK_HOLD and x[1].startswith("01") and x[2] >= 0]
    assert not late_takes, sent

@pytest.mark.parametrize("busy", [False, True])
def test_mic_hold_renewal_inside_deadline_succeeds(ports, clock, busy):
    radio, port = secured_radio(ports)
    clock.now += radio.link.HOLD_REFRESH_S + 1
    end = clock.now + 0.1
    sent = []
    def mark(port, cmd, payload):
        sent.append((cmd, clock.now))
        if busy and cmd == D.LINK_HOLD and sum(x[0] == cmd for x in sent) == 1:
            port.answers[cmd] = [D.ST_BUSY]
    port.on_write = mark
    wait_link(radio, timeout=0.1)
    assert all(t < end for _, t in sent)
    assert [cmd for cmd, _ in sent].count(D.LINK_HOLD) == 1 + busy
    assert sent[-1][0] == D.PING
