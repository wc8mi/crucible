# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 20: a reconnect has two bounds. NEW work (a candidate, a UID ask or pause, a hold retry, the plain take after a
refused watch, each with the identity read before it) starts before the earlier of the attempt's end and the caller's
deadline. COMPLETING a chip already confirmed by a reply in flight (its look, first take, install) may run to the caller's
deadline. A splash counts as drawn only when ui.draws is a positive number. Every case gives the attempt and the caller
distinct bounds, in both orders."""
import struct

import pytest

import rfoundry_debug as D
from test_hil_round18_sim import _candidate
from test_hil_round7_sim import ports, secured_radio
from test_hil_wait_link_deadline_sim import clock, dead

# (attempt timeout, caller deadline offset, which one is the earlier bound)
BOUNDS = [pytest.param(1, 5, id="attempt-first"), pytest.param(5, 1, id="caller-first")]


def _go(radio, timeout, caller, start):
    try:
        radio.reconnect(timeout=timeout, deadline=start + caller)
        return True
    except AssertionError:
        return False


@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_no_uid_retry_after_the_earlier_bound(ports, clock, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    uid, candidate.uid = candidate.uid, None
    start = clock.now
    reads = []

    def cb(port, cmd, payload):
        if cmd == D.INFO_CHIP:
            reads.append(clock.now)
            if len(reads) == 1:
                clock.now = start + 1.1
            else:
                port.uid = uid

    candidate.on_write = cb
    assert not _go(radio, timeout, caller, start)
    assert len(reads) == 1, reads
    assert candidate.closed and radio.link.s._port is original


@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_uid_retry_before_the_bound_is_made(ports, clock, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    uid, candidate.uid = candidate.uid, None
    start = clock.now
    reads = []

    def cb(port, cmd, payload):
        if cmd == D.INFO_CHIP:
            reads.append(clock.now)
            if len(reads) >= 2:
                port.uid = uid

    candidate.on_write = cb
    assert _go(radio, timeout, caller, start)
    assert radio.link.s._port is candidate and len(reads) >= 2


@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_no_hold_retry_after_the_earlier_bound_and_handback_stays(ports, clock, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    candidate.answers[D.LINK_HOLD] = [D.ST_BUSY]
    start = clock.now
    takes = []

    def cb(port, cmd, payload):
        if cmd == D.LINK_HOLD and payload[:1] == b"\x01":
            takes.append(clock.now)
            if len(takes) == 1:
                clock.now = start + 1.1

    candidate.on_write = cb
    assert not _go(radio, timeout, caller, start)
    assert len(takes) == 1, takes
    assert b"\x00" not in candidate.frames(D.LINK_HOLD)     # BUSY refused the take: nothing owed     # the uncertain take is handed back
    assert candidate.closed and radio.link.s._port is original


@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_hold_retry_before_the_bound_is_made(ports, clock, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    candidate.answers[D.LINK_HOLD] = [D.ST_BUSY]
    start = clock.now
    assert _go(radio, timeout, caller, start)
    assert radio.link.s._port is candidate


@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_no_fallback_identity_read_after_the_earlier_bound(ports, clock, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    radio._watch_s = 5
    candidate = _candidate(ports, draws=1)
    candidate.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]
    start = clock.now
    frames = []

    def cb(port, cmd, payload):
        frames.append((clock.now, cmd, payload))
        if cmd == D.LINK_HOLD and payload == b"\x01\x05\x00":
            clock.now = start + 1.1

    candidate.on_write = cb
    assert not _go(radio, timeout, caller, start)
    late = [(c, p) for at, c, p in frames if at >= start + 1.1]
    assert late == [], late
    assert candidate.closed and radio.link.s._port is original


@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_fallback_before_the_bound_takes_the_plain_hold(ports, clock, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    radio._watch_s = 5
    candidate = _candidate(ports, draws=1)
    candidate.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]
    start = clock.now
    assert _go(radio, timeout, caller, start)
    assert radio.link.s._port is candidate
    assert b"\x01" in candidate.frames(D.LINK_HOLD)


def test_fallback_after_a_late_first_take_is_new_work(ports, clock):
    """The first take of a candidate confirmed after the attempt's end is completion; the plain take after its refused
    watch is a new request, and the identity read before it too"""
    radio, original = secured_radio(ports)
    dead(radio, original)
    radio._watch_s = 5
    candidate = _candidate(ports, draws=1)
    candidate.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]
    start = clock.now
    frames = []

    def cb(port, cmd, payload):
        if cmd == D.INFO_CHIP and not any(c == D.INFO_CHIP for _, c, _ in frames):
            clock.now = start + 1.1             # the confirming UID arrives after the attempt's end
        frames.append((clock.now, cmd, payload))

    candidate.on_write = cb
    assert not _go(radio, 1, 5, start)
    assert b"\x01\x05\x00" in candidate.frames(D.LINK_HOLD)
    assert b"\x01" not in candidate.frames(D.LINK_HOLD)
    assert candidate.closed and radio.link.s._port is original


@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_a_confirmed_chip_completes_up_to_the_caller_bound_only(ports, clock, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    start = clock.now

    def cb(port, cmd, payload):
        if cmd == D.INFO_CHIP:
            clock.now = start + 1.1

    candidate.on_write = cb
    ok = _go(radio, timeout, caller, start)
    if caller > 1.1:                    # confirmed before the caller's deadline: the in-flight match is completed
        assert ok and radio.link.s._port is candidate
    else:                               # past it: closed, nothing held, nothing written
        assert not ok and candidate.closed and D.PTT not in candidate.cmds()
        assert not any(p[:1] == b"\x01" for p in candidate.frames(D.LINK_HOLD))


@pytest.mark.parametrize("draws", ["", "ui.draws=unknown\n", "ui.draws=-1\n", "ui.draws=0\n"])
@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_draw_must_be_observed(ports, clock, draws, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=0)
    start = clock.now

    def omit(port, cmd, payload):
        if cmd == D.GET_VIEW and payload == bytes([D.VIEW_SECTIONS.index("link")]):
            port.body_override[D.GET_VIEW] = struct.pack("<IB", 1, 0xFF) + draws.encode()
        elif cmd == D.GET_VIEW:
            port.body_override.pop(D.GET_VIEW, None)

    candidate.on_write = omit
    assert not _go(radio, timeout, caller, start)
    assert candidate.closed and radio.link.s._port is original
    assert D.PTT not in candidate.cmds()


def test_a_positive_draw_count_installs(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=7)
    assert _go(radio, 1, 5, clock.now)
    assert radio.link.s._port is candidate


@pytest.mark.parametrize("timeout,caller", BOUNDS)
def test_a_ping_in_flight_is_followed_by_its_first_uid_ask_up_to_the_caller_bound(ports, clock, timeout, caller):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    start = clock.now

    def cb(port, cmd, payload):
        if cmd == D.PING:
            clock.now = start + 1.1             # the ping answers after the attempt's end

    candidate.on_write = cb
    ok = _go(radio, timeout, caller, start)
    if caller > 1.1:
        assert ok and radio.link.s._port is candidate
    else:
        assert not ok and D.INFO_CHIP not in candidate.cmds() and radio.link.s._port is original
