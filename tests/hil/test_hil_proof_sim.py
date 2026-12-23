# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 8 of #594: one proof of TX protection at the port, and the eight findings of the review of 7064368830.

The real Radio, DebugLink and TxSession over a fake serial port with a radio behind it (test_hil_round7_sim.RadioPort).
Nothing touches a device. The permission model these check:

  - There is one grant, held by the port (DebugLink.secure) as a proof, not a flag: this chip's UID, the TX limit the
    radio reported when the owner confirmed it, and its uptime. Every request that writes, and the start of every test,
    read the radio again (there is no lease or time window); a restart behind the same endpoint, a changed limit, another chip or an
    uptime that went back takes the grant back before any write.
  - The TX limit is changed by the owner's transitions only (a list, the clear): the same port refuses them from the
    ordinary link API, whatever is granted.
  - The PTT is released and the block read back fresh before any clear, whatever state is cached.
  - Air: no frame without the run's RF opt-in; over the air nothing is released or blocked (the radio refuses both).
  - A firmware without the test TX limit is found by a read, before any hold or write.
  - Only a handback the radio answered clears the record of a hold; a closed link that held nothing says nothing.
  - A replacement link is installed only after everything that can fail has passed; a LINK_HOLD number is not reused
    while a late duplicate answer may carry it; a PTT release's answer must echo the request's own time-out;
  - restore steps check the destination before each request and at the end."""
import struct
from types import SimpleNamespace
from unittest.mock import patch

import pytest

import hil_config
import hil_session as session
import rfoundry_debug as D
import rfoundry_hil as H
from test_hil_round7_sim import PORT, UID, OrderLink, RadioPort, SNAP, _restore_world


def wired(port):
    return patch.object(D.serial, "serial_for_url", return_value=port)


@pytest.fixture(autouse=True)
def quiet(monkeypatch):
    monkeypatch.setattr(H.time, "sleep", lambda s: None)
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: [146.52, 446.05])


def secured(port=None, **kw):
    port = port or RadioPort(**kw)
    with wired(port), patch.object(D.DebugLink, "hold_watch_s", 0):
        r = H.Radio(PORT)
    assert session.secure(r) is None
    s = session.TxSession(SimpleNamespace(_rfoundry_radio=r))
    s._confirmed(r)
    return port, r, s


# ── a grant is a proof, read again ─────────────────────────────────────────────────────────────────────────────────

def test_a_restart_behind_the_same_endpoint_is_found_before_the_next_test_and_the_block_comes_back():
    port, r, s = secured()
    start = len(port.sent)
    port.limit, port.held, port.uptime_ms = ("off", 0), False, 100        # a reset: RAM state gone, the endpoint stays
    s.require_confirmed()
    assert port.limit == ("block", 0) and s.state == session.BLOCKED and port.held
    assert any(t[1] == session.UNKNOWN for t in s.trail)                # the loss was a transition, not a silent pass
    sent = port.cmds()[start:]
    assert sent.index(D.LINK_HOLD) < sent.index(D.PTT) < sent.index(D.RADIO)      # held again, PTT released, then blocked


def test_a_restart_inside_a_test_takes_the_grant_back_at_the_next_request_after_the_lease():
    port, r, s = secured()
    r.link.LEASE_S = 0                                                   # the lease is over
    port.limit = ("off", 0)
    start = len(port.sent)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert D.KEY not in port.cmds()[start:] and not r.link.secured and "txlim" in r.link.proof_lost


def test_an_uptime_that_went_back_with_the_limit_set_again_is_a_restart_too():
    port, r, s = secured()
    r.link.LEASE_S = 0
    port.uptime_ms = 5                                                   # restarted, and something blocked it again
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert "uptime" in r.link.proof_lost and D.KEY not in port.cmds()


def test_another_chip_on_the_same_endpoint_gets_neither_a_hold_renewal_nor_a_key():
    port, r, s = secured(uid=UID)
    port.uid = (1, 2, 3)
    r.link.LEASE_S = 0
    r.link._hold_t -= 21                                                 # the hold is due for renewal too
    start = len(port.sent)
    with pytest.raises(D.DebugLinkError):
        r.link.key("ok")
    sent = port.cmds()[start:]
    assert D.KEY not in sent and D.LINK_HOLD not in sent, sent
    with pytest.raises(D.DebugLinkError, match="no longer the radio"):   # and nothing else after it, on this link
        r.link.ping()


def test_the_ordinary_api_cannot_clear_or_list_the_limit_on_a_secured_port():
    port, r, s = secured()
    start = len(port.sent)
    for call in (lambda: r.link.tx_limit(), lambda: r.link.tx_limit(mhz=[146.52])):
        with pytest.raises(D.DebugLinkError, match="owner's transitions"):
            call()
    # the port reads the chip and the limit before it judges a write (each request is checked on its own fresh read), so
    # frames go out; every one of them is a read, none a write, and the limit stays as it was
    sent = [c for c, _ in port.sent[start:]]
    assert port.limit == ("block", 0) and sent and set(sent) <= {D.INFO_CHIP, D.GET_VIEW}, sent
    r.link.tx_limit(block=True)                                          # a block only tightens: it may come from anywhere


def test_secure_without_evidence_is_refused():
    port = RadioPort()
    with wired(port):
        r = H.Radio(PORT)
    with pytest.raises(ValueError):
        r.link.secure(True)


# ── 1: the end of the run ─────────────────────────────────────────────────────────────────────────────────────────

def test_the_end_never_clears_after_a_fresh_ptt_release_fails():
    port, r, s = secured()
    port.ptt_down = True
    port.answers[D.PTT] = [D.ST_REFUSED] * 8
    start = len(port.sent)
    left = s.end()
    sent = port.sent[start:]
    assert left and "PTT not confirmed released" in left and "the TX block stays" in left
    assert port.ptt_down and port.limit == ("block", 0), (port.limit, sent)
    assert (D.RADIO, bytes([D.OP_TX_LIMIT, 0, 0])) not in sent


def test_the_end_clears_only_after_a_fresh_ptt_release_and_a_fresh_block():
    port, r, s = secured()
    start = len(port.sent)
    assert s.end() is None
    sent = port.sent[start:]
    clear = sent.index((D.RADIO, bytes([D.OP_TX_LIMIT, 0, 0])))
    assert [c for c, _ in sent[:clear]].count(D.PTT) >= 1 and (D.RADIO, bytes([D.OP_TX_LIMIT, 1, 0])) in sent[:clear]
    assert port.limit == ("off", 0)


def test_a_failed_first_start_does_not_clear_over_a_held_ptt():
    port = RadioPort()
    with wired(port), patch.object(D.DebugLink, "hold_watch_s", 0):
        r = H.Radio(PORT)
    s = session.TxSession(SimpleNamespace(_rfoundry_radio=r, _rfoundry_radio_started=True))

    def start():
        assert session.secure(r) is None
        port.ptt_down = True
        port.answers[D.PTT] = [D.ST_REFUSED] * 8
        raise RuntimeError("the start-up failed")
    with pytest.raises(RuntimeError):
        s.promote(r, start, False)
    assert port.limit == ("block", 0) and s.state == session.UNKNOWN
    assert (D.RADIO, bytes([D.OP_TX_LIMIT, 0, 0])) not in port.sent


# ── 3: air ────────────────────────────────────────────────────────────────────────────────────────────────────────

class AirPort(RadioPort):
    """The dispatcher over the air (dl_dmrip_air_allowed): PING, VERSION, GET_VIEW answer; INFO_CHIP and PTT are refused"""

    def write(self, data):
        cmd = data[2]
        if cmd in (D.INFO_CHIP, D.PTT, D.KEY) or (cmd == D.RADIO and data[6] == D.OP_TX_LIMIT):
            self.answers.setdefault(cmd, []).append(D.ST_REFUSED)
        return super().write(data)


def air_module(port):
    return SimpleNamespace(parse_spec=lambda spec: (1,), load_key=lambda *a: None, DmripPort=lambda *a: port,
                           DmripError=Exception)


def test_no_air_frame_goes_out_without_the_runs_rf_opt_in_for_any_link():
    port = AirPort()
    with patch.object(D, "dmrip_module", return_value=air_module(port)), \
            patch.object(H.Radio, "_allow_rf", return_value=False):
        for observe in (False, True):
            with pytest.raises(D.DebugLinkError, match="RF opt-in|--allow-rf"):
                H.Radio("dmrip:1", observe=observe)
    assert port.sent == []


def test_an_ordinary_start_over_the_air_with_the_opt_in_asks_for_nothing_the_dispatcher_refuses():
    port = AirPort()
    with patch.object(D, "dmrip_module", return_value=air_module(port)), \
            patch.object(H.Radio, "_allow_rf", return_value=True):
        r = H.Radio("dmrip:1")
        r.hold_session()
        assert session.secure(r) is None
        s = session.TxSession(SimpleNamespace(_rfoundry_radio=r))
        assert s.end() is None
    assert not {D.INFO_CHIP, D.PTT, D.KEY, D.RADIO} & set(port.cmds()), port.cmds()


# ── 7: a firmware without the test TX limit is found by a read ───────────────────────────────────────────────────

def test_a_firmware_without_the_limit_gets_no_hold_no_ptt_and_no_write_from_start_to_end():
    port = RadioPort(has_limit=False)
    with wired(port), patch.object(D.DebugLink, "hold_session", True):
        r = H.Radio(PORT)
        assert r.tx_limit_absent
        err = session.secure(r)
        assert err and "no test TX limit" in err
        with pytest.raises(H.TxBlockError) as e:
            session.secure_first(r)
        assert e.value.missing
        with pytest.raises(H.TxBlockError):
            r.hold_session()
        s = session.TxSession(SimpleNamespace(_rfoundry_radio=r))
        assert s.end() is None
    assert set(port.cmds()) <= {D.PING, D.INFO_CHIP, D.GET_VIEW, D.VERSION}, port.cmds()
    assert not port.held


# ── 4: only a confirmed handback is evidence ──────────────────────────────────────────────────────────────────────

def test_closing_an_unheld_udp_link_does_not_erase_a_serial_handback_that_was_never_confirmed():
    udp = RadioPort()
    with patch.object(D, "UdpPort", return_value=udp):
        r = H.Radio("udp:127.0.0.1")
        r.unsettled[PORT] = "serial handback was never confirmed"
        r.close()
    assert r.unsettled and D.LINK_HOLD not in udp.cmds()


def test_a_confirmed_handback_on_the_same_serial_port_clears_the_record():
    port = RadioPort()
    with wired(port), patch.object(D.DebugLink, "hold_session", True), patch.object(D.DebugLink, "hold_watch_s", 0):
        r = H.Radio(PORT)
        r.unsettled[PORT] = "serial handback was never confirmed"
        r.close()
    assert not r.unsettled and port.cmds()[-1] == D.LINK_HOLD and not port.held


# ── 5: reconnect installs nothing it then reports as failed ─────────────────────────────────────────────────────

class MissingSplash(RadioPort):
    def write(self, data):
        if data[2] == D.GET_VIEW and data[6] == D.VIEW_SECTIONS.index("link"):
            self.answers[D.GET_VIEW] = [D.ST_REFUSED]
        return super().write(data)


def test_a_reconnect_that_fails_on_the_splash_installs_no_link_and_closes_the_candidate():
    old, r, s = secured()
    new = MissingSplash()
    with wired(new):
        with pytest.raises(AssertionError, match="did not come back"):
            r.reconnect(timeout=0.1)
    assert r.epoch == 0 and r.link.s._port is not new and new.closed and not new.held


# ── 6: a late duplicate hold answer is nobody's confirmation ─────────────────────────────────────────────────────

class LosesHold(RadioPort):
    lose = False

    def write(self, data):
        if self.lose and data[2] == D.LINK_HOLD:
            self.sent.append((D.LINK_HOLD, bytes(data[6:-2])))
            return len(data)
        return super().write(data)


def test_a_delayed_duplicate_handback_answer_cannot_confirm_a_later_acquisition():
    port = LosesHold()
    link = D.DebugLink(s=port, timeout=0.003)
    seq = 72
    link.s.write(D.frame(D.LINK_HOLD, seq, b"\x00"))
    link.ping()                                         # reads the original answer; a duplicate may still arrive
    link.seq = seq - 1                                  # the sequence rolls back to the same number
    port.out += D.frame(D.LINK_HOLD | 0x80, seq, bytes([D.ST_OK]))
    port.lose = True
    assert link.hold(True) is False and not link._held and not port.held
    assert port.sent[-1][0] == D.LINK_HOLD and link.seq != seq


@pytest.mark.parametrize("echo", [1, 9999, 0])
def test_a_ptt_release_whose_echo_is_not_its_own_timeout_is_not_a_release(echo):
    port = RadioPort()
    link = D.DebugLink(s=port, timeout=0.01)
    port.body_override[D.PTT] = struct.pack("<H", echo)
    with pytest.raises(D.DebugLinkError, match="time-out"):
        link.ptt(False)
    port.body_override[D.PTT] = struct.pack("<H", 10000)
    assert link.ptt(False) == 10000


# ── 8: restore steps are bound to the destination ───────────────────────────────────────────────────────────────

@pytest.mark.parametrize("owned", [False, True])
@pytest.mark.parametrize("squelch", ["0", "2"])
def test_no_squelch_or_power_request_follows_a_move_of_the_channel(monkeypatch, owned, squelch):
    link = OrderLink(move_after="power")
    r = _restore_world(monkeypatch, link)
    snap = dict(SNAP, squelch=squelch)
    snap["identity"] = r.identity()
    with pytest.raises(AssertionError, match="cleanup unconfirmed"):
        (r.restore_owned if owned else r.restore)(snap)
    assert "squelch_step" not in link.log and link.log.count("power_step") == 1, link.log
    assert "monitor" not in link.log


def test_a_restore_that_stays_on_its_channel_still_finishes(monkeypatch):
    link = OrderLink()
    r = _restore_world(monkeypatch, link)
    r.restore(dict(SNAP))
    assert link.s["power"] == "0" and link.s["squelch"] == "0" and link.s["monitor"] == "0"
