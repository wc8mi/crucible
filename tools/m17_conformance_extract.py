#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Flatten the M17 Project's conformance vectors (github.com/M17-Project/m17-conformance, vectors CC0) for the host
test tests/host/m17ConformanceTest.c, which has no JSON parser.

    python3 -I tools/m17_conformance_extract.py <clone of m17-conformance> > tests/vectors/m17-conformance.txt

One line per vector: id op mode expectation required=k,k then key=value tokens, inputs before "->" and expected
outputs after. Bits are hex/bits, a string is s:<hex of UTF-8>, a bool b:0 or b:1, an integer i:N. Layers 1 to 4 only, without the
whole-transmission ops (tx_*) and the symbol conversions; a symbol list is written as its bits; other lists (packet
frames) leave their vector out."""
import json, os, subprocess, sys


SYM = {3: "01", 1: "00", -1: "10", -3: "11"}	# spec 1.2


def val(v):
    if isinstance(v, dict) and "hex" in v:
        return "%s/%d" % (v["hex"] or "-", v["bits"])
    if isinstance(v, list) and v and all(isinstance(x, int) and x in SYM for x in v):
        bits = "".join(SYM[x] for x in v)	# symbols as the bits they carry, so a frame and its symbols compare alike
        return "%s/%d" % ("%0*x" % ((len(bits) + 3) // 4, int(bits, 2) << (-len(bits) % 4)), len(bits))
    if isinstance(v, bool):
        return "b:%d" % v
    if isinstance(v, int):
        return "i:%d" % v
    if isinstance(v, str):
        return "s:" + (v.encode().hex() or "-")
    return None


def main(root):
    vdir = os.path.join(root, "vectors")
    rev = subprocess.run(["git", "-C", root, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    print("# SPDX-License-Identifier: CC0-1.0")
    print("# Copyright (c) 2026 the m17-conformance authors (vectors dedicated to the public domain, CC0 1.0)")
    print("# From github.com/M17-Project/m17-conformance @ %s by tools/m17_conformance_extract.py" % rev)
    n = 0
    for d, _, fs in sorted(os.walk(vdir)):
        for f in sorted(fs):
            if not f.endswith(".json") or f in ("manifest.json", "rrc-taps.json"):
                continue
            v = json.load(open(os.path.join(d, f)))
            if v["layer"] > 4 or v["op"].startswith("tx_") or v["op"].endswith("_symbols") or "symbols_" in v["op"]:
                continue
            ins = [(k, val(x)) for k, x in v["inputs"].items()]
            exp = [(k, val(x)) for k, x in v["expected"].items()]
            if any(x is None for _, x in ins):
                continue
            exp = [(k, x) for k, x in exp if x is not None]
            ref = v.get("annotations", {}).get("lsf_vector")
            if v["op"] == "lsf_decode" and v.get("decoder_expectation") == "corrected_or_reject" and ref:
                # the right LSF, from the vector the errors were put into: a receiver may reject, not accept another
                e = json.load(open(os.path.join(vdir, ref + ".json")))
                lsf = "".join(e["inputs"][k]["hex"] for k in ("dst", "src", "type", "meta")) + e["expected"]["crc"]["hex"]
                ins.append(("lsf_ref", "%s/240" % lsf))
            line = [v["id"], v["op"], v["mode"], v.get("decoder_expectation", "exact"), "req=" + ",".join(v["required"])]
            line += ["%s=%s" % kx for kx in ins] + ["->"] + ["%s=%s" % kx for kx in exp]
            print(" ".join(line))
            n += 1
    sys.stderr.write("%d vectors\n" % n)


main(sys.argv[1])
