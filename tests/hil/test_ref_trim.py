# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""The reference trims (radio-features.md 6.1) over the debug link's SETTING ops 35 (UHF) and 38 (VHF), RAM only.

A trim in range (ppb) is taken, rounded to 10 ppb, and shows as `ref_trim` in the storage section; past +-10000 ppb
(10.0 ppm) it is refused (bad argument) and the trim in effect stays. The stored setting (`settings.ref_trim`) isn't changed, and the
trim in effect before is put back. Skipped on a radio without the trim (`ref_trim=-`). The VHF trim
(`ref_trim_vhf`, `settings.ref_trim_vhf`) the same, leaving the UHF one; the board has the one for the band it is
tuned on (`ref_trim_board`).

test_ref_trim_moves_carrier (radio_tx, --allow-rf; the SDR bench): the FM VFO on --fm-mhz, lowest power, no tone,
keyed at trims 0, +5.0 and -5.0 ppm (the trim of that frequency's band). Each trim moves the carrier from the one at 0 by trim x f within
CARRIER_TOL_PPB of the carrier (5.0 ppm of a UHF carrier is about 2.3 kHz): the board's scale, its sign and that the
trim reaches the transmitter. The trim in effect before is put back.
"""
import time

import pytest

from rfoundry_hil import skip
from rfoundry_debug import DebugLinkError
from test_fm_tx import PTT_S, fm_vfo, set_fm  # noqa: F401  (fm_vfo: the fixture)
from hil_config import rig

TRIMS_PPB = (5000, -5000)
# The retune the trim asks for, and time for the RF supply to settle before the key-up: a radio keyed right after a
# retune can dip its supply and restart
TRIM_SETTLE_S = 3.0
# The SDR's carrier estimate, on a board with a reference control its scale, and the reference's drift over the
# test's key-ups: 120 Hz at 461 MHz, in ppb so a higher band gets the same share (the drift is a part of the frequency)
CARRIER_TOL_PPB = 260


def trim_view(radio, key="ref_trim"):
    v = radio.link.view(["storage"])
    return v.get(key), v.get("settings." + key)


def band_key(mhz):
    """The setting that trims mhz: VHF below 300 MHz (radio/ref_trim.h REF_TRIM_VHF_TOP_HZ)."""
    return "ref_trim_vhf" if mhz < 300 else "ref_trim"


@pytest.mark.feature("ref_trim")
def test_ref_trim_setting(radio):
    now, stored = trim_view(radio)
    if now is None:
        skip("not_built", "the firmware has no reference trim keys (older firmware)")
    if now == "-":
        skip("not_built", "the reference trim is not written for this radio (no hal_radio_t.ref_trim)")
    before = int(now)
    try:
        radio.link.setting("ref_trim", -1244)
        time.sleep(0.06)        # the radio request rate limit
        assert trim_view(radio) == ("-1240", stored), "a trim in range is taken, rounded to 10 ppb, not stored"
        radio.link.setting("ref_trim", 10000)
        time.sleep(0.06)
        assert trim_view(radio)[0] == "10000"
        hz = radio.link.view(["storage"]).get("ref_trim_hz")
        if hz is not None:      # what 10.00 ppm moves a 440 MHz carrier by, as the board places it
            assert abs(int(hz) - 4400) <= 80, f"ref_trim_hz={hz} at 10.00 ppm"
        with pytest.raises(DebugLinkError):
            radio.link.setting("ref_trim", 10100)
        time.sleep(0.06)
        with pytest.raises(DebugLinkError):
            radio.link.setting("ref_trim", -10100)
        time.sleep(0.06)
        assert trim_view(radio) == ("10000", stored), "a refused trim leaves the one in effect"
    finally:
        radio.link.setting("ref_trim", before)
        time.sleep(0.06)
    assert trim_view(radio) == (str(before), stored)


@pytest.mark.feature("ref_trim")
def test_ref_trim_vhf_setting(radio):
    now, stored = trim_view(radio, "ref_trim_vhf")
    if now is None:
        skip("not_built", "the firmware has no VHF reference trim keys (older firmware)")
    if now == "-":
        skip("not_built", "the reference trim is not written for this radio (no hal_radio_t.ref_trim)")
    before = int(now)
    uhf = trim_view(radio)
    try:
        radio.link.setting("ref_trim_vhf", -3044)
        time.sleep(0.06)
        assert trim_view(radio, "ref_trim_vhf") == ("-3040", stored), "taken, rounded to 10 ppb, not stored"
        assert trim_view(radio) == uhf, "the VHF trim leaves the UHF one"
        board = radio.link.view(["storage"]).get("ref_trim_board")
        assert board in (uhf[0], "-3040"), f"the board has one of the two trims, not {board}"
        with pytest.raises(DebugLinkError):
            radio.link.setting("ref_trim_vhf", 10100)
        time.sleep(0.06)
        assert trim_view(radio, "ref_trim_vhf") == ("-3040", stored), "a refused trim leaves the one in effect"
    finally:
        radio.link.setting("ref_trim_vhf", before)
        time.sleep(0.06)
    assert trim_view(radio, "ref_trim_vhf") == (str(before), stored)


def carrier_hz(radio, sdr_bench, mhz, tag):
    """One keyed segment's carrier, Hz from mhz (the bench board's demodulator; its own crystal taken out)."""
    with sdr_bench.lease():
        job = sdr_bench.fm_over_start(mhz, PTT_S + 5, bw_khz=25)
        radio.ptt_for(PTT_S)
        radio.wait_for(lambda v: v.get("state") != "tx", timeout=3, what="TX ended")
        r = sdr_bench.fm_over_result(job)
    assert r["segments"] >= 1, f"no keyed segment at {tag}: {r}"
    assert r["carrier_hz"] is not None, f"no carrier at {tag}: {r}"
    return r["carrier_hz"]


@pytest.mark.feature("ref_trim")
@pytest.mark.radio_tx
@pytest.mark.bench_service
@pytest.mark.sdr_rx
@pytest.mark.needs_switch("VFO", "FM")
def test_ref_trim_moves_carrier(fm_vfo, sdr_bench, pytestconfig):
    radio = fm_vfo
    now, _ = trim_view(radio)
    if now is None:
        skip("not_built", "the firmware has no reference trim keys (older firmware)")
    if now == "-":
        skip("not_built", "the reference trim is not written for this radio (no hal_radio_t.ref_trim)")
    mhz = rig(pytestconfig, "fm-mhz")
    key = band_key(mhz)
    now, _ = trim_view(radio, key)
    if now is None:
        skip("not_built", f"the firmware has no {key} key (older firmware)")
    set_fm(radio, False, "none", 0)
    before = int(now)
    try:
        radio.link.setting(key, 0)
        time.sleep(TRIM_SETTLE_S)
        base = carrier_hz(radio, sdr_bench, mhz, "trim0")
        print(f"trim 0: carrier {base:+d} Hz")
        for ppb in TRIMS_PPB:
            radio.link.setting(key, ppb)
            time.sleep(TRIM_SETTLE_S)
            hz = carrier_hz(radio, sdr_bench, mhz, f"trim{ppb:+d}")
            want = round(ppb * mhz / 1000)
            tol = round(CARRIER_TOL_PPB * mhz / 1000)
            print(f"trim {ppb / 1000:+.1f} ppm: carrier {hz:+d} Hz, moved {hz - base:+d} Hz (want {want:+d})")
            assert abs(hz - base - want) <= tol, \
                f"trim {ppb} ppb moved the carrier {hz - base:+d} Hz, want {want:+d} +-{tol}"
    finally:
        radio.link.setting(key, before)
        time.sleep(0.06)
