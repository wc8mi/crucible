# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The send cutoff of an exchange (DebugLink._frame, _final_check), checked at the last point before a frame is sent.

Every case moves the fake clock across a cutoff (or 1 ms short of it) while a frame is being framed, admitted or prepared by
the transport, then checks the time of each frame the fake wire got: none at or past the cutoff when it is crossed, and
the same work done when it is not. Before the cutoff was carried to the port, the crossed cases of the first seven tests
sent a hold take, an identity read, a UID or draw read, a BUSY retransmission, a proof read or a DMRIP frame after it.
The probes of the independent review of round 23 are the first block; the cases after it cover what the cutoff must keep.
"""
import pytest

import rfoundry_debug as D
from test_hil_round7_sim import ports, secured_radio
from test_hil_round18_sim import _candidate
from test_hil_wait_link_deadline_sim import clock, dead

LINK = bytes([D.VIEW_SECTIONS.index("link")])


def cross_during_frame_encoding(monkeypatch, clock, deadline, match, crosses):
    encode = D.frame

    def encode_with_delay(cmd, seq, payload):
        data = encode(cmd, seq, payload)
        if match(cmd, payload):
            clock.now = deadline + (0.001 if crosses else -0.001)
        return data

    monkeypatch.setattr(D, "frame", encode_with_delay)


@pytest.mark.parametrize("crosses", [False, True])
@pytest.mark.parametrize("stage", ["first_identity", "first_take", "busy_identity", "busy_take"])
def test_renewal_final_send(ports, clock, monkeypatch, crosses, stage):
    radio, port = secured_radio(ports)
    busy = stage.startswith("busy")
    target = D.INFO_CHIP if stage.endswith("identity") else D.LINK_HOLD
    clock.now = radio.link._hold_t + radio.link.HOLD_REFRESH_S + (-0.005 if busy else 0.005)
    deadline = clock.now + 0.1
    sent = []

    def on_write(port, cmd, payload):
        sent.append((cmd, payload, clock.now - deadline))
        if cmd == D.PING and busy and sum(c == D.PING for c, _, _ in sent) == 1:
            port.answers[cmd] = [D.ST_BUSY]

    port.on_write = on_write
    cross_during_frame_encoding(monkeypatch, clock, deadline, lambda c, p: c == target, crosses)
    if crosses:
        with pytest.raises(D.DebugLinkError):
            radio.link.ping(until=deadline)
    else:
        radio.link.ping(until=deadline)
        assert any(c == target for c, _, _ in sent)
    print(stage, crosses, sent)
    assert all(t < 0 for _, _, t in sent), sent


@pytest.mark.parametrize("crosses", [False, True])
def test_later_splash_has_attempt_cutoff_at_final_send(ports, clock, monkeypatch, crosses):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=0)
    end = clock.now + 1
    sent = []
    looks = 0

    def match(cmd, payload):
        nonlocal looks
        if cmd == D.GET_VIEW and payload == LINK:
            looks += 1
            if looks == 2:
                candidate.draws = 1
                return True
        return False

    candidate.on_write = lambda p, c, b: sent.append((c, b, clock.now - end))
    cross_during_frame_encoding(monkeypatch, clock, end, match, crosses)
    failure = None
    try:
        radio.reconnect(timeout=1, deadline=end + 10)
    except AssertionError as exc:
        failure = exc
    print("splash", crosses, sent)
    splash_sends = [t for c, b, t in sent if c == D.GET_VIEW and b == LINK][:2]
    assert all(t < 0 for t in splash_sends), sent
    assert (failure is not None) == crosses


@pytest.mark.parametrize("crosses", [False, True])
def test_busy_window_survives_renewal(ports, clock, crosses):
    radio, port = secured_radio(ports)
    clock.now = radio.link._hold_t + radio.link.HOLD_REFRESH_S - 0.005
    end = clock.now + 0.05
    sent = []

    def on_write(port, cmd, payload):
        sent.append((cmd, payload, clock.now - end))
        if cmd == D.PING and sum(c == D.PING for c, _, _ in sent) == 1:
            port.answers[cmd] = [D.ST_BUSY]
        if cmd == D.LINK_HOLD:
            clock.now = end + (0.001 if crosses else -0.001)

    port.on_write = on_write
    error = None
    try:
        radio.link.request(D.PING, b"poke", until=end + 10, busy_wait=0.05)
    except D.DebugLinkError as exc:
        error = exc
    print("busy window", crosses, sent)
    assert all(t < 0 for _, _, t in sent), sent
    assert (error is not None) == crosses


@pytest.mark.parametrize("crosses", [False, True])
@pytest.mark.parametrize("stage", ["uid_retry", "hold_retry", "plain_fallback"])
def test_reconnect_attempt_bound_final_send(ports, clock, monkeypatch, crosses, stage):
    radio, original = secured_radio(ports)
    dead(radio, original)
    candidate = _candidate(ports, draws=1)
    if stage == "plain_fallback":
        radio._watch_s = 5
        original.hold_watch_s = 5
        candidate.answers[D.LINK_HOLD] = [D.ST_UNAVAILABLE]
    elif stage == "hold_retry":
        candidate.answers[D.LINK_HOLD] = [D.ST_BUSY]
    else:
        candidate.answers[D.INFO_CHIP] = [D.ST_UNAVAILABLE]
    end = clock.now + 1
    target = D.INFO_CHIP if stage == "uid_retry" else D.LINK_HOLD
    sent = []
    count = 0

    def match(cmd, payload):
        nonlocal count
        if not sent or cmd != target or (target == D.LINK_HOLD and not payload.startswith(b"\x01")):
            return False
        count += 1
        return count == 2

    candidate.on_write = lambda p, c, b: sent.append((c, b, clock.now - end))
    cross_during_frame_encoding(monkeypatch, clock, end, match, crosses)
    error = None
    try:
        radio.reconnect(timeout=1, deadline=end + 10)
    except AssertionError as exc:
        error = exc
    print(stage, crosses, sent)
    matched = [t for c, b, t in sent if c == target and (c != D.LINK_HOLD or b.startswith(b"\x01"))][:2]
    assert matched and all(t < 0 for t in matched), sent
    assert (error is not None) == crosses


@pytest.mark.parametrize("crosses", [False, True])
def test_proof_reads_of_bounded_typed_request(ports, clock, crosses):
    radio, port = secured_radio(ports)
    end = clock.now + 0.05
    sent = []

    def on_write(port, cmd, payload):
        sent.append((cmd, payload, clock.now - end))
        if cmd == D.INFO_CHIP:
            clock.now = end + (0.001 if crosses else -0.001)

    port.on_write = on_write
    error = None
    try:
        radio.link.request(D.KEY, bytes([0, D.ACTIONS["ok"], D.PRESS, 0]), until=end)
    except D.DebugLinkError as exc:
        error = exc
    print("proof", crosses, sent)
    assert all(t < 0 for _, _, t in sent), sent
    assert (error is not None) == crosses


@pytest.mark.parametrize("crosses", [False, True])
def test_initial_dmrip_frame_after_transport_setup(monkeypatch, ports, clock, crosses):
    from collections import Counter
    DmripPort = D.dmrip_module().DmripPort
    monkeypatch.setattr(D.dmrip_module(), "seal", lambda key, flags, rid, nonce, counter, chunk, body: (flags, counter, chunk, body))

    raw = DmripPort.__new__(DmripPort)
    raw.nonce, raw.counter, raw.tries, raw.timeout = 0, 0, 1, 1
    raw.stats = Counter()
    raw.pending = bytearray()
    link = D.DebugLink(s=raw, port="fake-air")
    link.air = True
    end = clock.now + 0.05
    sent = []
    reply = None

    def hello():
        raw.nonce = 1
        clock.now = end + (0.001 if crosses else -0.001)

    def send(flags, counter, mask, data):
        nonlocal reply
        sent.append((data[2], clock.now - end))
        reply = (0, 0, 1, counter, 1, D.frame(data[2] | 0x80, data[3], bytes([D.ST_OK]) + data[6:-2]))

    raw.hello = hello
    raw.key, raw.radio_id, raw.addr, raw.before_send = b"", 0, None, None
    raw.sock = type("Sock", (), {"sendto": lambda self, d, addr: send(*d)})()
    raw._recv = lambda deadline: reply
    error = None
    try:
        link.ping(until=end)
    except D.DebugLinkError as exc:
        error = exc
    print("transport setup", crosses, sent)
    assert all(t < 0 for _, t in sent), sent
    assert (error is not None) == crosses


@pytest.mark.parametrize("crosses", [False, True])
def test_udp_busy_wire_at_retry_cutoff(ports, clock, monkeypatch, crosses):
    from test_hil_round7_sim import RadioPort

    peer = RadioPort()
    raw = D.UdpPort.__new__(D.UdpPort)
    raw.addr, raw.pending = ("fake", 3334), bytearray()

    class Socket:
        def sendto(self, data, addr):
            return peer.write(data)

        def recvfrom(self, size):
            return peer.read(size), raw.addr

    raw.sock = Socket()
    link = D.DebugLink(s=raw, port="udp:fake")
    end = clock.now + 0.1
    sent = []

    def on_write(port, cmd, payload):
        sent.append((cmd, clock.now - end))
        if len(sent) == 1:
            port.answers[cmd] = [D.ST_BUSY]

    peer.on_write = on_write
    cross_during_frame_encoding(monkeypatch, clock, end, lambda cmd, _: cmd == D.PING and bool(sent), crosses)
    error = None
    try:
        link.ping(until=end)
    except D.DebugLinkError as exc:
        error = exc
    print("udp retry", crosses, sent)
    assert all(t < 0 for _, t in sent), sent
    assert len(sent) == (1 if crosses else 2)
    assert (error is not None) == crosses


# ── what the cutoff must keep ──
def test_take_refused_at_the_port_is_not_on_record(ports, clock, monkeypatch):
    """A take that never reached the transport leaves no hold that may be on the radio"""
    radio, port = secured_radio(ports)
    clock.now = radio.link._hold_t + radio.link.HOLD_REFRESH_S + 0.005
    deadline = clock.now + 0.1
    maybe, asked, sent = radio.link._hold_maybe, radio.link._hold_asked, []
    port.on_write = lambda p, c, b: sent.append(c)
    cross_during_frame_encoding(monkeypatch, clock, deadline, lambda c, p: c == D.LINK_HOLD, True)
    with pytest.raises(D.SendCutoff):
        radio.link.ping(until=deadline)
    assert D.LINK_HOLD not in sent
    assert radio.link._hold_maybe and not radio.link._held and radio.link._hold_asked == asked


def test_take_sent_in_time_and_lost_stays_on_record(ports, clock):
    """A take that went out before the cutoff and got no answer may hold the radio: the close hands it back"""
    radio, port = secured_radio(ports)
    clock.now = radio.link._hold_t + radio.link.HOLD_REFRESH_S + 0.005
    deadline = clock.now + 0.5
    write = port.write

    def lose_take_reply(data):
        n = write(data)
        if data[2] == D.LINK_HOLD and data[6:7] == b"\x01":
            port.out.clear()
        return n

    read = port.read

    def read_and_wait(n=1):
        out = read(n)
        if not out:
            clock.now += 0.1            # the wait for an answer that never comes
        return out

    port.write, port.read = lose_take_reply, read_and_wait
    with pytest.raises(D.DebugLinkError):
        radio.link.ping(until=deadline)
    assert radio.link._hold_maybe and not radio.link._held
    assert any(c == D.LINK_HOLD and p[:1] == b"\x01" for c, p in port.sent)


def test_refused_frame_does_not_take_the_proof_back(ports, clock):
    """A wait that ends is no evidence about the radio: the secured proof stands"""
    radio, port = secured_radio(ports)
    end = clock.now + 0.05
    port.on_write = lambda p, c, b: setattr(clock, "now", end + 0.001) if c == D.INFO_CHIP else None
    with pytest.raises(D.SendCutoff):
        radio.link.request(D.KEY, bytes([0, D.ACTIONS["ok"], D.PRESS, 0]), until=end)
    assert radio.link.secured and radio.link.proof_lost is None


def test_handback_is_cleanup_inside_an_expired_scope(ports, clock):
    """The handback and its identity read carry no cutoff, whatever the enclosing exchange's"""
    radio, port = secured_radio(ports)
    sent = []
    port.on_write = lambda p, c, b: sent.append((c, bytes(b[:1])))
    with radio.link.bounded(clock.now - 1):
        radio.link.hold(False)
    assert (D.LINK_HOLD, b"\x00") in sent and D.INFO_CHIP in [c for c, _ in sent]


def test_unbounded_request_has_no_cutoff(ports, clock):
    """No until, no exchange_until: a slow renewal and a late BUSY retransmission go out as before"""
    radio, port = secured_radio(ports)
    clock.now = radio.link._hold_t + radio.link.HOLD_REFRESH_S + 1
    sent = []

    def on_write(port, cmd, payload):
        sent.append(cmd)
        if cmd == D.LINK_HOLD:
            clock.now += 5              # a slow renewal
        if cmd == D.PING and sent.count(D.PING) == 1:
            port.answers[cmd] = [D.ST_BUSY]

    port.on_write = on_write
    radio.link.ping()
    assert sent.count(D.PING) == 2 and D.LINK_HOLD in sent and radio.link._until is None


def test_dmrip_resend_after_cutoff_is_refused(monkeypatch, ports, clock):
    """A resend is a transport send of its own: sent once in time, never again past the cutoff"""
    from collections import Counter
    DmripPort = D.dmrip_module().DmripPort
    monkeypatch.setattr(D.dmrip_module(), "seal", lambda key, flags, rid, nonce, counter, chunk, body: (flags, counter, chunk, body))

    raw = DmripPort.__new__(DmripPort)
    raw.nonce, raw.counter, raw.tries, raw.timeout = 1, 0, 3, 0.02
    raw.stats, raw.pending = Counter(), bytearray()
    link = D.DebugLink(s=raw, port="fake-air")
    link.air = True
    end = clock.now + 0.05
    sent = []

    def send(flags, counter, mask, data):
        sent.append(clock.now - end)
        clock.now = end + 0.001

    raw.key, raw.radio_id, raw.addr, raw.before_send = b"", 0, None, None
    raw.sock = type("Sock", (), {"sendto": lambda self, d, addr: send(*d)})()
    raw._recv = lambda deadline: None
    with pytest.raises(D.DebugLinkError):
        link.ping(until=end)
    assert len(sent) == 1 and sent[0] < 0
