# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Voice prompts on the radio (docs/spec/voice-prompts.md 10): the vprompt view, the two settings over the debug link,
and a Say status request. Plays on the speaker only; nothing transmits."""

import time

import pytest

import rfoundry_hil
from rfoundry_hil import as_int

KEYS = ("vprompt.pack", "vprompt.level", "vprompt.phonetic", "vprompt.lang", "vprompt.version", "vprompt.busy",
        "vprompt.key", "vprompt.queue", "vprompt.sentences", "vprompt.missing", "vprompt.underruns")


def vprompt(radio):
    v = radio.view(["vprompt"])
    if v.get("vprompt.built") != "1":
        rfoundry_hil.skip("not_built", "firmware without CONFIG_VOICE_PROMPTS (vprompt.built=0 or no vprompt view)")
    return v


@pytest.mark.feature("voice_prompts")
def test_vprompt_view(radio):
    v = vprompt(radio)
    for k in KEYS:
        assert k in v, k
    assert v["vprompt.pack"] in ("ok", "none", "bad_header", "bad_format", "bad_layout", "bad_body", "read"), v
    if v["vprompt.pack"] != "ok":
        assert v["vprompt.lang"] == "" and as_int(v["vprompt.clips_in_pack"]) == 0, v


@pytest.mark.feature("voice_prompts")
def test_settings_round_trip(radio):
    v = vprompt(radio)
    level, phonetic = as_int(v["vprompt.level"]), as_int(v["vprompt.phonetic"])
    try:
        radio.link.setting("voice_level", 2)
        radio.link.setting("voice_phonetic", 1 - phonetic)
        v = radio.view(["vprompt"])
        assert as_int(v["vprompt.level"]) == 2 and as_int(v["vprompt.phonetic"]) == 1 - phonetic, v
    finally:
        radio.link.setting("voice_level", level)
        radio.link.setting("voice_phonetic", phonetic)


@pytest.mark.feature("voice_prompts")
def test_say_status(radio):
    v = vprompt(radio)
    if v["vprompt.pack"] != "ok":
        rfoundry_hil.skip("state", "no voice pack in the radio's voice area")
    before = as_int(v["vprompt.sentences"])
    radio.link.voice_say("status")
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        v = radio.view(["vprompt"])
        if as_int(v["vprompt.sentences"]) > before and v["vprompt.busy"] == "0":
            break
        time.sleep(0.2)
    assert as_int(v["vprompt.sentences"]) > before, v
    assert v["vprompt.key"] != "00000000" and as_int(v["vprompt.queue"]) >= 3, v
    assert as_int(v["vprompt.read_errors"]) == 0, v
