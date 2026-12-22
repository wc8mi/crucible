# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The quick monitor latch HIL test's own logic (test_ui.py, quick_monitor_channel_change), against a mock radio. No
radio: these run anywhere, and tools/ci.sh runs them. They check which tile is pressed, that a jump to another zone
does not pass, and that the cleanup never acts on a channel the radio did not come back from."""
import pytest
from _pytest.outcomes import Skipped

import test_ui as T


class Mock:
    """A radio with 3 zones of 3 channels. Up moves one channel in the zone, or (jump) to the next zone. Down undoes
    that after `down_delay` further polls (never when down_works is false)."""

    def __init__(self, jump=False, down_works=True, down_delay=0, size=3, updown="0", latch_ends=True):
        self.zone, self.pos, self.mode = 0, 0, "fm"
        self.size, self.updown, self.jump, self.latch_ends = size, updown, jump, latch_ends
        self.down_works, self.down_delay, self.pending = down_works, down_delay, None
        self.monitor, self.screen_name = "0", "home"
        self.keys, self.monitor_on_other = [], False
        self.home = (0, 0)

    def _v(self):
        return {"zone_index": str(self.zone), "zone_pos": str(self.pos), "channel_number": str(self.zone * 10 + self.pos),
                "mode": self.mode, "zone_size": str(self.size), "monitor": self.monitor, "ui.screen": self.screen_name}

    def _tick(self):
        if self.pending is not None:
            self.pending[0] -= 1
            if self.pending[0] <= 0:
                self.zone, self.pos = self.pending[1]
                self.pending = None

    def core(self):
        return self._v()

    def view(self, sections):
        return {"settings.updown_home": self.updown}

    def screen(self):
        return self.screen_name

    def press(self, key):
        self.keys.append((key, self.zone, self.pos))
        if key == "quick":
            self.screen_name = "quick"
        elif key == "back":
            self.screen_name = "home"
        elif key == T.QUICK_MONITOR_TILE and self.screen_name == "quick":
            self.monitor = "0" if self.monitor == "1" else "1"
            if self.zone != self.home[0] or self.pos != self.home[1]:
                self.monitor_on_other = True
        elif key == "up":
            if self.jump:
                self.zone, self.pos = (self.zone + 1) % 3, self.pos
            else:
                self.pos = (self.pos + 1) % self.size
            if self.latch_ends:
                self.monitor = "0"
        elif key == "down" and self.down_works:
            self.pending = [self.down_delay + 1, self.home]

    def wait_for(self, pred, timeout=3.0, interval=0.1, sections=("core",), what="condition", quiet_s=0.0):
        for _ in range(60):
            self._tick()
            v = self._v()
            if pred(v):
                return v
        raise AssertionError(f"timed out waiting for {what}")


def make(**kw):
    m = Mock(**kw)
    m.home = (0, 0)
    return m


def run(m):
    T.quick_monitor_channel_change(m)


def test_the_monitor_tile_is_six_not_the_tx_frequency_tile():
    m = make()
    run(m)
    pressed = [k for k, _, _ in m.keys]
    assert T.QUICK_MONITOR_TILE == "6" and "5" not in pressed and pressed.count("6") >= 3


def test_a_same_zone_channel_change_passes_and_returns_to_the_original_channel():
    m = make()
    run(m)
    assert (m.zone, m.pos, m.mode, m.monitor, m.screen_name) == (0, 0, "fm", "0", "home")
    assert not m.monitor_on_other


def test_a_jump_to_another_zone_does_not_pass():
    m = make(jump=True)
    with pytest.raises(AssertionError, match="left the zone"):
        run(m)
    assert (m.zone, m.pos) == (0, 0) and m.monitor == "0"


def test_a_delayed_down_is_waited_for_and_nothing_is_pressed_meanwhile():
    m = make(down_delay=5)
    run(m)
    assert (m.zone, m.pos) == (0, 0) and m.monitor == "0"
    keys = [k for k, _, _ in m.keys]
    assert keys.count("down") == 1


def test_a_failed_down_is_reported_and_no_toggle_is_pressed_on_the_other_channel():
    m = make(down_works=False, latch_ends=False)
    with pytest.raises(pytest.fail.Exception, match="cleanup unconfirmed"):
        run(m)
    # Up moved the radio and Down did nothing: no Monitor tile was pressed after the move
    moved = [k for k, z, p in m.keys if (z, p) != (0, 0) and k == T.QUICK_MONITOR_TILE]
    assert moved == []
    assert (m.zone, m.pos) != (0, 0)


def test_it_skips_before_changing_anything_on_a_one_channel_zone_or_in_zone_mode():
    for kw in (dict(size=1), dict(updown="1")):
        m = make(**kw)
        with pytest.raises(Skipped):
            run(m)
        assert m.keys == []


def test_it_skips_without_a_key_when_the_monitor_is_already_on():
    m = make()
    m.monitor = "1"
    with pytest.raises(Skipped):
        run(m)
    assert m.keys == [] and m.monitor == "1"
