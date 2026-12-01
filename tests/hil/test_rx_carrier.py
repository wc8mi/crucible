# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Read the carrier diagnostic in the radio's current mode without tuning it or sending RF."""
import pytest

from rfoundry_hil import skip


@pytest.mark.feature("rx_carrier_diag")
@pytest.mark.needs_switch("RX_CARRIER_DIAG")
def test_rx_carrier_view(radio):
    v = radio.view(["air"])
    if v.get("rxcarrier.built") != "1":
        skip("not_built", "built without CONFIG_RX_CARRIER_DIAG")
    assert v["rxcarrier.valid"] in ("0", "1")
    fields = ["rxcarrier.source", "rxcarrier.low", "rxcarrier.high", "rxcarrier.age_us"]
    if v["rxcarrier.valid"] == "0":
        assert not any(key in v for key in fields)
        return
    source, low, high, age = (v[key] for key in fields)
    if source == "phase-extrema":
        assert -8192 <= int(low) < int(high) <= 8191
        assert 0 <= int(age) <= 120000
    else:
        assert source == "sync-levels-q4"
        assert -32 * 16 <= int(low) < int(high) <= 31 * 16
        assert int(age) >= 0
