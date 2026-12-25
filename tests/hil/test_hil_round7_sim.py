# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Round 7 of #594: one authority at the port, and a replacement link that is this radio before it is anything else.

The real Radio, DebugLink and session over a fake serial port with a radio behind it that answers as the firmware does for
the commands a HIL run uses (LINK_HOLD, PING, INFO_CHIP, PTT, RADIO op 35 and the core view's txlim). Nothing here touches a
device: the port is a fake, and every test reads the frames that reached it. What is checked:

  - the port (DebugLink.gate/secure): a writer's link sends reads, LINK_HOLD, the PTT release and the TX block until its
    owner secured it, and nothing else, whatever calls: no order of fixtures, no observer's exit, no failed transition
    makes it writable;
  - a replacement link (reconnect, reacquire) is read-only until its chip says it is this radio's; another chip or none
    never gets a hold, and the candidate replaces the old link only after the PTT release, the block and the
    authorized list are confirmed on it; a failed candidate leaves the radio as it was and its unconfirmed handback on
    record until a confirmed one;
  - the transitions of the test TX limit: a list only from a block read back just before it, never a stale list of the
    same size; replies of the wrong length confirm nothing; a raw LINK_HOLD sequence number is never used twice."""
import collections
import struct

import pytest

import hil_config
import hil_session as HS
import rfoundry_debug as D
import rfoundry_hil as H

PORT = "/dev/crucci-no-radio"
UID = (0x1111, 0x2222, 0x3333)
OTHER_UID = (0x9999, 0x2222, 0x3333)


class RadioPort:
    """A serial port with a radio behind it: what the firmware answers for the commands a HIL run uses, and a record of every
    frame it received. answers[cmd]: statuses for the next requests of that command (default OK)."""

    def __init__(self, uid=UID, has_limit=True, answers=None, limit_stuck=False, hold_reply=b"", dedicated=False):
        """dedicated: a build with CONFIG_TX_LIMIT_TEST (radio-features.md 3.1.1): it starts blocked, and its core view
        carries txlim.test=1 and txlim.hz, the list in the order it was set. view_extra: lines added to the core view
        after the limit's (a reply the radio cut, a wrong line); hz_line: the whole txlim.hz line when it is to differ"""
        self.dedicated = dedicated
        self.hz, self.view_extra, self.hz_line = (), "", None
        self.tail = True                    # the limit's two counters follow its list, as the firmware writes them (False: the group was cut)
        self.sent, self.out, self.closed = [], bytearray(), False
        self.uid, self.has_limit, self.limit_stuck = uid, has_limit, limit_stuck
        self.answers = {k: list(v) for k, v in (answers or {}).items()}
        self.limit = ("block", 0) if dedicated else ("off", 0)     # the core view's txlim and txlim.n; a dedicated image starts blocked
        self.uptime_ms = 60000              # the link view's uptime_ms (a property, it follows the sim's clock); a restart sets it back
        self.held = False
        self.ptt_down = False
        self.tx_hz = 146520000              # the core view's tx_hz: the channel the radio is on (a test may retune it)
        self.hold_reply = hold_reply        # bytes after the status of a LINK_HOLD answer (a wrong-length reply)
        self.body_override = {}             # cmd -> bytes after the status
        self.on_write = None
        self.draws = 1                      # the link view's ui.draws; 0 is the start-up splash

    @property
    def uptime_ms(self):
        return self._up_base + int((D.time.monotonic() - self._up_t0) * 1000)

    @uptime_ms.setter
    def uptime_ms(self, v):
        self._up_base, self._up_t0 = int(v), D.time.monotonic()

    def restart(self):
        """The radio restarts: the limit is RAM only, so an ordinary build starts with none and a dedicated one blocked;
        the hold and the injected key are gone; the uptime starts again"""
        self.limit, self.hz = (("block", 0) if self.dedicated else ("off", 0)), ()
        self.held = self.ptt_down = False
        self.uptime_ms = 0

    @property
    def in_waiting(self):
        return len(self.out)

    def cmds(self):
        return [c for c, _ in self.sent]

    def frames(self, cmd):
        return [p for c, p in self.sent if c == cmd]

    def limit_writes(self):
        """(block, hz list) of every RADIO op 35 request that reached the radio"""
        out = []
        for p in self.frames(D.RADIO):
            if p[:1] == bytes([D.OP_TX_LIMIT]):
                n = p[2]
                out.append((bool(p[1] & 1), struct.unpack_from(f"<{n}I", p, 3) if n else ()))
        return out

    def write(self, data):
        if self.closed:
            raise OSError("port closed")
        cmd, seq = data[2], data[3]
        n = data[4] | (data[5] << 8)
        payload = bytes(data[6:6 + n])
        self.sent.append((cmd, payload))
        if self.on_write is not None:
            self.on_write(self, cmd, payload)
        st = self.answers.get(cmd, [])
        status = st.pop(0) if st else D.ST_OK
        if cmd == D.INFO_CHIP and self.uid is None:
            status = D.ST_UNAVAILABLE
        if cmd == D.RADIO and payload[:1] == bytes([D.OP_TX_LIMIT]) and not self.has_limit:
            status = D.ST_UNKNOWN_CMD
        body = b""
        if status == D.ST_OK:
            body = self._effect(cmd, payload)
        if cmd in self.body_override and status == D.ST_OK:
            body = self.body_override[cmd]
        self.out += D.frame(cmd | 0x80, seq, bytes([status]) + body)
        return len(data)

    def _effect(self, cmd, payload):
        if cmd == D.LINK_HOLD:
            self.held = payload[:1] == b"\x01"
            return self.hold_reply
        if cmd == D.PING:
            return payload
        if cmd == D.PTT:
            self.ptt_down = payload[:1] == b"\x01"
            ms = struct.unpack_from("<H", payload, 1)[0] if len(payload) == 3 else 0
            return struct.pack("<H", ms if 0 < ms <= 10000 else 10000)      # the firmware echoes the clamped time-out
        if cmd == D.INFO_CHIP:
            return struct.pack("<IH3IIBBHBB", 0x10006413, 1024, *self.uid, 0, 0, 0, 0, 0, 0) + bytes([1])
        if cmd == D.RADIO and payload[:1] == bytes([D.OP_TX_LIMIT]) and not self.limit_stuck:
            block, n = bool(payload[1] & 1), payload[2]
            self.limit = ("block" if block else "list" if n else "off", n)
            self.hz = struct.unpack_from(f"<{n}I", payload, 3) if n else ()
        if cmd == D.GET_VIEW:
            self.uptime_ms += 10
            text = f"ui.draws={self.draws}\nuptime_ms={self.uptime_ms}\nstate={'tx' if self.ptt_down else 'idle'}\n"
            text += f"input.injected={'0x00000100' if self.ptt_down else '0x00000000'}\ntx_hz={self.tx_hz}\n"
            if self.has_limit:
                text += f"txlim={self.limit[0]}\ntxlim.n={self.limit[1]}\n"
                if self.dedicated:
                    text += "txlim.test=1\n" + (self.hz_line if self.hz_line is not None else f"txlim.hz={','.join(map(str, self.hz))}\n")
                if self.tail:
                    text += "txlim.refused=0\ntxlim.last_hz=0\n"     # the limit's last lines: a view without them was cut inside the group
                text += self.view_extra
            return struct.pack("<IB", 1, 0xFF) + text.encode()
        return b""

    def read(self, n=1):
        data, self.out = bytes(self.out[:n]), self.out[n:]
        return data

    def close(self):
        self.closed = True


@pytest.fixture
def ports(monkeypatch):
    """The ports the next opens get, in order; every port opened is kept in `opened`"""
    queue, opened = collections.deque(), []

    def serial_for_url(url, baud, timeout=None):
        p = queue.popleft() if queue else out.default()
        opened.append(p)
        return p
    monkeypatch.setattr(D.serial, "serial_for_url", serial_for_url)
    monkeypatch.setattr(D.DebugLink, "hold_session", True)
    monkeypatch.setattr(D.DebugLink, "hold_watch_s", 0)
    monkeypatch.setattr(H.time, "sleep", lambda s: None)
    monkeypatch.setattr(hil_config, "run_tx_mhz", lambda config=None: [146.52])
    out = types_ns(queue=queue, opened=opened, default=RadioPort)
    return out


def types_ns(**kw):
    import types
    return types.SimpleNamespace(**kw)


def radio(ports, **kw):
    p = RadioPort(**kw)
    ports.queue.append(p)
    return H.Radio(PORT), p


def secured_radio(ports, **kw):
    """A writer whose PTT release and block were confirmed and the port granted, as the session does it"""
    r, p = radio(ports, **kw)
    assert HS.secure(r) is None
    return r, p


def refused(link, cmd, payload=b""):
    with pytest.raises(D.DebugLinkError, match="not secured|read-only"):
        link.request(cmd, payload)


# ── the port: one authority ─────────────────────────────────────────────────────────────────────────────────────────

WRITES = [(D.KEY, bytes([0, 1, 2])), (D.PTT, bytes([1])), (D.PTT, bytes([1, 0x10, 0x27])),
          (D.RADIO, bytes([D.OP_ZONE_POS, 0, 1])), (D.RADIO, bytes([D.OP_TX_LIMIT, 0, 1]) + struct.pack("<I", 146520000)),
          (D.RADIO, bytes([D.OP_TX_LIMIT, 0, 0])), (D.RADIO, bytes([D.OP_TX_LIMIT, 1, 1]) + struct.pack("<I", 146520000)),
          (D.DMR_DATA, bytes([1, 0, 0])), (D.REBOOT, bytes(4)), (D.DETOUR, bytes([1])), (D.CHIP_REG, bytes([0, 0, 0x43, 0x81, 1, 2]))]
IDS = [f"{c:02x}-{p.hex()}" for c, p in WRITES]


@pytest.mark.parametrize("cmd,payload", WRITES, ids=IDS)
def test_a_writer_that_is_not_secured_sends_nothing_but_reads_a_hold_a_release_and_the_block(ports, cmd, payload):
    r, p = radio(ports)
    n = len(p.sent)
    refused(r.link, cmd, payload)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.s.write(D.frame(cmd, 77, payload))           # nor at the raw port
    assert len(p.sent) == n, p.sent[n:]
    # what it may send: reads, the PTT release, the block, the hold
    r.link.ping()
    r.link.ptt(False)
    r.link.tx_limit(block=True)
    r.link.hold(True)
    r.link.view(["core"])
    assert D.KEY not in p.cmds() and p.limit == ("block", 0)


def test_a_secured_link_writes_and_a_revoke_closes_it_again(ports):
    r, p = secured_radio(ports)
    r.link.key("ok")
    assert D.KEY in p.cmds()
    r.revoke()
    n = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    assert len(p.sent) == n
    r.link.ptt(False)                                       # the way back stays open
    r.grant()
    r.link.key("ok")


def test_a_new_link_starts_unsecured_whatever_the_last_one_was(ports):
    r, p = radio(ports)                                     # no limit of this run to put back: nothing secures the candidate
    r.link.close()
    q = RadioPort()
    ports.queue.append(q)
    r.reacquire(1, 0, "the test")
    assert r.link.gated and not r.link.secured and r.link.s._port is q
    refused(r.link, D.KEY, bytes([0, 1, 2]))
    assert D.KEY not in q.cmds()


def test_an_observer_that_leaves_never_makes_a_link_writable(ports):
    r, p = radio(ports)                                     # a writer whose link nobody secured
    r.observing(True)
    r.observing(False)
    refused(r.link, D.KEY, bytes([0, 1, 2]))
    r2, p2 = radio(ports)
    r2.revoke()                                             # a writer whose transition is unconfirmed
    r2.observing(True)
    r2.observing(False)
    refused(r2.link, D.RADIO, bytes([D.OP_ZONE_POS, 0, 1]))
    ro = H.Radio(PORT, observe=True)                        # an observer's own link
    ports.opened[-1].sent.clear()
    ro.observing(True)
    ro.observing(False)
    with pytest.raises(D.DebugLinkError, match="read-only"):
        ro.link.request(D.KEY, bytes([0, 1, 2]))
    assert ports.opened[-1].sent == [] and D.LINK_HOLD not in ports.opened[-1].cmds()


def test_a_transition_that_goes_unknown_revokes_the_port(ports):
    r, p = secured_radio(ports)
    cfg = types_ns(_rfoundry_radio=r)
    s = HS.session_of(cfg)
    s._confirmed(r, "promoted")
    r.link.key("ok")
    s._go(HS.UNKNOWN, "a test of this class")
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")
    s._confirmed(r, "confirmed again")
    r.link.key("ok")


def test_a_firmware_without_the_limit_is_never_granted_and_nothing_is_written(ports):
    r, p = radio(ports, has_limit=False)
    err = HS.secure(r)
    assert err and "no test TX limit" in err or "TX block" in err
    refused(r.link, D.KEY, bytes([0, 1, 2]))
    with pytest.raises(H.TxBlockError) as e:
        HS.secure_first(r)
    assert e.value.missing
    assert D.KEY not in p.cmds() and not r.link.secured


def test_over_the_air_nothing_is_gated(monkeypatch):
    link = D.DebugLink.__new__(D.DebugLink)
    link.air = True
    rr = H.Radio.__new__(H.Radio)
    rr.link = link
    rr.grant()                                              # nothing to say: the radio refuses writes there itself
    assert "secured" not in link.__dict__ or not link.__dict__["secured"]


# ── the start-up and the restore come after the PTT release and the block ────────────────────────────────────────────

def test_no_key_or_setting_goes_out_before_the_ptt_release_and_the_block_are_confirmed(ports):
    r, p = radio(ports)
    with pytest.raises(D.DebugLinkError, match="not secured"):
        r.link.key("ok")                                    # the settings reset presses keys
    assert D.KEY not in p.cmds()
    HS.secure_first(r)
    order = [c for c in p.cmds() if c in (D.PTT, D.RADIO, D.KEY)]
    assert order == [D.PTT, D.RADIO], order
    assert p.limit == ("block", 0) and not p.ptt_down


def test_the_ptt_release_that_cannot_be_confirmed_leaves_the_port_closed(ports):
    r, p = radio(ports, answers={D.PTT: [D.ST_REFUSED] * 40})
    with pytest.raises(H.TxBlockError, match="PTT not confirmed released"):
        HS.secure_first(r)
    refused(r.link, D.KEY, bytes([0, 1, 2]))
    assert p.limit == ("block", 0)                          # the block was asked for whatever the PTT said


# ── the transitions of the limit ─────────────────────────────────────────────────────────────────────────────────────

def test_a_list_is_asked_for_only_from_a_block_read_back_just_before(ports):
    r, p = secured_radio(ports)
    p.limit = ("list", 1)                                   # an earlier test's list, the same size as the next one
    r.tx_gate(True)
    w = p.limit_writes()
    assert w[-2:] == [(True, ()), (False, (146520000,))], w
    assert p.limit == ("list", 1)


def test_a_stale_list_of_the_same_size_is_never_taken_for_the_requested_one(ports):
    r, p = secured_radio(ports)
    p.limit, p.limit_stuck = ("list", 1), True              # the radio shows an old list and applies nothing
    with pytest.raises(H.TxBlockError, match="'block' is expected"):
        r.tx_gate(True)
    assert (False, (146520000,)) not in p.limit_writes(), "a list was asked for without a block read back"


def test_a_list_the_radio_acknowledges_but_does_not_show_is_an_error(ports):
    r, p = secured_radio(ports)
    orig = p._effect

    def effect(cmd, payload):
        out = orig(cmd, payload)
        if cmd == D.RADIO and payload[2] == 1:              # the list request: applied, shown with another count
            p.limit = ("list", 2)
        return out
    p._effect = effect
    with pytest.raises(H.TxBlockError, match="with 2 frequencies"):
        r.tx_gate(True)


# ── replies of the wrong length confirm nothing ──────────────────────────────────────────────────────────────────────

def test_a_hold_answer_with_more_than_a_status_confirms_nothing(ports):
    p = RadioPort(hold_reply=b"\x00")
    ports.queue.append(p)
    with pytest.raises(D.DebugLinkError, match="LINK_HOLD was not confirmed"):
        H.Radio(PORT)
    assert p.closed


@pytest.mark.parametrize("n", [0, 1, 3])
def test_a_ptt_answer_that_is_not_two_bytes_is_a_transport_error(ports, n):
    r, p = radio(ports)
    p.body_override[D.PTT] = bytes(n)
    with pytest.raises(D.DebugLinkError, match="answer, 2 expected"):
        r.link.ptt(False)


def test_a_tx_limit_answer_with_data_is_a_transport_error(ports):
    r, p = radio(ports)
    p.body_override[D.RADIO] = b"\x01"
    with pytest.raises(D.DebugLinkError, match="answer, none expected"):
        r.link.tx_limit(block=True)


@pytest.mark.parametrize("n", [0, 20, 27, 30])
def test_a_chip_answer_of_the_wrong_length_gives_no_uid(ports, n):
    p = RadioPort()
    p.body_override[D.INFO_CHIP] = bytes(n)
    ports.queue.append(p)
    r = H.Radio(PORT)
    assert r.uid is None


# ── a raw LINK_HOLD sequence number is never outstanding twice ───────────────────────────────────────────────────────

def _link(ports):
    r, p = radio(ports)
    return r.link, p


def test_the_same_raw_hold_sequence_is_not_sent_twice_while_its_answer_may_come(ports):
    link, p = _link(ports)
    link.s.write(D.frame(D.LINK_HOLD, 200, bytes([1])))
    n = len(p.sent)
    with pytest.raises(D.DebugLinkError, match="sequence 200"):
        link.s.write(D.frame(D.LINK_HOLD, 200, bytes([0])))
    assert len(p.sent) == n


def test_a_raw_hold_with_the_links_own_current_sequence_is_not_sent(ports):
    link, p = _link(ports)
    link.ping()
    n = len(p.sent)
    with pytest.raises(D.DebugLinkError, match=f"sequence {link.seq}"):
        link.s.write(D.frame(D.LINK_HOLD, link.seq, bytes([1])))
    assert len(p.sent) == n


def test_a_read_only_link_refuses_a_duplicate_raw_handback_too(ports):
    ro = H.Radio(PORT, observe=True)
    link = ro.link
    link._held = True                                       # as if it held a port
    link._pin_uid = tuple(ro.uid)                           # the writer's chip, which the hold was taken from
    link.s.write(D.frame(D.LINK_HOLD, 50, bytes([0])))
    with pytest.raises(D.DebugLinkError, match="sequence 50"):
        link.s.write(D.frame(D.LINK_HOLD, 50, bytes([0])))


# ── a replacement link: this radio's chip first, read-only, and nothing else ────────────────────────────────────────

def reads_only(port):
    return set(port.cmds()) <= {D.PING, D.INFO_CHIP}


def test_a_candidate_with_another_chip_never_gets_a_hold_on_reacquire(ports):
    r, old = secured_radio(ports)
    r.link.close()
    other = RadioPort(uid=OTHER_UID)
    ports.queue.extend([other] * 1)
    with pytest.raises(D.DebugLinkError, match="another radio"):
        r.reacquire(1, 0, "PPP")
    assert reads_only(other) and other.closed and not other.held
    assert D.LINK_HOLD not in other.cmds()


def test_a_candidate_with_another_chip_never_gets_a_hold_on_reconnect(ports):
    r, old = secured_radio(ports)
    other = RadioPort(uid=OTHER_UID)
    ports.queue.append(other)
    with pytest.raises(AssertionError, match="did not come back"):
        r.reconnect(timeout=0.01)
    assert reads_only(other) and other.closed and not other.held


def test_a_candidate_whose_chip_does_not_say_is_not_held_or_installed(ports):
    r, old = secured_radio(ports)
    link0, epoch, port = r.link, r.epoch, r.port
    r.link.close()
    silent = RadioPort(uid=None)
    ports.queue.append(silent)
    with pytest.raises(D.DebugLinkError, match="did not give its UID"):
        r.reacquire(1, 0, "PPP")
    assert reads_only(silent) and silent.closed and D.LINK_HOLD not in silent.cmds()
    assert r.link is link0 and r.epoch == epoch and r.port == port


def test_the_same_chip_is_read_before_it_is_held(ports):
    r, old = secured_radio(ports)
    r.link.close()
    new = RadioPort()
    ports.queue.append(new)
    r.reacquire(1, 0, "PPP")
    cmds = new.cmds()
    assert cmds.index(D.INFO_CHIP) < cmds.index(D.LINK_HOLD) and cmds.index(D.PING) < cmds.index(D.LINK_HOLD)
    assert r.link.s._port is new and r.epoch == 1 and new.held


def test_a_writer_whose_chip_was_never_read_is_refused_every_write_by_the_model(ports):
    """No UID, no write, the securing frames included: a path is not an identity (an owner decision, #594). A writer whose
    chip was never read is not reopened on its own port, and nothing but reads reaches the candidate"""
    p = RadioPort(uid=None)
    ports.queue.append(p)
    r = H.Radio(PORT)
    assert r.uid is None
    r.link.close()
    q = RadioPort(uid=None)
    ports.queue.append(q)
    with pytest.raises(D.DebugLinkError, match="cannot be identified"):
        r.reacquire(1, 0, "PPP")
    writes = [c for c in q.cmds() if c not in (D.PING, D.INFO_CHIP, D.GET_VIEW, D.VERSION)]
    assert writes == [] and q.closed, q.cmds()


# ── the install is atomic ────────────────────────────────────────────────────────────────────────────────────────────

def ready(ports, wants):
    """A radio that set a test TX limit this run, asked for as `wants`, and whose link is closed for another protocol"""
    r, old = secured_radio(ports)
    r.tx_gate(not wants[0] or False)                         # the limit is in use: this run set it
    r._gate_wants = wants
    r.link.close()
    return r, old


def test_a_candidate_on_which_the_block_does_not_show_replaces_nothing(ports):
    r, old = ready(ports, (True, ()))
    link0, epoch, port = r.link, r.epoch, r.port
    stuck = RadioPort(limit_stuck=True)
    ports.queue.append(stuck)
    with pytest.raises(D.DebugLinkError, match="'block' is expected"):
        r.reacquire(1, 0, "PPP")
    assert r.link is link0 and r.epoch == epoch and r.port == port
    assert stuck.closed and not stuck.held                  # its hold was handed back with the close
    assert stuck.cmds().count(D.PTT) >= 1 and D.KEY not in stuck.cmds()


def test_a_candidate_whose_ptt_release_is_not_confirmed_is_discarded_before_its_block(ports):
    r, old = ready(ports, (True, ()))
    link0, epoch = r.link, r.epoch
    bad = RadioPort(answers={D.PTT: [D.ST_REFUSED] * 40})
    ports.queue.append(bad)
    with pytest.raises(D.DebugLinkError, match="PTT was not confirmed released"):
        r.reacquire(1, 0, "PPP")
    assert r.link is link0 and r.epoch == epoch and bad.closed
    assert D.RADIO not in bad.cmds()                        # a block is not asked for on a link whose PTT is unknown


def test_the_candidate_is_given_ptt_then_block_then_the_authorized_list_in_that_order(ports):
    r, old = ready(ports, (False, (146.52,)))
    r.test_active = True
    new = RadioPort()
    ports.queue.append(new)
    r.reacquire(1, 0, "PPP")
    frames = [(c, p[:1], p[1:3]) for c, p in new.sent if c in (D.PTT, D.RADIO)]
    assert [c for c, _, _ in frames] == [D.PTT, D.RADIO, D.RADIO], frames
    assert new.limit_writes() == [(True, ()), (False, (146520000,))] and new.limit == ("list", 1)
    assert new.cmds().index(D.LINK_HOLD) < new.cmds().index(D.PTT)


def test_a_dedicated_candidate_is_given_the_verified_list_and_its_readback_is_exact(ports):
    """A dedicated image comes up blocked: the candidate takes the run's verified list only for a running test, and only
    when the radio lists those very frequencies"""
    r, old = ready(ports, (False, (146.52,)))
    r.test_active = True
    new = RadioPort(dedicated=True)
    assert new.limit == ("block", 0)                        # blocked from its first instant, before the host asks
    ports.queue.append(new)
    r.reacquire(1, 0, "PPP")
    assert new.limit_writes() == [(True, ()), (False, (146520000,))] and new.hz == (146520000,)
    assert r.link._proof["test"] is True and r.link._proof["hz"] == (146520000,)


def test_a_dedicated_candidate_that_lists_other_frequencies_is_reblocked_and_discarded(ports):
    r, old = ready(ports, (False, (146.52,)))
    r.test_active = True
    new = RadioPort(dedicated=True)

    def lie(port, cmd, payload):                            # the block reads back true; the list's count is right, its frequency is not
        if cmd == D.RADIO and payload[:1] == bytes([D.OP_TX_LIMIT]) and payload[2]:
            port.hz_line = "txlim.hz=146545000\n"
    new.on_write = lie
    ports.queue.append(new)
    link0, epoch = r.link, r.epoch
    with pytest.raises(D.DebugLinkError, match="holds"):
        r.reacquire(1, 0, "PPP")
    assert r.link is link0 and r.epoch == epoch and new.closed
    assert new.limit_writes()[-1] == (True, ())             # reblocked before it was let go of
    new.hz_line = None
    assert new.limit == ("block", 0) and new.hz == ()      # never left on a list


def test_without_a_running_test_only_the_block_comes_back_after_a_restart(ports):
    r, old = ready(ports, (False, (146.52,)))
    r.test_active = False
    new = RadioPort()
    ports.queue.append(new)
    r.reacquire(1, 0, "PPP")
    assert new.limit_writes() == [(True, ())] and new.limit == ("block", 0)


def test_reconnect_replays_the_block_on_the_candidate_before_it_replaces_the_link(ports):
    r, old = ready(ports, (True, ()))
    new = RadioPort()
    ports.queue.append(new)
    link0 = r.link
    r.reconnect(timeout=1)
    assert r.link is not link0 and new.limit == ("block", 0) and r.epoch == 1
    assert new.cmds().index(D.LINK_HOLD) < new.cmds().index(D.PTT) < new.cmds().index(D.RADIO)


# ── a hold the radio did not confirm let go of stays on record ───────────────────────────────────────────────────────

def test_a_failed_candidates_unconfirmed_handback_is_kept_and_reported_at_the_end(ports):
    r, old = ready(ports, (True, ()))
    bad = RadioPort(limit_stuck=True, answers={D.LINK_HOLD: [D.ST_OK] + [D.ST_BAD_ARG] * 12})
    ports.queue.append(bad)
    with pytest.raises(D.DebugLinkError):
        r.reacquire(1, 0, "PPP")
    assert r.unsettled, "the radio may still hold its port for a link that is gone"
    cfg = types_ns(_rfoundry_radio=r, _rfoundry_radio_started=True, _rfoundry_owned_started=True)
    s = HS.session_of(cfg)
    # The link left on the radio is the old, closed one. A grant is read from the radio now (no cached evidence stands in
    # for a read), so it cannot be made over a closed link; the test puts the session in its confirmed state by hand,
    # because what it checks is the end of the run's report of the handback, not the grant.
    sent_before = len(old.sent) + len(bad.sent)
    with pytest.raises((D.DebugLinkError, OSError, ValueError)):
        r.grant()
    assert len(old.sent) + len(bad.sent) == sent_before, "a grant over a closed link sent a frame"
    r.grant = lambda: None
    s._confirmed(r, "x")
    left = s.end()
    assert left and "not confirmed let go of" in left, left


def test_every_failure_of_a_candidate_keeps_its_unconfirmed_handback(ports):
    """the same evidence whichever step failed: the hold, the PTT release, the block"""
    for answers, stuck in [({D.PTT: [D.ST_REFUSED] * 40}, False), ({}, True)]:
        r, old = ready(ports, (True, ()))
        answers = dict(answers)
        answers[D.LINK_HOLD] = [D.ST_OK] + [D.ST_BAD_ARG] * 12
        ports.queue.append(RadioPort(limit_stuck=stuck, answers=answers))
        with pytest.raises(D.DebugLinkError):
            r.reacquire(1, 0, "PPP")
        assert r.unsettled, answers


def test_a_link_that_is_replaced_without_the_radios_word_on_its_handback_is_remembered(ports):
    r, old = secured_radio(ports)
    old.answers[D.LINK_HOLD] = [D.ST_BAD_ARG] * 12          # the radio never confirms this link's handback
    new = RadioPort()
    ports.queue.append(new)
    r.reconnect(timeout=1)
    assert r.unsettled
    # a handback the radio does confirm, on a verified link, ends the record
    r.close()
    assert not r.unsettled


def test_a_run_with_nothing_on_record_reports_nothing(ports):
    r, old = secured_radio(ports)
    cfg = types_ns(_rfoundry_radio=r, _rfoundry_radio_started=True, _rfoundry_owned_started=True)
    s = HS.session_of(cfg)
    s._confirmed(r, "x")
    assert s.end() is None


# ── every replacement failure point, at both entries ─────────────────────────────────────────────────────────────────

FAULTS = {
    "foreign": dict(uid=OTHER_UID),
    "silent": dict(uid=None),
    "hold-refused": dict(answers={D.LINK_HOLD: [D.ST_BAD_ARG] * 12}),
    "ptt-refused": dict(answers={D.PTT: [D.ST_REFUSED] * 40}),
    "block-not-shown": dict(limit_stuck=True),
}


@pytest.mark.parametrize("entry", ["reacquire", "reconnect"])
@pytest.mark.parametrize("fault", FAULTS)
def test_a_replacement_that_fails_at_any_step_leaves_the_radio_as_it_was(ports, entry, fault):
    r, old = ready(ports, (True, ()))
    link0, epoch, port = r.link, r.epoch, r.port
    ports.default = lambda: RadioPort(**FAULTS[fault])      # every candidate the radio is offered has the fault
    with pytest.raises((D.DebugLinkError, AssertionError)):
        if entry == "reacquire":
            r.reacquire(2, 0, "PPP")
        else:
            r.reconnect(timeout=0.01)
    assert r.link is link0 and r.epoch == epoch and r.port == port
    for p in ports.opened[1:]:                              # every candidate: closed, no write that is not a securing frame
        assert p.closed
        assert set(p.cmds()) <= {D.PING, D.INFO_CHIP, D.LINK_HOLD, D.PTT, D.RADIO, D.GET_VIEW}, p.sent
        if fault in ("foreign", "silent"):
            assert D.LINK_HOLD not in p.cmds() and not p.held
        else:
            assert not p.ptt_down
            assert all(b is True and not m for b, m in p.limit_writes()), p.limit_writes()


# ── the restore puts the Monitor latch back last ─────────────────────────────────────────────────────────────────────

class OrderLink:
    """A radio on its channel that the restore finds with a temporary change, another power level and squelch and the Monitor
    latch on; each request is recorded in order"""
    air = False
    port = "fake"

    def __init__(self, move_after=None):
        self.s = dict(zone_index="0", vfo="0", zone_pos="0", vfo_index="0", rx_hz="146520000", channel_number="0",
                      mode="fm", temp="0x01", power="2", power_count="3", squelch="4", monitor="1", hotspot="0")
        self.log = []
        self.move_after = move_after

    def view(self, sections):
        return dict(self.s)

    def chip(self):
        return {"uid": "fake"}

    def clear_temporary(self):
        self.log.append("clear_temporary")
        self.s["temp"] = "0x00"

    def power_step(self, d):
        self.log.append("power_step")
        self.s["power"] = str((int(self.s["power"]) + d) % 3)
        if self.move_after == "power":
            self.s["zone_pos"] = "5"                        # the radio changes channel while the power steps

    def squelch_step(self, d):
        self.log.append("squelch_step")
        self.s["squelch"] = str(int(self.s["squelch"]) + d)

    def monitor(self, on):
        self.log.append("monitor")
        self.s["monitor"] = "1" if on else "0"

    def close(self):
        pass


def _restore_world(monkeypatch, link):
    monkeypatch.setattr(H, "time", types_ns(monotonic=__import__("time").monotonic, sleep=lambda s: None))
    monkeypatch.setattr(H, "DebugLink", lambda port, timeout=1.5, **opts: link)
    return H.Radio("fake")


SNAP = dict(vfo="0", vfo_index="0", zone_index="0", zone_pos="0", rx_hz="146520000", power="0", temp="0x00", squelch="0",
            monitor="0", channel_number="0", hotspot="0")


def test_the_monitor_latch_is_the_last_request_of_the_restore(monkeypatch):
    link = OrderLink()
    r = _restore_world(monkeypatch, link)
    r.restore(dict(SNAP))
    assert link.log[-1] == "monitor" and link.log.count("monitor") == 1, link.log
    assert link.log.index("clear_temporary") < link.log.index("power_step") < link.log.index("squelch_step") < link.log.index("monitor")
    assert link.s["monitor"] == "0"


def test_no_monitor_request_is_sent_when_the_power_steps_leave_the_snapshots_channel(monkeypatch):
    link = OrderLink(move_after="power")
    r = _restore_world(monkeypatch, link)
    with pytest.raises(AssertionError, match="not back where the snapshot was taken"):
        r.restore(dict(SNAP))
    assert "monitor" not in link.log and "power_step" in link.log


# ── the restore of an ordinary test follows a fresh PTT release and block ───────────────────────────────────────────

def test_a_fresh_ptt_release_and_block_come_before_every_restore(ports, monkeypatch):
    r, p = secured_radio(ports)
    cfg = types_ns(_rfoundry_radio=r)
    s = HS.session_of(cfg)
    s._confirmed(r, "x")
    seen = []

    def restore(snap):
        seen.append(([c for c in p.cmds() if c in (D.PTT, D.RADIO)][-2:], p.limit))
    with s.test_scope(r, False, lambda: {}, restore):
        p.limit = ("off", 0)                                # the test lifted the block
    assert seen == [([D.PTT, D.RADIO], ("block", 0))], seen


def test_the_restore_does_not_run_while_the_port_is_revoked(ports):
    r, p = secured_radio(ports)
    cfg = types_ns(_rfoundry_radio=r)
    s = HS.session_of(cfg)
    s._confirmed(r, "x")
    saw = []
    with s.test_scope(r, False, lambda: {}, lambda snap: saw.append(r.link.secured)):
        pass
    assert saw == [True]                                    # granted only after the PTT and the block were confirmed again
