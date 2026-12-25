# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""#594 round 17: the mic gain test's wait for the cable (wait_link) and Radio.reconnect keep to their deadlines, and a
confirmed reconnect ends the wait at once. A fake clock (sleep advances it, nothing really waits) over the real Radio and
DebugLink on the fake serial ports of test_hil_round7_sim, so the boundary times, the retries, the start-up splash and
the cleanup of a candidate are exact."""
import time

import pytest

from rfoundry_debug import GET_VIEW, PTT
from test_hil_round7_sim import RadioPort, ports, secured_radio  # noqa: F401  (ports: the fixture)
import test_mic_gain
from test_mic_gain import RECONNECT_TRY_S, wait_link


CLOCKS = []


class Clock:
    def __init__(self):
        self.now = 1000.0
        self.sleeps = []

    def monotonic(self):
        return self.now

    def sleep(self, s):
        self.sleeps.append(s)
        self.now += max(s, 0.0)


@pytest.fixture
def clock(ports, monkeypatch):
    c = Clock()
    CLOCKS.append(c)
    monkeypatch.setattr(time, "monotonic", c.monotonic)
    monkeypatch.setattr(time, "sleep", c.sleep)
    return c


def dead(radio, original):
    original.closed = True
    time.sleep(0)       # the fake sleep: the set-up's own sleeps are not the wait's
    CLOCKS[-1].sleeps.clear()


def spy_reconnect(radio, monkeypatch):
    calls = []
    real = radio.reconnect

    def spy(timeout=30.0, what="the restart", deadline=None):
        calls.append((time.monotonic(), timeout, deadline))
        return real(timeout=timeout, what=what, deadline=deadline)
    monkeypatch.setattr(radio, "reconnect", spy)
    return calls


@pytest.mark.parametrize("left", [0.9, 0.3, 0.001])
def test_a_confirmed_reconnect_near_the_deadline_returns_at_once(ports, clock, left):
    radio, original = secured_radio(ports)
    dead(radio, original)
    restored = RadioPort()
    restored.limit = ("block", 0)
    ports.queue.append(restored)
    t0 = clock.now
    fired = []

    def late(port, cmd, payload):
        if not fired:
            fired.append(1)
            clock.now = t0 + 10.0 - left            # the confirmation takes until just before the deadline
    restored.on_write = late

    wait_link(radio, timeout=10.0)

    assert radio.link.secured and radio.link.s._port is restored
    # The install transaction that was already running keeps its own short settle sleeps (0.15 s each, before the deadline
    # check could matter); wait_link adds none: no 1 s pause after the success, no 0.5 s one in reconnect.
    assert not {0.5, 1.0} & set(clock.sleeps), clock.sleeps


def test_no_time_means_no_attempt(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    opened = len(ports.opened)
    with pytest.raises(AssertionError, match="didn't answer"):
        wait_link(radio, timeout=0)
    assert len(ports.opened) == opened and clock.sleeps == []


@pytest.mark.parametrize("timeout", [0.3, 1.0, 3.0, 7.5, 180.0])
def test_unanswered_attempts_keep_to_the_overall_deadline_and_the_per_attempt_bound(ports, clock, monkeypatch, timeout):
    radio, original = secured_radio(ports)
    dead(radio, original)
    old = radio.link

    def no_port():
        raise OSError("the cable is out")
    ports.default = no_port
    calls = spy_reconnect(radio, monkeypatch)
    t0 = clock.now

    with pytest.raises(AssertionError, match="didn't answer"):
        wait_link(radio, timeout=timeout)

    assert clock.now <= t0 + timeout + 1e-6, (clock.now - t0, timeout)
    assert calls, "at least one look at the ports"
    for at, attempt, deadline in calls:
        assert 0 < attempt <= RECONNECT_TRY_S, calls
        assert attempt <= deadline - at + 1e-6 and deadline == t0 + timeout, calls
    if timeout >= 7.5:
        assert len(calls) > 1, "a failed look is retried while time is left"
    assert radio.link is old


def test_a_splash_that_never_ends_stops_at_the_deadline_and_installs_nothing(ports, clock, monkeypatch):
    radio, original = secured_radio(ports)
    dead(radio, original)
    old = radio.link
    stuck = RadioPort()
    stuck.draws = 0
    stuck.limit = ("block", 0)
    ports.queue.append(stuck)

    def no_port():
        raise OSError("the cable is out")
    ports.default = no_port             # after the stuck candidate, nothing else answers: every look is a failed one
    t0 = clock.now

    with pytest.raises(AssertionError, match="didn't answer"):
        wait_link(radio, timeout=5.0)

    assert clock.now <= t0 + 5.0 + 1e-6, clock.now - t0
    assert radio.link is old
    assert PTT not in stuck.cmds() and stuck.closed, stuck.sent


def test_the_splash_wait_without_a_deadline_ends_at_the_attempt_end_and_installs_nothing(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    old = radio.link
    slow = RadioPort()
    slow.draws = 0
    slow.limit = ("block", 0)
    ports.queue.append(slow)
    t0 = clock.now

    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1.0)

    assert clock.now - t0 <= 1.0 + 1e-6, clock.now - t0       # the attempt's end, no ten seconds more
    assert radio.link is old and PTT not in slow.cmds() and slow.closed


def test_the_install_is_not_started_after_the_deadline(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    old = radio.link
    late = RadioPort()
    late.limit = ("block", 0)
    ports.queue.append(late)
    deadline = clock.now + 2.0

    def slow_view(port, cmd, payload):
        if cmd == GET_VIEW:
            clock.now = deadline            # the first draw check is the last thing before the deadline
    late.on_write = slow_view

    with pytest.raises(AssertionError, match="did not come back"):
        radio.reconnect(timeout=30.0, deadline=deadline)

    assert radio.link is old and late.closed
    assert PTT not in late.cmds(), late.sent


def test_a_deadline_before_the_attempt_ends_ends_the_loop_there(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)

    def no_port():
        raise OSError("the cable is out")
    ports.default = no_port
    t0 = clock.now

    with pytest.raises(AssertionError, match="did not come back"):
        radio.reconnect(timeout=30.0, deadline=t0 + 1.2)

    assert clock.now <= t0 + 1.2 + 1e-6, clock.now - t0


def test_a_ping_that_answers_ends_the_wait_without_a_reconnect(ports, clock, monkeypatch):
    radio, _ = secured_radio(ports)
    clock.sleeps.clear()
    calls = spy_reconnect(radio, monkeypatch)
    wait_link(radio, timeout=5.0)
    assert calls == [] and clock.sleeps == []


def test_the_constant_is_the_documented_look(ports):
    assert test_mic_gain.RECONNECT_TRY_S == 3.0 and test_mic_gain.LINK_BACK_S == 180.0
