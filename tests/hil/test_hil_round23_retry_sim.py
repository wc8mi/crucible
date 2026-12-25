# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 23: one bound through every exchange of a request. A BUSY retransmission renews an aged hold in the port's own
admission, after request() returned its first admission, so the request's bounds stay in force through the whole loop
(identity read, take, watch fallback, the frame itself), and the frame is judged once more after that work. Fake wire,
fake clock, the real Radio, DebugLink and admitted port."""
import pytest
import rfoundry_debug as D
from test_hil_round18_sim import _candidate
from test_hil_round7_sim import ports, secured_radio
from test_hil_wait_link_deadline_sim import clock, dead
from test_mic_gain import wait_link

LINK_VIEW = bytes([D.VIEW_SECTIONS.index("link")])


def _aged(radio, clock, ahead=0.01):
    """The clock just short of the hold's refresh age, so a renewal falls due during the request"""
    clock.now = radio.link._hold_t + radio.link.HOLD_REFRESH_S - ahead


def test_busy_mic_ping_crosses_hold_age_before_retry(ports, clock):
    radio, port = secured_radio(ports)
    _aged(radio, clock)
    deadline = clock.now + 0.10
    sent = []

    def record(port, cmd, payload):
        sent.append((cmd, payload.hex(), round(clock.now - deadline, 3)))
        if cmd == D.PING and len(sent) == 1:
            port.answers[cmd] = [D.ST_BUSY]
        elif cmd == D.INFO_CHIP:
            clock.now = deadline + 0.01

    port.on_write = record
    with pytest.raises(AssertionError):
        wait_link(radio, timeout=0.10)
    assert not [e for e in sent if e[2] >= 0 and e[0] != D.INFO_CHIP and e[:2] != (D.LINK_HOLD, "00")], sent


def test_busy_reconnect_splash_crosses_hold_age_before_retry(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=0)
    deadline = clock.now + 20.1
    sent, looks = [], 0

    def record(port, cmd, payload):
        nonlocal looks
        sent.append((cmd, payload.hex(), round(clock.now - deadline, 3)))
        if cmd == D.GET_VIEW and payload == LINK_VIEW:
            looks += 1
            if looks == 1:
                clock.now += 19.79
            if looks == 2:
                port.answers[cmd] = [D.ST_BUSY]
            if looks == 3:
                port.draws = 1
        elif cmd == D.INFO_CHIP and looks == 2:
            clock.now = deadline + 0.01

    candidate.on_write = record
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=20.1)
    assert not [e for e in sent if e[2] >= 0 and (e[0] == D.GET_VIEW or e[:2] == (D.LINK_HOLD, "01"))], sent


# where the deadline falls: in the BUSY pause itself, during the renewal's identity read, or during its take
@pytest.mark.parametrize("cross", ["pause", "identity", "take"])
@pytest.mark.parametrize("how", ["late_answer", "no_answer"])
def test_every_crossing_during_renewal_sends_nothing_past_the_bound(ports, clock, cross, how):
    radio, port = secured_radio(ports)
    _aged(radio, clock, ahead=0.005)
    deadline = clock.now + 0.05
    sent = []
    pings = 0

    def record(port, cmd, payload):
        nonlocal pings
        sent.append((cmd, payload.hex(), clock.now - deadline))
        if cmd == D.PING:
            pings += 1
            if pings == 1:
                port.answers[cmd] = [D.ST_BUSY]
                if cross == "pause":
                    clock.now = deadline - 0.001       # the 30 ms BUSY pause carries the clock over
        crossing = (cross == "identity" and cmd == D.INFO_CHIP) or (cross == "take" and cmd == D.LINK_HOLD)
        if crossing and not any(e[0] == cmd and e is not sent[-1] for e in sent):
            clock.now = deadline + 0.01
            if how == "no_answer":
                port.answers[cmd] = []

    port.on_write = record
    before = (radio.link.hold_until, radio.link.hold_retry_until, radio.link._hold_asked, radio.link._until)
    with pytest.raises(D.DebugLinkError):
        radio.link.ping(until=deadline)
    late_requests = [e for e in sent if e[2] >= 0 and e[0] == D.PING]
    assert not late_requests, sent
    if cross != "pause":
        late_hold = [e for e in sent if e[2] >= 0 and e[0] == D.LINK_HOLD and e[1].startswith("01")]
        assert not late_hold, sent
    assert (radio.link.hold_until, radio.link.hold_retry_until, radio.link._hold_asked, radio.link._until) == before


def test_renewal_finishing_too_late_for_the_original_frame_sends_no_frame(ports, clock):
    """The first exchange itself: an aged hold is renewed by the port and the take answer comes back after the bound"""
    radio, port = secured_radio(ports)
    _aged(radio, clock, ahead=-0.001)       # already aged: the first frame needs a renewal
    deadline = clock.now + 0.05
    sent = []

    def record(port, cmd, payload):
        sent.append((cmd, payload.hex(), clock.now - deadline))
        if cmd == D.LINK_HOLD and payload[:1] == b"\x01":
            clock.now = deadline + 0.01         # the take is answered OK, but too late for the ping

    port.on_write = record
    with pytest.raises(D.DebugLinkError):
        radio.link.ping(until=deadline)
    assert not [e for e in sent if e[0] == D.PING], sent
    assert radio.link._until is None


def test_late_check_does_not_stop_cleanup_handback(ports, clock):
    """A handback after the bound is cleanup of a hold already taken, never new work"""
    radio, port = secured_radio(ports)
    deadline = clock.now + 0.05
    radio.link.exchange_until = radio.link.retry_until = deadline
    clock.now = deadline + 1
    sent = []
    port.on_write = lambda port, cmd, payload: sent.append((cmd, payload.hex()))
    radio.link.hold(False)
    assert (D.LINK_HOLD, "00") in sent[:3] or any(e[0] == D.LINK_HOLD for e in sent)
    assert radio.link._until is None
    radio.link.exchange_until = radio.link.retry_until = None


# near-bound positive controls: the same traces inside the bound go through
@pytest.mark.parametrize("busy", [False, True])
def test_renewal_just_inside_the_bound_sends_the_frame(ports, clock, busy):
    radio, port = secured_radio(ports)
    _aged(radio, clock, ahead=0.005 if busy else -0.001)    # busy: the renewal falls due in the BUSY pause
    deadline = clock.now + 0.2
    sent = []

    def record(port, cmd, payload):
        sent.append((cmd, clock.now))
        if busy and cmd == D.PING and sum(e[0] == D.PING for e in sent) == 1:
            port.answers[cmd] = [D.ST_BUSY]

    port.on_write = record
    assert radio.link.ping(until=deadline) >= 0
    assert all(t < deadline for _, t in sent)
    assert [c for c, _ in sent].count(D.PING) == 1 + busy
    assert D.LINK_HOLD in [c for c, _ in sent]


def test_unbounded_request_renews_and_sends_as_before(ports, clock):
    radio, port = secured_radio(ports)
    clock.now += radio.link.HOLD_REFRESH_S + 5
    sent = []
    port.on_write = lambda port, cmd, payload: (sent.append(cmd), setattr(clock, "now", clock.now + 3))
    radio.link.ping()
    assert D.LINK_HOLD in sent and sent[-1] == D.PING
    assert radio.link._until is None and radio.link.hold_until is None


def test_state_restored_when_admission_raises(ports, clock):
    radio, port = secured_radio(ports)
    radio.link.hold_until = owner = clock.now + 100
    clock.now += radio.link.HOLD_REFRESH_S + 1
    port.on_write = lambda port, cmd, payload: (_ for _ in ()).throw(OSError("gone"))
    with pytest.raises(Exception):
        radio.link.ping(until=clock.now + 0.05)
    assert radio.link.hold_until == owner and radio.link.hold_retry_until is None
    assert radio.link._until is None
