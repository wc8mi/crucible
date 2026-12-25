# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""One admission rule for the debug link (DebugLink.admission), checked on the real Radio and DebugLink over a fake
serial port that holds each frame to the rule at the moment it is written:

  - a writer's link sends nothing but LINK_HOLD until the radio confirmed the hold (OK, or "unknown command" from a
    build without LINK_HOLD), at the start, a promotion, a reopening, a recovery and after the idle expiry;
  - a read-only (observer's) link sends only reads and the handback of a hold, never RADIO, KEY, PTT, a register or
    memory write, an RX2 forward, a new hold or a raw byte, and opens the air only with --allow-rf;
  - a candidate link is installed only after it answered a ping, and a radio that refused a watch is
    asked for it again on the next link.

No radio: these run anywhere. Mixed orders of observer, writer, promotion, observing, reopening and recovery run
against the same checker."""
import itertools
import types

import pytest
from _pytest.outcomes import Skipped

import hil_plugin as H
import rfoundry_debug as D
import rfoundry_hil
from test_hil_observe_transport_sim import Config, FakeSerial, end, plain, start, wired  # noqa: F401

PORT = "/dev/crucci-no-radio"
READS = {D.PING, D.VERSION, D.GET_DIAG, D.GET_VIEW, D.INFO_CHIP}
WRITES = [
    (D.RADIO, bytes([1, 2, 3])), (D.KEY, bytes([0, 1, 2])), (D.PTT, bytes([1])), (D.DMR_DATA, bytes([1, 0, 0])),
    (D.REBOOT, bytes(4)), (D.STORAGE, bytes([D.STORAGE_OP_CLAIM])), (D.CHIP_REG, bytes([0, 0, 0x43, 1, 2, 3, 4])),
    (D.CHIP_REG, bytes([0, 0, 0x43, D.CHIP_REG_WRITE | 2, 1, 2])), (D.CHIP_REG, bytes([D.CHIP_SOC, 0, 0, 0, 0])),
    (D.CHIP_REG, bytes([D.CHIP_MEM, 0, 0])), (D.RX2, bytes([D.RX2_OP_FORWARD, D.RADIO, 1])),
    (D.RX2, bytes([D.RX2_OP_INFO])), (D.LINK_HOLD, bytes([1])), (D.LINK_HOLD, bytes([1, 120, 0])),
    (D.DETOUR, bytes([1])), (D.AIR, bytes([1])), (D.READ_MEM, bytes(6)),
]


PROOF_READS = {D.INFO_CHIP, D.GET_VIEW}


class Strict(FakeSerial):
    """FakeSerial that checks the admission rule on every frame, from its own record of the answers: the test fails at
    the write that broke it, not where the run is read afterwards."""

    now = [0.0]                         # the simulated clock, shared (the clock fixture advances it)
    mode = ["writer"]                   # what the next port is opened for

    def __init__(self, answers=None, no_watch=False):
        super().__init__(answers, no_watch)
        self.writer = Strict.mode[0] == "writer"
        self.confirmed = False          # a LINK_HOLD(1) was answered OK, or unknown command
        self.t_ok = 0.0                 # when the last hold was confirmed
        self.hold_asked = False         # a LINK_HOLD(1) went out: the read-only probe is over, and only LINK_HOLD goes before the OK
        self.unsupported = False
        self.read_only = not self.writer
        self.violations = []

    def write(self, data):
        if self.closed:
            raise OSError("port closed")        # as a real serial port does: a closed link sends nothing
        if len(data) < D.HDR or data[0] != D.SOF1 or data[1] != D.SOF2:
            self.raw = getattr(self, "raw", []) + [bytes(data)]       # not a debug link frame: no answer
            return len(data)
        cmd, payload = data[2], bytes(data[6:6 + (data[4] | (data[5] << 8))])
        if cmd == D.LINK_HOLD:
            if payload[:1] == b"\x01" and self.read_only:
                self.violations.append("hold taken on a read-only link")
            if payload[:1] == b"\x01":
                self.hold_asked = True
        elif self.writer and not self.confirmed:
            # the candidate is read first, read-only (its chip's UID), and only then asks for the hold: after the first
            # LINK_HOLD nothing but LINK_HOLD goes out until the radio confirms it
            # (the chip's identity read before a handback is the one read that may follow the first ask: a hold that was
            # asked for is let go of only on the chip it was asked of)
            if (self.hold_asked and cmd != D.INFO_CHIP) or cmd not in READS:
                self.violations.append(f"command 0x{cmd:02X} before the hold was confirmed")
        elif self.writer and not self.read_only and not self.unsupported and D.time.monotonic() - self.t_ok > 21 \
                and cmd not in PROOF_READS:         # the proof's own reads go to the endpoint before any renewal (DebugLink._check_proof)
            self.violations.append(f"command 0x{cmd:02X} on a hold last confirmed {D.time.monotonic() - self.t_ok:.0f} s ago")
        elif cmd not in READS | {D.CHIP_REG} and not self.writer:
            self.violations.append(f"command 0x{cmd:02X} on an observer's port")
        n_before = len(self.sent)
        super().write(data)
        if cmd == D.LINK_HOLD and payload[:1] == b"\x01" and len(self.sent) > n_before:
            # what was answered: the FakeSerial queued status in self.out; read it back without consuming
            st = self.out[HDR_STATUS] if len(self.out) > HDR_STATUS else None
            if st in (D.ST_OK, D.ST_UNKNOWN_CMD):
                self.confirmed, self.t_ok = True, D.time.monotonic()
            self.unsupported = st == D.ST_UNKNOWN_CMD
        if cmd == D.LINK_HOLD and payload[:1] == b"\x00":
            # a handback ends the acquisition: the next one begins, as the first did, with the chip's read-only identity read
            # (a hold is a write to whoever answers, so the port reads the chip before it asks again). Within an acquisition
            # nothing but LINK_HOLD still goes out after the first ask.
            self.confirmed, self.hold_asked = False, False


HDR_STATUS = D.HDR      # the first payload byte of an answer frame is its status


@pytest.fixture
def clock(monkeypatch):
    """One simulated clock for the debug link and the Radio: a look at it is 1 ms later, a sleep as long as it says, and
    a lost answer times out at once. Tests move it with clock[0] += seconds."""
    t = [1000.0]

    def monotonic():
        t[0] += 0.001
        return t[0]
    fake = types.SimpleNamespace(monotonic=monotonic, sleep=lambda x: t.__setitem__(0, t[0] + x),
                                 strftime=D.time.strftime)
    monkeypatch.setattr(D, "time", fake)
    monkeypatch.setattr(rfoundry_hil, "time", fake)
    monkeypatch.setattr(FakeSerial, "on_idle", lambda: t.__setitem__(0, t[0] + 0.6))
    return t


quick_time = clock


class Ports(list):
    """The ports opened, in order, and the LINK_HOLD answers each opening gets"""
    hold_answers = None


@pytest.fixture(autouse=True)
def strict(monkeypatch, wired):             # noqa: F811  (wired: the fixture set-up's patches)
    Strict.mode[0] = "writer"
    ports = Ports()

    def serial_for_url(url, baud, timeout=None):
        a = ports.hold_answers
        step = a[min(len(ports), len(a) - 1)] if a else []
        ports.append(Strict({D.LINK_HOLD: list(step)}))
        return ports[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)
    yield ports
    bad = [(i, v) for i, p in enumerate(ports) for v in p.violations]
    assert not bad, bad


def per_open(ports, *steps):
    """The LINK_HOLD answers of each port opened from now on (the last list repeats)"""
    ports.hold_answers = [list(s) for s in steps]


def radio(cfg=None, mode="writer"):
    Strict.mode[0] = mode
    return start(H.radio if mode == "writer" else H.observer_link, cfg or Config())


# ── acquisition: nothing but LINK_HOLD before the radio confirms ───────────────────────────────────────────────────

@pytest.mark.parametrize("answers", [[D.ST_BUSY] * 9, [D.ST_BAD_ARG] * 9, ["lost"] * 9,
                                     [D.ST_BUSY, D.ST_BAD_ARG, "lost"] * 3, [D.ST_UNAVAILABLE] * 9])
def test_a_writer_never_sends_a_frame_before_the_hold_is_confirmed(strict, answers):
    per_open(strict, answers)
    with pytest.raises(Skipped, match="not reachable"):
        radio()
    s = strict[0]
    # the chip's UID is read first and the link pinged, both read-only; from the first LINK_HOLD on, nothing but the
    # hold and its chip reads (no PING, no RADIO)
    first = s.cmds().index(D.LINK_HOLD)
    assert s.closed and s.cmds()[:3] == [D.INFO_CHIP, D.GET_VIEW, D.PING] and D.RADIO not in s.cmds(), s.sent
    assert set(s.cmds()[first:]) <= {D.INFO_CHIP, D.GET_VIEW, D.LINK_HOLD}, s.sent


@pytest.mark.parametrize("answers", [[D.ST_BUSY], ["lost"], [D.ST_BAD_ARG, D.ST_BUSY]])
def test_a_hold_confirmed_on_a_later_try_comes_before_every_other_frame(strict, answers):
    per_open(strict, answers + [D.ST_OK])
    g, r = radio()
    s = strict[0]
    first_other = next(i for i, (c, _) in enumerate(s.sent) if c != D.LINK_HOLD)
    assert all(c == D.LINK_HOLD for c, _ in s.sent[:first_other]) and r.link._held
    end(g)


def test_a_direct_radio_after_busy_sends_no_write(strict):
    per_open(strict, [D.ST_BUSY] * 9)
    with pytest.raises(D.DebugLinkError, match="not confirmed"):
        rfoundry_hil.Radio(PORT)
    assert D.RADIO not in strict[0].cmds() and strict[0].closed


def test_a_link_that_wants_a_hold_refuses_a_request_at_the_port_until_confirmed(strict):
    per_open(strict, [D.ST_BUSY] * 9)
    link = D.DebugLink(PORT, timeout=1.5)               # the open asks once and gets busy
    with pytest.raises(D.DebugLinkError, match="not confirmed|not sent"):
        link.request(D.RADIO, bytes([1, 2]))
    with pytest.raises(D.DebugLinkError, match="not sent"):
        link.s.write(D.frame(D.RADIO, 9, bytes([1, 2])))        # a raw frame is held to the same rule
    assert D.RADIO not in strict[0].cmds()
    link.close()


def test_a_raw_non_frame_write_on_a_writers_link_is_refused(strict):
    g, r = radio()
    with pytest.raises(D.DebugLinkError, match="exactly one complete frame"):
        r.link.s.write(b"\xe0\x00")                   # an MMDVM byte pair: the radio's parser keeps a partial frame across writes
    assert getattr(strict[0], "raw", []) == []
    end(g)


# ── the answer replaces the state: unknown command and bad argument ───────────────────────────────────────────────

def test_unknown_command_after_an_expiry_leaves_no_stale_hold(strict, clock):          # noqa: F811
    g, r = radio()
    L = r.link
    assert L._held
    clock[0] += 61
    strict[0].answers[D.LINK_HOLD] = [D.ST_UNKNOWN_CMD]
    r.ping()                                            # the renewal finds a build without LINK_HOLD
    assert L._hold_unsupported and not L._held
    clock[0] += 61
    r.ping()                                            # unsupported is never renewed or gated
    assert strict[0].cmds().count(D.LINK_HOLD) == 2
    end(g)


def test_a_bad_argument_after_unknown_command_is_not_stuck_as_unsupported(strict):
    g, r = radio()
    L = r.link
    strict[0].answers[D.LINK_HOLD] = [D.ST_UNKNOWN_CMD, D.ST_BAD_ARG]
    L.hold(True)
    assert L._hold_unsupported and not L._held
    L.hold(True)
    assert not L._hold_unsupported and not L._held and L._hold_wanted
    strict[0].answers[D.LINK_HOLD] = [D.ST_BAD_ARG] * 9       # and the radio keeps refusing: nothing goes out
    with pytest.raises(D.DebugLinkError, match="not sent"):
        L.s.write(D.frame(D.RADIO, 3, bytes([1])))
    strict[0].answers[D.LINK_HOLD] = [D.ST_OK]
    L.hold(True)
    assert L._held and not L._hold_unsupported
    end(g)


# ── handback ──────────────────────────────────────────────────────────────────────────────────────────────────────

def test_release_is_the_one_frame_a_read_only_link_may_send_beyond_reads(strict):
    g, r = radio()
    r.observing(True)
    r.link.release()                                    # the handback of the hold the link has
    assert strict[0].sent[-1] == (D.LINK_HOLD, bytes([0])) and not r.link._held
    r.observing(False)
    end(g)


# ── recovery: only a pinged candidate is installed, and a refused watch is asked for again ──────────────────

def test_released_installs_a_link_only_after_it_answered_a_ping(strict, quick_time):    # noqa: F811
    g, r = radio()
    old = r.link
    # the second port's ping is lost: that candidate is closed, the third one is installed
    real = D.serial.serial_for_url

    def lossy(url, baud, timeout=None):
        p = real(url, baud, timeout)
        if len(strict) == 2:
            p.answers[D.PING] = ["lost"]
        return p
    D.serial.serial_for_url = lossy
    try:
        with r.released():
            pass
    finally:
        D.serial.serial_for_url = real
    assert strict[1].closed and not r.link.s._port.closed and r.link is not old
    assert D.PING in r.link.s._port.cmds()
    end(g)


def test_released_never_installs_a_link_that_does_not_answer(strict, quick_time):       # noqa: F811
    g, r = radio()
    real = D.serial.serial_for_url

    def mute(url, baud, timeout=None):
        p = real(url, baud, timeout)
        p.answers[D.PING] = ["lost"] * 9
        return p
    D.serial.serial_for_url = mute
    try:
        with pytest.raises(D.DebugLinkError, match="did not come back"):
            with r.released():
                pass
    finally:
        D.serial.serial_for_url = real
    assert all(p.closed for p in strict[1:])
    # the radio did not come back: its link is the closed one, so the end cannot confirm the PTT released and says so
    # (the cached block is no evidence of that), and nothing goes out on the closed port
    with pytest.raises(pytest.fail.Exception, match="PTT not confirmed released"):
        next(g)


@pytest.mark.parametrize("how", ["reacquire", "released", "reconnect"])
def test_a_watchless_build_is_asked_for_the_watch_again_on_every_reopening(strict, how, clock, quick_time):  # noqa: F811
    real = D.serial.serial_for_url

    def no_watch(url, baud, timeout=None):
        p = real(url, baud, timeout)
        p.no_watch = True
        return p
    D.serial.serial_for_url = no_watch
    try:
        g, r = radio()
        assert r.link._held
        if how == "reacquire":
            r.link.close()
            r.reacquire(2, 0, "a test")
        elif how == "released":
            with r.released():
                pass
        else:
            r.reconnect(timeout=5)
        later = strict[1:]
        assert later, how
        for p in later:
            takes = [len(pl) for c, pl in p.sent if c == D.LINK_HOLD and pl[:1] == b"\x01"]
            assert takes == [3, 1] * (len(takes) // 2) and takes, p.sent    # asked again, then taken plain
        end(g)
    finally:
        D.serial.serial_for_url = real


def test_a_failed_rehold_on_the_same_port_sends_no_ping(strict, quick_time):           # noqa: F811
    g, r = radio()
    per_open(strict, [], [D.ST_BUSY] * 9, [])           # the reopening's first port is never held, then it is
    r.reconnect(timeout=30)
    failed = strict[1]
    # the candidate's chip is read first, read-only (PING, INFO_CHIP); once it asks for the hold nothing but LINK_HOLD goes out
    first = failed.cmds().index(D.LINK_HOLD)
    assert set(failed.cmds()[:first]) <= READS and set(failed.cmds()[first:]) == {D.LINK_HOLD, D.INFO_CHIP}, failed.sent
    # the one read after the first ask is the chip's identity, directly before each hold frame (every attempt, a take or a
    # handback, goes to the chip it was pinned for)
    tail = failed.sent[first:]
    for i, (c, _) in enumerate(tail):
        if c == D.INFO_CHIP:
            assert i + 1 < len(tail) and tail[i + 1][0] == D.LINK_HOLD, tail
    assert failed.closed and r.link.s._port is strict[-1] and r.link._held
    end(g)


# ── the observer: read-only at the port, whatever calls ───────────────────────────────────────────────────────────

@pytest.mark.parametrize("cmd,payload", WRITES, ids=[f"{c:02x}-{p.hex()}" for c, p in WRITES])
def test_the_observer_cannot_send_anything_but_a_read(strict, cmd, payload):
    g, r = radio(mode="observer")
    sent = len(strict[0].sent)
    with pytest.raises(D.DebugLinkError, match="read-only|no hold"):
        r.link.request(cmd, payload)
    with pytest.raises(D.DebugLinkError, match="read-only"):
        r.link.s.write(D.frame(cmd, 5, payload))
    assert len(strict[0].sent) == sent, strict[0].sent
    end(g)


def test_the_observer_cannot_write_raw_bytes_or_hold_through_the_link_api(strict):
    g, r = radio(mode="observer")
    with pytest.raises(D.DebugLinkError, match="read-only"):
        r.link.s.write(b"\xe0\x00\x01")
    with pytest.raises(D.DebugLinkError, match="no hold"):
        r.link.hold(True)
    with pytest.raises(D.DebugLinkError, match="no hold"):
        r.link.acquire()
    with pytest.raises(D.DebugLinkError, match="read-only"):
        r.link.tx_limit(block=True)
    with pytest.raises(D.DebugLinkError, match="read-only"):
        r.link.key("ok")
    assert set(strict[0].cmds()) <= READS
    end(g)


def test_the_observer_reads_what_the_filter_test_needs(strict):
    g, r = radio(mode="observer")
    r.ping()
    r.version()
    r.link.chip_reg(0, 0x43)                            # a register read
    r.link.chip_reg_bytes(0, 0x43, 2)
    r.link.diag()
    r.view(["core"])
    assert set(strict[0].cmds()) <= READS | {D.CHIP_REG}
    end(g)


def test_an_observer_over_the_air_needs_the_rf_opt_in(strict, monkeypatch):
    opened = []

    class Port:
        def write(self, d):
            opened.append(d)
            return len(d)

        def close(self):
            pass

    stub = types.SimpleNamespace(DmripError=RuntimeError, parse_spec=lambda p: (1,), load_key=lambda rid, k: b"k",
                                 DmripPort=lambda spec, key: Port())
    monkeypatch.setattr(D, "dmrip_module", lambda: stub)
    with pytest.raises(D.DebugLinkError, match="--allow-rf"):
        D.DebugLink("dmrip:1", read_only=True)
    with pytest.raises(D.DebugLinkError, match="--allow-rf"):
        rfoundry_hil.Radio("dmrip:1", observe=True)         # no run option: the opt-in is off
    assert not opened
    cfg = types.SimpleNamespace(getoption=lambda name, default=None: name == "--allow-rf")
    monkeypatch.setattr(rfoundry_hil.hil_config if hasattr(rfoundry_hil, "hil_config") else __import__("hil_config"),
                        "CONFIG", cfg, raising=False)
    link = D.DebugLink("dmrip:1", read_only=True, air_ok=True)          # allowed: still reads only
    with pytest.raises(D.DebugLinkError, match="read-only"):
        link.request(D.RADIO, bytes([1]))
    assert not opened


def test_a_run_option_does_not_reach_an_observer_on_the_cable(strict, monkeypatch):
    g, r = radio(mode="observer")
    with pytest.raises(D.DebugLinkError, match="read-only"):
        r.link.request(D.PTT, bytes([1]))
    end(g)


# ── mixed orders: every frame of every order is held to the rule by Strict ────────────────────────────────────────

STEPS = ["observer", "writer", "observe_on", "observe_off", "released", "reconnect", "expire", "read", "write"]


def run_order(strict, clock, order):                                    # noqa: F811
    cfg = Config()
    gens, r, observing = [], None, False
    for step in order:
        if step in ("observer", "writer"):
            if step == "observer" and r is None:
                Strict.mode[0] = "observer"
                g, r = start(H.observer_link, cfg)
                gens.append(g)
            elif step == "writer" and not observing:
                Strict.mode[0] = "writer"
                for p in strict:                # a promoted link is a writer's from its first frame on
                    if not p.closed:
                        p.writer, p.read_only = True, False
                g, r = start(H.radio, cfg)
                gens.append(g)
        elif r is None:
            continue
        elif step == "observe_on" and not observing:
            r.observing(True)
            observing = True
            for p in strict:
                p.read_only = True
        elif step == "observe_off" and observing:
            r.observing(False)
            observing = False
            for p in strict:
                p.read_only = not p.writer
        elif step == "expire":
            clock[0] += 61
        elif step == "read":
            r.ping()
        elif step == "write" and not observing and r._writer:
            r.link.tx_limit(block=True)
        elif step in ("released", "reconnect") and not observing:
            Strict.mode[0] = "writer" if r._writer else "observer"
            if step == "released":
                with r.released():
                    pass
            else:
                r.reconnect(timeout=5)
    for g in reversed(gens):
        try:
            next(g)
        except StopIteration:
            pass


@pytest.mark.parametrize("order", [
    ("observer", "read", "writer", "expire", "write", "released", "write", "reconnect", "write"),
    ("writer", "observer", "observe_on", "expire", "read", "observe_off", "write", "expire", "write"),
    ("observer", "observe_on", "read", "observe_off", "writer", "observe_on", "expire", "read", "observe_off",
     "write"),
    ("observer", "writer", "released", "observe_on", "read", "observe_off", "reconnect", "expire", "write"),
    ("writer", "expire", "released", "expire", "reconnect", "write", "observer", "observe_on", "read"),
])
def test_mixed_orders_keep_the_rule_on_every_frame(strict, clock, quick_time, order):   # noqa: F811
    run_order(strict, clock, order)


def test_every_short_order_keeps_the_rule(strict, clock, quick_time):                  # noqa: F811
    # the exhaustive part: all orders of four steps that start an observer or a writer
    frames, reopened = 0, 0
    for order in itertools.product(["observer", "writer"], STEPS, STEPS, STEPS):
        strict.clear()
        clock[0] = 1000.0
        run_order(strict, clock, order)
        bad = [(order, i, v) for i, p in enumerate(strict) for v in p.violations]
        assert not bad, bad
        frames += sum(len(p.sent) for p in strict)
        reopened += len(strict) > 1
    assert frames > 5000 and reopened > 100, (frames, reopened)      # the orders do run


# ── round 2: a fresh hold for every write, the air on a link already open, a watch refused at a renewal ──────────

def test_diagnostic_raw_bytes_renew_a_stale_hold_first_and_only_in_the_explicit_mode(strict, clock, monkeypatch):
    monkeypatch.setattr(D.serial, "Serial", Strict)         # the stand-in port is the local serial device here
    g, r = radio()
    s = strict[0]
    clock[0] += 25                                      # the radio may have let go: nothing goes out on that hold
    with r.link.diagnostic_raw(8):
        r.link.s.write(b"\x55\x55\x55")
    holds_before_raw = [c for c, _ in s.sent if c != D.GET_VIEW]    # the proof's reads come first, then the renewal
    assert holds_before_raw[-1] == D.LINK_HOLD and s.raw == [b"\x55\x55\x55"], s.sent
    with pytest.raises(D.DebugLinkError, match="exactly one complete frame"):
        r.link.s.write(b"\x55")                         # the mode ended with its block
    clock[0] += 25
    s.answers[D.LINK_HOLD] = [D.ST_BUSY] * 9
    n = len(s.sent)
    with pytest.raises(D.DebugLinkError, match="not confirmed"):
        with r.link.diagnostic_raw(8):                  # no confirmation: not a byte reaches the port
            r.link.s.write(b"\x55")
    with pytest.raises(D.DebugLinkError, match="not confirmed"):
        r.link.s.write(D.frame(D.RADIO, 7, bytes([1])))
    # reads (the chip, the proof's views) and the renewal attempts go out; no raw byte and no RADIO frame does
    assert s.raw == [b"\x55\x55\x55"] and all(c in (D.LINK_HOLD, D.GET_VIEW, D.INFO_CHIP) for c, _ in s.sent[n:]), s.sent[n:]
    assert D.RADIO not in [c for c, _ in s.sent[n:]], s.sent[n:]
    s.answers[D.LINK_HOLD] = []                         # the radio answers again: the handback at the end is confirmed
    end(g)


def test_a_stale_hold_blocks_a_direct_exchange_too(strict, clock):
    g, r = radio()
    clock[0] += 25
    strict[0].answers[D.LINK_HOLD] = [D.ST_BAD_ARG] * 9
    n = len(strict[0].sent)
    with pytest.raises(D.DebugLinkError):
        r.link._exchange(D.RADIO, bytes([1]), 0.5)
    assert D.RADIO not in strict[0].cmds()[n:]
    strict[0].answers[D.LINK_HOLD] = []             # answered again: the handback at the end is confirmed
    end(g)


def test_an_already_open_air_link_is_read_only_without_the_rf_opt_in(strict, monkeypatch):
    port = FakeSerial()
    link = D.DebugLink("air", s=port, read_only=True)
    link.air = True                                     # the transport turned out to be over the air
    for call in (lambda: link.ping(), lambda: link.view(["core"]), lambda: link.s.write(b"x")):
        with pytest.raises(D.DebugLinkError, match="--allow-rf"):
            call()
    assert port.sent == []
    link.air_ok = True                                  # the run opted in: reads only
    link.ping()
    with pytest.raises(D.DebugLinkError, match="read-only"):
        link.request(D.RADIO, bytes([1]))
    assert port.cmds() == [D.PING]


def test_the_observer_reads_the_run_option_again_when_it_starts_observing(strict, monkeypatch):
    g, r = radio(mode="observer")
    r.link.air = True
    cfg = types.SimpleNamespace(getoption=lambda name, default=None: False)
    import hil_config
    monkeypatch.setattr(hil_config, "CONFIG", cfg, raising=False)
    r.observing(True)
    sent = len(strict[0].sent)
    with pytest.raises(D.DebugLinkError, match="--allow-rf"):
        r.ping()
    assert len(strict[0].sent) == sent
    r.link.air = False
    end(g)


@pytest.mark.parametrize("how", ["reacquire", "released", "reconnect"])
def test_a_watch_refused_at_a_renewal_is_asked_for_again_on_the_next_link(strict, how, clock):
    g, r = radio()
    first = strict[0]
    assert holds_of(first) == [WATCH]                   # the open took the watch
    first.no_watch = True                               # the radio now answers unavailable to a watched hold
    clock[0] += 25
    r.ping()                                            # the renewal falls back to the plain hold
    assert holds_of(first)[-1] == PLAIN_HOLD
    if how == "reacquire":
        r.link.close()
        r.reacquire(2, 0, "a test")
    elif how == "released":
        with r.released():
            pass
    else:
        r.reconnect(timeout=5)
    for p in strict[1:]:
        assert holds_of(p)[:1] == [WATCH], p.sent            # the new link asks the watch again
    end(g)


@pytest.mark.parametrize("how", ["reacquire", "released", "reconnect"])
def test_a_watch_the_owner_set_off_stays_off_on_the_next_link(strict, how, clock):
    g, r = radio()
    r.link.hold_watch_s = 0
    if how == "reacquire":
        r.link.close()
        r.reacquire(2, 0, "a test")
    elif how == "released":
        with r.released():
            pass
    else:
        r.reconnect(timeout=5)
    later = [p for p in strict[1:] if holds_of(p)]
    assert later, how
    for p in later:
        assert holds_of(p)[0] == PLAIN_HOLD, p.sent
    end(g)


WATCH = bytes([1, 120, 0])
PLAIN_HOLD = bytes([1])


def holds_of(s):
    return [p for c, p in s.sent if c == D.LINK_HOLD]
