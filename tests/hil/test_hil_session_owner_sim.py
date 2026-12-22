# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""One owner for the writer state of a run (hil_session.TxSession: the end, the promotion), and the debug link's boundary rules
that it rests on. The real fixtures run in an inner pytest session over a fake debug link, and the real DebugLink over
a fake serial port. No radio: these run anywhere.

  - the test TX limit a run set is cleared at the session's end whichever fixtures promoted the link, in any order, and
    each test is blocked again after it;
  - a test that owns the radio needs the all-TX block confirmed before any key; firmware without it skips the test, and
    an ordinary test keeps the layer-1-only fallback;
  - a board's own test checks eligibility read-only, before any write;
  - restoration changes nothing (power included) on a channel whose complete identity differs;
  - the port admits one complete frame per write, and every LINK_HOLD that goes out, by any path, moves the hold's state."""
import os

import pytest

import hil_plugin
import rfoundry_debug as D
import test_hil_preflight_sim as S
from test_hil_observe_transport_sim import FakeSerial

pytest_plugins = ["pytester"]

OBSERVE = """
def test_observe(radio_observer):
    assert radio_observer.link.read_only
    assert radio_observer.core()['mode'] == 'fm'
"""


@pytest.fixture
def with_observer(monkeypatch):
    monkeypatch.setattr(S, "INNER_CONFTEST", S.INNER_CONFTEST.replace(
        "restore_radio)", "restore_radio, radio_observer)"))
    monkeypatch.setattr(S, "INNER_TESTS", S.INNER_TESTS + OBSERVE)


# ── the session owns the limit it set ─────────────────────────────────────────────────────────────────────────────

def test_a_run_of_only_a_preflighted_test_clears_the_limit_it_set(pytester, monkeypatch):
    link = S.world(monkeypatch)
    S.run_inner(pytester, "test_clean").assert_outcomes(passed=1)
    assert link.tx_limits[-2:] == S.BLOCK_THEN_CLEAR and link.txlim == "off"


def test_a_preflighted_test_that_skips_after_the_promotion_still_clears_the_limit(pytester, monkeypatch):
    link = S.world(monkeypatch, auto_lock="30")
    orig = link.key

    def key(name, *args):
        orig(name, *args)
        if name == "ok":
            link.p = 1                  # something moves the radio while the settings are reset
    monkeypatch.setattr(link, "key", key)
    res = S.run_inner(pytester, "test_clean")
    res.assert_outcomes(skipped=1)
    assert link.txlim == "off" and link.tx_limits[-1] == (False, ())


@pytest.mark.parametrize("names", [
    ("test_observe", "test_clean", "test_ordinary"), ("test_clean", "test_observe", "test_ordinary"),
    ("test_ordinary", "test_observe", "test_clean"), ("test_clean", "test_ordinary", "test_observe"),
    ("test_observe", "test_ordinary", "test_clean"), ("test_ordinary", "test_clean", "test_clean"),
    ("test_observe", "test_clean", "test_leaves_the_latch_on"),
    ("test_clean", "test_follows_the_latch_and_stops", "test_ordinary"),
], ids="-".join)
def test_every_order_ends_with_the_limit_cleared_and_each_test_reblocked(pytester, monkeypatch, with_observer, names):
    link = S.world(monkeypatch)
    S.run_inner(pytester, *names)
    assert link.tx_limits[-1] == (False, ()) and link.txlim == "off"
    assert [t for t in link.tx_limits if t == (False, ())] == [(False, ())]      # cleared once, and only at the end
    assert link.tx_limits[-2] == (True, ())


def test_an_ordinary_run_clears_the_limit_once_as_before(pytester, monkeypatch):
    link = S.world(monkeypatch)
    S.run_inner(pytester, "test_ordinary").assert_outcomes(passed=1)
    assert link.tx_limits == [(True, ()), (True, ()), (False, ())] or link.tx_limits[-1] == (False, ())
    assert link.tx_limits.count((False, ())) == 1


def test_an_ineligible_run_never_sets_or_clears_anything(pytester, monkeypatch):
    link = S.world(monkeypatch, knob="zone")
    S.run_inner(pytester, "test_clean").assert_outcomes(skipped=1)
    assert link.tx_limits == [] and link.attempts == []


def test_a_failed_clear_at_the_end_is_reported_and_the_link_still_closes(pytester, monkeypatch):
    link = S.world(monkeypatch)
    closed = []
    monkeypatch.setattr(link, "close", lambda: closed.append(1))
    orig, tries = link.tx_limit, []

    def tx_limit(block=False, mhz=()):
        if not block and not mhz:
            tries.append(1)
            raise D.DebugLinkError("port gone")
        orig(block, mhz)
    monkeypatch.setattr(link, "tx_limit", tx_limit)
    res = S.run_inner(pytester, "test_clean")
    res.assert_outcomes(passed=1, errors=1)         # the unresolved limit is an error at the end of the run, not a note
    res.stdout.fnmatch_lines(["*TX state unresolved*"])
    assert tries == [1, 1] and closed       # the clear was tried twice, its failure did not keep the link open


# ── the block is confirmed before any key on the opt-in path ──────────────────────────────────────────────────────

def test_without_a_firmware_tx_limit_the_opt_in_test_sends_no_key_and_skips(pytester, monkeypatch):
    link = S.world(monkeypatch, auto_lock="30", has_txlim=False)
    res = S.run_inner(pytester, "test_clean")
    res.assert_outcomes(skipped=1)
    res.stdout.fnmatch_lines(["*[[]not_built[]]*"])
    assert link.keys == [] and True not in link.ptt_calls and link.auto_lock == "30"


def test_a_limit_the_radio_does_not_show_as_set_sends_no_key(pytester, monkeypatch):
    link = S.world(monkeypatch, auto_lock="30", txlim_stuck=True)
    res = S.run_inner(pytester, "test_clean")
    assert res.parseoutcomes().get("errors", 0) >= 1 and not res.parseoutcomes().get("passed")
    assert link.keys == [] and True not in link.ptt_calls       # a release may go out; a key never


def test_an_ordinary_test_without_the_limit_skips_with_nothing_written(pytester, monkeypatch):
    """Round 7: the request check alone (layer 1) is no longer enough for a write on the radio: with no block to confirm
    there is no authorized write, the ordinary test included. Before, the ordinary test ran and reset the settings."""
    link = S.world(monkeypatch, auto_lock="30", has_txlim=False)
    res = S.run_inner(pytester, "test_ordinary")
    res.assert_outcomes(skipped=1)
    res.stdout.fnmatch_lines(["*[[]not_built[]]*"])
    assert link.auto_lock == "30" and link.tx_limits == [] and link.keys == [] and True not in link.ptt_calls


def test_a_missing_limit_skips_every_test_that_needs_the_radio_and_writes_nothing(pytester, monkeypatch):
    link = S.world(monkeypatch, has_txlim=False)
    S.run_inner(pytester, "test_ordinary", "test_clean").assert_outcomes(skipped=2)
    assert link.keys == [] and True not in link.ptt_calls


# ── a board's own test checks eligibility before it writes ────────────────────────────────────────────────────────

BOARDS = sorted(d for d in os.listdir(os.path.join(hil_plugin.ROOT, "boards"))
                if os.path.isfile(os.path.join(hil_plugin.ROOT, "boards", d, "board.mk")))
OWN, OTHER = BOARDS[0], BOARDS[1]       # two radios read from boards/: no radio is named here


def _as_board(monkeypatch, link, board):
    monkeypatch.setattr(hil_plugin, "own_board", lambda path: OWN)
    monkeypatch.setattr(link, "version", lambda: {"board": board, "features": "fm"})


@pytest.mark.parametrize("kw", [dict(knob="zone", auto_lock="30"), dict(monitor="1", lang="de"),
                                dict(screen="menu", auto_lock="30")], ids=["zone", "monitor", "menu"])
def test_a_board_test_on_an_ineligible_radio_writes_nothing(pytester, monkeypatch, kw):
    link = S.world(monkeypatch, **kw)
    _as_board(monkeypatch, link, OWN)
    before = link.state()
    S.run_inner(pytester, "test_clean").assert_outcomes(skipped=1)
    assert link.attempts == [] and link.state() == before


def test_a_board_test_on_another_board_writes_nothing(pytester, monkeypatch):
    link = S.world(monkeypatch, auto_lock="30")
    _as_board(monkeypatch, link, OTHER)
    res = S.run_inner(pytester, "test_clean")
    res.assert_outcomes(skipped=1)
    assert link.attempts == [] and link.auto_lock == "30"


def test_a_board_test_on_an_eligible_radio_is_promoted_after_its_check(pytester, monkeypatch):
    link = S.world(monkeypatch, auto_lock="30")
    _as_board(monkeypatch, link, OWN)
    S.run_inner(pytester, "test_clean").assert_outcomes(passed=1)
    assert link.attempts.index("tx_limit") < link.attempts.index("key") and link.tx_limits[-1] == (False, ())


# ── restoration needs the complete identity ───────────────────────────────────────────────────────────────────────

def _moved_after_ptt(monkeypatch, link, **changes):
    moved = []
    orig_ptt, orig_view = link.ptt, link.view

    def ptt(down):
        if link.keys:                   # the test's own keys went out: this is the release at its end, not the start-up's
            moved.append(1)
        return orig_ptt(down)

    def view(sections):
        out = orig_view(sections)
        if moved and "core" in sections:
            out.update(changes)
        return out
    monkeypatch.setattr(link, "ptt", ptt)
    monkeypatch.setattr(link, "view", view)


@pytest.mark.parametrize("changes", [dict(channel_number="99", power="1"), dict(vfo_index="1", power="1"),
                                     dict(channel_number="99", power="1", squelch="3", temp="0x01")],
                         ids=["other-channel", "other-vfo", "other-channel-temp"])
def test_a_restore_on_another_channel_sends_no_power_squelch_or_temporary_request(pytester, monkeypatch, changes):
    link = S.world(monkeypatch)
    _moved_after_ptt(monkeypatch, link, **changes)
    res = S.run_inner(pytester, "test_clean")
    res.assert_outcomes(passed=1, errors=1)
    res.stdout.fnmatch_lines(["*cleanup unconfirmed*"])
    assert not {"power_step", "squelch_step", "clear_temporary", "monitor"} & set(link.attempts)
    assert link.tx_limits[-2:] == S.BLOCK_THEN_CLEAR


def test_the_identity_covers_the_vfo_index(monkeypatch):
    link = S.world(monkeypatch)
    r = hil_plugin.Radio("fake", observe=True)
    first = r.identity()
    _ = link
    assert "vfo_index" in hil_plugin.Radio.OWNED_IDENTITY and first[2] == "0"


# ── the port admits one complete frame per write, and the hold follows every LINK_HOLD ───────────────────────────

def _link(**kw):
    port = FakeSerial()
    return port, D.DebugLink(s=port, hold_watch_s=0, **kw)


def test_a_read_only_link_with_no_hold_sends_nothing_for_a_handback():
    port, link = _link(read_only=True)
    assert link.hold(False) is False
    with pytest.raises(D.DebugLinkError, match="no hold"):
        link.s.write(D.frame(D.LINK_HOLD, 3, bytes([0])))
    assert port.sent == []


def test_a_read_only_link_still_hands_back_a_hold_it_had():
    port, link = _link()
    link.want_hold()
    link.acquire()
    link.set_read_only(True)
    link.hold(False)
    assert port.cmds() == [D.LINK_HOLD, D.LINK_HOLD] and port.sent[-1][1] == bytes([0])
    assert not link._held and not link._hold_wanted


@pytest.mark.parametrize("data", [
    D.frame(D.PING, 1) + D.frame(D.PING, 2),
    D.frame(D.PING, 1) + D.frame(D.RADIO, 2, bytes([1, 2])),
    D.frame(D.PING, 1) + b"\x00",
    b"\x00" + D.frame(D.PING, 1),
    D.frame(D.PING, 1) + D.frame(D.LINK_HOLD, 2, bytes([1])),
], ids=["two-reads", "read-then-write", "trailing-byte", "leading-byte", "read-then-hold"])
def test_a_read_only_link_admits_exactly_one_complete_frame(data):
    port, link = _link(read_only=True)
    with pytest.raises(D.DebugLinkError):
        link.s.write(data)
    assert port.sent == []


@pytest.mark.parametrize("data", [D.frame(D.PING, 1)[:-1], D.frame(D.PING, 1)[:-2] + b"\x00\x00",
                                  D.frame(D.PING, 1, b"x")[:-1] + b"y"], ids=["short", "bad-crc", "bad-crc-payload"])
def test_a_read_only_link_refuses_an_incomplete_or_damaged_frame(data):
    port, link = _link(read_only=True)
    with pytest.raises(D.DebugLinkError):
        link.s.write(data)
    assert port.sent == []


@pytest.mark.parametrize("data", [
    D.frame(D.PING, 1) + D.frame(D.RADIO, 2, bytes([1, 2])),
    D.frame(D.PING, 1) + D.frame(D.LINK_HOLD, 2, bytes([0])),
    b"\x00" + D.frame(D.PTT, 2, bytes([1])),
], ids=["read-then-write", "read-then-handback", "junk-then-ptt"])
def test_a_writer_does_not_send_two_frames_or_a_frame_and_other_bytes_in_one_write(data):
    port, link = _link()
    link.want_hold()
    link.acquire()
    n = len(port.sent)
    with pytest.raises(D.DebugLinkError, match="one frame at a time"):
        link.s.write(data)
    assert len(port.sent) == n


def test_a_writer_may_still_send_a_damaged_frame_to_test_the_radio():
    port, link = _link()
    link.want_hold()
    link.acquire()
    f = bytearray(D.frame(D.PING, 0x33, b"x"))
    f[-1] ^= 0xFF
    link.s.write(bytes(f))
    assert port.cmds()[-1] == D.PING


def test_a_raw_handback_by_a_writer_is_followed_by_a_new_hold_before_the_next_request():
    port, link = _link()
    link.want_hold()
    link.acquire()
    link.s.write(D.frame(D.LINK_HOLD, 10, bytes([0])))
    assert not link._held                       # the host does not go on treating the old confirmation as valid
    link.ping()
    assert port.cmds()[-3:] == [D.LINK_HOLD, D.LINK_HOLD, D.PING]
    assert port.sent[-3][1] == bytes([0]) and port.sent[-2][1] == bytes([1]) and link._held


def test_a_raw_hold_request_by_a_writer_is_not_taken_for_a_confirmed_hold():
    port, link = _link()
    link.s.write(D.frame(D.LINK_HOLD, 10, bytes([1])))
    assert link._hold_wanted and not link._held
    link.ping()
    assert port.cmds() == [D.LINK_HOLD, D.LINK_HOLD, D.PING]


def test_a_raw_hold_after_the_unsupported_fallback_is_confirmed_before_the_next_request():
    port = FakeSerial(answers={D.LINK_HOLD: [D.ST_UNKNOWN_CMD]})      # a build without LINK_HOLD, then one that has it
    link = D.DebugLink(s=port, hold_watch_s=0)
    link.want_hold()
    link.acquire()
    assert link._hold_unsupported and port.cmds() == [D.LINK_HOLD]
    link.s.write(D.frame(D.LINK_HOLD, 10, bytes([1])))               # a raw hold, taken by the radio this time
    assert not link._hold_unsupported and not link._held             # neither earlier answer stands
    link.ping()
    assert port.cmds() == [D.LINK_HOLD, D.LINK_HOLD, D.LINK_HOLD, D.PING] and link._held


def test_a_raw_handback_after_the_unsupported_fallback_leaves_no_stale_answer():
    port = FakeSerial(answers={D.LINK_HOLD: [D.ST_UNKNOWN_CMD]})
    link = D.DebugLink(s=port, hold_watch_s=0)
    link.want_hold()
    link.acquire()
    link.s.write(D.frame(D.LINK_HOLD, 10, bytes([0])))
    assert not link._hold_unsupported and not link._held


def test_the_links_own_hold_requests_are_counted_once():
    port, link = _link()
    link.want_hold()
    link.acquire()
    assert link._held and not link._hold_maybe and port.cmds() == [D.LINK_HOLD]
    link.hold(False)
    assert not link._held and not link._hold_wanted and port.cmds() == [D.LINK_HOLD, D.LINK_HOLD]
