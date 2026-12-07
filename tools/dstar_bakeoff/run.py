#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The D-STAR codec bake-off (docs/crucible/dstar-codec-comparison.md). Host only: no radio, no RF.

Builds bakeoff.c with the codecs it is given, makes the test inputs, encodes each with every encoder, hits the frames
with random bit errors (the same flips for every encoder), decodes with every decoder and scores the result against
the input: log-spectral distance, segmental SNR, level and, when the visqol-python package is there, ViSQOL speech
MOS-LQO. Writes results.json, results.md and a blind listening set (WAVs named by letter, the key in its own file)
into --out, which must be outside the tree: the audio is never committed.

    uv run --no-project --with numpy --with scipy --with visqol-python python3 tools/dstar_bakeoff/run.py \\
        --out ~/ci-logs/dstar-bakeoff --ambe-dstar <ambe_dstar dir> --ambe-dstar-lib <libambe_dstar.a> \\
        --mbelib <mbelib source dir>

--ambe-dstar and --mbelib are optional; without them only the codecs built in are run. Nothing here depends on
either at build time of this tree.
"""
import argparse
import json
import os
import platform
import random
import subprocess
import sys
import tempfile
import wave
import zlib

import numpy as np

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
FS = 8000
FL = 160
FB = 9
BERS = [0.0, 0.01, 0.03, 0.05]


def sh(cmd, **kw):
    return subprocess.run(cmd, check=True, **kw)


def hide_symbols(lib, keep_prefix, out_obj, work):
    """One relocatable object from a static library, exporting only symbols that start with keep_prefix, so its
    internals cannot clash with this tree's (ambe_dstar's fec_golay23_decode does)."""
    ax = os.path.join(work, "ax")
    os.makedirs(ax, exist_ok=True)
    sh(["ar", "x", os.path.abspath(lib)], cwd=ax)
    objs = sorted(os.path.join(ax, f) for f in os.listdir(ax) if f.endswith(".o"))
    if platform.system() == "Darwin":
        syms = subprocess.run(["nm", "-gU"] + objs, capture_output=True, text=True, check=True).stdout.split()
        keep = sorted({s for s in syms if s.startswith("_" + keep_prefix)})
        lst = os.path.join(work, "export.txt")
        with open(lst, "w") as f:
            f.write("\n".join(keep) + "\n")
        sh(["ld", "-r", "-o", out_obj, "-exported_symbols_list", lst] + objs)
    else:
        sh(["ld", "-r", "-o", out_obj] + objs)
        sh(["objcopy", "--wildcard", "--keep-global-symbol=" + keep_prefix + "*", out_obj])


def build(args, work):
    exe = os.path.join(work, "bakeoff")
    core = os.path.join(ROOT, "core")
    srcs = [os.path.join(core, "mbe", f) for f in sorted(os.listdir(os.path.join(core, "mbe"))) if f.endswith(".c")]
    srcs += [os.path.join(core, "fec", f) for f in sorted(os.listdir(os.path.join(core, "fec")))
        if f.endswith(".c") and "rxseen" not in f]
    cmd = ["cc", "-std=gnu99", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", "-I" + core,
        "-D__attribute__(x)=", "-DCONFIG_MBE2400=1", "-o", exe, os.path.join(os.path.dirname(__file__), "bakeoff.c")]
    extra = []
    codecs = {"enc": ["rf"], "dec": ["rf"]}
    if args.ambe_dstar:
        obj = os.path.join(work, "ambe_dstar_hidden.o")
        hide_symbols(args.ambe_dstar_lib, "dstar_", obj, work)
        cmd += ["-DHAVE_MUTARA", "-I" + os.path.join(args.ambe_dstar, "lib")]
        extra.append(obj)
        codecs["enc"].append("mutara")
        codecs["dec"] += ["mutara", "mutara-q"]
    if args.mbelib:
        cmd += ["-DHAVE_MBELIB", "-I" + args.mbelib]
        for f in ("ambe3600x2400", "ecc", "mbelib"):
            o = os.path.join(work, "mbelib_" + f + ".o")
            sh(["cc", "-O2", "-w", "-I" + args.mbelib, "-c", os.path.join(args.mbelib, f + ".c"), "-o", o])
            extra.append(o)
        codecs["dec"].append("mbelib")
    sh(cmd + srcs + extra + ["-lm"])
    return exe, codecs


def read_pcm(path):
    return np.fromfile(path, dtype="<i2").astype(np.float64)


def write_pcm(path, x):
    np.clip(np.round(x), -32768, 32767).astype("<i2").tofile(path)


def write_wav(path, x, fs=FS):
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(fs)
        w.writeframes(np.clip(np.round(x), -32768, 32767).astype("<i2").tobytes())


def dbfs(rms):
    return 20 * np.log10(max(rms, 1e-9) / 32768)


def tone(freqs, n, level_db):
    t = np.arange(n) / FS
    a = 32768 * 10 ** (level_db / 20) * np.sqrt(2)
    return sum(a * np.sin(2 * np.pi * f * t) for f in freqs)


def make_inputs(d):
    """The voice set plus synthesized hard cases, as 8 kHz s16le .pcm files"""
    voice = os.path.join(ROOT, "tests", "data", "voice")
    tx = read_pcm(os.path.join(voice, "test_transmission.pcm"))
    cd = read_pcm(os.path.join(voice, "ten_second_countdown.pcm"))
    rng = np.random.default_rng(20261203)
    rms = np.sqrt(np.mean(cd ** 2))
    ins = {
        "transmission": (tx, True),
        "countdown": (cd, True),
        # speech in white noise at 10 dB SNR
        "noisy": (cd + rng.normal(0, rms / np.sqrt(10), cd.size), True),
        # 30 dB below the set's level
        "quiet": (cd * 10 ** (-30 / 20), True),
        # peaks at -0.1 dBFS
        "nearclip": (cd * (32767 * 10 ** (-0.1 / 20) / np.max(np.abs(cd))), True),
    }
    digits = {"1": (697, 1209), "5": (770, 1336), "9": (852, 1477), "0": (941, 1336), "#": (941, 1477),
        "2": (697, 1336), "8": (852, 1336)}
    x = []
    for k in "1590#28":
        x += [tone(digits[k], 800, -13), np.zeros(800)]
    ins["dtmf"] = (np.concatenate(x), False)
    n = 3 * FS
    t = np.arange(n) / FS
    f0, f1 = 300.0, 3400.0
    k = np.log(f1 / f0) / (n / FS)
    sweep = 32768 * 10 ** (-10 / 20) * np.sqrt(2) * np.sin(2 * np.pi * f0 * (np.exp(k * t) - 1) / k)
    ins["tones"] = (np.concatenate([tone([1000], FS, -10), np.zeros(FS // 2), sweep]), False)
    paths = {}
    for name, (sig, speech) in ins.items():
        sig = sig[: sig.size // FL * FL]
        p = os.path.join(d, name + ".pcm")
        write_pcm(p, sig)
        paths[name] = (p, speech)
    return paths


def bit_errors(frames, ber, seed):
    """A mask of flips for frames x 9 bytes: each of the 72 bits flips with probability ber"""
    if ber == 0:
        return np.zeros((frames, FB), np.uint8)
    rng = np.random.default_rng(seed)
    bits = rng.random((frames, FB * 8)) < ber
    return np.packbits(bits.reshape(frames, FB, 8)[:, :, ::-1], axis=2).reshape(frames, FB)


def envelope(x, w=80):
    e = np.convolve(np.abs(x), np.ones(w) / w, "same")
    return e - e.mean()


def delay(ref, out, maxlag=1200):
    """The decoder's delay in samples, from the speech envelopes"""
    a, b = envelope(ref), envelope(out)
    n = min(a.size, b.size) - maxlag
    best, lag = -1e30, 0
    for l in range(0, maxlag, 4):
        c = float(np.dot(a[:n], b[l:l + n]))
        if c > best:
            best, lag = c, l
    return lag


def align(ref, out, lag):
    out = out[lag:]
    n = min(ref.size, out.size)
    return ref[:n], out[:n]


def metrics(ref, out):
    """LSD (dB, level-matched, active frames), segmental SNR (dB, frames clamped to -10..35), level (dB)"""
    nf, hop = 256, 128
    win = np.hanning(nf)
    r_rms, o_rms = np.sqrt(np.mean(ref ** 2)), np.sqrt(np.mean(out ** 2))
    level = dbfs(o_rms) - dbfs(r_rms)
    g = r_rms / o_rms if o_rms > 0 else 0.0
    frames = []
    floor = 10 ** (-45 / 10) * 32768 ** 2  # active: within 45 dB of full scale
    for i in range(0, ref.size - nf, hop):
        r, o = ref[i:i + nf], out[i:i + nf] * g
        if np.mean(r ** 2) < floor:
            continue
        R = np.abs(np.fft.rfft(r * win)) ** 2 + 1e-3
        O = np.abs(np.fft.rfft(o * win)) ** 2 + 1e-3
        lsd = np.sqrt(np.mean((10 * np.log10(R / O)) ** 2))
        snr = 10 * np.log10(np.sum(r ** 2) / max(np.sum((r - o) ** 2), 1e-9))
        frames.append((lsd, min(max(snr, -10), 35)))
    if not frames:
        return float("nan"), float("nan"), level
    a = np.array(frames)
    return float(a[:, 0].mean()), float(a[:, 1].mean()), float(level)


class Visqol:
    def __init__(self, work):
        self.api = None
        self.work = work
        try:
            from visqol.api import VisqolApi
            from scipy.signal import resample_poly
        except ImportError:
            return
        self.api = VisqolApi()
        self.api.create(mode="speech", use_lattice_model=False)
        self.resample = resample_poly

    def score(self, ref, out):
        if self.api is None:
            return None
        a = os.path.join(self.work, "vr.wav")
        b = os.path.join(self.work, "vd.wav")
        write_wav(a, self.resample(ref, 2, 1), 16000)
        write_wav(b, self.resample(out, 2, 1), 16000)
        try:
            return float(self.api.measure(a, b).moslqo)
        except Exception:  # noqa: BLE001 a silent output has no patches
            return 1.0


def run(exe, *a):
    p = subprocess.run([exe] + list(a), capture_output=True, text=True, check=True)
    us = None
    for line in p.stderr.splitlines():
        if "us a frame" in line:
            us = float(line.split(":")[1].split()[0])
    return us


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--ambe-dstar", help="ambe_dstar's directory (lib/ambe_dstar.h)")
    ap.add_argument("--ambe-dstar-lib", help="its built libambe_dstar.a")
    ap.add_argument("--mbelib", help="mbelib's source directory")
    args = ap.parse_args()
    out = os.path.abspath(os.path.expanduser(args.out))
    if out == ROOT or out.startswith(ROOT + os.sep):
        sys.exit("run.py: --out must be outside the tree; the audio is never committed")
    if bool(args.ambe_dstar) != bool(args.ambe_dstar_lib):
        sys.exit("run.py: --ambe-dstar and --ambe-dstar-lib go together")
    for sub in ("inputs", "frames", "decoded", "listening"):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
    work = tempfile.mkdtemp(prefix="dstar-bakeoff-")
    exe, codecs = build(args, work)
    inputs = make_inputs(os.path.join(out, "inputs"))
    vq = Visqol(work)
    cost = {}
    enc_frames = {}
    for name, (p, _) in inputs.items():
        for e in codecs["enc"]:
            dv = os.path.join(out, "frames", "%s.%s.dv" % (name, e))
            cost.setdefault("enc " + e, []).append(run(exe, "enc", e, p, dv))
            enc_frames[name, e] = np.fromfile(dv, np.uint8).reshape(-1, FB)

    # each pair's delay, from clean speech
    lags = {}
    ref = read_pcm(inputs["countdown"][0])
    for e in codecs["enc"]:
        for d in codecs["dec"]:
            o = os.path.join(work, "lag.pcm")
            run(exe, "dec", d, os.path.join(out, "frames", "countdown.%s.dv" % e), o)
            lags[e, d] = delay(ref, read_pcm(o))

    rows = []
    for name, (p, speech) in inputs.items():
        ref = read_pcm(p)
        for ber in BERS:
            seed = zlib.crc32(("%s/%g" % (name, ber)).encode())
            for e in codecs["enc"]:
                fr = enc_frames[name, e]
                mask = bit_errors(fr.shape[0], ber, seed)
                dv = os.path.join(work, "hit.dv")
                (fr ^ mask).tofile(dv)
                for d in codecs["dec"]:
                    if d == "mutara-q" and ber == 0:
                        continue
                    o = os.path.join(out, "decoded", "%s.%g.%s-%s.pcm" % (name, ber * 100, e, d))
                    fec = os.path.join(work, "fec.txt")
                    us = run(exe, "dec", d, dv, o, fec)
                    cost.setdefault("dec " + d, []).append(us)
                    c = np.loadtxt(fec, ndmin=2)
                    bad = float(np.mean((c[:, 0] > 3) | ((c[:, 0] == 3) & (c[:, 1] > 3))))
                    r, x = align(ref, read_pcm(o), lags[e, d])
                    lsd, seg, lvl = metrics(r, x)
                    rows.append({"input": name, "speech": speech, "ber": ber, "enc": e, "dec": d, "lsd": lsd,
                        "segsnr": seg, "level": lvl, "visqol": vq.score(r, x) if speech else None,
                        "bad_frames": bad, "lag": lags[e, d]})
                    print("%-12s %4.0f%% %-6s -> %-8s LSD %5.2f segSNR %6.2f level %+6.1f MOS %s" % (
                        name, ber * 100, e, d, lsd, seg, lvl,
                        "%.2f" % rows[-1]["visqol"] if rows[-1]["visqol"] is not None else "-"), flush=True)

    cost = {k: float(np.median([u for u in v if u is not None])) for k, v in cost.items()}
    with open(os.path.join(out, "results.json"), "w") as f:
        json.dump({"rows": rows, "cost_us": cost, "lags": {"%s-%s" % k: v for k, v in lags.items()},
            "visqol": vq.api is not None}, f, indent=1)
    listening(out, inputs, codecs, lags)
    print("cost (median us a frame):", cost)


def listening(out, inputs, codecs, lags):
    """Blind A/B/C/D sets: each item's four encoder/decoder pairs in a random order, the key in key.txt"""
    pairs = [(e, d) for e in codecs["enc"] for d in codecs["dec"] if d in ("rf", "mutara")]
    items = [("countdown", 0), ("countdown", 3), ("noisy", 0), ("transmission", 5), ("quiet", 0), ("nearclip", 0)]
    rng = random.Random(int.from_bytes(os.urandom(8), "little"))
    d = os.path.join(out, "listening")
    key = ["# The D-STAR bake-off's blind listening key. Do not open before listening.", ""]
    for i, (name, ber) in enumerate(items, 1):
        write_wav(os.path.join(d, "%02d-%s-%dpct-ref.wav" % (i, name, ber)), read_pcm(inputs[name][0]))
        order = pairs[:]
        rng.shuffle(order)
        for letter, (e, dd) in zip("ABCDEFGH", order):
            src = os.path.join(out, "decoded", "%s.%g.%s-%s.pcm" % (name, ber, e, dd))
            x = read_pcm(src)[lags[e, dd]:]
            write_wav(os.path.join(d, "%02d-%s-%dpct-%s.wav" % (i, name, ber, letter)), x)
            key.append("%02d %s %d%% %s = %s -> %s" % (i, name, ber, letter, e, dd))
    with open(os.path.join(out, "key.txt"), "w") as f:
        f.write("\n".join(key) + "\n")


if __name__ == "__main__":
    main()
