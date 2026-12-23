# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Mixed fixture orders, error paths, session cleanup and identity before dependent effects, run against
the real fixtures in an inner pytest session over the fake link (the #594 sims' own world): the review findings' paths in every order."""
import itertools
import struct

import pytest

import hil_session as HS
import rfoundry_debug as D
import rfoundry_hil as H
import test_hil_cleanup_authority_sim as C
import test_hil_preflight_sim as S
from test_hil_cleanup_authority_sim import outcomes, world  # noqa: F401
from test_hil_session_transitions_sim import w, run  # noqa: F401
from test_radio_reconnect import FakeLink as ChipLink
from test_radio_reconnect import bench  # noqa: F401

pytest_plugins = ["pytester"]

NAMES = ["test_watch", "test_clean_again", "test_with_module_fixture", "test_tx"]


@pytest.mark.parametrize("order", list(itertools.permutations(NAMES, 4)), ids=lambda o: "-".join(n[5:9] for n in o))
def test_mixed_orders_keep_the_block_before_any_key_and_clear_at_the_end(pytester, w, order):  # noqa: F811
    link = w(auto_lock="30")
    res = run(pytester, *order)
    assert outcomes(res) == {"passed": 4}, res.stdout.str()[-1500:]
    assert link.txlim == "off"
    assert link.ptt_calls and link.ptt_calls[-1] is False
    # the first thing out is the PTT release (never a key), then the block; no key or setting before the block is confirmed
    first_block = link.attempts.index("tx_limit")
    assert link.attempts[0] == "ptt" and link.ptt_calls[0] is False, (link.attempts, link.ptt_calls)
    assert not [a for a in link.attempts[:first_block] if a in ("key", "zone_pos")], link.attempts
    assert "RAN under the transmit list" not in res.stdout.str()


MALFORMED = '''
def test_ptt_reply_garbled(radio):
    radio.link.zone_pos(2)
'''


@pytest.mark.parametrize("test", ["test_moves_ordinary", "test_moves_owned"])
def test_a_malformed_ptt_reply_keeps_the_block_skips_restore_and_clears_nothing(pytester, w, test):  # noqa: F811
    link = w()
    link.fail["ptt"] = [struct.error("unpack requires a buffer of 2 bytes")] * 99
    res = run(pytester, test, "test_watch")
    assert (link.z, link.p) == (0, 0) and link.keys == []     # a reply that cannot be read confirms nothing: nothing runs
    assert (False, ()) not in link.tx_limits and link.txlim == "block"
    res.stdout.fnmatch_lines([f"*ERROR at setup of {test}*"])


class TxChip(ChipLink):
    """a debug link with the test TX limit, on the fake bench ports"""
    limits = []
    state = {"txlim": "off", "writes": []}

    def tx_limit(self, block=False, mhz=()):
        TxChip.state["writes"].append(("tx_limit", block, tuple(mhz)))
        TxChip.state["txlim"] = "block" if block else "list" if mhz else "off"

    def view(self, sections):
        n = "0" if TxChip.state["txlim"] != "list" else "1"
        return {"txlim": TxChip.state["txlim"], "txlim.n": n, "txlim.refused": "0", "txlim.last_hz": "0", "ui.draws": "1"}

    def set_read_only(self, on):
        self.ro = on

    def ptt(self, down, max_ms=10000):
        if getattr(self, "ro", False):
            raise D.DebugLinkError("read-only")
        TxChip.state["writes"].append(("ptt", down))
        return 0


def _radio(bench, monkeypatch):  # noqa: F811
    monkeypatch.setattr(H, "DebugLink", TxChip)
    TxChip.state = {"txlim": "off", "writes": []}
    r = H.Radio("A")
    r._txlim, r._tx_limit_on, r._gate_wants = True, True, (True, ())
    return r


def test_a_chip_that_cannot_say_is_never_installed_so_nothing_is_written_to_it(bench, monkeypatch):  # noqa: F811
    """Round 7 (it was: installed read-only until the chip says): the candidate is not installed, not held and written
    nothing until its chip says it is this radio's; then the limit comes back on it (PTT released, block read back)
    before it replaces the old link"""
    r = _radio(bench, monkeypatch)
    r.pinned = False
    old, epoch = r.link, r.epoch
    bench.booting.add("A")
    with pytest.raises(AssertionError):
        r.reconnect(timeout=0.01)
    assert r.link is old and r.epoch == epoch and TxChip.state["writes"] == []
    bench.booting.discard("A")
    r.reconnect(timeout=1)
    assert r.link is not old and r.epoch == epoch + 1
    assert TxChip.state["writes"] == [("ptt", False), ("tx_limit", True, ())], TxChip.state["writes"]


def test_another_chip_after_a_reconnect_is_never_written_to(bench, monkeypatch):  # noqa: F811
    r = _radio(bench, monkeypatch)
    bench.uids["A"] = (2, 0, 0)
    with pytest.raises(AssertionError):
        r.reconnect(timeout=0.01)
    assert TxChip.state["writes"] == []


def test_reacquire_reapplies_the_list_a_transmitting_test_had(bench, monkeypatch):  # noqa: F811
    r = _radio(bench, monkeypatch)
    r._gate_wants = (False, (146.52,))
    r.link.close()
    r.reacquire(2, 0, "PPP")
    assert TxChip.state["writes"][0] == ("tx_limit", False, (146.52,)) or TxChip.state["txlim"] in ("list", "block")
    # a limit the radio does not show comes back as an error with the link read-only: nothing writes on it
    TxChip.state["txlim"] = "off"
    TxChip.tx_limit = lambda self, block=False, mhz=(): None
    r.link.close()
    with pytest.raises(D.DebugLinkError):
        r.reacquire(1, 0, "PPP")
