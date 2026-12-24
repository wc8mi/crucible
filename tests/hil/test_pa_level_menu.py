# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Power calibration on the radio (Settings > Advanced > Power calibration; docs/spec/ui.md 2.8;
CONFIG_PA_LEVEL_MENU).

test_pa_level_menu_pages (no transmission): the row, found by its label (ui.row), opens pacal.screen=intro, then the
slots, a slot's levels and one level's adjust page, where Up moves a step unless the level is at its limit. It leaves
without saving, so the stored slots don't change, and sends no PTT. Leaving restarts the radio, which comes back on
its transmit and receive frequency.

test_pa_level_menu_injected_ptt (--allow-rf, since a firmware fault would transmit): on the adjust page an injected
PTT doesn't key. Both restart the radio (--allow-reboot). A test with the radio's own PTT key is a manual step of the feature (features.toml)."""
import time

import pytest

from rfoundry_hil import LONG, DebugLinkError, as_int, skip

ROW = "Power calibration"


def _need(radio):
    radio.go_home()
    if radio.screen() == "hotspot":
        skip("state", "the radio is in hotspot mode")
    if radio.port.startswith("udp:"):
        skip("state", "the menu doesn't open while the radio's network is in use")
    if radio.view(["link"]).get("pacal.screen") is None:
        skip("not_built", "firmware without the power calibration menu (CONFIG_PA_LEVEL_MENU)")


def _open(radio):
    """Settings > Advanced, then Down until the focused row is Power calibration (OK is never pressed on another row)"""
    for k in radio.menu_keys("advanced"):
        radio.press(k, settle=0.4)
    for _ in range(40):
        if radio.view(["link"]).get("ui.row") == ROW:
            break
        radio.press("down", settle=0.4)
    else:
        radio.go_home()
        skip("state", f"no '{ROW}' row in Advanced (a translated UI?)")
    radio.link.hold(False)  # the menu doesn't open while a client holds the port; reconnect takes the hold again
    radio.press("ok")


def _page(radio, *names):
    return radio.wait_for(lambda v: v.get("pacal.screen") in names, 3, sections=("link",),
                          what=f"power calibration page {' or '.join(names)}")


def _to_adjust(radio):
    """From Home to slot 1's first level on the adjust page"""
    _open(radio)
    _page(radio, "intro")
    radio.press("ok")
    _page(radio, "slots")
    radio.press("ok")  # slot 1
    page = _page(radio, "levels", "empty", "freq")["pacal.screen"]
    if page == "empty":
        radio.press("ok")  # New frequency
        page = _page(radio, "freq")["pacal.screen"]
    if page == "freq":
        radio.press("ok")  # the channel's transmit frequency
        page = _page(radio, "levels", "freq")["pacal.screen"]
        if page == "freq":
            skip("state", "the channel's transmit frequency can't be calibrated: tune to a transmit channel")
    radio.press("ok")  # the first level
    v = _page(radio, "adjust", "levels")
    if v["pacal.screen"] == "levels":
        skip("state", "the radio refuses to transmit on the slot's frequency")
    return v


def _leave(radio):
    """Long Back leaves from any page and the radio restarts. Nothing to do when the menu was never opened."""
    v = radio.view(["link"])
    if not v.get("pacal.screen"):
        radio.go_home()
        return
    up_before, t_before = as_int(v["uptime_ms"]), time.monotonic()
    try:
        radio.link.key("back", LONG)
        time.sleep(3.0)
    except (DebugLinkError, OSError):
        pass  # the link can drop before the answer
    radio.reconnect(30.0, "the restart after the power calibration menu")
    v = radio.view(["link"])
    passed_ms = (time.monotonic() - t_before) * 1000
    assert as_int(v["uptime_ms"]) < up_before + passed_ms - 1000, "the radio didn't restart"
    assert v["pacal.screen"] == "", v


@pytest.mark.reboot
@pytest.mark.feature("pa_level_menu")
@pytest.mark.needs_switch("PA_LEVEL_MENU")
def test_pa_level_menu_pages(radio):
    _need(radio)
    core = radio.core()
    before = core.get("rx_hz"), core.get("tx_hz")
    try:
        v = _to_adjust(radio)
        assert v["pacal.slot"] == "1" and v["pacal.level"] and v["pacal.test"] == "0", v
        steps = int(v["pacal.steps"])
        radio.press("up")
        v = _page(radio, "adjust")
        assert int(v["pacal.steps"]) >= steps and v["pacal.test"] == "0", v
        changed = int(v["pacal.steps"]) != steps
        radio.press("back")
        _page(radio, "levels")
        radio.press("back")
        if changed:
            _page(radio, "discard")
            radio.press("down")
            radio.press("ok")  # Yes, discard
        _page(radio, "slots")
    finally:
        _leave(radio)
    radio.wait_for(lambda s: (s.get("rx_hz"), s.get("tx_hz")) == before, 5, what="the radio back on its frequency")


@pytest.mark.radio_tx
@pytest.mark.reboot
@pytest.mark.feature("pa_level_menu")
@pytest.mark.needs_switch("PA_LEVEL_MENU")
def test_pa_level_menu_injected_ptt(radio):
    _need(radio)
    try:
        _to_adjust(radio)
        try:
            radio.link.ptt(True, 500)
            end = time.monotonic() + 0.6
            while time.monotonic() < end:
                assert radio.core().get("state") != "tx"
                assert radio.view(["link"]).get("pacal.test") == "0"
        finally:
            radio.link.ptt(False)
    finally:
        _leave(radio)
