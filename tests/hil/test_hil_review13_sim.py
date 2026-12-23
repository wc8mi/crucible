# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 13's findings on #594 (independent review of 6513706dc), asserted over fakes: no radio, no network, no port.

1. The two txLimitView host binaries are prerequisites of `make run`, so a clean build compiles them.
2. The existing boot and hotspot diagnostics (bad CRC, oversized request, MMDVM/CPS/KISS noise during a hold) run on a
   gated link through the constrained diagnostic mode, and nothing else with a start-of-frame byte does.
3. The shared recovery follows an address change (the control station's reset) with a verified link and a confirmed
   serial return.
4. The out-of-run frequency refusal is covered offline only: no HIL test installs or keys on a list miss."""
import os
import re
import struct
from unittest.mock import patch

import pytest

import hil_config
import rfoundry_debug as D
import rfoundry_hil as H
from test_hil_proof_sim import secured
from test_hil_review12_sim import NetRadio, UdpFake
from test_hil_round7_sim import RadioPort

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))


@pytest.fixture(autouse=True)
def offline(monkeypatch):
    monkeypatch.setattr(H.time, "sleep", lambda _: None)
    monkeypatch.setattr(D.time, "sleep", lambda _: None)
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: [146.52])


# ── 1. the host Makefile ───────────────────────────────────────────────────────────────────────────────────────────

def test_the_tx_limit_view_binaries_are_prerequisites_of_run():
    text = open(os.path.join(ROOT, "tests", "host", "Makefile")).read()
    assert re.search(r"^run: txLimitViewTest txLimitViewOffTest$", text, re.M)
    assert "./txLimitViewTest\n\t./txLimitViewOffTest" in text
    # the line comes after the rules that build them, and not as part of a TESTS list that run already expanded
    assert text.index("run: txLimitViewTest txLimitViewOffTest") > text.index("TESTS   += txLimitViewTest txLimitViewOffTest")


# ── 2. the existing diagnostics on a gated link ────────────────────────────────────────────────────────────────────

class NoisyPort(RadioPort):
    """The radio's port, which also takes bytes that are not a frame: they are recorded, and the parser's answer to a
    rejected frame (an error frame, status 5 bad CRC, status 6 too long) is queued as the firmware sends it"""

    def __init__(self, *a, **k):
        super().__init__(*a, **k)
        self.raw = []

    def flush(self):
        pass

    def write(self, data):
        if D.scan_frames(data):
            return super().write(data)
        self.raw.append(bytes(data))
        if data[:2] == bytes([D.SOF1, D.SOF2]):
            n = data[4] | (data[5] << 8)
            self.out += D.frame(D.CMD_ERROR, data[3], bytes([6 if n > 64 else 5]))
        return len(data)


@pytest.fixture
def noisy(monkeypatch):
    monkeypatch.setattr(D.serial, "Serial", NoisyPort)          # the stand-in is the local serial device
    port = NoisyPort()
    _, radio, _ = secured(port)
    return port, radio


def test_the_boot_bad_crc_diagnostic_runs_on_the_gated_link(noisy):
    from test_boot import test_unknown_command_and_bad_crc
    port, radio = noisy
    request = radio.link.request

    def unknown(cmd, *a, **k):
        from test_boot import UNUSED_COMMAND
        if cmd == UNUSED_COMMAND:
            raise D.DebugLinkError("unknown command", status=1)
        return request(cmd, *a, **k)

    radio.link.request = unknown
    test_unknown_command_and_bad_crc(radio)
    assert len(port.raw) == 1 and D.scan_frames(port.raw[0]) == []      # one frame, its CRC wrong: nothing could run it
    assert port.raw[0][:2] == bytes([D.SOF1, D.SOF2]) and port.raw[0].count(bytes([D.SOF1])) == 1


def test_the_boot_oversized_request_diagnostic_runs_on_the_gated_link(noisy):
    from test_boot import test_oversized_request_rejected
    port, radio = noisy
    test_oversized_request_rejected(radio)
    assert len(port.raw) == 1 and len(port.raw[0]) == D.HDR
    assert (port.raw[0][4] | port.raw[0][5] << 8) > 64


def test_the_hotspot_hold_diagnostic_runs_on_the_gated_link(noisy):
    from test_hotspot import test_debug_hold_keeps_the_port
    port, radio = noisy
    radio.features = lambda: {"HOTSPOT"}
    radio.wait_for = lambda *a, **k: {"hostlink": "idle", "hostlink.noise_bytes": "1"}
    radio.view = lambda *a, **k: {"hostlink": "idle", "hostlink.noise_bytes": "9"}
    test_debug_hold_keeps_the_port(radio)
    assert port.raw == [bytes([0xE0, 3, 0]), b"C\x00", bytes([0xC0, 0x00])]
    assert all(D.SOF1 not in w for w in port.raw)


def diag(radio, writes, **kw):
    with radio.link.diagnostic_raw(sum(map(len, writes)), **kw):
        for w in writes:
            radio.link.s.write(w)


def crc_frame(good=False, payload=b"x", cmd=0x33):
    f = bytearray(D.frame(D.PING, cmd, payload))
    if not good:
        f[-1] ^= 0xFF
    return bytes(f)


def test_the_malformed_kinds_are_off_unless_named(noisy):
    port, radio = noisy
    for w, why in ((crc_frame(), "start-of-frame"), (struct.pack("<BBBBH", D.SOF1, D.SOF2, 1, 0x44, 65), "start-of-frame")):
        with pytest.raises(D.DebugLinkError, match=why):
            diag(radio, [w])
    assert port.raw == []


@pytest.mark.parametrize("bad", [
    crc_frame() + crc_frame(),                                      # two frames
    crc_frame() + b"\x00",                                          # trailing bytes
    b"\x00" + crc_frame(),                                          # leading bytes
    crc_frame()[:-1],                                               # a frame cut short: the parser keeps it
    crc_frame(payload=b"x" * 65),                                   # an in-range CRC frame with a payload past the limit
    bytes([D.SOF1, D.SOF2, 1, 0x44, 65, 0]) + b"\x00",              # the oversized header plus more
    bytes([D.SOF1, D.SOF2, 1, 0x44, 64, 0]),                        # a header whose length the parser accepts
    bytes([D.SOF1, D.SOF2, 1, 0x44]),                               # a header cut before its length
    bytes([D.SOF1, D.SOF2, 1, 0x44, 65, 0, D.SOF1]),
    D.frame(D.PING, 3, b"")[:5],
    bytes([D.SOF1]),
    crc_frame(payload=bytes([D.SOF1, D.SOF2, 0, 0, 0, 0, 0, 0])),   # a second start of frame inside the payload
])
def test_no_other_start_of_frame_write_is_admitted_even_with_both_kinds_named(noisy, bad):
    port, radio = noisy
    with pytest.raises(D.DebugLinkError):
        diag(radio, [bad], malformed=("bad_crc", "too_long"))
    assert port.raw == []


def test_a_named_kind_admits_only_itself_and_spends_the_budget(noisy):
    port, radio = noisy
    f = crc_frame()
    with pytest.raises(D.DebugLinkError, match="start-of-frame"):
        diag(radio, [struct.pack("<BBBBH", D.SOF1, D.SOF2, 1, 0x44, 65)], malformed=("bad_crc",))
    with pytest.raises(D.DebugLinkError, match="start-of-frame"):
        diag(radio, [f], malformed=("too_long",))
    with pytest.raises(D.DebugLinkError, match="budget"):
        with radio.link.diagnostic_raw(len(f) - 1, malformed=("bad_crc",)):
            radio.link.s.write(f)
    assert port.raw == []
    diag(radio, [f], malformed=("bad_crc",))
    assert port.raw == [f]


@pytest.mark.parametrize("kinds", [("nonsense",), ("bad_crc", "x"), "bad_crc", None])
def test_unknown_malformed_kinds_are_refused(noisy, kinds):
    _, radio = noisy
    with pytest.raises(D.DebugLinkError):
        with radio.link.diagnostic_raw(8, malformed=kinds):
            pass


def test_the_malformed_kinds_need_the_block_and_a_serial_device_and_end_with_the_mode(noisy):
    port, radio = noisy
    f = crc_frame()
    with radio.link.diagnostic_raw(len(f), malformed=("bad_crc",)):
        pass
    with pytest.raises(D.DebugLinkError):
        radio.link.s.write(f)                   # the mode has ended with its kinds
    radio.link.secure(False)
    with pytest.raises(D.DebugLinkError):
        with radio.link.diagnostic_raw(len(f), malformed=("bad_crc",)):
            pass
    assert port.raw == []


# ── 3. the shared recovery follows an address change ───────────────────────────────────────────────────────────────

class Moved:
    """The control station's case: the radio's address changes at its next poll after a settings reset, so the old
    endpoint answers no more and the new one does. serial returns once a switch reached the radio at a live address"""

    def __init__(self, fail_first_switch=False):
        self.calls = []
        self.live = "192.168.10.1"
        self.serial = False
        self.switch_dead = fail_first_switch
        self.link = type("L", (), {"usb_network": lambda s, on: None, "close": lambda s: None})()

    def endpoint(self, addr):
        outer = self

        class U:
            def usb_network(self, on):
                outer.calls.append(("switch", addr))
                if addr != outer.live:
                    raise D.DebugLinkError("no answer")
                if outer.switch_dead:
                    outer.switch_dead = False
                    raise D.DebugLinkError("lost")
                outer.serial = True

            def close(self):
                pass
        return U()

    def network_link_wait(self, ip, timeout, interval=0.5):
        self.calls.append(("grant", ip))
        return self.endpoint(ip) if ip == self.live else None

    def serial_back(self, timeout, what=""):
        self.calls.append(("serial_back", timeout))
        return self.serial

    def reset(self, link):
        self.calls.append("reset")
        self.live = "12.0.0.7"                  # the DMR ID address, from the next poll


def session(radio, **kw):
    first = radio.endpoint("192.168.10.1")
    first.usb_network = lambda on: (_ for _ in ()).throw(D.DebugLinkError("lost"))      # the body's handback fails
    waits = [first]
    real = radio.network_link_wait
    radio.network_link_wait = lambda ip, t, interval=0.5: waits.pop(0) if waits else real(ip, t, interval)
    with H.network_session(radio, "192.168.10.1", 1, also=("12.0.0.7",), reset=radio.reset, **kw):
        pass


def test_the_fallback_switches_before_it_resets_and_the_serial_return_is_confirmed():
    radio = Moved()
    session(radio)
    assert "reset" not in radio.calls                                       # the endpoint was known: switch first
    assert ("switch", "192.168.10.1") in radio.calls and radio.serial


def test_the_fallback_follows_the_address_after_a_reset_and_tries_the_alternate():
    radio = Moved(fail_first_switch=True)                                   # the first switch is lost: settings are next
    radio.calls = []
    radio.serial_back = lambda timeout, what="": (radio.calls.append(("serial_back", timeout)) or radio.serial)
    session(radio)
    assert "reset" in radio.calls and ("grant", "12.0.0.7") in radio.calls
    assert ("switch", "12.0.0.7") in radio.calls and radio.serial
    # the alternate was probed through the verified grant, and the end was a confirmed serial return
    assert radio.calls[-1][0] == "serial_back"


def test_persistent_grant_refusal_with_no_serial_port_ends_as_a_cleanup_failure():
    radio = NetRadio(serial_back=(False,) * 8, wait=[H.TxBlockError("no grant")] * 8)
    with pytest.raises(AssertionError, match="serial port"):
        with H.network_session(radio, "192.168.10.1", 1, also=("12.0.0.7",), reset=lambda l: None):
            pass
    assert ("udp_switch", False) not in radio.calls                          # nothing was sent to an unproven radio
    assert [c for c in radio.calls if isinstance(c, tuple) and c[0] == "grant"]


def test_a_foreign_radio_at_the_alternate_address_is_never_switched():
    radio = NetRadio(serial_back=(False,) * 8, wait=[UdpFake([]), H.ForeignRadio("another chip")] * 4)
    with pytest.raises(AssertionError, match="serial port"):
        with H.network_session(radio, "192.168.10.1", 1, also=("12.0.0.7",), reset=lambda l: None):
            pass


def test_the_control_station_recovery_still_resets_and_restores_over_serial():
    text = open(os.path.join(HERE, "test_control_station.py")).read()
    assert "reset=lambda link: link.usb_net_settings()" in text and "restore=lambda r: r.link.usb_net_settings()" in text


# ── 4. the frequency refusal is offline ────────────────────────────────────────────────────────────────────────────

def test_the_hil_tx_limit_test_has_no_list_miss_branch():
    text = open(os.path.join(HERE, "test_radio_features.py")).read()
    body = text[text.index("def test_tx_limit("):]
    body = body[:body.index("\n\n\n")]
    assert "tx_limit(block=True)" in body and '"list"' not in body and "tx_gate(True)\n            refused" not in body
    assert "tx_limit_list" not in text and "set_tx_limit(" not in text


def test_the_offline_host_test_covers_the_refusal_with_the_real_state_machine():
    text = open(os.path.join(ROOT, "tests", "host", "radioFeaturesTest.c")).read()
    assert re.search(r"tx_limit|txlim|TX_LIMIT", text)
