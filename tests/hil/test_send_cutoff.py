# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Send cutoffs and hold tracking on the debug link (docs/spec/debuglink.md, "Send cutoffs"): nothing is sent from a
request's cutoff on, whatever prepared or retried the send, and a refused send leaves no state behind, unlike one that
went and lost its answer. Fake ports and a fake clock, no radio: tools/ci.sh runs them."""
import struct
import time

import pytest

import rfoundry_debug as D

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
    assert refused(lambda: link.request(D.PING, b"ping", until=deadline, busy_wait=20,
                                        sent=lambda: went.append(len(sent)))) == late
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
    assert refused(lambda: link.request(D.PING, b"ping", until=clock.now + 1))
    assert raw.nonce == 7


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
