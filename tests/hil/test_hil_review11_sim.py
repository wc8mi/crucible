# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 11's seven findings on #594 (independent review of d39baada1), asserted the other way round over the same fakes
as test_hil_model_probes.py: nothing here touches a radio or a network."""
import pytest

import hil_config
import rfoundry_debug as D
import rfoundry_hil as H
import hil_session as S
from test_hil_proof_sim import secured, wired
from test_hil_round7_sim import PORT, UID, RadioPort


@pytest.fixture(autouse=True)
def offline(monkeypatch):
    monkeypatch.setattr(H.time, "sleep", lambda _: None)
    monkeypatch.setattr(D.time, "sleep", lambda _: None)
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: [146.52])


def test_1_a_retune_onto_a_negative_control_frequency_closes_the_link_before_the_key():
    p, r, _ = secured(RadioPort(dedicated=True))
    r.test_active = True
    r.tx_gate(True)
    r.link.tx_limit(block=True)
    r.link.tx_limit(mhz=[146.545])
    assert p.limit == ("list", 1)
    p.tx_hz = 146545000                                  # the radio tunes to the control's own frequency
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.ptt(True)
    assert D.PTT not in p.cmds()[start:] and not p.ptt_down


def test_1_a_raw_ptt_frame_is_refused_after_the_retune_too():
    p, r, _ = secured(RadioPort(dedicated=True))
    r.test_active = True
    r.tx_gate(True)
    r.link.tx_limit(block=True)
    r.link.tx_limit(mhz=[146.545])
    p.tx_hz = 146545000
    with pytest.raises(D.DebugLinkError):
        r.link.s.write(D.frame(D.PTT, 77, bytes([1, 0, 0])))
    assert not p.ptt_down


def test_2_an_unidentified_candidate_gets_no_hold_on_any_attempt():
    p = RadioPort(uid=None)
    with wired(p):
        r = H.Radio(PORT)
    assert D.LINK_HOLD not in p.cmds()
    assert r.link.read_only or not r.link.secured


def test_3_a_read_only_handback_goes_only_to_the_pinned_chip():
    p, r, _ = secured()
    link = r.link
    link.set_read_only(True)
    link._held = True
    p.uid = (9, 9, 9)                                    # another chip behind the same path
    start = len(p.sent)
    with pytest.raises(D.DebugLinkError):
        link.s.write(D.frame(D.LINK_HOLD, 101, bytes([0])))
    assert D.LINK_HOLD not in p.cmds()[start:]


def _network(port, ip="12.0.0.1"):
    from test_hil_review594_sim import net_stub
    return net_stub(port)


def test_4_a_blocked_dedicated_candidate_with_the_ptt_down_gets_a_release_first():
    _, radio, _ = secured(RadioPort(dedicated=True))
    net = RadioPort(dedicated=True)                      # a dedicated boot reports the block already
    net.ptt_down = True
    with _network(net):
        radio.network_link("12.0.0.1")
    cmds = net.cmds()
    assert D.PTT in cmds and not net.ptt_down
    assert cmds.index(D.PTT) < cmds.index(D.RADIO)


def test_4_an_existing_list_is_blocked_and_released_before_the_runs_list_is_restored():
    _, radio, _ = secured(RadioPort(dedicated=True))
    radio.test_active = True
    radio.tx_gate(True)
    net = RadioPort(dedicated=True)
    net.limit, net.hz, net.ptt_down = ("list", 2), (146520000, 446050000), True
    with _network(net):
        assert radio.network_link("12.0.0.1").secured
    assert net.cmds().index(D.PTT) < net.cmds().index(D.RADIO) and not net.ptt_down
    assert net.limit_writes()[0] == (True, ())          # the block first, then the run's list


def test_6_a_failed_readiness_ping_closes_every_candidate(monkeypatch):
    _, radio, _ = secured(RadioPort(dedicated=True))
    opened = []
    real = radio.network_link

    def one(ip, timeout=1.5, tries=1):
        link = real(ip, timeout=timeout, tries=tries)
        link.ping = lambda *a, **k: (_ for _ in ()).throw(D.DebugLinkError("no answer"))
        closed = []
        orig = link.close
        link.close = lambda *a, **k: (closed.append(1), orig(*a, **k))[1]
        opened.append(closed)
        return link

    monkeypatch.setattr(radio, "network_link", one)
    clock = iter(range(0, 1000))
    monkeypatch.setattr(H.time, "monotonic", lambda: next(clock) * 0.5)
    with _network(RadioPort(dedicated=True)):
        assert radio.network_link_wait("12.0.0.1", 3, interval=0) is None
    assert opened and all(c for c in opened)


def test_5_a_switch_that_loses_its_acknowledgment_still_reaches_the_recovery():
    import test_usb_network as U

    class Link:
        closed = False

        def usb_network(self, on):
            raise D.DebugLinkError("no answer: the port re-enumerated")     # the switch took effect, its reply did not arrive

        def close(self):
            self.closed = True

    class Fake:
        link = Link()
        backs = 0

        def network_link_wait(self, ip, timeout):
            return None

        def serial_back(self, timeout):
            Fake.backs += 1
            return True

    with pytest.raises((D.DebugLinkError, AssertionError)):
        with U.network_session(Fake(), "12.0.0.1", 1):
            pass
    assert Fake.link.closed and Fake.backs >= 1         # the serial link was closed and the serial check ran
