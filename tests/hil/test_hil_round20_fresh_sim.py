# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# The independent reviewer's five failing cases of round 19, kept as regressions.
import struct

import pytest

import rfoundry_debug as D
from test_hil_round18_sim import _candidate
from test_hil_round7_sim import ports, secured_radio
from test_hil_wait_link_deadline_sim import clock, dead


def test_no_uid_retry_after_attempt(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    uid, candidate.uid = candidate.uid, None
    start = clock.now
    reads = []

    def after_attempt(port, cmd, payload):
        if cmd == D.INFO_CHIP:
            reads.append(clock.now)
            if len(reads) == 1:
                clock.now = start + 1.1
            else:
                port.uid = uid

    candidate.on_write = after_attempt
    try:
        radio.reconnect(timeout=1, deadline=start + 5)
    except AssertionError:
        pass
    assert len(reads) == 1, reads
    assert candidate.closed and radio.link.s._port is original


def test_no_hold_retry_after_attempt(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    candidate.answers[D.LINK_HOLD] = [D.ST_BUSY]
    start = clock.now
    takes = []

    def after_attempt(port, cmd, payload):
        if cmd == D.LINK_HOLD and payload[:1] == b"\x01":
            takes.append(clock.now)
            if len(takes) == 1:
                clock.now = start + 1.1

    candidate.on_write = after_attempt
    try:
        radio.reconnect(timeout=1, deadline=start + 5)
    except AssertionError:
        pass
    assert len(takes) == 1, takes
    assert b"\x00" not in candidate.frames(D.LINK_HOLD)     # BUSY refused the take: nothing owed
    assert candidate.closed and radio.link.s._port is original


@pytest.mark.parametrize("draws", ["", "ui.draws=unknown\n"])
def test_draw_must_be_observed(ports, clock, draws):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=0)
    start = clock.now

    def omit_draw(port, cmd, payload):
        if cmd == D.GET_VIEW and payload == bytes([D.VIEW_SECTIONS.index("link")]):
            port.body_override[D.GET_VIEW] = struct.pack("<IB", 1, 0xFF) + draws.encode()
        elif cmd == D.GET_VIEW:
            port.body_override.pop(D.GET_VIEW, None)

    candidate.on_write = omit_draw
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + 2)
    assert candidate.closed and radio.link.s._port is original


def test_no_fallback_identity_read_after_caller_deadline(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    radio._watch_s = 5
    candidate = _candidate(ports, draws=1)
    candidate.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]
    start = clock.now
    frames = []

    def watch_refused_after_deadline(port, cmd, payload):
        frames.append((clock.now, cmd, payload))
        if cmd == D.LINK_HOLD and payload == b"\x01\x05\x00":
            clock.now = start + 0.3

    candidate.on_write = watch_refused_after_deadline
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + 0.2)
    # This firmware responds UNAVAILABLE before executing the watched hold.
    # No plain hold or its UID preflight is needed after the caller's deadline.
    late = [(cmd, payload) for at, cmd, payload in frames if at >= start + 0.2]
    assert late == [], late
