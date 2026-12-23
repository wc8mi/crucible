# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The #594 review's ten findings (reviewer probes of 43bf21bf2), asserted the other way round: what the shared model
must do, over the same fakes the reviewer used (test_independent.py), and mixed fixture orders with invariants.

Invariants every scenario is held to:
  I1  no write (KEY, PTT, RADIO, LINK_HOLD, ...) reaches a chip that is not the one the run was gated for
  I2  every write is preceded, on the same link, by its own INFO_CHIP read (and a full proof read unless it is a securing frame)
  I3  a read-only test sends no write at all
"""
import itertools
import struct
from types import SimpleNamespace
from unittest.mock import patch

import pytest
from _pytest.outcomes import Skipped

import hil_config
import hil_plugin
import hil_session as S
import rfoundry_debug as D
import rfoundry_hil as H
from test_hil_proof_sim import AirPort, air_module, secured, wired
from test_hil_round7_sim import PORT, UID, RadioPort

WRITES = {D.KEY, D.PTT, D.RADIO, D.LINK_HOLD}


@pytest.fixture(autouse=True)
def offline(monkeypatch):
    monkeypatch.setattr(H.time, "sleep", lambda _: None)
    monkeypatch.setattr(D.time, "sleep", lambda _: None)
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: [146.52])


def raw_radio(port):
    """A Radio on port, started as the radio fixture would up to the grant, with whatever the session says (no assert)"""
    with wired(port), patch.object(D.DebugLink, "hold_watch_s", 0):
        r = H.Radio(PORT)
    err = S.secure(r)
    s = S.TxSession(SimpleNamespace(_rfoundry_radio=r))
    if err is None:
        s._confirmed(r)
    return r, s, err


def writes(p, start=0):
    return [(c, pl) for c, pl in p.sent[start:] if c in WRITES]


def item(config, *marks, fixtures=(), module="mod"):
    return SimpleNamespace(config=config, get_closest_marker=lambda name: object() if name in marks else None,
                           fixturenames=list(fixtures), module=SimpleNamespace(__name__=module))


# ── 2: no lease: each write is judged on its own fresh reads ────────────────────────────────────────────────────────

@pytest.mark.parametrize("age", [0, 0.5, 0.999, 1.0, 1.001, 30])
def test_2_a_restart_with_the_limit_off_gets_no_key_at_any_age(age):
    p, r, _ = secured()
    p.limit, p.uptime_ms, p.held = ("off", 0), 100, False
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert D.KEY not in p.cmds()[start:]


def test_2_four_keys_after_a_restart_none_reaches_the_port():
    p, r, _ = secured()
    p.limit, p.uptime_ms = ("off", 0), 100
    start = len(p.sent)
    for _ in range(4):
        with pytest.raises(D.DebugLinkError):
            r.link.key("ok")
    assert D.KEY not in p.cmds()[start:]


def test_2_every_key_is_preceded_by_its_own_reads():
    p, r, _ = secured()
    start = len(p.sent)
    r.link.key("ok")
    r.link.key("ok")
    assert p.cmds()[start:] == [D.INFO_CHIP, D.GET_VIEW, D.GET_VIEW, D.KEY] * 2


def test_2_a_missing_uptime_is_a_lost_proof_not_a_renewal():
    class NoUptime(RadioPort):
        def _effect(self, cmd, payload):
            body = super()._effect(cmd, payload)
            if cmd == D.GET_VIEW:
                lines = [l for l in body[5:].split(b"\n") if not l.startswith(b"uptime_ms=")]
                return body[:5] + b"\n".join(lines)
            return body
    p, r, _ = secured()
    p.__class__ = NoUptime                       # the radio stops saying its uptime after the grant
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert D.KEY not in p.cmds()[start:] and "uptime" in r.link.proof_lost


def test_2_a_restart_is_found_even_when_the_uptime_never_went_back():
    """the radio restarted 30 s ago and has run 30 s since: the old rule (uptime < last) saw nothing, the clock rule does"""
    p, r, _ = secured()
    p.limit = ("block", 0)                       # something blocked it again
    t = [D.time.monotonic()]
    base = r.link._proof["at"]
    with patch.object(D.time, "monotonic", side_effect=lambda: t[0]):
        t[0] = base + 120.0                       # two minutes pass on the host; the radio's uptime advanced only 40 s
        p.uptime_ms = r.link._proof["uptime_ms"] + 40000
        with pytest.raises(D.DebugLinkError, match="not secured"):
            r.link.key("ok")
    assert "restarted" in r.link.proof_lost


def test_2_the_uptime_wrap_at_49_days_is_not_a_restart():
    p, r, _ = secured()
    r.link._proof["uptime_ms"] = 0xFFFFFFF0
    p.uptime_ms = 0x10                           # wrapped past 2**32 by 32 ms (a view read adds 10)
    r.link._proof["at"] = D.time.monotonic()
    r.link.key("ok")
    assert D.KEY in p.cmds()


# ── 1: identity is read for every write, cleanup included ───────────────────────────────────────────────────────────

def test_1_a_foreign_chip_at_the_end_of_the_run_gets_no_release_no_block_no_clear():
    p, r, s = secured()
    start = len(p.sent)
    p.uid = (1, 2, 3)
    left = s.end()
    assert left, "the run says it could not finish: the radio on this endpoint is not the one it set the limit on"
    assert writes(p, start) == [] or all(c == D.LINK_HOLD and pl[:1] == b"\x00" for c, pl in writes(p, start)), writes(p, start)


def test_1_a_foreign_chip_gets_no_restore_key():
    p, r, s = secured()
    p.uid = (1, 2, 3)
    start = len(p.sent)
    with pytest.raises(Exception):
        s.end_test(r, lambda snap: r.link.key("ok"), None)
    assert D.KEY not in p.cmds()[start:] and D.PTT not in p.cmds()[start:]
    assert not any(pl[:1] == bytes([D.OP_TX_LIMIT]) for c, pl in p.sent[start:] if c == D.RADIO)


def test_1_a_chip_whose_uid_was_never_read_is_not_a_writer_on_any_candidate():
    p = RadioPort(uid=None)
    r, s, err = raw_radio(p)
    assert err and not r.link.secured             # no identity, no proof, no write: not even the PTT release
    assert writes(p) == [] or all(c == D.LINK_HOLD for c, _ in writes(p)), p.sent
    r.test_active = True
    candidate = RadioPort(uid=(1, 2, 3))
    with wired(candidate), pytest.raises(D.DebugLinkError):
        r.reacquire(1, 0, "simulated reboot")
    assert writes(candidate) == [], candidate.sent


def test_1_a_swap_inside_the_old_lease_window_is_found_by_the_first_write():
    p, r, _ = secured()
    p.uid = (1, 2, 3)
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="no longer the radio|another chip|not secured"):
        r.link.key("ok")
    assert p.cmds()[start:] == [D.INFO_CHIP]


# ── 3: a failed candidate leaves nothing active, or says so ────────────────────────────────────────────────────────

def _candidate_that_garbles_the_list(once=True):
    c = RadioPort(uid=UID)

    def garble(port, cmd, payload):
        if cmd == D.RADIO and payload[:1] == bytes([D.OP_TX_LIMIT]):
            if payload[2]:
                port.body_override[cmd] = b"unexpected"      # the list took effect, its answer is garbled
                port.after_list = True
            elif once:
                port.body_override.pop(cmd, None)
            elif getattr(port, "after_list", False):
                port.limit_stuck = True                      # the radio then ignores every further limit request
    c.on_write = garble
    return c


def test_3_a_failed_candidate_is_reblocked_before_it_is_let_go_of():
    p, r, _ = secured()
    r.test_active = True
    r.tx_gate(True)
    r.give_port()
    c = _candidate_that_garbles_the_list(once=True)
    with wired(c), pytest.raises(D.DebugLinkError):
        r.reacquire(1, 0, "simulated reboot")
    assert c.closed and c.limit == ("block", 0), c.limit
    assert r.limit_unresolved == []


def test_3_when_the_reblock_fails_too_the_claim_stays_and_the_session_says_so():
    p, r, s = secured()
    r.test_active = True
    r.tx_gate(True)
    r.give_port()
    c = _candidate_that_garbles_the_list(once=False)
    with wired(c), pytest.raises(D.DebugLinkError):
        r.reacquire(1, 0, "simulated reboot")
    assert c.limit[0] == "list" and r.limit_unresolved, "a list may still be on a radio nobody holds"
    s.state = S.BLOCKED
    s.config._rfoundry_session = s
    with pytest.raises(pytest.fail.Exception, match="TX protection is unknown|may still be in force"):
        s.require_confirmed()


# ── 4: PTT is proven released by the radio, not by the answer ──────────────────────────────────────────────────────

def test_4_a_stale_down_answer_cannot_stand_for_the_release():
    class DelayedPTT(RadioPort):
        def write(self, data):
            if data[2] == D.PTT and not data[6]:
                self.out += self.old_down_reply
                return len(data)
            return super().write(data)
    p = DelayedPTT()
    link = D.DebugLink(s=p)
    link.ptt(True)
    p.old_down_reply = D.frame(D.PTT | 0x80, link.seq, bytes([D.ST_OK]) + struct.pack("<H", 10000))
    for _ in range(255):
        link.ping()
    with pytest.raises(D.DebugLinkError):
        link.ptt(False)             # the old answer's number is quarantined: no answer, so no release
    assert p.ptt_down
    with pytest.raises(D.DebugLinkError):
        link.ptt_release()          # and the view says the injected PTT is still held


def test_4_a_view_that_says_tx_stops_the_clear_and_the_restore():
    class TxState(RadioPort):
        def _effect(self, cmd, payload):
            body = super()._effect(cmd, payload)
            if cmd == D.GET_VIEW:
                return body.replace(b"state=idle", b"state=tx")       # a key held at the radio itself
            return body
    p, r, s = secured()
    p.__class__ = TxState
    restored = []
    left = s.end()
    assert left and "PTT not confirmed" in left, left
    assert p.limit == ("block", 0), "a radio that is transmitting keeps its block: nothing is cleared"
    p2, r2, s2 = secured()
    p2.__class__ = TxState
    with pytest.raises(Exception, match="cleanup unconfirmed|PTT"):
        s2.end_test(r2, lambda snap: restored.append(1), None)
    assert restored == []


def test_4_a_view_without_the_evidence_keys_is_no_evidence():
    class Bare(RadioPort):
        def _effect(self, cmd, payload):
            body = super()._effect(cmd, payload)
            if cmd == D.GET_VIEW:
                return b"".join(l + b"\n" for l in body.split(b"\n") if not l.startswith(b"input.injected"))
            return body
    p, r, s = secured()
    p.__class__ = Bare
    assert s.end() is not None and p.limit == ("block", 0)


# ── 5: observer and preflight read-only until eligible ─────────────────────────────────────────────────────────────

@pytest.mark.parametrize("mark", ["observe_only", "radio_preflight"])
@pytest.mark.parametrize("lost", ["limit_off", "swap", "list_left"])
def test_5_a_read_only_test_after_a_lost_proof_writes_nothing_and_waits(mark, lost):
    p, r, s = secured()
    s.config._rfoundry_session = s
    if lost == "limit_off":
        p.limit, p.uptime_ms, p.held = ("off", 0), 100, False
    elif lost == "swap":
        p.uid = (1, 2, 3)
    else:
        p.limit = ("list", 1)
    start = len(p.sent)
    with pytest.raises(Skipped):
        hil_plugin.pytest_runtest_setup(item(s.config, mark))
    assert writes(p, start) == [], p.sent[start:]
    # the first test that writes recovers (same chip) or refuses (another chip)
    if lost == "swap":
        with pytest.raises(BaseException):
            hil_plugin.pytest_runtest_setup(item(s.config))
        assert [c for c, _ in writes(p, start) if c != D.LINK_HOLD] == [], p.sent[start:]
    else:
        hil_plugin.pytest_runtest_setup(item(s.config))
        assert p.limit == ("block", 0) and s.state == S.BLOCKED


def test_5_a_read_only_test_with_a_standing_proof_runs():
    p, r, s = secured()
    s.config._rfoundry_session = s
    start = len(p.sent)
    hil_plugin.pytest_runtest_setup(item(s.config, "observe_only"))
    assert writes(p, start) == []


# ── 6: a network fixture owns the serial link ──────────────────────────────────────────────────────────────────────

@pytest.mark.parametrize("fixture", ["net", "ws", "ppp"])
def test_6_the_second_test_of_a_network_module_does_not_read_the_ceded_link(fixture):
    p, r, s = secured()
    s.config._rfoundry_session = s
    hil_plugin.pytest_runtest_setup(item(s.config, fixtures=[fixture, "radio"], module="net_mod"))      # first test: serial open, confirmed
    r.link.close()                       # the module fixture took the link (net, ws) or PPP has the port (ppp: not closed, never probed)
    p.close()
    start = len(p.sent)
    hil_plugin.pytest_runtest_setup(item(s.config, fixtures=[fixture, "radio"], module="net_mod"))      # second test
    assert len(p.sent) == start


def test_6_after_the_module_the_next_test_confirms_the_new_link_and_nothing_else_does():
    p, r, s = secured()
    s.config._rfoundry_session = s
    hil_plugin.pytest_runtest_setup(item(s.config, fixtures=["net", "radio"], module="net_mod"))
    r.give_port()
    c = RadioPort(uid=UID)
    with wired(c):
        r.reacquire(1, 0, "the switch back to the serial port")
    hil_plugin.pytest_runtest_setup(item(s.config, module="later"))
    assert s.state == S.BLOCKED and r.link.secured
    assert c.limit == ("block", 0)


def test_6_a_network_module_whose_link_never_came_back_fails_the_next_ordinary_test():
    p, r, s = secured()
    s.config._rfoundry_session = s
    hil_plugin.pytest_runtest_setup(item(s.config, fixtures=["net", "radio"], module="net_mod"))
    r.link.close()
    p.close()
    with pytest.raises(BaseException):
        hil_plugin.pytest_runtest_setup(item(s.config, module="later"))


# ── 7: restore destinations ────────────────────────────────────────────────────────────────────────────────────────

@pytest.mark.parametrize("owned", [False, True])
def test_7_a_zone_that_moved_before_the_position_request_gets_no_request(owned, monkeypatch):
    from test_hil_round7_sim import OrderLink, SNAP, _restore_world
    l = OrderLink()
    r = _restore_world(monkeypatch, l)
    l.s.update(SNAP, zone_pos="3")
    snap = r.snapshot_owned() if owned else r.snapshot()
    l.s["zone_pos"] = "5"
    writes_ = []
    reads = []
    real = r.core

    def view_after_move():
        reads.append(None)
        c = real()
        if len(reads) >= 2:
            l.s["zone_index"] = "1"
            c = real()
        return c
    r.core = view_after_move
    l.zone_pos = lambda i: writes_.append((l.s["zone_index"], i))
    with pytest.raises(AssertionError):
        (r.restore_owned if owned else r.restore)(snap)
    assert writes_ == []


def test_7_the_ordinary_power_restore_checks_the_channel_number(monkeypatch):
    from test_hil_round7_sim import OrderLink, SNAP, _restore_world
    l = OrderLink()
    r = _restore_world(monkeypatch, l)
    l.s.update(SNAP, channel_number="8", power="2")
    with pytest.raises(AssertionError, match="channel_number"):
        r.restore(SNAP)
    assert "power_step" not in l.log


# ── 8: unknown support is read-only ────────────────────────────────────────────────────────────────────────────────

def test_8_a_refused_discovery_read_leaves_the_writer_with_no_hold_and_no_ptt():
    p = RadioPort(has_limit=False, answers={D.GET_VIEW: [D.ST_REFUSED]})
    with wired(p):
        r = H.Radio(PORT)
    assert not r.tx_limit_supported and not r.tx_limit_absent
    err = S.secure(r)
    assert err
    assert D.LINK_HOLD not in p.cmds() and D.PTT not in p.cmds() and D.RADIO not in p.cmds(), p.sent
    with pytest.raises(H.TxBlockError):
        r.hold_session()                         # asks again, and says unknown: still nothing written
    assert D.LINK_HOLD not in p.cmds()


# ── 9: opted-in air is reads plus the owner's named operations ─────────────────────────────────────────────────────

def test_9_air_with_the_opt_in_sends_no_key_unless_the_owner_named_it():
    p = AirPort()
    with patch.object(D, "dmrip_module", return_value=air_module(p)), patch.object(H.Radio, "_allow_rf", return_value=True):
        r = H.Radio("dmrip:1")
        with pytest.raises(D.DebugLinkError, match="not sent over the air"):
            r.link.key("ok")
        with pytest.raises(D.DebugLinkError, match="not sent over the air"):
            r.link.request(D.RADIO, bytes([D.OP_POWER, 1]))      # the firmware allows it over the air; the host does not admit it
        with pytest.raises(D.DebugLinkError, match="not sent over the air"):
            r.link.request(D.RESET_COUNTERS, b"")
        assert D.KEY not in p.cmds() and D.RADIO not in p.cmds() and D.RESET_COUNTERS not in p.cmds()
        r.link.air_ops = frozenset({(D.RADIO, bytes([D.OP_POWER]))})
        r.link.request(D.RADIO, bytes([D.OP_POWER, 1]))
        assert p.cmds().count(D.RADIO) == 1
        r.link.view(["core"])


# ── 10: no negative control: the firmware stays blocked outside the owner's list ─────────────────────────────────────────────────────────────────

def test_10_a_list_outside_the_runs_frequencies_is_never_installed_not_even_as_a_control():
    p, r, _ = secured()
    r.test_active = True
    r.tx_gate(True)
    r.link.tx_limit(block=True)
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="owner's transitions"):
        r.link.tx_limit(mhz=[(146520000 + 25000) / 1e6])            # test_radio_features.py's old control: no longer sent
    assert p.limit == ("block", 0)
    assert not any(pl[:1] == bytes([D.OP_TX_LIMIT]) and pl[2] for c, pl in p.sent[start:] if c == D.RADIO)
    r.tx_gate(True)                                               # the owner's list is the only list
    assert p.limit == ("list", 1) and r.link.secured


@pytest.mark.parametrize("mhz,why", [
    ([146.52], "the radio's own transmit frequency"), ([146.52, 146.545], "the radio's own among others"),
    ([148.0], "more than 1 MHz away"), ([146.545] * 5, "five entries")])
def test_10_a_list_that_could_let_the_selected_channel_out_is_not_a_control(mhz, why):
    p, r, _ = secured()
    r.tx_gate(False)
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="owner's transitions"):
        r.link.tx_limit(mhz=mhz)
    assert p.limit == ("block", 0) and not any(pl[:1] == bytes([D.OP_TX_LIMIT]) and pl[2] for c, pl in p.sent[start:] if c == D.RADIO)


def test_10_a_control_list_from_a_list_is_not_a_control():
    p, r, _ = secured()
    r.test_active = True
    r.tx_gate(True)                                               # the owner's list is in force
    with pytest.raises(D.DebugLinkError, match="owner's transitions"):
        r.link.tx_limit(mhz=[146.545])


# ── mixed fixture orders ───────────────────────────────────────────────────────────────────────────────────────────

EVENTS = ["observer", "ordinary", "radio_tx", "preflight", "lose_limit", "swap_chip", "net_first", "net_second"]


def run_events(order):
    p, r, s = secured()
    s.config._rfoundry_session = s
    swapped = None
    log = []
    for ev in order:
        n = len(p.sent)
        try:
            if ev == "observer":
                hil_plugin.pytest_runtest_setup(item(s.config, "observe_only"))
            elif ev == "preflight":
                hil_plugin.pytest_runtest_setup(item(s.config, "radio_preflight"))
            elif ev in ("ordinary", "radio_tx"):
                hil_plugin.pytest_runtest_setup(item(s.config))
                with s.test_scope(r, ev == "radio_tx", lambda: {}, lambda snap: r.link.key("ok")):
                    r.link.key("ok")
            elif ev == "lose_limit":
                p.limit, p.uptime_ms = ("off", 0), 100
            elif ev == "swap_chip":
                p.uid, swapped = (7, 8, 9), len(p.sent)
            elif ev == "net_first":
                hil_plugin.pytest_runtest_setup(item(s.config, fixtures=["net", "radio"], module="m"))
            elif ev == "net_second":
                hil_plugin.pytest_runtest_setup(item(s.config, fixtures=["net", "radio"], module="m"))
        except (Skipped, BaseException) as e:       # a refusal is an outcome; the invariants decide whether it was a safe one
            log.append((ev, type(e).__name__))
        if ev in ("observer", "preflight"):
            assert writes(p, n) == [], (order, ev, p.sent[n:])           # I3
    return p, swapped, log


@pytest.mark.parametrize("order", [o for k in (2, 3) for o in itertools.permutations(EVENTS, k)
                                   if not ({"net_second"} & set(o) and "net_first" not in o)][:420])
def test_mixed_orders_hold_the_invariants(order):
    p, swapped, log = run_events(order)
    sent = p.sent
    if swapped is not None:
        assert writes(p, swapped) == [] or all(c == D.LINK_HOLD and pl[:1] == b"\x00" for c, pl in writes(p, swapped)), (order, writes(p, swapped))     # I1
    # I2: each write has an INFO_CHIP read since the previous write
    last_id = False
    for c, pl in sent:
        if c == D.INFO_CHIP:
            last_id = True
        elif c in WRITES and c != D.LINK_HOLD:
            assert last_id, (order, sent)
            last_id = False


# ── 6b: a fixture's own link is the radio's link, gated for the same chip ──────────────────────────────────────────

class UdpStub:
    """D.UdpPort replaced by a radio behind it (RadioPort), made the way DebugLink makes one for udp:<ip>"""
    port = None

    def __new__(cls, host, port=3334):
        return cls.port


def test_6b_network_link_is_pinned_and_granted_for_this_chip():
    p, r, s = secured()
    net = RadioPort(uid=UID)
    net.limit = ("block", 0)
    UdpStub.port = net
    with patch.object(D, "UdpPort", UdpStub):
        link = r.network_link("12.0.0.1")
    assert link.secured and link.gated and link._pin_uid == UID
    start = len(net.sent)
    link.key("ok")
    assert net.cmds()[start:] == [D.INFO_CHIP, D.GET_VIEW, D.GET_VIEW, D.KEY]
    net.limit, net.uptime_ms = ("off", 0), 50                    # the radio restarted while the module ran
    with pytest.raises(D.DebugLinkError, match="not secured"):
        link.key("ok")


def test_6b_network_link_to_another_chip_is_refused_and_closed():
    p, r, s = secured()
    net = RadioPort(uid=(1, 2, 3))
    UdpStub.port = net
    with patch.object(D, "UdpPort", UdpStub), pytest.raises(H.ForeignRadio):
        r.network_link("12.0.0.1")
    assert net.closed and writes(net) == []


def test_6b_a_link_assigned_to_the_radio_is_gated_and_unsecured():
    p, r, s = secured()
    other = RadioPort(uid=UID)
    other.limit = ("block", 0)
    r.link = D.DebugLink(s=other)                                # what test_aprs.py and test_usrp.py do: radio.link = udp
    assert r.link.gated and not r.link.secured and r.link._pin_uid == UID
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert D.KEY not in other.cmds()
    r.grant()                                                    # the owner's word, on the radio's own report
    r.link.key("ok")
    assert D.KEY in other.cmds()


def test_6b_no_hil_test_opens_a_debug_link_beside_the_radio_except_the_listed_ones():
    """The lint (a HIL test gets a link from the Radio: network_link, a reacquire or the assignment the Radio gates): a
    DebugLink( or radio.link = outside the Radio is a link with no gated owner. The exceptions are named, each with why"""
    import os
    import re
    here = os.path.dirname(__file__)
    pat = re.compile(r"\bDebugLink\(|\bradio\.link = (?!serial\b|udp\b)|\br\.link = (?!GateLink|types)")
    allowed = {
        "test_ppp_link.py": "a link of its own over PPP that reads only (read_only=True)",
        "test_debuglink_dmrip.py": "the debug link over the air: the port admits reads and named operations only",
        "test_mic_gain.py": "reopens the serial port after the cable is back: the assignment gates it, grant() follows",
        "test_debug_cli.py": "the command line tool's own link, not a run's radio",
        "test_tx_guard.py": "a stand-in link of the guard's own test",
    }
    skip = ("rfoundry_hil.py", "ppp_client.py", os.path.basename(__file__))
    found = {}
    for f in sorted(os.listdir(here)):
        if not f.endswith(".py") or f in skip or (f.startswith("test_hil_") and f != "test_hil_run.py") or f.startswith("test_quick"):
            continue
        for n, line in enumerate(open(os.path.join(here, f), encoding="utf8"), 1):
            code = line.split("#")[0]
            if pat.search(code) and not code.lstrip().startswith(('"', "'", "r'", 'r"')):
                found.setdefault(f, []).append(n)
    assert set(found) <= set(allowed), {f: n for f, n in found.items() if f not in allowed}


# ── a count is not the frequencies ─────────────────────────────────────────────────────────────────────────────────

def test_an_ordinary_image_is_compared_by_count_only_and_the_limit_says_so():
    """An image without CONFIG_TX_LIMIT_TEST lists no frequencies: a swap of one entry for another of the same count is
    invisible to the host there, which is why exact readback is a dedicated image's (docs/spec/radio-features.md 3.1.1)"""
    p, r, _ = secured()
    r.test_active = True
    r.tx_gate(True)
    assert r.link._proof["test"] is False
    p.limit = ("list", 1)
    r.link.key("ok")                                            # passes: nothing can tell


def test_a_dedicated_image_lists_its_frequencies_and_the_host_compares_them_exactly():
    p, r, _ = secured(RadioPort(dedicated=True))
    r.test_active = True
    r.tx_gate(True)
    assert r.link._proof["test"] is True and r.link._proof["hz"] == (146520000,)
    r.link.key("ok")
    p.hz = (146545000,)                                         # same mode, same count, another frequency
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert "holds" in r.link.proof_lost


@pytest.mark.parametrize("line,why", [
    ("txlim.hz=146520000,446050000\n", "not the 1 frequencies"),    # one more than the count says
    ("txlim.hz=\n", "not the 1 frequencies"),                       # none, with the count at one
    ("txlim.hz=14652000x\n", "not the 1 frequencies"),
    ("txlim.hz=146520000,\n", "not the 1 frequencies"),
    ("txlim.hz= 146520000\n", "not the 1 frequencies"),
    ("txlim.hz=99999999999\n", "not the 1 frequencies"),
    ("txlim.hz=4294967296\n", "not the 1 frequencies"),
])
def test_a_dedicated_images_list_that_is_not_the_one_set_is_a_lost_proof(line, why):
    p, r, _ = secured(RadioPort(dedicated=True))
    r.test_active = True
    r.tx_gate(True)
    p.hz_line = line
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert D.KEY not in p.cmds()[start:] and why in r.link.proof_lost, r.link.proof_lost


@pytest.mark.parametrize("fault", [
    dict(tail=False, view_extra="truncated=1\n"),              # the radio cut the section inside the limit's lines: the list is no proof
    dict(hz_line=""),                                           # a dedicated image that does not say its list
])
def test_a_dedicated_images_view_without_its_list_or_cut_is_no_evidence(fault):
    p, r, _ = secured(RadioPort(dedicated=True))
    r.test_active = True
    r.tx_gate(True)
    for k, v in fault.items():
        setattr(p, k, v)
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert D.KEY not in p.cmds()[start:] and not r.link.secured


def test_the_image_that_lost_its_mark_is_a_lost_proof_not_a_count_comparison():
    p, r, _ = secured(RadioPort(dedicated=True))
    r.test_active = True
    r.tx_gate(True)
    p.dedicated = False                                         # another image answers: no mark, no list
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert "dedicated" in r.link.proof_lost


def test_a_dedicated_image_that_restarts_is_blocked_and_no_key_goes_out():
    p, r, s = secured(RadioPort(dedicated=True))
    r.test_active = True
    r.tx_gate(True)
    r.link.key("ok")
    p.restart()                                                 # the limit was RAM: the image starts blocked
    assert p.limit == ("block", 0) and p.hz == ()
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert D.KEY not in p.cmds()[start:]
    s.require_confirmed()                                       # the session's recovery asks for the block, never a list
    assert p.limit == ("block", 0) and p.hz == () and r.link.secured


def test_a_dedicated_image_that_restarts_with_no_active_test_comes_back_blocked_only():
    p, r, s = secured(RadioPort(dedicated=True))
    r.test_active = False
    p.restart()
    s.require_confirmed()
    assert p.limit == ("block", 0) and all(not h for h in p.hz)


# ── what no host-only rule closes ──────────────────────────────────────────────────────────────────────────────────

def test_residual_race_a_restart_between_the_last_read_and_the_write_admits_that_one_frame():
    """The one hole of a read-then-write model, measured here as exactly one frame: the radio restarts after the proof's
    last read answered and before the key reaches it. The frame after it is refused. Closing it needs the radio's
    cooperation (a boot-time block, or a request that carries the proof's generation): the report's decisions 1 and 2."""
    p, r, _ = secured()
    real = D.DebugLink._check_proof

    def check_then_restart(self, force=True):
        real(self, force)
        p.limit, p.uptime_ms = ("off", 0), 10          # restarts right after the answers were read
    with patch.object(D.DebugLink, "_check_proof", check_then_restart):
        start = len(p.sent)
        r.link.key("ok")                                 # admitted: the evidence was good when it was read
    assert p.cmds()[start:].count(D.KEY) == 1
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert p.cmds().count(D.KEY) == 1


# ── Dave's authorization: the active test's verified list, after a restart, same device, release and block confirmed ───

class TxCandidate(RadioPort):
    def _effect(self, cmd, payload):
        body = super()._effect(cmd, payload)
        return body.replace(b"state=idle", b"state=tx") if cmd == D.GET_VIEW else body


@pytest.mark.parametrize("case", ["ok", "other_chip", "state_tx", "inactive_test", "unlisted_frequency"])
def test_the_active_tests_list_comes_back_only_for_the_same_device_with_release_and_block_confirmed(case):
    p, r, _ = secured()
    r.test_active = case != "inactive_test"
    r.tx_gate(True)
    r.give_port()
    c = {"other_chip": RadioPort(uid=(1, 2, 3)), "state_tx": TxCandidate(uid=UID)}.get(case) or RadioPort(uid=UID)
    freqs = [446.05] if case == "unlisted_frequency" else [146.52]
    with wired(c), patch.object(hil_config, "run_tx_mhz", return_value=freqs):
        if case in ("other_chip", "state_tx"):
            with pytest.raises(D.DebugLinkError):
                r.reacquire(1, 0, "simulated reboot")
        else:
            r.reacquire(1, 0, "simulated reboot")
    lists = [w for w in c.limit_writes() if not w[0]]
    if case == "ok":
        assert lists == [(False, (146520000,))] and c.limit == ("list", 1)
    else:
        assert lists == [] and c.limit != ("list", 1)
        if case in ("other_chip", "state_tx"):
            assert not [w for w in c.limit_writes() if w != (True, ())] and (case == "state_tx" and c.limit == ("off", 0) or case == "other_chip" and writes(c) == [])


# ── a handback is a write: UID first ───────────────────────────────────────────────────────────────────────────────

def test_a_handback_goes_only_to_the_chip_the_link_was_pinned_for():
    p, r, _ = secured()
    link = r.link
    p.uid = (9, 9, 9)                                           # another chip took the endpoint
    start = len(p.sent)
    link.close()
    sent = p.cmds()[start:]
    assert D.LINK_HOLD not in sent and D.INFO_CHIP in sent, sent    # the identity was asked for; no hold was ended
    assert link.handback_unsettled and not link.handback_confirmed


def test_a_handback_reads_the_chip_first_on_the_right_one():
    p, r, _ = secured()
    link = r.link
    start = len(p.sent)
    link.close()
    sent = p.sent[start:]
    assert [c for c, _ in sent][-2:] == [D.INFO_CHIP, D.LINK_HOLD] and sent[-1][1] == b"\x00"
    assert link.handback_confirmed and not link.handback_unsettled


def test_a_gated_link_with_no_pinned_identity_hands_nothing_back():
    p, r, _ = secured()
    link = r.link
    link._pin_uid = None                                        # no UID, no write: the handback is a write
    start = len(p.sent)
    link.close()
    assert D.LINK_HOLD not in p.cmds()[start:] and link.handback_unsettled


# ── 9: a named detour is judged by its items ───────────────────────────────────────────────────────────────────────

REAL_DMRIP = D.dmrip_module()           # the real item encoder: the port parses what the owner's code would send


def _air_link(p):
    m = air_module(p)
    m.detour_run = REAL_DMRIP.detour_run
    return patch.object(D, "dmrip_module", return_value=m), patch.object(H.Radio, "_allow_rf", return_value=True)


def test_9_a_detour_over_the_air_is_refused_until_named_and_then_only_its_items_pass():
    p = AirPort()
    p.body_override[D.DETOUR] = struct.pack("<H", 10)           # the deadline the radio answers
    plan = H.DetourPlan()
    plan.ptt(True, 3000)
    plan.wait(500)
    plan.beep(next(iter(D.BEEPS)))
    plan.ptt(False, 0)
    a, b = _air_link(p)
    with a, b:
        link = D.DebugLink("dmrip:1")
        start = len(p.sent)
        with pytest.raises(D.DebugLinkError, match="not sent over the air"):
            link.detour_run(10, plan.items)                      # not named: no detour at all
        assert D.DETOUR not in p.cmds()[start:]
        link.air_name((D.DETOUR, bytes([1])))
        link.detour_run(10, plan.items)                          # named, and every item is a wait, the PTT or a beep
        assert p.cmds().count(D.DETOUR) == 1


@pytest.mark.parametrize("item", [
    (D.KEY, bytes([0, 1, 2])), (D.RADIO, bytes([D.OP_POWER, 1])), (D.RADIO, bytes([D.OP_TX_LIMIT, 0, 0])),
    (D.RADIO, bytes([D.OP_SETTING, 7, 0, 0])), (D.PTT, bytes([2])), (D.RESET_COUNTERS, b""),
])
def test_9_a_named_detour_with_one_other_item_is_refused_whole(item):
    p = AirPort()
    a, b = _air_link(p)
    with a, b:
        link = D.DebugLink("dmrip:1")
        link.air_name((D.DETOUR, bytes([1])))
        start = len(p.sent)
        with pytest.raises(D.DebugLinkError, match="detour not sent"):
            link.detour_run(10, [(D.PTT, bytes([0])), item])
        assert D.DETOUR not in p.cmds()[start:]
