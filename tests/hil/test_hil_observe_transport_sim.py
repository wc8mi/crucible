# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The real Radio and DebugLink over a fake serial port, through the HIL fixtures' set-up and teardown: the frames that
reach the port. An observation-only run sends no LINK_HOLD (not the 120 s link watch at open, not the release at
close) and no write; the radio fixture's session still holds the port with its link watch, and a mix of the two in one
run keeps that. No radio: these run anywhere."""
import contextlib
import struct
import types

import pytest
from _pytest.outcomes import Skipped

import hil_plugin as H
import rfoundry_debug as D
import rfoundry_hil

PORT = "/dev/crucci-no-radio"
READ_ONLY = {D.PING, D.INFO_CHIP, D.VERSION, D.GET_VIEW}


def grant_stub(self):
    """Radio.grant for the tests whose subject is the hold, with tx_gate stubbed: the proof of a radio that reports the block"""
    if hasattr(self.link, "secure") and not getattr(self.link, "air", False):
        up = int(self.link.view(["link"])["uptime_ms"])
        self.link.secure(True, {"uid": self.uid or (0x1111, 0x2222, 0x3333), "txlim": "block", "n": 0, "uptime_ms": up})


class FakeSerial:
    """A port-like object that answers frames: LINK_HOLD and PING like the firmware, INFO_CHIP as unavailable."""

    def __init__(self, answers=None, no_watch=False):
        self.sent, self.out, self.closed = [], bytearray(), False
        self.no_watch = no_watch        # a build without CONFIG_CRASH_LOG: a hold with a link watch is unavailable
        self.answers = answers or {}       # cmd -> a list of statuses, one per request (default OK)
        self.has_limit = True           # the firmware has the test TX limit (RADIO op 35) and shows it in the core view
        self.limit = ("block", 0)       # the core view's txlim and txlim.n (these tests' radio starts blocked: the hold is their subject)
        self.uptime_ms = 5000           # a property: it follows the clock the sim runs on, as a radio's does

    @property
    def uptime_ms(self):
        return self._up_base + int((D.time.monotonic() - self._up_t0) * 1000)

    @uptime_ms.setter
    def uptime_ms(self, v):
        self._up_base, self._up_t0 = int(v), D.time.monotonic()

    @property
    def in_waiting(self):
        return len(self.out)

    def write(self, data):
        cmd, seq = data[2], data[3]
        n = data[4] | (data[5] << 8)
        payload = bytes(data[6:6 + n])
        self.sent.append((cmd, payload))
        st = self.answers.get(cmd, [])
        if cmd == D.LINK_HOLD and self.no_watch and n == 3 and payload[0] == 1:
            st = [D.ST_UNAVAILABLE]
        status = st.pop(0) if st else D.ST_OK
        if status == "oserror":         # the port fails under the write
            raise OSError("port gone")
        if status == "lost":            # the radio took the request, its answer never comes
            return
        if cmd == D.RADIO and payload[:1] == bytes([D.OP_TX_LIMIT]) and status == D.ST_OK and len(payload) >= 3:
            self.limit = ("block" if payload[1] & 1 else "list" if payload[2] else "off", payload[2])
        self.uptime_ms += 10
        body = self.body(cmd, payload)
        self.out += D.frame(cmd | 0x80, seq, bytes([status]) + body)

    def body(self, cmd, payload):
        """What the radio puts after the status: the echo of a ping, a view with one key, a register's value"""
        if cmd == D.PING:
            return payload
        if cmd == D.INFO_CHIP:
            return struct.pack("<IH3IIBBHBB", 0x10006413, 1024, *getattr(self, "uid", (0x1111, 0x2222, 0x3333)), 0, 0, 0, 0, 0, 0) + bytes([1])
        if cmd == D.GET_VIEW:
            text = f"ui.draws=1\nuptime_ms={self.uptime_ms}\nstate={'tx' if getattr(self, 'ptt_down', False) else 'idle'}\n"
            text += f"input.injected={'0x00000100' if getattr(self, 'ptt_down', False) else '0x00000000'}\ntx_hz=146520000\n"
            if self.has_limit:
                text += f"txlim={self.limit[0]}\ntxlim.n={self.limit[1]}\ntxlim.refused=0\ntxlim.last_hz=0\n"
            return struct.pack("<IB", 1, 0xFF) + text.encode()
        if cmd == D.GET_DIAG:
            return struct.pack("<IB", 1, 0xFF) + b"fw rf B\n"
        if cmd == D.CHIP_REG:
            return struct.pack("<I", 0x3048)
        if cmd == D.PTT:                # the firmware's answer: the time-out in ms (debuglink.md), two bytes
            self.ptt_down = payload[:1] == b"\x01"
            ms = struct.unpack_from("<H", payload, 1)[0] if len(payload) == 3 else 0
            return struct.pack("<H", ms if 0 < ms <= 10000 else 10000)      # cmd_ptt's clamp
        return b""

    on_idle = None                      # called when a read finds nothing: the simulated clock's way to move on

    def read(self, n=1):
        data, self.out = bytes(self.out[:n]), self.out[n:]
        if not data and FakeSerial.on_idle is not None:
            FakeSerial.on_idle()
        return data

    def close(self):
        self.closed = True

    def cmds(self):
        return [c for c, _ in self.sent]


class Config:
    def __init__(self):
        self.pluginmanager = types.SimpleNamespace(get_plugin=lambda name: None)

    def getoption(self, name, default=None):
        return {"--radio-port": PORT, "--bringup": None}.get(name, default)


@pytest.fixture(autouse=True)
def wired(monkeypatch):
    monkeypatch.setattr(D.DebugLink, "hold_session", True)      # as rfoundry_hil sets it for every HIL run
    monkeypatch.setattr(D.DebugLink, "hold_watch_s", 120)
    assert rfoundry_hil.DebugLink is D.DebugLink
    monkeypatch.setattr(H.bringup_plugin, "remember_firmware", lambda config, radio: None)
    monkeypatch.setattr(H.Radio, "auto_lock_off", lambda self: False)       # the radio fixture's own settings writes
    monkeypatch.setattr(H.Radio, "language_english", lambda self: None)     # are covered in the fixture sim
    monkeypatch.setattr(H.Radio, "tx_gate", lambda self, on, confirm=False: True)
    monkeypatch.setattr(H.Radio, "tx_gate_end", lambda self: None)
    monkeypatch.setattr(H.Radio, "grant", grant_stub)
    ports = []

    def serial_for_url(url, baud, timeout=None):
        ports.append(FakeSerial())
        return ports[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)
    return ports


def plain(fixture):
    return getattr(fixture, "__wrapped__", None) or fixture._get_wrapped_function()


def start(fixture, cfg):
    g = plain(fixture)(cfg)
    return g, next(g)


def end(g):
    with pytest.raises(StopIteration):
        next(g)


def test_the_observer_sends_no_hold_and_no_write_from_open_to_close(wired):
    cfg = Config()
    g, r = start(H.observer_link, cfg)
    r.ping()
    r.version()    # a read the board check makes (the fake answers it empty)
    end(g)
    s = wired[0]
    assert D.LINK_HOLD not in s.cmds(), s.sent
    assert set(s.cmds()) <= READ_ONLY, s.sent
    assert s.closed and len(wired) == 1


def test_the_observer_does_not_hold_even_when_it_reads_late(wired):
    # request() re-sends a hold after 20 s only on a held link: an observer's link is never held
    cfg = Config()
    g, r = start(H.observer_link, cfg)
    assert r.link._held is False
    r.link._hold_t = -1e9
    r.ping()
    end(g)
    assert D.LINK_HOLD not in wired[0].cmds()


def test_the_radio_session_still_holds_with_its_link_watch_and_lets_go(wired):
    cfg = Config()
    g, r = start(H.radio, cfg)
    s = wired[0]
    # the chip is read first, read-only (the radio it holds is known before it is held), then whether the firmware has the
    # test TX limit (a read: a firmware without it is never held or written), then a ping, then the hold with its link
    # watch, the chip read again directly before it (every hold attempt goes to the chip it was pinned for)
    assert [c for c, _ in s.sent[:5]] == [D.INFO_CHIP, D.GET_VIEW, D.PING, D.INFO_CHIP, D.LINK_HOLD] and s.sent[4][1] == bytes([1]) + struct.pack("<H", 120), s.sent
    assert r.link._held
    end(g)
    assert s.sent[-1] == (D.LINK_HOLD, bytes([0])) and s.closed, s.sent


def test_a_radio_session_after_the_observer_holds_once_and_lets_go_once(wired):
    cfg = Config()
    go, ro = start(H.observer_link, cfg)
    assert D.LINK_HOLD not in wired[0].cmds()
    gr, rr = start(H.radio, cfg)
    assert ro is rr and len(wired) == 1
    holds = [p for c, p in wired[0].sent if c == D.LINK_HOLD]
    assert holds == [bytes([1]) + struct.pack("<H", 120)], holds
    end(gr)
    end(go)         # the observer's teardown after the radio's: nothing more to do
    holds = [p for c, p in wired[0].sent if c == D.LINK_HOLD]
    assert holds == [bytes([1]) + struct.pack("<H", 120), bytes([0])], holds
    assert len(wired) == 1


def test_a_radio_session_before_the_observer_keeps_its_hold_to_its_own_teardown(wired):
    cfg = Config()
    gr, rr = start(H.radio, cfg)
    go, ro = start(H.observer_link, cfg)
    assert ro is rr
    ro.ping()
    end(go)         # the observer must not close a link the radio fixture owns
    assert not wired[0].closed and wired[0].cmds().count(D.LINK_HOLD) == 1
    end(gr)
    assert wired[0].sent[-1] == (D.LINK_HOLD, bytes([0])) and wired[0].closed


def test_an_observer_whose_ping_fails_closes_without_a_hold(wired, monkeypatch):
    ports = wired

    def serial_for_url(url, baud, timeout=None):
        ports.append(FakeSerial({D.PING: [D.ST_UNAVAILABLE]}))
        return ports[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)
    with pytest.raises(Skipped, match="doesn't answer"):
        start(H.observer_link, Config())
    s = ports[0]
    assert s.closed and D.LINK_HOLD not in s.cmds(), s.sent


def test_a_failing_observation_test_leaves_no_write_behind(wired):
    cfg = Config()
    g, r = start(H.observer_link, cfg)
    with pytest.raises(AssertionError):
        try:
            r.ping()
            assert False, "the observation failed"
        finally:
            pass
    end(g)          # teardown after the failure
    assert D.LINK_HOLD not in wired[0].cmds() and set(wired[0].cmds()) <= READ_ONLY


def test_reopening_an_observer_link_stays_without_a_hold(wired, monkeypatch):
    cfg = Config()
    g, r = start(H.observer_link, cfg)
    link0 = r.link
    r.link.close()
    r.reacquire(1, 0, "the test")           # the observer's reopening: read-only, no hold, and it answers a ping
    assert r.link.read_only and r.link is not link0
    r.link.close()
    assert [D.LINK_HOLD in s.cmds() for s in wired] == [False, False]
    end(g)


def test_a_reopened_radio_session_link_holds(wired):
    cfg = Config()
    gr, rr = start(H.radio, cfg)
    rr.link.close()
    rr.reacquire(1, 0, "the test")
    # the candidate's ping and chip first, read-only, then its hold
    cmds = wired[1].cmds()
    assert cmds.index(D.LINK_HOLD) > cmds.index(D.PING) and set(cmds[:cmds.index(D.LINK_HOLD)]) <= READ_ONLY, wired[1].sent
    assert rr.link._held and not rr.link.read_only


HOLD_ON = bytes([1]) + struct.pack("<H", 120)
HOLD_OFF = bytes([0])


def holds(s):
    return [p for c, p in s.sent if c == D.LINK_HOLD]


@pytest.fixture
def clock(monkeypatch):
    """Simulated elapsed time in the debug link (request() refreshes a hold after 20 s)"""
    t = [1000.0]
    monkeypatch.setattr(D, "time", types.SimpleNamespace(monotonic=lambda: t[0], sleep=lambda x: None,
                                                         strftime=D.time.strftime))
    monkeypatch.setattr(FakeSerial, "on_idle", lambda: t.__setitem__(0, t[0] + 0.6))     # a lost answer times out at once
    return t


def observing_test(link):
    g = plain(H.radio_observer)(link)
    return g, next(g)


def test_observer_reads_after_21_s_never_hold_observer_first(wired, clock):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    gr, rr = start(H.radio, cfg)                    # promotes the link: one hold
    s = wired[0]
    assert holds(s) == [HOLD_ON]
    gt, r = observing_test(link)
    clock[0] += 21
    r.ping()
    assert holds(s) == [HOLD_ON], s.sent            # the observer's read refreshes nothing
    end(gt)
    clock[0] += 21
    r.ping()                                        # a writer's request after that: the refresh still works
    assert holds(s) == [HOLD_ON, HOLD_ON], s.sent
    end(gr)
    end(go)
    assert holds(s) == [HOLD_ON, HOLD_ON, HOLD_OFF] and s.closed


def test_observer_reads_after_21_s_never_hold_radio_first(wired, clock):
    cfg = Config()
    gr, rr = start(H.radio, cfg)
    go, link = start(H.observer_link, cfg)
    s = wired[0]
    assert holds(s) == [HOLD_ON]
    gt, r = observing_test(link)
    clock[0] += 21
    r.ping()
    assert holds(s) == [HOLD_ON], s.sent
    end(gt)
    clock[0] += 21
    r.ping()
    assert holds(s) == [HOLD_ON, HOLD_ON], s.sent
    end(go)                                         # the observer's teardown leaves the writer's link alone
    assert not s.closed
    end(gr)
    assert holds(s)[-1] == HOLD_OFF and s.closed


def test_observer_only_run_after_21_s_sends_no_hold(wired, clock):
    go, link = start(H.observer_link, Config())
    gt, r = observing_test(link)
    clock[0] += 21
    r.ping()
    end(gt)
    end(go)
    assert holds(wired[0]) == [] and wired[0].closed


def fail_startup(self):
    raise D.DebugLinkError("language read failed")


def test_startup_failure_after_promotion_releases_the_hold_and_keeps_the_observers_link(wired, monkeypatch):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    monkeypatch.setattr(H.Radio, "language_english", fail_startup)
    g = plain(H.radio)(cfg)
    with pytest.raises(D.DebugLinkError):
        next(g)
    s = wired[0]
    assert holds(s) == [HOLD_ON, HOLD_OFF], s.sent           # taken, then released
    assert not s.closed and not link.link._held              # the observer's link stays, read-only
    assert getattr(cfg, "_rfoundry_radio_started") is False
    end(go)                                                  # not marked started: the observer closes it
    assert s.closed and holds(s) == [HOLD_ON, HOLD_OFF]


def test_startup_failure_of_a_fresh_radio_releases_and_closes(wired, monkeypatch):
    cfg = Config()
    monkeypatch.setattr(H.Radio, "language_english", fail_startup)
    g = plain(H.radio)(cfg)
    with pytest.raises(D.DebugLinkError):
        next(g)
    s = wired[0]
    assert holds(s) == [HOLD_ON, HOLD_OFF] and s.closed, s.sent
    assert getattr(cfg, "_rfoundry_radio") is None and len(wired) == 1


def test_startup_failure_on_the_first_step_is_released_too(wired, monkeypatch):
    cfg = Config()
    go, link = start(H.observer_link, cfg)

    def boom(config, radio):
        raise RuntimeError("remember failed")
    monkeypatch.setattr(H.bringup_plugin, "remember_firmware", boom)
    with pytest.raises(RuntimeError):
        next(plain(H.radio)(cfg))
    assert holds(wired[0]) == [HOLD_ON, HOLD_OFF] and not wired[0].closed
    end(go)
    assert wired[0].closed


def serial_with(monkeypatch, wired, answers):
    def serial_for_url(url, baud, timeout=None):
        wired.append(FakeSerial({k: list(v) for k, v in answers.items()}))
        return wired[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)


@pytest.mark.parametrize("observe", [True, False])
def test_a_ping_that_raises_oserror_closes_the_port_and_is_no_radio(wired, monkeypatch, observe):
    serial_with(monkeypatch, wired, {D.PING: ["oserror"]})
    cfg = Config()
    fixture = H.observer_link if observe else H.radio
    with pytest.raises(Skipped, match="bench.*port gone"):
        next(plain(fixture)(cfg))
    s = wired[0]
    assert s.closed, "the port is left open"
    if observe:
        assert D.LINK_HOLD not in s.cmds(), s.sent
    else:       # the ping comes before the writer's hold, so none was taken
        assert D.LINK_HOLD not in s.cmds(), s.sent
    assert getattr(cfg, "_rfoundry_radio", None) is None


def test_a_ping_that_raises_oserror_after_the_hold_lets_go_of_it(wired, monkeypatch):
    serial_with(monkeypatch, wired, {D.PING: [D.ST_OK, "oserror"]})
    cfg = Config()
    with pytest.raises(Skipped, match="bench.*port gone"):
        next(plain(H.radio)(cfg))
    s = wired[0]
    assert s.closed, "the port is left open"
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON, HOLD_OFF], s.sent
    assert getattr(cfg, "_rfoundry_radio", None) is None


def test_a_lost_hold_answer_is_let_go_of_at_close(wired, monkeypatch):
    serial_with(monkeypatch, wired, {D.LINK_HOLD: ["lost"]})
    link = D.DebugLink(PORT, timeout=0.2)           # holds at open (hold_session): no answer
    assert not link._held and link._hold_maybe
    link.close()
    s = wired[0]
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON, HOLD_OFF], s.sent
    assert s.closed


def test_a_single_lost_promotion_answer_is_retried_and_the_writer_runs_held(wired, monkeypatch):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    wired[0].answers[D.LINK_HOLD] = ["lost"]         # the first hold's answer is lost, the second's comes
    gr, r = start(H.radio, cfg)
    s = wired[0]
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON, HOLD_ON], s.sent
    assert r.link._held and not r.link._hold_maybe
    end(gr)
    end(go)
    assert [p for c, p in s.sent if c == D.LINK_HOLD][-1] == HOLD_OFF and s.closed


def test_a_promotion_with_no_answer_fails_the_startup_before_any_write(wired, monkeypatch):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    s = wired[0]
    s.answers[D.LINK_HOLD] = ["lost"] * 3 + [D.ST_OK]    # every try lost; the release is answered
    monkeypatch.setattr(H.Radio, "auto_lock_off", lambda self: pytest.fail("a write after a failed hold"))
    with pytest.raises(D.DebugLinkError, match="LINK_HOLD was not confirmed"):
        next(plain(H.radio)(cfg))
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON] * 3 + [HOLD_OFF], s.sent
    assert set(s.cmds()) <= READ_ONLY | {D.LINK_HOLD}
    assert not s.closed and getattr(cfg, "_rfoundry_radio_started") is False
    end(go)
    assert s.closed


def test_a_writer_only_run_whose_open_hold_is_lost_retries_before_it_writes(wired, monkeypatch):
    serial_with(monkeypatch, wired, {D.LINK_HOLD: ["lost"]})
    cfg = Config()
    gr, r = start(H.radio, cfg)
    s = wired[0]
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON, HOLD_ON], s.sent
    assert r.link._held
    end(gr)


@contextlib.contextmanager
def writer_only_bench_skip():
    """The radio fixture's contract when it opens the link itself (no observer before it) and its hold is not confirmed
    (hil_plugin._radio_object, bringup_plugin.no_radio): a [bench] skip raised while the link's error is handled. A
    start that goes through, another skip or a bare DebugLinkError fails the test"""
    with pytest.raises(Skipped) as caught:
        yield
    e = caught.value
    assert getattr(e, "kind", None) == "bench", e.msg
    assert e.msg.startswith("[bench] radio not reachable: LINK_HOLD was not confirmed"), e.msg
    assert isinstance(e.__context__, D.DebugLinkError) and "LINK_HOLD was not confirmed" in str(e.__context__)


def recovers(monkeypatch, wired, build="watched"):
    """The control after a failed start: with a radio that answers, the same fixture starts, holds and lets go"""
    monkeypatch.setattr(H.Radio, "tx_gate", lambda self, on, confirm=False: True)     # no_writes() forbade them
    monkeypatch.setattr(H.Radio, "auto_lock_off", lambda self: False)
    if build == "plain":
        watchless(monkeypatch, wired)
    else:
        serial_with(monkeypatch, wired, {})
    n = len(wired)
    gr, r = start(H.radio, Config())
    assert len(wired) == n + 1 and r.link._held and not wired[n].closed
    end(gr)
    assert wired[n].closed and holds(wired[n])[-1] == HOLD_OFF, wired[n].sent


def test_a_writer_only_run_that_never_gets_a_hold_answer_fails_and_closes(wired, monkeypatch):
    serial_with(monkeypatch, wired, {D.LINK_HOLD: ["lost"] * 4 + [D.ST_OK]})
    cfg = Config()
    with writer_only_bench_skip():
        next(plain(H.radio)(cfg))
    s = wired[0]
    assert len(wired) == 1 and s.closed and getattr(cfg, "_rfoundry_radio", None) is None
    # three tries, then the unanswered takes are handed back: the first release's answer is lost, the second's comes
    assert holds(s) == [HOLD_ON] * 3 + [HOLD_OFF] * 2 and not s.answers[D.LINK_HOLD], s.sent
    assert set(s.cmds()) <= READ_ONLY | {D.LINK_HOLD}, s.sent
    recovers(monkeypatch, wired)


def test_firmware_without_link_hold_still_starts(wired, monkeypatch):
    serial_with(monkeypatch, wired, {D.LINK_HOLD: [1, 1, 1, 1]})      # status 1: unknown command, an answer
    cfg = Config()
    gr, r = start(H.radio, cfg)
    end(gr)
    assert wired[0].closed


def test_a_startup_failure_after_a_lost_hold_answer_releases_and_keeps_the_error(wired, monkeypatch):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    monkeypatch.setattr(H.Radio, "language_english", fail_startup)
    # the hold itself is answered; the failure comes later, and the release's answer is lost once before it comes
    wired[0].answers[D.LINK_HOLD] = [D.ST_OK, "lost", D.ST_OK]
    with pytest.raises(D.DebugLinkError, match="language read failed"):
        next(plain(H.radio)(cfg))
    s = wired[0]
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON, HOLD_OFF, HOLD_OFF], s.sent
    assert not link.link._held and not link.link._hold_maybe and not s.closed
    end(go)
    assert s.closed


def test_a_lost_release_answer_is_asked_again_at_close(wired, monkeypatch):
    cfg = Config()
    gr, r = start(H.radio, cfg)
    s = wired[0]
    s.answers[D.LINK_HOLD] = ["lost", "lost", "lost"]      # every release try of the teardown: no answer
    with pytest.raises(pytest.fail.Exception, match="not confirmed let go"):      # surfaced, never dropped
        next(gr)
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON, HOLD_OFF, HOLD_OFF, HOLD_OFF] and s.closed


def test_an_observer_never_writes_whatever_the_answers(wired, monkeypatch):
    serial_with(monkeypatch, wired, {D.PING: [D.ST_OK], D.INFO_CHIP: ["lost"]})
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    gt, r = observing_test(link)
    r.ping()
    end(gt)
    end(go)
    assert D.LINK_HOLD not in wired[0].cmds() and wired[0].closed


def no_writes(monkeypatch):
    """A write after a hold that was not confirmed fails the test (the TX limit is the radio fixture's first one)"""
    monkeypatch.setattr(H.Radio, "tx_gate", lambda self, on: pytest.fail("a TX gate write on an unconfirmed link"))
    monkeypatch.setattr(H.Radio, "auto_lock_off", lambda self: pytest.fail("a write on an unconfirmed link"))


@pytest.mark.parametrize("answers", [["lost", D.ST_BAD_ARG, D.ST_BAD_ARG, D.ST_OK],
                                     [D.ST_BAD_ARG, D.ST_BAD_ARG, D.ST_BAD_ARG, D.ST_OK],
                                     ["lost", D.ST_BUSY, D.ST_BAD_ARG, D.ST_OK]])
def test_an_ambiguous_status_confirms_nothing_observer_first(wired, monkeypatch, answers):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    s = wired[0]
    s.answers[D.LINK_HOLD] = list(answers)
    no_writes(monkeypatch)
    with pytest.raises(D.DebugLinkError, match="LINK_HOLD was not confirmed"):
        next(plain(H.radio)(cfg))
    # three tries, then the release if one is owed, and not one other write
    owed = [HOLD_OFF] if "lost" in answers[:3] else []      # refused takes owe no handback
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON] * 3 + owed, s.sent
    assert set(s.cmds()) <= READ_ONLY | {D.LINK_HOLD} and not link.link._hold_maybe
    end(go)


def test_a_lost_then_bad_argument_hold_is_released_when_the_writer_only_run_fails(wired, monkeypatch):
    serial_with(monkeypatch, wired, {D.LINK_HOLD: ["lost", D.ST_BAD_ARG, D.ST_BAD_ARG, D.ST_BAD_ARG, D.ST_OK]})
    no_writes(monkeypatch)
    cfg = Config()
    with writer_only_bench_skip():
        next(plain(H.radio)(cfg))
    s = wired[0]
    # three tries, then a release answered "bad argument" settles nothing and is asked again
    assert holds(s) == [HOLD_ON] * 3 + [HOLD_OFF] * 2 and not s.answers[D.LINK_HOLD], s.sent
    assert set(s.cmds()) <= READ_ONLY | {D.LINK_HOLD}
    assert s.closed and getattr(cfg, "_rfoundry_radio", None) is None
    recovers(monkeypatch, wired)


def test_an_unanswered_release_stays_possibly_held_after_a_failed_startup(wired, monkeypatch):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    s = wired[0]
    s.answers[D.LINK_HOLD] = ["lost"] + [D.ST_BAD_ARG] * 8       # three tries, then both releases (3 tries each)
    no_writes(monkeypatch)
    with pytest.raises(D.DebugLinkError):
        next(plain(H.radio)(cfg))
    assert link.link._hold_maybe                      # the release got no settling answer
    s.answers[D.LINK_HOLD] = []
    end(go)                                           # the observer's close asks once more, answered
    assert [p for c, p in s.sent if c == D.LINK_HOLD][-1] == HOLD_OFF and not link.link._hold_maybe and s.closed


def test_only_unknown_command_is_evidence_of_a_build_without_link_hold(wired, monkeypatch):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    s = wired[0]
    s.answers[D.LINK_HOLD] = ["lost", D.ST_UNKNOWN_CMD]
    gr, r = start(H.radio, cfg)                       # start-up goes on, unheld
    assert r.link._hold_unsupported and not r.link._held and not r.link._hold_maybe
    end(gr)
    end(go)
    assert [p for c, p in s.sent if c == D.LINK_HOLD] == [HOLD_ON, HOLD_ON]     # nothing to let go of


@pytest.fixture
def quick_time(monkeypatch):
    """Time that runs on its own: every look at the clock is 0.1 s later, every sleep 1 s"""
    t = [0.0]

    def monotonic():
        t[0] += 0.1
        return t[0]
    fake = types.SimpleNamespace(monotonic=monotonic, sleep=lambda x: t.__setitem__(0, t[0] + 1),
                                 strftime=D.time.strftime)
    monkeypatch.setattr(D, "time", fake)
    monkeypatch.setattr(rfoundry_hil, "time", fake)


def reopening(monkeypatch, wired, per_open):
    """The ports after the first: answers of each reopening's LINK_HOLD, in order (the last one repeats)"""
    real = D.serial.serial_for_url

    def serial_for_url(url, baud, timeout=None):
        n = len(wired)
        ans = per_open[min(n - 1, len(per_open) - 1)] if n else []
        wired.append(FakeSerial({D.LINK_HOLD: list(ans)} if n else {}))
        return wired[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)


def test_one_lost_reacquisition_is_retried_before_the_next_write(wired, monkeypatch, quick_time):
    reopening(monkeypatch, wired, [["lost"]])
    cfg = Config()
    gr, r = start(H.radio, cfg)
    with r.released():
        pass
    s = wired[1]
    r.link.tx_limit(block=True)                       # the next write
    sent = [(c, p) for c, p in s.sent]
    assert [p for c, p in sent if c == D.LINK_HOLD] == [HOLD_ON, HOLD_ON], sent
    last_hold = max(i for i, (c, _) in enumerate(sent) if c == D.LINK_HOLD)
    assert sent.index(next(x for x in sent if x[0] == D.RADIO)) > last_hold, "a write before the hold was confirmed"
    assert r.link._held
    end(gr)


def test_a_reacquisition_never_confirmed_raises_and_leaves_no_hold_or_open_port(wired, monkeypatch, quick_time):
    reopening(monkeypatch, wired, [["lost"] * 99])
    cfg = Config()
    gr, r = start(H.radio, cfg)
    with pytest.raises(D.DebugLinkError, match="did not come back"):
        with r.released():
            pass
    assert all(p.closed for p in wired), "a reopened port was left open"
    for p in wired[1:]:
        assert D.RADIO not in p.cmds(), "a write on an unconfirmed link"
        assert [x for c, x in p.sent if c == D.LINK_HOLD][-1] == HOLD_OFF      # let go of at each failure


def watchless(monkeypatch, wired, per_open=None):
    """Every port is a build without CONFIG_CRASH_LOG; per_open: each opening's own LINK_HOLD answers (plain tries)"""
    per_open = per_open or [[]]

    def serial_for_url(url, baud, timeout=None):
        n = len(wired)
        wired.append(FakeSerial({D.LINK_HOLD: list(per_open[min(n, len(per_open) - 1)])}, no_watch=True))
        return wired[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)


WATCHED = bytes([1]) + struct.pack("<H", 120)
PLAIN = bytes([1])


def test_a_build_without_crash_log_gets_a_plain_confirmed_hold_writer_only(wired, monkeypatch, clock):
    watchless(monkeypatch, wired)
    cfg = Config()
    gr, r = start(H.radio, cfg)
    s = wired[0]
    assert holds(s) == [WATCHED, PLAIN], s.sent      # the watch is unavailable, the plain hold is taken
    assert r.link._held and not r.link._hold_maybe and not r.link._hold_unsupported
    clock[0] += 21
    r.ping()                                         # the refresh asks the watch again, then plain
    assert holds(s) == [WATCHED, PLAIN] * 2, s.sent
    end(gr)
    assert holds(s)[-1] == HOLD_OFF and s.closed


def test_a_build_without_crash_log_promotion_and_reopening_keep_a_plain_hold(wired, monkeypatch, clock):
    watchless(monkeypatch, wired)
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    gr, r = start(H.radio, cfg)
    assert holds(wired[0]) == [WATCHED, PLAIN] and r.link._held
    with r.released():
        pass
    s = wired[1]
    assert holds(s) == [WATCHED, PLAIN] and r.link._held, s.sent      # the new link asks the watch again
    r.link.tx_limit(block=True)
    clock[0] += 21
    r.ping()
    assert holds(s) == [WATCHED, PLAIN] * 2, s.sent
    end(gr)
    end(go)


def test_a_plain_hold_that_fails_on_a_build_without_crash_log_blocks_every_write(wired, monkeypatch):
    # unavailable is not "no LINK_HOLD": the watch answer settles nothing, and a plain hold answered bad argument
    watchless(monkeypatch, wired, [[D.ST_BAD_ARG] * 8])
    no_writes(monkeypatch)
    cfg = Config()
    with writer_only_bench_skip():
        next(plain(H.radio)(cfg))
    s = wired[0]
    assert s.closed and getattr(cfg, "_rfoundry_radio", None) is None
    assert set(s.cmds()) <= READ_ONLY | {D.LINK_HOLD}, s.sent
    assert holds(s) and all(p != HOLD_OFF for p in holds(s)), s.sent    # every take refused: nothing to hand back
    recovers(monkeypatch, wired, "plain")


def test_a_lost_plain_hold_is_retried_and_a_failed_one_is_let_go_of(wired, monkeypatch):
    watchless(monkeypatch, wired, [["lost"]])        # the watch try is unavailable, the plain one lost; the next works
    cfg = Config()
    gr, r = start(H.radio, cfg)
    assert r.link._held
    end(gr)
    wired.clear()
    watchless(monkeypatch, wired, [["lost"] * 4 + [D.ST_OK]])
    no_writes(monkeypatch)
    cfg = Config()
    with writer_only_bench_skip():
        next(plain(H.radio)(cfg))
    s = wired[0]
    assert holds(s)[-1] == HOLD_OFF and s.closed, s.sent
    assert getattr(cfg, "_rfoundry_radio", None) is None
    recovers(monkeypatch, wired, "plain")


def test_the_observer_never_asks_for_a_hold_on_a_build_without_crash_log(wired, monkeypatch, clock):
    watchless(monkeypatch, wired)
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    gt, r = observing_test(link)
    clock[0] += 21
    r.ping()
    end(gt)
    end(go)
    assert holds(wired[0]) == [] and wired[0].closed


def reacquiring(monkeypatch, wired, per_open):
    """The ports after the first: each reopening's PING and LINK_HOLD answers (the last repeats)"""
    def serial_for_url(url, baud, timeout=None):
        n = len(wired)
        cfg = per_open[min(n - 1, len(per_open) - 1)] if n else {}
        wired.append(FakeSerial({k: list(v) for k, v in cfg.items()}))
        return wired[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)


def test_reacquire_that_never_answers_closes_every_candidate_and_reports_the_cause(wired, monkeypatch, quick_time):
    reacquiring(monkeypatch, wired, [{D.PING: [D.ST_UNAVAILABLE] * 5}])
    gr, r = start(H.radio, Config())
    old = r.link
    old.close()
    with pytest.raises(D.DebugLinkError, match="did not come back .* in 80 tries; last: .*0x") as e:
        r.reacquire(80, 0.25, "PPP")
    assert e.value.__cause__ is not None
    assert r.link is old, "a failed candidate was installed"
    assert len(wired) == 81 and all(p.closed for p in wired), "a candidate was left open"
    for p in wired[1:]:
        assert D.RADIO not in p.cmds()


def test_reacquire_recovers_on_a_later_attempt_and_closes_the_failed_ones(wired, monkeypatch, quick_time):
    # the first two candidates do not answer a ping (unavailable); the third does
    reacquiring(monkeypatch, wired, [{D.PING: [D.ST_UNAVAILABLE]}, {D.PING: [D.ST_UNAVAILABLE]}, {}])
    gr, r = start(H.radio, Config())
    r.link.close()
    r.reacquire(80, 0.25, "PPP")
    assert len(wired) == 4 and wired[1].closed and wired[2].closed and not wired[3].closed
    assert r.link.s._port is wired[3] and r.link._held
    assert holds(wired[1]) == [] and holds(wired[2]) == []      # a candidate that does not answer as a radio is never held
    end(gr)
    assert wired[3].closed


def test_reacquire_whose_hold_is_not_confirmed_never_installs_that_link(wired, monkeypatch, quick_time):
    reacquiring(monkeypatch, wired, [{D.LINK_HOLD: [D.ST_BAD_ARG] * 4}, {}])
    gr, r = start(H.radio, Config())
    old = r.link
    old.close()
    r.reacquire(5, 0.25, "PPP")
    assert wired[1].closed and r.link.s._port is wired[2] and r.link._held
    assert D.RADIO not in wired[1].cmds()


def radio_frames(s):
    return [i for i, (c, _) in enumerate(s.sent) if c == D.RADIO]


def write_twice(r):
    """Two writer requests (the TX limit, as the radio fixture sends it); the errors each raised"""
    errs = []
    for _ in range(2):
        try:
            r.link.tx_limit(block=True)
        except D.DebugLinkError as e:
            errs.append(e)
    return errs


@pytest.mark.parametrize("watched", [True, False])
@pytest.mark.parametrize("answers", [[D.ST_BAD_ARG] * 6, ["lost"] * 6, [D.ST_BAD_ARG, "lost", D.ST_BUSY] * 2])
def test_a_failed_renewal_after_the_idle_expiry_blocks_every_writer_request(wired, monkeypatch, clock, watched, answers):
    if watched:
        pass
    else:
        watchless(monkeypatch, wired)
    cfg = Config()
    gr, r = start(H.radio, cfg)
    s = wired[0]
    first = [(c, p) for c, p in s.sent if c == D.LINK_HOLD]
    assert first[-1][1] == (WATCHED if watched else PLAIN)
    refresh = WATCHED                               # a build without the watch is asked for it again
    s.answers[D.LINK_HOLD] = list(answers)
    clock[0] += 61                                  # the radio let go after 60 s of silence
    errs = write_twice(r)
    assert len(errs) == 2 and all("not sent" in str(e) for e in errs), errs
    assert radio_frames(s) == [], "a writer request went out on a hold that was not confirmed"
    assert not r.link._held and r.link._hold_maybe
    assert [p for c, p in s.sent if c == D.LINK_HOLD][len(first):][0] == refresh      # the renewal as the link asks it
    assert D.LINK_HOLD in s.cmds()
    # the radio answers again: the next write comes after a confirmed hold, and the renewal timer restarts
    s.answers[D.LINK_HOLD] = []
    n = len(s.sent)
    r.link.tx_limit(block=True)
    tail = s.sent[n:]
    # the chip is read before the hold is asked for, and again before the securing frame (each write is judged on its own fresh read)
    takes = [D.INFO_CHIP, D.LINK_HOLD] * (1 if watched else 2)
    assert [c for c, _ in tail] == takes + [D.INFO_CHIP, D.RADIO], tail
    assert r.link._held and not r.link._hold_maybe
    clock[0] += 5
    r.link.tx_limit(block=True)                     # inside the 20 s: no new hold frame
    assert [c for c, _ in s.sent[n:]].count(D.LINK_HOLD) == (1 if watched else 2)
    end(gr)
    assert s.sent[-1] == (D.LINK_HOLD, HOLD_OFF) and s.closed


def test_a_renewal_rejected_once_and_confirmed_on_the_retry_lets_the_request_go_after_it(wired, monkeypatch, clock):
    cfg = Config()
    gr, r = start(H.radio, cfg)
    s = wired[0]
    s.answers[D.LINK_HOLD] = [D.ST_BAD_ARG]
    clock[0] += 61
    n = len(s.sent)
    r.link.tx_limit(block=True)
    # one identity read before each attempt of the renewal (rejected once, asked again), one before the securing frame that follows
    assert [c for c, _ in s.sent[n:]] == [D.INFO_CHIP, D.LINK_HOLD, D.INFO_CHIP, D.LINK_HOLD, D.INFO_CHIP, D.RADIO], s.sent[n:]
    assert r.link._held
    end(gr)


def test_a_failed_renewal_still_releases_at_close(wired, monkeypatch, clock):
    cfg = Config()
    gr, r = start(H.radio, cfg)
    s = wired[0]
    s.answers[D.LINK_HOLD] = ["lost"] * 3
    clock[0] += 61
    with pytest.raises(D.DebugLinkError, match="not sent"):
        r.link.tx_limit(block=True)
    end(gr)
    assert s.sent[-1] == (D.LINK_HOLD, HOLD_OFF) and s.closed and D.RADIO not in s.cmds()[-6:]


def test_a_link_without_link_hold_is_never_gated_after_the_idle_expiry(wired, monkeypatch, clock):
    serial_with(monkeypatch, wired, {D.LINK_HOLD: [D.ST_UNKNOWN_CMD]})
    cfg = Config()
    gr, r = start(H.radio, cfg)
    s = wired[0]
    assert r.link._hold_unsupported and not r.link._held
    clock[0] += 61
    r.link.tx_limit(block=True)
    r.link.tx_limit(block=True)
    assert len(radio_frames(s)) == 2 and holds(s) == [WATCHED]
    end(gr)


def test_observer_reads_after_the_idle_expiry_send_no_hold_and_are_never_gated(wired, monkeypatch, clock):
    cfg = Config()
    go, link = start(H.observer_link, cfg)
    gr, rr = start(H.radio, cfg)
    s = wired[0]
    s.answers[D.LINK_HOLD] = [D.ST_BAD_ARG] * 6      # the writer's link would now be unconfirmed
    gt, r = observing_test(link)
    clock[0] += 61
    n = len(s.sent)
    r.ping()                                         # an observer's read goes out and asks for no hold
    assert [c for c, _ in s.sent[n:]] == [D.PING]
    end(gt)
    s.answers[D.LINK_HOLD] = []                      # the radio answers again: the handback at the end is confirmed
    end(gr)
    end(go)


# ── The hold's whole life as one matrix: start-up, promotion, refresh, reopening and teardown, on a build with the
# watch, a build without it and firmware without LINK_HOLD, each with a lost or rejected reply (once, and for good) ──

BUILDS = ["watched", "plain", "unsupported"]
FAULTS = {"none": [], "lost_once": ["lost"], "rejected_once": [D.ST_BAD_ARG],
          "lost_for_good": ["lost"] * 400, "rejected_for_good": [D.ST_BAD_ARG] * 400}
FOR_GOOD = ("lost_for_good", "rejected_for_good")
STAGES = ["startup", "promotion", "refresh", "reopening"]


def lifecycle_ports(monkeypatch, wired, build, fault, stage):
    """Ports of a build; the fault is in the LINK_HOLD answers of the port the stage exercises: the first for start-up
    and promotion, the second for a reopening; for a refresh it is set by the test"""
    def serial_for_url(url, baud, timeout=None):
        n = len(wired)
        # a reopening's fault lasts: for good, on every port after the first; once, on the first of them only
        faulty = (n >= 1 if fault in FOR_GOOD else n == 1) if stage == "reopening" else \
            (n == 0 and stage in ("startup", "promotion"))
        answers = list(FAULTS[fault]) if faulty and build != "unsupported" else []
        if build == "unsupported":
            answers = [D.ST_UNKNOWN_CMD] * 400
        wired.append(FakeSerial({D.LINK_HOLD: answers}, no_watch=(build == "plain")))
        return wired[-1]
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)


# firmware without LINK_HOLD answers unknown command whatever else is lost: one fault case covers it
CASES = [(b, f, st) for b in BUILDS for f in FAULTS for st in STAGES if b != "unsupported" or f == "none"]


@pytest.mark.parametrize("build,fault,stage", CASES)
def test_hold_lifecycle_matrix(wired, monkeypatch, clock, build, fault, stage):
    no_writes(monkeypatch)
    lifecycle_ports(monkeypatch, wired, build, fault, stage)
    cfg = Config()
    supported = build != "unsupported"
    fails = fault in FOR_GOOD and supported
    monkeypatch.setattr(H.Radio, "tx_gate", lambda self, on, confirm=False: True)         # the fixture's own writes are not the probe
    monkeypatch.setattr(H.Radio, "grant", grant_stub)
    monkeypatch.setattr(H.Radio, "auto_lock_off", lambda self: False)
    gr = go = None
    if stage == "startup":
        if fails:
            with writer_only_bench_skip():
                next(plain(H.radio)(cfg))
            p = wired[0]
            assert p.closed and D.RADIO not in p.cmds() and getattr(cfg, "_rfoundry_radio", None) is None
            # a refused take owes no handback; an unanswered one does, before the close
            assert (HOLD_OFF in holds(p)) == (fault != "rejected_for_good"), p.sent
            recovers(monkeypatch, wired, build)
            return
        gr, r = start(H.radio, cfg)
    elif stage == "promotion":
        go, link = start(H.observer_link, cfg)
        assert holds(wired[0]) == [], "the observer asked for a hold"
        if fails:
            with pytest.raises(D.DebugLinkError, match="not confirmed"):
                next(plain(H.radio)(cfg))
            p = wired[0]
            assert not p.closed and D.RADIO not in p.cmds() and getattr(cfg, "_rfoundry_radio_started") is False
            # a refused take owes no handback; an unanswered one does
            assert any(x == HOLD_OFF for c, x in p.sent if c == D.LINK_HOLD) == (fault != "rejected_for_good")
            p.answers[D.LINK_HOLD] = []             # answered again: the observer's close hands the hold back, confirmed
            end(go)
            assert p.closed
            return
        gr, r = start(H.radio, cfg)
    elif stage == "refresh":
        gr, r = start(H.radio, cfg)
        s = wired[0]
        s.answers[D.LINK_HOLD] = list(FAULTS[fault]) if supported else [D.ST_UNKNOWN_CMD]
        clock[0] += 61
        before = len(radio_frames(s))
        if fails:
            assert len(write_twice(r)) == 2 and len(radio_frames(s)) == before, "a write on a lost hold"
            s.answers[D.LINK_HOLD] = []             # the radio answers again: the next write follows a hold
            n = len(s.sent)
            r.link.tx_limit(block=True)
            takes = [D.INFO_CHIP, D.LINK_HOLD] * (2 if build == "plain" else 1)
            assert [c for c, _ in s.sent[n:]] == takes + [D.INFO_CHIP, D.RADIO]
        else:
            r.link.tx_limit(block=True)
            assert len(radio_frames(s)) == before + 1
    else:
        gr, r = start(H.radio, cfg)
        if fails:
            with pytest.raises(D.DebugLinkError, match="did not come back"):
                with r.released():
                    pass
            for p in wired[1:]:
                assert p.closed and D.RADIO not in p.cmds(), p.sent
            return
        with r.released():
            pass
        assert wired[1].cmds().index(D.LINK_HOLD) > 0 or not supported        # its chip is read before it holds
        r.link.tx_limit(block=True)
    # success: confirmed (or compatible) before the write, and teardown lets go
    assert r.link._held or r.link._hold_unsupported
    port = r.link.s
    end(gr)
    gr = None
    assert port.closed
    if supported:
        assert [x for c, x in port.sent if c == D.LINK_HOLD][-1] == HOLD_OFF
    else:
        assert holds(port) == [WATCHED]
    if go is not None:
        end(go)
