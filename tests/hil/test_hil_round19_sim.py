# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""#594 round 19: one bound, the earlier of the attempt's end and the caller's deadline, keeps a reconnect from starting
fresh work late: no new candidate, no UID retry, no hold request (nor its retry) and no install without a drawn splash. A
chip whose confirmation was already running when the attempt ended (before the caller's deadline) still installs, once its
first draw is seen. A fake clock over the real Radio and DebugLink, as in test_hil_wait_link_deadline_sim."""
import pytest

import rfoundry_debug as D
import rfoundry_hil as H
from rfoundry_debug import INFO_CHIP, PING, PTT
from test_hil_round18_sim import _candidate
from test_hil_round7_sim import ports, secured_radio  # noqa: F401
from test_hil_wait_link_deadline_sim import clock, dead  # noqa: F401


def _takes(candidate):
    return [p for p in candidate.frames(D.LINK_HOLD) if p.startswith(b"\x01")]


def test_late_matching_uid_still_requires_first_draw(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=0)
    start = clock.now

    def late_uid(port, cmd, payload):
        if cmd == INFO_CHIP:
            clock.now = start + 1.1
    candidate.on_write = late_uid
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + 10)
    assert candidate.closed and PTT not in candidate.cmds()
    assert radio.link is not None and radio.link.s._port is not candidate


def test_late_matching_uid_with_a_drawn_splash_installs(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    start = clock.now

    def late_uid(port, cmd, payload):
        if cmd == INFO_CHIP:
            clock.now = start + 1.1
    candidate.on_write = late_uid
    radio.reconnect(timeout=1, deadline=start + 10)
    assert radio.link.s._port is candidate


def test_late_uid_look_is_one_look_not_a_wait(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=0)
    start = clock.now
    looks = []

    def late_uid(port, cmd, payload):
        if cmd == INFO_CHIP:
            clock.now = start + 1.1
        if cmd == D.GET_VIEW:
            looks.append(clock.now)
    candidate.on_write = late_uid
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + 10)
    assert len(looks) >= 1 and clock.now <= start + 1.1 + 1e-6


@pytest.mark.parametrize("overall", [1, 10])
def test_no_second_candidate_after_bound(ports, clock, monkeypatch, overall):
    radio, original = secured_radio(ports)
    dead(radio, original)
    radio.pinned = False
    monkeypatch.setattr(H, "find_ports", lambda: ["fake-second"])
    first = _candidate(ports, draws=1)
    first.uid = (0x9999, 0x2222, 0x3333)
    second = _candidate(ports, draws=1)
    start = clock.now

    def late_foreign(port, cmd, payload):
        if cmd == INFO_CHIP:
            clock.now = start + 1.1
    first.on_write = late_foreign
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + overall)
    assert PING not in second.cmds(), second.cmds()
    assert INFO_CHIP not in second.cmds()


def test_a_second_candidate_in_time_is_still_tried(ports, clock, monkeypatch):
    radio, original = secured_radio(ports)
    dead(radio, original)
    radio.pinned = False
    monkeypatch.setattr(H, "find_ports", lambda: ["fake-second"])
    first = _candidate(ports, draws=1)
    first.uid = (0x9999, 0x2222, 0x3333)
    second = _candidate(ports, draws=1)
    radio.reconnect(timeout=5, deadline=clock.now + 10)
    assert radio.link.s._port is second


def test_time_gone_during_discovery_starts_no_candidate(ports, clock, monkeypatch):
    radio, original = secured_radio(ports)
    dead(radio, original)
    radio.pinned = False
    start = clock.now
    candidate = _candidate(ports, draws=1)

    def slow_discovery():
        clock.now = start + 2.0
        return ["fake-second"]
    monkeypatch.setattr(H, "find_ports", slow_discovery)
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + 10)
    assert PING not in candidate.cmds() and not ports.opened[1:], ports.opened


def test_uid_retry_does_not_start_after_overall_deadline(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    candidate.uid = None
    start = clock.now
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + 0.1)
    assert candidate.cmds().count(INFO_CHIP) == 1
    assert clock.now <= start + 0.1 + 1e-6


def test_uid_retry_with_time_left_is_still_made(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    real = candidate.uid
    candidate.uid = None
    reads = []

    def second_ask_answers(port, cmd, payload):
        if cmd == INFO_CHIP:
            reads.append(clock.now)
            if len(reads) == 1:
                candidate.uid = real
    candidate.on_write = second_ask_answers
    radio.reconnect(timeout=5, deadline=clock.now + 5)
    assert len(reads) >= 2 and radio.link.s._port is candidate


def test_hold_retry_does_not_start_after_overall_deadline(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    start = clock.now
    starts = []
    candidate.answers[D.LINK_HOLD] = [D.ST_BUSY]

    def slow_hold(port, cmd, payload):
        if cmd == D.LINK_HOLD and payload.startswith(b"\x01"):
            starts.append(clock.now)
            clock.now = start + 0.2
    candidate.on_write = slow_hold
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + 0.1)
    assert len(starts) == 1, starts


def test_hold_retry_with_time_left_is_still_made(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    candidate.answers[D.LINK_HOLD] = [D.ST_BUSY]
    radio.reconnect(timeout=5, deadline=clock.now + 5)
    assert len(_takes(candidate)) >= 2 and radio.link.s._port is candidate


def test_hold_does_not_start_after_its_fresh_uid_check_crosses_deadline(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    start = clock.now
    reads = []

    def hold_identity_crosses_deadline(port, cmd, payload):
        if cmd == INFO_CHIP:
            reads.append(clock.now)
            if len(reads) == 2:
                clock.now = start + 0.2
    candidate.on_write = hold_identity_crosses_deadline
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1, deadline=start + 0.1)
    assert _takes(candidate) == []


def test_a_hold_whose_identity_check_ends_in_time_is_taken(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    start = clock.now

    def inside(port, cmd, payload):
        if cmd == INFO_CHIP:
            clock.now = start + 0.05
    candidate.on_write = inside
    radio.reconnect(timeout=1, deadline=start + 0.5)
    assert len(_takes(candidate)) == 1 and radio.link.s._port is candidate
