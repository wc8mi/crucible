#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""stub/stubtool.py's frame body read (read_body, FRAME_IDLE): a reply carried at 2 KB/s in 64-byte chunks arrives whole
with one slow link note; one that pauses 3 s halfway (Chrome on macOS; the stub from version 6 waits 10 s) arrives
whole with one pause note; a line that goes quiet halfway fails as short within the inactivity time and says it
stalled. The old fixed deadline (0.5 s + 0.2 ms a byte) failed the first two. Run by `make -C tests/host`."""
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "stub"))
import stubtool  # noqa: E402

N = 4103


class TricklePort:
    """header + body, the body in chunk-byte pieces at rate bytes/s, stopping after stop_at bytes of it."""

    def __init__(self, rate=2000, chunk=64, stop_at=N, pause_at=None, pause=0.0):
        self.body = bytes((i * 7 + 3) & 0xFF for i in range(N))
        self.data = bytes([0x02, 0x05, N >> 8, N & 0xFF, sum(self.body) & 0xFF, 0x03]) + self.body[:stop_at]
        self.rate, self.chunk, self.timeout = rate, chunk, 0.02
        self.t0 = time.monotonic()
        self.pos = 0
        self.pause_at, self.pause = pause_at, pause   # no byte after pause_at body bytes for pause s

    def ready(self):
        """the bytes delivered by now: the header at once, the body chunk by chunk"""
        t = time.monotonic() - self.t0
        if self.pause_at is not None:
            at = self.pause_at / self.rate
            t = min(t, at) if t < at + self.pause else t - self.pause
        chunks = int(t * self.rate / self.chunk)
        return min(len(self.data), 6 + chunks * self.chunk)

    def read(self, n):
        end = time.monotonic() + self.timeout
        while self.ready() <= self.pos and time.monotonic() < end:
            time.sleep(0.002)
        out = self.data[self.pos:min(self.pos + n, self.ready())]
        self.pos += len(out)
        return out

    def write(self, b):
        pass

    def reset_input_buffer(self):
        pass


def main():
    fails = 0

    def check(ok, what):
        nonlocal fails
        if not ok:
            fails += 1
            print("FAIL " + what)

    log = []
    port = TricklePort()
    radio = stubtool.Radio(port, log=log.append)
    t0 = time.monotonic()
    status, body = radio.read_frame(3.0)
    took = time.monotonic() - t0
    check(status == 0x05 and body == port.body, "a 2 KB/s frame arrives whole")
    check(took > 0.5 + N * 0.0002, "slower than the old fixed deadline (%.2f s)" % took)
    check(sum(m.startswith("slow link:") for m in log) == 1, "one slow link note: %r" % log)

    check(stubtool.FRAME_IDLE > 10.0, "the host waits longer than the stub's 10 s IN wait (%.1f s)" % stubtool.FRAME_IDLE)

    log = []
    port = TricklePort(rate=64000, pause_at=2048, pause=3.0)
    status, body = stubtool.Radio(port, log=log.append).read_frame(3.0)
    check(status == 0x05 and body == port.body, "a frame that pauses 3 s halfway arrives whole")
    paused = [m for m in log if m.startswith("the link paused ")]
    check(len(paused) == 1 and " after 2048 of 4103 bytes" in paused[0] and 2900 <= int(paused[0].split()[3]) < 3700,
          "one pause note, measured: %r" % log)
    check(not any(m.startswith("slow link:") for m in log), "a pause is not called a slow link: %r" % log)

    idle, stubtool.FRAME_IDLE = stubtool.FRAME_IDLE, 1.5    # a short limit here, so the check stays quick
    log = []
    radio = stubtool.Radio(TricklePort(rate=64000, stop_at=2048), log=log.append)
    t0 = time.monotonic()
    try:
        radio.read_frame(3.0)
        check(False, "a stalled frame fails")
    except stubtool.FrameError as e:
        took = time.monotonic() - t0
        check("frame short (2048 of 4103 bytes)" in str(e), "short: %s" % e)
        check(stubtool.FRAME_IDLE <= took < stubtool.FRAME_IDLE + 0.7, "within the inactivity time (%.2f s)" % took)
    stalled = [m for m in log if m.startswith("stalled after 2048 of 4103 bytes (no byte for ")]
    check(len(stalled) == 1 and not any(m.startswith("slow link:") for m in log), "the stall is logged as one: %r" % log)
    stubtool.FRAME_IDLE = idle

    log = []
    stubtool.Radio(TricklePort(rate=10_000_000, chunk=N), log=log.append).read_frame(3.0)
    check(not any(m.startswith("slow link:") for m in log), "a fast frame is not noted: %r" % log)

    print("stubtool_frame_check: %s" % ("all passed" if not fails else "%d failures" % fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
