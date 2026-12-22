# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""The board's P25 receive filter test (boards/*/hil/test_*_p25_filter.py) on a simulated link: it must start only
when its temporary mode change can be undone exactly, and put the mode back after a failure. No radio: these run
anywhere, and the board's own file needs one (its autouse board check)."""
import glob
import importlib.util
import os
import sys

import pytest

import rfoundry_hil
from rfoundry_hil import TEMP_STEPPED, _temp_bits

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FILES = glob.glob(os.path.join(ROOT, "boards", "*", "hil", "test_*_p25_filter.py"))
assert FILES, "the board's P25 filter test"
spec = importlib.util.spec_from_file_location("board_p25_filter", FILES[0])
module = importlib.util.module_from_spec(spec)
sys.modules["board_p25_filter"] = module
spec.loader.exec_module(module)
run_filter = module.run_filter


class SimRadio:
    """Just what run_filter reads and writes: the mode, the temporary-change bits, VFO or channel, register 0x43."""

    def __init__(self, temp=0, vfo="0", p25_works=True):
        self.mode, self.temp, self.vfo, self.p25_works = "dmr", temp, vfo, p25_works
        self.vfo_mode = "dmr"
        self.link = self
        self.calls = []

    def core(self):
        return {"mode": self.mode, "temp": hex(self.temp), "vfo": self.vfo}

    def snapshot(self):
        return {"vfo": self.vfo, "temp": hex(self.temp)}

    def dmr_fields(self, mode=None):
        self.calls.append(mode)
        self.mode = mode
        if self.vfo == "0":
            self.temp |= 0x80       # a channel keeps the change as a temporary one

    def chip_reg(self, chip, reg):
        assert (chip, reg) == (0, 0x43)
        return 0x3028 if self.mode == "p25" else 0x3048

    def wait_for(self, pred, timeout=3.0, sections=("core",), what=""):
        ok = {"P25 running": self.mode == "p25" and self.p25_works, "DMR running": self.mode == "dmr"}[what]
        assert ok, f"timeout: {what}"

    def restore(self, snap):
        self.calls.append("restore")
        if _temp_bits(snap["temp"]) & ~TEMP_STEPPED == 0 and self.vfo == "0":
            self.temp = _temp_bits(snap["temp"])    # clear_temporary, as Radio.restore does only in this case
            self.mode = "dmr"                         # the channel's own mode is back with it


@pytest.fixture
def sim(monkeypatch):
    monkeypatch.setattr(module, "diag_lines", lambda radio: ["foo rf B"])


def test_sim_channel_restored_exactly(sim):
    r = SimRadio()
    run_filter(r)
    assert r.mode == "dmr" and r.temp == 0 and r.calls == ["p25", "restore"]


def test_sim_vfo_mode_set_back(sim):
    r = SimRadio(vfo="1")
    run_filter(r)
    assert r.mode == "dmr" and r.calls == ["p25", "dmr", "restore"]


def test_sim_failure_still_restores(sim):
    r = SimRadio(p25_works=False)
    with pytest.raises(AssertionError, match="P25 running"):
        run_filter(r)
    assert r.mode == "dmr" and r.temp == 0 and r.calls[-1] == "restore"


def test_sim_active_temporary_change_skips_before_any_change(sim):
    # A temporary change besides power and squelch would be cleared by restore, or kept in a wrong state: refuse first
    r = SimRadio(temp=0x80)
    with pytest.raises(pytest.skip.Exception):
        run_filter(r)
    assert r.calls == [] and r.mode == "dmr" and r.temp == 0x80


def test_sim_power_and_squelch_steps_allowed(sim):
    r = SimRadio(temp=0x01)
    run_filter(r)
    assert r.mode == "dmr" and r.temp == 0x01
