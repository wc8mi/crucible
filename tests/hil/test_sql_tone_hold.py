# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The Experimental squelch (docs/spec/radio-features.md 3.5) through the debug link: SETTING 125 sets it Off, On-Auto
or On-Manual, 126 and 127 the On-Manual floors; the core view shows them (set.*), its counters since boot (tsq.*) and
the noise floor per band (floor.*). Nothing transmits; the walk-around with a toned repeater and the noisy channels are
the manual checks in features.toml."""
import pytest

from rfoundry_hil import skip

KEYS = ("tsq.active", "tsq.grace", "tsq.grace_max", "tsq.last_noise", "tsq.opens", "tsq.rides", "tsq.close_gone",
        "tsq.close_lost", "tsq.close_tail", "tsq.tail_hook")
FLOOR_KEYS = ("floor.vhf_n", "floor.vhf_age_ms", "floor.vhf_refused", "floor.uhf_n", "floor.uhf_age_ms",
              "floor.uhf_refused")


def _int(s):
    return int(s) if s not in (None, "", "none") else None


@pytest.mark.feature("sql_tone_hold")
def test_sql_tone_hold_setting(radio):
    v = radio.view(["core"])
    if "set.tone_hold" not in v:
        skip("not_built", "firmware without CONFIG_SQL_TONE_HOLD")
    for k in KEYS + FLOOR_KEYS:
        assert v.get(k, "").isdigit(), (k, v.get(k))
    for b in ("vhf", "uhf"):
        f = v.get(f"floor.{b}")
        assert f == "none" or -200 < int(f) < 50, (b, f)
    assert v.get("floor.band") in ("vhf", "uhf") and v.get("floor.src") in ("learned", "set")
    was = int(v["set.tone_hold"])
    floors = (_int(v.get("set.sql_floor_vhf")), _int(v.get("set.sql_floor_uhf")))
    try:
        for want in [w for w in (0, 1, 2) if w != was] + [was]:
            radio.link.setting("tone_hold", want)
            radio.wait_for(lambda x: x.get("set.tone_hold") == str(want), timeout=5, sections=("core",),
                           what="the Experimental squelch setting")
            now = radio.view(["core"])
            if want == 0:
                assert now["tsq.active"] == "0", "off: today's squelch rules"
            if want == 2:
                # On-Manual fills a floor not set yet: in range, never 0
                for b in ("vhf", "uhf"):
                    assert -130 <= int(now[f"set.sql_floor_{b}"]) <= -60, (b, now[f"set.sql_floor_{b}"])
                radio.link.setting("sql_floor_uhf", -97)
                radio.wait_for(lambda x: x.get("set.sql_floor_uhf") == "-97", timeout=5, sections=("core",),
                               what="the UHF floor")
    finally:
        for name, f in zip(("sql_floor_vhf", "sql_floor_uhf"), floors):
            radio.link.setting(name, f or 0)
        radio.link.setting("tone_hold", was)
