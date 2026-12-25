# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""DM-36, RF set-up B, receive only. Register 0x43 is 0x3048 on a DMR channel and 0x3028 for P25 Phase 1, in firmware
with the P25 receive filter (RadioFoundry #1825; hardware-dm36.md 8.6 where that change is in).

Applicability. Firmware without the filter keeps 0x3048 on a P25 channel too, and says so by having no
`board.p25_rx_word` key (the first board-specific line, only in a build with the filter). The P25 expectation applies only
where the key is there: without it a P25 channel skips (not_built) and a DMR channel is still checked. With the key, a
P25 channel must read the word it names, and that is 0x3028.

This test only observes. The operator puts the radio on a DMR channel, or on a P25 channel, and runs it once on each.
It sends no key, BACK, mode, zone, VFO, power or squelch request, so it cannot change or lose a temporary setting.
A sample counts only when what it says about who has the receiver is coherent. The firmware formats each status with a
fixed vocabulary, so the same rule holds for every owner (core, scan and Dual Watch, roaming, APRS, the hotspot, P25):

| Section | Shapes a radio sends | Judged only when |
|---|---|---|
| VERSION | board and, where the firmware sends it, features | board equals board.name |
| board | board.name and board.variant_mismatch=0 or 1 on every build | named |
| scan | scan.built=0 or 1 and scan.led=0 or 1, on every build that has the section | (features says whether a scan runs) |
| core | msearch and msearch.mode together (none without Mode Search); hotspot | msearch.mode is empty for idle and none, a mode for run and found |
| features | scan, scan_phase, dual.* | scan off with scan_phase listen, and Dual Watch off in every key |
| roam | roam.built=0 alone, or built=1 with state, visit and counts | off, watch or locked with visit -1 |
| aprs | aprs.built=0 alone, or built=1 with rf_active and counts | rf_active=0 |
| hotspot | hostlink with hs.built=0 alone, or with no hs.built and the hs.* state and counts | not hotspot, not running |
| p25 | p25.built=1, on, tx and counts (a cut reply loses counts from the end: tx_calls, tx_syms, tx_failed) | on and tx=0 |
| p25_trunk | p25t.built=0 alone, or built=1 with on and state | on=0 |

A value outside its vocabulary, a count that is not a number or two keys that contradict each other skips the sample.
It is checked in each sample, so an invalid reading that stays the same is not taken for a steady one, and the next run
with coherent status is judged.

The replies are also checked against each other before they are combined. A key that two sections send must have one
value in both. A features= list in VERSION must agree with what the sections say is built (SCAN and scan.built, HOTSPOT,
APRS, DMR_ROAMING, and P25_TRUNK where the trunk section is read). Firmware that sends no features= list is still judged
on a DMR channel.

The same holds for a status that cannot be read, in every sample: the diagnostics lines, the core, features, board and
(on a P25 channel) p25 views, the feature list and both register reads. A busy, unanswered, refused, unsupported or
short reply, or a port that fails, skips the run. Only the sections a build may not have (scan, roam, aprs, hotspot,
p25_trunk) may answer "bad argument". A successful reply that is empty or lacks what every build sends in it is the
same as no reply. The diagnostics lines must hold one whole RF set-up record, as the firmware writes it ("flash <six
hex digits> cal <factory, copy or none> rf <A or B>"). "rf -" (neither synthesizer locked), no record, two, or any other
line that names an rf set-up skips, and A skips as not this hardware. A register word read from a steady radio that is wrong still fails.

The transitions (P25 session open and close, retune, a transmission) are the host test's job
(boards/dm36/tests/receiveControlTest.c, with the filter); a bench trace covers them on the radio.
tests/hil/test_hil_observe_only_sim.py runs this on a simulated link that raises on any other request.

The test is marked observe_only and takes radio_observer, not radio: the open debug link and nothing else. The radio
fixture's start-up (auto lock and language reset, the test TX limit) and the restore, PTT release and TX limit after
each test do not run for it (tests/hil/hil_plugin.py). Run it from the repository root, where the path tests/hil holds the plugin; the same
command fails from tests/hil itself:
    python3 -m pytest tests/hil -k test_dm36_p25_filter --radio-port <port>
A standalone `pytest boards/dm36/hil/...` fails to import (the plugin and rfoundry_hil are in tests/hil)."""

import re
import struct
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
TAIL_COUNTERS = TX_COUNTERS[:3]     # in the order the firmware writes them, after p25.tx
# What else can take the receiver off the selected channel. Mode Search tries modes on the VFO, and has put the VFO back
# once it says found or none. A roaming search or survey visits other sites, and during a survey the rest of the view
# keeps showing the site it left. An APRS RF transmission listens on the APRS frequency with the channel still shown.
# The hotspot tunes the receiver to the host's frequency, also with the channel still shown (_hotspot_is_off).
AT_HOME = {"msearch": ("idle", "found", "none"), "roam.state": ("off", "watch", "locked"), "aprs.rf_active": ("0",)}
# What the firmware's formatters can emit (core/debuglink/debuglink_view*.c), as patterns for a whole value
NUM = r"[0-9]+"
BIT = r"[01]"
# The keys a section that says it is built (<section>.built=1) carries, and their values
OWNER_KEYS = {"roam": {"roam.state": "off|watch|search|locked|survey", "roam.visit": "-1|[0-9]+",
                       "roam.searches": NUM, "roam.surveys": NUM, "roam.visits": NUM},
              "aprs": {"aprs.rf_active": BIT, "aprs.rf_sent": NUM, "aprs.rf_failed": NUM, "aprs.rf_busy": NUM}}
# The whole diagnostics record that says which RF set-up this is (diag_dm32.c, the flash and calibration line)
RF_RECORD = r"flash [0-9A-F]{6} cal (?:factory|copy|none) rf ([AB-])"
# A VERSION features= name, and the built flag that says the same thing (both under one CONFIG_ switch)
BUILT_BY = {"SCAN": "scan.built", "HOTSPOT": "hs.built", "APRS": "aprs.built", "DMR_ROAMING": "roam.built"}
HOTSPOT_KEYS = {"hs.running": BIT, "hs.starts": NUM, "hs.stops": NUM, "hs.enter_attempts": NUM}
TRUNK_KEYS = {"p25t.on": BIT, "p25t.state": "[0-3]"}
# The core keys that say which channel this is. channel_name is the user's text and has no vocabulary
IDENTITY_KEYS = {"zone_index": NUM, "channel_number": NUM, "rx_hz": NUM, "tx_hz": NUM, "vfo": BIT, "vfo_index": NUM}
# These move when one of them came and went between two views
AWAY_MARKS = ("msearch", "msearch.mode", "roam.state", "roam.searches", "roam.surveys", "roam.visits", "aprs.rf_sent",
              "aprs.rf_failed", "aprs.rf_busy", "hostlink", "hs.starts", "hs.stops", "hs.enter_attempts")
HOTSPOT_OFF = ("idle", "cps", "tnc")    # the host link's modes that are not the hotspot
MSEARCH_MODES = "dmr|ysf|nxdn|p25|m17|nxdn9600|dstar"


# How a read ends without an answer: an error status or no reply, a port that fails (a serial error is an OSError) and a
# reply too short to decode
UNREAD = (DebugLinkError, OSError, struct.error)


def _read(what, read):
    """read(), for a status the verdict needs: what cannot be read says nothing about the radio, so the run skips"""
    try:
        return read()
    except UNREAD as e:
        skip("state", f"{what} could not be read ({e}): try again")


def _require(part, keys, why, optional=False):
    """Skip unless every key is there (or, optional, may be left out) with a value its formatter can emit"""
    for k, pattern in keys.items():
        v = part.get(k)
        if v is None and optional:
            continue
        if v is None or not re.fullmatch(pattern, v):
            skip("state", f"{k} is {'missing' if v is None else repr(v)}: {why}")


def _built(part, prefix, why):
    """Whether a section says its feature is built. <prefix>.built=0 comes with no other <prefix> key"""
    built = part.get(f"{prefix}.built")
    if built == "1":
        return True
    others = sorted(k for k in part if k.startswith(f"{prefix}.") and k != f"{prefix}.built")
    if built != "0" or others:
        skip("state", f"{prefix}.built is {built!r}{' beside ' + ', '.join(others) if others else ''}: {why}")
    return False


def _section(radio, name, why):
    """A view section a build may not have, or None where the radio has no such section (it says "bad argument").
    Any other failed read is no word at all"""
    try:
        return radio.view([name])
    except UNREAD as e:
        if getattr(e, "status", None) != ST_BAD_ARG:
            skip("state", f"the {name} status could not be read ({e}): {why}")
        return None


def _merge(v, part):
    """Add a reply's keys to what is known. Two replies that give one key different values contradict each other, and
    neither is taken. truncated= is about its own reply"""
    for k, value in part.items():
        if k != "truncated" and v.setdefault(k, value) != value:
            skip("state", f"{k} is {v[k]!r} in one reply and {value!r} in another: the status cannot be told")


def _check_built(built, v, hs):
    """Skip when VERSION's feature list and a section disagree about what is built. An empty list is older firmware"""
    if built == {""}:
        return
    for name, key in BUILT_BY.items():
        if key == "hs.built":       # a build with the hotspot says nothing; one without it says hs.built=0
            flag = None if hs is None else "0" if key in hs else "1"
        else:
            flag = v.get(key)
        if flag is not None and (name in built) != (flag == "1"):
            skip("state", f"features= {'has' if name in built else 'lacks'} {name} but {key.split('.')[0]}.built is "
                 f"{flag}: the status contradicts itself")
    if "P25_TRUNK" in built and v.get("p25t.built") == "0":
        skip("state", "features= has P25_TRUNK but p25t.built is 0: the status contradicts itself")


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
    why = "hotspot mode cannot be ruled out"
    if hs.get("hostlink") not in HOTSPOT_OFF:
        skip("state", f"{why} (hostlink={hs.get('hostlink')})")
    if "hs.built" in hs:
        # Only a build without the hotspot says hs.built, always 0 and with no state of a hotspot
        if _built(hs, "hs", why):
            skip("state", f"hs.built is '1', which no firmware sends: {why}")
        return
    _require(hs, HOTSPOT_KEYS, why)
    if hs["hs.running"] != "0":
        skip("state", f"{why} (hs.running={hs['hs.running']})")
    for k in ("hs.transmitting", "hs.receiving"):       # neither without a running hotspot
        _require(hs, {k: "0"}, why, optional=True)


def _sample(radio):
    """One view, checked: (what channel and receive state it shows, the transmit counters), or a skip when the radio
    is not in a steady receive on a channel the test knows"""
    # read again in every sample, never from the link's cache: the answer must be this radio's, now
    version = _read("the firmware version", lambda: radio.version(fresh=True))
    built = set(version.get("features", "").split(","))
    # each section is read alone: a reply's truncated=1 is then about that section
    core = _read("the core view", lambda: radio.view(["core"]))
    features = _read("the features view", lambda: radio.view(["features"]))
    board = _read("the board view", lambda: radio.view(["board"]))
    # Every build starts the section with these: a reply without them says nothing about the board
    if not board.get("board.name"):
        skip("state", "the board view does not name the board: the reply is incomplete")
    _require(board, {"board.variant_mismatch": BIT}, "the board view is incomplete")
    # board.p25_rx_word is the first board-specific line: a cut reply without it does not say the build has no filter
    if board.get("truncated") == "1" and "board.p25_rx_word" not in board:
        skip("state", "the board view was cut: whether this firmware has the P25 receive filter cannot be told")
    if version.get("board") != board["board.name"]:
        skip("state", f"VERSION names the board {version.get('board')!r} and the board view {board['board.name']!r}")
    v = {}
    for part in (core, features, board):
        _merge(v, part)
    # the scan view as well: the scan state, Quick Watch and Dual Watch are judged by what the firmware emits there and
    # in the features view, never by their absence from one reply
    scan = _section(radio, "scan", "a scan or Quick Watch cannot be ruled out")
    if scan is not None:
        _require(scan, {"scan.built": BIT, "scan.led": BIT}, "the scan status is incomplete: a scan or Quick Watch "
                 "cannot be ruled out")
        _merge(v, scan)
    for name, keys in OWNER_KEYS.items():
        part = _section(radio, name, "a receiver that is elsewhere cannot be ruled out")
        if part is None:
            continue
        why = f"the {name} status is incomplete: a receiver that is elsewhere cannot be ruled out"
        if _built(part, name, why):
            _require(part, keys, why)
            # Only a search or a survey visits a site: one beside a state at home contradicts it
            if name == "roam" and part["roam.state"] in AT_HOME["roam.state"] and part["roam.visit"] != "-1":
                skip("state", f"roam.visit={part['roam.visit']} with roam.state={part['roam.state']}: {why}")
        _merge(v, part)
    hs = _section(radio, "hotspot", "hotspot mode cannot be ruled out")
    _hotspot_is_off(core, hs)
    _merge(v, hs or {})
    missing = [k for k in ("state", "mode") + IDENTITY if k not in core]
    if missing:
        skip("state", f"the view has no {', '.join(missing)}: the channel and receive state are not known")
    # Mode Search's keys are in the core section only, just before rssi_dbm, which every build emits
    if "msearch" not in core and "rssi_dbm" not in core:
        skip("state", "the core view was cut before the Mode Search status: a search cannot be ruled out")
    search, found = core.get("msearch"), core.get("msearch.mode")
    if (search, found) != (None, None):
        modes = "" if search in ("idle", "none") else MSEARCH_MODES
        if search not in ("idle", "run", "found", "none") or found is None or not re.fullmatch(modes, found):
            skip("state", f"msearch={search} with msearch.mode={found}: a search cannot be ruled out")
    _require(core, IDENTITY_KEYS, "which channel this is cannot be told")
    if v.get("mode") == "p25":
        # P25's sections are read only on a P25 channel, so a DMR channel is checked on a build without CONFIG_P25
        if built == {""}:       # a VERSION reply without features=: not a build without P25
            skip("state", "the firmware's feature list is missing: whether it has P25 cannot be told")
        if "P25" not in built:
            skip("not_built", "built without CONFIG_P25")
        engine = _read("the p25 view", lambda: radio.view(["p25"]))
        why = "what the P25 engine is doing cannot be told"
        # The section starts with p25.built=1; the counts at its end are what a cut reply loses, so they may be
        # missing. p25.tx comes early in the section and is needed
        _require(engine, {"p25.built": "1", "p25.on": BIT}, why)
        _require(engine, {k: NUM for k in TX_COUNTERS}, why, optional=True)
        # A cut takes lines from the end, so a counter that is there after a missing one is not a cut reply
        there = [k in engine for k in TAIL_COUNTERS]
        if there != sorted(there, reverse=True):
            skip("state", f"the p25 view lacks a counter ahead of one it has: {why}")
        _require(engine, {"p25.tx": "0"}, "the engine does not say it is not transmitting")
        _merge(v, engine)
        # Only the radio's "bad argument" for a section it does not have means no trunked channel exists
        trunk = _section(radio, "p25_trunk", "a trunked channel cannot be ruled out")
        if trunk is not None:
            why = "the P25 trunk status is incomplete: a trunked channel cannot be ruled out"
            if _built(trunk, "p25t", why):
                _require(trunk, TRUNK_KEYS, why)
            _merge(v, trunk)
    _check_built(built, v, hs)
    # Scan, Quick Watch and Dual Watch move the receiver between channels (a held scan can resume): 0x43 would not
    # belong to the mode read
    # An absent key is no evidence: the features view emits scan, scan_phase and dual.a on every build, so a reply without
    # one is incomplete (or from another firmware) and nothing is judged. The scan view's own keys are configuration and
    # timing, and a read of it does not stand in for these
    missing = [k for k in ("scan", "scan_phase", "dual.a") if v.get(k) is None]
    if missing:
        skip("state", f"the view has no {', '.join(missing)}: a scan, Quick Watch or Dual Watch cannot be ruled out")
    # The scan engine publishes both together, and a scan that ends goes back to listen: scan off beside another phase
    # contradicts itself
    if v["scan"] != "off" or v["scan_phase"] != "listen":
        skip("state", "a scan or Quick Watch is active or held: stop it first")
    if v["dual.a"] != "-":
        skip("state", "Dual Watch is on: turn it off first")
    _require(v, {"dual.b": "-", "dual.sel": "-", "dual.at": "-", "dual.both": "0"},
             "the Dual Watch status contradicts dual.a: Dual Watch cannot be ruled out", optional=True)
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
    _require(v, {"board.p25_rx_word": "0x[0-9a-fA-F]{1,4}"}, "the filter word the firmware names cannot be read",
             optional=True)
    if mode == "p25" and v.get("board.p25_rx_word") is None:
        skip("not_built", "this firmware has no P25 receive filter (no board.p25_rx_word): the filter expectation "
             "does not apply to it")
    who = (mode, v.get("p25.on"), v["state"], v["board.name"]) + tuple(v.get(k) for k in IDENTITY + AWAY_MARKS) + \
        (v.get("board.p25_rx_word"),)
    return who, tuple(v.get(k) for k in TX_COUNTERS)


def observe(radio):
    """Sample the radio's view and register 0x43 in turn (view, view, 0x43, view, 0x43, view), SETTLE_S apart, and
    judge the word only when no view shows the receiver elsewhere (AT_HOME) and every view shows the same channel (mode, zone, number, name, frequencies, VFO), the same
    receive state and, on a P25 channel, the same transmit counters: a retune, a transmission or a turnaround in
    between is inconclusive and skips. The word must also be the same in both reads. A wrong word on a steady
    channel fails. Where a transmit counter is missing from the build's view, only a 0x3048 on a P25 channel skips instead of
    failing (a transmission between two idle views cannot be ruled out); any other wrong word fails. Only view and register reads go out."""
    lines = _read("the diagnostics lines", lambda: diag_lines(radio))
    if not lines:
        skip("state", "the diagnostics lines are empty: the RF set-up cannot be told")
    # One whole record, and only A says this is the other RF set-up. A line that names rf and is not the record is not
    # read for part of it
    named_rf = [line for line in lines if re.search(r"(^| )rf ", line)]
    record = re.fullmatch(RF_RECORD, named_rf[0]) if len(named_rf) == 1 else None
    if record is None or record[1] == "-":
        skip("state", f"the diagnostics lines do not say which RF set-up this is (rf lines: {named_rf})")
    if record[1] != "B":
        skip("no_hw", "needs RF set-up B")
    first = _sample(radio)
    time.sleep(SETTLE_S)
    samples = [first, _sample(radio)]
    w1 = _read("register 0x43", lambda: radio.link.chip_reg(0, 0x43))
    samples.append(_sample(radio))
    time.sleep(SETTLE_S)
    w2 = _read("register 0x43", lambda: radio.link.chip_reg(0, 0x43))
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
