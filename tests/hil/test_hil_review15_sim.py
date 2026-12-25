# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 15's findings on #594 (independent review of c6f7068e3), asserted over fakes: no radio, no network, no port.

1. A serial port that returns late is found by the recovery even when no UDP endpoint answers, the settings are
   restored once, the waits stay bounded and the radio's address is never touched. A switch with no return still fails.
2. The second test of a module whose fixture has the serial link, in a run where that module's setup came first,
   does not read the closed link: the cession is on record from the module's first setup to the end of the run."""
from types import SimpleNamespace

import pytest

import rfoundry_debug as D
import rfoundry_hil as H
from hil_session import ABSENT, BLOCKED, TxSession


# ── 1: late serial return ──────────────────────────────────────────────────────────────────────────────────────────

class Clock:
    """A radio on a virtual clock: the switch back is acknowledged late or not at all, UDP is silent after it"""

    def __init__(self, delay, fail_close=False, lost_ack=True):
        self.link = self
        self.delay = delay
        self.now = 0
        self.network = False
        self.return_at = None
        self.fail_close = fail_close
        self.lost_ack = lost_ack
        self.events = []

    def usb_network(self, on):
        self.events.append(("switch", on, self.now))
        self.network = on
        if not on:
            if self.delay is not None:
                self.return_at = self.now + self.delay
            if self.lost_ack:
                raise D.DebugLinkError("return acknowledgment lost")

    def close(self):
        if self.fail_close:
            raise OSError("close failed")

    def serial_back(self, seconds, what=""):
        self.events.append(("serial", seconds, self.now))
        if self.return_at is not None and self.return_at <= self.now + seconds:
            self.now = max(self.now, self.return_at)
            return True
        self.now += seconds
        return False

    def network_link_wait(self, ip, seconds, interval=0.5):
        self.events.append(("udp", ip, self.now))
        if self.network:
            return self
        self.now += seconds
        return None


def run(delay, **kw):
    radio = Clock(delay, **kw)
    restored = []
    err = None
    try:
        with H.network_session(radio, "192.168.10.1", 1, back_timeout=20, also=("12.0.0.7",), restore=restored.append):
            pass
    except AssertionError as e:
        err = str(e)
    return radio, restored, err


@pytest.mark.parametrize("delay", [0, 19, 20, 21, 25, 40, 55])
def test_a_late_serial_return_is_restored_once_when_udp_is_silent(delay):
    radio, restored, err = run(delay)
    assert err is None and len(restored) == 1, (delay, err, radio.events)
    assert [e for e in radio.events if e[0] == "switch" and e[1] is False] == [("switch", False, 0)], \
        "the switch back is sent once: the silent endpoints get nothing"


def test_a_serial_port_that_never_returns_still_fails_after_bounded_waits():
    radio, restored, err = run(None)
    assert restored == [] and err and "no verified endpoint" in err
    # one full wait, two rounds of two silent 10 s probes with a short look after each, one last look
    assert radio.now <= 20 + 2 * 2 * (10 + H.SERIAL_RECHECK) + H.SERIAL_RECHECK
    assert all(e[1] <= 20 for e in radio.events if e[0] == "serial")


def test_the_late_return_after_the_last_probe_is_found_before_failing():
    last = 20 + 2 * 2 * (10 + H.SERIAL_RECHECK)       # the final silent probe's own look has just been made
    radio, restored, err = run(last - 1)
    assert err is None and len(restored) == 1


def test_a_failing_cleanup_does_not_hide_the_return_or_repeat_the_restore():
    radio, restored, err = run(25, fail_close=True)
    assert err is None and len(restored) == 1


def test_no_recovery_step_changes_the_address():
    radio, _, _ = run(25)
    assert all(e[0] in ("switch", "serial", "udp") for e in radio.events)
    assert not hasattr(radio, "settings")


# ── 2: the cession of an isolated network module ───────────────────────────────────────────────────────────────────

class Radio:
    epoch = 0
    tx_limit_on = False
    link = None

    def close(self):
        pass

    def release_hold(self):
        pass

    def __init__(self):
        self.connected = True
        self.reads = 0

    def hold_session(self):
        assert self.connected

    def verify_protection(self):
        self.reads += 1
        return self.connected

    def verify_identity(self):
        if not self.connected:
            raise D.DebugLinkError("serial link is closed while USB is in network mode")


def session_of(radio):
    return TxSession(SimpleNamespace(_rfoundry_radio=radio))


def test_the_second_test_of_an_isolated_module_does_not_read_the_closed_link():
    radio = Radio()
    s = session_of(radio)
    s.require_confirmed(ceded="net_mod")                    # the first setup, before the writer is promoted
    s.promote(radio, lambda: None, shared=False)
    radio.connected = False                                 # the module's fixture took the serial link
    reads = radio.reads
    s.require_confirmed(ceded="net_mod")
    s.require_confirmed(ceded="net_mod")
    assert s.state == BLOCKED and radio.reads == reads


def test_the_next_module_confirms_again_and_fails_while_the_link_is_closed():
    radio = Radio()
    s = session_of(radio)
    s.require_confirmed(ceded="net_mod")
    s.promote(radio, lambda: None, shared=False)
    radio.connected = False
    with pytest.raises(BaseException):
        s.require_confirmed(ceded="other_net_mod")
    s2 = session_of(radio)
    assert s2.ceded is None


def test_an_ordinary_test_after_the_module_clears_the_cession_and_reads():
    radio = Radio()
    s = session_of(radio)
    s.require_confirmed(ceded="net_mod")
    s.promote(radio, lambda: None, shared=False)
    radio.connected = True                                  # the link came back
    s.require_confirmed()
    assert s.ceded is None and s.state == BLOCKED
    radio.connected = False
    with pytest.raises(BaseException):
        s.require_confirmed(ceded="net_mod")                # a new module claim over a closed link is read, not trusted


def test_a_failed_promotion_leaves_no_cession_to_a_later_unprotected_test():
    radio = Radio()
    s = session_of(radio)
    s.require_confirmed(ceded="net_mod")
    s.config._rfoundry_radio_started = True

    def broken():
        raise RuntimeError("start-up failed")
    with pytest.raises(RuntimeError):
        s.promote(radio, broken, shared=False)
    assert s.state == ABSENT


def test_the_end_of_the_run_clears_the_cession():
    radio = Radio()
    s = session_of(radio)
    s.require_confirmed(ceded="net_mod")
    assert s.ceded == "net_mod"
    s.end()
    assert s.ceded is None and s.state == ABSENT
