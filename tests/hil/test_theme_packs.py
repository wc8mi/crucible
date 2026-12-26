# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Theme packs on the radio (docs/spec/theme-packs.md): the theme area read over CPS-fast. Nothing transmits and
nothing is written unless --allow-codeplug-write, which saves the sample pack and puts the area back."""

import os

import pytest

import rfoundry_hil

SAMPLE = os.path.join(os.path.dirname(__file__), "..", "..", "themes", "radio-theme-presets.json")


def theme_radio(radio):
    if "THEME_PACK" not in radio.features():
        rfoundry_hil.skip("not_built", "firmware without THEME_PACK in VERSION features=")


@pytest.mark.feature("theme_packs")
def test_theme_area_reads(radio):
    theme_radio(radio)
    assert "settings.theme_pack" in radio.view(["settings"])
    import cps_fast
    with radio.released() as port:
        link = cps_fast.open_link(port=port, timeout=3.0)
        try:
            assert link.info()["theme"] == cps_fast.BLOCK
            assert len(link.read_theme()) == cps_fast.BLOCK
        finally:
            link.close()


@pytest.mark.feature("theme_packs")
@pytest.mark.codeplug_write
def test_theme_pack_write(radio):
    theme_radio(radio)
    import cps_fast
    import theme_pack
    pack = theme_pack.load(SAMPLE)
    with radio.released() as port:
        link = cps_fast.open_link(port=port, timeout=3.0)
        try:
            before = link.read_theme()
            try:
                link.write_theme(pack)
                assert link.read_theme()[:len(pack)] == pack
                link.write_theme(None)
                assert link.read_theme() == cps_fast.BLANK
            finally:
                if before == cps_fast.BLANK:
                    link.write_theme(None)
                else:
                    length = theme_pack.HEADER.size + theme_pack.HEADER.unpack_from(before)[3]
                    link.write_theme(before[:length])
        finally:
            link.close()
