# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 12's findings on #594 (independent review of 4f83310be), asserted over fakes: no radio, no network, no port.

1. One verified context for every USB transition (rfoundry_hil.network_session): no fixture opens a UDP link of its own
   or sends the personality switch outside it, and a lost acknowledgment, a refused grant and a failed setup all end on
   the serial port again.
2. No list outside the run's frequencies is ever installed: the firmware stays blocked.
4. The P25 filter observer needs the scan and Dual Watch keys: absent is no evidence.
(3 and 5, the serial wrapper, are in test_hil_review12_serial_sim.py: their fixtures are autouse.)"""
import glob
import os
import re

import pytest
from _pytest.outcomes import Skipped

import hil_config
import rfoundry_debug as D
import rfoundry_hil as H
from test_hil_proof_sim import secured
from test_hil_round7_sim import RadioPort

HERE = os.path.dirname(os.path.abspath(__file__))


@pytest.fixture(autouse=True)
def offline(monkeypatch):
    monkeypatch.setattr(H.time, "sleep", lambda _: None)
    monkeypatch.setattr(D.time, "sleep", lambda _: None)
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: [146.52])


# ── 1. one verified context ────────────────────────────────────────────────────────────────────────────────────────

class NetRadio:
    """A Radio stand-in for network_session: records the calls, answers like the verified helper"""

    def __init__(self, serial_back=(True,), wait=None):
        self.calls = []
        self.backs = list(serial_back)
        self.wait = list(wait or [])
        self.link = type("L", (), {"usb_network": lambda s, on: self.calls.append(("switch", on)),
                                   "close": lambda s: self.calls.append("serial_close")})()

    def network_link_wait(self, ip, timeout, interval=0.5):
        self.calls.append(("grant", ip))
        got = self.wait.pop(0) if self.wait else None
        if isinstance(got, BaseException):
            raise got
        return got

    def serial_back(self, timeout, what=""):
        self.calls.append(("serial_back", timeout))
        return self.backs.pop(0) if self.backs else True


class UdpFake:
    def __init__(self, calls):
        self.calls = calls

    def usb_network(self, on):
        self.calls.append(("udp_switch", on))

    def close(self):
        self.calls.append("udp_close")


def test_usb_network_never_opens_a_link_of_its_own(monkeypatch):
    monkeypatch.setattr(H, "DebugLink", lambda *a, **k: pytest.fail("a UDP link opened outside Radio.network_link_wait"))
    radio = NetRadio()
    radio.wait = [UdpFake(radio.calls)]
    with H.usb_network(radio, 7) as (udp, host_ip, radio_ip):
        assert isinstance(udp, UdpFake) and radio_ip == "12.0.0.7" and host_ip == "13.0.0.7"
    assert radio.calls == [("switch", True), "serial_close", ("grant", "12.0.0.7"), ("udp_switch", False), "udp_close",
                           ("serial_back", 30)]


def test_a_refused_grant_hands_the_radio_back_and_keeps_the_error():
    radio = NetRadio(wait=[H.ForeignRadio("another chip")])
    with pytest.raises(H.ForeignRadio):
        with H.usb_network(radio, 7):
            pytest.fail("the body ran on a link that is not this radio's")
    assert ("serial_back", 30) in radio.calls and ("udp_switch", False) not in radio.calls


def test_a_lost_switch_acknowledgment_still_reaches_the_recovery_and_a_verified_link():
    radio = NetRadio(serial_back=(False, True))
    radio.link.usb_network = lambda on: (_ for _ in ()).throw(D.DebugLinkError("no answer: the port re-enumerated"))
    again = UdpFake(radio.calls)
    radio.wait = [again]                        # the switch raised before any wait: the recovery finds the radio
    with pytest.raises(D.DebugLinkError, match="re-enumerated"):
        with H.usb_network(radio, 7):
            pytest.fail("not reached")
    assert radio.calls.count(("serial_back", 30)) == 2
    assert ("grant", "12.0.0.7") in radio.calls and ("udp_switch", False) in radio.calls and "udp_close" in radio.calls
    assert "serial_close" in radio.calls


def test_a_failed_setup_still_ends_on_the_serial_port():
    radio = NetRadio()
    seen = []

    def prepare(r):
        seen.append("prepare")
        raise RuntimeError("settings refused")

    with pytest.raises(RuntimeError):
        with H.network_session(radio, "12.0.0.7", 1, prepare=prepare):
            pytest.fail("not reached")
    assert seen == ["prepare"] and ("serial_back", 20) in radio.calls and ("switch", True) not in radio.calls


def test_the_recovery_link_is_verified_tried_at_every_address_and_switches_before_any_reset():
    radio = NetRadio(serial_back=(False, True))
    first = UdpFake(radio.calls)
    second = UdpFake(radio.calls)
    radio.wait = [first, None, second]          # the session's link; no radio at the first extra; the second answers
    resets = []
    with H.network_session(radio, "192.168.10.1", 1, also=("12.0.0.7", "12.0.0.8"), reset=resets.append):
        pass
    grants = [c for c in radio.calls if isinstance(c, tuple) and c[0] == "grant"]
    assert [g[1] for g in grants] == ["192.168.10.1", "192.168.10.1", "12.0.0.7"]
    assert resets == []                         # the switch came first, and the serial port returned (round 13, 3)
    assert ("udp_switch", False) in radio.calls[radio.calls.index(("grant", "12.0.0.7")):]


def test_restore_runs_on_serial_after_every_way_back():
    radio = NetRadio()
    radio.wait = [UdpFake(radio.calls)]
    restored = []
    with H.network_session(radio, "12.0.0.7", 1, restore=restored.append):
        pass
    assert restored == [radio]


FIXTURES = ("test_net_services", "test_snmp", "test_control_station", "test_usb_network", "test_tcp_services",
            "test_usb_network_services")


@pytest.mark.parametrize("name", FIXTURES)
def test_no_fixture_switches_the_personality_or_opens_a_udp_link_outside_the_shared_context(name):
    text = open(os.path.join(HERE, f"{name}.py")).read()
    assert not re.search(r"link\.usb_network\(True\)", text), f"{name} sends the switch itself"
    assert not re.search(r"""DebugLink\(\s*f?["']udp:""", text), f"{name} opens a UDP link of its own"
    assert "serial_back" not in re.sub(r"#.*", "", text) or name in ("test_tcp_services",), f"{name} recovers by itself"


def test_the_one_remaining_serial_wait_is_after_the_radio_was_told_to_switch_by_the_http_page():
    text = open(os.path.join(HERE, "test_tcp_services.py")).read()
    assert text.count("serial_back") == 1 and "api/usb?mode=serial" in text


# ── 2. the firmware stays blocked ──────────────────────────────────────────────────────────────────────────────────

def test_the_host_has_no_negative_control():
    assert not hasattr(D.DebugLink, "negative_control") and not hasattr(D.DebugLink, "_negative_control")
    assert "_negative_control_for" not in H.Radio.__dict__


@pytest.mark.parametrize("active", [True, False])
@pytest.mark.parametrize("mhz", [[146.545], [146.52], [446.05], [145.0, 146.545]])
def test_an_out_of_run_list_is_never_on_the_wire_in_any_test(mhz, active):
    port, radio, _ = secured()
    radio.test_active = active
    radio.tx_gate(False)
    start = len(port.sent)
    with pytest.raises(D.DebugLinkError, match="owner's transitions"):
        radio.link.tx_limit(mhz=mhz)
    assert port.limit == ("block", 0)
    lists = [pl for c, pl in port.sent[start:] if c == D.RADIO and pl[:1] == bytes([D.OP_TX_LIMIT]) and len(pl) > 2 and pl[2]]
    assert lists == []


def test_the_limit_test_asks_for_no_list_of_its_own():
    text = open(os.path.join(HERE, "test_radio_features.py")).read()
    body = text[text.index("def test_tx_limit(fm_tx):"):text.index("def test_tx_drive_op(radio):")]
    assert "tx_limit(mhz" not in body and "tx_limit(**limit" not in body


# ── 4. the P25 filter observer: absent is not inactive ──────────────────────────────────────────────────────────────────

from test_hil_observe_only_sim import Spy, observe, rf_b  # noqa: E402, F401


@pytest.mark.parametrize("key", ["scan", "scan_phase", "dual.a"])
def test_a_missing_scan_or_dual_key_skips_before_the_register_is_read(key):
    r = Spy()
    inner = r.view
    r.view = lambda sections=None: {k: v for k, v in inner(sections).items() if k != key}
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read")
    with pytest.raises(Skipped, match=re.escape(key)):
        observe(r)


def test_a_scan_view_does_not_stand_in_for_the_missing_keys():
    r = Spy()
    inner = r.view

    def view(sections=None):
        v = inner(sections)
        for k in ("scan", "scan_phase", "dual.a"):
            v.pop(k)
        if "scan" in (sections or ()):
            v.update({"scan.built": "1", "scan.quiet": "0"})
        return v

    r.view = view
    with pytest.raises(Skipped, match="cannot be ruled out"):
        observe(r)


def test_all_three_keys_present_and_inactive_is_judged():
    assert observe(Spy())[0] == "dmr"
