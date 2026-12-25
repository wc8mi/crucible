# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The run's single TX-protection owner (hil_session.TxSession) through every class of transition, with the real
fixtures in an inner pytest session over a fake debug link, the real Radio over a fake chip, and the real DebugLink over a
fake serial port. No radio: these run anywhere. Each test reads the state that is actually left (the radio's TX limit, the
PTT calls, the channel, the frames at the port), and each failure is injected persistently as well as once, then shown
to recover:

  - the transition table: an edge that is not in it raises, and the trail records every change;
  - a PTT that cannot be released keeps the block, skips the restore, and is never followed by a clear;
  - protection is confirmed before any fixture of any scope, module fixtures included, and a failure after the list was
    requested (a snapshot) is confirmed again before it propagates;
  - a failed later start keeps an earlier owner's writer, and a first one the radio cannot clear keeps its authority;
  - a changed transport (a restart, a reopened port) is confirmed again before the next test;
  - a candidate link is installed only when it is this radio; a hold the radio did not confirm let go of stops the
    port from going to another protocol; a raw handback's late answer is never the next hold's confirmation;
  - the VFO destination is verified before any restore step, also when the frequency already matches;
  - eligibility and promotion refer to one channel."""
import pytest

import hil_session as HS
import rfoundry_debug as D
import rfoundry_hil as H
import test_hil_cleanup_authority_sim as C
import test_hil_preflight_sim as S
from test_hil_cleanup_authority_sim import Link, fail_block, outcomes, world  # noqa: F401 (the world fixture)
from test_hil_observe_transport_sim import FakeSerial
from test_radio_reconnect import FakeLink as ChipLink
from test_radio_reconnect import bench  # noqa: F401 (the bench fixture)

pytest_plugins = ["pytester"]

MORE = '''
import os


@pytest.fixture(scope="module")
def probe(observer_link):
    """a module-scoped fixture: what the TX limit is when it is set up"""
    with open("probe.log", "a") as f:
        f.write(observer_link.core()["txlim"] + "\\n")
    return 1


def test_with_module_fixture(probe):
    pass


def test_blocked(radio_observer):
    assert radio_observer.core()["txlim"] == "block", radio_observer.core()["txlim"]


@pytest.mark.radio_tx
def test_tx_raises(radio):
    raise AssertionError("the test failed with the list in force")


@pytest.mark.radio_tx
def test_tx_skips(radio):
    pytest.skip("not today")


@pytest.mark.radio_preflight(check=eligible)
def test_clean_again(radio_preflighted):
    pass


@pytest.mark.radio_tx
@pytest.mark.radio_preflight(check=eligible)
def test_owned_tx(radio_preflighted):
    pass


def test_reboots(radio):
    """the radio restarted inside the test: a new link, and the limit (RAM only) is gone"""
    radio.epoch += 1
    radio.link.txlim = "off"
'''


class Link2(Link):
    """Link with the radio moving to another channel right after the read-only eligibility check read the link view"""

    def __init__(self, **kw):
        self.move_after_check = False
        super().__init__(**kw)

    def view(self, sections):
        out = super().view(sections)
        if self.move_after_check and self.read_only and "link" in sections:
            self.move_after_check = False
            self.p, self.dmr_next = 1, True         # FM to DMR between the checks
        return out


@pytest.fixture
def w(monkeypatch, world):  # noqa: F811
    monkeypatch.setattr(S, "FakeLink", Link2)
    monkeypatch.setattr(S, "INNER_TESTS", S.INNER_TESTS + C.EXTRA + MORE)
    return lambda **kw: S.world(monkeypatch, **kw)


def run(pytester, *names):
    res = S.run_inner(pytester, *names)
    return res


# ── the transition table ──────────────────────────────────────────────────────────────────────────────────────────

class _Cfg:
    pass


def test_a_transition_outside_the_table_raises_and_every_change_is_on_the_trail():
    s = HS.TxSession(_Cfg())
    with pytest.raises(AssertionError, match="not a transition"):
        s._go(HS.LISTED)
    assert s.state == HS.ABSENT and s.trail == []
    s._go(HS.BLOCKED, "promoted")
    s._go(HS.LISTED, "a transmitting test")
    s._go(HS.UNKNOWN, "x")
    assert [(a, b) for a, b, _ in s.trail] == [("absent", "blocked"), ("blocked", "listed"), ("listed", "unknown")]
    assert s.why == "x"
    s._go(HS.BLOCKED, "confirmed")
    assert s.why is None


class Chip:
    """The radio's side of a session as far as TxSession reads it"""

    def __init__(self, supported=True):
        self.epoch, self.fail_block, self.fail_ptt = 0, 0, 0
        self.calls, self.tx_limit_on, self.tx_limit_supported = [], True, supported
        self.link = self
        self.held = 0

    def hold_session(self):
        self.held += 1

    def ptt(self, on):
        self.calls.append("ptt")
        if self.fail_ptt:
            self.fail_ptt -= 1
            raise D.DebugLinkError("ptt lost")

    def tx_gate(self, may, confirm=False):
        self.calls.append("block" if not may else "list")
        if self.fail_block:
            self.fail_block -= 1
            raise D.DebugLinkError("block lost")
        return True


class Cfg:
    def __init__(self, radio):
        self._rfoundry_radio = radio


def session_with(chip, state=HS.BLOCKED):
    s = HS.session_of(Cfg(chip))
    s._go(HS.BLOCKED, "promoted")
    s.epoch = chip.epoch
    if state != HS.BLOCKED:
        s._go(state, "set up")
    return s


def test_a_changed_transport_is_confirmed_again_before_anything_runs():
    chip = Chip()
    s = session_with(chip)
    s.require_confirmed()
    assert chip.calls == []                     # nothing changed: nothing sent
    chip.epoch += 1                             # a restart, or a port that was reopened
    s.require_confirmed()
    assert chip.calls == ["ptt", "block"] and chip.held == 1 and s.state == HS.BLOCKED and s.epoch == 1


def test_a_changed_transport_that_cannot_be_confirmed_stops_every_test_until_it_is():
    chip = Chip()
    s = session_with(chip)
    chip.epoch += 1
    chip.fail_block = 99
    for _ in range(3):
        with pytest.raises(pytest.fail.Exception, match="TX protection is unknown"):
            s.require_confirmed()
        assert s.state == HS.UNKNOWN
    chip.fail_block = 0                         # the radio answers again
    s.require_confirmed()
    assert s.state == HS.BLOCKED and s.epoch == chip.epoch


@pytest.mark.parametrize("state", [HS.LISTED, HS.UNKNOWN])
def test_a_list_or_unknown_state_left_before_a_test_is_resolved_first(state):
    chip = Chip()
    s = session_with(chip, state)
    s.require_confirmed()
    assert chip.calls == ["ptt", "block"] and s.state == HS.BLOCKED


# ── a PTT that cannot be released: the block stays, nothing is restored, nothing clears it ───────────────────────

@pytest.mark.parametrize("test", ["test_moves_ordinary", "test_moves_owned", "test_tx", "test_owned_tx"])
def test_a_ptt_that_cannot_be_released_keeps_the_block_skips_the_restore_and_clears_nothing(pytester, w, test):
    link = w()
    link.fail["ptt"] = [None] + [OSError("gone")] * 999          # the start-up's release goes through; every one after fails
    res = run(pytester, test, "test_blocked")
    assert link.txlim == "block", link.tx_limits                  # the run ends with the block in force
    assert (False, ()) not in link.tx_limits                      # and no clear was ever sent
    assert link.tx_limits[-1] == (True, ())
    if test.startswith("test_moves"):
        assert link.p == 2                                        # the restore was not attempted on a key that may be down
    res.stdout.fnmatch_lines([f"*ERROR at teardown of {test}*"])
    res.stdout.fnmatch_lines(["*ERROR at setup of test_blocked*"])    # and nothing runs after it
    res.stdout.fnmatch_lines(["*TX state unresolved*PTT not confirmed released*"])
    assert res.ret != 0 and "restore was not attempted" in res.stdout.str()


def test_a_ptt_that_fails_and_then_recovers_goes_on_blocked_and_ends_cleared(pytester, w):
    link = w()
    link.fail["ptt"] = [None] + [OSError("lost")] * 3             # the end of the test (2 tries), then 1 of the next test's
    res = run(pytester, "test_moves_ordinary", "test_blocked")
    assert outcomes(res) == {"passed": 2, "errors": 1}            # only the test whose cleanup failed reports it
    assert link.txlim == "off" and link.ptt_calls[-1] is False


# ── protection before any fixture, and a failure after the list was requested ────────────────────────────────────

def test_a_module_fixture_does_not_run_under_a_list_a_failed_reblock_left(pytester, w):
    link = w()
    fail_block(link)                                              # the block after a transmitting test never lands
    res = run(pytester, "test_tx", "test_with_module_fixture")
    res.stdout.fnmatch_lines(["*ERROR at setup of test_with_module_fixture*"])
    assert not (pytester.path / "probe.log").exists()             # the module fixture never ran


def test_a_module_fixture_runs_once_the_block_is_confirmed_again(pytester, w):
    link = w()
    fail_block(link, times=1)
    res = run(pytester, "test_tx", "test_with_module_fixture")
    assert outcomes(res) == {"passed": 2}
    assert (pytester.path / "probe.log").read_text().split() == ["block"]


@pytest.mark.parametrize("persistent", [False, True], ids=["once", "persistent"])
def test_a_snapshot_that_fails_after_the_list_was_requested_blocks_again_before_the_error(pytester, w, persistent):
    link = w()
    seen = []

    def lose_the_view(l):
        if l.txlim == "list" and not seen:
            seen.append(1)
            raise D.DebugLinkError("the snapshot's view was lost")
    link.view_hook = lose_the_view
    if persistent:
        fail_block(link)                                          # and the radio does not take the block either
    res = run(pytester, "test_tx", "test_blocked")
    assert seen and "list" not in link.read_only_saw
    res.stdout.fnmatch_lines(["*ERROR at setup of test_tx*"])
    if persistent:
        res.stdout.fnmatch_lines(["*ERROR at setup of test_blocked*"])   # unconfirmed: nothing runs
        assert res.ret != 0
    else:
        # the list; the block again before the error; at the end a fresh block read back, then the clear
        assert link.tx_limits[-4:] == [(False, (146.52,)), (True, ()), (True, ()), (False, ())]
        assert outcomes(res).get("passed") == 1                        # test_blocked ran, under a confirmed block


@pytest.mark.parametrize("test", ["test_tx_raises", "test_tx_skips"])
def test_a_transmitting_test_that_raises_or_skips_is_blocked_again_confirmed(pytester, w, test):
    link = w()
    res = run(pytester, test, "test_blocked")
    assert link.tx_limits[-2:] == S.BLOCK_THEN_CLEAR and "list" not in link.read_only_saw
    assert outcomes(res).get("passed") == 1


@pytest.mark.parametrize("test", ["test_tx_raises", "test_tx_skips"])
def test_the_same_with_a_block_that_never_lands_stops_the_run_closed(pytester, w, test):
    link = w()
    fail_block(link)
    res = run(pytester, test, "test_blocked")
    res.stdout.fnmatch_lines(["*ERROR at setup of test_blocked*"])
    assert "list" not in link.read_only_saw


def test_the_gate_confirms_the_state_where_the_runs_hook_is_not_installed_too(pytester, w, monkeypatch):
    monkeypatch.setattr(S, "INNER_CONFTEST", S.INNER_CONFTEST.replace("from hil_plugin import pytest_runtest_setup", ""))
    link = w()
    fail_block(link)
    res = run(pytester, "test_tx", "test_moves_ordinary")
    res.stdout.fnmatch_lines(["*ERROR at setup of test_moves_ordinary*"])
    assert link.p == 0                                            # the test never ran under the transmit list


# ── a later start that fails keeps what an earlier owner holds ────────────────────────────────────────────────────

def _fail_block_from(link, after_clean_tests, exc=OSError, times=1):
    """tx_limit(block) fails from the nth blocking request on (the second preflight's confirmed block)"""
    orig, state = link.tx_limit, {"blocks": 0, "failed": 0}

    def tx_limit(block=False, mhz=()):
        if block:
            state["blocks"] += 1
            if state["blocks"] > after_clean_tests and state["failed"] < times:
                state["failed"] += 1
                raise exc("port gone")
        orig(block, mhz)
    link.tx_limit = tx_limit
    return state


def test_a_failed_later_preflight_keeps_the_existing_writer_and_its_confirmed_block(pytester, w):
    link = w()
    # blocks so far: test_clean's promotion's (1), its gate (1), the end of the test (1): the next is the second promotion's,
    # asked twice before it counts as failed (a lost reply is asked again once)
    _fail_block_from(link, 3, times=2)
    res = run(pytester, "test_clean", "test_clean_again", "test_blocked")
    assert outcomes(res) == {"passed": 2, "errors": 1}              # the failed start is reported, nothing else
    assert link.tx_limits.count((False, ())) == 1 and link.tx_limits[-1] == (False, ())   # the writer's one clear is the end's
    assert link.read_only_saw[-1] == "block"                        # test_blocked read the block: it was never given up


def test_a_failed_later_preflight_that_cannot_confirm_the_block_stops_the_run_closed(pytester, w):
    link = w()
    _fail_block_from(link, 3, times=99)
    res = run(pytester, "test_clean", "test_clean_again", "test_blocked")
    res.stdout.fnmatch_lines(["*ERROR at setup of test_clean_again*"])
    res.stdout.fnmatch_lines(["*ERROR at setup of test_blocked*"])      # unconfirmed: the failure stays active
    # the end cannot confirm the block either, so it clears nothing (PTT released and a fresh block come before any clear)
    assert link.txlim == "block" and (False, ()) not in link.tx_limits and res.ret != 0


def test_a_first_start_the_radio_cannot_clear_keeps_the_writers_authority_until_the_end(pytester, w):
    link = w(auto_lock="30", fail_key=1)
    orig, lost = link.tx_limit, []

    def tx_limit(block=False, mhz=()):
        if not block and not mhz and len(lost) < 2:
            lost.append(1)
            raise D.DebugLinkError("lost")
        orig(block, mhz)
    link.tx_limit = tx_limit
    res = run(pytester, "test_clean", "test_blocked")
    assert len(lost) == 2 and link.txlim == "off"                    # the end's clear went through as the writer it was
    assert outcomes(res) == {"passed": 1, "errors": 1}               # test_blocked ran: the writer confirmed the block first
    assert link.read_only_saw[-1] == "block"


# ── a changed transport ───────────────────────────────────────────────────────────────────────────────────────────

def test_a_restart_inside_a_test_is_blocked_again_before_the_next_one(pytester, w):
    link = w()
    res = run(pytester, "test_reboots", "test_blocked")
    assert outcomes(res) == {"passed": 2}
    assert link.tx_limits[-3:] == [(True, ()), (True, ()), (False, ())]


# ── a candidate link is this radio, or it is not installed ────────────────────────────────────────────────────────

def test_a_reopened_port_with_another_radios_chip_is_not_installed(bench):
    r = H.Radio("A")
    r.link.close()
    old, epoch = r.link, r.epoch
    bench.uids["A"] = (2, 0, 0)                  # the port name went to another radio while the port was away
    bench.opened, bench.closed = [], []
    with pytest.raises(D.DebugLinkError, match="another radio"):
        r.reacquire(3, 0, "PPP")
    assert r.link is old and r.epoch == epoch    # nothing installed
    assert len(bench.closed) >= 3                # every foreign candidate was closed


def test_a_foreign_chip_on_the_old_name_is_followed_to_this_radios_new_port(bench, monkeypatch):
    r = H.Radio("A")
    r.pinned = False
    r.link.close()
    bench.uids["A"] = (2, 0, 0)
    bench.uids["C"] = (1, 0, 0)
    monkeypatch.setattr(H, "find_ports", lambda: ["B", "C"])
    r.reacquire(2, 0, "PPP")
    assert r.port == "C" and r.link.port == "C" and r.epoch == 1


def test_a_foreign_chip_that_this_radio_cannot_be_found_behind_is_an_error_not_a_pass(bench, monkeypatch):
    r = H.Radio("A")
    r.pinned = False
    r.link.close()
    bench.uids["A"] = (2, 0, 0)
    monkeypatch.setattr(H, "find_ports", lambda: ["B"])
    monkeypatch.setattr(H.time, "monotonic", iter(range(0, 1000, 5)).__next__)
    with pytest.raises(D.DebugLinkError, match="did not come back"):
        r.reacquire(1, 0, "the port's release")


def test_released_does_not_ignore_a_radio_it_cannot_find_afterwards(bench, monkeypatch):
    r = H.Radio("A")
    r.pinned = False
    monkeypatch.setattr(H, "find_ports", lambda: [])
    with pytest.raises(D.DebugLinkError):
        with r.released():
            bench.uids["A"] = (2, 0, 0)          # the name is another radio's now, and ours is nowhere


def test_a_same_radio_reopened_is_installed_and_counted(bench):
    r = H.Radio("A")
    r.link.close()
    r.reacquire(2, 0, "PPP")
    assert r.epoch == 1 and r.link.port == "A"


class HeldLink(ChipLink):
    """a debug link whose hold the radio will not confirm let go of"""

    def close(self, strict=False):
        ChipLink.close(self)
        if strict:
            raise D.DebugLinkError("the hold was not confirmed let go of")


def test_released_does_not_hand_the_port_on_while_the_hold_is_unconfirmed(bench, monkeypatch):
    monkeypatch.setattr(H, "DebugLink", HeldLink)
    r = H.Radio("A")
    ran = []
    with pytest.raises(D.DebugLinkError, match="not confirmed let go"):
        with r.released():
            ran.append(1)
    assert ran == []                                # the next protocol never opened the port


# ── a hold's handback and its answers, on the real DebugLink ──────────────────────────────────────────────────────

def _link(answers=None):
    port = FakeSerial(answers=answers)
    link = D.DebugLink(s=port, hold_watch_s=0)
    link.want_hold()
    link.acquire()
    return port, link


def test_a_handback_the_radio_does_not_confirm_is_reported_not_dropped():
    port, link = _link()
    port.answers[D.LINK_HOLD] = [D.ST_BAD_ARG] * 9
    assert link.release() is False and link._hold_maybe
    with pytest.raises(D.DebugLinkError, match="not confirmed let go"):
        link.close(strict=True)
    assert port.closed and link.handback_unsettled          # closed anyway: the caller learns what is left
    port2, link2 = _link()
    link2.close(strict=True)                                # a confirmed handback is no error
    assert not link2.handback_unsettled and port2.closed


def test_a_late_answer_to_a_raw_handback_is_never_the_next_holds_confirmation():
    port, link = _link()
    port.answers[D.LINK_HOLD] = [D.ST_OK]                   # the radio answers the raw handback, which nobody reads
    link.s.write(D.frame(D.LINK_HOLD, (link.seq + 1) & 0xFF, bytes([0])))     # the next exchange would use this number
    port.answers[D.LINK_HOLD] = [D.ST_BUSY] * 9             # the next acquisition's own answer
    n = len(port.sent)
    with pytest.raises(D.DebugLinkError, match="not confirmed"):
        link.ping()
    assert D.PING not in port.cmds()[n:] and not link._held       # the BUSY stands: no request went out on a stale OK


def test_an_exchange_never_takes_the_sequence_number_of_a_raw_hold_frame():
    port, link = _link()
    taken = (link.seq + 1) & 0xFF
    link.s.write(D.frame(D.LINK_HOLD, taken, bytes([0])))
    link.acquire()
    assert link.seq != taken


# ── VFO destination, also when the frequency already matches ─────────────────────────────────────────────────────

def test_a_restore_on_another_vfo_with_the_same_frequency_changes_nothing(w):
    link = w(vfo="1")
    r = H.Radio("fake")
    snap = r.snapshot()
    link.vfo_index = "1"                                      # the same frequency on the other VFO
    steps = []
    r._step_to = lambda *a, **k: steps.append(a)
    with pytest.raises(AssertionError, match="cleanup unconfirmed"):
        r.restore(snap)
    assert steps == [] and link.vfo_sets == []


@pytest.mark.parametrize("test", ["test_vfo_same_freq_ordinary", "test_vfo_same_freq_owned"])
def test_the_inner_fixtures_report_a_vfo_that_changed_with_the_frequency_unchanged(pytester, w, monkeypatch, test):
    monkeypatch.setattr(S, "INNER_TESTS", S.INNER_TESTS + '''
def test_vfo_same_freq_ordinary(radio):
    radio.link.vfo_index = "1"


@pytest.mark.radio_preflight(check=lambda r: None)
def test_vfo_same_freq_owned(radio_preflighted):
    radio_preflighted.link.vfo_index = "1"
''')
    link = w(vfo="1")
    res = run(pytester, test)
    assert outcomes(res).get("errors") == 1 and link.vfo_sets == []
    res.stdout.fnmatch_lines(["*cleanup unconfirmed*"])


# ── eligibility and promotion refer to one channel ───────────────────────────────────────────────────────────────

def test_a_channel_that_changes_while_eligibility_is_read_never_promotes_the_writer(pytester, w):
    link = w()
    link.move_after_check = True
    res = run(pytester, "test_clean")
    res.assert_outcomes(skipped=1)
    res.stdout.fnmatch_lines(["*moved while it was checked*"])
    assert link.tx_limits == [] and link.attempts == [] and link.ptt_calls == []


# ── every transition class against every order, ending in a state the radio really has ──────────────────────────

def _lose_view_under_list(l):
    if l.txlim == "list":
        raise D.DebugLinkError("the view was lost")


FAIL = {
    "ptt-persistent": lambda link: link.fail.update(ptt=[OSError("always")] * 999),
    "reblock-persistent": lambda link: fail_block(link),
    "reblock-from-second-promotion": lambda link: _fail_block_from(link, 3, times=99),
    "snapshot-after-list": lambda link: setattr(link, "view_hook", _lose_view_under_list),
}
ORDER = [("test_tx", "test_blocked"), ("test_clean", "test_clean_again", "test_blocked"),
         ("test_owned_tx", "test_with_module_fixture", "test_blocked"),
         ("test_moves_ordinary", "test_with_module_fixture", "test_tx_raises"),
         ("test_reboots", "test_tx", "test_blocked"), ("test_tx_skips", "test_clean", "test_with_module_fixture")]


@pytest.mark.parametrize("failure", FAIL)
@pytest.mark.parametrize("names", ORDER, ids="-".join)
def test_no_failure_leaves_a_list_or_a_clear_behind_unreported(pytester, w, names, failure):
    link = w()
    FAIL[failure](link)
    res = run(pytester, *names)
    assert "list" not in link.read_only_saw, "a read-only test read the radio while it permitted autonomous traffic"
    probe = pytester.path / "probe.log"
    assert not probe.exists() or "list" not in probe.read_text()
    if failure == "ptt-persistent" and link.ptt_calls:
        assert (False, ()) not in link.tx_limits, "the block was cleared with the PTT unresolved"
        assert link.txlim in ("block", "off") and res.ret != 0
    if link.txlim == "list":
        # a block that cannot be read back is never followed by a clear, so a list may stay: only with the run failed
        # and reporting it (a restart clears it), and with no test having run under it (read_only_saw above)
        assert failure.startswith("reblock") and res.ret != 0, f"the run ended under the transmit list: {link.tx_limits}"
        assert (False, ()) not in link.tx_limits
    if link.txlim != "off":
        assert res.ret != 0, "something stayed set and the run still passed"
