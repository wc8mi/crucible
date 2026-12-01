# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Frequency check's bench sweep (radio-features.md 6.3): the slope of the receive carrier samples, receive only.

A person parks the radio on a DMR channel with traffic (a hotspot, or a busy repeater); the traffic may come and go.
This test never transmits and needs no --allow-rf. It moves Freq trim of that channel's band so the radio listens
0, +-500, +-250 and +-1000 Hz off where it was (the signs alternate early, so a run cut short still has both sides),
and at each step reads the debug link's `rxcarrier.*` (CONFIG_RX_CARRIER_DIAG) until it has STEP_BURSTS bursts, up
to STEP_CAP_S. A step that runs out of time is recorded short and the run goes on. The station stays put, so the
station-minus-radio offset at a step is the first step's minus the trim's Hz.

Each burst is classified against the source's limit (`rxcarrier.limit`, where the modem's input saturates): clean,
low or high extreme at the limit, or both. Only clean bursts give a midpoint; with one extreme at the limit the
other ("free edge") still moves with the offset. The test fits, over the steps with enough of each:

- the clean midpoint against the offset: the slope as board_t.rx_carrier_cal's mhz_per_count (signed: Hz of offset
  per count, x 1000), its R^2 and largest residual, and the sign
- the free high and low edges against the offset: the same slope where the midpoint is clipped (the input level is
  too high for the frequency check; lower the AF level into the modem). Each edge is free on one side only (the
  high extreme is free while the station sits below), so each alone needs only two offsets, and the joint fit
  (joint_fit) takes both with one shared slope and an intercept each: the slope, R^2 within the edges, the midpoint
  at 0 Hz and how many dB the AF level must come down for clean bursts (headroom_db)
- settling: after each trim change, how long until the clean midpoint stays within SETTLE_HZ of the step's median
- a flat response (is_flat): the receiver absorbs the offset (the FD6818's AFC)

The midpoint and joint fits need at least FIT_MIN_OFFSETS distinct offsets with both signs.

On a radio whose receiver is an FD6818 (the support info's hw.rf), the test also reads the chip's AFC state through
the debug link's CHIP_REG at each step: 0x0C bit 8 (afc_rail, set while the AFC sits at the end of its range) and
0x73 (bit 4 afc_disable, bits 13:11 the range). The chip has no register holding the AFC's correction itself, so
afc_rail is the one sign of it: a flat midpoint with afc_rail clear is the AFC absorbing the offset. With
RFOUNDRY_FREQ_CHECK_AFC=off the test sets afc_disable for the sweep (a RAM write; the radio writes 0x73 only at
start-up) and puts the original word back however it ends, as the trims (afc_restored). Receive only either way.

RFOUNDRY_FREQ_CHECK_FD_REG lowers the FD6818's receive AF level for the sweep without a new image, through the same
CHIP_REG RAM writes: `REG[HI:LO]=VALUE` or `REG=VALUE` items, comma separated, on FD_AF_REGS only (registers the
radio writes at start-up at most, so a write holds through the sweep). Each register goes back to the word read
before, however the test ends (fd_regs_restored). The joint slope scales with the level: against a run without the
write, 20 log10(slope ratio) is the change in dB. For example `RFOUNDRY_FREQ_CHECK_FD_REG='0x48[3:0]-=2'`.

RFOUNDRY_FREQ_CHECK_LEVELS runs the level test instead of the sweep: the trim stays put, the AFC goes off, and the AF
level alternates between two settings in blocks of LEVEL_S (A B B A, so a steady drift cancels), each restored after
its block. A carrier offset scales with the AF level, so its midpoint over span stays put; a fixed offset after the AF
gain keeps its counts. The test reports which (level_verdict). `default` takes 0x48[3:0] -2 against -3 and, if the
-3 blocks lose sync (few bursts against the block before), -1 against -2; or give `A;B` (A the higher level):

    RFOUNDRY_FREQ_CHECK_LEVELS=default python3 -m pytest tests/hil/test_freq_check_sweep.py --manual -s

RFOUNDRY_FREQ_CHECK_AFC=abba splits the zero (run 8): the AF level at the measuring set-up's (AFC_LEVEL, or
RFOUNDRY_FREQ_CHECK_FD_REG), held for the whole run. First a precheck with the AFC on: the trim at 0 and +-AFC_PRE_HZ;
the step medians must be flat (is_flat), so the AFC takes the whole offset. Then, at the trim as it was, blocks of
LEVEL_S with the AFC on and off, A B B A. With the AFC on, the carrier error is about 0, so that midpoint is the fixed
part: the zero. Off minus on is the carrier, in Hz through RFOUNDRY_FREQ_CHECK_MHZ_PER_COUNT (default AFC_MHZ_PER_COUNT).
The A A and B B differences show the drift over the run:

    RFOUNDRY_FREQ_CHECK_AFC=abba python3 -m pytest tests/hil/test_freq_check_sweep.py --manual -s

Both bands' Freq trims are read before anything changes and put back exactly as they were when the test ends for
any reason: success, failure, skip or Ctrl-C (trims_restored). The restored values are printed and read back. Run it
with -s to see the report:

    python3 -m pytest tests/hil/test_freq_check_sweep.py --manual -s

The fits of a saved record (RFOUNDRY_HIL_OUT) again, without a radio:

    python3 tests/hil/test_freq_check_sweep.py record.json
"""
import contextlib
import json
import math
import os
import re
import statistics
import sys
import time

import pytest

from rfoundry_hil import skip

STEPS_HZ = (0, 500, -500, 250, -250, 1000, -1000, 0)     # signs alternate early: a short run has both sides
STEP_S = 6.0            # reading time at each step at least (a DMR burst every 30 or 60 ms)
STEP_BURSTS = 30        # ... and until this many bursts after settling (any class)
STEP_CAP_S = 240.0      # ... or this long: traffic comes and goes; a step short of bursts is recorded, not fatal
PROGRESS_S = 5.0        # "waiting for traffic" this often
POLL_S = 0.05
SETTLE_S = 0.5          # the first half second of a step is the retune: reported as settling, not fitted
SETTLE_HZ = 50          # settled: within this of the step's final median (through the fitted slope)
MIN_SAMPLES = 8         # per step and kind (clean midpoints, a free edge), or the step is left out of that fit
FIT_MIN_OFFSETS = 4     # distinct offsets the midpoint and joint fits need, with both signs
EDGE_MIN_OFFSETS = 2    # ... and one free edge alone (it is free on one side of zero only)
CLIP_MARGIN = 16        # an extreme within this of the limit is at it (core/radio/freq_check.h FREQ_CHECK_CLIP_MARGIN)
LIMIT_BEFORE_KEY = 1216  # images before rxcarrier.limit: the HR_C7000's PHASE_OUT limit (hrc7000_dmr.c)
FLAT_COUNTS_PER_KHZ = 2.0
MEDIAN_R2 = 0.9         # the clean midpoint's step medians: a straight line at least this good
FLAT_R2 = 0.8           # step medians under this don't follow the offset at all: flat, whatever the fitted slope
TRIM_LIMIT_PPB = 10000
TRIM_KEYS = ("ref_trim", "ref_trim_vhf")
FD_CHIP = 0             # CHIP_REG's chip 0: the board's main RF chip
FD_REG_STATUS = 0x0C    # bit 8 afc_rail, bit 9 PLL locked (read only)
FD_REG_AFC = 0x73       # bit 4 afc_disable, bits 13:11 afc_range
AFC_RAIL = 1 << 8
AFC_DISABLE = 1 << 4
AFC_RANGE_HZ = (2200, 1500, 1100, 750, 550, 375, 275, 188)     # afc_range 0-7, narrowband (x2 wideband)
AFC_PROBE_S = 1.0       # afc_rail read this often during a step
# The FD6818's receive AF registers RFOUNDRY_FREQ_CHECK_FD_REG may write: none is rewritten after start-up, so a write
# holds through the sweep. The FD6818 guide: receive block diagram (18)-(22) and the register summary
# The guide's power-on words don't match the radio's (0x23 reads 0x8410, the guide says 0x8F8F), so a relative edit
# (`-=`) is safer than a value. 0x48 is not in the guide: on the BK4819 class of chips it is the AF output gain, and
# the stock firmware ORs a stored volume (1-15) into its bits 3:0 for air band (hardware-dm32.md 8.7); set-up A writes
# it only at mode entry (DMR 0xBBBF), never at a retune, so a write holds through a sweep on one channel
FD_AF_REGS = {
    0x23: "dac_vgain [3:0] per the guide; bench 5: 0 -> 13 moved the DMR level -0.5 dB, so not in the DMR path",
    0x48: "AF output gain (BK4819 class: [11:10] gain 1, [9:4] gain 2, [3:0] DAC gain, 15 max); not in the guide",
    0x53: "audio_rx_gain_sh [15:13] 0 to -42 dB in 6 dB steps, audio_rx_gain [9:5] 1 dB steps (digital volume)",
}
SETTING_GAP_S = 0.06    # the radio request rate limit

# The level run (RFOUNDRY_FREQ_CHECK_LEVELS): two AF levels at the one trim, so the midpoint's part that scales with the
# level (the carrier offset) and the part that doesn't (a fixed offset after the AF gain) separate
LEVEL_S = 60.0          # each block reads at least this long ...
LEVEL_BURSTS = 30       # ... and until this many bursts after settling, up to STEP_CAP_S
LEVEL_ORDER = (0, 1, 1, 0)      # A B B A: a steady drift cancels between the two levels
LEVEL_LOST = 0.25       # a lower-level block short of bursts at under this share of the block before's rate: no sync
LEVEL_PAIRS = (("0x48[3:0]-=2", "0x48[3:0]-=3"), ("0x48[3:0]-=1", "0x48[3:0]-=2"))   # the default, its fallback

# The AFC run (RFOUNDRY_FREQ_CHECK_AFC=abba): the zero from the AFC-on midpoint, at the measuring set-up's level
AFC_LEVEL = "0x48[3:0]-=2"      # the FD6818 measuring set-up's AF cut (bench 6a)
AFC_PRE_HZ = 500        # the precheck's trim steps, inside the AFC's range at any afc_range
AFC_PRE_STEPS = (0, AFC_PRE_HZ, -AFC_PRE_HZ, 0)
AFC_ORDER = (True, False, False, True)  # AFC on, off, off, on
AFC_MHZ_PER_COUNT = 3205        # bench 6a: 312 counts a kHz


def band_key(hz):
    """The setting that trims hz: VHF below 300 MHz (radio/ref_trim.h REF_TRIM_VHF_TOP_HZ)."""
    return "ref_trim_vhf" if hz < 300_000_000 else "ref_trim"


def read_trims(link):
    """Both bands' Freq trims in ppb as the storage view gives them; a band the radio doesn't trim is left out."""
    v = link.view(["storage"])
    return {k: int(v[k]) for k in TRIM_KEYS if v.get(k) not in (None, "-")}


def _put_back(link, saved, report):
    """Set every saved trim back and read them again. Never raises: returns the read-back values ({} if unreadable)."""
    for key, ppb in saved.items():
        try:
            link.setting(key, ppb)
        except Exception as e:      # keep going: the other band still goes back
            report(f"Freq trim NOT RESTORED: {key} could not be set ({e}). Set it to {ppb} ppb by hand.")
        time.sleep(SETTING_GAP_S)
    try:
        now = read_trims(link)
    except Exception as e:
        report(f"Freq trim restore not checked: the radio didn't answer ({e}). It should be {saved}.")
        return {}
    for key, ppb in saved.items():
        if now.get(key) == ppb:
            report(f"Freq trim restored: {key} {ppb} ppb")
        else:
            report(f"Freq trim NOT RESTORED: {key} is {now.get(key)}, was {ppb} ppb. Set it by hand.")
    return now


@contextlib.contextmanager
def trims_restored(link, report=print):
    """Save both bands' trims, and put them back however the block ends (an exception, a skip, Ctrl-C).

    On an exception the original goes on up after the restore, which never raises over it. On a clean exit a
    restore that didn't read back the saved values fails the test."""
    saved = read_trims(link)
    report(f"Freq trim saved: {', '.join(f'{k} {v} ppb' for k, v in saved.items()) or 'none'}")
    try:
        yield saved
    except BaseException:
        _put_back(link, saved, report)
        raise
    now = _put_back(link, saved, report)
    assert now == saved, f"Freq trim not restored: read back {now}, saved {saved}"


def has_fd6818(link):
    """The radio's RF chip is an FD6818 (support info hw.rf, hw.rf.2 ...): CHIP_REG chip 0 has the AFC registers."""
    try:
        info = link.support()
    except Exception:
        return False
    return any(k.startswith("hw.rf") and "FD6818" in v for k, v in info.items())


def afc_word(v):
    """0x73 in words: 'on, ~550 Hz' or 'off'."""
    return "off" if v & AFC_DISABLE else f"on, ~{AFC_RANGE_HZ[(v >> 11) & 7]} Hz (narrowband)"


@contextlib.contextmanager
def afc_restored(link, disable, report=print):
    """Read 0x73; with disable, set afc_disable for the block. The original goes back however the block ends."""
    orig = link.chip_reg(FD_CHIP, FD_REG_AFC)
    report(f"FD6818 AFC 0x73 = 0x{orig:04X}: {afc_word(orig)}")
    if not disable or orig & AFC_DISABLE:
        yield orig
        return
    got = link.chip_reg(FD_CHIP, FD_REG_AFC, orig | AFC_DISABLE)
    report(f"FD6818 AFC off for the sweep: 0x73 = 0x{got:04X}")
    try:
        yield orig
    finally:
        try:
            back = link.chip_reg(FD_CHIP, FD_REG_AFC, orig)
        except Exception as e:
            report(f"FD6818 AFC NOT RESTORED ({e}): write 0x73 = 0x{orig:04X}, or restart the radio")
        else:
            report(f"FD6818 AFC restored: 0x73 = 0x{back:04X}" if back == orig else
                   f"FD6818 AFC NOT RESTORED: 0x73 reads 0x{back:04X}, was 0x{orig:04X}; restart the radio")


def classify(low, high, limit):
    """A burst against the source's limit: 'clean', 'low' or 'high' (that extreme at the limit), or 'both'."""
    lo, hi = low <= -limit + CLIP_MARGIN, high >= limit - 1 - CLIP_MARGIN
    return "both" if lo and hi else "low" if lo else "high" if hi else "clean"


def read_samples(link, min_s=STEP_S, bursts=STEP_BURSTS, cap_s=STEP_CAP_S, probe=None, report=print):
    """Phase-extrema bursts for at least min_s, then until `bursts` of them came after SETTLE_S, or cap_s: a list of
    (t from the start, low, high, limit). probe(), if given, runs every AFC_PROBE_S; its results come back as a
    second list. Prints "waiting for traffic" every PROGRESS_S once min_s has passed."""
    out, last, t0 = [], None, time.monotonic()
    probes, next_probe, next_report = [], 0.0, min_s
    while True:
        now = time.monotonic() - t0
        settled = sum(1 for s in out if s[0] >= SETTLE_S)
        if now >= cap_s or (now >= min_s and settled >= bursts):
            break
        if now >= next_report:
            report(f"    waiting for traffic: {settled}/{bursts} bursts ({now:.0f} of {cap_s:.0f} s)")
            next_report += PROGRESS_S
        if probe is not None and now >= next_probe:
            probes.append(probe())
            next_probe += AFC_PROBE_S
        v = link.view(["air"])
        now = time.monotonic() - t0
        if v.get("rxcarrier.valid") == "1" and v.get("rxcarrier.source") == "phase-extrema":
            low, high, age = int(v["rxcarrier.low"]), int(v["rxcarrier.high"]), int(v["rxcarrier.age_us"])
            limit = int(v.get("rxcarrier.limit") or 0) or LIMIT_BEFORE_KEY
            burst_t = now - age / 1e6
            if last is None or abs(burst_t - last) > 0.005:     # the same burst read twice is one sample
                out.append((burst_t, low, high, limit))
                last = burst_t
        time.sleep(POLL_S)
    return (out, probes) if probe is not None else out

def fit(xs, ys):
    """Least squares y = a + b x: (a, b, r2, residuals)."""
    mx, my = statistics.fmean(xs), statistics.fmean(ys)
    sxx = sum((x - mx) ** 2 for x in xs)
    b = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx
    a = my - b * mx
    res = [y - (a + b * x) for x, y in zip(xs, ys)]
    syy = sum((y - my) ** 2 for y in ys)
    r2 = 1 - sum(r * r for r in res) / syy if syy else 0.0
    return a, b, r2, res


def is_flat(counts_per_khz, r2):
    """The samples don't measure the offset: too little slope, or no line through them (a slope fitted to noise)."""
    return abs(counts_per_khz) < FLAT_COUNTS_PER_KHZ or r2 < FLAT_R2


def json_path(out, now_s):
    """Where RFOUNDRY_HIL_OUT puts the sweep's record: a .json name is the file, else a directory (made if missing)."""
    if out.endswith(".json"):
        parent = os.path.dirname(out)
        if parent:
            os.makedirs(parent, exist_ok=True)
        return out
    os.makedirs(out, exist_ok=True)
    return os.path.join(out, f"freq_check_sweep_{int(now_s)}.json")


def settle_time(samples, final, tol_counts):
    """Seconds from the step's start until every later (t, value) is within tol_counts of final; None if never."""
    for i, (t, _) in enumerate(samples):
        if all(abs(m - final) <= tol_counts for _, m in samples[i:]):
            return max(t, 0.0)
    return None


def enough_offsets(offsets):
    """A fit's offsets: at least FIT_MIN_OFFSETS distinct, some above and some below zero."""
    d = {round(o) for o in offsets}
    return len(d) >= FIT_MIN_OFFSETS and any(o > 0 for o in d) and any(o < 0 for o in d)


JOINT_EDGES = (("high", ("clean", "low"), 2), ("low", ("clean", "high"), 1))    # edge, classes it is free in, index


def joint_fit(steps):
    """The free high and low edges with one shared slope and an intercept each, y = a_edge + b x, over each step's
    median free value per edge (MIN_SAMPLES of them; a step with both kinds gives both). Medians, because a step can
    hold both edge states and a few bursts at the limit's edge. None without a point on each edge, FIT_MIN_OFFSETS
    offsets of both signs among the points, and two offsets on one edge. Else {'b', 'a_high', 'a_low', 'r2' (within
    the edges: about each edge's own mean), 'res', 'points' [(edge, offset, median, n)], 'offsets', 'mid' (the
    midpoint at 0 Hz, counts), 'mid_hz' (mid / b: the offset the estimator would read)}."""
    pts = []
    for st in steps:
        for edge, ok, i in JOINT_EDGES:
            v = [s[i] for s in st["samples"] if s[0] >= SETTLE_S and classify(s[1], s[2], s[3]) in ok]
            if len(v) >= MIN_SAMPLES:
                pts.append((edge, st["offset_hz"], statistics.median(v), len(v)))
    by = {e: [(x, y) for k, x, y, _ in pts if k == e] for e, _, _ in JOINT_EDGES}
    if not all(by.values()) or not enough_offsets([p[1] for p in pts]):
        return None
    mean = {e: (statistics.fmean(x for x, _ in v), statistics.fmean(y for _, y in v)) for e, v in by.items()}
    sxx = sum((x - mean[e][0]) ** 2 for e, v in by.items() for x, _ in v)
    if sxx == 0:
        return None
    b = sum((x - mean[e][0]) * (y - mean[e][1]) for e, v in by.items() for x, y in v) / sxx
    a = {e: my - b * mx for e, (mx, my) in mean.items()}
    res = [y - (a[e] + b * x) for e, x, y, _ in pts]
    syy = sum((y - mean[e][1]) ** 2 for e, _, y, _ in pts)
    mid = (a["high"] + a["low"]) / 2
    return {"b": b, "a_high": a["high"], "a_low": a["low"], "r2": 1 - sum(r * r for r in res) / syy if syy else 0.0,
            "res": res, "points": pts, "offsets": sorted({round(p[1]) for p in pts}), "mid": mid,
            "mid_hz": mid / b if b else float("nan")}


def headroom_db(j, limit, offset_hz):
    """From a joint fit: the dB the AF level must come down for clean bursts out to +-offset_hz (0 or less: clean
    already). Both edges are taken to scale with the level about zero; a fixed DC part of the midpoint would not."""
    worst = max(j["a_high"] + abs(j["b"]) * offset_hz, abs(j["b"]) * offset_hz - j["a_low"])
    return 20 * math.log10(worst / (limit - 1 - CLIP_MARGIN))


def analyze(steps):
    """Fits over steps [{offset_hz, samples: [(t, low, high, limit)]}]: {'mid', 'high', 'low'} each None (too few
    steps) or {offset_hz list per step used, a, b, r2, res, n}; 'joint' (joint_fit); 'classes' per step."""
    kinds = {"mid": ("clean", lambda lo, hi: (lo + hi) / 2), "high": (("clean", "low"), lambda lo, hi: hi),
             "low": (("clean", "high"), lambda lo, hi: lo)}
    out = {"classes": []}
    for st in steps:
        c = {"clean": 0, "low": 0, "high": 0, "both": 0}
        for t, lo, hi, lim in st["samples"]:
            if t >= SETTLE_S:
                c[classify(lo, hi, lim)] += 1
        out["classes"].append(c)
    for name, (ok, val) in kinds.items():
        xs, ys, used = [], [], []
        for st in steps:
            pts = [val(lo, hi) for t, lo, hi, lim in st["samples"]
                   if t >= SETTLE_S and classify(lo, hi, lim) in ((ok,) if isinstance(ok, str) else ok)]
            if len(pts) >= MIN_SAMPLES:
                xs += [st["offset_hz"]] * len(pts)
                ys += pts
                used.append(st["offset_hz"])
        enough = enough_offsets(used) if name == "mid" else len({round(u) for u in used}) >= EDGE_MIN_OFFSETS
        if not enough or len(set(ys)) < 2:
            out[name] = None
            continue
        a, b, r2, res = fit(xs, ys)
        out[name] = {"offsets": sorted(set(round(u) for u in used)), "a": a, "b": b, "r2": r2, "res": res,
                     "n": len(ys)}
        if name == "mid":
            # The same steps by their medians: one burst's midpoint scatters 30-40 counts (6a), which alone holds a
            # per-burst R^2 near 0.85, so the straight-line test is on the step medians
            med = [(st["offset_hz"], statistics.median([v for x, v in zip(xs, ys) if x == st["offset_hz"]]))
                   for st in steps if st["offset_hz"] in used]
            ma, mb, mr2, mres = fit([x for x, _ in med], [y for _, y in med])
            out[name]["steps"] = {"a": ma, "b": mb, "r2": mr2, "res": mres, "points": med}
    out["joint"] = joint_fit(steps)
    return out


def parse_fd_regs(text):
    """RFOUNDRY_FREQ_CHECK_FD_REG: `REG[HI:LO]=VALUE`, `REG[HI:LO]-=N` or `+=N` (relative to the field's live value),
    or `REG=VALUE`; comma separated, hex (0x) or decimal: [(reg, mask, lo, op, value)], op '=', '-' or '+'. Only
    FD_AF_REGS; ValueError otherwise."""
    out = []
    for item in filter(None, (x.strip() for x in text.split(","))):
        m = re.fullmatch(r"(0x[0-9a-fA-F]+|\d+)(?:\[(\d+):(\d+)\])?([-+]?)=(0x[0-9a-fA-F]+|\d+)", item)
        if not m:
            raise ValueError(f"{item!r}: write REG=VALUE, REG[HI:LO]=VALUE or REG[HI:LO]-=N")
        reg, op, val = int(m[1], 0), m[4] or "=", int(m[5], 0)
        hi, lo = (int(m[2]), int(m[3])) if m[2] is not None else (15, 0)
        if reg not in FD_AF_REGS:
            raise ValueError(f"0x{reg:02X}: only the receive AF registers {', '.join(f'0x{r:02X}' for r in FD_AF_REGS)}")
        if not 15 >= hi >= lo >= 0 or val >> (hi - lo + 1):
            raise ValueError(f"{item!r}: bits {hi}:{lo} can't hold {val}")
        out.append((reg, ((1 << (hi - lo + 1)) - 1) << lo, lo, op, val))
    return out


def parse_levels(text):
    """RFOUNDRY_FREQ_CHECK_LEVELS: 'default' (LEVEL_PAIRS: -2 against -3 on 0x48, -1 against -2 if -3 loses sync), or
    'A;B' with A and B parse_fd_regs items, A the higher level. A list of pairs to try in order."""
    if text.strip() == "default":
        return LEVEL_PAIRS
    parts = [x.strip() for x in text.split(";")]
    if len(parts) != 2 or not all(parts):
        raise ValueError(f"{text!r}: write 'default' or two levels 'A;B', e.g. '0x48[3:0]-=2;0x48[3:0]-=3'")
    for x in parts:
        if not parse_fd_regs(x):
            raise ValueError(f"{x!r}: no register edit")
    return (tuple(parts),)


@contextlib.contextmanager
def fd_regs_restored(link, writes, report=print):
    """Apply parse_fd_regs' edits to the FD6818 through CHIP_REG for the block (a relative edit that leaves the
    field's range raises ValueError, after putting back what was already written). Every register goes back to the word
    read before, however the block ends; one the radio rewrote meanwhile is reported. Yields {'0xRR': [before,
    during]}."""
    done = {}       # reg: [the word before, the word read back after the write]
    try:
        for reg, mask, lo, op, val in writes:
            if reg not in done:
                orig = link.chip_reg(FD_CHIP, reg)
                done[reg] = [orig, orig]
            field = (done[reg][1] & mask) >> lo
            new = val if op == "=" else field - val if op == "-" else field + val
            if not 0 <= new <= mask >> lo:
                raise ValueError(f"FD6818 0x{reg:02X}: field {field} {op}= {val} leaves 0..{mask >> lo}")
            got = link.chip_reg(FD_CHIP, reg, (done[reg][1] & ~mask) | (new << lo))
            done[reg][1] = got
            report(f"FD6818 0x{reg:02X} = 0x{done[reg][0]:04X} -> 0x{got:04X} for the sweep: {FD_AF_REGS[reg]}")
        yield {f"0x{r:02X}": list(v) for r, v in done.items()}
    finally:
        for reg, (orig, during) in reversed(list(done.items())):
            try:
                now = link.chip_reg(FD_CHIP, reg)
                if now != during:
                    report(f"FD6818 0x{reg:02X} read 0x{now:04X} at the end, not 0x{during:04X}: the radio rewrote it "
                           "during the sweep")
                back = link.chip_reg(FD_CHIP, reg, orig)
            except Exception as e:
                report(f"FD6818 0x{reg:02X} NOT RESTORED ({e}): write 0x{orig:04X}, or restart the radio")
            else:
                report(f"FD6818 0x{reg:02X} restored: 0x{back:04X}" if back == orig else
                       f"FD6818 0x{reg:02X} NOT RESTORED: reads 0x{back:04X}, was 0x{orig:04X}; restart the radio")


def report_edges(res, steps, report=print):
    """Print the clipping verdict and the free-edge fits (per edge, then joint): {'high', 'low', 'joint'} in
    counts/kHz for the record."""
    limit = next((s[3] for st in steps for s in st["samples"]), LIMIT_BEFORE_KEY)
    both = sum(c["both"] for c in res["classes"])
    total = sum(sum(c.values()) for c in res["classes"])
    if total and both + sum(c["low"] + c["high"] for c in res["classes"]) > total / 2:
        report(f"CLIPPED: most bursts have an extreme at the limit (+-{limit}): the AF level into the modem is too high "
               "for the frequency check. The free-edge fits below still show whether the receiver follows the offset.")
    edges = {}
    for name in ("high", "low"):
        f = res[name]
        if f is None:
            report(f"Free {name} edge: too few steps")
            continue
        edges[name] = f["b"] * 1000
        report(f"Free {name} edge: {f['a']:.1f} + {f['b'] * 1000:.3f} counts/kHz x (station - radio), R^2 {f['r2']:.4f}, "
               f"offsets {f['offsets']}")
    j = res["joint"]
    if j is None:
        report(f"Joint free edges: too few steps (a point on each edge, {FIT_MIN_OFFSETS} offsets of both signs)")
        return edges
    edges["joint"] = j["b"] * 1000
    reach = max(abs(st["offset_hz"]) for st in steps)
    d0, dr = headroom_db(j, limit, 0), headroom_db(j, limit, reach)
    report(f"Joint free edges: high {j['a_high']:.1f}, low {j['a_low']:.1f}, + {j['b'] * 1000:.3f} counts/kHz x "
           f"(station - radio), R^2 within the edges {j['r2']:.4f}, {len(j['points'])} step medians, "
           f"offsets {j['offsets']}")
    report(f"  midpoint at 0 Hz {j['mid']:.1f} counts ({j['mid_hz']:+.0f} Hz at this slope), span "
           f"{j['a_high'] - j['a_low']:.0f} counts")
    report(f"  AF level for clean bursts: {'clean already' if d0 <= 0 else f'{d0:.1f} dB lower'} at 0 Hz, "
           f"{'clean already' if dr <= 0 else f'{dr:.1f} dB lower'} out to +-{reach:.0f} Hz")
    return edges

def level_stats(samples):
    """A level block's (or blocks') bursts after settling: {'n', 'clean', 'mid', 'span', 'sem'}; mid, span and sem
    (the midpoint median's standard error, 1.25 sd / sqrt n) are None without two clean bursts."""
    pts = [(lo, hi) for t, lo, hi, lim in samples if t >= SETTLE_S and classify(lo, hi, lim) == "clean"]
    n = sum(1 for s in samples if s[0] >= SETTLE_S)
    if len(pts) < 2:
        return {"n": n, "clean": len(pts), "mid": None, "span": None, "sem": None}
    mids = [(lo + hi) / 2 for lo, hi in pts]
    return {"n": n, "clean": len(pts), "mid": statistics.median(mids),
            "span": statistics.median([hi - lo for lo, hi in pts]),
            "sem": 1.2533 * statistics.stdev(mids) / math.sqrt(len(mids))}


def level_verdict(a, b):
    """Two levels' level_stats, a the higher level. The midpoint is taken as fixed + r x span: a carrier offset
    scales with the level (midpoint over span stays put), a fixed offset after the AF gain doesn't (the midpoint stays
    put). {'fixed', 'carrier' (both counts, at level a), 'share' (the carrier's share of a's midpoint change: 1 all
    carrier, 0 all fixed), 'share_sd', 'verdict'}, or None when a level has no clean midpoint or the spans are equal."""
    if a["mid"] is None or b["mid"] is None or a["span"] == b["span"]:
        return None
    r = (b["mid"] - a["mid"]) / (b["span"] - a["span"])
    fixed = a["mid"] - r * a["span"]
    expect = a["mid"] * (b["span"] / a["span"] - 1)     # the change if all of a's midpoint were carrier
    sd = math.hypot(a["sem"], b["sem"])
    if expect == 0 or abs(expect) < 3 * sd:
        verdict = (f"can't tell: an all-carrier midpoint would move {expect:+.1f} counts, under 3 x its "
                   f"{sd:.1f} count error; read longer or take levels further apart")
        share, share_sd = None, None
    else:
        share, share_sd = (b["mid"] - a["mid"]) / expect, sd / abs(expect)
        verdict = ("carrier offset: the midpoint scales with the level" if share - 2 * share_sd > 0.5 else
                   "fixed offset: the midpoint stays put as the level changes" if share + 2 * share_sd < 0.5 else
                   "mixed, or not enough bursts to say")
    return {"fixed": fixed, "carrier": a["mid"] - fixed, "share": share, "share_sd": share_sd, "verdict": verdict}


def report_levels(blocks, pair, report=print):
    """Each block, then each level pooled (A B B A) and level_verdict: (stats per level, verdict)."""
    for blk in blocks:
        st = level_stats(blk["samples"])
        report(f"  {blk['writes']:>14}: {st['n']:4d} bursts, {st['clean']:4d} clean"
               + (f", midpoint {st['mid']:7.1f} +- {st['sem']:.1f}, span {st['span']:6.0f}" if st["mid"] is not None
                  else ""))
    lv = [level_stats([s for blk in blocks if blk["writes"] == w for s in blk["samples"]]) for w in pair]
    for w, st in zip(pair, lv):
        if st["mid"] is None:
            report(f"Level {w}: no clean midpoint ({st['n']} bursts)")
        else:
            report(f"Level {w}: midpoint {st['mid']:.1f} +- {st['sem']:.1f} counts, span {st['span']:.0f}, "
                   f"midpoint / span {st['mid'] / st['span']:+.4f}, {st['clean']} of {st['n']} clean")
    v = level_verdict(*lv)
    if v is None:
        report("Midpoint against span: no verdict (a level without a clean midpoint, or the same span at both)")
        return lv, None
    report(f"Midpoint = fixed + carrier: at {pair[0]}, fixed {v['fixed']:+.1f} counts, carrier {v['carrier']:+.1f}")
    if v["share"] is not None:
        report(f"  carrier share of the change {v['share']:.2f} +- {v['share_sd']:.2f} (1 carrier, 0 fixed)")
    report(f"  {v['verdict']}")
    return lv, v


def _levels(link, pairs, report=print):
    """The level run at the radio's trim (AFC already off): each pair's A B B A blocks, each with its own
    fd_regs_restored. A lower-level block short of bursts at a fraction of the block before's rate is taken as lost
    sync, and the next pair (the fallback) starts over. Returns the record."""
    core = link.view(["core", "air"])
    if core.get("rxcarrier.built") != "1":
        skip("not_built", "built without CONFIG_RX_CARRIER_DIAG")
    if core.get("mode") != "dmr":
        skip("state", f"the radio is on a {core.get('mode')} channel: choose the DMR channel the station is on")
    hz = int(core["rx_hz"])
    report(f"\nFrequency check level run at {hz / 1e6:.5f} MHz, trim unchanged, AFC off. Keep the station "
           f"transmitting: each block reads {LEVEL_S:.0f} s and {LEVEL_BURSTS} bursts, up to {STEP_CAP_S:.0f} s.")
    input("Press Enter when the radio is receiving the station... ")
    record = {"mode": "levels", "hz": hz, "pairs_tried": [], "blocks": []}
    for pair in pairs:
        record["pairs_tried"].append(list(pair))
        blocks, lost, prev_rate = [], False, None
        for i in LEVEL_ORDER:
            w = pair[i]
            with fd_regs_restored(link, parse_fd_regs(w), report) as regs:
                t0 = time.monotonic()
                samples = read_samples(link, min_s=LEVEL_S, bursts=LEVEL_BURSTS, report=report)
                dur = time.monotonic() - t0
            n = sum(1 for s in samples if s[0] >= SETTLE_S)
            rate = n / max(dur - SETTLE_S, 1e-3)
            blk = {"writes": w, "level": i, "regs": regs, "duration_s": dur, "samples": samples}
            blocks.append(blk)
            record["blocks"].append(blk)
            st = level_stats(samples)
            report(f"  {w}: {n} bursts in {dur:.0f} s ({rate:.1f}/s), {st['clean']} clean"
                   + (f", midpoint {st['mid']:.1f}, span {st['span']:.0f}" if st["mid"] is not None else ""))
            if prev_rate is None and n < LEVEL_BURSTS:
                report(f"  {w}: no steady bursts in the first block, the higher level: lost sync there, or the station "
                       "was quiet (if so, run again)")
                lost = True
                break
            if i == 1 and n < LEVEL_BURSTS and rate < LEVEL_LOST * prev_rate:
                report(f"  {w} lost sync: {rate:.1f} bursts/s against {prev_rate:.1f}/s at {pair[0]} (if the station "
                       "went quiet instead, run again)")
                lost = True
                break
            prev_rate = rate
        if lost:
            continue
        lv, v = report_levels(blocks, pair, report)
        record.update({"pair": list(pair), "levels": lv, "verdict": v})
        return record
    report("Every pair lost sync at its lower level: no verdict")
    record.update({"pair": None, "levels": None, "verdict": None})
    return record


@contextlib.contextmanager
def afc_kept(link, report=print):
    """Read 0x73 and put it back however the block ends, whatever the block switched (afc_set)."""
    orig = link.chip_reg(FD_CHIP, FD_REG_AFC)
    report(f"FD6818 AFC 0x73 = 0x{orig:04X}: {afc_word(orig)}")
    try:
        yield orig
    finally:
        try:
            back = link.chip_reg(FD_CHIP, FD_REG_AFC, orig)
        except Exception as e:
            report(f"FD6818 AFC NOT RESTORED ({e}): write 0x73 = 0x{orig:04X}, or restart the radio")
        else:
            report(f"FD6818 AFC restored: 0x73 = 0x{back:04X}" if back == orig else
                   f"FD6818 AFC NOT RESTORED: 0x73 reads 0x{back:04X}, was 0x{orig:04X}; restart the radio")


def afc_set(link, orig, on):
    """The AFC on or off from the original word (its range kept): the word read back."""
    return link.chip_reg(FD_CHIP, FD_REG_AFC, (orig & ~AFC_DISABLE) if on else (orig | AFC_DISABLE))


def afc_verdict(blocks, mhz_per_count):
    """The A B B A blocks (each {'afc_on', 'samples'}): {'zero' (the AFC-on midpoint, counts), 'zero_q4', 'carrier'
    (off minus on, counts), 'carrier_hz', 'sd', 'drift_on', 'drift_off' (second block minus first, counts), 'on',
    'off'}, or None when either has no clean midpoint."""
    on = level_stats([x for b in blocks if b["afc_on"] for x in b["samples"]])
    off = level_stats([x for b in blocks if not b["afc_on"] for x in b["samples"]])
    if on["mid"] is None or off["mid"] is None:
        return None

    def drift(want):
        mids = [level_stats(b["samples"])["mid"] for b in blocks if b["afc_on"] == want]
        return mids[-1] - mids[0] if len(mids) >= 2 and None not in mids else None
    carrier = off["mid"] - on["mid"]
    return {"zero": on["mid"], "zero_q4": round(on["mid"] * 16), "carrier": carrier,
            "carrier_hz": carrier * mhz_per_count / 1000, "sd": math.hypot(on["sem"], off["sem"]),
            "drift_on": drift(True), "drift_off": drift(False), "on": on, "off": off}


def _afc_abba(link, saved, mhz_per_count, report=print):
    """The AFC run (AF level already set, AFC word kept by the caller): the precheck, then A B B A. The record."""
    core = link.view(["core", "air"])
    if core.get("rxcarrier.built") != "1":
        skip("not_built", "built without CONFIG_RX_CARRIER_DIAG")
    if core.get("mode") != "dmr":
        skip("state", f"the radio is on a {core.get('mode')} channel: choose the DMR channel the station is on")
    hz = int(core["rx_hz"])
    key = band_key(hz)
    if key not in saved:
        skip("not_built", "the radio has no Freq trim")
    before = saved[key]
    orig = link.chip_reg(FD_CHIP, FD_REG_AFC)
    report(f"\nFrequency check AFC run at {hz / 1e6:.5f} MHz ({key} {before} ppb). Keep the station transmitting: "
           f"a precheck with the AFC on at 0 and +-{AFC_PRE_HZ} Hz, then {len(AFC_ORDER)} blocks of {LEVEL_S:.0f} s.")
    input("Press Enter when the radio is receiving the station... ")
    record = {"mode": "afc", "hz": hz, "key": key, "trim_before": before, "afc_word": orig,
              "mhz_per_count": mhz_per_count, "precheck": [], "blocks": []}

    # Precheck: the AFC must take the whole offset, or its midpoint isn't the zero
    afc_set(link, orig, True)
    xs, ys = [], []
    for step_hz in AFC_PRE_STEPS:
        link.setting(key, before + round(step_hz * 1e9 / hz))
        time.sleep(SETTING_GAP_S)
        applied = int(link.view(["storage"])[key])
        offset = -(applied - before) * hz / 1e9
        samples = read_samples(link, report=report)
        st = level_stats(samples)
        record["precheck"].append({"step_hz": step_hz, "offset_hz": offset, "samples": samples})
        report(f"  AFC on, {step_hz:+5d} Hz: {st['n']} bursts, {st['clean']} clean"
               + (f", midpoint {st['mid']:.1f}" if st["mid"] is not None else ""))
        if st["clean"] >= MIN_SAMPLES:
            xs.append(offset / 1000)
            ys.append(st["mid"])
    link.setting(key, before)
    time.sleep(SETTING_GAP_S)
    if len(set(xs)) < 3:
        report("Precheck: too few steps with clean bursts to tell whether the AFC is flat")
        record.update({"flat": None, "verdict": None})
        return record
    a, b, r2, res = fit(xs, ys)
    flat = is_flat(b, r2)
    record.update({"flat": flat, "precheck_counts_per_khz": b, "precheck_r2": r2})
    report(f"Precheck: AFC on, {b:+.2f} counts/kHz, R^2 {r2:.3f}: "
           + ("flat, the AFC takes the offset" if flat else "NOT flat: the AFC leaves part of the offset, so its "
              "midpoint is not the zero; no verdict"))
    if not flat:
        record["verdict"] = None
        return record

    for on in AFC_ORDER:
        afc_set(link, orig, on)
        samples = read_samples(link, min_s=LEVEL_S, bursts=LEVEL_BURSTS, report=report)
        record["blocks"].append({"afc_on": on, "samples": samples})
        st = level_stats(samples)
        report(f"  AFC {'on ' if on else 'off'}: {st['n']} bursts, {st['clean']} clean"
               + (f", midpoint {st['mid']:.1f} +- {st['sem']:.1f}, span {st['span']:.0f}" if st["mid"] is not None
                  else ""))
    v = report_afc(record["blocks"], mhz_per_count, report)
    record["verdict"] = v
    return record


def report_afc(blocks, mhz_per_count, report=print):
    """afc_verdict, printed."""
    v = afc_verdict(blocks, mhz_per_count)
    if v is None:
        report("AFC on or off without a clean midpoint: no verdict")
        return None
    report(f"AFC on (the zero): {v['zero']:+.1f} +- {v['on']['sem']:.1f} counts -> zero_q4 = {v['zero_q4']}, "
           f"{v['on']['clean']} of {v['on']['n']} clean")
    report(f"AFC off: {v['off']['mid']:+.1f} +- {v['off']['sem']:.1f} counts, {v['off']['clean']} of {v['off']['n']} clean")
    report(f"Carrier (off - on): {v['carrier']:+.1f} +- {v['sd']:.1f} counts = {v['carrier_hz']:+.0f} Hz at "
           f"{mhz_per_count} mHz/count (the station minus the radio)")
    for name, d in (("on", v["drift_on"]), ("off", v["drift_off"])):
        if d is not None:
            report(f"  drift, AFC {name}, last block minus first: {d:+.1f} counts ({d * mhz_per_count / 1000:+.0f} Hz)")
    return v


@pytest.mark.manual
@pytest.mark.feature("freq_check")
@pytest.mark.needs_switch("RX_CARRIER_DIAG")
def test_freq_check_sweep(radio):
    afc = os.environ.get("RFOUNDRY_FREQ_CHECK_AFC", "")
    if afc not in ("", "off", "abba"):
        pytest.fail(f"RFOUNDRY_FREQ_CHECK_AFC={afc}: only 'off', 'abba' (or unset)")
    fd = has_fd6818(radio.link)
    with contextlib.suppress(Exception):
        rf = {k: v for k, v in radio.link.support().items() if k.startswith("hw.rf")}
        print(f"\nRF: {rf or 'not reported'}")      # which FD6818 set-up: A leaves 0x73 at its power-on value
    try:
        writes = parse_fd_regs(os.environ.get("RFOUNDRY_FREQ_CHECK_FD_REG", ""))
    except ValueError as e:
        pytest.fail(f"RFOUNDRY_FREQ_CHECK_FD_REG: {e}")
    if afc == "off" and not fd:
        skip("no_hw", "RFOUNDRY_FREQ_CHECK_AFC=off needs an FD6818 receiver (support info hw.rf)")
    if writes and not fd:
        skip("no_hw", "RFOUNDRY_FREQ_CHECK_FD_REG needs an FD6818 receiver (support info hw.rf)")
    levels = os.environ.get("RFOUNDRY_FREQ_CHECK_LEVELS", "")
    if afc == "abba":
        if levels:
            pytest.fail("RFOUNDRY_FREQ_CHECK_AFC=abba and RFOUNDRY_FREQ_CHECK_LEVELS are separate runs: set one")
        if not fd:
            skip("no_hw", "RFOUNDRY_FREQ_CHECK_AFC=abba needs an FD6818 receiver (support info hw.rf)")
        try:
            mhz = int(os.environ.get("RFOUNDRY_FREQ_CHECK_MHZ_PER_COUNT", "") or AFC_MHZ_PER_COUNT)
        except ValueError:
            pytest.fail("RFOUNDRY_FREQ_CHECK_MHZ_PER_COUNT: an integer, milli-Hz a count")
        with trims_restored(radio.link) as saved, afc_kept(radio.link), \
                fd_regs_restored(radio.link, writes or parse_fd_regs(AFC_LEVEL)):
            record = _afc_abba(radio.link, saved, mhz)
        _save(record)
        if record["verdict"] is None:
            skip("state", "no AFC verdict: the precheck wasn't flat, or too few clean bursts")
        return
    if levels:
        try:
            pairs = parse_levels(levels)
        except ValueError as e:
            pytest.fail(f"RFOUNDRY_FREQ_CHECK_LEVELS: {e}")
        if writes:
            pytest.fail("RFOUNDRY_FREQ_CHECK_LEVELS sets the AF level itself: leave RFOUNDRY_FREQ_CHECK_FD_REG unset")
        if not fd:
            skip("no_hw", "RFOUNDRY_FREQ_CHECK_LEVELS needs an FD6818 receiver (support info hw.rf)")
        with trims_restored(radio.link), afc_restored(radio.link, True):
            record = _levels(radio.link, pairs)
        _save(record)
        if record["verdict"] is None:
            skip("state", "no level verdict: lost sync at every pair, or no clean midpoint")
        return
    with trims_restored(radio.link) as saved:
        if not fd:
            _sweep(radio.link, saved, False)
            return
        with afc_restored(radio.link, afc == "off"), fd_regs_restored(radio.link, writes) as regs:
            _sweep(radio.link, saved, True, regs)


def _sweep(link, saved, fd6818, fd_regs=None):
    core = link.view(["core", "storage", "air"])
    if core.get("rxcarrier.built") != "1":
        skip("not_built", "built without CONFIG_RX_CARRIER_DIAG")
    if core.get("mode") != "dmr":
        skip("state", f"the radio is on a {core.get('mode')} channel: choose the DMR channel the station is on")
    hz = int(core["rx_hz"])
    key = band_key(hz)
    if key not in saved:
        skip("not_built", "the radio has no Freq trim")
    before = saved[key]
    print(f"\nFrequency check sweep at {hz / 1e6:.5f} MHz ({key} {before} ppb). Stay on the channel; traffic may come "
          f"and go: each step waits for {STEP_BURSTS} bursts, up to {STEP_CAP_S:.0f} s.")
    input("Press Enter when the radio is receiving the station... ")

    steps = []
    for step_hz in STEPS_HZ:
        ppb = before + round(step_hz * 1e9 / hz)
        if abs(ppb) > TRIM_LIMIT_PPB:
            pytest.fail(f"a {step_hz:+} Hz step takes the trim to {ppb} ppb, past +-10 ppm: lower the trim first")
        link.setting(key, ppb)
        time.sleep(SETTING_GAP_S)
        applied = int(link.view(["storage"])[key])
        # What the trim really moved the radio by (rounded to 10 ppb), and so the station minus the radio
        moved_hz = (applied - before) * hz / 1e9
        rails = []
        if fd6818:
            samples, rails = read_samples(link, probe=lambda: bool(link.chip_reg(FD_CHIP, FD_REG_STATUS) & AFC_RAIL))
        else:
            samples = read_samples(link)
        st = {"step_hz": step_hz, "trim_ppb": applied, "offset_hz": -moved_hz, "samples": samples, "afc_rail": rails}
        steps.append(st)
        c = analyze([st])["classes"][0]
        n = sum(c.values())
        clean = [(lo + hi) / 2 for t, lo, hi, lim in samples if t >= SETTLE_S and classify(lo, hi, lim) == "clean"]
        print(f"  {step_hz:+6d} Hz (trim {applied:+6d} ppb): {n:3d} bursts{' (SHORT)' if n < STEP_BURSTS else ''}: "
              f"clean {c['clean']}, low at limit {c['low']}, high at limit {c['high']}, both {c['both']}; "
              f"clean midpoint {statistics.median(clean) if clean else float('nan'):7.1f}, "
              f"low {statistics.median([s[1] for s in samples]) if samples else float('nan'):7.1f}, "
              f"high {statistics.median([s[2] for s in samples]) if samples else float('nan'):7.1f}"
              + (f", afc_rail {sum(rails)}/{len(rails)}" if fd6818 else ""))
    # trims_restored puts the trims back after this returns

    res = analyze(steps)
    short = [st["step_hz"] for st, c in zip(steps, res["classes"]) if sum(c.values()) < STEP_BURSTS]
    if short:
        print(f"Short of {STEP_BURSTS} bursts at steps {short} Hz (traffic gaps)")
    limit = next((s[3] for st in steps for s in st["samples"]), LIMIT_BEFORE_KEY)
    edges = report_edges(res, steps)
    m = res["mid"]
    record = {"hz": hz, "key": key, "trim_before": before, "limit": limit, "short": short,
              "classes": res["classes"], "edges_counts_per_khz": edges, "joint": res["joint"],
              "afc": os.environ.get("RFOUNDRY_FREQ_CHECK_AFC", "") or None, "fd_regs": fd_regs or None,
              "steps": steps}
    if m is None:
        print("Clean midpoint: too few steps with clean bursts for a fit")
        _save(record)
        skip("state", f"no midpoint fit: need {MIN_SAMPLES} clean bursts at {FIT_MIN_OFFSETS} offsets of both signs "
             "(traffic gaps, or the input clipped)")
    a, b, r2 = m["a"], m["b"], m["r2"]
    ms = m["steps"]
    counts_per_khz = b * 1000
    flat = is_flat(counts_per_khz, ms["r2"])
    mhz_per_count = 0 if flat else round(1000 / b)
    worst_hz = max(abs(r) for r in m["res"]) / abs(b) if not flat else float("nan")
    tol = SETTLE_HZ * abs(b) if not flat else 4.0
    settle = []
    for st in steps[1:]:
        pts = [(t, (lo + hi) / 2) for t, lo, hi, lim in st["samples"] if classify(lo, hi, lim) == "clean"]
        final = statistics.median([v for t, v in pts if t >= SETTLE_S] or [0])
        settle.append((st["step_hz"], settle_time(pts, final, tol)))

    print(f"\nFit: clean midpoint = {a:.1f} + {counts_per_khz:.3f} counts/kHz x (station - radio), R^2 {r2:.4f} per "
          f"burst, offsets {m['offsets']}")
    print(f"  step medians: {ms['a']:.1f} + {ms['b'] * 1000:.3f} counts/kHz, R^2 {ms['r2']:.4f} (the test's gate, "
          f"{MEDIAN_R2})")
    if flat:
        why = (f"step medians R^2 {ms['r2']:.4f} under {FLAT_R2}: no line" if ms["r2"] < FLAT_R2 else
               f"under {FLAT_COUNTS_PER_KHZ} counts/kHz")
        print(f"FLAT ({why}). The receiver absorbs the offset: record it on the card; no slope goes into the board.")
        if fd6818:
            print("FD6818: with the AFC on and afc_rail clear, the AFC took the offset; repeat with "
                  "RFOUNDRY_FREQ_CHECK_AFC=off. Flat with the AFC off: the modem's own tracking or the DC path.")
    else:
        print(f"Slope: {1 / b:.3f} Hz/count -> rx_carrier_cal mhz_per_count = {mhz_per_count} "
              f"({'the midpoint rises' if b > 0 else 'the midpoint falls'} as the station sits higher)")
        print(f"Linearity: largest residual {worst_hz:.0f} Hz")
        print(f"Zero at this trim: zero_q4 = {round(a * 16)} only if the station is on frequency "
              "(a reference-checked source); else leave it 0 and say so")
    print("Settling (s to within %d Hz): %s" % (SETTLE_HZ, ", ".join(
        f"{h:+d}: {'never' if t is None else f'{t:.2f}'}" for h, t in settle)))
    record.update({"counts_per_khz": counts_per_khz, "r2": r2, "r2_steps": ms["r2"], "mhz_per_count": mhz_per_count, "flat": flat,
                   "settle": settle})
    _save(record)

    # A result either way: the test checks only that the data can say which
    if not flat:
        assert m["steps"]["r2"] > MEDIAN_R2, (f"not a straight line (step medians R^2 {m['steps']['r2']:.3f}): repeat "
                                              "at a steadier signal before using the slope")


def _save(record):
    out = os.environ.get("RFOUNDRY_HIL_OUT")
    if out:
        path = json_path(out, time.time())
        with open(path, "w") as f:
            json.dump(record, f, indent=1)
        print(f"Saved {path}")

# ── trims_restored without a radio (tools/ci.sh) ──

class FakeLink:
    """The storage view and the trim settings, with failures on demand."""

    def __init__(self, uhf=-2100, vhf=350, fail_set=(), fail_view=False):
        self.trim = {"ref_trim": uhf, "ref_trim_vhf": vhf}
        self.fail_set, self.fail_view = set(fail_set), fail_view
        self.reads = 0

    def view(self, sections):
        self.reads += 1
        if self.fail_view and self.reads > 1:
            raise OSError("no answer")
        return {k: str(v) for k, v in self.trim.items()}

    def setting(self, key, ppb):
        if key in self.fail_set:
            raise OSError("refused")
        self.trim[key] = ppb


def _swept(link):
    link.setting("ref_trim", 7000)
    link.setting("ref_trim_vhf", -7000)


@pytest.fixture
def fast(monkeypatch):
    monkeypatch.setattr(time, "sleep", lambda s: None)


def test_trims_restored_clean_exit(fast):
    link, lines = FakeLink(), []
    with trims_restored(link, lines.append) as saved:
        assert saved == {"ref_trim": -2100, "ref_trim_vhf": 350}
        _swept(link)
    assert link.trim == {"ref_trim": -2100, "ref_trim_vhf": 350}
    assert "Freq trim restored: ref_trim -2100 ppb" in lines and "Freq trim restored: ref_trim_vhf 350 ppb" in lines


def _raise(exc):
    raise exc


@pytest.mark.parametrize("end", [lambda: _raise(RuntimeError("boom")), lambda: _raise(KeyboardInterrupt()),
                                 lambda: pytest.fail("fit"), lambda: skip("state", "no signal")],
                         ids=["error", "ctrl-c", "fail", "skip"])
def test_trims_restored_on_every_exit(fast, end):
    link = FakeLink()
    with pytest.raises(BaseException) as e:
        with trims_restored(link, lambda s: None):
            _swept(link)
            end()
    assert not isinstance(e.value, AssertionError) or "not restored" not in str(e.value)
    assert link.trim == {"ref_trim": -2100, "ref_trim_vhf": 350}


def test_trims_restored_one_band_refused(fast):
    """A band that won't set doesn't stop the other, is reported, and doesn't hide the test's own error."""
    link, lines = FakeLink(), []
    with pytest.raises(RuntimeError, match="boom"):
        with trims_restored(link, lines.append):
            _swept(link)
            link.fail_set = {"ref_trim"}
            raise RuntimeError("boom")
    assert link.trim["ref_trim_vhf"] == 350
    assert any(s.startswith("Freq trim NOT RESTORED: ref_trim could not be set") and "-2100 ppb" in s for s in lines)


def test_trims_restored_clean_exit_fails_when_not_restored(fast):
    link = FakeLink()
    with pytest.raises(AssertionError, match="not restored"):
        with trims_restored(link, lambda s: None):
            _swept(link)
            link.fail_set = {"ref_trim_vhf"}


def test_trims_restored_unreadable(fast):
    link, lines = FakeLink(fail_view=True), []
    with pytest.raises(KeyboardInterrupt):
        with trims_restored(link, lines.append):
            _swept(link)
            raise KeyboardInterrupt
    assert link.trim == {"ref_trim": -2100, "ref_trim_vhf": 350}
    assert any("restore not checked" in s for s in lines)


def test_is_flat():
    assert is_flat(1.5, 0.99)                   # too little slope
    assert is_flat(-49.5, 0.0004)               # the 2026-12-01 bench: a slope fitted to noise
    assert not is_flat(12.0, 0.97)
    assert not is_flat(-12.0, 0.85)


def test_json_path(tmp_path):
    d = tmp_path / "new" / "dir"
    p = json_path(str(d), 1000)
    assert p == str(d / "freq_check_sweep_1000.json") and d.is_dir()
    f = tmp_path / "other" / "sweep.json"
    assert json_path(str(f), 1000) == str(f) and f.parent.is_dir()


def test_trims_restored_one_band_radio(fast):
    """A radio with one trim (the view's other key is "-") saves and restores only that one."""
    link = FakeLink()
    view = link.view
    link.view = lambda s: {**view(s), "ref_trim_vhf": "-"}
    with trims_restored(link, lambda s: None) as saved:
        assert saved == {"ref_trim": -2100}
        link.setting("ref_trim", 5000)
    assert link.trim["ref_trim"] == -2100


# ── afc_restored without a radio ──

class FakeChip:
    def __init__(self, r73=0x6681, fail_write_back=False):
        self.reg = {FD_REG_AFC: r73, FD_REG_STATUS: 0x0200}
        self.fail_write_back, self.writes = fail_write_back, []

    def chip_reg(self, chip, reg, value=None, page=0):
        assert chip == FD_CHIP and page == 0
        if value is not None:
            if self.fail_write_back and self.writes:
                raise OSError("no answer")
            self.writes.append(value)
            self.reg[reg] = value
        return self.reg[reg]

    def support(self):
        return {"source": "release", "hw.rf": "FD6818 set-up B"}


def test_afc_restored_off_on_every_exit():
    for end in (None, RuntimeError("boom"), KeyboardInterrupt()):
        chip, lines = FakeChip(), []
        with contextlib.suppress(RuntimeError, KeyboardInterrupt):
            with afc_restored(chip, True, lines.append):
                assert chip.reg[FD_REG_AFC] == 0x6691
                if end is not None:
                    raise end
        assert chip.reg[FD_REG_AFC] == 0x6681 and "FD6818 AFC restored: 0x73 = 0x6681" in lines


def test_afc_restored_log_only_writes_nothing():
    chip, lines = FakeChip(), []
    with afc_restored(chip, False, lines.append):
        pass
    assert chip.writes == [] and lines == ["FD6818 AFC 0x73 = 0x6681: on, ~550 Hz (narrowband)"]


def test_afc_restored_already_off():
    chip = FakeChip(r73=0x4E52)
    with afc_restored(chip, True, lambda s: None):
        pass
    assert chip.writes == []


def test_afc_restored_write_back_fails():
    chip, lines = FakeChip(fail_write_back=True), []
    with afc_restored(chip, True, lines.append):
        pass
    assert any(s.startswith("FD6818 AFC NOT RESTORED") and "0x6681" in s for s in lines)


def test_has_fd6818():
    assert has_fd6818(FakeChip())
    other = FakeChip()
    other.support = lambda: {"hw.rf": "BK4819"}
    assert not has_fd6818(other)


# ── classification, fits and intermittent traffic without a radio ──

def test_classify_bench_pair():
    """The bench radio's -1213 / +1216 is both extremes at the limit, whatever the old image's 14-bit test said."""
    assert classify(-1213, 1216, 1216) == "both"
    assert classify(-1213, 1114, 1216) == "low"         # +250 Hz with the AFC off
    assert classify(-966, 1216, 1216) == "high"         # -1000 Hz
    assert classify(-900, 1100, 1216) == "clean"


def test_enough_offsets():
    assert enough_offsets([0, 500, -500, 250])
    assert not enough_offsets([0, 500, 250, 1000])      # one side only
    assert not enough_offsets([0, 500, -500, 0.2])      # three distinct


def _step(off, pts):
    return {"offset_hz": off, "samples": [(1.0 + i * 0.06, lo, hi, 1216) for i, (lo, hi) in enumerate(pts)]}


def test_analyze_clipped_bench_gives_edges_not_midpoint():
    """Bench 3 (AFC off), as the radio saw it: no clean burst, but each free edge follows the offset."""
    steps = [_step(0, [(-1213, 1216)] * 20), _step(-250, [(-1213, 1114)] * 20), _step(-500, [(-1213, 1035)] * 20),
             _step(1000, [(-966, 1216)] * 20), _step(250, [(-1130, 1216)] * 20)]
    r = analyze(steps)
    assert r["mid"] is None
    assert r["classes"][0] == {"clean": 0, "low": 0, "high": 0, "both": 20}
    assert r["high"]["offsets"] == [-500, -250]  # 0 left out (both at the limit): one side, two offsets
    assert r["low"]["offsets"] == [250, 1000]
    j = r["joint"]
    assert j["offsets"] == [-500, -250, 250, 1000] and j["b"] > 0


def test_analyze_clean_line():
    steps = [_step(o, [(-900 + o * 0.3, 900 + o * 0.3)] * 10) for o in (0, 500, -500, 250, -250)]
    steps.append(_step(1000, [(-900, 900)] * 3))       # too few: left out, not fatal
    r = analyze(steps)
    m = r["mid"]
    assert m["offsets"] == [-500, -250, 0, 250, 500]
    assert abs(m["b"] - 0.3) < 1e-9 and m["r2"] > 0.999
    assert abs(r["high"]["b"] - 0.3) < 1e-9 and abs(r["low"]["b"] - 0.3) < 1e-9


BENCH4 = (     # bench 4 (FD6818 set-up A, AFC off, a hotspot, image 29208cb3): each step's offset and its
               # (low, high) bursts after settling, in order
    (-0.0, (
        (-1204, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1215), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1215), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1216)
    )),
    (-499.8, (
        (-1213, 1087), (-1213, 1061), (-1213, 1124), (-1213, 1084), (-1213, 1043), (-1213, 1080), (-1213, 984),
        (-1213, 1083), (-1213, 1042), (-1213, 1070), (-1213, 958), (-1213, 1057), (-1213, 1067), (-1213, 1018),
        (-1213, 1171), (-1213, 1083), (-1213, 963), (-1213, 1095), (-1213, 1100), (-1213, 1043), (-1213, 1042),
        (-1213, 1023), (-1213, 1137), (-1213, 999), (-1213, 945), (-1213, 954), (-1213, 995), (-1213, 1147),
        (-1213, 1020), (-1213, 1000), (-1213, 948), (-1213, 936)
    )),
    (499.8, (
        (-1169, 1216), (-1180, 1216), (-1213, 1216), (-1213, 1216), (-1174, 1216), (-1172, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1216), (-1182, 1216), (-1156, 1216), (-1196, 1216), (-1213, 1216), (-1017, 1216),
        (-1151, 1216), (-1157, 1216), (-1213, 1216), (-1212, 1216), (-1158, 1216), (-1213, 1216), (-1213, 1216),
        (-1161, 1216), (-1213, 1216), (-1213, 1216), (-1191, 1216), (-1213, 1216), (-1084, 1216), (-1134, 1216),
        (-1213, 1216), (-999, 1216), (-1091, 1216), (-1202, 1216), (-1213, 1216), (-1149, 1216), (-1213, 1216),
        (-1213, 1216), (-1206, 1216), (-1206, 1216), (-1172, 1216), (-1212, 1216), (-1100, 1216), (-1213, 1216),
        (-1212, 1216), (-1054, 1216), (-1207, 1216)
    )),
    (-249.9, (
        (-1213, 1086), (-1213, 1189), (-1213, 1113), (-1213, 1116), (-1213, 1182), (-1213, 1169), (-1213, 1096),
        (-1213, 1207), (-1213, 1155), (-1213, 1175), (-1213, 1169), (-1213, 1194), (-1213, 1206), (-1213, 1157),
        (-1213, 1115), (-1213, 1046), (-1213, 1212), (-1213, 1127), (-1213, 1151), (-1213, 1180), (-1213, 1216),
        (-1213, 1116), (-1213, 1154), (-1213, 1149), (-1213, 1216), (-1213, 1126), (-1213, 1156), (-1213, 1184),
        (-1213, 1214), (-1213, 1115), (-1213, 1118), (-1213, 1189), (-1213, 1216), (-1213, 1215), (-1213, 1183),
        (-1213, 1024), (-1213, 1215), (-1213, 1216)
    )),
    (249.9, (
        (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1069, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1212, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1211, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1203, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216)
    )),
    (-999.6, (
        (-1213, 817), (-1213, 865), (-1213, 780), (-1213, 764), (-1213, 779), (-1213, 751), (-1213, 760),
        (-1213, 762), (-1213, 828), (-1213, 805), (-1213, 810), (-1213, 713), (-1213, 884), (-1213, 896),
        (-1213, 665), (-1213, 836), (-1213, 803), (-1213, 890), (-1213, 848), (-1213, 786), (-1213, 779),
        (-1213, 847), (-1213, 904), (-1213, 869), (-1213, 848), (-1213, 799), (-1213, 877), (-1213, 796),
        (-1213, 863), (-1213, 715)
    )),
    (999.6, (
        (-987, 1216), (-1028, 1216), (-982, 1216), (-1047, 1216), (-988, 1216), (-964, 1216), (-907, 1216),
        (-1061, 1216), (-1006, 1216), (-1060, 1216), (-933, 1216), (-1047, 1216), (-818, 1216), (-992, 1216),
        (-1011, 1216), (-881, 1216), (-986, 1216), (-985, 1216), (-987, 1216), (-933, 1216), (-921, 1216),
        (-991, 1216), (-1002, 1216), (-887, 1216), (-984, 1216), (-964, 1216), (-908, 1216), (-944, 1216),
        (-922, 1216), (-926, 1216)
    )),
    (-0.0, (
        (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1126), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1215), (-1213, 1216), (-1213, 1132), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1195, 1215), (-1213, 1216), (-1213, 1215),
        (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216), (-1213, 1216),
        (-1213, 1216), (-1213, 1216)
    )),
)


def _bench4_steps():
    return [_step(off, pairs) for off, pairs in BENCH4]


def test_joint_fit_bench4():
    """Bench 4: every burst clipped, the high edge free below and the low edge free above. One slope through both
    edges' step medians: 0.427 counts/Hz, the midpoint 70 counts under zero at 0 Hz."""
    r = analyze(_bench4_steps())
    assert r["mid"] is None
    assert r["high"]["offsets"] == [-1000, -500, -250] and r["low"]["offsets"] == [500, 1000]
    j = r["joint"]
    assert j["offsets"] == [-1000, -500, -250, 500, 1000]
    assert [(e, round(x)) for e, x, _, _ in j["points"]] == [("high", -500), ("low", 500), ("high", -250),
                                                              ("high", -1000), ("low", 1000)]
    assert abs(j["b"] - 0.4268) < 0.001 and j["r2"] > 0.98
    assert abs(j["a_high"] - 1249.9) < 0.5 and abs(j["a_low"] + 1390.7) < 0.5
    assert abs(j["mid"] + 70.4) < 0.5 and abs(j["mid_hz"] + 165) < 1
    assert abs(headroom_db(j, 1216, 0) - 1.29) < 0.01 and abs(headroom_db(j, 1216, 1000) - 3.61) < 0.01
    lines = []
    report_edges(r, _bench4_steps(), lines.append)
    assert lines[0].startswith("CLIPPED")
    assert any(x.startswith("Joint free edges: high 1249.8, low -1390.7, + 426.771 counts/kHz") for x in lines)
    assert "  AF level for clean bursts: 1.3 dB lower at 0 Hz, 3.6 dB lower out to +-1000 Hz" in lines


def test_joint_fit_needs_both_edges_and_signs():
    hi = [_step(o, [(-1213, 1100 + o * 0.4)] * 10) for o in (-250, -500, -1000)]
    assert joint_fit(hi) is None                                 # one edge only
    lo1 = [_step(500, [(-1100 + 200, 1216)] * 10)]
    assert joint_fit(hi[:2] + lo1) is None                       # three offsets
    assert joint_fit(hi + [_step(500, [(-1100, 1216)] * 7)]) is None     # too few on the low edge
    j = joint_fit(hi + [_step(500, [(-1100 + 0.4 * 500, 1216)] * 10)])
    assert abs(j["b"] - 0.4) < 1e-9 and abs(j["a_high"] - 1100) < 1e-6 and abs(j["a_low"] + 1100) < 1e-6
    assert j["r2"] == pytest.approx(1.0) and j["mid"] == pytest.approx(0)


def test_parse_fd_regs():
    assert parse_fd_regs("") == []
    assert parse_fd_regs("0x23[3:0]=13") == [(0x23, 0x000F, 0, "=", 13)]
    assert parse_fd_regs("0x53[9:5]=27, 0x53[15:13]=0x1") == [(0x53, 0x03E0, 5, "=", 27), (0x53, 0xE000, 13, "=", 1)]
    assert parse_fd_regs("35=0x8F8D") == [(0x23, 0xFFFF, 0, "=", 0x8F8D)]
    assert parse_fd_regs("0x48[3:0]-=2,0x53[9:5]+=1") == [(0x48, 0x000F, 0, "-", 2), (0x53, 0x03E0, 5, "+", 1)]
    for bad in ("0x73=0x4692", "0x48[3:0]-=16", "0x48[3:0]*=2", "0x23[3:0]=16", "0x23[0:3]=1", "0x23=0x10000", "0x23 13", "0x23[16:0]=1"):
        with pytest.raises(ValueError):
            parse_fd_regs(bad)


class FakeAfChip(FakeChip):
    def __init__(self, **kw):
        super().__init__(**kw)
        self.reg.update({0x23: 0x8F8F, 0x53: 0x97DD})


def test_fd_regs_restored_on_every_exit():
    for end in (None, RuntimeError("boom"), KeyboardInterrupt()):
        chip, lines = FakeAfChip(), []
        with contextlib.suppress(RuntimeError, KeyboardInterrupt):
            with fd_regs_restored(chip, parse_fd_regs("0x23[3:0]=13,0x53[9:5]=27"), lines.append) as regs:
                assert chip.reg[0x23] == 0x8F8D and chip.reg[0x53] == 0x977D
                assert regs == {"0x23": [0x8F8F, 0x8F8D], "0x53": [0x97DD, 0x977D]}
                if end is not None:
                    raise end
        assert chip.reg[0x23] == 0x8F8F and chip.reg[0x53] == 0x97DD
        assert "FD6818 0x23 restored: 0x8F8F" in lines and "FD6818 0x53 restored: 0x97DD" in lines


def test_fd_regs_restored_two_fields_one_register():
    chip = FakeAfChip()
    with fd_regs_restored(chip, parse_fd_regs("0x53[9:5]=27,0x53[15:13]=0"), lambda s: None) as regs:
        assert chip.reg[0x53] == 0x177D and regs == {"0x53": [0x97DD, 0x177D]}
    assert chip.reg[0x53] == 0x97DD


def test_fd_regs_restored_reports_rewrite_and_failed_restore():
    chip, lines = FakeAfChip(), []
    with fd_regs_restored(chip, parse_fd_regs("0x23[3:0]=13"), lines.append):
        chip.reg[0x23] = 0x8F8F                     # the radio set it again
    assert any("rewrote it during the sweep" in x for x in lines)
    chip, lines = FakeAfChip(fail_write_back=True), []
    with fd_regs_restored(chip, parse_fd_regs("0x23[3:0]=13"), lines.append):
        pass
    assert any(x.startswith("FD6818 0x23 NOT RESTORED") and "0x8F8F" in x for x in lines)


def test_fd_regs_restored_relative():
    """Bench 5 found 0x23 at 0x8410, not the guide's 0x8F8F: relative edits work from the live word."""
    chip = FakeAfChip()
    chip.reg[0x48] = 0xBBBF
    with fd_regs_restored(chip, parse_fd_regs("0x48[3:0]-=2,0x53[9:5]-=5"), lambda s: None) as regs:
        assert chip.reg[0x48] == 0xBBBD and chip.reg[0x53] == 0x973D
        assert regs == {"0x48": [0xBBBF, 0xBBBD], "0x53": [0x97DD, 0x973D]}
    assert chip.reg[0x48] == 0xBBBF and chip.reg[0x53] == 0x97DD


def test_fd_regs_restored_relative_out_of_range_restores():
    chip, lines = FakeAfChip(), []
    chip.reg[0x23] = 0x8410
    with pytest.raises(ValueError):
        with fd_regs_restored(chip, parse_fd_regs("0x53[9:5]-=5,0x23[3:0]-=1"), lines.append):
            pass
    assert chip.reg[0x53] == 0x97DD and chip.reg[0x23] == 0x8410 and "FD6818 0x53 restored: 0x97DD" in lines


def test_fd_regs_restored_nothing_to_write():
    chip, lines = FakeAfChip(), []
    with fd_regs_restored(chip, [], lines.append) as regs:
        pass
    assert regs == {} and chip.writes == [] and lines == []


class FakeClock:
    def __init__(self, monkeypatch):
        self.t = 0.0
        monkeypatch.setattr(time, "monotonic", lambda: self.t)
        monkeypatch.setattr(time, "sleep", self.sleep)

    def sleep(self, s):
        self.t += s


class FakeRadio:
    """A DMR station heard on a schedule (traffic on, then off), an FD6818's registers, the trims; the receive chain
    clips at +-1216 and its midpoint moves 0.3 counts/Hz once the AFC is off."""

    def __init__(self, clock, on_s=20.0, off_s=60.0, limit_key=True, interrupt_at=None):
        self.clock, self.on_s, self.off_s, self.limit_key = clock, on_s, off_s, limit_key
        self.trim = {"ref_trim": -120, "ref_trim_vhf": -100}
        self.reg = {FD_REG_AFC: 0x4682, FD_REG_STATUS: 0x0200}
        self.interrupt_at = interrupt_at

    def support(self):
        return {"hw.rf": "FD6818 set-up A"}

    def chip_reg(self, chip, reg, value=None, page=0):
        if value is not None:
            self.reg[reg] = value
        return self.reg[reg]

    def setting(self, key, ppb):
        self.trim[key] = ppb

    def view(self, sections):
        t = self.clock.t
        if self.interrupt_at is not None and t >= self.interrupt_at:
            raise KeyboardInterrupt
        v = {"rxcarrier.built": "1", "mode": "dmr", "rx_hz": "438400000", **{k: str(x) for k, x in self.trim.items()}}
        if t % (self.on_s + self.off_s) < self.on_s:
            off = -(self.trim["ref_trim"] + 120) * 0.4384      # station minus radio, Hz
            dc = 0.3 * off if self.reg[FD_REG_AFC] & AFC_DISABLE else 0.0
            lo, hi = max(-1213, round(-900 + dc)), min(1216, round(900 + dc))
            burst = int(t / 0.06) * 0.06
            v.update({"rxcarrier.valid": "1", "rxcarrier.source": "phase-extrema", "rxcarrier.low": str(lo),
                      "rxcarrier.high": str(hi), "rxcarrier.age_us": str(round((t - burst) * 1e6))})
            if self.limit_key:
                v["rxcarrier.limit"] = "1216"
        else:
            v["rxcarrier.valid"] = "0"
        return v


def test_read_samples_waits_through_gaps(monkeypatch):
    clock = FakeClock(monkeypatch)
    radio, lines = FakeRadio(clock, on_s=1.0, off_s=30.0), []
    s = read_samples(radio, report=lines.append)
    assert len([x for x in s if x[0] >= SETTLE_S]) >= STEP_BURSTS
    assert any(x.startswith("    waiting for traffic:") for x in lines)
    assert all(x[3] == 1216 for x in s)


def test_read_samples_cap_and_old_image(monkeypatch):
    clock = FakeClock(monkeypatch)
    radio = FakeRadio(clock, on_s=0.3, off_s=1000.0, limit_key=False)     # one short over, then silence
    s = read_samples(radio, report=lambda x: None)
    assert clock.t >= STEP_CAP_S and len(s) < STEP_BURSTS
    assert s and all(x[3] == LIMIT_BEFORE_KEY for x in s)


def test_sweep_intermittent_afc_off(monkeypatch, capsys):
    """A whole run on traffic that comes and goes: every step fills, the clean midpoint fits, and the trims and the
    AFC word go back."""
    clock = FakeClock(monkeypatch)
    monkeypatch.setattr("builtins.input", lambda prompt="": "")
    radio = FakeRadio(clock, on_s=4.0, off_s=20.0)
    with trims_restored(radio, lambda s: None) as saved, afc_restored(radio, True, lambda s: None):
        _sweep(radio, saved, True)
    out = capsys.readouterr().out
    assert "Fit: clean midpoint" in out and "Slope:" in out
    assert radio.trim == {"ref_trim": -120, "ref_trim_vhf": -100} and radio.reg[FD_REG_AFC] == 0x4682


def test_sweep_af_write_restored_and_recorded(monkeypatch, tmp_path):
    clock = FakeClock(monkeypatch)
    monkeypatch.setattr("builtins.input", lambda prompt="": "")
    monkeypatch.setenv("RFOUNDRY_HIL_OUT", str(tmp_path / "r.json"))
    radio = FakeRadio(clock, on_s=4.0, off_s=20.0)
    radio.reg[0x23] = 0x8F8F
    with trims_restored(radio, lambda s: None) as saved, afc_restored(radio, True, lambda s: None), \
            fd_regs_restored(radio, parse_fd_regs("0x23[3:0]=13"), lambda s: None) as regs:
        _sweep(radio, saved, True, regs)
    rec = json.load(open(tmp_path / "r.json"))
    assert rec["fd_regs"] == {"0x23": [0x8F8F, 0x8F8D]} and rec["joint"]["b"] == pytest.approx(0.3, abs=0.01)
    assert radio.reg[0x23] == 0x8F8F and radio.reg[FD_REG_AFC] == 0x4682


def test_main_reads_a_record(tmp_path, capsys):
    path = tmp_path / "b4.json"
    path.write_text(json.dumps({"limit": 1216, "steps": [{"offset_hz": off, "samples": [[1.0, lo, hi, 1216]
                                                                                     for lo, hi in pairs]}
                                                       for off, pairs in BENCH4]}))
    assert main([str(path)]) == 0
    out = capsys.readouterr().out
    assert "Joint free edges: high 1249.8" in out and "Clean midpoint: too few steps" in out


def test_sweep_ctrl_c_mid_run_restores(monkeypatch):
    clock = FakeClock(monkeypatch)
    monkeypatch.setattr("builtins.input", lambda prompt="": "")
    radio = FakeRadio(clock, interrupt_at=150.0)
    state = {}
    real_view = radio.view

    def view(sections):
        state["mid_trim"] = radio.trim["ref_trim"] != -120 or state.get("mid_trim", False)
        if state["mid_trim"] and clock.t >= 150.0:
            radio.interrupt_at = None        # the restore's own reads must work
            raise KeyboardInterrupt
        return real_view(sections)
    radio.view = view
    with pytest.raises(KeyboardInterrupt):
        with trims_restored(radio, lambda s: None) as saved, afc_restored(radio, True, lambda s: None):
            _sweep(radio, saved, True)
    assert state["mid_trim"]
    assert radio.trim == {"ref_trim": -120, "ref_trim_vhf": -100} and radio.reg[FD_REG_AFC] == 0x4682


class LevelRadio(FakeRadio):
    """FakeRadio at its trim with a level: 0x48 bits 3:0 at 1 dB a step from 15, a midpoint of fixed + gain x carrier
    counts, and no bursts at or below lost_at."""

    def __init__(self, clock, fixed, carrier, lost_at=None, **kw):
        super().__init__(clock, on_s=1000.0, off_s=1.0, **kw)
        self.reg[0x48] = 0xBBBF
        self.fixed, self.carrier, self.lost_at = fixed, carrier, lost_at

    def view(self, sections):
        v = super().view(sections)
        field = self.reg[0x48] & 0xF
        if self.lost_at is not None and field <= self.lost_at:
            v["rxcarrier.valid"] = "0"
        elif v.get("rxcarrier.valid") == "1":
            g = 10 ** ((field - 15) / 20)
            jitter = (-6, 0, 6)[int(self.clock.t / 0.06) % 3]
            mid = self.fixed + g * self.carrier + jitter
            v["rxcarrier.low"], v["rxcarrier.high"] = str(round(mid - 1050 * g)), str(round(mid + 1050 * g))
        return v


def _level_run(monkeypatch, radio):
    monkeypatch.setattr("builtins.input", lambda prompt="": "")
    lines = []
    with trims_restored(radio, lambda s: None), afc_restored(radio, True, lambda s: None):
        rec = _levels(radio, LEVEL_PAIRS, lines.append)
    assert radio.reg[0x48] == 0xBBBF and radio.reg[FD_REG_AFC] == 0x4682
    return rec, lines


def test_levels_carrier_offset(monkeypatch):
    rec, lines = _level_run(monkeypatch, LevelRadio(FakeClock(monkeypatch), fixed=0, carrier=-120))
    assert rec["pair"] == list(LEVEL_PAIRS[0]) and [b["writes"] for b in rec["blocks"]] == [
        "0x48[3:0]-=2", "0x48[3:0]-=3", "0x48[3:0]-=3", "0x48[3:0]-=2"]
    assert rec["verdict"]["verdict"].startswith("carrier offset") and abs(rec["verdict"]["fixed"]) < 5


def test_levels_fixed_offset(monkeypatch):
    rec, lines = _level_run(monkeypatch, LevelRadio(FakeClock(monkeypatch), fixed=-92, carrier=0))
    assert rec["verdict"]["verdict"].startswith("fixed offset") and rec["verdict"]["fixed"] == pytest.approx(-92, abs=1)


def test_levels_falls_back_when_sync_lost(monkeypatch):
    rec, lines = _level_run(monkeypatch, LevelRadio(FakeClock(monkeypatch), fixed=-40, carrier=-60, lost_at=12))
    assert rec["pairs_tried"] == [list(p) for p in LEVEL_PAIRS] and rec["pair"] == list(LEVEL_PAIRS[1])
    assert any("lost sync" in x for x in lines) and rec["verdict"]["fixed"] == pytest.approx(-40, abs=3)


def test_levels_every_pair_lost(monkeypatch):
    rec, lines = _level_run(monkeypatch, LevelRadio(FakeClock(monkeypatch), fixed=0, carrier=-90, lost_at=13))
    assert rec["verdict"] is None and "Every pair lost sync at its lower level: no verdict" in lines


class AfcRadio(FakeRadio):
    """FakeRadio with a midpoint of fixed + 0.312 counts/Hz x (station minus radio), the station carrier_hz off at the
    trim of -120; with the AFC on, only leak of the offset stays."""

    def __init__(self, clock, fixed, carrier_hz, leak=0.0, **kw):
        super().__init__(clock, on_s=1000.0, off_s=1.0, **kw)
        self.reg[0x48] = 0xBBBF
        self.fixed, self.carrier_hz, self.leak = fixed, carrier_hz, leak

    def view(self, sections):
        v = super().view(sections)
        if v.get("rxcarrier.valid") == "1":
            off = self.carrier_hz - (self.trim["ref_trim"] + 120) * 0.4384
            share = 1.0 if self.reg[FD_REG_AFC] & AFC_DISABLE else self.leak
            jitter = (-6, 0, 6)[int(self.clock.t / 0.06) % 3]
            mid = self.fixed + 0.312 * off * share + jitter
            v["rxcarrier.low"], v["rxcarrier.high"] = str(round(mid - 1000)), str(round(mid + 1000))
        return v


def _afc_run(monkeypatch, radio):
    monkeypatch.setattr("builtins.input", lambda prompt="": "")
    lines = []
    with trims_restored(radio, lambda s: None) as saved, afc_kept(radio, lambda s: None), \
            fd_regs_restored(radio, parse_fd_regs(AFC_LEVEL), lambda s: None):
        rec = _afc_abba(radio, saved, AFC_MHZ_PER_COUNT, lines.append)
    assert radio.reg[0x48] == 0xBBBF and radio.reg[FD_REG_AFC] == 0x4682
    assert radio.trim == {"ref_trim": -120, "ref_trim_vhf": -100}
    return rec, lines


def test_afc_abba_splits_the_zero(monkeypatch):
    rec, lines = _afc_run(monkeypatch, AfcRadio(FakeClock(monkeypatch), fixed=-20, carrier_hz=-290))
    assert rec["flat"] is True and [b["afc_on"] for b in rec["blocks"]] == list(AFC_ORDER)
    v = rec["verdict"]
    assert v["zero"] == pytest.approx(-20, abs=1) and v["zero_q4"] == pytest.approx(-320, abs=16)
    assert v["carrier"] == pytest.approx(-90.5, abs=2) and v["carrier_hz"] == pytest.approx(-290, abs=8)
    assert any(x.startswith("Carrier (off - on)") for x in lines)


def test_afc_abba_stops_when_the_afc_is_not_flat(monkeypatch):
    rec, lines = _afc_run(monkeypatch, AfcRadio(FakeClock(monkeypatch), fixed=0, carrier_hz=-290, leak=0.5))
    assert rec["flat"] is False and rec["verdict"] is None and rec["blocks"] == []
    assert any("NOT flat" in x for x in lines)


def test_main_reads_an_afc_record(monkeypatch, tmp_path, capsys):
    rec, _ = _afc_run(monkeypatch, AfcRadio(FakeClock(monkeypatch), fixed=-20, carrier_hz=-290))
    path = tmp_path / "afc.json"
    path.write_text(json.dumps(rec))
    assert main([str(path)]) == 0
    assert "AFC on (the zero)" in capsys.readouterr().out


def test_level_verdict_cant_tell():
    a = {"mid": -90.0, "span": 2040.0, "sem": 8.0}
    b = {"mid": -88.0, "span": 2000.0, "sem": 8.0}      # 0.2 dB apart: an all-carrier change is 1.8 counts
    assert level_verdict(a, b)["verdict"].startswith("can't tell")
    assert level_verdict({"mid": None}, b) is None


def test_parse_levels():
    assert parse_levels("default") == LEVEL_PAIRS
    assert parse_levels("0x48[3:0]-=1; 0x48[3:0]-=2") == (("0x48[3:0]-=1", "0x48[3:0]-=2"),)
    for bad in ("0x48[3:0]-=1", "a;b", "0x73=1;0x48=1", ";0x48[3:0]-=1"):
        with pytest.raises(ValueError):
            parse_levels(bad)


def test_main_reads_a_level_record(monkeypatch, tmp_path, capsys):
    rec, _ = _level_run(monkeypatch, LevelRadio(FakeClock(monkeypatch), fixed=-92, carrier=0))
    path = tmp_path / "r7.json"
    path.write_text(json.dumps(rec))
    assert main([str(path)]) == 0
    assert "fixed offset" in capsys.readouterr().out


def test_sweep_gate_on_step_medians():
    """6a's case: per-burst scatter holds R^2 near 0.8, the step medians lie on the line"""
    noise = (-50, 45, -10, 40, -45, 25, 0, -25, 50, -30)
    steps = [_step(o, [(-1000 + o * 0.31 + n, 1000 + o * 0.31 + n) for n in noise]) for o in (-250, 0, 250, 500)]
    m = analyze(steps)["mid"]
    assert m["r2"] < 0.9 and m["steps"]["r2"] > 0.99


def main(argv):
    """The fits of a saved record again: python3 tests/hil/test_freq_check_sweep.py record.json"""
    if len(argv) != 1:
        print(__doc__.split("\n\n")[0] + "\n\nusage: test_freq_check_sweep.py record.json", file=sys.stderr)
        return 2
    with open(argv[0]) as f:
        rec = json.load(f)
    if rec.get("mode") == "afc":
        if rec.get("flat") is not True:
            print(f"Precheck flat: {rec.get('flat')}: no verdict")
            return 0
        report_afc(rec["blocks"], rec["mhz_per_count"])
        return 0
    if rec.get("mode") == "levels":
        if rec.get("pair") is None:
            print("No pair completed (sync lost at every lower level)")
            return 0
        report_levels([b for b in rec["blocks"] if b["writes"] in rec["pair"]][-len(LEVEL_ORDER):], rec["pair"])
        return 0
    steps = rec["steps"]
    res = analyze(steps)
    for st, c in zip(steps, res["classes"]):
        print(f"  {st['offset_hz']:+8.1f} Hz: clean {c['clean']}, low at limit {c['low']}, high at limit {c['high']}, "
              f"both {c['both']}")
    report_edges(res, steps)
    m = res["mid"]
    if m is None:
        print("Clean midpoint: too few steps with clean bursts for a fit")
    else:
        print(f"Fit: clean midpoint = {m['a']:.1f} + {m['b'] * 1000:.3f} counts/kHz x (station - radio), "
              f"R^2 {m['r2']:.4f}, offsets {m['offsets']}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
