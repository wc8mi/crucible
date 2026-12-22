# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The board's P25 receive filter test (boards/*/hil/test_*_p25_filter.py) on a simulated link, with the real
Radio.restore and Radio.wait_for. The link applies each request a few polls after it is sent, as the radio does
(requests queue behind its task). The test must start only when its temporary mode change can be undone exactly, wait
for the confirmed restoration within a bound, and report a cleanup it could not finish. No radio: these run anywhere,
and the board's own file needs one (its autouse board check)."""
import glob
import importlib.util
import os
import sys
import types

import pytest

import rfoundry_hil as H
from rfoundry_debug import DebugLinkError

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FILES = glob.glob(os.path.join(ROOT, "boards", "*", "hil", "test_*_p25_filter.py"))
assert FILES, "the board's P25 filter test"
spec = importlib.util.spec_from_file_location("board_p25_filter", FILES[0])
module = importlib.util.module_from_spec(spec)
sys.modules["board_p25_filter"] = module
spec.loader.exec_module(module)
run_filter = module.run_filter


class SimLink:
    """The debug link of a DMR channel or VFO. A request takes effect `delay` polls after it is sent, in order
    (never_revert: a mode request back to DMR is accepted and never takes effect; refuse_revert: the radio answers it
    with an error status)."""

    def __init__(self, *, vfo="0", temp=0, split="0", delay=2, p25_delay=None, never_revert=False,
                 refuse_revert=False, repeater_op="0", foreign=None, lost_reply=None, no_counters=False):
        self.s = {"vfo": vfo, "zone_index": "0", "zone_pos": "3", "rx_hz": "446075000", "power": "2",
                  "power_count": "5", "squelch": "3", "monitor": "0", "channel_number": "4", "hotspot": "0",
                  "hostlink": "idle", "mode": "dmr", "temp": hex(temp), "split": split, "temporary": "0",
                  "ch.mode": "dmr", "ch.repeater_operation": repeater_op}
        self.base = dict(self.s)
        self.delay, self.p25_delay = delay, delay if p25_delay is None else p25_delay
        self.never_revert, self.refuse_revert = never_revert, refuse_revert
        self.s.update(req_handled="100", req_dropped="0")
        self.polls, self.due, self.pending, self.sent = 0, 0, [], []
        self.lost_reply, self.no_counters = lost_reply, no_counters
        if foreign is not None:     # an unrelated request (a key press, another host) already queued ahead of the test
            self._queue(lambda: self.s.update(monitor=self.s["monitor"]), foreign, "foreign")

    def _queue(self, fn, delay, name):
        self.sent.append(name)
        self.due = max(self.due, self.polls + delay)    # the radio takes them in order
        self.pending.append((self.due, fn))

    def view(self, sections=None):
        self.polls += 1
        for item in [p for p in self.pending if p[0] <= self.polls]:
            self.pending.remove(item)
            item[1]()
            self.s["req_handled"] = str(int(self.s["req_handled"]) + 1)
        v = dict(self.s)
        if self.no_counters:
            v.pop("req_handled"), v.pop("req_dropped")
        v["p25.on"] = "1" if v["mode"] == "p25" else "0"
        v["dmr.active"] = "1" if v["mode"] == "dmr" else "0"
        return v

    def dmr_fields(self, mode=None, cc=None, ts=None):
        if mode == "dmr" and self.refuse_revert:
            raise DebugLinkError("refused", status=2)

        def apply():
            if mode == "dmr" and self.never_revert:
                return
            self.s["mode"] = mode
            self.s["ch.repeater_operation"] = "0"       # a mode request drops a temporary repeater operation
            if self.s["vfo"] == "0":
                self.s["temp"] = hex(int(self.s["temp"], 0) | 0x80)
        self._queue(apply, self.p25_delay if mode == "p25" else self.delay, f"mode {mode}")
        if self.lost_reply == mode:     # queued, but the reply never reached the host
            raise DebugLinkError("timeout", status=None)

    def clear_temporary(self):
        def apply():
            # BACK reverts every temporary change, the talkaround too
            self.s.update(temp="0x00", split="0", mode=self.base["mode"], power=self.base["power"],
                          **{"ch.repeater_operation": "0"},
                          squelch=self.base["squelch"])
        self._queue(apply, self.delay, "clear_temporary")

    def vfo(self, on):
        self._queue(lambda: self.s.update(vfo="1" if on else "0"), self.delay, "vfo")

    def vfo_set(self, hz):
        self._queue(lambda: self.s.update(rx_hz=str(hz)), self.delay, "vfo_set")

    def zone(self, index):
        self._queue(lambda: self.s.update(zone_index=str(index)), self.delay, "zone")

    def zone_pos(self, pos):
        self._queue(lambda: self.s.update(zone_pos=str(pos)), self.delay, "zone_pos")

    def monitor(self, on):
        self._queue(lambda: self.s.update(monitor="1" if on else "0"), self.delay, "monitor")

    def _stepped_bits(self):
        """Power and squelch off the channel's own values are temporary changes (bits 0 and 1 of temp)"""
        bits = int(self.s["temp"], 0) & ~0x03
        bits |= 0x01 if self.s["power"] != self.base["power"] else 0
        bits |= 0x02 if self.s["squelch"] != self.base["squelch"] else 0
        self.s["temp"] = hex(bits)

    def power_step(self, d):
        def apply():
            self.s["power"] = str((int(self.s["power"]) + d) % 5)
            self._stepped_bits()
        self._queue(apply, 0, "power")

    def squelch_step(self, d):
        def apply():
            self.s["squelch"] = str(int(self.s["squelch"]) + d)
            self._stepped_bits()
        self._queue(apply, 0, "squelch")

    def chip_reg(self, chip, reg):
        assert (chip, reg) == (0, 0x43)
        return 0x3028 if self.s["mode"] == "p25" else 0x3048


@pytest.fixture
def fake_time(monkeypatch):
    """A clock the polls advance: no real waiting, and the bounds are the real ones (wait_for's, _req_until's)."""
    t = [0.0]
    monkeypatch.setattr(H, "time", types.SimpleNamespace(monotonic=lambda: t[0], sleep=lambda s: t.__setitem__(0, t[0] + s)))
    monkeypatch.setattr(module, "diag_lines", lambda radio: ["x rf B"])
    return t


def make_radio(link):
    r = H.Radio.__new__(H.Radio)
    r.link = link
    return r


def final(link):
    for _ in range(30):     # let anything still queued land, as the radio would
        link.view()
    return link.s


def test_channel_restored_with_delayed_link(fake_time):
    link = SimLink(delay=3)
    run_filter(make_radio(link))
    s = final(link)
    assert s["mode"] == "dmr" and int(s["temp"], 0) == 0 and link.sent[0] == "mode p25" and "clear_temporary" in link.sent


def test_vfo_restored_with_delayed_link(fake_time):
    link = SimLink(vfo="1", delay=3)
    run_filter(make_radio(link))
    assert final(link)["mode"] == "dmr"


def test_vfo_queued_p25_does_not_beat_the_readback(fake_time):
    # The P25 request lands late (the wait for it times out). A readback right after the DMR request still shows DMR:
    # the old state. The cleanup must wait until P25 has run and been undone, not trust that readback
    link = SimLink(vfo="1", delay=2, p25_delay=60)
    with pytest.raises(AssertionError, match="P25 running"):
        run_filter(make_radio(link))
    # Back from the cleanup, the radio has run both requests: nothing is left queued to change the mode later
    assert link.pending == [] and link.s["mode"] == "dmr" and link.sent == ["mode p25", "mode dmr"]


def test_unconfirmed_cleanup_is_reported_not_swallowed(fake_time):
    link = SimLink(vfo="1", never_revert=True)
    with pytest.raises(AssertionError, match="cleanup") as e:
        run_filter(make_radio(link))
    assert "P25" in str(e.value) and fake_time[0] < 60, "bounded"


def test_cleanup_error_is_reported_with_the_test_failure(fake_time):
    link = SimLink(vfo="1", p25_delay=60, refuse_revert=True)
    with pytest.raises(AssertionError, match="cleanup") as e:
        run_filter(make_radio(link))
    assert "P25 running" in str(e.value), "the test's own failure is kept"


def test_talkaround_blocks_before_any_change(fake_time):
    # A temporary talkaround is not in the temp bits, and BACK would drop it
    link = SimLink(split="1")
    with pytest.raises(pytest.skip.Exception):
        run_filter(make_radio(link))
    assert link.sent == [] and link.s["split"] == "1"


def test_active_temporary_change_blocks_before_any_change(fake_time):
    link = SimLink(temp=0x80)
    with pytest.raises(pytest.skip.Exception):
        run_filter(make_radio(link))
    assert link.sent == [] and link.s["temp"] == "0x80"


def test_power_and_squelch_steps_are_kept(fake_time):
    link = SimLink(temp=0x01)
    link.s["power"] = "3"       # the channel's own is 2: this run is at a temporary power
    run_filter(make_radio(link))
    s = final(link)
    assert s["mode"] == "dmr" and s["power"] == "3" and int(s["temp"], 0) == 1


def test_channel_queued_p25_is_undone_after_it_runs(fake_time):
    # The P25 request lands late, so a read right after the timeout shows the temp bits as they were: the restore would
    # find nothing to undo. The cleanup waits for the request to run, then restores from what the radio shows
    link = SimLink(p25_delay=60)
    with pytest.raises(AssertionError, match="P25 running"):
        run_filter(make_radio(link))
    assert link.pending == [] and link.s["mode"] == "dmr" and int(link.s["temp"], 0) == 0


def test_dedicated_repeater_operation_blocks_before_any_change(fake_time):
    # split and the temp bits read zero, but the channel's own repeater operation is a talkaround: BACK clears it
    link = SimLink(repeater_op="1")
    with pytest.raises(pytest.skip.Exception):
        run_filter(make_radio(link))
    assert link.sent == [] and link.s["ch.repeater_operation"] == "1"


def test_unrelated_queued_request_cannot_stand_in_for_the_p25_request(fake_time):
    # A request queued ahead of the test lands after the P25 one is sent; its counter step is not the P25 request's
    link = SimLink(foreign=2, p25_delay=60)
    with pytest.raises(AssertionError, match="P25 running"):
        run_filter(make_radio(link))
    assert link.pending == [] and link.s["mode"] == "dmr" and int(link.s["temp"], 0) == 0


def test_unrelated_queued_request_in_the_vfo(fake_time):
    link = SimLink(vfo="1", foreign=2, p25_delay=60)
    with pytest.raises(AssertionError, match="P25 running"):
        run_filter(make_radio(link))
    assert link.pending == [] and link.s["mode"] == "dmr"


def test_missing_counters_skip_before_any_change(fake_time):
    link = SimLink(no_counters=True)
    with pytest.raises(pytest.skip.Exception):
        run_filter(make_radio(link))
    assert link.sent == []


def test_lost_reply_after_enqueue_is_still_cleaned_up(fake_time):
    # The P25 request was queued but its reply was lost: the test must count it as sent, and undo it
    link = SimLink(lost_reply="p25", p25_delay=60)
    with pytest.raises(AssertionError):
        run_filter(make_radio(link))
    assert link.pending == [] and link.s["mode"] == "dmr" and int(link.s["temp"], 0) == 0


def test_lost_reply_of_the_vfo_revert_is_counted_and_confirmed(fake_time):
    link = SimLink(vfo="1", lost_reply="dmr")
    run_filter(make_radio(link))
    assert link.pending == [] and link.s["mode"] == "dmr"


def test_uncertain_cleanup_is_reported_explicitly(fake_time):
    # The revert was queued, its reply was lost, and the radio never ran it as a revert (the mode stays P25): the state
    # does not come back, so the cleanup is unconfirmed, and the message says so
    link = SimLink(vfo="1", never_revert=True, lost_reply="dmr")
    with pytest.raises(AssertionError, match="cleanup NOT confirmed"):
        run_filter(make_radio(link))
