# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The Experimental squelch (docs/spec/radio-features.md 3.5) through the debug link: SETTING 125 turns it on and off,
the core view shows it (set.tone_hold) and its counters since boot (tsq.*). Nothing transmits; the walk-around with a
toned repeater is the manual check in features.toml."""
import pytest

from rfoundry_hil import skip

KEYS = ("tsq.active", "tsq.grace", "tsq.grace_max", "tsq.last_noise", "tsq.opens", "tsq.rides", "tsq.close_gone",
        "tsq.close_lost", "tsq.close_tail", "tsq.tail_hook")


@pytest.mark.feature("sql_tone_hold")
def test_sql_tone_hold_setting(radio):
    v = radio.view(["core"])
    if "set.tone_hold" not in v:
        skip("not_built", "firmware without CONFIG_SQL_TONE_HOLD")
    for k in KEYS:
        assert v.get(k, "").isdigit(), (k, v.get(k))
    was = int(v["set.tone_hold"])
    try:
        for want in (1 - was, was):
            radio.link.setting("tone_hold", want)
            radio.wait_for(lambda x: x.get("set.tone_hold") == str(want), timeout=5, sections=("core",),
                           what="the Experimental squelch setting")
            if want == 0:
                assert radio.view(["core"])["tsq.active"] == "0", "off: today's squelch rules"
    finally:
        radio.link.setting("tone_hold", was)
