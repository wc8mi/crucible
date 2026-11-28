#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""
m17tool: M17 voice on the bench, through the firmware's own code (core/m17, core/air, core/fec, built for the host
from tools/bench/m17 into build/bench/<system>-<machine>, done here when the program is missing or older than its sources).

    m17tool.py gen OUT.dibits --src KF8S --dst WC8MI-7 --can 7 --voice IN.c2
    m17tool.py decode IN.dibits [--voice OUT.c2] [--unpacked] [--json]
    m17tool.py baseband IN.dibits OUT.raw
    m17tool.py crosscheck [--pcm IN.pcm] [--keep DIR]

gen writes a voice transmission as the firmware's transmit path builds it, from Codec 2 3200 frames (8 bytes each;
c2enc's 7-byte .c2 header is skipped). decode reads symbols through the framer and the call layer and prints the
calls and a summary; --voice writes the Codec 2 frames the calls carried. Dibit files hold four symbols a byte, the
first in bits 7-6, M17's own mapping (01 = +3, 00 = +1, 10 = -1, 11 = -3), so `m17-mod -b`'s bitstream reads as it
is. baseband writes symbols as 48 kHz 16-bit little-endian samples, 10 a symbol, through a root raised cosine
filter (alpha 0.5, the M17 specification's), the form m17-demod reads.

crosscheck runs the firmware's M17 against an independent implementation, m17-cxx-demod's m17-mod and m17-demod
(github.com/mobilinkd/m17-cxx-demod, GPL-3.0), and the Codec 2 tools c2enc and c2dec, all from PATH; none is in this
tree. It skips (exit 77) when one is missing.
  transmit: speech -> c2enc -> gen -> baseband -> m17-demod: the LSF's source, destination and CAN as sent, the end of
            the stream, and the audio m17-demod plays matching c2dec's of the frames sent (correlation 0.95 or more:
            m17-demod settles a few frames after the LSF, and Codec 2's decoder keeps state, so never sample for sample)
  receive:  speech -> m17-mod -b -> decode: one call with m17-mod's source, destination and CAN, every frame's LICH
            and the end bit, and the Codec 2 frames the same as c2enc's of the speech
"""
import argparse
import json
import math
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
SRC = os.path.join(HERE, "m17")
# One per host kind: the tree may be shared with a container (tools/docker/m17-cxx-demod/run.sh)
OUT = os.path.join(ROOT, "build", "bench", "%s-%s" % (platform.system().lower(), platform.machine().lower()))
BIN = os.path.join(OUT, "m17tool")
SPEECH = os.path.join(ROOT, "tests", "data", "voice", "ten_second_countdown.pcm")
C2_FRAME = 8
C2_HEADER = b"\xc0\xde\xc2"     # c2enc's .c2 header: magic, version, mode, flags (7 bytes)
SKIP = 77


def build():
    srcs = [os.path.join(SRC, "m17tool.c"), os.path.join(SRC, "Makefile")]
    for d in ("core/m17", "core/air", "core/fec"):
        p = os.path.join(ROOT, d)
        srcs += [os.path.join(p, f) for f in os.listdir(p) if f.endswith((".c", ".h"))]
    if not os.path.exists(BIN) or os.path.getmtime(BIN) < max(os.path.getmtime(s) for s in srcs):
        r = subprocess.run(["make", "-s", "-C", SRC, "OUT=" + OUT], capture_output=True, text=True)
        if r.returncode:
            sys.exit("m17tool: build failed\n" + r.stderr)
    return BIN


def run(args):
    r = subprocess.run([build()] + [str(a) for a in args], capture_output=True, text=True)
    if r.returncode:
        sys.exit(r.stderr.strip() or "m17tool: failed")
    return [json.loads(line) for line in r.stdout.splitlines() if line.startswith("{")]


def c2_frames(path):
    """The Codec 2 frames of a file, without c2enc's header"""
    data = open(path, "rb").read()
    if data.startswith(C2_HEADER):
        data = data[7:]
    return data[:len(data) - len(data) % C2_FRAME]


def gen(out, src, dst, can, voice):
    with tempfile.TemporaryDirectory() as tmp:
        raw = os.path.join(tmp, "voice.raw")
        open(raw, "wb").write(c2_frames(voice))
        return run(["gen", out, src, dst, can, raw])


def decode(path, voice=None, unpacked=False):
    return run(["decode", path] + ([voice] if voice else []) + (["--unpacked"] if unpacked else []))


def rrc_taps(alpha=0.5, sps=10, span=8):
    """Root raised cosine, unit gain at each symbol instant's polyphase (taps sum to sps)"""
    taps = []
    for i in range(-span * sps // 2, span * sps // 2 + 1):
        t = i / sps
        if t == 0:
            h = 1 - alpha + 4 * alpha / math.pi
        elif abs(abs(4 * alpha * t) - 1) < 1e-9:
            h = alpha / math.sqrt(2) * ((1 + 2 / math.pi) * math.sin(math.pi / (4 * alpha))
                                        + (1 - 2 / math.pi) * math.cos(math.pi / (4 * alpha)))
        else:
            h = (math.sin(math.pi * t * (1 - alpha)) + 4 * alpha * t * math.cos(math.pi * t * (1 + alpha))) / \
                (math.pi * t * (1 - (4 * alpha * t) ** 2))
        taps.append(h)
    g = sum(taps) / sps
    return [h / g for h in taps]


LEVEL = {1: 3, 0: 1, 2: -1, 3: -3}


# m17-mod's level: +-3 near +-9400 of 32767. m17-demod misses the sync at three times that, and after leading digital
# silence, even on m17-mod's own output: so no silence before the preamble
SCALE = 2223


def baseband(dibits, out, scale=SCALE, tail_s=0.1):
    """Symbols to 48 kHz samples (10 a symbol) through the RRC filter, then tail_s of silence"""
    import numpy as np
    data = np.frombuffer(open(dibits, "rb").read(), np.uint8)
    d = np.stack([(data >> s) & 3 for s in (6, 4, 2, 0)], axis=1).ravel()
    x = np.zeros(len(d) * 10)
    x[::10] = np.array([1, 3, -1, -3])[d]       # dibit 00 = +1, 01 = +3, 10 = -1, 11 = -3
    y = np.convolve(x, rrc_taps())[:len(x)] * scale
    y = np.concatenate([y, np.zeros(int(48000 * tail_s))])
    open(out, "wb").write(np.clip(np.round(y), -32768, 32767).astype("<i2").tobytes())


def audio_score(got_path, want_path):
    """got's audio against want's: the lag that lines them up (samples), and their correlation there (1 = the same)"""
    import numpy as np
    g = np.frombuffer(open(got_path, "rb").read(), "<i2").astype(float)
    w = np.frombuffer(open(want_path, "rb").read(), "<i2").astype(float)
    if not len(g) or not len(w):
        return 0, 0.0, 0
    n = 1 << (len(g) + len(w)).bit_length()
    c = np.fft.irfft(np.fft.rfft(g, n) * np.conj(np.fft.rfft(w, n)), n)
    lag = int(np.argmax(c))
    lag = lag - n if lag > n // 2 else lag
    a, r = g[max(0, lag):], w[max(0, -lag):]
    k = min(len(a), len(r))
    a, r = a[:k], r[:k]
    return lag, float(np.dot(a, r) / (np.linalg.norm(a) * np.linalg.norm(r) + 1e-9)), len(g)


def need_tools():
    missing = [t for t in ("m17-mod", "m17-demod", "c2enc", "c2dec") if not shutil.which(t)]
    try:
        import numpy  # noqa: F401
    except ImportError:
        missing.append("numpy")
    return missing


def sh(cmd, stdin=None, stdout=None):
    with open(stdin, "rb") if stdin else open(os.devnull, "rb") as i, \
            open(stdout, "wb") if stdout else open(os.devnull, "wb") as o:
        r = subprocess.run(cmd, stdin=i, stdout=o, stderr=subprocess.PIPE, timeout=300)
    return r.returncode, r.stderr.decode(errors="replace")


def crosscheck(pcm, keep=None):
    missing = need_tools()
    if missing:
        print("crosscheck: skipped, not on PATH: " + ", ".join(missing))
        return SKIP
    tmp = keep or tempfile.mkdtemp(prefix="m17x-")
    os.makedirs(tmp, exist_ok=True)
    p = lambda f: os.path.join(tmp, f)
    fails = []

    def check(ok, what):
        print(("ok    " if ok else "FAIL  ") + what)
        if not ok:
            fails.append(what)

    # Transmit: the firmware's transmission through m17-demod
    sh(["c2enc", "3200", pcm, p("speech.c2")])
    frames = c2_frames(p("speech.c2"))
    g = gen(p("tx.dibits"), "KF8S", "WC8MI-7", 7, p("speech.c2"))[-1]
    check(g["voice"] == len(frames) // C2_FRAME, "transmit: every Codec 2 frame taken (%d)" % g["voice"])
    baseband(p("tx.dibits"), p("tx.raw"))
    rc, log = sh(["m17-demod", "-l"], p("tx.raw"), p("tx_demod.pcm"))
    m = re.search(r"SRC: ([^,]+), DEST: ([^,]+),", log)
    cans = set(re.findall(r"CAN:(\d+)", log))
    check(rc == 0, "transmit: m17-demod ran")
    check(m is not None and m.group(1) == "KF8S", "transmit: LSF source KF8S (%s)" %
          (m.group(1) if m else "no LSF"))
    check(m is not None and m.group(2) == "WC8MI-7", "transmit: LSF destination WC8MI-7 (%s)" %
          (m.group(2) if m else "no LSF"))
    check(cans == {"07"}, "transmit: CAN 7 (%s)" % ",".join(sorted(cans)))
    check("STR:V/V" in log, "transmit: TYPE a voice stream")
    check("EOS" in log, "transmit: m17-demod saw the end of the stream")
    open(p("speech.raw"), "wb").write(frames)
    sh(["c2dec", "3200", p("speech.raw"), p("tx_ref.pcm")])
    # m17-demod takes a few frames to settle after the LSF, even on m17-mod's own signal, and Codec 2's decoder keeps
    # state: so its audio is c2dec's from a few frames in, close but never sample for sample
    lag, corr, n = audio_score(p("tx_demod.pcm"), p("tx_ref.pcm"))
    want = len(frames) // C2_FRAME * 160
    check(corr >= 0.95, "transmit: m17-demod's audio is c2dec's of the frames sent (correlation %.3f)" % corr)
    check(n >= 0.85 * want, "transmit: m17-demod played the speech (%d of %d samples)" % (n, want))

    # Receive: m17-mod's transmission through the firmware
    rc, _ = sh(["m17-mod", "-S", "WC8MI", "-D", "KF8S", "-C", "3", "-b"], pcm, p("mod.bin"))
    check(rc == 0, "receive: m17-mod ran")
    ev = decode(p("mod.bin"), p("rx.c2"))
    starts = [e for e in ev if e["ev"] == "call_start"]
    st = ev[-1]["call"]
    check(len(starts) == 1, "receive: one call (%d)" % len(starts))
    if starts:
        c = starts[0]
        check((c["src"], c["dst"], c["can"]) == ("WC8MI", "KF8S", 3),
              "receive: source WC8MI, destination KF8S, CAN 3 (%s, %s, %d)" % (c["src"], c["dst"], c["can"]))
        check(c["type"] == 0x0001 | 0x0004 | 3 << 7, "receive: TYPE a voice stream (0x%04x)" % c["type"])
        check(not c["late"], "receive: the call began at its LSF")
    ends = [e for e in ev if e["ev"] == "call_end"]
    check(bool(ends) and ends[0]["last_fn"] & 0x8000, "receive: the last frame carried FN's end bit")
    check(st["lsf_fail"] == 0 and st["lich_fail"] == 0 and st["fn_gaps"] == 0 and st["fec_bits"] == 0,
          "receive: no LSF, LICH or FN errors, no bits corrected")
    rx = open(p("rx.c2"), "rb").read()
    check(rx[:len(frames)] == frames, "receive: the Codec 2 frames are c2enc's of the speech (%d of %d)" %
          (len(frames) // C2_FRAME, len(rx) // C2_FRAME))

    if not keep:
        shutil.rmtree(tmp)
    print("crosscheck: %s" % ("passed" if not fails else "%d failed" % len(fails)))
    return 1 if fails else 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0], formatter_class=argparse.RawTextHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    g = sub.add_parser("gen")
    g.add_argument("out")
    g.add_argument("--src", default="N0CALL")
    g.add_argument("--dst", default="ALL")
    g.add_argument("--can", type=int, default=0)
    g.add_argument("--voice", required=True)
    d = sub.add_parser("decode")
    d.add_argument("input")
    d.add_argument("--voice")
    d.add_argument("--unpacked", action="store_true")
    d.add_argument("--json", action="store_true")
    b = sub.add_parser("baseband")
    b.add_argument("input")
    b.add_argument("out")
    x = sub.add_parser("crosscheck")
    x.add_argument("--pcm", default=SPEECH)
    x.add_argument("--keep")
    a = ap.parse_args()
    if a.cmd == "gen":
        print(json.dumps(gen(a.out, a.src, a.dst, a.can, a.voice)[-1]))
    elif a.cmd == "decode":
        ev = decode(a.input, a.voice, a.unpacked)
        for e in ev:
            print(json.dumps(e) if a.json or e["ev"] == "stats" else
                  "%s %s > %s CAN %s%s" % (e["ev"], e.get("src", ""), e.get("dst", ""), e.get("can", ""),
                                          " (late)" if e.get("late") else "") if "src" in e else e["ev"])
        return 0 if any(e["ev"] == "call_start" for e in ev) else 1
    elif a.cmd == "baseband":
        baseband(a.input, a.out)
    elif a.cmd == "crosscheck":
        return crosscheck(a.pcm, a.keep)
    return 0


if __name__ == "__main__":
    sys.exit(main())
