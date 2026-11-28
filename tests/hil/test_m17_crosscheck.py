# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""M17 against an independent implementation, on the test host: no radio and no bench. tools/bench/m17tool.py runs the
firmware's transmit and receive code (built for the host) against m17-cxx-demod's m17-mod and m17-demod
(github.com/mobilinkd/m17-cxx-demod, GPL-3.0) and the Codec 2 tools c2enc and c2dec. They are not in this tree: the
test is skipped (bench) when one is not on PATH. docs/spec/m17.md 7.5 says how to build them."""
import os
import shutil
import tempfile

from rfoundry_hil import skip

import m17tool


def test_m17tool_round_trip():
    """The bench tool's own transmission through its own receiver: the frames as sent"""
    if not shutil.which("make") or not (shutil.which("cc") or os.environ.get("CC")):
        skip("bench", "no C compiler or make for tools/bench/m17")
    with tempfile.TemporaryDirectory() as tmp:
        voice = bytes((i * 37 + 11) & 0xFF for i in range(8 * 50))     # 50 made-up Codec 2 frames
        open(os.path.join(tmp, "v.raw"), "wb").write(voice)
        g = m17tool.gen(os.path.join(tmp, "tx.dibits"), "KF8S", "WC8MI-7", 7, os.path.join(tmp, "v.raw"))[-1]
        # The voice ran out with its last stream frame already sent: the end bit goes on one more, of silence
        assert g["voice"] == 50 and g["frames"] == 26
        ev = m17tool.decode(os.path.join(tmp, "tx.dibits"), os.path.join(tmp, "rx.raw"))
        starts = [e for e in ev if e["ev"] == "call_start"]
        assert [(e["src"], e["dst"], e["can"], e["late"]) for e in starts] == [("KF8S", "WC8MI-7", 7, False)]
        assert [e["last_fn"] for e in ev if e["ev"] == "call_end"] == [0x8000 | 25]
        st = ev[-1]["call"]
        assert (st["lsf_fail"], st["lich_fail"], st["fn_gaps"], st["fec_bits"]) == (0, 0, 0, 0)
        silence = bytes.fromhex("010009439ce42108")    # Codec 2 3200 on silence (core/m17/m17_voice.c)
        assert open(os.path.join(tmp, "rx.raw"), "rb").read() == voice + 2 * silence


def test_m17_crosscheck():
    """The firmware's transmission decoded by m17-demod, and m17-mod's by the firmware"""
    missing = m17tool.need_tools()
    if missing:
        skip("bench", "not on PATH: " + ", ".join(missing))
    assert m17tool.crosscheck(m17tool.SPEECH) == 0
