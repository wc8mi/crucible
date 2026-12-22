# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""DM-36, RF set-up B, receive only. Register 0x43 changes from 0x3048 on a DMR channel
to 0x3028 for P25 Phase 1 and back on return (hardware-dm36.md 8.6).

The test changes the channel's mode as a temporary change (a VFO's own mode in the VFO). It starts only when that
change can be undone exactly: a DMR channel with no temporary change except power and squelch (the ones
Radio.restore() steps back). tests/hil/test_hil_mode_restore_sim.py runs it on a simulated link, with no radio."""

import pytest

from rfoundry_hil import TEMP_STEPPED, _temp_bits, diag_lines, skip
from test_p25 import p25_ready


def check_start(radio):
    """Skip unless the filter test may change the mode and put it back. Nothing is changed here."""
    if not any(line.endswith(" rf B") for line in diag_lines(radio)):
        skip("no_hw", "needs RF set-up B")
    core = radio.core()
    if core.get("mode") != "dmr":
        skip("state", "start on a DMR channel")
    if _temp_bits(core.get("temp")) & ~TEMP_STEPPED:
        skip("state", "a temporary change is active: clear it first, the test could not restore it exactly")


def run_filter(radio):
    check_start(radio)
    snap = radio.snapshot()
    assert radio.link.chip_reg(0, 0x43) == 0x3048, "DMR receive filter"
    try:
        radio.link.dmr_fields(mode="p25")
        radio.wait_for(lambda v: v.get("p25.on") == "1", 3.0, sections=("p25",), what="P25 running")
        assert radio.link.chip_reg(0, 0x43) == 0x3028, "P25 Phase 1 receive filter"
    finally:
        # Also after a failed assertion or a timeout above: the mode is back to DMR, not left on P25
        if snap["vfo"] == "1":
            radio.link.dmr_fields(mode="dmr")
        radio.restore(snap)
        after = radio.core()
        assert after.get("mode") == "dmr", "mode restored to DMR"
        assert _temp_bits(after.get("temp")) == _temp_bits(snap["temp"]), "temporary changes restored"
    radio.wait_for(lambda v: v.get("dmr.active") == "1", 3.0, sections=("dmr",), what="DMR running")
    assert radio.link.chip_reg(0, 0x43) == 0x3048, "DMR receive filter after P25"


@pytest.mark.feature("p25", optional=True)
def test_dm36_p25_filter(radio):
    p25_ready(radio)
    run_filter(radio)
