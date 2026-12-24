# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""DM-36, RF set-up B, receive only. Register 0x43 is 0x3048 on a DMR channel and 0x3028 for P25 Phase 1, in firmware
with the P25 receive filter (RadioFoundry #1825; hardware-dm36.md 8.6 where that change is in).

Applicability. Firmware without the filter keeps 0x3048 on a P25 channel too, and says so by having no
`board.p25_rx_word` key (the board's first view line, only in a build with the filter). The P25 expectation applies only
where the key is there: without it a P25 channel skips (not_built) and a DMR channel is still checked. With the key, a
P25 channel must read the word it names, and that is 0x3028.

This test only observes. The operator puts the radio on a DMR channel, or on a P25 channel, and runs it once on each.
It sends no key, BACK, mode, zone, VFO, power or squelch request, so it cannot change or lose a temporary setting.
The transitions (P25 session open and close, retune, a transmission) are the host test's job
(boards/dm36/tests/receiveControlTest.c, with the filter); a bench trace covers them on the radio.
tests/hil/test_hil_observe_only_sim.py runs this on a simulated link that raises on any other request.

The test is marked observe_only and takes radio_observer, not radio: the open debug link and nothing else. The radio
fixture's start-up (auto lock and language reset, the test TX limit) and the restore, PTT release and TX limit after
each test do not run for it (tests/hil/hil_plugin.py). Run it from the repository root, where the path tests/hil holds the plugin; the same
command fails from tests/hil itself:
    python3 -m pytest tests/hil -k test_dm36_p25_filter --radio-port <port>
A standalone `pytest boards/dm36/hil/...` fails to import (the plugin and rfoundry_hil are in tests/hil)."""

import time

import pytest

from rfoundry_debug import ST_BAD_ARG
from rfoundry_hil import DebugLinkError, diag_lines, skip

WORD = {"dmr": 0x3048, "p25": 0x3028}


RX_STATES = ("idle", "rx")      # the core view's state: the receiver is on the channel. tx and tx_denied are not
SETTLE_S = 0.3                  # between the reads: a turnaround after a transmission is over by then
# Which channel the radio is on: its place in the zone or the VFO and what it is tuned to. A change of any of them,
# with the mode the same, is another channel.
IDENTITY = ("zone_index", "channel_number", "channel_name", "rx_hz", "tx_hz", "vfo", "vfo_index")
# The P25 engine's transmit counters (view p25 section). Only a P25 session can leave 0x3048 on a P25 channel by a
# transmission that began and ended between two views, and each of these moves with one.
TX_COUNTERS = ("p25.tx_calls", "p25.tx_syms", "p25.tx_failed", "p25.tx")
# What else can take the receiver off the selected channel. Mode Search tries modes on the VFO, and has put the VFO back
# once it says found or none. A roaming search or survey visits other sites, and during a survey the rest of the view
# keeps showing the site it left. An APRS RF transmission listens on the APRS frequency with the channel still shown.
# The hotspot tunes the receiver to the host's frequency, also with the channel still shown (_hotspot_is_off).
AT_HOME = {"msearch": ("idle", "found", "none"), "roam.state": ("off", "watch", "locked"), "aprs.rf_active": ("0",)}
# The keys a section that says it is built (<section>.built=1) must carry: without one, nothing is ruled out
OWNER_KEYS = {"roam": ("roam.state", "roam.searches", "roam.surveys", "roam.visits"),
              "aprs": ("aprs.rf_active", "aprs.rf_sent", "aprs.rf_failed", "aprs.rf_busy")}
# These move when one of them came and went between two views
AWAY_MARKS = ("msearch", "msearch.mode", "roam.state", "roam.searches", "roam.surveys", "roam.visits", "aprs.rf_sent",
              "aprs.rf_failed", "aprs.rf_busy", "hostlink", "hs.starts", "hs.stops", "hs.enter_attempts")
HOTSPOT_OFF = ("idle", "cps", "tnc")    # the host link's modes that are not the hotspot


def _section(radio, name, why):
    """One view section, or None where the radio has no such section. A build without it says "bad argument"; a
    refused, busy, unavailable or unanswered read is no word at all"""
    try:
        return radio.view([name])
    except DebugLinkError as e:
        if e.status != ST_BAD_ARG:
            skip("state", f"the {name} status could not be read ({e}): {why}")
        return None


def _hotspot_is_off(core, hs):
    """Skip unless this sample says the hotspot does not have the receiver. The flag is near the end of the core
    section, which a large build's reply cuts off; the hotspot section carries the same answer in a reply of its own"""
    flag = core.get("hotspot")
    if flag == "1":
        skip("state", "the radio is in hotspot mode")
    if flag not in (None, "0") or (flag is None and core.get("truncated") != "1"):
        skip("state", "the view does not say whether the radio is in hotspot mode")
    if hs is None:
        if flag is None:
            skip("state", "the core view was cut before its hotspot flag and there is no hotspot status: hotspot mode "
                 "cannot be ruled out")
        return
    if hs.get("hostlink") not in HOTSPOT_OFF:
        skip("state", f"hotspot mode cannot be ruled out (hostlink={hs.get('hostlink')})")
    if hs.get("hs.built") != "0" and (hs.get("hs.running") != "0" or None in (hs.get("hs.starts"), hs.get("hs.stops"))):
        skip("state", f"hotspot mode cannot be ruled out (hs.running={hs.get('hs.running')})")


def _sample(radio):
    """One view, checked: (what channel and receive state it shows, the transmit counters), or a skip when the radio
    is not in a steady receive on a channel the test knows"""
    core = radio.view(["core"])         # read alone: its truncated=1 is about this section
    v = {**core, **radio.view(["features", "board"])}
    # the scan view as well: the scan state, Quick Watch and Dual Watch are judged by what the firmware emits there and
    # in the features view, never by their absence from one reply
    v.update(_section(radio, "scan", "a scan or Quick Watch cannot be ruled out") or {})
    for name, keys in OWNER_KEYS.items():
        part = _section(radio, name, "a receiver that is elsewhere cannot be ruled out")
        if part is None:
            continue
        built = part.get(f"{name}.built")
        if built != "0" and (built != "1" or any(k not in part for k in keys)):
            skip("state", f"the {name} status is incomplete: a receiver that is elsewhere cannot be ruled out")
        v.update(part)
    hs = _section(radio, "hotspot", "hotspot mode cannot be ruled out")
    _hotspot_is_off(core, hs)
    v.update(hs or {})
    missing = [k for k in ("state", "mode") + IDENTITY if k not in core]
    if missing:
        skip("state", f"the view has no {', '.join(missing)}: the channel and receive state are not known")
    # Mode Search's keys are in the core section only, just before rssi_dbm, which every build emits
    if "msearch" not in core and "rssi_dbm" not in core:
        skip("state", "the core view was cut before the Mode Search status: a search cannot be ruled out")
    if v.get("mode") == "p25":
        # P25's sections are read only on a P25 channel, so a DMR channel is checked on a build without CONFIG_P25
        if "P25" not in radio.features():
            skip("not_built", "built without CONFIG_P25")
        v.update(radio.view(["p25"]))
        # Only the radio's "bad argument" for a section it does not have means no trunked channel exists
        trunk = _section(radio, "p25_trunk", "a trunked channel cannot be ruled out")
        if trunk is not None:
            if trunk.get("p25t.on") not in ("0", "1") and trunk.get("p25t.built") != "0":
                skip("state", "the P25 trunk status is incomplete: a trunked channel cannot be ruled out")
            v.update(trunk)
    # Scan, Quick Watch and Dual Watch move the receiver between channels (a held scan can resume): 0x43 would not
    # belong to the mode read
    # An absent key is no evidence: the features view emits scan, scan_phase and dual.a on every build, so a reply without
    # one is incomplete (or from another firmware) and nothing is judged. The scan view's own keys are configuration and
    # timing, and a read of it does not stand in for these
    missing = [k for k in ("scan", "scan_phase", "dual.a") if v.get(k) is None]
    if missing:
        skip("state", f"the view has no {', '.join(missing)}: a scan, Quick Watch or Dual Watch cannot be ruled out")
    if v["scan"] != "off" or v["scan_phase"] not in ("listen", "probe", "resume"):
        skip("state", "a scan or Quick Watch is active or held: stop it first")
    if v["dual.a"] != "-":
        skip("state", "Dual Watch is on: turn it off first")
    away = [f"{k}={v[k]}" for k, home in AT_HOME.items() if v.get(k) is not None and v[k] not in home]
    if away:
        skip("state", f"the receiver may not be on the selected channel ({', '.join(away)}): wait for the search, survey "
             "or transmission to end")
    if v["state"] not in RX_STATES:
        skip("state", f"the radio is not receiving (state {v.get('state')}): the filter is set for receive")
    mode = v.get("mode")
    if mode == "p25":
        # Only conventional Phase 1 has the wider word: a trunked channel (Phase 1 or Phase 2 voice) keeps 0x3048. The
        # follower's slot (p25t.slot, 0 when it is idle) means something only while it runs (p25t.on=1)
        if v.get("p25t.on") == "1":
            skip("state", "a trunked P25 channel (or a Phase 2 slot) is followed: the filter word is for "
                 "conventional Phase 1 only")
        if v.get("p25.on") != "1":
            skip("state", "the P25 channel is not running yet")
    elif mode != "dmr":
        skip("state", "put the radio on a DMR channel or a P25 channel")
    if mode == "p25" and v.get("board.p25_rx_word") is None:
        skip("not_built", "this firmware has no P25 receive filter (no board.p25_rx_word): the filter expectation "
             "does not apply to it")
    who = (mode, v.get("p25.on"), v["state"]) + tuple(v.get(k) for k in IDENTITY + AWAY_MARKS) + \
        (v.get("board.p25_rx_word"),)
    return who, tuple(v.get(k) for k in TX_COUNTERS)


def observe(radio):
    """Sample the radio's view and register 0x43 in turn (view, view, 0x43, view, 0x43, view), SETTLE_S apart, and
    judge the word only when no view shows the receiver elsewhere (AT_HOME) and every view shows the same channel (mode, zone, number, name, frequencies, VFO), the same
    receive state and, on a P25 channel, the same transmit counters: a retune, a transmission or a turnaround in
    between is inconclusive and skips. The word must also be the same in both reads. A wrong word on a steady
    channel fails. Where a transmit counter is missing from the build's view, only a 0x3048 on a P25 channel skips instead of
    failing (a transmission between two idle views cannot be ruled out); any other wrong word fails. Only view and register reads go out."""
    if not any(line.endswith(" rf B") for line in diag_lines(radio)):
        skip("no_hw", "needs RF set-up B")
    first = _sample(radio)
    time.sleep(SETTLE_S)
    samples = [first, _sample(radio)]
    w1 = radio.link.chip_reg(0, 0x43)
    samples.append(_sample(radio))
    time.sleep(SETTLE_S)
    w2 = radio.link.chip_reg(0, 0x43)
    samples.append(_sample(radio))
    if any(x != first for x in samples) or w1 != w2:
        skip("state", "the channel, the receive state, a transmit counter or the register changed during the "
             "reads: try again")
    mode = first[0][0]
    if mode == "p25":       # the firmware names its P25 word: it must be the one the spec says
        named = first[0][-1]
        assert named is not None and int(named, 0) == WORD["p25"], f"the firmware names the P25 word {named}"
    # Only 0x3048 can be a transmission's word on a P25 channel: any other wrong word (0x0000, 0x5028, a DMR word
    # that is not 0x3048) is no transmission's and fails whatever the counters
    if mode == "p25" and w2 == WORD["dmr"] and None in first[1]:
        skip("state", "a transmit counter is missing from this build's view: a transmission between the views "
             "cannot be ruled out")
    assert w2 == WORD[mode], f"receive filter on a {mode} channel"
    return mode, w2


@pytest.mark.observe_only
@pytest.mark.feature("p25", optional=True)
def test_dm36_p25_filter(radio_observer):
    observe(radio_observer)
