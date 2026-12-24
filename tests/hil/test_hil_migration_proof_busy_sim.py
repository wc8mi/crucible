# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""A transmit block's proof follows the block's own frame and answer, and a pause after a busy answer never outlasts
the request's cutoff. Mock clock and fake ports."""

import pytest

import rfoundry_debug as D
from test_hil_round7_sim import RadioPort, ports, secured_radio
from test_hil_wait_link_deadline_sim import clock

BLOCK = bytes([D.OP_TX_LIMIT, 1, 0])
MOVE = bytes([D.OP_ZONE_POS, 0, 1])


def listed(ports):
    radio, raw = secured_radio(ports, dedicated=True)
    radio.tx_gate(True, confirm=True)
    assert radio.link._proof["txlim"] == raw.limit[0] == "list"
    return radio, raw


def next_write(radio, raw):
    """True when the next checked write went out: the radio is what the proof says"""
    n = len(raw.sent)
    try:
        radio.link.request(D.RADIO, MOVE)
    except D.DebugLinkError:
        assert (D.RADIO, MOVE) not in raw.sent[n:] and not radio.link.secured
        return False
    assert (D.RADIO, MOVE) in raw.sent[n:]
    return True


def lose_block_reply(raw, monkeypatch):
    real = raw.write

    def write(data):
        n = real(data)
        if data[2] == D.RADIO and data[D.HDR:-2] == BLOCK:
            raw.out.clear()
        return n

    monkeypatch.setattr(raw, "write", write)


@pytest.mark.parametrize("outcome", ["cut_off", "refused", "busy"])
def test_a_block_that_did_not_take_leaves_the_proof(ports, clock, outcome):
    radio, raw = listed(ports)
    link = radio.link
    opts = {"busy_wait": 0}
    if outcome == "cut_off":
        cutoff = clock.now + 1

        def cross(_port, cmd, _payload):
            if cmd == D.INFO_CHIP:
                clock.now = cutoff

        raw.on_write = cross
        opts["until"] = cutoff
    else:
        raw.answers[D.RADIO] = [D.ST_BAD_ARG if outcome == "refused" else D.ST_BUSY]
    n = len(raw.sent)
    with pytest.raises(D.DebugLinkError):
        link.request(D.RADIO, BLOCK, **opts)
    raw.on_write = None
    assert ((D.RADIO, BLOCK) in raw.sent[n:]) == (outcome != "cut_off")
    assert link._proof["txlim"] == raw.limit[0] == "list"
    assert next_write(radio, raw) and link._proof["txlim"] == "list"


def test_a_block_refused_busy_then_taken_moves_the_proof_once_it_takes(ports, clock):
    radio, raw = listed(ports)
    seen = []
    raw.answers[D.RADIO] = [D.ST_BUSY]
    raw.on_write = lambda _port, cmd, payload: seen.append(radio.link._proof["txlim"]) if payload == BLOCK else None
    radio.link.request(D.RADIO, BLOCK)
    raw.on_write = None
    assert seen == ["list", "list"]         # the refused frame moved nothing before the retransmission
    assert radio.link._proof["txlim"] == raw.limit[0] == "block" and next_write(radio, raw)


@pytest.mark.parametrize("path", ["request", "raw"])
@pytest.mark.parametrize("applied", [True, False])
def test_a_block_nothing_answered_for_is_settled_by_the_readback(ports, clock, monkeypatch, path, applied):
    radio, raw = listed(ports)
    link = radio.link
    raw.limit_stuck = not applied
    if path == "request":
        lose_block_reply(raw, monkeypatch)
        monkeypatch.setattr(raw, "read", lambda n, real=raw.read: real(n) or clock.sleep(0.1) or b"")
        with pytest.raises(D.DebugLinkError) as caught:
            link.request(D.RADIO, BLOCK)
        assert caught.value.status is None
    else:
        link.s.write(D.frame(D.RADIO, (link.seq + 100) & 0xFF, BLOCK))
        raw.out.clear()
    raw.limit_stuck = False
    assert raw.limit[0] == ("block" if applied else "list")
    assert next_write(radio, raw) == applied


def test_an_answered_block_is_not_verified_until_it_reads_back(ports, clock):
    radio, raw = listed(ports)
    raw.limit_stuck = True                  # answered OK, and the radio still reports its list
    radio.link.request(D.RADIO, BLOCK)
    radio.link._check_proof(force=True)
    assert not radio.link.secured and "not what the proof was" in radio.link.proof_lost


def test_the_owners_transition_records_its_own_block(ports, clock):
    radio, raw = listed(ports)
    link = radio.link
    with link.owner_limit(tighten=True):
        link.request(D.RADIO, BLOCK)
        assert link._proof["txlim"] == "list"       # the owner reads it back and calls proof_update


def busy_link(clock, cmd=D.PING):
    raw = RadioPort(answers={cmd: [D.ST_BUSY, D.ST_OK]})
    return D.DebugLink(s=raw), raw


@pytest.mark.parametrize("source", ["until", "bounded", "exchange_until", "retry_until", "nested", "rx2"])
@pytest.mark.parametrize("reply", [0.010, 0.069, 0.071, 0.095, 0.100, 0.105])
def test_a_busy_pause_ends_at_the_cutoff(clock, source, reply):
    cmd = D.RX2 if source == "rx2" else D.PING
    link, raw = busy_link(clock, cmd)
    link.rx2 = source == "rx2"
    if source == "rx2":
        raw.answers[cmd] = [D.ST_BUSY] * 10
    start = clock.now
    cutoff = start + 0.100
    stamps, sent = [], []

    def stamp(_port, got, _payload):
        if got == cmd:
            stamps.append(clock.now)
            if len(stamps) == 1:
                clock.now = start + reply

    raw.on_write = stamp
    opts = {"until": cutoff} if source in ("until", "rx2") else {}
    if source in ("exchange_until", "retry_until"):
        setattr(link, source, cutoff)

    def call():
        return link.request(D.PING, b"x", sent=lambda: sent.append(True), **opts)

    def scoped():
        if source == "bounded":
            with link.bounded(cutoff):
                return call()
        if source == "nested":
            with link.bounded(cutoff), link.bounded(cutoff + 10):
                return call()
        return call()

    retried = reply < 0.070
    if retried and source != "rx2":
        assert scoped() == (D.ST_OK, b"x")
    else:
        with pytest.raises(D.SendCutoff):
            scoped()
    assert len(stamps) == len(sent) and all(t < cutoff for t in stamps)
    assert (len(stamps) > 1) == retried
    assert clock.now <= max(cutoff, start + reply) + 1e-9


@pytest.mark.parametrize("scope", ["none", "cleanup"])
def test_an_unbounded_busy_wait_is_unchanged(clock, scope):
    link, raw = busy_link(clock)
    raw.answers[D.PING] = [D.ST_BUSY, D.ST_BUSY, D.ST_OK]
    start = clock.now
    stamps = []
    raw.on_write = lambda *_: stamps.append(clock.now - start)
    if scope == "cleanup":
        link.retry_until = link.exchange_until = start - 1
        with link.bounded(start - 1), link.cleanup():
            link.request(D.PING, b"x", busy_wait=0.05)
    else:
        link.request(D.PING, b"x", busy_wait=0.05)
    assert stamps == pytest.approx([0.0, 0.03, 0.06])   # one more retransmission goes after the wait
