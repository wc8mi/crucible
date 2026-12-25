# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""#594 review, finding 1: the host's TX-limit rule against the firmware's own bounded GET_VIEW reply.

The core view of a real radio outgrows one reply (DL_REPLY_MAX), so the firmware cuts it at a whole line and ends it with
`truncated=1` (cmd_get_view, dl_text_view_open and _close). The test TX limit's lines come early in the core section, so a
cut takes the tail and leaves them whole. The simulated radios of the other HIL sims write a short core view and never
meet that cut; these tests do. The bytes come from tests/host/txLimitGetViewDump.c: the real core_section() cut out of
debuglink_view.c, the real test TX limit (tx_limit.c, debuglink_view_txlim.c) and the real reply bound, built as a dedicated
test image (CONFIG_TX_LIMIT_TEST=1) and as an ordinary one, at the longest list (ten frequencies of ten digits). They go
through the real DebugLink, Radio and session over a fake serial port.

Needs a C compiler and make (the host tests' own); without them these skip."""
import shutil
import struct
import subprocess
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import pytest

import hil_config
import hil_session as session
import rfoundry_debug as D
import rfoundry_hil as H
from test_hil_proof_sim import quiet, secured, wired  # noqa: F401  (quiet: the autouse fixture of the proof sims)
from test_hil_round7_sim import PORT, UID, RadioPort

HOST = Path(__file__).resolve().parents[1] / "host"
CORE_INDEX = D.VIEW_SECTIONS.index("core")
WORST_HZ = tuple(4294967290 - i for i in range(10))          # TX_LIMIT_MAX frequencies of ten digits
WORST_MHZ = [hz / 1e6 for hz in WORST_HZ]


@pytest.fixture(scope="module")
def dumps():
    if shutil.which("make") is None or shutil.which("cc") is None:
        H.skip("bench", "needs make and a C compiler (the host tests' own)")
    done = subprocess.run(["make", "-C", str(HOST), "txLimitGetViewDump", "txLimitGetViewDumpOff"],
                          capture_output=True, text=True)
    if done.returncode != 0:
        pytest.fail(f"the host harness did not build:\n{done.stdout[-2000:]}{done.stderr[-2000:]}")

    def run(dedicated, state, block, hz=()):
        exe = HOST / ("txLimitGetViewDump" if dedicated else "txLimitGetViewDumpOff")
        out = subprocess.run([str(exe), str(state), str(int(block)), *map(str, hz)], capture_output=True, text=True,
                             check=True).stdout.strip()
        return bytes.fromhex(out)
    return run


class FirmwarePort(RadioPort):
    """A RadioPort whose core view is the firmware's own reply: the bytes of the host harness for the limit it holds and
    its state. cut: bytes of that reply kept (the firmware's own cut at a line, marked truncated=1 when marked, or a transport
    that lost its end inside a line); state: the view's state number"""

    run = None
    state = None                    # None: follows the key (tx while PTT is down, else idle)
    cut = None
    marked = True                   # a cut at a line is the firmware's own, which ends the reply with truncated=1

    def _effect(self, cmd, payload):
        body = super()._effect(cmd, payload)
        if cmd == D.GET_VIEW and payload[:1] == bytes([CORE_INDEX]):
            state = self.state if self.state is not None else (2 if self.ptt_down else 0)
            reply = FirmwarePort.run(self.dedicated, state, self.limit[0] == "block", self.hz if self.has_limit else ())
            if self.cut is not None:
                reply = reply[:self.cut]
                if self.marked and reply.endswith(b"\n"):
                    reply += b"truncated=1\n"      # the firmware cut it at a line and said so
            return reply[1:]
        return body


@pytest.fixture(params=[True, False], ids=["dedicated", "ordinary"])
def image(request, dumps, monkeypatch):
    FirmwarePort.run = staticmethod(dumps)
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: list(WORST_MHZ))
    return request.param


def firmware(image, **kw):
    return FirmwarePort(dedicated=image, **kw)


def reply_text(raw):
    return raw[6:].decode()


# ── the reply the radio sends ───────────────────────────────────────────────────────────────────────────────────────

def test_the_firmware_cuts_the_core_view_after_the_limit_and_says_so(dumps):
    """The premise: every build's core view outgrows the reply, and the limit's lines are whole before the cut"""
    for dedicated in (True, False):
        for hz in ((), WORST_HZ):
            text = reply_text(dumps(dedicated, 0, False, hz))
            assert text.endswith("truncated=1\n") and len(text) < 1024
            assert text.index("txlim.last_hz=") < text.index("truncated=1")
            assert ("txlim.hz=" in text) == dedicated
            if dedicated:
                assert f"txlim.hz={','.join(map(str, hz))}\n" in text


def test_the_host_reads_the_limit_from_the_cut_reply(dumps, monkeypatch):
    port = RadioPort(dedicated=True)
    for dedicated in (True, False):
        for block, hz in ((True, ()), (False, ()), (False, WORST_HZ[:1]), (False, WORST_HZ), (True, WORST_HZ[:2])):
            raw = dumps(dedicated, 0, block, hz)
            core = D.parse_kv(reply_text(raw))
            assert core["truncated"] == "1"
            test, got = D.txlim_readback(core)
            assert test is dedicated and got == (tuple(hz) if dedicated else None)


# ── the whole run against it: setup, a list, a grant, teardown ──────────────────────────────────────────────────────

def test_setup_a_worst_size_list_and_teardown_against_the_firmware_view(image):
    port, radio, sess = secured(firmware(image))
    assert radio.link.secured and port.limit[0] == "block"
    radio.test_active = True
    radio.tx_gate(True)
    assert port.limit == ("list", 10) and radio.verify_protection()
    if image:
        assert port.hz == WORST_HZ
    assert sess.end() is None
    assert not radio.link.secured or port.limit[0] in ("off", "block")


def test_every_write_is_judged_on_the_firmware_view(image):
    port, radio, _ = secured(firmware(image))
    radio.test_active = True
    radio.tx_gate(True)
    start = len(port.sent)
    radio.link.key("ok")                    # a write: the proof is read again from the cut view first
    assert D.KEY in port.cmds()[start:] and radio.link.secured


def test_ordinary_startup_and_dedicated_boot_block_stand_against_the_firmware_view(image):
    """The radio as it starts: an ordinary image has no limit, a dedicated one is blocked. Both are read, and the session
    blocks the ordinary one before any grant"""
    port = firmware(image)
    assert port.limit == (("block", 0) if image else ("off", 0))
    _, radio, _ = secured(port)
    assert port.limit == ("block", 0) and radio.link.secured


# ── a reply that is not evidence ────────────────────────────────────────────────────────────────────────────────────

def expected_readback(image, port):
    return tuple(port.hz) if image else None


def test_no_cut_of_the_reply_gives_a_wrong_answer(image):
    """Every prefix of the real worst-size reply, as a transport that lost its end would deliver it: either the limit
    read is exactly the radio's, or nothing is read. A cut inside a line is never a number."""
    port, radio, _ = secured(firmware(image))
    radio.test_active = True
    radio.tx_gate(True)
    full = FirmwarePort.run(image, 0, False, port.hz)
    want = (True, WORST_HZ) if image else (False, None)
    accepted = 0
    for cut in range(6, len(full) + 1):
        port.cut = cut
        try:
            core = radio.link.view(["core"])
            got = D.txlim_readback(core)
        except D.DebugLinkError:
            continue
        accepted += 1
        assert got == want, f"cut at {cut} read {got}"
    port.cut = None
    assert accepted >= 1


def test_a_cut_before_the_last_line_of_the_limit_is_no_proof(image):
    port, radio, _ = secured(firmware(image))
    full = FirmwarePort.run(image, 0, True, ())
    text = reply_text(full)
    at = 6 + text.index("txlim.last_hz=") + len("txlim.last_hz=0")      # inside the last line of the limit: no newline yet
    port.cut = at
    with pytest.raises(D.DebugLinkError):
        D.txlim_readback(radio.link.view(["core"]))
    port.cut = 6 + text.index("txlim.refused=")                           # the counters gone: the limit's lines are not all here
    with pytest.raises(D.DebugLinkError):
        D.txlim_readback(radio.link.view(["core"]))


def test_a_view_with_an_unknown_state_is_not_a_release(image):
    """The PTT is released only by a state the view names (idle, rx, tx_denied): `?` is the firmware's word for one it does not"""
    port, radio, _ = secured(firmware(image))
    port.state = 9
    with pytest.raises(D.DebugLinkError):
        radio.link.ptt_release()
    port.state = 2
    with pytest.raises(D.DebugLinkError):
        radio.link.ptt_release()
    port.state = None
    radio.link.ptt_release()


def test_a_same_count_list_is_found_on_a_dedicated_image_and_only_counted_on_an_ordinary_one(image):
    """The dedicated image lists its frequencies, so another list of the same count is a lost proof there; an ordinary image
    shows no frequencies, so only its count can be compared (README, limits of the protocol)"""
    port, radio, _ = secured(firmware(image))
    radio.test_active = True
    radio.tx_gate(True)
    port.hz = tuple(h + 1 for h in port.hz)           # the same count, other frequencies
    start = len(port.sent)
    if image:
        with pytest.raises(D.DebugLinkError, match="not secured"):
            radio.link.key("ok")
        assert D.KEY not in port.cmds()[start:]
    else:
        radio.link.key("ok")                           # not seen: the limit this host cannot read back
        assert D.KEY in port.cmds()[start:]


def test_a_cut_reply_that_keeps_the_whole_limit_is_evidence_and_the_mark_is_not_needed(dumps):
    """The two ways a view is cut. By the firmware, at a line, with truncated=1: the limit's lines are early and whole. By a
    transport, anywhere: a last line without its newline is not a line"""
    raw = dumps(True, 0, False, WORST_HZ)
    text = reply_text(raw)
    whole = text[:text.index("txlim.last_hz=")] + "txlim.last_hz=0\n"
    assert D.txlim_readback(D.parse_view(whole)) == (True, WORST_HZ)
    assert D.txlim_readback(D.parse_view(whole + "mode=fm\n")) == (True, WORST_HZ)
    with pytest.raises(D.DebugLinkError):
        D.txlim_readback(D.parse_view(whole[:-1]))
