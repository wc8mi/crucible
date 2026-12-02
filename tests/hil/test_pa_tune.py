# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Transmit power tuning on the radio (hal/hal_pa_tune.h, docs/spec/debuglink.md 3.31): the description and each band's
values read back whole, the factory rows rising at every point, the view key agreeing; then one own value stored, read
back and removed, with the radio's own values put back as they were. Nothing transmits: the tuning sector is the only
thing written, and only the drive of a later transmission would change."""
import pytest

from rfoundry_debug import DebugLinkError
import rfoundry_hil


def info(radio):
    try:
        return radio.link.patune_info()
    except DebugLinkError as e:
        if e.status in (1, 4):
            rfoundry_hil.skip("not_built", "no power tuning on this radio or build (CONFIG_PA_TUNE, board.pa_tune)")
        raise


@pytest.mark.feature("pa_tune")
def test_pa_tune_reads(radio):
    d = info(radio)
    assert d["unit"] and d["rows"] and d["levels"] > 0 and d["bands"], d
    view = radio.view(["board"]).get("board.patune", "")
    states = view.split("/") if view else []
    for b, band in enumerate(d["bands"]):
        assert band["hz"] == sorted(band["hz"]) and 0 < band["min"] < band["max"], band
        v = radio.link.patune_get(b, d)
        for p in range(len(band["hz"])):
            col = [v["factory"][r][p] for r in range(len(d["rows"]))]
            assert None not in col and col == sorted(col) and len(set(col)) == len(col), (band["name"], p, col)
            for r in range(len(d["rows"])):
                o = v["own"][r][p]
                assert o is None or band["min"] <= o <= band["max"], (band["name"], r, p, o)
            drives = [v["levels"][lv][p] for lv in range(d["levels"])]
            assert None not in drives and drives == sorted(drives), (band["name"], p, drives)
        if b < len(states):
            own = any(o is not None for row in v["own"] for o in row)
            want = "ignored" if band["ignored"] else "own" if own else "factory"
            assert states[b] == want, (band["name"], view)


@pytest.mark.feature("pa_tune")
def test_pa_tune_set_and_back(radio):
    """One own value (the top row at the first point, one step down), read back; the refusals; then the band's own
    values as they were. A step down only lowers the drive, and nothing keys"""
    d = info(radio)
    before = radio.link.patune_get(0, d)
    flat = [o for row in before["own"] for o in row]
    points, top = len(d["bands"][0]["hz"]), len(d["rows"]) - 1
    cur = before["own"][top][0] if before["own"][top][0] is not None else before["factory"][top][0]
    trial = list(flat)
    trial[top * points] = cur - 1
    try:
        radio.link.patune_set(0, trial, len(d["rows"]))
        after = radio.link.patune_get(0, d)
        assert after["own"][top][0] == cur - 1 and after["factory"] == before["factory"]
        assert after["levels"][-1][0] <= before["levels"][-1][0]
        bad = list(flat)
        bad[0] = d["bands"][0]["max"] + 1
        with pytest.raises(DebugLinkError) as e:
            radio.link.patune_set(0, bad, len(d["rows"]))
        assert e.value.status == 2
        assert radio.link.patune_get(0, d)["own"][top][0] == cur - 1     # nothing stored
    finally:
        if any(o is not None for o in flat):
            radio.link.patune_set(0, flat, len(d["rows"]))
        elif not any(o is not None for b in range(1, len(d["bands"])) for row in radio.link.patune_get(b, d)["own"]
                     for o in row):
            radio.link.patune_clear()
        else:
            radio.link.patune_set(0, flat, len(d["rows"]))
    assert radio.link.patune_get(0, d)["own"] == before["own"]
