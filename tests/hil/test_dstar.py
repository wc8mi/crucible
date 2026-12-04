# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""D-STAR DV on the radio (docs/spec/dstar.md): the Tools > D-STAR heard page (9.1) and, below it, transmit.

The helpers at the top are shared by every test here: _need_dstar(radio) skips without D-STAR, _dstar(radio) reads
the dstar view section (debuglink.md, section dstar).

Pass criteria:
- test_dstar_heard_page (no RF): Tools > D-STAR heard opens (ui.screen dstar-heard) and Back returns to Tools. The
  kept message and position keys are there and agree with each other: no message means no sender and no time, a
  message at most 20 characters with a sender of at most 8; no position means no sender and 0, 0; a position in range.
- test_dstar_heard_call (manual): a D-STAR radio with a TX message and its GPS on (D-PRS) calls this one on a kind 9
  channel, then a second call without a message. After the first: dstar.last.msg is the message, dstar.last.msg_my the
  caller (dstar.rx.my), dstar.last.pos 1 with the caller's position, both times set. After the second: the message and
  position stay, their times unchanged. The page opens with them.
"""
import time

import pytest

from rfoundry_hil import as_int, skip

HEARD_ROW = "D-STAR heard"
CALL_WAIT_S = 120.0
MSG_LEN, CALL_LEN = 20, 8


def _dstar(radio):
    return radio.view(["dstar"])


def _need_dstar(radio):
    radio.go_home()
    if radio.core().get("hotspot") == "1":
        skip("state", "the radio is in hotspot mode")
    v = _dstar(radio)
    if v.get("dstar.built") != "1":
        skip("not_built", "built without CONFIG_DSTAR")
    return v


def _need_heard(radio):
    v = _need_dstar(radio)
    if "dstar.last.msg_ms" not in v:
        skip("not_built", "firmware without the D-STAR heard keys (dstar.last.*)")
    if radio.view(["link"]).get("ui.row") is None:
        skip("not_built", "firmware without the ui.row view key")
    return v


def _open_heard(radio):
    """Menu > Tools, then Down until the focused row is D-STAR heard (OK is never pressed on another row)"""
    radio.go_home()
    radio.press("ok")
    radio.press("6")
    radio.wait_for(lambda v: v.get("ui.screen") == "tools", 3, sections=("link",), what="Tools open")
    for _ in range(30):
        if radio.view(["link"]).get("ui.row") == HEARD_ROW:
            break
        radio.press("down")
    else:
        radio.go_home()
        skip("state", f"no '{HEARD_ROW}' row in Tools (a translated UI?)")
    radio.press("ok")
    radio.wait_for(lambda v: v.get("ui.screen") == "dstar-heard", 3, sections=("link",), what="D-STAR heard open")


def _check_kept(v):
    msg, my, ms = v.get("dstar.last.msg", ""), v.get("dstar.last.msg_my", ""), as_int(v.get("dstar.last.msg_ms"))
    if msg == "":
        assert my == "" and ms == 0, f"a sender or time without a message: {my!r} {ms}"
    else:
        assert len(msg) <= MSG_LEN and 0 < len(my.strip()) <= CALL_LEN and ms, (msg, my, ms)
    pos, pmy = v.get("dstar.last.pos"), v.get("dstar.last.pos_my", "")
    lat, lon, pms = (as_int(v.get(k)) for k in ("dstar.last.lat_e7", "dstar.last.lon_e7", "dstar.last.pos_ms"))
    assert pos in ("0", "1"), pos
    if pos == "0":
        assert pmy == "" and lat == 0 and lon == 0 and pms == 0, f"a position kept without pos=1: {v}"
    else:
        assert 0 < len(pmy.strip()) <= CALL_LEN and pms, (pmy, pms)
        assert -900000000 <= lat <= 900000000 and -1800000000 <= lon <= 1800000000, (lat, lon)


@pytest.mark.feature("dstar_heard")
def test_dstar_heard_page(radio):
    v = _need_heard(radio)
    _check_kept(v)
    try:
        _open_heard(radio)
        radio.press("back")
        radio.wait_for(lambda x: x.get("ui.screen") == "tools", 3, sections=("link",), what="back to Tools")
    finally:
        radio.go_home()


@pytest.mark.feature("dstar_heard", owner="put the radio on a kind 9 (D-STAR) channel; from an Icom or Kenwood D-STAR "
                                        "radio with a TX message and its GPS on, call it, then call again with the TX "
                                        "message cleared")
@pytest.mark.manual
def test_dstar_heard_call(radio):
    v0 = _need_heard(radio)
    if v0.get("dstar.on") != "1":
        skip("state", "the channel on view is not a D-STAR channel")
    calls0 = as_int(v0.get("dstar.rx_calls"), 0)

    def wait_call(after, what):
        print(f"\n{what} within {CALL_WAIT_S:.0f} s")
        end = time.monotonic() + CALL_WAIT_S
        while time.monotonic() < end:
            v = _dstar(radio)
            if as_int(v.get("dstar.rx_calls"), 0) > after and v.get("dstar.rx") == "0":
                return v                # heard and ended: the slow data is in
            time.sleep(0.5)
        pytest.fail(f"no D-STAR call heard in {CALL_WAIT_S:.0f} s")

    v1 = wait_call(calls0, "call this radio with a TX message and GPS on")
    print({k: v1[k] for k in v1 if k.startswith(("dstar.last.", "dstar.rx.my"))})
    _check_kept(v1)
    assert v1["dstar.last.msg"] != "", "no message kept from the first call"
    assert v1["dstar.last.msg_my"].strip() == v1["dstar.rx.my"].strip(), v1
    assert v1["dstar.last.pos"] == "1", "no position kept from the first call (D-PRS on at the sender?)"
    v2 = wait_call(as_int(v1["dstar.rx_calls"], 0), "call again with the TX message cleared")
    _check_kept(v2)
    for k in ("dstar.last.msg", "dstar.last.msg_my", "dstar.last.msg_ms"):
        assert v2[k] == v1[k], f"{k} changed by a call without a message: {v1[k]!r} -> {v2[k]!r}"
    try:
        _open_heard(radio)
    finally:
        radio.go_home()
