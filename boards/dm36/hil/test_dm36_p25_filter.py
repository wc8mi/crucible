# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""DM-36, RF set-up B, receive only. Register 0x43 is 0x3048 on a DMR channel and 0x3028 for P25 Phase 1
(hardware-dm36.md 8.6).

This test only observes. The operator puts the radio on a DMR channel, or on a P25 channel, and runs it once on each.
It sends no key, BACK, mode, zone, VFO, power or squelch request, so it cannot change or lose a temporary setting.
The transitions (P25 session open and close, retune, a transmission) are the host test's job
(boards/dm36/tests/receiveControlTest.c); the bench steps in hardware-dm36.md 8.6 cover them on the radio.
tests/hil/test_hil_observe_only_sim.py runs this on a simulated link that raises on any other request.

The test is marked observe_only and takes radio_observer, not radio: the open debug link and nothing else. The radio
fixture's start-up (auto lock and language reset, the test TX limit) and the restore, PTT release and TX limit after
each test do not run for it (tests/hil/hil_plugin.py). Run it from tests/hil, which holds the plugin:
    python3 -m pytest tests/hil -k test_dm36_p25_filter --radio-port <port>
A standalone `pytest boards/dm36/hil/...` fails to import (the plugin and rfoundry_hil are in tests/hil)."""

import time

import pytest

from rfoundry_hil import diag_lines, skip

WORD = {"dmr": 0x3048, "p25": 0x3028}


RX_STATES = ("idle", "rx")      # the core view's state: the receiver is on the channel. tx and tx_denied are not
SETTLE_S = 0.3                  # between the reads: a turnaround after a transmission is over by then


def _steady(radio):
    """One view, checked: (mode, p25.on, state), or a skip when the radio is not in a steady receive on a channel the
    test knows"""
    v = radio.view(["core", "features", "p25"])
    if v.get("hotspot") == "1":
        skip("state", "the radio is in hotspot mode")
    # Scan, Quick Watch and Dual Watch move the receiver between channels (a held scan can resume): 0x43 would not
    # belong to the mode read
    if v.get("scan", "off") != "off" or v.get("scan_phase", "listen") in ("hold", "paused"):
        skip("state", "a scan or Quick Watch is active or held: stop it first")
    if v.get("dual.a", "-") != "-":
        skip("state", "Dual Watch is on: turn it off first")
    if v.get("state", "idle") not in RX_STATES:
        skip("state", f"the radio is not receiving (state {v.get('state')}): the filter is set for receive")
    mode = v.get("mode")
    if mode == "p25":
        if v.get("p25.on") != "1":
            skip("state", "the P25 channel is not running yet")
    elif mode != "dmr":
        skip("state", "put the radio on a DMR channel or a P25 channel")
    return mode, v.get("p25.on"), v.get("state", "idle")


def observe(radio):
    """Read the radio's receive state twice, SETTLE_S apart, then 0x43 twice and the state again: only if all of them
    agree is the word judged, so a transmission or a retune in between skips, and a wrong word on a steady channel
    fails. Only view reads and register reads go out."""
    if "P25" not in radio.features():
        skip("not_built", "built without CONFIG_P25")
    if not any(line.endswith(" rf B") for line in diag_lines(radio)):
        skip("no_hw", "needs RF set-up B")
    first = _steady(radio)
    time.sleep(SETTLE_S)
    if _steady(radio) != first:
        skip("state", "the channel or the receive state changed: try again")
    w1 = radio.link.chip_reg(0, 0x43)
    time.sleep(SETTLE_S)
    w2 = radio.link.chip_reg(0, 0x43)
    if _steady(radio) != first or w1 != w2:
        skip("state", "the channel, the receive state or the register changed while it was read: try again")
    mode = first[0]
    assert w2 == WORD[mode], f"receive filter on a {mode} channel"
    return mode, w2


@pytest.mark.observe_only
@pytest.mark.feature("p25", optional=True)
def test_dm36_p25_filter(radio_observer):
    observe(radio_observer)
