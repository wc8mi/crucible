# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Frequency check's bench sweep (radio-features.md 6.3): the slope of the receive carrier samples, receive only.

A person keys a DMR station the radio hears steadily (a hotspot, or a busy repeater) on the radio's current DMR
channel; this test never transmits and needs no --allow-rf. It moves Freq trim of that channel's band so the radio
listens 0, +-250, +-500 and +-1000 Hz off where it was, and at each step reads the debug link's `rxcarrier.*`
(CONFIG_RX_CARRIER_DIAG) for STEP_S seconds. The station stays put, so the station-minus-radio offset at a step is the
first step's minus the trim's Hz. The test fits midpoint (counts) against that offset and reports:

- the slope, as board_t.rx_carrier_cal's mhz_per_count (signed: Hz of offset per count, x 1000)
- linearity: the fit's R^2 and its largest residual in Hz
- sign: whether the midpoint rises or falls as the station sits higher
- settling: after each trim change, how long until the midpoint stays within SETTLE_HZ of the step's median
- a flat response (|slope| under FLAT_COUNTS_PER_KHZ): the receiver absorbs the offset (the FD6818's AFC or DC filter)

The trim in effect before is put back. Run it with -s to see the report:

    python3 -m pytest tests/hil/test_freq_check_sweep.py --manual -s
"""
import json
import os
import statistics
import time

import pytest

from rfoundry_hil import skip

STEPS_HZ = (0, 250, -250, 500, -500, 1000, -1000, 0)
STEP_S = 6.0            # reading time at each step (a DMR burst every 30 or 60 ms)
POLL_S = 0.05
SETTLE_HZ = 50          # settled: within this of the step's final median (through the fitted slope)
MIN_SAMPLES = 8         # per step, after settling, or the step has no signal
FLAT_COUNTS_PER_KHZ = 2.0
TRIM_LIMIT_PPB = 10000


def band_key(hz):
    """The setting that trims hz: VHF below 300 MHz (radio/ref_trim.h REF_TRIM_VHF_TOP_HZ)."""
    return "ref_trim_vhf" if hz < 300_000_000 else "ref_trim"


def read_samples(link, seconds):
    """Fresh phase-extrema samples for `seconds`: (t from the start, midpoint counts, span counts), one per burst."""
    out, last, t0 = [], None, time.monotonic()
    while time.monotonic() - t0 < seconds:
        v = link.view(["air"])
        now = time.monotonic() - t0
        if v.get("rxcarrier.valid") == "1" and v.get("rxcarrier.source") == "phase-extrema":
            low, high, age = int(v["rxcarrier.low"]), int(v["rxcarrier.high"]), int(v["rxcarrier.age_us"])
            burst_t = now - age / 1e6
            if last is None or abs(burst_t - last) > 0.005:     # the same burst read twice is one sample
                out.append((burst_t, (low + high) / 2, high - low))
                last = burst_t
        time.sleep(POLL_S)
    return out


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


def settle_time(samples, final, tol_counts):
    """Seconds from the step's start until every later sample is within tol_counts of final; None if never."""
    for i, (t, _, _) in enumerate(samples):
        if all(abs(m - final) <= tol_counts for _, m, _ in samples[i:]):
            return max(t, 0.0)
    return None


@pytest.mark.manual
@pytest.mark.feature("freq_check")
@pytest.mark.needs_switch("RX_CARRIER_DIAG")
def test_freq_check_sweep(radio):
    link = radio.link
    core = link.view(["core", "storage", "air"])
    if core.get("rxcarrier.built") != "1":
        skip("not_built", "built without CONFIG_RX_CARRIER_DIAG")
    if core.get("mode") != "dmr":
        skip("setup", f"the radio is on a {core.get('mode')} channel: choose the DMR channel the station is on")
    hz = int(core["rx_hz"])
    key = band_key(hz)
    if core.get(key) in (None, "-"):
        skip("not_built", "the radio has no Freq trim")
    before = int(core[key])
    print(f"\nFrequency check sweep at {hz / 1e6:.5f} MHz ({key} {before} ppb). Key the DMR station now and keep it "
          "keyed (or stay on a busy repeater) until the sweep ends.")
    input("Press Enter when the radio is receiving the station... ")

    steps = []
    try:
        for step_hz in STEPS_HZ:
            ppb = before + round(step_hz * 1e9 / hz)
            if abs(ppb) > TRIM_LIMIT_PPB:
                pytest.fail(f"a {step_hz:+} Hz step takes the trim to {ppb} ppb, past +-10 ppm: lower the trim first")
            link.setting(key, ppb)
            time.sleep(0.06)    # the radio request rate limit
            applied = int(link.view(["storage"])[key])
            # What the trim really moved the radio by (rounded to 10 ppb), and so the station minus the radio
            moved_hz = (applied - before) * hz / 1e9
            samples = read_samples(link, STEP_S)
            steps.append({"step_hz": step_hz, "trim_ppb": applied, "offset_hz": -moved_hz, "samples": samples})
            mids = [m for _, m, _ in samples]
            print(f"  {step_hz:+6d} Hz (trim {applied:+6d} ppb): {len(samples):3d} bursts, "
                  f"midpoint {statistics.median(mids) if mids else float('nan'):8.1f}, "
                  f"span {statistics.median([s for _, _, s in samples]) if samples else float('nan'):7.1f}")
    finally:
        link.setting(key, before)
        time.sleep(0.06)

    # The first half second of a step is the retune: it is reported as settling, not fitted
    usable = [(st, [s for s in st["samples"] if s[0] >= 0.5]) for st in steps]
    short = [st["step_hz"] for st, s in usable if len(s) < MIN_SAMPLES]
    if short:
        skip("setup", f"too few DMR bursts at steps {short} Hz: the station wasn't heard throughout the sweep")
    xs = [st["offset_hz"] for st, s in usable for _ in s]
    ys = [m for _, s in usable for _, m, _ in s]
    a, b, r2, res = fit(xs, ys)        # counts = a + b x offset_hz
    counts_per_khz = b * 1000
    flat = abs(counts_per_khz) < FLAT_COUNTS_PER_KHZ
    mhz_per_count = 0 if flat else round(1000 / b)
    worst_hz = max(abs(r) for r in res) / abs(b) if not flat else float("nan")
    tol = SETTLE_HZ * abs(b) if not flat else 4.0
    settle = []
    for st in steps[1:]:
        final = statistics.median([m for t, m, _ in st["samples"] if t >= 0.5] or [0])
        settle.append((st["step_hz"], settle_time(st["samples"], final, tol)))
    zero_drift = (statistics.median([m for _, m, _ in usable[-1][1]]) -
                  statistics.median([m for _, m, _ in usable[0][1]]))

    print(f"\nFit: midpoint = {a:.1f} + {counts_per_khz:.3f} counts/kHz x (station - radio), R^2 {r2:.4f}")
    if flat:
        print(f"FLAT: under {FLAT_COUNTS_PER_KHZ} counts/kHz. The receiver absorbs the offset (AFC or DC filter): "
              "record it on the card; no slope goes into the board.")
    else:
        print(f"Slope: {1 / b:.3f} Hz/count -> rx_carrier_cal mhz_per_count = {mhz_per_count} "
              f"({'the midpoint rises' if b > 0 else 'the midpoint falls'} as the station sits higher)")
        print(f"Linearity: largest residual {worst_hz:.0f} Hz")
        print(f"Zero at this trim: zero_q4 = {round(a * 16)} only if the station is on frequency "
              "(a reference-checked source); else leave it 0 and say so")
    print("Settling (s to within %d Hz): %s" % (SETTLE_HZ, ", ".join(
        f"{h:+d}: {'never' if t is None else f'{t:.2f}'}" for h, t in settle)))
    print(f"Back at 0 Hz the midpoint moved {zero_drift:+.1f} counts (drift or hysteresis)")

    out = os.environ.get("RFOUNDRY_HIL_OUT")
    if out:
        path = os.path.join(out, f"freq_check_sweep_{int(time.time())}.json")
        with open(path, "w") as f:
            json.dump({"hz": hz, "key": key, "trim_before": before, "counts_per_khz": counts_per_khz, "r2": r2,
                       "mhz_per_count": mhz_per_count, "flat": flat, "settle": settle, "steps": steps}, f, indent=1)
        print(f"Saved {path}")

    # A result either way: the test checks only that the data can say which
    if not flat:
        assert r2 > 0.9, f"not a straight line (R^2 {r2:.3f}): repeat at a steadier signal before using the slope"
