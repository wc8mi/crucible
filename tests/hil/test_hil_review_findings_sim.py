# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Regression tests for the eight review findings of #594 at 0b67fdef7 (TX block confirmed before the first key, no restore
under a list, malformed PTT replies, a reinstalled link takes the limit back, no UID evidence, an unconfirmed handback,
outstanding raw replies, restore on the wrong VFO). Each asserts the safe behavior."""
import struct

import pytest

import hil_session as HS
import rfoundry_debug as D
import rfoundry_hil as H
import test_hil_cleanup_authority_sim as C
import test_hil_preflight_sim as S
from test_hil_cleanup_authority_sim import Link, fail_block, outcomes, world  # noqa: F401
from test_hil_observe_transport_sim import FakeSerial
from test_hil_session_transitions_sim import w, Link2, run  # noqa: F401
from test_radio_reconnect import FakeLink as ChipLink
from test_radio_reconnect import bench  # noqa: F401
import hil_plugin

pytest_plugins = ["pytester"]

PROBE_TESTS = '''

@pytest.mark.radio_tx
def test_p2_tx_then_move(radio):
    radio.link.zone_pos(2)


def test_p4_reinstall_then_key(radio):
    """a known epoch change with the RAM limit lost, then a writer operation in the same test"""
    radio.epoch += 1
    radio.link.txlim = "off"
    radio.link.ptt(True)


def test_p1_ordinary(radio):
    pass
'''


@pytest.fixture
def pw(monkeypatch, world):  # noqa: F811
    monkeypatch.setattr(S, "INNER_TESTS", S.INNER_TESTS + C.EXTRA + PROBE_TESTS)
    return lambda **kw: S.world(monkeypatch, **kw)


# 1 ── the ordinary start-up blocks (confirmed) before any key, and never calls an unconfirmed block BLOCKED
def test_f1_ordinary_block_is_confirmed_before_the_first_key(pytester, pw):
    link = pw(auto_lock="30")
    S.run_inner(pytester, "test_p1_ordinary")
    assert link.attempts.index("tx_limit") < link.attempts.index("key"), link.attempts


def test_f1_acknowledged_but_unapplied_block_stops_the_ordinary_test(pytester, pw):
    link = pw(txlim_stuck=True)
    res = S.run_inner(pytester, "test_p1_ordinary")
    assert outcomes(res).get("passed", 0) == 0, res.stdout.str()[-800:]


def test_f1_firmware_without_the_limit_has_no_block_and_no_write_goes_out(pytester, pw):
    """Round 7: a firmware without the test TX limit has no block to confirm, so the radio fixture skips (not_built) with
    no key, setting or restore written; it used to run the test with the request check alone"""
    link = pw(has_txlim=False)
    res = S.run_inner(pytester, "test_p1_ordinary")
    assert outcomes(res).get("skipped") == 1 and not outcomes(res).get("passed")
    assert "key" not in link.attempts and "zone_pos" not in link.attempts, link.attempts


# 2 ── no restore write while the transmit list may be in force
def test_f2_no_restore_write_under_a_list_that_could_not_be_reblocked(pytester, pw):
    link = pw()
    fail_block(link)
    seen = []
    orig = link.zone_pos

    def zone_pos(p):
        seen.append((p, link.txlim))
        orig(p)
    link.zone_pos = zone_pos
    S.run_inner(pytester, "test_p2_tx_then_move")
    assert [s for s in seen if s[1] == "list"][1:] == [], seen        # only the test's own move (first) may run under it


# 3 ── a malformed PTT reply is a transport error, and the session never trusts BLOCKED after it
def test_f3_malformed_ptt_reply_is_a_debuglink_error():
    port = FakeSerial()
    port.body = lambda cmd, payload: b"" if cmd == D.PTT else FakeSerial.body(port, cmd, payload)
    link = D.DebugLink(s=port, hold_watch_s=0)
    with pytest.raises(D.DebugLinkError):
        link.ptt(False)


# 4 ── a reinstalled transport re-establishes the limit before it admits a write
def test_f4_reacquire_reapplies_the_block_before_returning(bench):  # noqa: F811
    class TxLink(ChipLink):
        limits = []

        def tx_limit(self, block=False, mhz=()):
            TxLink.limits.append((block, tuple(mhz)))

        def ptt(self, down, max_ms=10000):
            return 0

        def view(self, sections):
            block = bool(TxLink.limits and TxLink.limits[-1][0])
            return {"txlim": "block" if block else "off", "txlim.n": "0", "txlim.refused": "0", "txlim.last_hz": "0"}
    import rfoundry_hil
    rfoundry_hil.DebugLink = TxLink
    r = H.Radio("A")
    r._txlim, r._tx_limit_on = True, True
    r._gate_wants = (True, ())          # (block, mhz) the writer last asked for; the prototype stores it
    r.link.close()
    TxLink.limits = []
    r.reacquire(2, 0, "PPP")
    assert TxLink.limits and TxLink.limits[-1][0] is True, TxLink.limits


# 5 ── a candidate with no UID evidence is not installed when this radio's UID is known
def test_f5_reacquire_rejects_a_candidate_with_unreadable_uid(bench):  # noqa: F811
    r = H.Radio("A")
    r.link.close()
    old, epoch = r.link, r.epoch
    bench.booting = {"A"}
    with pytest.raises(D.DebugLinkError):
        r.reacquire(2, 0, "PPP")
    assert r.link is old and r.epoch == epoch


# 7 ── more outstanding raw hold replies than the reserved set never satisfy a later exchange
def test_f7_nine_raw_hold_replies_do_not_confirm_the_next_hold():
    port = FakeSerial()
    link = D.DebugLink(s=port, hold_watch_s=0)
    link.want_hold()
    link.acquire()
    first = (link.seq + 1) & 0xFF
    for i in range(9):
        port.answers[D.LINK_HOLD] = [D.ST_OK]
        link.s.write(D.frame(D.LINK_HOLD, (first + i) & 0xFF, bytes([0])))
    link.seq = (first - 1) & 0xFF                                    # the next exchanges walk over those numbers
    port.answers[D.LINK_HOLD] = [D.ST_BUSY] * 40
    n = len(port.sent)
    with pytest.raises(D.DebugLinkError):
        link.ping()
    assert D.PING not in port.cmds()[n:] and not link._held


# 8 ── restore on another VFO sends no Monitor before the destination is checked
def test_f8_ordinary_restore_sends_no_monitor_on_another_vfo(w):
    link = w(vfo="1")
    link.vfo_index = "1"
    link.mon = "1"
    r = H.Radio("fake")
    snap = {"vfo": "1", "vfo_index": "0", "zone_index": "0", "zone_pos": "0", "rx_hz": "146520000", "power": "0",
            "temp": "0x00", "squelch": "0", "monitor": "0", "channel_number": "0", "hotspot": "0"}
    with pytest.raises(AssertionError):
        r.restore(snap)
    assert link.raw_monitor == []
