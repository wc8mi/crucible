# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""DB25-D audio bench session (docs/spec/hardware-db25d.md 3.4): why FM receive is quiet at the top volume step, and
why the mic speaker's enable (PTA15 low) darkens the backlight. Receive only, nothing transmits. Opt-in: a person at
the radio (--manual -s). The radio's board's own test: skipped other_board on any other radio.

Every step pokes registers and pins through CHIP_REG (debuglink.md 3.24; the DB25-D's chips in hardware-db25d.md
4.2: 0 the main BK4819, 2 the HR_C7000, 3 its codec, 4 the SoC's pins (page 0) and IO mux bits (page 1)), and puts
each one back as it found it, also when the step fails. The radio's own next set-up of a register would overwrite a
poke, so nothing in between changes the channel or the volume.

The source: the FM VFO on --fm-mhz with the squelch held open (monitor), at the top volume step. A steady signal there
(a 1 kHz tone at 3 kHz deviation from a signal generator, or another radio the person keys themselves) gives
comparable levels; with none, the receiver's noise serves. Levels: with --microphone (the bench microphone at the
speaker) each step records SECONDS and prints its level against the reference in dB; without one the person hears
the reference, then the step, and presses a key (not PTT) if the step is louder.

- test_fm_gain2_top: the BK4819's AF RX gain 2 (0x48 bits 9:4) from the stock 59 to 63, about +2 dB.
- test_fm_line_out_route: the main chip's AF through the HR_C7000 (its FM receive mode, AUDIO_CONTROL b6) and the
  codec line out (PTC18 low), at line out gains 0, +6 and +12 dB, with the main chip's AF gain as it is and at the
  stock digital level (0x48 nibble 4).
- test_fm_path_selects: the four levels of PTB14 / PTB15 with the squelch open (the radio's own: PTB14 high, PTB15
  low).
- test_backlight_pta15: PTA15 low with its pad as found, then with IO_DIPLEX0 bit 17 set (the pad a GPIO, not PWM0's):
  the person says whether the backlight went dark each time.

Pass: every step ran and put back what it changed (each register and pin read back as found). The results are the
levels and answers printed, for hardware-db25d.md and the u57 / u58 cards: no level is a pass limit.
"""
import contextlib
import time

import pytest

from hil_config import rig
from rfoundry_hil import DebugLinkError, as_int, skip

SECONDS = 4.0       # one level: the reference or a step
MAIN, MODEM, CODEC, SOC = 0, 2, 3, 4

# HR_C7000 registers (drivers/modem/hrc7000/hrc7000.h), as CHIP_REG chip 2 (page, register) = (offset >> 8, offset & 0xFF)
AUDIO_CONTROL, WORK_MODE, FM_BANDWIDTH, FM_DEV_COEF = 0x080, 0x100, 0x500, 0x504
AUDIO_FM_PLAY = 1 << 6
CODEC_CR_DAC, CODEC_GCR_DACL = 0x0D, 0x1F
# Pins (boards/db25d/pins.h)
PTA15, PTA24, PTB14, PTB15, PTC18 = 0x0F, 0x18, 0x2E, 0x2F, 0x52
DIPLEX0_PTA15_GPIO = 17     # IO mux bit (IO_DIPLEX0 bit 17): 1 = PTA15 a GPIO, 0 = PWM0's pad
# The modem's FM filters for the line out route: 12.5 kHz (the debug link shows no channel bandwidth). Set True for a
# 25 kHz signal
WIDE = False


def _dac_code(db):
    """GCR_DACL bits 5:0 for a line out gain: 0..31 = 0..-31 dB, 32..63 = +32..+1 dB (hrc7000_dac_code)"""
    return -db if db <= 0 else 64 - db


class Pokes:
    """Register and pin writes with what each held first; put back in reverse order (restore())."""

    def __init__(self, link):
        self.link, self.saved = link, []

    def _rw(self, chip, page, reg, value=None):
        return self.link.chip_reg(chip, reg, value, page=page)

    def read(self, chip, page, reg):
        return self._rw(chip, page, reg)

    def write(self, chip, page, reg, value):
        if not any(s[:3] == (chip, page, reg) for s in self.saved):
            self.saved.append((chip, page, reg, self.read(chip, page, reg)))
        return self._rw(chip, page, reg, value)

    def modem(self, off, value=None):
        return self.read(MODEM, off >> 8, off & 0xFF) if value is None else self.write(MODEM, off >> 8, off & 0xFF, value)

    def restore(self):
        bad = []
        for chip, page, reg, old in reversed(self.saved):
            back = self._rw(chip, page, reg, old)
            mask = 0x7FFFFFFF if (chip, page, reg) == (MODEM, 0, AUDIO_CONTROL) else 0xFFFFFFFF  # b31: FIFO full, a status
            if back & mask != old & mask:
                bad.append(f"chip {chip} page {page} reg 0x{reg:02X}: 0x{back:X}, was 0x{old:X}")
        self.saved = []
        assert not bad, "not put back: " + "; ".join(bad)


class Listener:
    """The bench microphone's levels, or the person's ear."""

    def __init__(self, radio, mic):
        self.radio, self.mic, self.ref = radio, mic, None

    def _level(self):
        import numpy as np
        from test_speaker_ear import _levels
        p, path = self.mic.start(SECONDS)
        return float(np.median(_levels(self.mic.finish(p, path))))

    def reference(self, what):
        if self.mic is not None:
            self.ref = self._level()
            print(f"reference, {what}: {self.ref:.1f} dBFS", flush=True)
        else:
            print(f"\n>>> Reference: {what}. Listen for {SECONDS:.0f} s", flush=True)
            time.sleep(SECONDS)

    def step(self, what):
        """dB over the reference (microphone), or True / False: the person heard it louder"""
        if self.mic is not None:
            lv = self._level()
            print(f"{what}: {lv:.1f} dBFS, {lv - self.ref:+.1f} dB", flush=True)
            return lv - self.ref
        return _ask(self.radio, f"{what}: louder than the reference?")


def _keys(radio):
    return as_int(radio.link.view(["link"]).get("input.raw_keys"), 0)


def _ask(radio, question, seconds=10.0):
    end = time.monotonic() + 5
    while _keys(radio) != 0 and time.monotonic() < end:
        time.sleep(0.1)
    print(f"\n>>> {question} Press any key except PTT for yes; press nothing for no ({seconds:.0f} s)", flush=True)
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if _keys(radio) != 0:
            print("    yes", flush=True)
            return True
        time.sleep(0.1)
    print("    no", flush=True)
    return False


@pytest.fixture(scope="module")
def listener(radio, pytestconfig, tmp_path_factory):
    if pytestconfig.getoption("--microphone", default=None) is None:
        return Listener(radio, None)
    import shutil
    from test_speaker import Microphone
    if not shutil.which("arecord"):
        skip("no_hw", "arecord (alsa-utils) isn't installed")
    return Listener(radio, Microphone(rig(pytestconfig, "microphone"), str(tmp_path_factory.mktemp("audio_session"))))


@pytest.fixture
def pokes(radio):
    p = Pokes(radio.link)
    try:
        p.read(MODEM, 0, AUDIO_CONTROL)
    except DebugLinkError:
        skip("not_built", "firmware without CHIP_REG on the HR_C7000 (chip 2)")
    yield p
    p.restore()


@contextlib.contextmanager
def _fm_open(radio, pytestconfig):
    """The FM VFO on --fm-mhz, the squelch held open, the top volume step; all given back after"""
    hz = round(rig(pytestconfig, "fm-mhz") * 1e6)
    L = radio.link
    f = L.view(["features"])
    vmax, old = as_int(f.get("volume.max"), 16), as_int(f.get("volume.step"), 8)
    with radio.vfo_session():
        L.vfo_set(hz)
        radio.wait_for(lambda v: v.get("rx_hz") == str(hz) and v.get("mode") == "fm", what="VFO tuned")
        L.volume(vmax)
        L.monitor(True)
        radio.wait_for(lambda v: v.get("monitor") == "1", 3, what="the squelch held open")
        time.sleep(0.5)
        try:
            yield
        finally:
            L.monitor(False)
            L.volume(old)


def _state(p):
    """The audio path as found, printed for the record"""
    r48 = p.read(MAIN, 0, 0x48)
    print(f"main 0x47=0x{p.read(MAIN, 0, 0x47):04X} 0x48=0x{r48:04X} (gain1 {(r48 >> 10) & 3}, gain2 {(r48 >> 4) & 0x3F}, "
          f"DAC {r48 & 0xF}); modem WORK_MODE=0x{p.modem(WORK_MODE):X} AUDIO_CONTROL=0x{p.modem(AUDIO_CONTROL):X}; "
          f"codec CR_DAC=0x{p.read(CODEC, 0, CODEC_CR_DAC):02X} GCR_DACL=0x{p.read(CODEC, 0, CODEC_GCR_DACL):02X}; "
          f"PTA15 {p.read(SOC, 0, PTA15)} PTA24 {p.read(SOC, 0, PTA24)} PTB14 {p.read(SOC, 0, PTB14)} "
          f"PTB15 {p.read(SOC, 0, PTB15)} PTC18 {p.read(SOC, 0, PTC18)}; IO_DIPLEX0 b17 {p.read(SOC, 1, 17)} "
          f"b18 {p.read(SOC, 1, 18)}", flush=True)
    return r48


@pytest.mark.manual
@pytest.mark.feature("fm", optional=True, owner="listen to FM receive at the top volume step, or put the bench microphone at the speaker")
def test_fm_gain2_top(radio, pokes, listener, pytestconfig):
    with _fm_open(radio, pytestconfig):
        r48 = _state(pokes)
        listener.reference("FM at the top volume step, as the radio sets it")
        pokes.write(MAIN, 0, 0x48, (r48 & ~0x03F0) | (63 << 4))
        listener.step("0x48 gain2 63")
        pokes.restore()
        assert pokes.read(MAIN, 0, 0x48) == r48


@pytest.mark.manual
@pytest.mark.feature("fm", optional=True, owner="listen to FM receive at the top volume step, or put the bench microphone at the speaker")
def test_fm_line_out_route(radio, pokes, listener, pytestconfig):
    with _fm_open(radio, pytestconfig):
        r48 = _state(pokes)
        listener.reference("FM at the top volume step, the main chip's own route (PTC18 high)")
        # The modem's FM receive (hrc7000_fm_rx): bandwidth and de-emphasis, the FM audio to the codec, FM mode
        pokes.modem(FM_BANDWIDTH, 0x4F if WIDE else 0x40)
        pokes.modem(FM_DEV_COEF, 0x40A20 if WIDE else 0x40A25)
        pokes.modem(AUDIO_CONTROL, pokes.modem(AUDIO_CONTROL) | AUDIO_FM_PLAY)
        pokes.modem(WORK_MODE, 0x80)
        pokes.write(CODEC, 0, CODEC_CR_DAC, pokes.read(CODEC, 0, CODEC_CR_DAC) & 0x7F)     # line out not muted
        for af in ("as set", "stock digital (nibble 4)"):
            if af != "as set":
                pokes.write(MAIN, 0, 0x48, (r48 & ~0xF) | 4)
            for db in (0, 6, 12):
                pokes.write(CODEC, 0, CODEC_GCR_DACL, 0x80 | _dac_code(db))
                pokes.write(SOC, 0, PTC18, 0)
                listener.step(f"line out route, main AF {af}, line out {db:+d} dB")
        pokes.restore()


@pytest.mark.manual
@pytest.mark.feature("fm", optional=True, owner="listen to FM receive at the top volume step, or put the bench microphone at the speaker")
def test_fm_path_selects(radio, pokes, listener, pytestconfig):
    with _fm_open(radio, pytestconfig):
        _state(pokes)
        listener.reference("FM at the top volume step, PTB14 high, PTB15 low (the radio's own)")
        for b14, b15 in ((0, 0), (1, 1), (0, 1)):
            pokes.write(SOC, 0, PTB14, b14)
            pokes.write(SOC, 0, PTB15, b15)
            listener.step(f"PTB14 {b14}, PTB15 {b15}")
        pokes.restore()


@pytest.mark.manual
@pytest.mark.feature("speaker_route", owner="watch the backlight while PTA15 goes low")
def test_backlight_pta15(radio, pokes):
    v = radio.view(["link"])
    print(f"backlight {v.get('ui.backlight')} on the panel {v.get('ui.backlight_level')}", flush=True)
    radio.wait_for(lambda v: v.get("ui.backlight_ramp", "0") == "0", 5, sections=("link",), what="no backlight ramp")
    _state(pokes)
    pad = pokes.read(SOC, 1, DIPLEX0_PTA15_GPIO)
    assert pokes.read(SOC, 0, PTA15) == 1, "PTA15 isn't high (the mic speaker off) to start with"
    answers = {}
    pokes.write(SOC, 0, PTA15, 0)
    answers["pad as found"] = _ask(radio, f"PTA15 low, IO_DIPLEX0 bit 17 = {pad} as found: did the backlight go dark?")
    pokes.write(SOC, 0, PTA15, 1)
    time.sleep(1.0)
    if pad == 0:
        pokes.write(SOC, 1, DIPLEX0_PTA15_GPIO, 1)
        pokes.write(SOC, 0, PTA15, 0)
        answers["pad a GPIO"] = _ask(radio, "PTA15 low, IO_DIPLEX0 bit 17 = 1 (a GPIO): did the backlight go dark?")
        pokes.write(SOC, 0, PTA15, 1)
    print(f"backlight dark: {answers}", flush=True)
    pokes.restore()
