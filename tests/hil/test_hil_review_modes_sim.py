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
    # no key, PTT or settings write went out before the first confirmed block
    first_block = link.attempts.index("tx_limit")
    assert not [a for a in link.attempts[:first_block] if a in ("key", "ptt", "zone_pos")], link.attempts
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
    assert (link.z, link.p) == (0, 2)                    # no restore on a radio whose key may be down
    assert (False, ()) not in link.tx_limits and link.txlim == "block"
    res.stdout.fnmatch_lines([f"*ERROR at teardown of {test}*"])


class TxChip(ChipLink):
    """a debug link with the test TX limit, on the fake bench ports"""
    limits = []
    state = {"txlim": "off", "writes": []}

    def tx_limit(self, block=False, mhz=()):
        TxChip.state["writes"].append(("tx_limit", block, tuple(mhz)))
        TxChip.state["txlim"] = "block" if block else "list" if mhz else "off"

    def view(self, sections):
        return {"txlim": TxChip.state["txlim"]}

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


def test_a_link_installed_without_uid_evidence_takes_no_write_until_the_chip_says(bench, monkeypatch):  # noqa: F811
    r = _radio(bench, monkeypatch)
    r.pinned = False
    bench.booting.add("A")
    r.reconnect(timeout=1)                   # release behavior kept: its own name, the chip cannot say yet
    assert r.identity_unverified and r.link.ro
    with pytest.raises(D.DebugLinkError):
        r.link.ptt(False)                    # refused at the port
    cfg = type("Cfg", (), {})()
    cfg._rfoundry_radio = r
    s = HS.session_of(cfg)
    s._go(HS.BLOCKED, "promoted")
    s.epoch = r.epoch - 1
    r.time = None
    with pytest.raises(pytest.fail.Exception, match="identity"):
        s.require_confirmed()                # still cannot say: no test starts, nothing written
    assert TxChip.state["writes"] == []
    bench.booting.discard("A")
    s.require_confirmed()                    # the chip says it is this radio: limit back, PTT released, block confirmed
    assert not r.identity_unverified and s.state == HS.BLOCKED
    assert TxChip.state["writes"][0] == ("tx_limit", True, ())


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
