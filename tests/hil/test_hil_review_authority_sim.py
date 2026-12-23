# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""What a restarted or reinstalled link may be given back (only the running test's own verified transmit list, else the
block), where the ordinary restore puts the Monitor latch (only on the snapshot's destination), and when an outstanding
raw hold answer's sequence number is free again. Real Radio, DebugLink and fixtures over fake ports."""
import pytest

import hil_config
import rfoundry_debug as D
import rfoundry_hil as H
from test_hil_observe_transport_sim import FakeSerial
from test_hil_session_transitions_sim import w, Link2, run  # noqa: F401
from test_hil_cleanup_authority_sim import world  # noqa: F401
from test_radio_reconnect import FakeLink as ChipLink
from test_radio_reconnect import bench  # noqa: F401


class TxChip(ChipLink):
    state = {}

    def tx_limit(self, block=False, mhz=()):
        TxChip.state["writes"].append((block, tuple(mhz)))
        TxChip.state.update(txlim="block" if block else "list" if mhz else "off", n=len(mhz))

    def view(self, sections):
        return {"txlim": TxChip.state["txlim"], "txlim.n": str(TxChip.state["n"]), "txlim.refused": "0", "txlim.last_hz": "0"}

    def set_read_only(self, on):
        pass

    def ptt(self, down, max_ms=10000):
        TxChip.state.setdefault("ptt", []).append(down)
        return 0


def radio(bench, monkeypatch, wants, active, run_mhz=(146.52,)):  # noqa: F811
    monkeypatch.setattr(H, "DebugLink", TxChip)
    TxChip.state = {"writes": [], "txlim": "off", "n": 0}
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: list(run_mhz))
    r = H.Radio("A")
    r._txlim, r._tx_limit_on, r._gate_wants, r.test_active = True, True, wants, active
    r.link.close()
    return r


def test_a_restart_puts_back_the_running_tests_exact_verified_list(bench, monkeypatch):  # noqa: F811
    r = radio(bench, monkeypatch, (False, (146.52,)), True)
    r.reacquire(2, 0, "PPP")
    # the PTT released, the block read back, and only then the running test's exact list, read back
    assert TxChip.state["ptt"] == [False]
    assert TxChip.state["writes"] == [(True, ()), (False, (146.52,))] and TxChip.state["txlim"] == "list"


@pytest.mark.parametrize("why,wants,active,run_mhz", [
    ("no test is running (an earlier test's list)", (False, (146.52,)), False, (146.52,)),
    ("the list is not the run's verified one", (False, (146.52, 446.0)), True, (146.52,)),
    ("the run has no transmit frequencies", (False, (146.52,)), True, ()),
    ("only the block was asked", (True, ()), True, (146.52,))])
def test_otherwise_only_the_block_comes_back(bench, monkeypatch, why, wants, active, run_mhz):  # noqa: F811
    r = radio(bench, monkeypatch, wants, active, run_mhz)
    r.reacquire(2, 0, "PPP")
    assert TxChip.state["writes"] == [(True, ())] and TxChip.state["txlim"] == "block", why
    assert r._gate_wants == (True, ())      # and no later reinstall brings the list back either


def test_a_list_the_radio_reports_with_another_count_is_an_error(bench, monkeypatch):  # noqa: F811
    r = radio(bench, monkeypatch, (False, (146.52,)), True)
    TxChip.tx_limit = lambda self, block=False, mhz=(): TxChip.state.update(txlim="list", n=0)
    with pytest.raises(D.DebugLinkError, match=r"txlim 'list' with 0 frequencies"):
        r.reacquire(2, 0, "PPP")


# ── the ordinary restore: the Monitor latch goes on the snapshot's destination only ──

def _snap(**kw):
    s = {"vfo": "0", "vfo_index": "0", "zone_index": "0", "zone_pos": "0", "rx_hz": "146520000", "power": "0",
         "temp": "0x00", "squelch": "0", "monitor": "0", "channel_number": "0", "hotspot": "0"}
    s.update(kw)
    return s


def test_monitor_goes_back_on_the_snapshots_channel_not_before_it(w):  # noqa: F811
    link = w()
    link.p, link.mon = 2, "1"           # the test moved the channel and left the latch on
    H.Radio("fake").restore(_snap())
    assert [(on, z, p) for on, z, p, _ in link.raw_monitor] == [(False, 0, 0)]


def test_monitor_goes_back_only_after_the_vfo_is_selected(w):  # noqa: F811
    link = w()                          # channel mode now, the snapshot was on a VFO
    link.vfo_index, link.mon = "0", "1"
    modes = []
    orig = link.monitor
    link.monitor = lambda on: (modes.append(link.v), orig(on))[1]
    H.Radio("fake").restore(_snap(vfo="1"))
    assert modes == ["1"] and link.mon == "0"


def test_a_radio_that_never_reaches_the_snapshots_channel_gets_no_monitor_request(w):  # noqa: F811
    link = w()
    link.pos_works, link.p, link.mon = False, 2, "1"
    r = H.Radio("fake")
    r._req_until = lambda action, pred, what, timeout=6.0, guard=None: (guard and guard(), action())      # no waiting on a radio that will not move
    with pytest.raises(AssertionError, match="not back where the snapshot"):
        r.restore(_snap())
    assert link.raw_monitor == []


# ── an outstanding raw hold answer keeps its sequence number until it is read ──

def _link():
    port = FakeSerial()
    link = D.DebugLink(s=port, hold_watch_s=0)
    link.want_hold()
    link.acquire()
    return port, link


def test_a_raw_hold_answer_that_arrives_frees_its_number():
    port, link = _link()
    port.answers[D.LINK_HOLD] = [D.ST_OK]
    link.s.write(D.frame(D.LINK_HOLD, 77, bytes([0])))
    assert 77 in link._raw_seqs
    link.ping()
    link.ping()
    assert 77 not in link._raw_seqs       # freed when its answer was read


def test_no_further_raw_hold_goes_out_past_the_outstanding_limit():
    port, link = _link()
    link._raw_seqs = frozenset(range(link.RAW_SEQS_MAX))
    n = len(port.sent)
    with pytest.raises(D.DebugLinkError, match="outstanding"):
        link.s.write(D.frame(D.LINK_HOLD, 200, bytes([0])))
    assert len(port.sent) == n
