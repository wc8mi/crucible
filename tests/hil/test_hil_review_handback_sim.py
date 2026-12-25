# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Finding 6: a first start-up rolled back with an unconfirmed handback stays visible. Needs the transport sim's autouse
`wired` fixture, so it lives apart from the other regression tests."""
import pytest

import hil_plugin
import hil_session as HS
import rfoundry_debug as D
from test_hil_observe_transport_sim import wired, Config, start, end  # noqa: F401

# 6 ── a first start-up rolled back with an unconfirmed handback is still reported at the end
def test_f6_rollback_keeps_an_unsettled_handback_visible(wired):  # noqa: F811
    cfg = Config()
    g, r = start(hil_plugin.observer_link, cfg)
    s = HS.session_of(cfg)

    def fail():
        wired[0].answers[D.LINK_HOLD] = [D.ST_BAD_ARG] * 40         # the handback is never confirmed
        raise RuntimeError("start-up failed")
    with pytest.raises(RuntimeError):
        s.promote(r, fail, False)
    left = s.end()
    assert left and "hold" in left, left
