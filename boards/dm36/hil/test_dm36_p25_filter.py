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

The session fixture (radio) still does its own start-up work, shared by every test: the test TX limit, and the
auto-lock and language resets when those differ. That is not this test's."""

import pytest

from rfoundry_hil import diag_lines, skip

WORD = {"dmr": 0x3048, "p25": 0x3028}


def observe(radio):
    """Read the mode, check the radio is steady, read 0x43 and read the mode again. Only view reads and one register
    read go out."""
    if "P25" not in radio.features():
        skip("not_built", "built without CONFIG_P25")
    if not any(line.endswith(" rf B") for line in diag_lines(radio)):
        skip("no_hw", "needs RF set-up B")
    v = radio.view(["core", "features", "p25"])
    if v.get("hotspot") == "1":
        skip("state", "the radio is in hotspot mode")
    # Scan, Quick Watch and Dual Watch move the receiver between channels (a held scan can resume): 0x43 would not
    # belong to the mode read
    if v.get("scan", "off") != "off" or v.get("scan_phase", "listen") in ("hold", "paused"):
        skip("state", "a scan or Quick Watch is active or held: stop it first")
    if v.get("dual.a", "-") != "-":
        skip("state", "Dual Watch is on: turn it off first")
    mode = v.get("mode")
    if mode == "p25":
        if v.get("p25.on") != "1":
            skip("state", "the P25 channel is not running yet")
    elif mode != "dmr":
        skip("state", "put the radio on a DMR channel or a P25 channel")
    word = radio.link.chip_reg(0, 0x43)
    after = radio.view(["core", "p25"])
    if after.get("mode") != mode or after.get("p25.on") != v.get("p25.on"):
        skip("state", "the channel changed while it was read: try again")
    assert word == WORD[mode], f"receive filter on a {mode} channel"
    return mode, word


@pytest.mark.feature("p25", optional=True)
def test_dm36_p25_filter(radio):
    observe(radio)
