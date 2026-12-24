# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The bounded microphone over (DebugLink.mic_over), over the admission sim's strict serial stand-in: the actual test
entry point (test_mic_uart_inject) against a fake radio, and every way the over must refuse, stop and clean up. The
stand-in records each raw write with the baud rate and whether the radio was keyed. No radio: these run anywhere."""
import types

import pytest
from _pytest.outcomes import Skipped

import hil_config
import rfoundry_debug as D
import rfoundry_hil as H
import test_hil_admission_sim as A
import test_mic_uart_inject as M
from test_hil_admission_sim import radio as admitted_radio, end, strict, clock, wired  # noqa: F401

Link = D.DebugLink
BURST = Link.MIC_BURST
TX_GATE = H.Radio.tx_gate          # the real one: the admission sim's set-up stands a stub in for it


class MicSerial(A.Strict):
    """The strict stand-in as a local serial device, with line settings and ways for the line to fail"""

    def __init__(self, answers=None, no_watch=False):
        self.baudrate, self.write_timeout = 115200, None
        super().__init__(answers, no_watch)
        self.lines = []             # (bytes, baud, keyed) of every write that is not a frame
        self.fail = []              # one per raw write to come: None, "short", an exception
        self.flush_error = None
        self.stuck = False          # a release is answered and the key stays down

    def write(self, data):
        if data[:2] != bytes([D.SOF1, D.SOF2]):
            how = self.fail.pop(0) if self.fail else None
            if isinstance(how, BaseException):
                raise how
            self.lines.append((bytes(data), self.baudrate, getattr(self, "ptt_down", False)))
            return len(data) // 2 if how == "short" else len(data)
        assert self.baudrate == 115200, "a frame at the pattern's baud rate"
        return super().write(data)

    def body(self, cmd, payload):
        down = getattr(self, "ptt_down", False)
        out = super().body(cmd, payload)
        if cmd == D.PTT and self.stuck and down:
            self.ptt_down = True
        return out

    def flush(self):
        if self.flush_error:
            raise self.flush_error
        D.time.sleep(len(BURST) * 10 / Link.MIC_BAUD)

    def reset_input_buffer(self):
        self.out = bytearray()


@pytest.fixture(autouse=True)
def rig_run(monkeypatch, clock):            # noqa: F811
    monkeypatch.setattr(A, "Strict", MicSerial)
    monkeypatch.setattr(D.serial, "Serial", MicSerial)
    monkeypatch.setattr(M, "time", D.time)
    config = types.SimpleNamespace(option=types.SimpleNamespace(tx_mhz=[146.52], dmr_freq=146.52),
                                   getoption=lambda name, default=None: {"--allow-rf": True, "--mic-inject": True,
                                                                         "--dmr-freq": 146.52}.get(name, default))
    monkeypatch.setattr(hil_config, "CONFIG", config)       # the run's TX guard judges the over's PTT
    return config


def grant_list(r, s):
    s.limit = ("list", 1)
    r.link.secure(True, {"uid": (0x1111, 0x2222, 0x3333), "txlim": "list", "n": 1,
                         "uptime_ms": int(r.link.view(["link"])["uptime_ms"])})


@pytest.fixture
def keyed(strict):                          # noqa: F811
    g, r = admitted_radio()
    s = strict[0]
    grant_list(r, s)
    yield r, s
    s.stuck = False
    end(g)


def keys(s):
    return [p[0] for c, p in s.sent if c == D.PTT]


def assert_ended(r, s):
    """The port's settings back, the key up, the link answering and nothing raw admitted any more"""
    assert (s.baudrate, s.write_timeout) == (115200, None) and not s.ptt_down and r.link._mic is None
    assert keys(s)[-1] == 0
    r.link.ping()
    with pytest.raises(D.DebugLinkError, match="exactly one complete frame"):
        r.link.s.write(BURST)


def a_whole_over(r, s):
    n = len(s.lines)
    with r.link.mic_over() as mic:
        for _ in range(Link.MIC_BURSTS):
            mic.burst()
    assert s.lines[n:] == [(BURST, Link.MIC_BAUD, True)] * Link.MIC_BURSTS
    assert_ended(r, s)


def test_the_microphone_test_runs_through_the_bounded_over(keyed, monkeypatch, rig_run, capsys):
    r, s = keyed
    real = r.view
    stats = iter([3, 3, 30])          # the build check, the quiet over, the injected one

    def view(sections):
        if list(sections) != ["dmr_tx_audio"]:
            return real(sections)
        level = next(stats)
        return {f"voice.tx_mic_{k}": str(v) for k, v in
                (("level_db", level), ("spread_db", 20 if level > 9 else 0), ("zc", 20), ("blocks", 100))}
    monkeypatch.setattr(r, "view", view)
    before = len(keys(s))
    monkeypatch.setattr(r, "find_channel", lambda *a, **k: None)
    monkeypatch.setattr(r, "lowest_power", lambda: None)
    monkeypatch.setattr(r, "version", lambda: {"board": next(iter(M.INJECT_BOARDS))})
    assert A.plain(M.injectable)(r, rig_run) is None
    M.test_mic_uart_inject(r, None, rig_run)
    assert s.lines == [(BURST, Link.MIC_BAUD, True)] * Link.MIC_BURSTS      # the quiet over sent none
    assert keys(s)[before:] == [1, 0, 1, 0]
    assert all(int.from_bytes(p[1:3], "little") == int(Link.MIC_OVER_S * 1000)
               for c, p in s.sent if c == D.PTT and p[0])
    assert r.link.secured
    assert_ended(r, s)


def test_the_over_takes_its_proof_from_the_run_s_tx_gate(strict):           # noqa: F811
    g, r = admitted_radio()
    s = strict[0]
    assert TX_GATE(r, True) is True             # the step the radio fixture takes for a test that may transmit
    assert r.link._proof["txlim"] == "list" and s.limit == ("list", 1)
    a_whole_over(r, s)
    assert TX_GATE(r, False) is True
    with pytest.raises((D.DebugLinkError, rfoundry_error()), match="transmit|TX|not sent"):
        with r.link.mic_over():
            raise AssertionError("the over opened on a blocked radio")
    end(g)


def test_the_opt_in_and_the_transport_come_first(keyed, monkeypatch, rig_run):
    r, s = keyed
    before = keys(s)
    off = types.SimpleNamespace(getoption=lambda name, default=None: False)
    with pytest.raises(Skipped, match=r"\[opt_in\]"):
        A.plain(M.injectable)(r, off)
    monkeypatch.setattr(D.serial, "Serial", type("Other", (), {}))     # a URL, UDP or a stand-in port
    with pytest.raises(Skipped, match=r"\[bench\]"):
        A.plain(M.injectable)(r, rig_run)
    with pytest.raises(D.DebugLinkError, match="local serial"):
        with r.link.mic_over():
            pass
    assert keys(s) == before and not s.lines


@pytest.mark.parametrize("attr,value", [("gated", False), ("read_only", True), ("air", True)])
def test_only_a_gated_writing_link_on_a_cable(keyed, monkeypatch, attr, value):
    r, s = keyed
    before = keys(s)
    with monkeypatch.context() as m:
        m.setattr(r.link, attr, value)
        with pytest.raises(D.DebugLinkError, match="gated"):
            with r.link.mic_over():
                pass
    assert keys(s) == before and not s.lines


@pytest.mark.parametrize("how", ["no_proof", "blocked", "limit_changed", "restarted", "not_in_list"])
def test_no_over_without_a_current_transmit_list(keyed, monkeypatch, rig_run, how):
    r, s = keyed
    if how == "no_proof":
        r.link.secure(False)
    elif how == "blocked":
        s.limit = ("block", 0)
        r.link.proof_update(txlim="block", n=0)
    elif how == "limit_changed":
        s.limit = ("block", 0)
    elif how == "restarted":
        D.time.sleep(60)
        s.uptime_ms = 100
    else:
        rig_run.option.tx_mhz = [433.0]
    with pytest.raises((D.DebugLinkError, rfoundry_error()), match="transmit|TX|not sent"):
        with r.link.mic_over():
            raise AssertionError("the over opened")
    assert 1 not in keys(s) and not s.lines and (s.baudrate, s.write_timeout) == (115200, None)


def rfoundry_error():
    return H.RigError


@pytest.mark.parametrize("data", [BURST[:-1], BURST + b"\x55", b"\x00" * len(BURST), b"\x55", b"",
                                  D.frame(D.PING, 9, b""), D.frame(D.RADIO, 9, bytes([1])), D.frame(D.PTT, 9, bytes([1]))])
def test_any_other_write_revokes_the_over(keyed, data):
    r, s = keyed
    with r.link.mic_over() as mic:
        mic.burst()
        n = len(s.sent)
        with pytest.raises(D.DebugLinkError, match="microphone pattern not sent"):
            r.link.s.write(data)
        with pytest.raises(D.DebugLinkError, match="microphone pattern not sent"):
            mic.burst()
        assert len(s.sent) == n
    assert len(s.lines) == 1
    a_whole_over(r, s)


def test_the_budget_is_the_overs_bursts(keyed):
    r, s = keyed
    with r.link.mic_over() as mic:
        for _ in range(Link.MIC_BURSTS):
            mic.burst()
        with pytest.raises(D.DebugLinkError, match="spent"):
            mic.burst()
    assert len(s.lines) == Link.MIC_BURSTS
    with pytest.raises(D.DebugLinkError, match="closed"):
        mic.burst()
    a_whole_over(r, s)


@pytest.mark.parametrize("wait", [Link.MIC_OVER_S - 0.1, Link.MIC_OVER_S + 5])
def test_no_burst_past_the_timed_ptt(keyed, wait):
    r, s = keyed
    with r.link.mic_over() as mic:
        D.time.sleep(wait)
        with pytest.raises(D.DebugLinkError, match="past the timed PTT"):
            mic.burst()
    assert not s.lines
    a_whole_over(r, s)


@pytest.mark.parametrize("how", ["revoked", "new_proof", "changed_proof", "port", "baud", "read_only", "identity"])
def test_a_lost_proof_or_a_changed_link_stops_the_over(keyed, how):
    r, s = keyed
    wrapper = r.link.s
    with r.link.mic_over() as mic:
        mic.burst()
        if how == "revoked":
            r.link.secure(False)
        elif how == "new_proof":
            r.link.secure(True, dict(r.link._proof))
        elif how == "changed_proof":
            r.link.proof_update(n=2)
        elif how == "port":
            r.link.s = D._AdmittedPort(s, r.link)
        elif how == "baud":
            s.baudrate = 115200
        elif how == "read_only":
            r.link.read_only = True
        else:
            r.link._identity_lost = "another chip answers"
        with pytest.raises(D.DebugLinkError, match="not sent"):
            mic.burst()
        r.link.read_only, r.link._identity_lost, r.link.s = False, None, wrapper
    assert len(s.lines) == 1 and (s.baudrate, s.write_timeout) == (115200, None) and not s.ptt_down
    grant_list(r, s)
    a_whole_over(r, s)


@pytest.mark.parametrize("how", ["short", OSError("write failed"), D.serial.SerialTimeoutException("write timeout"),
                                 KeyboardInterrupt(), "flush"])
def test_a_failed_or_partial_write_ends_clean(keyed, how):
    r, s = keyed
    want = D.DebugLinkError if how == "short" else OSError if how == "flush" else type(how)
    with pytest.raises(want):
        with r.link.mic_over() as mic:
            if how == "flush":
                s.flush_error = OSError("drain failed")
            else:
                s.fail = [how]
            mic.burst()
    s.flush_error = None
    assert_ended(r, s)
    a_whole_over(r, s)


def test_a_lost_key_up_reply_releases_and_sends_no_pattern(keyed):
    r, s = keyed
    s.answers[D.PTT] = ["lost"]
    with pytest.raises(D.DebugLinkError):
        with r.link.mic_over():
            raise AssertionError("the over opened")
    assert not s.lines
    assert_ended(r, s)
    a_whole_over(r, s)


def test_a_release_that_cannot_be_proven_takes_the_grant_back(keyed):
    r, s = keyed
    with pytest.raises(D.DebugLinkError, match="did not end cleanly"):
        with r.link.mic_over() as mic:
            s.stuck = True
            mic.burst()
    assert not r.link.secured and (s.baudrate, s.write_timeout) == (115200, None)
    with pytest.raises(D.DebugLinkError):
        with r.link.mic_over():
            pass
    s.stuck, s.ptt_down = False, False
    grant_list(r, s)
    a_whole_over(r, s)
