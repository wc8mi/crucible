# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""#594 independent review of 3ffd4c351: the eight findings, each as a test that fails on that commit.

The real Radio, DebugLink and TxSession over fake ports (test_hil_round7_sim.RadioPort). Nothing touches a device. The
first eight are the reviewer's own probes, kept as written in what they ask; the rest widen them (every attempt of a hold,
both kinds of image, the orders fixtures can run in)."""
import itertools
import struct
from unittest.mock import patch

import pytest

import hil_config
import rfoundry_debug as D
import rfoundry_hil as H
from test_hil_model_probes import UdpStub, offline  # noqa: F401  (offline: the autouse fixture of the probes)
from test_hil_proof_sim import quiet, secured, wired  # noqa: F401
from test_hil_round7_sim import OTHER_UID, UID, RadioPort

RUN_MHZ = [146.52, 446.05]
RUN_HZ = (146520000, 446050000)


def net_stub(port):
    UdpStub.port = port
    return patch.object(D, "UdpPort", UdpStub)


def listed(dedicated):
    """A secured radio whose transmitting test holds the run's list"""
    port, radio, sess = secured(RadioPort(dedicated=dedicated))
    radio.test_active = True
    radio.tx_gate(True)
    assert port.limit == ("list", 2)
    return port, radio, sess


# ── the reviewer's probes ───────────────────────────────────────────────────────────────────────────────────────────

def test_dedicated_network_grant_rejects_wrong_equal_count_list():
    _, radio, _ = secured(RadioPort(dedicated=True))
    radio.test_active = True
    radio.tx_gate(True)
    net = RadioPort(dedicated=True)
    net.limit = ("list", 1)
    net.hz = (446050000,)
    with net_stub(net), pytest.raises(H.TxBlockError):
        radio.network_link("12.0.0.1")


def test_reacquire_does_not_silently_drop_exact_readback():
    _, radio, _ = secured(RadioPort(dedicated=True))
    radio.test_active = True
    radio.tx_gate(True)
    radio.give_port()
    candidate = RadioPort(dedicated=False)
    with wired(candidate):
        try:
            radio.reacquire(1, 0, "image lost its readback")
        except D.DebugLinkError:
            pass
    assert not any(not block and hz for block, hz in candidate.limit_writes())


def test_second_handback_checks_identity_after_first_is_refused():
    port, radio, _ = secured()
    start = len(port.sent)
    port.answers[D.LINK_HOLD] = [D.ST_BUSY, D.ST_OK]

    def swap_after_first_handback(p, cmd, payload):
        if cmd == D.LINK_HOLD and payload == bytes([0]):
            p.uid = OTHER_UID

    port.on_write = swap_after_first_handback
    radio.link.close()
    assert port.sent[start:].count((D.LINK_HOLD, bytes([0]))) == 1
    assert radio.link.handback_unsettled


def test_dedicated_cleanup_restores_boot_block():
    port, radio, session = secured(RadioPort(dedicated=True))
    assert port.limit == ("block", 0)
    assert session.end() is None
    assert port.limit == ("block", 0)


def test_raw_handback_refuses_foreign_uid():
    port, radio, _ = secured()
    port.uid = OTHER_UID
    start = len(port.sent)
    try:
        radio.link.s.write(D.frame(D.LINK_HOLD, 99, bytes([0])))
    except D.DebugLinkError:
        pass
    assert (D.LINK_HOLD, bytes([0])) not in port.sent[start:]


def test_ordinary_boot_network_can_establish_a_block():
    _, radio, _ = secured()
    net = RadioPort()
    net.restart()
    with net_stub(net):
        link = radio.network_link("12.0.0.1")
    assert link.secured and net.limit == ("block", 0)


def test_negative_control_cannot_open_a_list_in_a_non_transmitting_test():
    port, radio, _ = secured(RadioPort(dedicated=True))
    assert not radio.test_active
    try:
        radio.link.tx_limit(mhz=[146.545])
    except D.DebugLinkError:
        pass
    assert port.limit == ("block", 0)


def test_ptt_release_rejects_unknown_core_state():
    class UnknownStatePort(RadioPort):
        def _effect(self, cmd, payload):
            body = super()._effect(cmd, payload)
            return body.replace(b"state=idle", b"state=?") if cmd == D.GET_VIEW else body

    port, radio, _ = secured()
    port.__class__ = UnknownStatePort
    with pytest.raises(D.DebugLinkError):
        radio.link.ptt_release()


# ── the identity of a hold, every attempt (findings 3) ──────────────────────────────────────────────────────────────

@pytest.mark.parametrize("take", [True, False], ids=["take", "handback"])
def test_every_attempt_of_a_hold_is_bound_to_the_chip_read_just_before_it(take):
    """The take asks up to three times through acquire(), the handback up to three in one hold(): a chip that replaces the
    radio after an attempt gets no further one"""
    port, radio, _ = secured()
    link = radio.link
    link._held = False if take else True
    sent = []

    def swap(p, cmd, payload):
        if cmd == D.LINK_HOLD:
            sent.append(payload)
            p.uid = OTHER_UID

    port.answers[D.LINK_HOLD] = [D.ST_BUSY, D.ST_BUSY, D.ST_BUSY]
    port.on_write = swap
    if take:
        with pytest.raises(D.DebugLinkError):
            link.acquire()
    else:
        link.hold(False)
    assert len(sent) == 1
    assert not link._held and link.handback_confirmed is False


def test_a_raw_hold_of_any_kind_goes_only_to_the_pinned_chip():
    for payload in (bytes([0]), bytes([1]), bytes([1, 20, 0])):
        port, radio, _ = secured()
        port.uid = OTHER_UID
        start = len(port.sent)
        with pytest.raises(D.DebugLinkError):
            radio.link.s.write(D.frame(D.LINK_HOLD, 99, payload))
        assert D.LINK_HOLD not in port.cmds()[start:]


def test_a_raw_hold_to_the_pinned_chip_still_goes_out():
    port, radio, _ = secured()
    start = len(port.sent)
    radio.link.s.write(D.frame(D.LINK_HOLD, 99, bytes([1])))
    assert (D.LINK_HOLD, bytes([1])) in port.sent[start:]


# ── the exact list on every grant (finding 2) ───────────────────────────────────────────────────────────────────────

def test_a_dedicated_network_link_is_granted_only_the_runs_exact_list():
    _, radio, _ = listed(True)
    net = RadioPort(dedicated=True)
    net.limit, net.hz = ("list", 2), RUN_HZ
    with net_stub(net):
        assert radio.network_link("12.0.0.1").secured
    other = RadioPort(dedicated=True)
    other.limit, other.hz = ("list", 2), (146520000, 446050001)
    with net_stub(other), pytest.raises(H.TxBlockError):
        radio.network_link("12.0.0.1")
    reordered = RadioPort(dedicated=True)
    reordered.limit, reordered.hz = ("list", 2), RUN_HZ[::-1]
    with net_stub(reordered), pytest.raises(H.TxBlockError):
        radio.network_link("12.0.0.1")


def test_a_network_link_never_takes_another_kind_of_image_for_the_dedicated_one():
    _, radio, _ = listed(True)
    net = RadioPort(dedicated=False)
    net.limit = ("list", 2)
    with net_stub(net), pytest.raises(H.TxBlockError):
        radio.network_link("12.0.0.1")


def test_a_block_with_a_list_behind_it_is_not_the_runs_block():
    """The run's own block holds no list: the dedicated image shows what it keeps behind a block"""
    _, radio, _ = secured(RadioPort(dedicated=True))
    net = RadioPort(dedicated=True)
    net.limit, net.hz = ("block", 2), RUN_HZ
    with net_stub(net), pytest.raises(H.TxBlockError):
        radio.network_link("12.0.0.1")


def test_the_proof_reads_the_exact_list_again_on_a_dedicated_image():
    port, radio, _ = listed(True)
    port.hz = (146520000, 446050001)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        radio.link.key("ok")


@pytest.mark.parametrize("dedicated", [True, False], ids=["dedicated", "ordinary"])
def test_a_candidate_of_another_kind_gets_neither_the_list_nor_a_grant(dedicated):
    _, radio, _ = listed(dedicated)
    radio.give_port()
    candidate = RadioPort(dedicated=not dedicated)
    with wired(candidate):
        with pytest.raises(D.DebugLinkError):
            radio.reacquire(1, 0, "the image changed")
    assert not any(not block and hz for block, hz in candidate.limit_writes())
    assert radio.link.closed if hasattr(radio.link, "closed") else True


# ── a transition that is not verified is refused (finding 2, notices) ───────────────────────────────────────────────

def test_a_list_write_that_reads_back_another_list_is_not_confirmed():
    port, radio, _ = secured(RadioPort(dedicated=True))
    radio.test_active = True
    real = port._effect

    def wrong_list(cmd, payload):
        body = real(cmd, payload)
        if cmd == D.RADIO and payload[:1] == bytes([D.OP_TX_LIMIT]) and payload[2] == 2:
            port.hz = (146520000, 446050001)            # the radio kept other frequencies of the same count
        return body

    port._effect = wrong_list
    with pytest.raises(H.TxBlockError):
        radio.tx_gate(True)
    assert not radio.link.secured


# ── the negative control: an authorized transmitting test, and nothing else (finding 5) ─────────────────────────────

def test_the_negative_control_is_allowed_in_a_transmitting_test_only():
    port, radio, _ = secured(RadioPort(dedicated=True))
    radio.test_active = True
    radio.link.tx_limit(mhz=[146.545])
    assert port.limit == ("list", 1)


def test_the_negative_control_stops_with_the_test_that_may_transmit():
    port, radio, _ = secured(RadioPort(dedicated=True))
    radio.test_active = True
    radio.test_active = False
    with pytest.raises(D.DebugLinkError):
        radio.link.tx_limit(mhz=[146.545])
    assert port.limit == ("block", 0)


def test_the_negative_control_keeps_off_the_runs_own_frequencies():
    port, radio, _ = secured(RadioPort(dedicated=True))
    radio.test_active = True
    with pytest.raises(D.DebugLinkError):
        radio.link.tx_limit(mhz=[146.52])
    with pytest.raises(D.DebugLinkError):
        radio.link.tx_limit(mhz=[446.05])
    assert port.limit == ("block", 0)


def test_a_new_link_of_the_radio_inherits_no_negative_control():
    port, radio, _ = secured(RadioPort(dedicated=True))
    radio.test_active = True
    radio.give_port()
    with wired(RadioPort(dedicated=True)) as _:
        radio.reacquire(1, 0, "again")
    radio.test_active = False
    with pytest.raises(D.DebugLinkError):
        radio.link.tx_limit(mhz=[146.545])


# ── an unknown state is no release (finding 6) ──────────────────────────────────────────────────────────────────────

@pytest.mark.parametrize("state", ["?", "", "txx", "TX", "9"])
def test_ptt_release_names_the_states_it_accepts(state):
    class StatePort(RadioPort):
        def _effect(self, cmd, payload):
            body = super()._effect(cmd, payload)
            return body.replace(b"state=idle", f"state={state}".encode()) if cmd == D.GET_VIEW else body

    port, radio, _ = secured()
    port.__class__ = StatePort
    with pytest.raises(D.DebugLinkError):
        radio.link.ptt_release()


@pytest.mark.parametrize("state", ["idle", "rx", "tx_denied"])
def test_ptt_release_accepts_a_receiving_idle_or_denied_radio(state):
    class StatePort(RadioPort):
        def _effect(self, cmd, payload):
            body = super()._effect(cmd, payload)
            return body.replace(b"state=idle", f"state={state}".encode()) if cmd == D.GET_VIEW else body

    port, radio, _ = secured()
    port.__class__ = StatePort
    radio.link.ptt_release()


# ── teardown keeps a dedicated image blocked (finding 7) ────────────────────────────────────────────────────────────

def test_an_ordinary_run_clears_the_limit_it_set_at_its_end():
    port, radio, session = secured()
    assert session.end() is None
    assert port.limit == ("off", 0)


def test_a_dedicated_run_ends_blocked_after_its_list_and_after_its_block():
    for listing in (True, False):
        port, radio, session = secured(RadioPort(dedicated=True))
        if listing:
            radio.test_active = True
            radio.tx_gate(True)
        assert session.end() is None
        assert port.limit == ("block", 0) and port.hz == ()
        assert not radio.tx_limit_on


def test_a_dedicated_run_ends_blocked_when_the_run_stops_at_the_hook_too():
    port, radio, _ = secured(RadioPort(dedicated=True))
    radio.tx_gate_end()
    assert port.limit == ("block", 0)
    assert port.limit_writes()[-1] != (False, ())        # the last request was never the clear


# ── a failed network start still hands the radio back (finding 8, 4) ────────────────────────────────────────────────

def test_the_network_fixture_hands_the_radio_back_when_the_grant_is_refused():
    import test_usb_network as N
    import test_tcp_services as T
    calls = []

    class FakeRadio:
        def __init__(self):
            self.link = type("L", (), {"usb_network": lambda s, on: calls.append(("usb_network", on)),
                                       "close": lambda s: calls.append("close")})()

        def network_link_wait(self, ip, timeout, interval=0.5):
            calls.append(("grant", ip))
            raise H.TxBlockError("no grant")

        def serial_back(self, timeout, what=""):
            calls.append(("serial_back", timeout))
            return True

    radio = FakeRadio()
    with pytest.raises(H.TxBlockError):
        with N.network_session(radio, "12.0.0.1", 5):
            pass
    assert ("serial_back", 20) in calls
    assert T is not None


def test_the_network_fixture_survives_a_refusal_in_the_recovery_too():
    import test_usb_network as N
    calls = []

    class FakeRadio:
        def __init__(self):
            self.link = type("L", (), {"usb_network": lambda s, on: None, "close": lambda s: None})()

        def network_link_wait(self, ip, timeout, interval=0.5):
            calls.append("grant")
            raise H.TxBlockError("no grant")

        def serial_back(self, timeout, what=""):
            calls.append("serial_back")
            return False

    with pytest.raises(AssertionError, match="serial port"):
        with N.network_session(FakeRadio(), "12.0.0.1", 5):
            pass
    assert calls.count("serial_back") == 2 and calls.count("grant") == 2


# ── the orders a run's fixtures can come in ─────────────────────────────────────────────────────────────────────────

STEPS = ("net", "reacquire", "list", "block")


def run_steps(dedicated, order):
    port, radio, session = secured(RadioPort(dedicated=dedicated))
    radio.test_active = True
    ports, links = [port], []
    for step in order:
        try:
            if step == "net":
                net = RadioPort(dedicated=dedicated)
                net.restart()
                ports.append(net)
                with net_stub(net):
                    links.append(radio.network_link("12.0.0.1"))
            elif step == "reacquire":
                radio.give_port()
                cand = RadioPort(dedicated=dedicated)
                cand.restart()
                ports.append(cand)
                with wired(cand):
                    radio.reacquire(1, 0, "order")
            elif step == "list":
                radio.tx_gate(True)
            else:
                radio.tx_gate(False)
        except (D.DebugLinkError, OSError):
            pass
    radio.test_active = False
    return port, ports, radio, session


@pytest.mark.parametrize("dedicated", [True, False], ids=["dedicated", "ordinary"])
@pytest.mark.parametrize("order", list(itertools.permutations(STEPS, 3)), ids="-".join)
def test_no_order_of_steps_lists_a_frequency_the_run_did_not_authorize(dedicated, order):
    port, ports, radio, session = run_steps(dedicated, order)
    current = radio.link.s._port
    for p in ports:
        for block, hz in p.limit_writes():
            if not block and hz:
                assert tuple(hz) == RUN_HZ, f"{order}: a list of {hz}"
        assert p.dedicated == dedicated
    left = session.end()
    # what the run ends with on the radio it holds: a dedicated image blocked, an ordinary one as it started, or a
    # failure the run reports
    assert current.limit[0] == ("block" if dedicated else "off") or left, f"{order}: ended {current.limit}"


# ── the notices (review, standards) ─────────────────────────────────────────────────────────────────────────────────

@pytest.mark.parametrize("name", ["test_control_station", "test_net_services", "test_ppp_link", "test_snmp",
                                  "test_tcp_services", "test_usb_network", "test_usb_network_services"])
def test_a_changed_radiofoundry_file_keeps_its_notice_and_adds_the_maintainers(name):
    """CRUCIBLE.md rule 5: a file we change gets our copyright below the existing lines, never in place of them"""
    import pathlib
    head = pathlib.Path(__file__).with_name(name + ".py").read_text().splitlines()[:4]
    assert head[0] == "# SPDX-License-Identifier: MIT"
    assert head[1] == "# Copyright (c) 2026 The RadioFoundry Authors"
    assert head[2] == "# Copyright (c) 2026 David Behnke"
