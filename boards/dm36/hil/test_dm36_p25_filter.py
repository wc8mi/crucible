# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""DM-36, RF set-up B, receive only. Register 0x43 changes from 0x3048 on a DMR channel
to 0x3028 for P25 Phase 1 and back on return (hardware-dm36.md 8.6).

The test changes the channel's mode as a temporary change (a VFO's own mode in the VFO). It starts only when that
change can be undone exactly: a DMR channel with no temporary change except power and squelch (the ones
Radio.restore() steps back). tests/hil/test_hil_mode_restore_sim.py runs it on a simulated link, with no radio."""

import pytest

import rfoundry_hil
from rfoundry_hil import TEMP_STEPPED, _temp_bits, diag_lines, skip
from test_p25 import p25_ready


# What the test must find again: the debug link's core view keys that a mode change or BACK (clear temporary) could move
KEEP = ("mode", "vfo", "zone_index", "zone_pos", "rx_hz", "power", "squelch", "monitor", "split", "hotspot")
CLEANUP_S = 8.0     # the longest the radio gets to show the restoration


def check_start(radio):
    """Skip unless the filter test may change the mode and put it back. Nothing is changed here. Radio.restore() undoes
    temporary changes with BACK, which also drops a temporary talkaround or reverse (core view split) and the other
    temporary bits, so the test starts only on a channel or VFO that holds none of them."""
    if not any(line.endswith(" rf B") for line in diag_lines(radio)):
        skip("no_hw", "needs RF set-up B")
    core = radio.core()
    if core.get("mode") != "dmr":
        skip("state", "start on a DMR channel")
    if _temp_bits(core.get("temp")) & ~TEMP_STEPPED:
        skip("state", "a temporary change is active: clear it first, the test could not restore it exactly")
    if core.get("split") not in (None, "0"):
        skip("state", "a temporary talkaround or reverse is active: BACK would drop it, so the test would lose it")
    return core


def handled(v):
    """Requests the radio core has taken off its queue (core view req_handled + req_dropped); None: firmware without them"""
    a, b = v.get("req_handled"), v.get("req_dropped")
    return None if a is None or b is None else int(a) + int(b)


def wait_processed(radio, before, sent):
    """Wait, within CLEANUP_S, until the radio has run the `sent` requests this test queued (it takes them in order, so
    its request counter moved that far). Until then a read of the mode can be the old state, and Radio.restore() would
    compare the snapshot with it and skip undoing the change that is still on its way."""
    start = handled(before)
    if start is not None:
        radio.wait_for(lambda v: handled(v) >= start + sent, CLEANUP_S, what="the mode requests run")


def confirm_restored(radio, before, sent):
    """Wait, within CLEANUP_S, until the radio has run the `sent` mode requests (in order, so its request counter has
    moved that far since `before`) and shows what it showed before. A readback of DMR right after a request can be
    the old state, the request not yet run, so the counter is the proof and the state must match on two reads apart."""
    start = handled(before)

    def back(v):
        if start is not None and handled(v) < start + sent:
            return False
        return (v.get("p25.on") != "1" and v.get("dmr.active") == "1"
                and all(v.get(k) == before.get(k) for k in KEEP)
                and _temp_bits(v.get("temp")) == _temp_bits(before.get("temp")))
    radio.wait_for(back, CLEANUP_S, sections=("core", "p25", "dmr"), what="the mode restored")
    rfoundry_hil.time.sleep(0.3)
    radio.wait_for(back, 1.0, sections=("core", "p25", "dmr"), what="the mode restored, confirmed")


def run_filter(radio):
    before = check_start(radio)
    snap = radio.snapshot()
    assert radio.link.chip_reg(0, 0x43) == 0x3048, "DMR receive filter"
    failure = None
    sent = 0
    try:
        radio.link.dmr_fields(mode="p25")
        sent += 1
        radio.wait_for(lambda v: v.get("p25.on") == "1", 3.0, sections=("p25",), what="P25 running")
        assert radio.link.chip_reg(0, 0x43) == 0x3028, "P25 Phase 1 receive filter"
    except BaseException as e:      # noqa: BLE001 (reported after the cleanup)
        failure = e
    # Also after a failed assertion or a timeout above: the mode goes back to DMR, and the test says if it did not
    problem = None
    try:
        if snap["vfo"] == "1":
            radio.link.dmr_fields(mode="dmr")
            sent += 1
        wait_processed(radio, before, sent)
        radio.restore(snap)
        confirm_restored(radio, before, sent)
    except BaseException as e:      # noqa: BLE001
        problem = e
    if problem is not None:
        raise AssertionError(f"cleanup failed, the radio may be left in P25 or with changed settings: {problem!r}"
                             + (f"; the test had already failed: {failure!r}" if failure is not None else "")) \
            from (failure or problem)
    if failure is not None:
        raise failure
    assert radio.link.chip_reg(0, 0x43) == 0x3048, "DMR receive filter after P25"


@pytest.mark.feature("p25", optional=True)
def test_dm36_p25_filter(radio):
    p25_ready(radio)
    run_filter(radio)
