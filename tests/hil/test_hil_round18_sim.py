# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""#594 round 18, on a fake clock and fake transports (nothing waits, nothing is sent over a real port or the air):
1. Radio.reconnect keeps to its attempt and its caller's deadline: the first-draw wait ends at the earlier of the two with
   no sleep past it, no look is made after it, the chip's UID read at or past it starts no hold, and a candidate whose
   splash never drew by then is closed, not installed. A candidate that drew in time still installs.
2. The standalone debug CLI names what its own command sends over the air (a detour's run, return and status, the DMRIP
   status), as a HIL run names its own; nothing else it sends over the air is admitted (items still judged, key and
   extend refused)."""
import struct

import pytest

import rfoundry_debug as debug
from rfoundry_debug import INFO_CHIP, LINK_HOLD, PTT
from test_hil_round7_sim import RadioPort, ports, secured_radio  # noqa: F401  (ports: the fixture)
from test_hil_wait_link_deadline_sim import clock, dead  # noqa: F401  (clock: the fixture)


def _candidate(ports, draws=0):
    c = RadioPort()
    c.limit = ("block", 0)
    c.draws = draws
    ports.queue.append(c)
    return c


@pytest.mark.parametrize("timeout", [3.0, 1.0, 0.5])
def test_a_stuck_splash_ends_at_the_attempt_bound_and_is_not_installed(ports, clock, timeout):
    radio, original = secured_radio(ports)
    dead(radio, original)
    c = _candidate(ports)
    start = clock.now
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=timeout, deadline=start + 20.0)
    assert clock.now - start <= timeout + 1e-6, clock.now - start
    assert radio.link.s._port is not c
    assert PTT not in c.cmds()


def test_the_splash_sleep_is_clipped_at_the_overall_deadline(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    c = _candidate(ports)
    start = clock.now
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=3.0, deadline=start + 0.1)
    assert clock.now - start <= 0.1 + 1e-6, clock.now - start
    assert PTT not in c.cmds()
    assert max(clock.sleeps) <= 0.2


def test_no_look_is_made_once_the_bound_has_passed(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    c = _candidate(ports)
    looks = []
    base = c.on_write

    def count(port, cmd, payload):
        if cmd == debug.GET_VIEW:
            looks.append(clock.now)
        if base:
            base(port, cmd, payload)
    c.on_write = count
    start = clock.now
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1.0, deadline=start + 20.0)
    assert looks and all(t < start + 1.0 for t in looks), looks


def test_a_uid_reply_at_the_deadline_starts_no_hold(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    c = _candidate(ports)
    deadline = clock.now + 1.0

    def late_uid(port, cmd, payload):
        if cmd == INFO_CHIP:
            clock.now = deadline
    c.on_write = late_uid
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1.0, deadline=deadline)
    assert PTT not in c.cmds()
    assert LINK_HOLD not in c.cmds(), c.cmds()


def test_a_chip_confirmed_after_the_attempt_end_but_before_the_deadline_installs(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    c = _candidate(ports, draws=1)
    end = clock.now + 1.0

    def late_uid(port, cmd, payload):
        if cmd == INFO_CHIP:
            clock.now = end + 2.0
    c.on_write = late_uid
    radio.reconnect(timeout=1.0, deadline=end + 50.0)       # the caller's wait is larger: a confirmed chip is kept
    assert radio.link.s._port is c


def test_a_uid_reply_at_the_attempt_end_without_a_deadline_starts_no_hold(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    c = _candidate(ports, draws=1)
    end = clock.now + 1.0

    def late_uid(port, cmd, payload):
        if cmd == INFO_CHIP:
            clock.now = end
    c.on_write = late_uid
    with pytest.raises(AssertionError):
        radio.reconnect(timeout=1.0)
    assert LINK_HOLD not in c.cmds() and PTT not in c.cmds(), c.cmds()


def test_a_splash_that_drew_in_time_still_installs(ports, clock):
    radio, original = secured_radio(ports)
    dead(radio, original)
    c = _candidate(ports, draws=1)
    start = clock.now
    radio.reconnect(timeout=3.0, deadline=start + 20.0)
    assert radio.link.s._port is c
    assert clock.now - start < 3.0


# ── the standalone CLI over the air ──

@pytest.fixture
def air(monkeypatch):
    module = debug.dmrip_module()
    writes = []

    class FakePort:
        def __init__(self, spec, key):
            self.reply = b""

        @property
        def in_waiting(self):
            return len(self.reply)

        def write(self, data):
            writes.append(bytes(data))
            cmd = debug.scan_frames(data)[0][2]
            if cmd == debug.DETOUR:
                body = struct.pack("<BH", debug.ST_OK, 2)
            else:
                body = struct.pack("<B", debug.ST_OK) + struct.pack("<HBIIII", 0, 1, 0, 0, 0, 0)
            self.reply = debug.frame(cmd | 0x80, data[3], body)
            return len(data)

        def read(self, count):
            result, self.reply = self.reply[:count], self.reply[count:]
            return result

        def close(self):
            pass

    monkeypatch.setattr(module, "DmripPort", FakePort)
    monkeypatch.setattr(module, "load_key", lambda *args: b"")
    monkeypatch.setattr(module, "decode_detour_status", lambda r: {"phase": "idle", "failed_item": 0})
    return writes


def test_a_wait_only_detour_run_goes_out_over_the_air(air, capsys):
    assert debug.main(["--port", "dmrip:1234", "detour", "run", "2", "wait 100"]) == 0
    assert len(air) == 1, air


@pytest.mark.parametrize("argv", [["detour", "status"], ["detour", "return"], ["dmrip", "status"]])
def test_the_status_and_return_commands_go_out_over_the_air(air, argv):
    try:
        debug.main(["--port", "dmrip:1234"] + argv)
    except SystemExit:
        pass
    assert air, argv


@pytest.mark.parametrize("argv", [["detour", "run", "2", "radio power +1"], ["detour", "extend", "5"],
                                  ["dmrip", "key", "00" * 15 + "01"], ["reset"], ["radio", "channel", "1"]])
def test_other_writes_stay_refused_over_the_air(air, argv):
    try:
        debug.main(["--port", "dmrip:1234"] + argv)
    except SystemExit:
        pass
    assert air == [], (argv, air)
