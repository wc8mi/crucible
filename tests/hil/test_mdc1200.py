# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""MDC-1200 PTT ID on FM (docs/spec/radio-features.md 3.8), checked off air by the SDR bench. Opt-in: --allow-rf
(both tests key a transmitter: the radio in the first, the bench board in the second). Nobody runs them without the
radio's owner.

- test_mdc1200_tx: the FM VFO on --fm-mhz, lowest power, the radio-wide ID 0644 sent at the start and the end
  (SETTING ids 120 and 121, put back afterwards). A 2 s over while the receive board records its FM audio: one keyed
  segment; the start burst (op 01, argument 80, unit 0644) within 0.5 s of the segment's start, the end burst
  (argument 00) in the last 0.5 s (mdc1200.find: the whole burst correlates >= 0.6, its data part >= 0.6 and 0.25
  ahead of the complement ID).
- test_mdc1200_rx: an FM channel on --fm-mhz with an MDC-1200 ID set to decode (the codeplug's: the test skips as
  `state` without one). The bench board sends 0.3 s of carrier, the burst for unit 1A2B (argument 80), 1 s of carrier.
  The view's mdc.last reads 1A2B within 2 s of the burst.
"""
import time

import numpy as np
import pytest

import mdc1200
from hil_config import rig
from rfoundry_hil import skip
from test_fm_tx import fm_vfo  # noqa: F401  (the fixture)

MDC_ID = 0x0644
BENCH_ID = 0x1A2B


def need_mdc(radio, rx=False):
    v = radio.view(["aprs"])
    if v.get("mdc.built") != "1":
        skip("not_built", "built without CONFIG_MDC1200")
    if rx and v.get("mdc.rx_built") != "1":
        skip("not_built", "built without CONFIG_MDC1200_RX")
    return v


@pytest.mark.feature("mdc1200")
@pytest.mark.radio_tx
@pytest.mark.bench_service
@pytest.mark.sdr_rx
@pytest.mark.needs_switch("VFO", "FM")
def test_mdc1200_tx(fm_vfo, sdr_bench, pytestconfig):  # noqa: F811
    from test_radio_features import settings
    from test_fm_tx import set_fm
    need_mdc(fm_vfo)
    set_fm(fm_vfo, False, "none", 0)
    mhz = rig(pytestconfig, "fm-mhz")
    with settings(fm_vfo, mdc_id=MDC_ID, mdc_when=3):
        assert fm_vfo.view(["aprs"]).get("mdc.id") == f"{MDC_ID:04X}"
        with sdr_bench.lease():
            job = sdr_bench.fm_over_start(mhz, 6, bw_khz=12.5, audio=True)
            fm_vfo.link.ptt(True)
            try:
                fm_vfo.wait_for(lambda v: v.get("state") == "tx", 1.0, what="TX")
                time.sleep(2.0)
            finally:
                fm_vfo.link.ptt(False)
            fm_vfo.wait_for(lambda v: v.get("state") != "tx", timeout=3, what="TX ended")
            r = sdr_bench.fm_over_result(job)
            pcm = job.pcm.get("audio")
    assert r["segments"] == 1, f"{r['segments']} keyed segments: {r['spans']}"
    rate = 16000.0
    for sd in (job.header or {}).get("streams") or []:
        if sd.get("name") == "audio":
            rate = float(sd.get("rate", rate))
    x = np.frombuffer(bytes(pcm), dtype="<i2").astype(float)
    t0, t1 = r["spans"][0]
    pre = mdc1200.find(x, rate, mdc1200.OP_PTT_ID, mdc1200.ARG_PRE, MDC_ID)
    post = mdc1200.find(x, rate, mdc1200.OP_PTT_ID, mdc1200.ARG_POST, MDC_ID)
    print(f"segment {t0}-{t1} s, start bursts {pre}, end bursts {post}")
    burst_s = 208 / mdc1200.BAUD
    assert [f for f in pre if t0 - 0.05 <= f["t_s"] <= t0 + 0.5], f"no start burst near {t0} s: {pre}"
    assert [f for f in post if t1 - 0.5 - burst_s <= f["t_s"] <= t1], f"no end burst before {t1} s: {post}"


@pytest.mark.feature("mdc1200_rx")
@pytest.mark.rf
@pytest.mark.bench_service
@pytest.mark.bench_modem
def test_mdc1200_rx(radio, sdr_bench, pytestconfig):
    need_mdc(radio, rx=True)
    radio.go_home()
    if radio.screen() == "hotspot":
        skip("state", "the radio is in hotspot mode")
    mhz = rig(pytestconfig, "fm-mhz")
    hz = round(mhz * 1e6)
    try:
        radio.find_channel(hz, mode="fm")
    except AssertionError as e:
        skip("state", f"no FM channel on --fm-mhz: {e}")
    if radio.view(["aprs"]).get("mdc.decode") != "1":
        skip("state", f"the FM channel on {mhz} MHz doesn't decode MDC-1200: set its ID type to MDC-1200 and "
                      "Decode IDs on")
    rate = 16000
    burst = mdc1200.audio(mdc1200.OP_PTT_ID, mdc1200.ARG_PRE, BENCH_ID, rate, amplitude=0.6)
    pcm = np.concatenate((np.zeros(round(0.3 * rate)), burst, np.zeros(rate)))
    samples = np.round(pcm * 32767).astype("<i2").tobytes()
    with sdr_bench.lease():
        tx = sdr_bench.fm_tx_start(mhz, None, audio=(rate, samples))
        tx.wait()
    radio.wait_for(lambda v: v.get("mdc.last") == f"{BENCH_ID:04X}", 2.0, sections=("aprs",),
                   what=f"MDC-1200 ID {BENCH_ID:04X} heard")
