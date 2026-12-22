# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""DM-36, RF set-up B, receive only. Register 0x43 is 0x3048 on a DMR channel and 0x3028 for P25 Phase 1
(hardware-dm36.md 8.6).

test_dm36_p25_filter_read_only changes nothing: it reads 0x43 on whatever DMR or P25 channel the radio is on.
test_dm36_p25_filter changes the mode as a temporary change (a VFO's own mode in the VFO) and puts it back. It starts
only when that can be undone exactly (check_start), counts its requests against the radio's request counter, and
reports a cleanup it could not confirm. tests/hil/test_hil_mode_restore_sim.py runs it on a simulated link, with no radio."""

import pytest

import rfoundry_hil
from rfoundry_debug import DebugLinkError
from rfoundry_hil import TEMP_STEPPED, _temp_bits, diag_lines, skip
from test_p25 import p25_ready


# What the test must find again: the debug link's keys that a mode change or BACK (clear temporary) could move
KEEP = ("mode", "vfo", "zone_index", "zone_pos", "rx_hz", "power", "squelch", "monitor", "split", "hotspot")
CLEANUP_S = 8.0     # the longest the radio gets to show the restoration
QUIET_S = 0.4       # the request counter must hold still this long before a change, and again before it is trusted


def handled(v):
    """Requests the radio core has taken off its queue (core view req_handled + req_dropped); None: firmware without them"""
    a, b = v.get("req_handled"), v.get("req_dropped")
    return None if a is None or b is None else int(a) + int(b)


def wait_quiet(radio, what="the request queue"):
    """The request counter after it held still for QUIET_S (nothing else is queued ahead of this test's requests), or
    skip: a radio that stays busy, or firmware without the counter, cannot be told from a request still on its way."""
    end = rfoundry_hil.time.monotonic() + 3.0
    last = handled(radio.core())
    if last is None:
        skip("not_built", "the core view has no req_handled/req_dropped: queued requests cannot be told apart")
    while rfoundry_hil.time.monotonic() < end:
        rfoundry_hil.time.sleep(QUIET_S)
        now = handled(radio.core())
        if now == last:
            return now
        last = now
    skip("state", f"{what} keeps changing: another source is sending requests")


def check_start(radio):
    """Skip unless the filter test may change the mode and put it back. Nothing is changed here. Radio.restore() undoes
    temporary changes with BACK, which also drops a temporary talkaround or reverse and the other temporary bits, so the
    test starts only on a channel or VFO that holds none of them: not in the temp bits, not in the core view's split,
    and not in the channel's own repeater operation (ch.repeater_operation: BACK or a mode request clears it even when
    split and temp read zero). Returns the request counter taken after the queue held still."""
    if not any(line.endswith(" rf B") for line in diag_lines(radio)):
        skip("no_hw", "needs RF set-up B")
    v = radio.view(["core", "channel"])
    if v.get("ch.mode") is None:
        skip("not_built", "the channel view section is missing: a temporary repeater operation cannot be ruled out")
    if v.get("mode") != "dmr":
        skip("state", "start on a DMR channel")
    if _temp_bits(v.get("temp")) & ~TEMP_STEPPED:
        skip("state", "a temporary change is active: clear it first, the test could not restore it exactly")
    if v.get("split") not in (None, "0"):
        skip("state", "a temporary talkaround or reverse is active: BACK would drop it, so the test would lose it")
    if v.get("ch.repeater_operation") not in (None, "0"):
        skip("state", "a repeater operation (talkaround or reverse) is active: the mode request or BACK would drop it")
    start = wait_quiet(radio)
    return v, start


def send(radio, mode):
    """Send a mode request. 1 if the radio may have queued it: it took it, or the reply was lost (a timeout leaves it
    unknown). 0 if the radio answered with an error status, which refuses it."""
    try:
        radio.link.dmr_fields(mode=mode)
    except DebugLinkError as e:
        if e.status is not None:
            return 0
        return 1
    return 1


def confirm_restored(radio, before, start, sent):
    """Wait, within CLEANUP_S, until the radio ran all `sent` requests (in order: its counter moved that far from the
    quiet value `start`) and shows what it showed before, on two reads apart with the counter holding still."""
    def back(v):
        if handled(v) is None or handled(v) < start + sent:
            return False
        return (v.get("p25.on") != "1" and v.get("dmr.active") == "1"
                and all(v.get(k) == before.get(k) for k in KEEP)
                and v.get("ch.repeater_operation") == before.get("ch.repeater_operation")
                and _temp_bits(v.get("temp")) == _temp_bits(before.get("temp")))
    v = radio.wait_for(back, CLEANUP_S, sections=("core", "channel", "p25", "dmr"), what="the mode restored")
    rfoundry_hil.time.sleep(QUIET_S)
    radio.wait_for(lambda w: back(w) and handled(w) == handled(v), 1.0, sections=("core", "channel", "p25", "dmr"),
                   what="the mode restored, confirmed")


def run_filter(radio):
    before, start = check_start(radio)
    snap = radio.snapshot()
    assert radio.link.chip_reg(0, 0x43) == 0x3048, "DMR receive filter"
    failure = None
    sent = 0
    try:
        sent += send(radio, "p25")
        radio.wait_for(lambda v: v.get("p25.on") == "1", 3.0, sections=("p25",), what="P25 running")
        assert radio.link.chip_reg(0, 0x43) == 0x3028, "P25 Phase 1 receive filter"
    except BaseException as e:      # noqa: BLE001 (reported after the cleanup)
        failure = e
    # Also after a failed assertion, a timeout or a lost reply above: the mode goes back to DMR, and the test says if
    # it could not show that it did
    problem = None
    try:
        if snap["vfo"] == "1":
            sent += send(radio, "dmr")
        # Until the radio ran what was sent, a read of the mode can be the old state: Radio.restore() would find
        # nothing to undo, and a match would be a stale one
        radio.wait_for(lambda v: handled(v) is not None and handled(v) >= start + sent, CLEANUP_S,
                       what="the mode requests run")
        radio.restore(snap)
        confirm_restored(radio, before, start, sent)
    except BaseException as e:      # noqa: BLE001
        problem = e
        # Best effort, in order behind everything queued: back to DMR whatever the state, then say it is unconfirmed
        try:
            if snap["vfo"] == "1":
                radio.link.dmr_fields(mode="dmr")
            else:
                radio.link.clear_temporary()
        except BaseException:   # noqa: BLE001
            pass
    if problem is not None:
        raise AssertionError(f"cleanup NOT confirmed, the radio may be left in P25 or with changed settings "
                             f"(check it by hand): {problem!r}"
                             + (f"; the test had already failed: {failure!r}" if failure is not None else "")) \
            from (failure or problem)
    if failure is not None:
        raise failure
    assert radio.link.chip_reg(0, 0x43) == 0x3048, "DMR receive filter after P25"


@pytest.mark.feature("p25", optional=True)
def test_dm36_p25_filter_read_only(radio):
    """Nothing is changed: 0x43 on the channel the radio is on, if it is a DMR or a P25 Phase 1 channel."""
    p25_ready(radio)
    if not any(line.endswith(" rf B") for line in diag_lines(radio)):
        skip("no_hw", "needs RF set-up B")
    v = radio.view(["core", "p25"])
    if v.get("mode") == "p25" and v.get("p25.on") == "1":
        assert radio.link.chip_reg(0, 0x43) == 0x3028, "P25 Phase 1 receive filter"
    elif v.get("mode") == "dmr":
        assert radio.link.chip_reg(0, 0x43) == 0x3048, "DMR receive filter"
    else:
        skip("state", "the radio is not on a DMR or a P25 channel")


@pytest.mark.feature("p25", optional=True)
def test_dm36_p25_filter(radio):
    p25_ready(radio)
    run_filter(radio)
