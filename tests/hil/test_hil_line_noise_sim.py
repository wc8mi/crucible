# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The line-noise test's own steps over the real DebugLink and a simulated radio: the burst starts past the firmware's
quiet gate after the last debug frame, the baud rate comes back, and the link still works. No radio: these run
anywhere."""
from types import SimpleNamespace

import pytest

import rfoundry_debug as D
import test_ptt_host_traffic as noise
from test_hil_round7_sim import UID, RadioPort

QUIET_MS = 50       # drivers/input/sharedptt: SHARED_PTT_QUIET_MS


class Line(RadioPort):
    """A local serial device: every frame and every noise burst is logged with the sim's time"""
    baudrate = 115200

    def __init__(self, fail):
        super().__init__(dedicated=True)
        self.now, self.log, self.fail = 0.0, [], fail

    def write(self, data):
        if data[:1] == b"\x55":
            assert self.baudrate == noise.NOISE_BAUD
            self.log.append((self.now, "noise"))
            if self.fail:
                raise OSError(5, "Input/output error")
            return len(data)
        assert self.baudrate == 115200
        self.log.append((self.now, data[2]))
        return super().write(data)

    def flush(self):
        pass

    def reset_input_buffer(self):
        self.out.clear()

    def sleep(self, s):
        self.now += s


@pytest.mark.parametrize("fail", [False, True])
def test_the_burst_starts_a_quiet_interval_after_the_last_frame_with_a_renewal_due(monkeypatch, fail):
    wire = Line(fail)
    monkeypatch.setattr(D.serial, "Serial", Line)
    link = D.DebugLink(s=wire)
    link.gate(True, uid=UID)
    link.secure(True, {"uid": UID, "txlim": "block", "n": 0, "test": True, "hz": (), "uptime_ms": wire.uptime_ms})
    link.want_hold()
    link.acquire()
    taken = len(wire.frames(D.LINK_HOLD))
    reads = []

    def core():
        seen = link.view(["core"])
        reads.append(None)
        if len(reads) == 2:                 # the hold grows old between the last read and the diagnostic mode
            link._hold_t -= link.HOLD_REFRESH_S + 1
        return seen
    radio = SimpleNamespace(link=link, core=core, ping=link.ping, tx_gate=lambda on: True)
    monkeypatch.setattr(noise, "NOISE_RUNS", 1)
    monkeypatch.setattr(noise, "ptt_downs", lambda r: 0)
    monkeypatch.setattr(noise, "time", SimpleNamespace(sleep=wire.sleep))
    run = lambda: noise.test_line_noise_no_ptt(radio, SimpleNamespace(getoption=lambda name: True))
    if fail:
        with pytest.raises(OSError):
            run()
    else:
        run()

    at = [what for _, what in wire.log].index("noise")
    assert len(wire.frames(D.LINK_HOLD)) == taken + 1, "the renewal went out, before the burst"
    assert D.LINK_HOLD in [what for _, what in wire.log[:at]][-4:]
    assert (wire.log[at][0] - wire.log[at - 1][0]) * 1000 >= 2 * QUIET_MS
    assert wire.baudrate == 115200 and not wire.frames(D.PTT)
    link.ping()
    link.close()
    assert wire.closed and not wire.held
