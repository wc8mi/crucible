# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Send cutoffs and hold tracking on the debug link (docs/spec/debuglink.md, "Send cutoffs"): nothing is sent from a
request's cutoff on, whatever prepared or retried the send, and a refused send leaves no state behind, unlike one that
went and lost its answer. Fake ports and a fake clock, no radio: tools/ci.sh runs them."""
import contextlib
import struct
import time

import pytest

import hil_config
import rfoundry_debug as D
import rfoundry_hil as H

dmrip = D.dmrip_module()

NO_ANSWER = None        # a fake radio takes the frame and says nothing


class Clock:
    def __init__(self):
        self.now = 1000.0

    def monotonic(self):
        return self.now

    def sleep(self, seconds):
        self.now += seconds


@pytest.fixture
def clock(monkeypatch):
    c = Clock()
    monkeypatch.setattr(time, "monotonic", c.monotonic)
    monkeypatch.setattr(time, "sleep", c.sleep)
    return c


@pytest.fixture(autouse=True)
def plain_link(monkeypatch):
    """rfoundry_hil, imported by other tests of a run, makes every link ask for a link watch: these start without"""
    monkeypatch.setattr(D.DebugLink, "hold_watch_s", 0)


class Port:
    """A radio on a fake serial port. answers[cmd]: statuses given out in turn (then ST_OK); NO_ANSWER is silence"""

    def __init__(self, clock, answers=None):
        self.clock = clock
        self.answers = {c: list(v) for c, v in (answers or {}).items()}
        self.sent = []          # (cmd, payload, time of the write)
        self.rx = bytearray()
        self.closed = False
        self.delay = 0.0        # the answer comes this long after the write

    def write(self, data):
        cmd, seq = data[2], data[3]
        payload = bytes(data[6:-2])
        self.sent.append((cmd, payload, self.clock.now))
        queue = self.answers.get(cmd)
        status = queue.pop(0) if queue else D.ST_OK
        self.clock.now += self.delay
        if status is not NO_ANSWER:
            self.rx += D.frame(cmd | 0x80, seq, bytes([status]) + (payload if cmd == D.PING else b""))
        return len(data)

    def read(self, n=1):
        if not self.rx:
            self.clock.now += 0.1
        out = bytes(self.rx[:n])
        del self.rx[:n]
        return out

    @property
    def in_waiting(self):
        return len(self.rx)

    def close(self):
        self.closed = True

    def cmds(self):
        return [c for c, _, _ in self.sent]

    def holds(self):
        return [p for c, p, _ in self.sent if c == D.LINK_HOLD]


def cross_on(monkeypatch, clock, when, at):
    """Framing is preparation: the clock moves to `at` while the frame `when(cmd, payload)` picks is built"""
    encode = D.frame

    def framing(cmd, seq, payload=b""):
        data = encode(cmd, seq, payload)
        if when(cmd, bytes(payload)):
            clock.now = at
        return data

    monkeypatch.setattr(D, "frame", framing)


def refused(call):
    try:
        call()
    except D.SendCutoff:
        return True
    return False


# ── DMRIP: the cutoff at each datagram ──
# phase: (the preparation the clock crosses in, datagrams sent when it is early, when it is late)
PHASES = {"hello": (1, 2, 0), "second hello": (2, 3, 1), "request": (1, 1, 0), "resend": (2, 2, 1),
          "recovery hello": (3, 4, 2), "BUSY request": (2, 2, 1)}


@pytest.mark.parametrize("late", [False, True])
@pytest.mark.parametrize("phase", PHASES)
def test_dmrip_socket_boundary(clock, monkeypatch, late, phase):
    target, early_count, late_count = PHASES[phase]
    deadline = clock.now + 10
    sent, prepared, went = [], [], []
    initial_hello = phase in ("hello", "second hello")

    class Socket:
        def sendto(self, data, addr):
            sent.append(clock.now - deadline)

    raw = dmrip.DmripPort("dmrip:123@127.0.0.1:3333", b"x" * 16, tries=2, sock=Socket())
    raw.nonce = 0 if initial_hello else 1
    link = D.DebugLink(s=raw, port="fake-air")
    link.air = True

    def prepare(key, flags, rid, nonce, counter, chunk, body):
        prepared.append(body)
        if len(prepared) == target:
            clock.now = deadline + (0.001 if late else -0.001)
        return len(prepared)

    replied = False

    def receive(_):
        nonlocal replied
        if phase in ("resend", "second hello") and len(prepared) == 1:
            return None
        if phase == "recovery hello" and len(prepared) < 3:
            return None
        if (initial_hello or phase == "recovery hello") and not replied:
            replied = True
            return dmrip.F_HELLO, raw.radio_id, 2, 0, 0, prepared[-1]
        req = prepared[-1]
        status = D.ST_BUSY if phase == "BUSY request" and len(prepared) == 1 else D.ST_OK
        answer = D.frame(D.PING | 0x80, req[3], bytes([status]) + req[6:-2])
        return dmrip.F_REPLY, raw.radio_id, raw.nonce, raw.counter, 1, answer

    # Only the datagram's preparation and the receive are replaced: the send, HELLO and retry loops are the real ones
    monkeypatch.setattr(dmrip, "seal", prepare)
    monkeypatch.setattr(raw, "_recv", receive)
    error = None
    try:
        link.request(D.PING, b"ping", until=deadline, busy_wait=20, sent=lambda: went.append(len(sent)))
    except D.DebugLinkError as e:
        error = e
    assert (error is not None) == late
    # A refused resend of a request that went is a lost answer, not "not sent"
    assert isinstance(error, D.SendCutoff) == (late and phase not in ("resend", "recovery hello"))
    assert all(t < 0 for t in sent)
    assert len(sent) == (late_count if late else early_count)
    # sent() is the request's own datagram, never a HELLO: what a caller accounts for as maybe taken
    request_went = not late or phase in ("resend", "recovery hello", "BUSY request")
    assert bool(went) == request_went
    assert raw.before_send is None


def test_dmrip_recovery_refusal_keeps_session(clock, monkeypatch):
    """A recovery HELLO refused at the cutoff leaves the session's nonce, so a restart is still noticed next time"""
    class Socket:
        def sendto(self, data, addr):
            pass

    raw = dmrip.DmripPort("dmrip:123@127.0.0.1:3333", b"x" * 16, tries=1, sock=Socket())
    raw.nonce = 7
    link = D.DebugLink(s=raw, port="fake-air")

    def silence(end):
        clock.now = end
        return None

    monkeypatch.setattr(raw, "_recv", silence)
    with pytest.raises(D.DebugLinkError, match="not sent again") as e:
        link.request(D.PING, b"ping", until=clock.now + 1)
    assert not isinstance(e.value, D.SendCutoff) and raw.nonce == 7


def test_dmrip_unbounded_resends_as_before(clock, monkeypatch):
    sent = []

    class Socket:
        def sendto(self, data, addr):
            sent.append(data)

    raw = dmrip.DmripPort("dmrip:123@127.0.0.1:3333", b"x" * 16, tries=3, sock=Socket())
    raw.nonce = 7

    def receive(end):
        if len(sent) < 3:
            clock.now = end + 100
            return None
        req = D.frame(D.PING, 1, b"ping")
        return dmrip.F_REPLY, raw.radio_id, 7, raw.counter, 1, D.frame(D.PING | 0x80, req[3], b"\x00ping")

    monkeypatch.setattr(raw, "_recv", receive)
    D.DebugLink(s=raw).ping(b"ping")
    assert len(sent) == 3 and raw.stats["resent"] == 2


# ── the watched take, then the plain one ──
@pytest.mark.parametrize("late", [False, True])
def test_refused_watch_then_plain_cutoff(clock, monkeypatch, late):
    port = Port(clock, {D.LINK_HOLD: [D.ST_UNAVAILABLE]})     # a build without the link watch
    link = D.DebugLink(s=port)
    link.hold_watch_s = 3
    deadline = clock.now + 1
    link.hold_until = link.hold_retry_until = deadline
    cross_on(monkeypatch, clock, lambda cmd, p: cmd == D.LINK_HOLD and p == b"\x01",
             deadline + (0.001 if late else -0.001))
    assert link.hold(True) == (not late)
    assert all(t < deadline for _, _, t in port.sent)
    assert (link._held, link._hold_maybe) == (not late, False)
    clock.now = deadline + 0.5
    link.close()                                              # the handback goes after the deadline, if owed
    assert port.holds().count(b"\x00") == (0 if late else 1) and port.closed


# ── what a refused request leaves for its caller ──
@pytest.mark.parametrize("late", [False, True])
def test_refused_block_reports_nothing_sent(clock, monkeypatch, late):
    """A renewal on the way uses up the time: the change behind it must not be accounted as maybe made"""
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.hold(True)
    clock.now += 25                                           # the hold is due for renewal
    deadline = clock.now + 1
    before = len(port.sent)
    went = []
    cross_on(monkeypatch, clock, lambda cmd, p: cmd == D.LINK_HOLD, deadline + (0.001 if late else -0.001))
    block = (D.RADIO, bytes([D.OP_TX_LIMIT, 1, 0]))
    assert refused(lambda: link.request(*block, until=deadline, sent=lambda: went.append(1))) == late
    assert port.cmds()[before:] == ([] if late else [D.LINK_HOLD, D.RADIO])
    assert went == ([] if late else [1])


def test_lost_reply_is_sent(clock):
    port = Port(clock, {D.RADIO: [NO_ANSWER]})
    went = []
    with pytest.raises(D.DebugLinkError) as e:
        D.DebugLink(s=port).request(D.RADIO, bytes([D.OP_TX_LIMIT, 1, 0]), until=clock.now + 0.5,
                                    sent=lambda: went.append(1))
    assert not isinstance(e.value, D.SendCutoff) and went == [1]


# ── BUSY retries ──
@pytest.mark.parametrize("bounds, late", [("until", False), ("until", True), ("exchange_until", False),
                                          ("exchange_until", True), ("unbounded", True)])
def test_busy_send_window(clock, monkeypatch, bounds, late):
    port = Port(clock, {D.PING: [D.ST_BUSY]})
    link = D.DebugLink(s=port)
    end_busy = clock.now + 0.05
    if bounds == "exchange_until":
        link.exchange_until = clock.now + 5
    cross_on(monkeypatch, clock, lambda cmd, p: cmd == D.PING and len(port.sent) == 1,
             end_busy + (0.001 if late else -0.001))
    got = refused(lambda: link.request(D.PING, b"ping", until=clock.now + 5 if bounds == "until" else None,
                                       busy_wait=0.05))
    assert got == (bounds != "unbounded" and late)
    assert len(port.sent) == (1 if got else 2)


@pytest.mark.parametrize("late", [False, True])
def test_retry_until_bounds_retries_only(clock, late):
    port = Port(clock, {D.PING: [D.ST_BUSY]})
    link = D.DebugLink(s=port)
    link.retry_until = clock.now + (0.01 if late else 1)
    port.delay = 0.02
    assert refused(lambda: link.request(D.PING, b"ping")) == late
    assert len(port.sent) == (1 if late else 2)


def test_udp_busy_retry_cutoff(clock):
    class Sock:
        def __init__(self):
            self.port = Port(clock, {D.PING: [D.ST_BUSY]})

        def sendto(self, data, addr):
            self.port.write(data)

        def recvfrom(self, n):
            clock.now += 0.1
            if not self.port.rx:
                raise OSError("timed out")
            out = bytes(self.port.rx)
            self.port.rx.clear()
            return out, None

        def close(self):
            pass

    udp = D.UdpPort.__new__(D.UdpPort)
    udp.addr, udp.sock, udp.pending = ("192.0.2.1", 3334), Sock(), bytearray()
    link = D.DebugLink(s=udp)
    link.retry_until = clock.now + 0.01
    assert refused(lambda: link.request(D.PING, b"ping"))
    assert len(udp.sock.port.sent) == 1


# ── scopes ──
def test_nested_scope_only_tightens(clock):
    port = Port(clock)
    link = D.DebugLink(s=port)
    with link.bounded(clock.now + 1):
        with link.bounded(clock.now + 100):
            clock.now += 2
            assert refused(lambda: link.ping(until=clock.now + 100))
    assert port.sent == []
    link.ping()                                               # the scope is gone with its block


def test_answer_on_the_way_is_taken(clock):
    port = Port(clock)
    port.delay = 5
    assert D.DebugLink(s=port).request(D.PING, b"ping", until=clock.now + 1)[1] == b"ping"


def test_unbounded_sends_at_any_time(clock):
    port = Port(clock, {D.PING: [D.ST_BUSY, D.ST_BUSY]})
    clock.now = 1e9
    D.DebugLink(s=port).ping()
    assert len(port.sent) == 3


def test_cleanup_sends_past_the_link_bounds(clock):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.exchange_until = link.retry_until = clock.now - 1
    with link.bounded(clock.now - 1):
        assert refused(link.ping)
        with link.cleanup():
            link.ping()
            assert refused(lambda: link.ping(until=clock.now))   # a bound named for this send still holds
        assert refused(link.ping)
    assert port.cmds() == [D.PING]


def test_letting_go_is_cleanup_inside_a_bounded_scope(clock):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.hold(True)
    with link.bounded(clock.now - 1):
        assert link.hold(False)
    assert port.holds() == [b"\x01", b"\x00"]


def test_first_take_refused_at_exchange_until(clock):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.exchange_until = clock.now - 1
    assert not link.hold(True)
    link.close()
    assert port.sent == []


# ── hold renewals ──
@pytest.mark.parametrize("late", [False, True])
def test_renewal_inherits_the_request_cutoff(clock, monkeypatch, late):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.hold(True)
    clock.now += 25
    deadline = clock.now + 1
    before = len(port.sent)
    cross_on(monkeypatch, clock, lambda cmd, p: cmd == D.LINK_HOLD, deadline + (0.001 if late else -0.001))
    assert refused(lambda: link.ping(until=deadline)) == late
    assert port.cmds()[before:] == ([] if late else [D.LINK_HOLD, D.PING])
    assert link._held and not link._hold_maybe


def test_hold_retry_until_stops_renewals_only(clock):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.hold_retry_until = clock.now + 10
    assert link.hold(True)                                    # the first take is not a retry
    clock.now += 25
    link.ping()
    assert port.cmds() == [D.LINK_HOLD, D.PING] and link._held
    link.close()
    assert port.holds()[-1] == b"\x00"


# ── lost answers and handbacks ──
def test_lost_take_is_handed_back_past_the_deadline(clock):
    port = Port(clock, {D.LINK_HOLD: [NO_ANSWER]})
    link = D.DebugLink(s=port)
    link.exchange_until = clock.now + 1
    assert not link.hold(True)
    assert (link._held, link._hold_maybe) == (False, True)
    clock.now += 100
    link.close()
    assert port.holds() == [b"\x01", b"\x00"] and not link._hold_maybe


@pytest.mark.parametrize("answer", [D.ST_UNAVAILABLE, D.ST_BAD_ARG])
def test_refused_take_owes_nothing(clock, answer):
    port = Port(clock, {D.LINK_HOLD: [answer]})
    link = D.DebugLink(s=port)
    assert not link.hold(True)
    link.close()
    assert port.holds() == [b"\x01"]


def test_refused_take_keeps_an_earlier_lost_one(clock):
    port = Port(clock, {D.LINK_HOLD: [NO_ANSWER, D.ST_BUSY]})
    link = D.DebugLink(s=port)
    link.hold(True)
    link.hold(True)
    assert link._hold_maybe


def test_unanswered_handback_is_tried_again_at_close(clock):
    port = Port(clock, {D.LINK_HOLD: [D.ST_OK, NO_ANSWER, NO_ANSWER, NO_ANSWER]})
    link = D.DebugLink(s=port)
    link.hold(True)
    assert not link.hold(False)
    assert (link._held, link._hold_maybe) == (False, True)
    link.close()
    assert port.holds()[1:] == [b"\x00"] * 4 and not link._hold_maybe


# ── sent(): nothing of the caller's between the cutoff check and the send ──
def transport(clock, kind):
    """(the fake radio, what a DebugLink talks to) for each transport"""
    port = Port(clock)
    if kind == "serial":
        return port, port
    if kind == "udp":
        class Socket:
            def sendto(self, data, addr):
                port.write(data)

            def recvfrom(self, n):
                return port.read(n), None

        udp = D.UdpPort.__new__(D.UdpPort)
        udp.addr, udp.sock, udp.pending = ("192.0.2.1", 3334), Socket(), bytearray()
        return port, udp

    class Socket:
        def sendto(self, data, addr):
            port.write(data)

        def close(self):
            port.close()

    air = dmrip.DmripPort("dmrip:123@192.0.2.1", b"x" * 16, sock=Socket())
    air.nonce = 2
    air._recv = lambda end: (dmrip.F_REPLY, air.radio_id, air.nonce, air.counter, 1, port.read(2048))
    return port, air


TRANSPORTS = ["serial", "udp", "dmrip"]


@pytest.mark.parametrize("late", [False, True])
@pytest.mark.parametrize("kind", TRANSPORTS)
def test_slow_sent_cannot_delay_the_send(clock, monkeypatch, kind, late):
    monkeypatch.setattr(dmrip, "seal", lambda *args: args[-1])
    port, wire = transport(clock, kind)
    link = D.DebugLink(s=wire)
    link.air = kind == "dmrip"
    deadline = clock.now + 1
    went = []

    def account():
        went.append(len(port.sent))
        clock.now = deadline + (0.001 if late else -0.001)

    assert link.request(D.PING, b"sample", until=deadline, sent=account)[1] == b"sample"
    assert went == [1] and port.sent[0][2] < deadline


@pytest.mark.parametrize("kind", TRANSPORTS)
@pytest.mark.parametrize("error", [RuntimeError, D.DebugLinkError])
def test_sent_error_is_the_callers_after_the_hold_is_tracked(clock, monkeypatch, kind, error):
    monkeypatch.setattr(dmrip, "seal", lambda *args: args[-1])
    port, wire = transport(clock, kind)
    link = D.DebugLink(s=wire)
    link.air = kind == "dmrip"

    def fail():
        raise error("accounting failed")

    with pytest.raises(error, match="accounting failed") as e:
        link.request(D.LINK_HOLD, b"\x01", sent=fail)
    assert type(e.value) is error and link._held
    assert link.ping() >= 0                                   # the link is still usable


# ── LINK_HOLD through request() ──
@pytest.mark.parametrize("answer, owed", [(D.ST_OK, True), (NO_ANSWER, True), (D.ST_UNAVAILABLE, False),
                                          (D.ST_BAD_ARG, False)])
def test_typed_take_is_tracked(clock, answer, owed):
    port = Port(clock, {D.LINK_HOLD: [answer]})
    link = D.DebugLink(s=port)
    deadline = clock.now + 1
    with link.bounded(deadline):
        if answer == D.ST_OK:
            link.request(D.LINK_HOLD, b"\x01")
        else:
            with pytest.raises(D.DebugLinkError):
                link.request(D.LINK_HOLD, b"\x01")
    clock.now = deadline + 1
    link.close()
    assert port.holds() == [b"\x01", b"\x00"] if owed else port.holds() == [b"\x01"]


@pytest.mark.parametrize("bound", ["until", "exchange_until", "hold_until"])
def test_refused_typed_take_owes_nothing(clock, bound):
    port = Port(clock)
    link = D.DebugLink(s=port)
    until = None
    if bound == "until":
        until = clock.now - 1
    else:
        setattr(link, bound, clock.now - 1)
    assert refused(lambda: link.request(D.LINK_HOLD, b"\x01", until=until))
    link.close()
    assert port.sent == []


def test_typed_retake_uses_the_retake_cutoff(clock):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.hold_until = clock.now + 1
    link.hold_retry_until = clock.now + 10
    link.request(D.LINK_HOLD, b"\x01")
    clock.now += 5
    link.request(D.LINK_HOLD, b"\x01")
    clock.now += 10
    assert refused(lambda: link.request(D.LINK_HOLD, b"\x01"))
    assert port.holds() == [b"\x01"] * 2


@pytest.mark.parametrize("answer, owed", [(D.ST_OK, False), (NO_ANSWER, True), (D.ST_BUSY, True),
                                          (D.ST_BAD_ARG, True), (D.ST_UNAVAILABLE, True),
                                          (D.ST_UNKNOWN_CMD, False)])
def test_typed_release(clock, answer, owed):
    port = Port(clock, {D.LINK_HOLD: [D.ST_OK, answer]})
    link = D.DebugLink(s=port)
    link.request(D.LINK_HOLD, b"\x01")
    clock.now += 25                                           # a release must not retake first
    try:
        link.request(D.LINK_HOLD, b"\x00", busy_wait=0)
    except D.DebugLinkError:
        assert answer != D.ST_OK
    assert port.holds() == [b"\x01", b"\x00"]
    assert (link._held, link._hold_maybe) == (False, owed)
    link.close()
    assert len(port.holds()) == (3 if owed else 2)


def test_busy_handback_is_tried_again(clock):
    port = Port(clock, {D.LINK_HOLD: [D.ST_OK, D.ST_BUSY]})
    link = D.DebugLink(s=port)
    link.hold(True)
    assert link.hold(False)
    assert port.holds() == [b"\x01", b"\x00", b"\x00"] and not link._hold_maybe


# ── the HIL guard's record of a Tier III system ──
def t3_system(listen_only):
    p = bytearray(11)
    p[0] = H.T3_OP_SYSTEM
    struct.pack_into("<H", p, 9, H.T3_OPT_LISTEN_ONLY if listen_only else 0)
    return bytes(p)


def t3_ctrl(hz):
    p = bytearray(11)
    p[0] = H.T3_OP_CTRL
    struct.pack_into("<I", p, 7, hz)
    return bytes(p)


class IdleT3(D.DebugLink):
    def view(self, sections):
        return {"t3.on": "0"}


def t3_rig(clock, monkeypatch):
    monkeypatch.setattr(hil_config, "CONFIG", None)
    port = Port(clock)
    return port, IdleT3(s=port)


def lose_next(port, answer=NO_ANSWER):
    port.answers[H.T3] = [answer]


def attempt(link, payload, **k):
    try:
        link.request(H.T3, payload, **k)
    except D.DebugLinkError as e:
        return e


@pytest.mark.parametrize("payload", [t3_system(True), t3_ctrl(467375000), b"\x01"])
@pytest.mark.parametrize("how", ["cutoff", "radio error"])
def test_refused_t3_request_keeps_the_guard_record(clock, monkeypatch, how, payload):
    port, link = t3_rig(clock, monkeypatch)
    link.request(H.T3, t3_ctrl(461462500))
    if how == "cutoff":
        assert isinstance(attempt(link, payload, until=clock.now - 1), D.SendCutoff)
    else:
        lose_next(port, D.ST_BAD_ARG)
        assert attempt(link, payload).status == D.ST_BAD_ARG
    assert H.tx_freqs(link, "t3") == [461.4625]


def test_confirmed_t3_requests_change_the_guard_record(clock, monkeypatch):
    port, link = t3_rig(clock, monkeypatch)
    link.request(H.T3, t3_ctrl(461462500))
    link.request(H.T3, t3_system(True))
    assert H.tx_freqs(link, "t3") == []
    link.request(H.T3, b"\x01")
    link.request(H.T3, t3_ctrl(467375000))
    assert H.tx_freqs(link, "t3") == [467.375]


def test_unanswered_listen_only_is_not_believed(clock, monkeypatch):
    port, link = t3_rig(clock, monkeypatch)
    link.request(H.T3, t3_ctrl(461462500))
    lose_next(port)
    attempt(link, t3_system(True))
    assert H.tx_freqs(link, "t3") == [461.4625]
    link.request(H.T3, t3_system(True))
    lose_next(port)
    attempt(link, t3_system(False))
    assert H.tx_freqs(link, "t3") == [461.4625]


def test_unanswered_control_channel_and_clear_only_add(clock, monkeypatch):
    port, link = t3_rig(clock, monkeypatch)
    lose_next(port)
    attempt(link, t3_ctrl(461462500))
    link.request(H.T3, t3_ctrl(467375000))
    assert H.tx_freqs(link, "t3") == [461.4625, 467.375]
    lose_next(port)
    attempt(link, b"\x01")
    link.request(H.T3, t3_ctrl(450000000))
    assert H.tx_freqs(link, "t3") == [450.0, 461.4625, 467.375]


def test_t3_record_when_sent_raises(clock, monkeypatch):
    port, link = t3_rig(clock, monkeypatch)
    link.request(H.T3, t3_ctrl(461462500))

    def fail():
        raise D.DebugLinkError("accounting failed", D.ST_BAD_ARG)

    assert attempt(link, t3_system(True), sent=fail) is not None
    assert H.tx_freqs(link, "t3") == []                         # the radio confirmed listen only before sent ran


# ── the watch a renewal repeats ──
WATCHED = b"\x01" + struct.pack("<H", 40)
PLAIN = b"\x01"


def renew(clock, link):
    clock.now += 21
    link.ping()


@pytest.mark.parametrize("configured", [0, 120])
@pytest.mark.parametrize("take", [WATCHED, PLAIN, b"\x01\x00\x00"])
def test_renewal_repeats_a_typed_take(clock, take, configured):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.hold_watch_s = configured
    link.request(D.LINK_HOLD, take)
    renew(clock, link)
    renew(clock, link)
    assert port.holds() == [take] * 3


@pytest.mark.parametrize("answer, kept", [(NO_ANSWER, PLAIN), (D.ST_BAD_ARG, WATCHED), (D.ST_BUSY, WATCHED)])
def test_renewal_after_a_second_take(clock, answer, kept):
    port = Port(clock, {D.LINK_HOLD: [D.ST_OK, answer]})
    link = D.DebugLink(s=port)
    link.request(D.LINK_HOLD, WATCHED)
    with contextlib.suppress(D.DebugLinkError):
        link.request(D.LINK_HOLD, PLAIN, busy_wait=0)
    renew(clock, link)
    assert port.holds()[2:] == [kept]


@pytest.mark.parametrize("typed", [False, True])
def test_renewal_drops_a_refused_watch_without_forgetting_it(clock, typed):
    port = Port(clock)
    link = D.DebugLink(s=port)
    if typed:
        link.request(D.LINK_HOLD, WATCHED)
    else:
        link.hold_watch_s = 40
        assert link.hold()
    port.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE, D.ST_OK]
    renew(clock, link)
    renew(clock, link)
    assert port.holds() == [WATCHED, WATCHED, PLAIN, WATCHED]


def test_lost_fallback_keeps_the_requested_watch(clock):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.hold_watch_s = 40
    assert link.hold()
    port.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE, NO_ANSWER]
    renew(clock, link)
    renew(clock, link)
    assert port.holds() == [WATCHED, WATCHED, PLAIN, WATCHED]


def test_renewal_refused_at_its_cutoff_keeps_the_watch(clock):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.request(D.LINK_HOLD, WATCHED)
    link.hold_retry_until = clock.now + 1
    link.hold_watch_s = 0
    renew(clock, link)
    link.hold_retry_until = None
    renew(clock, link)
    assert port.holds() == [WATCHED] * 2


# ── a plain fallback that does or doesn't go ──
def watchless(clock, monkeypatch, kind, start):
    """(radio, link) on a build without the link watch, holding by a plain take, typed or hold()'s, or not at all"""
    monkeypatch.setattr(dmrip, "seal", lambda *args: args[-1])
    port, wire = transport(clock, kind)
    link = D.DebugLink(s=wire)
    link.air = kind == "dmrip"
    if kind == "dmrip":
        def receive(end):                               # silence takes the whole wait, as DmripPort's does
            data = port.read(2048)
            if not data:
                clock.now = end
                return None
            return dmrip.F_REPLY, wire.radio_id, wire.nonce, wire.counter, 1, data

        wire._recv = receive
        wire.hello = lambda: None                       # the session is the same after a lost reply
    if start == "typed":
        link.request(D.LINK_HOLD, PLAIN)
    elif start == "helper":
        assert link.hold()
    return port, link


@pytest.mark.parametrize("fallback", ["cutoff", "lost", "confirmed", "busy"])
@pytest.mark.parametrize("start", ["typed", "helper", "none"])
@pytest.mark.parametrize("kind", TRANSPORTS)
def test_retake_keeps_the_watch_only_of_a_fallback_that_went(clock, monkeypatch, kind, start, fallback):
    port, link = watchless(clock, monkeypatch, kind, start)
    before = [PLAIN] if start != "none" else []
    answer = {"lost": NO_ANSWER, "busy": D.ST_BUSY}.get(fallback, D.ST_OK)
    datagrams = link.s.tries if kind == "dmrip" and fallback == "lost" else 1     # silence: every resend of it too
    port.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE] + ([] if fallback == "cutoff" else [answer] * datagrams)
    edge = clock.now + 10
    if fallback == "cutoff":
        link.exchange_until = edge
        cross_on(monkeypatch, clock, lambda cmd, p: cmd == D.LINK_HOLD and p == PLAIN, edge)
    link.hold_watch_s = 40
    assert link.hold() == (fallback == "confirmed")
    went = [] if fallback == "cutoff" else [PLAIN]
    # A DMRIP fallback that goes unanswered is sent again: each datagram is on the list
    assert port.holds()[:len(before) + 1 + len(went)] == before + [WATCHED] + went
    assert set(port.holds()[len(before) + 1:]) == set(went)

    monkeypatch.undo()
    monkeypatch.setattr(time, "monotonic", clock.monotonic)
    monkeypatch.setattr(dmrip, "seal", lambda *args: args[-1])
    link.exchange_until = None
    link.hold_watch_s = 120
    sent = len(port.holds())
    port.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]     # the watch is refused again, if the renewal asks for it
    clock.now += 21
    link.ping()
    held = start != "none" or fallback == "confirmed"
    watched = fallback in ("lost", "confirmed")
    if not held:
        assert port.holds()[sent:] == []
    elif watched:
        assert port.holds()[sent:] == [WATCHED, PLAIN]
    else:
        assert port.holds()[sent:] == [PLAIN]


def test_refused_fallback_leaves_the_next_bounded_ping_its_time(clock, monkeypatch):
    port, link = watchless(clock, monkeypatch, "serial", "typed")
    port.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]
    edge = clock.now + 1
    link.exchange_until = edge
    with monkeypatch.context() as m:
        cross_on(m, clock, lambda cmd, p: cmd == D.LINK_HOLD and p == PLAIN, edge)
        link.hold_watch_s = 40
        assert not link.hold()
    link.exchange_until = None
    clock.now += 21
    port.delay = 0.04                                   # time for two frames, not three
    sent = len(port.sent)
    link.ping(until=clock.now + 0.07)
    assert [(c, p) for c, p, _ in port.sent[sent:]] == [(D.LINK_HOLD, PLAIN), (D.PING, b"rfoundry")]


@pytest.mark.parametrize("phase", ["hello", "resend"])
def test_dmrip_fallback_cut_before_or_after_its_datagram(clock, monkeypatch, phase):
    """A recovery or resend refused after the fallback's datagram went is a lost answer; a HELLO refused before it
    is not a send"""
    port, link = watchless(clock, monkeypatch, "dmrip", "helper")
    air = link.s
    port.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE, NO_ANSWER]
    edge = clock.now + 10
    link.exchange_until = edge

    def plain(cmd, p):
        return cmd == D.LINK_HOLD and p == PLAIN

    if phase == "hello":                                # the radio's session is gone before the fallback
        encode = D.frame

        def framing(cmd, seq, payload=b""):
            if plain(cmd, bytes(payload)):
                air.nonce, clock.now = 0, edge
            return encode(cmd, seq, payload)

        monkeypatch.setattr(D, "frame", framing)
    else:
        def receive(end):
            data = port.read(2048)
            if port.holds()[-1] == PLAIN:
                clock.now = edge
                return None
            return dmrip.F_REPLY, air.radio_id, air.nonce, air.counter, 1, data

        air._recv = receive
    link.hold_watch_s = 40
    assert not link.hold()
    assert port.holds() == [PLAIN, WATCHED] + ([] if phase == "hello" else [PLAIN])
    assert link._hold_take == (PLAIN if phase == "hello" else WATCHED)


@pytest.mark.parametrize("refusal", ["busy", "cutoff"])
def test_refused_renewal_stays_due(clock, monkeypatch, refusal):
    port = Port(clock)
    link = D.DebugLink(s=port)
    link.hold_watch_s = 40
    assert link.hold()
    clock.now += 21
    if refusal == "busy":
        port.answers[D.LINK_HOLD] = [D.ST_BUSY]
    else:
        port.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]
        link.hold_retry_until = clock.now + 1
        with monkeypatch.context() as m:
            cross_on(m, clock, lambda cmd, p: cmd == D.LINK_HOLD and p == PLAIN, clock.now + 1)
            with contextlib.suppress(D.SendCutoff):
                link.ping()
        link.hold_retry_until = None
    if refusal == "busy":
        link.ping()
    sent = len(port.holds())
    link.ping()
    link.ping()
    assert port.holds()[sent:] == [WATCHED]


@pytest.mark.parametrize("renewal", [False, True])
def test_dmrip_lost_hold_frames_do_not_escape(clock, monkeypatch, renewal):
    """No reply over the air is DmripError: to a take or a release it is a lost answer, as on a cable"""
    port, link = watchless(clock, monkeypatch, "dmrip", "helper")
    port.answers[D.LINK_HOLD] = [NO_ANSWER] * link.s.tries
    if renewal:
        clock.now += 21
        link.ping()
        assert port.cmds()[-1] == D.PING
    else:
        assert not link.hold()
    assert link._held
    port.answers[D.LINK_HOLD] = [NO_ANSWER] * link.s.tries
    link.close()
    assert port.holds()[-1] == b"\x00" and not (link._held or link._hold_maybe)


# ── a release the radio refuses ──
class NoWatch(Port):
    """A build without the link watch: "unavailable" to watch seconds, and the hold is left as it was"""
    held = False

    def write(self, data):
        if data[2] == D.LINK_HOLD:
            payload = bytes(data[D.HDR:-2])
            if len(payload) == 3 and any(payload[1:]):
                self.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]
            else:
                self.held = bool(payload[0])
        return super().write(data)


@pytest.mark.parametrize("take", ["typed", "helper", "helper fallback"])
def test_refused_watched_release_is_still_owed(clock, take):
    port = NoWatch(clock)
    link = D.DebugLink(s=port)
    if take == "typed":
        link.request(D.LINK_HOLD, PLAIN)
    else:
        link.hold_watch_s = 40 if take == "helper fallback" else 0
        assert link.hold()
    with pytest.raises(D.DebugLinkError) as e:
        link.request(D.LINK_HOLD, b"\x00\x28\x00")
    assert e.value.status == D.ST_UNAVAILABLE and port.held
    link.close()
    assert not port.held and port.holds()[-1] == b"\x00"


# ── the guard settles each frame before the caller's code ──
def t3_control_then(clock, monkeypatch):
    port, link = t3_rig(clock, monkeypatch)
    link.request(H.T3, t3_ctrl(461462500))
    return port, link


@pytest.mark.parametrize("answer", [D.ST_OK, NO_ANSWER])
def test_t3_record_is_of_the_bytes_sent(clock, monkeypatch, answer):
    port, link = t3_control_then(clock, monkeypatch)
    payload = bytearray(t3_system(False))
    lose_next(port, answer)

    def reuse():
        payload[:] = t3_system(True)

    attempt(link, payload, sent=reuse)
    assert H.tx_freqs(link, "t3") == [461.4625]


@pytest.mark.parametrize("error", [None, ValueError])
@pytest.mark.parametrize("outer, inner", [(True, False), (False, True)])
def test_t3_record_follows_wire_order(clock, monkeypatch, outer, inner, error):
    port, link = t3_control_then(clock, monkeypatch)

    def nested():
        link.request(H.T3, t3_system(inner))
        if error:
            raise error("accounting")

    with contextlib.suppress(ValueError):
        link.request(H.T3, t3_system(outer), sent=nested)
    assert H.tx_freqs(link, "t3") == ([] if inner else [461.4625])


@pytest.mark.parametrize("last", [D.ST_OK, NO_ANSWER, D.ST_BUSY])
def test_t3_record_after_busy(clock, monkeypatch, last):
    port, link = t3_control_then(clock, monkeypatch)
    port.answers[H.T3] = [D.ST_BUSY, last]
    attempt(link, t3_system(True), busy_wait=0.01)
    link.request(H.T3, t3_ctrl(467375000))
    assert H.tx_freqs(link, "t3") == ([] if last == D.ST_OK else [461.4625])


@pytest.mark.parametrize("outer, inner, listen_only", [
    (D.ST_OK, D.ST_OK, True), (D.ST_OK, D.ST_BAD_ARG, False), (D.ST_OK, D.ST_UNAVAILABLE, False),
    (D.ST_UNAVAILABLE, None, False), (D.ST_BAD_ARG, None, False), (NO_ANSWER, None, False)])
def test_t3_record_through_the_second_soc(clock, monkeypatch, outer, inner, listen_only):
    class Forwarding(Port):
        status = D.ST_OK, D.ST_OK

        def write(self, data):
            first, second = self.status
            self.sent.append((data[2], bytes(data[D.HDR:-2]), self.clock.now))
            if first is not NO_ANSWER:
                body = bytes([first]) + (bytes([second]) if second is not None else b"")
                self.rx += D.frame(data[2] | 0x80, data[3], body)
            return len(data)

    monkeypatch.setattr(hil_config, "CONFIG", None)
    port = Forwarding(clock)
    link = IdleT3(s=port, rx2=True)
    link.request(H.T3, t3_ctrl(461462500))
    port.status = outer, inner
    attempt(link, t3_system(True))
    assert H.tx_freqs(link, "t3") == ([] if listen_only else [461.4625])


def test_busy_retry_repeats_the_bytes_asked_for(clock):
    port = Port(clock, {D.PING: [D.ST_BUSY]})
    link = D.DebugLink(s=port)
    payload = bytearray(b"first")

    def reuse():
        payload[:] = b"later"

    assert H._request(link, D.PING, payload, sent=reuse)[1] == b"first"      # the tool alone, without the guard
    assert [p for _, p, _ in port.sent] == [b"first"] * 2
