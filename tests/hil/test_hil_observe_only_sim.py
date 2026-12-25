# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The board's P25 receive filter test (boards/*/hil/test_*_p25_filter.py) on a simulated link that raises on anything
but a view read and one register read: no key, BACK, clear-temporary, mode, zone, VFO, power or squelch request, no
Home walk, no restore. A temporary setting the operator holds (power, a talkaround) is therefore never touched. No
radio: these run anywhere, and the board's own file needs one (its autouse board check)."""
import glob
import importlib.util
import os
import shutil
import struct
import subprocess
import sys

import pytest
from _pytest.outcomes import Skipped

import rfoundry_debug as D
from rfoundry_hil import skip

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FILES = glob.glob(os.path.join(ROOT, "boards", "*", "hil", "test_*_p25_filter.py"))
assert FILES, "the board's P25 filter test"
spec = importlib.util.spec_from_file_location("board_p25_filter", FILES[0])
module = importlib.util.module_from_spec(spec)
sys.modules["board_p25_filter"] = module
spec.loader.exec_module(module)
observe = module.observe


class Spy:
    """Allows view(), version(), link.view() and link.chip_reg(); anything else, on the radio or its link, fails."""

    def __init__(self, **state):
        self.s = {"state": "idle", "mode": "dmr", "hotspot": "0", "scan": "off", "scan_phase": "listen", "dual.a": "-", "p25.on": "0",
                  "zone_index": "0", "channel_number": "1", "channel_name": "ch", "rx_hz": "446000000",
                  "tx_hz": "446000000", "vfo": "0", "vfo_index": "0", "p25.tx_calls": "0", "p25.tx_syms": "0",
                  "p25.tx_failed": "0", "p25.tx": "0", "p25.built": "1", "board.p25_rx_word": "0x3028",
                  "temp": "0x01", "power": "3", "split": "0", "ch.repeater_operation": "1",
                  # what else could have the receiver, all at rest, as a build with every feature says it
                  "msearch": "idle", "msearch.mode": "", "rssi_dbm": "-115",
                  "roam.built": "1", "roam.state": "off", "roam.searches": "0", "roam.surveys": "0", "roam.visits": "0", "roam.visit": "-1",
                  "aprs.built": "1", "aprs.rf_active": "0", "aprs.rf_sent": "0", "aprs.rf_failed": "0",
                  "aprs.rf_busy": "0", "hostlink": "idle", "hs.running": "0", "hs.starts": "0", "hs.stops": "0",
                  "hs.enter_attempts": "0", "p25t.built": "1", "p25t.on": "0", "p25t.state": "0"}
        self.s.update({"board.name": "Radio", "board.variant_mismatch": "0", "scan.built": "1", "scan.led": "0"})
        self.s.update(state)
        self.reads, self.flip_after_reg = 0, None
        self.built = {"P25"}
        self.version_board = None       # VERSION's board= when it is not the board view's
        self.asked = []                 # every section list view() was asked for
        self.no_trunk_section = False
        self.trunk_error = False        # a status the trunk section's read fails with (None: no answer at all)
        self.section_errors = {}        # section: the status its read fails with (None: no answer at all)
        self.link = self

    def version(self, fresh=False):
        """VERSION of the same build the views describe: the modes of self.built and a name for each built section.
        self.built == {""} is a reply without features="""
        assert fresh, "the observation test must read VERSION now, not the link's cache"
        names = set(self.built)
        if names != {""}:
            names |= {name for name, key in (("SCAN", "scan.built"), ("APRS", "aprs.built"),
                                             ("DMR_ROAMING", "roam.built")) if self.s.get(key) == "1"}
            names |= {"HOTSPOT"} if "hs.built" not in self.s else set()
        return {"board": self.version_board or self.s.get("board.name", "Radio"), "features": ",".join(sorted(names))}

    def view(self, sections=None):
        self.reads += 1
        self.asked.append(tuple(sections or ()))
        if self.no_trunk_section and "p25_trunk" in (sections or ()):
            raise module.DebugLinkError("no such section", status=D.ST_BAD_ARG)
        if self.trunk_error is not False and "p25_trunk" in (sections or ()):
            raise module.DebugLinkError("trunk status", status=self.trunk_error)
        for s, status in self.section_errors.items():
            if s in (sections or ()):
                raise module.DebugLinkError(f"{s} view", status=status)
        return dict(self.s)

    def chip_reg(self, chip, reg):
        assert (chip, reg) == (0, 0x43)
        w = 0x3028 if self.s["mode"] == "p25" and self.s["p25.on"] == "1" else 0x3048
        if self.flip_after_reg:
            self.s.update(self.flip_after_reg)
        return w

    def __getattr__(self, name):
        raise AssertionError(f"the observation test called {name}: it must only read")


@pytest.fixture(autouse=True)
def rf_b(monkeypatch):
    monkeypatch.setattr(module, "SETTLE_S", 0)
    monkeypatch.setattr(module, "diag_lines", lambda radio: ["flash 1A2B3C cal factory rf B"])


def test_dmr_channel_is_observed_and_nothing_is_sent():
    r = Spy()      # a temporary power (temp 0x01), a talkaround: none may be touched, so none is
    assert observe(r) == ("dmr", 0x3048)
    assert r.s["temp"] == "0x01" and r.s["power"] == "3" and r.s["ch.repeater_operation"] == "1"


def test_p25_channel_is_observed():
    assert observe(Spy(mode="p25", **{"p25.on": "1"})) == ("p25", 0x3028)


def test_wrong_word_fails():
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.chip_reg = lambda chip, reg: 0x3048
    with pytest.raises(AssertionError, match="receive filter on a p25"):
        observe(r)


@pytest.mark.parametrize("state", [
    {"scan": "zone"}, {"scan": "quick"}, {"scan": "dual"}, {"scan_phase": "hold"}, {"scan_phase": "paused"},
    {"dual.a": "1:3"}, {"hotspot": "1"}, {"mode": "fm"}, {"mode": "p25", "p25.on": "0"},
])
def test_unsteady_or_unsupported_state_skips_before_reading_the_register(state):
    r = Spy(**state)
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read")
    with pytest.raises(Skipped):
        observe(r)


def test_a_channel_change_during_the_read_skips():
    r = Spy()
    r.flip_after_reg = {"mode": "p25", "p25.on": "1"}
    with pytest.raises(Skipped):
        observe(r)


def test_no_request_counter_is_needed():
    r = Spy()
    assert "req_handled" not in r.s
    assert observe(r)[0] == "dmr"


def test_the_spy_refuses_anything_that_changes_the_radio():
    r = Spy()
    for name in ("go_home", "press", "restore", "snapshot", "clear_temporary", "dmr_fields", "zone", "vfo", "power_step"):
        with pytest.raises(AssertionError, match="must only read"):
            getattr(r, name)


def test_p25_session_transmitting_with_the_tx_word_is_skipped_not_failed():
    # state=tx on a running P25 session: 0x3048 is the valid word for a transmission (hardware-dm36.md 8.6)
    r = Spy(mode="p25", state="tx", **{"p25.on": "1"})
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read during a transmission")
    with pytest.raises(Skipped):
        observe(r)
    r = Spy(mode="p25", state="tx_denied", **{"p25.on": "1"})
    with pytest.raises(Skipped):
        observe(r)


def test_a_transmission_starting_during_the_read_skips():
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.flip_after_reg = {"state": "tx"}
    real = r.chip_reg

    def reg(chip, reg_):
        real(chip, reg_)
        return 0x3048
    r.chip_reg = reg
    with pytest.raises(Skipped):
        observe(r)


def test_a_word_that_changes_between_the_two_reads_skips():
    r = Spy(mode="p25", **{"p25.on": "1"})
    words = iter([0x3048, 0x3028])
    r.chip_reg = lambda chip, reg: next(words)
    with pytest.raises(Skipped):
        observe(r)


def test_a_wrong_word_that_stays_on_a_steady_channel_still_fails():
    for state in ("idle", "rx"):
        r = Spy(mode="p25", state=state, **{"p25.on": "1"})
        r.chip_reg = lambda chip, reg: 0x3048
        with pytest.raises(AssertionError, match="receive filter on a p25"):
            observe(r)
    r = Spy()
    r.chip_reg = lambda chip, reg: 0x3028
    with pytest.raises(AssertionError, match="receive filter on a dmr"):
        observe(r)


def test_a_same_mode_channel_or_frequency_change_during_the_read_skips():
    for change in ({"rx_hz": "446100000"}, {"channel_name": "other"}, {"channel_number": "2"}, {"zone_index": "1"},
                   {"vfo": "1"}, {"tx_hz": "446500000"}):
        r = Spy()
        r.flip_after_reg = change               # a DMR channel to another DMR channel: mode and word the same
        with pytest.raises(Skipped):
            observe(r)
        r = Spy(mode="p25", **{"p25.on": "1"})
        r.flip_after_reg = change
        with pytest.raises(Skipped):
            observe(r)


def test_a_transmission_between_idle_views_is_inconclusive_not_a_failure():
    # Both reads hit 0x3048, the TX word, and every view says idle: only the transmit counters show the keying
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.chip_reg = lambda chip, reg: (r.s.update({"p25.tx_calls": str(int(r.s["p25.tx_calls"]) + 1)}), 0x3048)[1]
    with pytest.raises(Skipped):
        observe(r)
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.chip_reg = lambda chip, reg: (r.s.update({"p25.tx_syms": str(int(r.s["p25.tx_syms"]) + 960)}), 0x3048)[1]
    with pytest.raises(Skipped):
        observe(r)


def drop(r, *keys):
    for k in keys:
        del r.s[k]


@pytest.mark.parametrize("missing", [("p25.tx_failed",), ("p25.tx_calls", "p25.tx_syms", "p25.tx_failed")])
def test_with_a_transmit_counter_missing_only_the_ambiguous_0x3048_skips(missing):
    r = Spy(mode="p25", **{"p25.on": "1"})
    drop(r, *missing)
    r.chip_reg = lambda chip, reg: 0x3048
    with pytest.raises(Skipped):
        observe(r)
    for word in (0x0000, 0x5028, 0x3029, 0xFFFF):          # stable, and no transmission's word
        r = Spy(mode="p25", **{"p25.on": "1"})
        drop(r, *missing)
        r.chip_reg = lambda chip, reg, word=word: word
        with pytest.raises(AssertionError, match="receive filter on a p25"):
            observe(r)
    r = Spy(mode="p25", **{"p25.on": "1"})
    drop(r, *missing)
    assert observe(r) == ("p25", 0x3028)                   # the right word passes


def test_with_every_counter_present_a_steady_0x3048_on_p25_fails():
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.chip_reg = lambda chip, reg: 0x3048
    with pytest.raises(AssertionError, match="receive filter on a p25"):
        observe(r)


def test_a_firmware_without_the_filter_skips_a_p25_channel_but_a_dmr_channel_is_still_checked():
    r = Spy(mode="p25", **{"p25.on": "1"})
    del r.s["board.p25_rx_word"]
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read on a firmware without the filter")
    with pytest.raises(Skipped, match="not_built"):
        observe(r)
    r = Spy()                                       # DMR: 0x3048 on every firmware
    del r.s["board.p25_rx_word"]
    assert observe(r) == ("dmr", 0x3048)
    r = Spy()
    del r.s["board.p25_rx_word"]
    r.chip_reg = lambda chip, reg: 0x3028
    with pytest.raises(AssertionError, match="receive filter on a dmr"):
        observe(r)


def test_a_firmware_that_names_another_p25_word_fails():
    r = Spy(mode="p25", **{"p25.on": "1", "board.p25_rx_word": "0x3048"})
    with pytest.raises(AssertionError, match="names the P25 word"):
        observe(r)


def test_a_dmr_channel_is_observed_on_a_build_without_p25():
    r = Spy()
    r.built = set()                                 # CONFIG_P25 off
    assert observe(r) == ("dmr", 0x3048)
    assert not any("p25" in x or "p25_trunk" in x for x in r.asked), r.asked      # no P25 section is read for DMR


def test_a_p25_channel_on_a_build_without_p25_skips_as_not_built():
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.built = set()
    with pytest.raises(Skipped, match="CONFIG_P25"):
        observe(r)


@pytest.mark.parametrize("trunk", [{"p25t.on": "1"}, {"p25t.on": "1", "p25t.slot": "1"},
                                   {"p25t.on": "1", "p25t.slot": "0"}])
def test_a_trunked_or_phase_2_channel_is_not_judged(trunk):
    r = Spy(mode="p25", **{"p25.on": "1"}, **trunk)
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read on a trunked P25 channel")
    with pytest.raises(Skipped, match="conventional Phase 1"):
        observe(r)


def test_conventional_phase_1_is_judged_with_the_trunk_section_idle():
    r = Spy(mode="p25", **{"p25.on": "1", "p25t.on": "0", "p25t.slot": "255"})
    assert observe(r) == ("p25", 0x3028)
    assert ("p25_trunk",) in r.asked


def test_a_firmware_without_the_trunk_section_judges_a_conventional_channel():
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.no_trunk_section = True
    assert observe(r) == ("p25", 0x3028)


@pytest.mark.parametrize("status", [D.ST_REFUSED, D.ST_BUSY, D.ST_UNAVAILABLE, None],
                         ids=["refused", "busy", "unavailable", "no-answer"])
def test_a_trunk_status_that_cannot_be_read_is_inconclusive_not_conventional(status):
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.trunk_error = status
    r.chip_reg = lambda chip, reg: pytest.fail("a word was judged with the trunk status unknown")
    with pytest.raises(Skipped) as e:
        observe(r)
    assert "trunk" in str(e.value).lower()


def test_only_an_absent_trunk_section_means_conventional():
    r = Spy(mode="p25", **{"p25.on": "1"})
    r.no_trunk_section = True               # the radio answers bad argument for a section it does not have
    assert observe(r) == ("p25", 0x3028)


@pytest.mark.parametrize("after_592", [False, True], ids=["firmware-before-592", "firmware-with-592"])
def test_compatibility_with_firmware_before_and_after_the_p25_filter(after_592):
    # #592 adds board.p25_rx_word=0x3028 to the board view; before it the key is missing and register 0x43 is 0x3048
    # on every channel. DMR is judged either way, P25 Phase 1 only where the firmware names its word.
    def spy(**state):
        r = Spy(**state)
        if not after_592:
            del r.s["board.p25_rx_word"]
        r.chip_reg = lambda chip, reg: 0x3028 if after_592 and r.s["mode"] == "p25" else 0x3048
        return r
    assert observe(spy()) == ("dmr", 0x3048)
    if after_592:
        assert observe(spy(mode="p25", **{"p25.on": "1"})) == ("p25", 0x3028)
    else:
        with pytest.raises(Skipped) as e:
            observe(spy(mode="p25", **{"p25.on": "1"}))
        assert "no P25 receive filter" in str(e.value)


@pytest.mark.parametrize("idle", [{"p25t.on": "0", "p25t.slot": "0"}, {"p25t.slot": "0"}, {"p25t.on": "0", "p25t.slot": "1"}])
def test_an_idle_trunk_follower_with_slot_zero_does_not_skip_a_conventional_channel(idle):
    # The follower reports slot 0 while it does not run; it says nothing about the channel the radio is on
    r = Spy(mode="p25", **{"p25.on": "1"}, **idle)
    assert observe(r) == ("p25", 0x3028)


# ── a view returns only the sections asked for (the Spy above returns everything) ───────────────────────────────────

SCAN_KEYS = ("scan", "scan_phase", "dual.a")


class SectionSpy(Spy):
    """The scan state is in the answer only when the scan section was asked for (a stand-in for the firmware's section
    boundary: the scan view, and the features view that carries the same words)"""

    def view(self, sections=None):
        full = super().view(sections)
        asked = set(sections or ())
        if not asked & {"scan", "features"}:
            for k in SCAN_KEYS:
                full.pop(k, None)
        return full


@pytest.mark.parametrize("active", [{"scan": "zone"}, {"scan": "quick"}, {"dual.a": "1:3"}, {"scan_phase": "hold"}])
def test_the_observer_asks_for_the_scan_section_and_skips_an_active_scan(active):
    r = SectionSpy(**active)
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read while a scan or Dual Watch was active")
    with pytest.raises(Skipped):
        observe(r)
    assert any("scan" in asked for asked in r.asked), r.asked


def test_a_scan_section_that_cannot_be_read_skips_instead_of_assuming_idle():
    class NoScan(SectionSpy):
        def view(self, sections=None):
            if "scan" in (sections or ()):
                raise module.DebugLinkError("busy", status=D.ST_BUSY)
            return super().view(sections)
    with pytest.raises(Skipped):
        observe(NoScan())


MODES = {"dmr": ({}, 0x3048), "p25": ({"mode": "p25", "p25.on": "1"}, 0x3028)}
# The receiver is away from the selected channel, or the view cannot say that it is not: Mode Search tries modes on the
# VFO, a roaming search or survey visits other sites (a survey's view keeps showing the site it left) and an APRS RF
# transmission listens on the APRS frequency with the channel still shown
ELSEWHERE = [{"msearch": "run"}, {"msearch": "?"}, {"roam.state": "search"}, {"roam.state": "survey"},
             {"roam.state": "?"}, {"aprs.rf_active": "1"}]


@pytest.mark.parametrize("mode", MODES)
@pytest.mark.parametrize("away", ELSEWHERE, ids=lambda d: "-".join(*d.items()))
def test_a_receiver_that_is_elsewhere_is_inconclusive_until_it_is_back(mode, away):
    state, word = MODES[mode]
    r = Spy(**state, **away)
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read")
    with pytest.raises(Skipped):
        observe(r)
    del r.chip_reg
    r.s.update({"msearch": "idle", "roam.state": "watch", "aprs.rf_active": "0"})
    assert observe(r) == (mode, word)


@pytest.mark.parametrize("mode", MODES)
@pytest.mark.parametrize("before, during", [
    ({"msearch": "idle"}, {"msearch": "run"}),
    ({"msearch": "idle"}, {"msearch": "found", "msearch.mode": "dmr"}),        # a whole search between two views
    ({"msearch": "idle"}, {"msearch": "none"}),
    ({"msearch": "found", "msearch.mode": "dmr"}, {"msearch.mode": "p25"}),
    ({"roam.state": "watch"}, {"roam.state": "survey"}),
    ({"roam.searches": "1"}, {"roam.searches": "2"}),   # back again by the next view: only the count shows it
    ({"roam.surveys": "1"}, {"roam.surveys": "2"}),
    ({"roam.visits": "1"}, {"roam.visits": "2"}),
    ({"aprs.rf_active": "0"}, {"aprs.rf_active": "1"}),
    ({"aprs.rf_sent": "0"}, {"aprs.rf_sent": "1"}),
    ({"aprs.rf_failed": "0"}, {"aprs.rf_failed": "1"}),
    ({"aprs.rf_busy": "0"}, {"aprs.rf_busy": "1"}),
], ids=lambda d: "-".join(x for kv in d.items() for x in kv))
def test_a_receiver_that_leaves_during_the_measurement_never_passes(mode, before, during):
    state, word = MODES[mode]
    r = Spy(**state, **before)
    r.flip_after_reg = during
    with pytest.raises(Skipped):
        observe(r)


@pytest.mark.parametrize("mode", MODES)
@pytest.mark.parametrize("settled", [
    {},                                 # everything at rest
    {"msearch": "idle"}, {"msearch": "found", "msearch.mode": "p25"}, {"msearch": "none"},     # a finished search has the VFO back
    {"roam.state": "off"}, {"roam.state": "watch"}, {"roam.state": "locked"}, {"aprs.rf_active": "0"},
], ids=lambda d: "-".join(x for kv in d.items() for x in kv) or "rest")
def test_a_steady_receiver_on_the_selected_channel_is_judged(mode, settled):
    state, word = MODES[mode]
    assert observe(Spy(**state, **settled)) == (mode, word)


@pytest.mark.parametrize("section", ["roam", "aprs"])
def test_an_owner_section_is_judged_only_when_read_or_not_built(section):
    r = Spy()
    r.section_errors = {section: D.ST_BAD_ARG}      # an older build without the section
    assert observe(r) == ("dmr", 0x3048)
    for status in (None, D.ST_BUSY):
        r = Spy()
        r.section_errors = {section: status}
        r.chip_reg = lambda chip, reg: pytest.fail("the register was read")
        with pytest.raises(Skipped):
            observe(r)


# ── the hotspot and every other owner: judged only on affirmative evidence ──────────────────────────────────────────
# The core view outgrows a reply, and the firmware cuts its tail, the hotspot flag included. These take the core section
# from the firmware's own formatter (tests/host/txLimitGetViewDump.c), cut as a radio cuts it.

HOST = os.path.join(ROOT, "tests", "host")


@pytest.fixture(scope="module")
def core_reply():
    """core_reply(mode, hotspot): the parsed core section of the firmware's bounded GET_VIEW reply"""
    if shutil.which("make") is None or shutil.which("cc") is None:
        skip("bench", "needs make and a C compiler (the host tests' own)")
    done = subprocess.run(["make", "-C", HOST, "txLimitGetViewDump"], capture_output=True, text=True)
    if done.returncode != 0:
        pytest.fail(f"the host harness did not build:\n{done.stdout[-2000:]}{done.stderr[-2000:]}")

    def run(mode, hotspot):
        env = dict(os.environ, DUMP_MODE={"dmr": "1", "p25": "2"}[mode], DUMP_HOTSPOT=str(int(hotspot)))
        out = subprocess.run([os.path.join(HOST, "txLimitGetViewDump"), "0", "1"], env=env, capture_output=True,
                             text=True, check=True).stdout.strip()
        return D.parse_view(bytes.fromhex(out)[6:].decode())
    return run


class CutCore(Spy):
    """The core section as the firmware sends it, the other sections from the simulated state"""

    def __init__(self, core, mode, **state):
        super().__init__(mode=mode, **({"p25.on": "1"} if mode == "p25" else {}), **state)
        self.core = core

    def view(self, sections=None):
        out = super().view(sections)
        if "core" not in (sections or ()):
            return {k: v for k, v in out.items() if k not in self.core}     # the core reply's keys are its own
        return {**out, **self.core} if len(sections) > 1 else dict(self.core)


def unread(chip, reg):
    pytest.fail("the register was read")


ACTIVE = {"hostlink": "hotspot", "hs.running": "1", "hs.starts": "1"}
INACTIVE = {"hostlink": "idle", "hs.running": "0", "hs.starts": "1", "hs.stops": "1"}


@pytest.mark.parametrize("hotspot", [False, True])
@pytest.mark.parametrize("mode", MODES)
def test_the_real_core_reply_is_cut_before_the_hotspot_flag(core_reply, mode, hotspot):
    core = core_reply(mode, hotspot)
    assert core["mode"] == mode and core["state"] == "idle" and core["truncated"] == "1"
    assert "hotspot" not in core and "rssi_dbm" in core


@pytest.mark.parametrize("mode", MODES)
def test_an_active_hotspot_behind_a_cut_core_reply_is_inconclusive_then_judged_once_it_left(core_reply, mode):
    r = CutCore(core_reply(mode, True), mode, **ACTIVE)
    r.chip_reg = unread
    with pytest.raises(Skipped, match="hotspot"):
        observe(r)
    del r.chip_reg
    r.core = core_reply(mode, False)
    r.s.update(INACTIVE)
    assert observe(r) == (mode, MODES[mode][1])         # a fresh observation recovers


@pytest.mark.parametrize("mode", MODES)
@pytest.mark.parametrize("change, gone", [
    ({"hostlink": "?"}, ()), ({}, ("hostlink",)), ({}, ("hs.running",)), ({"hs.running": "?"}, ()),
    ({"hs.running": "1"}, ()), ({"hostlink": "hotspot"}, ()), ({}, ("hs.starts",)), ({}, ("hs.stops",)),
    ({}, ("hostlink", "hs.running", "hs.starts", "hs.stops")),
], ids=["mode-unknown", "no-mode", "no-running", "running-unknown", "running-while-idle", "hotspot-not-running",
        "no-starts", "no-stops", "empty"])
def test_an_unknown_hotspot_owner_behind_a_cut_core_reply_is_inconclusive(core_reply, mode, change, gone):
    r = CutCore(core_reply(mode, False), mode, **change)
    drop(r, *gone)
    r.chip_reg = unread
    with pytest.raises(Skipped, match="hotspot"):
        observe(r)


@pytest.mark.parametrize("status", [D.ST_BAD_ARG, D.ST_BUSY, None], ids=["absent", "busy", "no-answer"])
def test_without_the_hotspot_section_a_cut_core_reply_says_nothing(core_reply, status):
    r = CutCore(core_reply("dmr", False), "dmr")
    r.section_errors = {"hotspot": status}
    r.chip_reg = unread
    with pytest.raises(Skipped, match="hotspot"):
        observe(r)


def test_a_whole_core_flag_stands_without_the_section_but_not_against_it():
    r = Spy()
    r.section_errors = {"hotspot": D.ST_BAD_ARG}
    assert observe(r) == ("dmr", 0x3048)
    for state in ({"hotspot": "0", "hostlink": "hotspot"}, {"hotspot": "0", "hs.running": "1"},
                  {"hotspot": "1", **INACTIVE}, {"hotspot": "?"}):
        r = Spy(**state)
        r.chip_reg = unread
        with pytest.raises(Skipped, match="hotspot"):
            observe(r)


def test_a_build_without_the_hotspot_is_judged(core_reply):
    r = CutCore(core_reply("dmr", False), "dmr", **{"hs.built": "0"})
    drop(r, "hs.running", "hs.starts", "hs.stops", "hs.enter_attempts")
    assert observe(r) == ("dmr", 0x3048)


def test_a_missing_flag_in_a_core_reply_that_was_not_cut_is_inconclusive():
    r = Spy()
    drop(r, "hotspot")
    r.chip_reg = unread
    with pytest.raises(Skipped, match="hotspot"):
        observe(r)


@pytest.mark.parametrize("mode", MODES)
@pytest.mark.parametrize("during", [
    {"hostlink": "hotspot", "hs.running": "1", "hs.starts": "1"},
    {"hs.starts": "1", "hs.stops": "1"},                # a whole session between two views
    {"hs.enter_attempts": "1"},                         # the host asked for the radio
    {"hostlink": "cps"},
], ids=["entered", "came-and-went", "asked", "host-link-changed"])
def test_a_hotspot_that_comes_during_the_measurement_never_passes(core_reply, mode, during):
    r = CutCore(core_reply(mode, False), mode)
    r.flip_after_reg = during
    with pytest.raises(Skipped):
        observe(r)


@pytest.mark.parametrize("mode", MODES)
def test_a_core_reply_cut_before_mode_search_cannot_rule_it_out(mode):
    r = Spy(mode=mode, truncated="1", **({"p25.on": "1"} if mode == "p25" else {}))
    drop(r, "msearch", "msearch.mode", "rssi_dbm")
    r.chip_reg = unread
    with pytest.raises(Skipped, match="Mode Search"):
        observe(r)
    r.s["rssi_dbm"] = "-115"        # the line after Mode Search's arrived: the build has no Mode Search
    del r.chip_reg
    assert observe(r) == (mode, MODES[mode][1])


@pytest.mark.parametrize("gone", ["roam.built", "roam.state", "roam.searches", "roam.surveys", "roam.visits",
                                  "aprs.built", "aprs.rf_active", "aprs.rf_sent", "aprs.rf_failed", "aprs.rf_busy",
                                  "roam.visit", "msearch.mode", "hs.enter_attempts", "state", "zone_index", "channel_number", "channel_name", "rx_hz", "tx_hz", "vfo",
                                  "vfo_index"])
def test_an_owner_or_identity_key_missing_from_its_view_is_inconclusive(gone):
    r = Spy()
    drop(r, gone)
    r.chip_reg = unread
    with pytest.raises(Skipped):
        observe(r)


@pytest.mark.parametrize("state", [{"roam.built": "?"}, {"aprs.built": "?"}, {"scan_phase": "?"}, {"scan": "?"},
                                   {"dual.a": "?"}, {"state": "?"}], ids=lambda d: "-".join(*d.items()))
def test_a_malformed_owner_value_is_inconclusive(state):
    r = Spy(**state)
    r.chip_reg = unread
    with pytest.raises(Skipped):
        observe(r)


def test_a_build_without_mode_search_roaming_or_aprs_is_judged():
    r = Spy(**{"roam.built": "0", "aprs.built": "0"})
    drop(r, "msearch", "msearch.mode", "roam.state", "roam.searches", "roam.surveys", "roam.visits", "roam.visit",
         "aprs.rf_active", "aprs.rf_sent", "aprs.rf_failed", "aprs.rf_busy")
    assert observe(r) == ("dmr", 0x3048)


@pytest.mark.parametrize("trunk, gone", [({}, ("p25t.built", "p25t.on")), ({}, ("p25t.on",)),
                                         ({"p25t.on": "?"}, ())], ids=["empty", "no-on", "on-unknown"])
def test_a_trunk_section_that_does_not_say_it_is_off_is_inconclusive(trunk, gone):
    r = Spy(mode="p25", **{"p25.on": "1"}, **trunk)
    drop(r, *gone)
    r.chip_reg = unread
    with pytest.raises(Skipped, match="trunk"):
        observe(r)


def test_a_build_without_p25_trunking_is_judged():
    r = Spy(mode="p25", **{"p25.on": "1", "p25t.built": "0"})
    drop(r, "p25t.on", "p25t.state")
    assert observe(r) == ("p25", 0x3028)


# ── coherent evidence only: a value no formatter emits, or two keys against each other, in every sample alike ──────
# The same invalid reading in all four samples is steady, so it has to be refused in the sample itself.

INCOHERENT = {
    "msearch-idle-with-a-mode": ({"msearch.mode": "dmr"}, ()),
    "msearch-found-without-a-mode": ({"msearch": "found"}, ()),
    "msearch-found-unknown-mode": ({"msearch": "found", "msearch.mode": "?"}, ()),
    "msearch-mode-without-msearch": ({"msearch.mode": "dmr"}, ("msearch",)),
    "zone-unknown": ({"zone_index": "?"}, ()), "frequency-empty": ({"rx_hz": ""}, ()),
    "vfo-unknown": ({"vfo": "2"}, ()),
    "dual-b-while-off": ({"dual.b": "1:3"}, ()), "dual-receiver-while-off": ({"dual.at": "b"}, ()),
    "dual-both-while-off": ({"dual.both": "1"}, ()),
    "roam-built-off-with-state": ({"roam.built": "0"}, ()),
    "roam-searches-unknown": ({"roam.searches": "?"}, ()), "roam-surveys-negative": ({"roam.surveys": "-1"}, ()),
    "roam-visits-empty": ({"roam.visits": ""}, ()),
    "roam-visiting-while-watching": ({"roam.state": "watch", "roam.visit": "2"}, ()),
    "aprs-built-off-and-active": ({"aprs.built": "0", "aprs.rf_active": "1"}, ()),
    "aprs-sent-unknown": ({"aprs.rf_sent": "?"}, ()), "aprs-failed-unknown": ({"aprs.rf_failed": "?"}, ()),
    "aprs-busy-unknown": ({"aprs.rf_busy": "?"}, ()),
    "hotspot-built-off-and-running": ({"hs.built": "0", "hs.running": "1"}, ()),
    "hotspot-built-off-with-state": ({"hs.built": "0"}, ()),
    "hotspot-built-unknown": ({"hs.built": "?"}, ()), "hotspot-built-one": ({"hs.built": "1"}, ()),
    "hotspot-starts-unknown": ({"hs.starts": "?"}, ()), "hotspot-stops-unknown": ({"hs.stops": "?"}, ()),
    "hotspot-attempts-unknown": ({"hs.enter_attempts": "?"}, ()),
    "hotspot-transmitting-while-stopped": ({"hs.transmitting": "1"}, ()),
    "hotspot-receiving-while-stopped": ({"hs.receiving": "1"}, ()),
    "filter-word-unreadable": ({"board.p25_rx_word": "?"}, ()),
}
P25_INCOHERENT = {
    "p25-built-off-and-on": ({"p25.built": "0"}, ()), "p25-without-built": ({}, ("p25.built",)),
    "p25-counter-unknown": ({"p25.tx_calls": "?"}, ()), "p25-transmitting-while-idle": ({"p25.tx": "2"}, ()),
    "trunk-state-unknown": ({"p25t.state": "?"}, ()), "trunk-built-off-with-state": ({"p25t.built": "0"}, ()),
    "trunk-built-unknown": ({"p25t.built": "?"}, ()),
}


@pytest.mark.parametrize("mode, case", [(m, c) for m in MODES for c in INCOHERENT] +
                         [("p25", c) for c in P25_INCOHERENT])
def test_incoherent_evidence_is_never_judged_and_the_next_coherent_run_is(mode, case):
    change, gone = {**INCOHERENT, **P25_INCOHERENT}[case]
    state, word = MODES[mode]
    r = Spy(**state)
    rest = dict(r.s)
    r.s.update(change)
    drop(r, *gone)
    r.chip_reg = unread
    with pytest.raises(Skipped):
        observe(r)
    del r.chip_reg
    r.s = rest
    assert observe(r) == (mode, word)


@pytest.mark.parametrize("mode", MODES)
@pytest.mark.parametrize("state", [
    {"msearch": "found", "msearch.mode": "nxdn9600"}, {"msearch": "none"},
    {"dual.b": "-", "dual.sel": "-", "dual.at": "-", "dual.both": "0"},
    {"roam.state": "locked"}, {"roam.searches": "4294967295"}, {"hs.transmitting": "0", "hs.receiving": "0"},
    {"hostlink": "tnc", "hs.starts": "3", "hs.stops": "3"},
], ids=lambda d: "-".join(x for kv in d.items() for x in kv))
def test_coherent_status_in_the_formatters_words_is_judged(mode, state):
    base, word = MODES[mode]
    assert observe(Spy(**base, **state)) == (mode, word)


# ── a status that cannot be read is inconclusive, never a verdict ───────────────────────────────────────────────────

LOST = {"refused": lambda: module.DebugLinkError("refused", status=D.ST_REFUSED),
        "busy": lambda: module.DebugLinkError("busy", status=D.ST_BUSY),
        "unsupported": lambda: module.DebugLinkError("bad argument", status=D.ST_BAD_ARG),
        "unavailable": lambda: module.DebugLinkError("unavailable", status=D.ST_UNAVAILABLE),
        "no-answer": lambda: module.DebugLinkError("no answer"),
        "port-gone": lambda: OSError("device disconnected"),
        "short-reply": lambda: struct.error("unpack requires a buffer")}


class Failing(Spy):
    """One read fails: a view section, "features", "diag" or "register", from its nth request on"""

    def __init__(self, what, error, nth=1, **state):
        super().__init__(**state)
        self.what, self.error, self.nth, self.hits = what, error, nth, 0

    def _fail(self, what):
        if what == self.what:
            self.hits += 1
            if self.hits >= self.nth:
                raise self.error()

    def view(self, sections=None):
        for s in sections or ():
            self._fail(s)
        return super().view(sections)

    def version(self, fresh=False):
        self._fail("version")
        return super().version(fresh)

    def chip_reg(self, chip, reg):
        self._fail("register")
        return super().chip_reg(chip, reg)


P25 = {"mode": "p25", "p25.on": "1"}
READS = [("core", 4), ("features", 4), ("board", 4), ("p25", 4), ("version", 4), ("register", 2)]


@pytest.mark.parametrize("lost", LOST)
@pytest.mark.parametrize("what, nth", [(w, n) for w, count in READS for n in range(1, count + 1)])
def test_a_required_read_that_fails_in_any_sample_skips_as_state(what, nth, lost):
    r = Failing(what, LOST[lost], nth, **P25)
    with pytest.raises(Skipped, match=r"\[state\] .*could not be read"):
        observe(r)
    assert r.hits == nth                                    # the run stopped at that read
    again = Spy(**P25)                                      # the next run, with every read answered
    words, real = [], again.chip_reg
    again.chip_reg = lambda chip, reg: words.append(real(chip, reg)) or words[-1]
    assert observe(again) == ("p25", 0x3028)
    assert words == [0x3028, 0x3028]


@pytest.mark.parametrize("lost", [k for k in LOST if k != "unsupported"])
@pytest.mark.parametrize("section", ["scan", "roam", "aprs", "hotspot", "p25_trunk"])
def test_an_optional_section_that_fails_other_than_unsupported_skips(section, lost):
    with pytest.raises(Skipped, match=r"\[state\] .*could not be read"):
        observe(Failing(section, LOST[lost], **P25))


@pytest.mark.parametrize("section", ["scan", "roam", "aprs", "p25_trunk"])
def test_an_unsupported_optional_section_is_still_judged(section):
    assert observe(Failing(section, LOST["unsupported"], **P25)) == ("p25", 0x3028)


@pytest.mark.parametrize("lost", LOST)
def test_unreadable_diagnostics_skip_as_state(monkeypatch, lost):
    def lines(radio):
        raise LOST[lost]()
    monkeypatch.setattr(module, "diag_lines", lines)
    with pytest.raises(Skipped, match=r"\[state\] .*diagnostics"):
        observe(Spy())


def test_empty_diagnostics_skip_as_state(monkeypatch):
    monkeypatch.setattr(module, "diag_lines", lambda radio: [])
    with pytest.raises(Skipped, match=r"\[state\]"):
        observe(Spy())


@pytest.mark.parametrize("state, built, why", [
    ({}, {""}, "feature list is missing"),
    ({"truncated": "1", "board.p25_rx_word": None}, {"P25"}, "board view was cut"),
])
def test_an_incomplete_reply_is_not_taken_for_an_older_build(state, built, why):
    r = Spy(**P25, **state)
    r.built = built
    if r.s["board.p25_rx_word"] is None:
        del r.s["board.p25_rx_word"]
    with pytest.raises(Skipped, match=rf"\[state\] .*{why}"):
        observe(r)


@pytest.mark.parametrize("word", [0x3048, 0x3028])
def test_a_p25_view_without_its_transmit_flag_skips(word):
    r = Spy(**P25)
    del r.s["p25.tx"]
    r.chip_reg = lambda chip, reg: word
    with pytest.raises(Skipped, match="not transmitting"):
        observe(r)


@pytest.mark.parametrize("phase", ["probe", "resume"])
def test_scan_off_beside_a_scan_phase_contradicts_itself(phase):
    for state in ({}, P25):
        r = Spy(scan_phase=phase, **state)
        r.chip_reg = lambda chip, reg: pytest.fail("the register was read")
        with pytest.raises(Skipped, match=r"\[state\]"):
            observe(r)


@pytest.mark.parametrize("gone", ["board.name", "board.variant_mismatch", "scan.built", "scan.led"])
@pytest.mark.parametrize("state", [{}, P25], ids=["dmr", "p25"])
def test_a_reply_without_what_every_build_sends_is_no_reply(state, gone):
    r = Spy(**state)
    del r.s[gone]
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read")
    with pytest.raises(Skipped, match=r"\[state\]"):
        observe(r)
    observe(Spy(**state))


@pytest.mark.parametrize("key,value", [("board.name", ""), ("board.variant_mismatch", "2"),
                                       ("board.variant_mismatch", ""), ("scan.built", "2"), ("scan.led", "on"),
                                       ("scan.led", "2")])
def test_a_board_or_scan_value_no_firmware_sends_skips(key, value):
    with pytest.raises(Skipped, match=r"\[state\]"):
        observe(Spy(**{key: value}))


@pytest.mark.parametrize("gone", [("p25.tx_calls",), ("p25.tx_syms",), ("p25.tx_calls", "p25.tx_syms"),
                                  ("p25.tx_calls", "p25.tx_failed")])
def test_a_counter_missing_ahead_of_one_present_is_not_a_cut_reply(gone):
    r = Spy(**P25)
    for k in gone:
        del r.s[k]
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read")
    with pytest.raises(Skipped, match="ahead of one it has"):
        observe(r)


@pytest.mark.parametrize("gone", [("p25.tx_failed",), ("p25.tx_syms", "p25.tx_failed"),
                                  ("p25.tx_calls", "p25.tx_syms", "p25.tx_failed")])
def test_counters_cut_from_the_end_are_still_judged(gone):
    r = Spy(**P25)
    for k in gone:
        del r.s[k]
    assert observe(r) == ("p25", 0x3028)


@pytest.mark.parametrize("lines,kind", [
    (["flash 1A2B3C cal factory rf A"], "no_hw"), (["flash 1A2B3C cal copy rf -"], "state"),
    (["flash 1A2B3C cal none"], "state"), (["flash 1A2B3C cal factory rf C"], "state"),
    (["flash 1A2B3C cal factory rf "], "state"), (["x rf B"], "state"), (["rf B"], "state"),
    (["flash 1A2B3C cal stored rf B"], "state"), (["flash 1A2B3C cal factory rf B extra"], "state"),
    (["flash 1A2B3 cal factory rf B"], "state"),
    (["flash 1A2B3C cal factory rf B", "flash 1A2B3C cal factory rf A"], "state"),
    (["flash 1A2B3C cal factory rf B", "x rf B"], "state"),
])
def test_the_rf_record_says_which_hardware_or_nothing(monkeypatch, lines, kind):
    monkeypatch.setattr(module, "diag_lines", lambda radio: ["summary"] + lines)
    r = Spy()
    r.chip_reg = lambda chip, reg: pytest.fail("the register was read")
    with pytest.raises(Skipped, match=rf"\[{kind}\]"):
        observe(r)


# ── the replies against each other: nothing is combined before it agrees ────────────────────────────────────────────
class Differs(Spy):
    """One section (or VERSION's feature list) says something else than the others"""

    def __init__(self, section=None, changed=None, built=None, **state):
        super().__init__(**state)
        self.section, self.changed, self.listed = section, changed or {}, built

    def view(self, sections=None):
        out = super().view(sections)
        return {**out, **self.changed} if self.section in (sections or ()) else out

    def version(self, fresh=False):
        out = super().version(fresh)
        return out if self.listed is None else {**out, "features": self.listed}


@pytest.mark.parametrize("section, changed", [
    ("scan", {"scan.built": "0"}), ("features", {"scan.built": "0"}), ("features", {"state": "tx"}),
    ("roam", {"scan": "zone"}), ("hotspot", {"mode": "dmr"}), ("p25", {"rx_hz": "1"}), ("p25_trunk", {"p25.tx": "1"}),
])
def test_two_replies_that_disagree_on_a_key_are_never_judged(section, changed):
    r = Differs(section, changed, **P25)
    r.chip_reg = unread
    with pytest.raises(Skipped, match=r"\[state\] .*in one reply"):
        observe(r)
    assert observe(Spy(**P25)) == ("p25", 0x3028)


@pytest.mark.parametrize("features", [
    "P25", "P25,SCAN,HOTSPOT,APRS", "P25,SCAN,APRS,DMR_ROAMING", "P25,HOTSPOT,APRS,DMR_ROAMING",
])
def test_a_feature_list_that_disagrees_with_the_sections_is_never_judged(features):
    r = Differs(built=features, **P25)
    r.chip_reg = unread
    with pytest.raises(Skipped, match=r"\[state\] .*contradicts itself"):
        observe(r)


def test_p25_trunking_listed_but_not_built_is_never_judged():
    r = Spy(**P25, **{"p25t.built": "0"})
    for k in ("p25t.on", "p25t.state"):
        del r.s[k]
    r.built = {"P25", "P25_TRUNK"}
    r.chip_reg = unread
    with pytest.raises(Skipped, match=r"\[state\] .*p25t.built"):
        observe(r)


def test_a_version_that_names_another_board_is_never_judged():
    for state in ({}, P25):
        r = Spy(**state)
        r.version_board = "Other"
        r.chip_reg = unread
        with pytest.raises(Skipped, match=r"\[state\] .*board"):
            observe(r)


def test_a_board_that_changes_during_the_measurement_never_passes():
    r = Spy()
    r.flip_after_reg = {"board.name": "Other"}
    with pytest.raises(Skipped, match="changed during"):
        observe(r)


def test_firmware_without_a_feature_list_still_judges_a_dmr_channel():
    r = Spy()
    r.built = {""}
    assert observe(r) == ("dmr", 0x3048)
