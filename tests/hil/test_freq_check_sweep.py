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
  too high for the frequency check; lower the AF level into the modem)
- settling: after each trim change, how long until the clean midpoint stays within SETTLE_HZ of the step's median
- a flat response (is_flat): the receiver absorbs the offset (the FD6818's AFC)

A fit needs at least FIT_MIN_OFFSETS distinct offsets with both signs.

On a radio whose receiver is an FD6818 (the support info's hw.rf), the test also reads the chip's AFC state through
the debug link's CHIP_REG at each step: 0x0C bit 8 (afc_rail, set while the AFC sits at the end of its range) and
0x73 (bit 4 afc_disable, bits 13:11 the range). The chip has no register holding the AFC's correction itself, so
afc_rail is the one sign of it: a flat midpoint with afc_rail clear is the AFC absorbing the offset. With
RFOUNDRY_FREQ_CHECK_AFC=off the test sets afc_disable for the sweep (a RAM write; the radio writes 0x73 only at
start-up) and puts the original word back however it ends, as the trims (afc_restored). Receive only either way.

Both bands' Freq trims are read before anything changes and put back exactly as they were when the test ends for
any reason: success, failure, skip or Ctrl-C (trims_restored). The restored values are printed and read back. Run it
with -s to see the report:

    python3 -m pytest tests/hil/test_freq_check_sweep.py --manual -s
"""
import contextlib
import json
import os
import statistics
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
FIT_MIN_OFFSETS = 4     # distinct offsets a fit needs, with both signs
CLIP_MARGIN = 16        # an extreme within this of the limit is at it (core/radio/freq_check.h FREQ_CHECK_CLIP_MARGIN)
LIMIT_BEFORE_KEY = 1216  # images before rxcarrier.limit: the HR_C7000's PHASE_OUT limit (hrc7000_dmr.c)
FLAT_COUNTS_PER_KHZ = 2.0
FLAT_R2 = 0.8           # under this the points don't follow the offset at all: flat, whatever the fitted slope
TRIM_LIMIT_PPB = 10000
TRIM_KEYS = ("ref_trim", "ref_trim_vhf")
FD_CHIP = 0             # CHIP_REG's chip 0: the board's main RF chip
FD_REG_STATUS = 0x0C    # bit 8 afc_rail, bit 9 PLL locked (read only)
FD_REG_AFC = 0x73       # bit 4 afc_disable, bits 13:11 afc_range
AFC_RAIL = 1 << 8
AFC_DISABLE = 1 << 4
AFC_RANGE_HZ = (2200, 1500, 1100, 750, 550, 375, 275, 188)     # afc_range 0-7, narrowband (x2 wideband)
AFC_PROBE_S = 1.0       # afc_rail read this often during a step
SETTING_GAP_S = 0.06    # the radio request rate limit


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


def analyze(steps):
    """Fits over steps [{offset_hz, samples: [(t, low, high, limit)]}]: {'mid', 'high', 'low'} each None (too few
    steps) or {offset_hz list per step used, a, b, r2, res, n}; plus 'classes' per step."""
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
        if not enough_offsets(used) or len(set(ys)) < 2:
            out[name] = None
            continue
        a, b, r2, res = fit(xs, ys)
        out[name] = {"offsets": sorted(set(round(u) for u in used)), "a": a, "b": b, "r2": r2, "res": res,
                     "n": len(ys)}
    return out

@pytest.mark.manual
@pytest.mark.feature("freq_check")
@pytest.mark.needs_switch("RX_CARRIER_DIAG")
def test_freq_check_sweep(radio):
    afc = os.environ.get("RFOUNDRY_FREQ_CHECK_AFC", "")
    if afc not in ("", "off"):
        pytest.fail(f"RFOUNDRY_FREQ_CHECK_AFC={afc}: only 'off' (or unset)")
    fd = has_fd6818(radio.link)
    with contextlib.suppress(Exception):
        rf = {k: v for k, v in radio.link.support().items() if k.startswith("hw.rf")}
        print(f"\nRF: {rf or 'not reported'}")      # which FD6818 set-up: A leaves 0x73 at its power-on value
    if afc == "off" and not fd:
        skip("no_hw", "RFOUNDRY_FREQ_CHECK_AFC=off needs an FD6818 receiver (support info hw.rf)")
    with trims_restored(radio.link) as saved:
        if not fd:
            _sweep(radio.link, saved, False)
            return
        with afc_restored(radio.link, afc == "off"):
            _sweep(radio.link, saved, True)


def _sweep(link, saved, fd6818):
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
    both = sum(c["both"] for c in res["classes"])
    total = sum(sum(c.values()) for c in res["classes"])
    if total and both + sum(c["low"] + c["high"] for c in res["classes"]) > total / 2:
        print(f"CLIPPED: most bursts have an extreme at the limit (+-{limit}): the AF level into the modem is too high "
              "for the frequency check. The free-edge fits below still show whether the receiver follows the offset.")
    edges = {}
    for name in ("high", "low"):
        f = res[name]
        if f is None:
            print(f"Free {name} edge: too few steps")
            continue
        edges[name] = f["b"] * 1000
        print(f"Free {name} edge: {f['a']:.1f} + {f['b'] * 1000:.3f} counts/kHz x (station - radio), R^2 {f['r2']:.4f}, "
              f"offsets {f['offsets']}")
    m = res["mid"]
    record = {"hz": hz, "key": key, "trim_before": before, "limit": limit, "short": short,
              "classes": res["classes"], "edges_counts_per_khz": edges,
              "afc": os.environ.get("RFOUNDRY_FREQ_CHECK_AFC", "") or None, "steps": steps}
    if m is None:
        print("Clean midpoint: too few steps with clean bursts for a fit")
        _save(record)
        skip("state", f"no midpoint fit: need {MIN_SAMPLES} clean bursts at {FIT_MIN_OFFSETS} offsets of both signs "
             "(traffic gaps, or the input clipped)")
    a, b, r2 = m["a"], m["b"], m["r2"]
    counts_per_khz = b * 1000
    flat = is_flat(counts_per_khz, r2)
    mhz_per_count = 0 if flat else round(1000 / b)
    worst_hz = max(abs(r) for r in m["res"]) / abs(b) if not flat else float("nan")
    tol = SETTLE_HZ * abs(b) if not flat else 4.0
    settle = []
    for st in steps[1:]:
        pts = [(t, (lo + hi) / 2) for t, lo, hi, lim in st["samples"] if classify(lo, hi, lim) == "clean"]
        final = statistics.median([v for t, v in pts if t >= SETTLE_S] or [0])
        settle.append((st["step_hz"], settle_time(pts, final, tol)))

    print(f"\nFit: clean midpoint = {a:.1f} + {counts_per_khz:.3f} counts/kHz x (station - radio), R^2 {r2:.4f}, "
          f"offsets {m['offsets']}")
    if flat:
        why = (f"R^2 {r2:.4f} under {FLAT_R2}: no line" if r2 < FLAT_R2 else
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
    record.update({"counts_per_khz": counts_per_khz, "r2": r2, "mhz_per_count": mhz_per_count, "flat": flat,
                   "settle": settle})
    _save(record)

    # A result either way: the test checks only that the data can say which
    if not flat:
        assert r2 > 0.9, f"not a straight line (R^2 {r2:.3f}): repeat at a steadier signal before using the slope"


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
    assert is_flat(-49.5, 0.0004)               # the 2026-12-01 DM-32 bench: a slope fitted to noise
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
    """The DM-32 bench's -1213 / +1216 is both extremes at the limit, whatever the old image's 14-bit test said."""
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
    assert r["high"] is None                     # only offsets 0 (excluded: both), -250, -500: one sign
    assert r["low"] is None                      # +1000 and +250: one sign


def test_analyze_clean_line():
    steps = [_step(o, [(-900 + o * 0.3, 900 + o * 0.3)] * 10) for o in (0, 500, -500, 250, -250)]
    steps.append(_step(1000, [(-900, 900)] * 3))       # too few: left out, not fatal
    r = analyze(steps)
    m = r["mid"]
    assert m["offsets"] == [-500, -250, 0, 250, 500]
    assert abs(m["b"] - 0.3) < 1e-9 and m["r2"] > 0.999
    assert abs(r["high"]["b"] - 0.3) < 1e-9 and abs(r["low"]["b"] - 0.3) < 1e-9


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
