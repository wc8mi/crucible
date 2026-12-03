# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""MDC-1200 bursts for the HIL tests (docs/spec/radio-features.md 3.8): the burst core/mdc/mdc1200.c sends, as bytes
and as phase-continuous audio, and a finder that says whether a given burst is in received FM audio.

The finder does not decode: it knows the ID it expects and correlates the audio with that burst. A burst with the
same preamble and sync word but another ID matches most of the way, so it then compares the data part alone, the
expected ID against its complement (every data bit different), and needs the expected one clearly ahead. Inverted
audio matches as well as upright (the sign is dropped). Needs numpy."""

SYNC = bytes((0x07, 0x09, 0x2A, 0x44, 0x6F))
PREAMBLE_BYTES = 7
DATA_BYTES = 14
BAUD = 1200
MARK_HZ, SPACE_HZ = 1200, 1800      # the bit repeats / the bit changes
OP_PTT_ID, ARG_PRE, ARG_POST = 0x01, 0x80, 0x00


def crc(data):
    """CRC-16/CCITT bit-reversed (0x8408), start 0, inverted: over op, argument and unit ID"""
    c = 0
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ (0x8408 if c & 1 else 0)
    return ~c & 0xFFFF


def frame(op, arg, unit):
    """The burst as it goes on air: preamble, sync, the 14 coded and interleaved bytes; sent high bit first"""
    d = [op, arg, unit >> 8 & 0xFF, unit & 0xFF]
    c = crc(d)
    d += [c & 0xFF, c >> 8, 0]
    sr, par = 0, []
    for byte in d[:7]:
        p = 0
        for j in range(8):
            sr = (sr << 1 | (byte >> j & 1)) & 0xFF
            p |= ((sr ^ sr >> 2 ^ sr >> 5 ^ sr >> 6) & 1) << j
        par.append(p)
    d += par
    out = [0] * DATA_BYTES
    k = wrap = 0
    for n in range(8 * DATA_BYTES):
        if d[n >> 3] >> (n & 7) & 1:
            out[k >> 3] |= 0x80 >> (k & 7)
        k += 16
        if k >= 8 * DATA_BYTES:
            wrap += 1
            k = wrap
    return bytes([0x55] * PREAMBLE_BYTES) + SYNC + bytes(out)


def bits(op, arg, unit):
    f = frame(op, arg, unit)
    return [f[n >> 3] >> (7 - (n & 7)) & 1 for n in range(8 * len(f))]


def audio(op, arg, unit, rate, amplitude=0.5):
    """The burst as float samples at rate: one tone per bit, MARK_HZ when the bit repeats, SPACE_HZ when it changes
    (the line starts as if a 1 came before), phase continuous"""
    import numpy as np
    out, phase, last, done = [], 0.0, 1, 0
    for k, b in enumerate(bits(op, arg, unit)):
        hz = MARK_HZ if b == last else SPACE_HZ
        last = b
        end = round((k + 1) * rate / BAUD)
        t = np.arange(end - done) / rate
        out.append(np.sin(phase + 2 * np.pi * hz * t))
        phase = (phase + 2 * np.pi * hz * (end - done) / rate) % (2 * np.pi)
        done = end
    return amplitude * np.concatenate(out)


def _ncc(x, ref):
    """|normalized cross-correlation| of ref at every offset in x"""
    import numpy as np
    n = len(ref)
    if len(x) < n:
        return np.zeros(0)
    ref = ref - ref.mean()
    num = np.correlate(x, ref, mode="valid")
    c = np.cumsum(np.concatenate(([0.0], x)))
    c2 = np.cumsum(np.concatenate(([0.0], x * x)))
    s, s2 = c[n:] - c[:-n], c2[n:] - c2[:-n]
    var = np.maximum(s2 - s * s / n, 1e-12)
    return np.abs(num) / np.sqrt(var * float(ref @ ref))


def find(x, rate, op, arg, unit):
    """Where the burst (op, arg, unit) is in the audio x (deviation or any linear scale) at rate: a list of
    {"t_s", "match", "data", "other"} for each burst found, in time order. match: the whole burst's correlation (0-1);
    data: the data part's, with the expected ID; other: the data part's with the complement ID. A burst is counted when
    match >= 0.6, data >= 0.6 and data - other >= 0.25."""
    import numpy as np
    x = np.asarray(x, dtype=float)
    # Out with hum and the sub-audio tone, as the radio's decoder does
    if len(x) > 1:
        x = np.concatenate(([0.0], np.diff(x)))
    ref = np.concatenate(([0.0], np.diff(audio(op, arg, unit, rate))))
    other = np.concatenate(([0.0], np.diff(audio(op, arg, unit ^ 0xFFFF, rate))))
    head = round(8 * (PREAMBLE_BYTES + len(SYNC)) * rate / BAUD)
    c = _ncc(x, ref)
    found, i, hop = [], 0, len(ref)
    while i < len(c):
        j = i + int(np.argmax(c[i:i + hop]))
        if c[j] >= 0.6:
            seg = x[j + head:j + len(ref)]
            d = float(_ncc(seg, ref[head:])[0]) if len(seg) == len(ref) - head else 0.0
            o = float(_ncc(seg, other[head:])[0]) if len(seg) == len(ref) - head else 0.0
            if d >= 0.6 and d - o >= 0.25:
                found.append({"t_s": round(j / rate, 3), "match": round(float(c[j]), 3), "data": round(d, 3),
                              "other": round(o, 3)})
                i = j + hop
                continue
        i += hop
    return found
