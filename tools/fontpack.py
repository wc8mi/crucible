#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Pack the glyphs of the bitmap fonts into one LZ4 block for a board with BOARD_FONT_PACKED (docs/build-config.md).

    tools/fontpack.py                 write core/ui/fonts/spleen_packed.inc from the spleen_*.inc files
    tools/fontpack.py --check         fail when that file is not what this tool would write (tools/ci.sh)
    tools/fontpack.py --sizes 12x24 --out FILE
                                      pack only some sizes, to measure an image with fewer packed fonts
    tools/fontpack.py --self-test

Run it after tools/fontconv.py changed a spleen_*.inc. The fonts' index tables stay as they are. The encoder tries
every match and keeps the shortest result, so the output is the same on every computer. The radio unpacks the block
with core/cps/cps_lz4.c (core/ui/fonts.c).
"""
import argparse
import os
import random
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONTS = os.path.join(ROOT, "core", "ui", "fonts")
OUT = os.path.join(FONTS, "spleen_packed.inc")
SIZES = ["6x12", "8x16", "12x24"]
SUM_SEED = 0xFFFF


def read_bits(path):
    """The bytes of NAME_bits[], with the Latin-1 part"""
    out, inside = bytearray(), False
    with open(path, encoding="utf-8") as f:
        for line in f:
            code = line.split("//", 1)[0]  # a comment holds the glyph itself, which can be a brace
            if "_bits[] = {" in code:
                inside = True
            elif inside and "};" in code:
                return bytes(out)
            elif inside:
                out += bytes(int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{2})", code))
    raise SystemExit("fontpack: no glyphs in " + path)


def check_sum(data):
    """Two running 16-bit sums, as core/ui/fonts.c computes them"""
    a = b = SUM_SEED
    for v in data:
        a = (a + v) & 0xFFFF
        b = (b + a) & 0xFFFF
    return b << 16 | a


def length_bytes(n):
    """Bytes a length needs after its 4 bits in the token"""
    return 0 if n < 15 else (n - 15) // 255 + 1


def compress(data):
    """One LZ4 block, the shortest this format allows with the end rules of the encoder in cps_lz4.c"""
    n = len(data)
    last_start, match_end = n - 12, n - 5
    seen, best = {}, [None] * n	  # best[i]: (longest match from i, its offset)
    for i in range(n):
        if i <= last_start:
            top = (0, 0)
            for j in reversed(seen.get(data[i:i + 4], ())):
                k = 4
                while i + k < match_end and data[j + k] == data[i + k]:
                    k += 1
                if i + k <= match_end and k > top[0]:
                    top = (k, i - j)
            best[i] = top if top[0] else None
        seen.setdefault(data[i:i + 4], []).append(i)
    # cost[i]: bytes from i on when a sequence starts there. plan[i]: its literals, match length and offset
    cost, plan = [0] * (n + 1), [None] * (n + 1)
    for i in range(n, -1, -1):
        cost[i], plan[i] = 1 + length_bytes(n - i) + n - i, (n - i, 0, 0)
        for m in range(i, n):
            lit = m - i
            head = 1 + length_bytes(lit) + lit + 2
            if head >= cost[i]:
                break
            if best[m] is None:
                continue
            for ml in range(4, best[m][0] + 1):
                c = head + length_bytes(ml - 4) + cost[m + ml]
                if c < cost[i]:
                    cost[i], plan[i] = c, (lit, ml, best[m][1])
    out, i = bytearray(), 0
    while True:
        lit, ml, off = plan[i]
        m = ml - 4 if ml else 0
        out.append(min(lit, 15) << 4 | min(m, 15))
        if lit >= 15:
            out += b"\xff" * ((lit - 15) // 255) + bytes([(lit - 15) % 255])
        out += data[i:i + lit]
        i += lit
        if not ml:
            return bytes(out)
        out += bytes([off & 0xFF, off >> 8])
        if m >= 15:
            out += b"\xff" * ((m - 15) // 255) + bytes([(m - 15) % 255])
        i += ml


def decompress(block):
    out, i = bytearray(), 0
    while True:
        token = block[i]
        i += 1
        lit, ml = token >> 4, token & 15
        if lit == 15:
            while True:
                lit += block[i]
                i += 1
                if block[i - 1] != 255:
                    break
        out += block[i:i + lit]
        i += lit
        if i == len(block):
            return bytes(out)
        off = block[i] | block[i + 1] << 8
        i += 2
        if ml == 15:
            while True:
                ml += block[i]
                i += 1
                if block[i - 1] != 255:
                    break
        for _ in range(ml + 4):
            out.append(out[-off])


def render(sizes):
    data, offsets = b"", []
    for s in sizes:
        offsets.append((s, len(data)))
        data += read_bits(os.path.join(FONTS, "spleen_%s.inc" % s))
    block = compress(data)
    if decompress(block) != data:
        raise SystemExit("fontpack: the packed fonts do not unpack to the same bytes")
    with open(os.path.join(FONTS, "spleen_%s.inc" % SIZES[0]), encoding="utf-8") as f:
        head = f.read().split("#define", 1)[0]
    head = re.sub(r"// Generated by .*\n", "// Generated by tools/fontpack.py from %s. Do not edit.\n" %
                  ", ".join("spleen_%s.inc" % s for s in sizes), head)
    # The headers differ only in the size and the dates, so one is enough
    head = head.replace("// Original header:\n", "// Original header of spleen_%s.inc; the others differ only in the "
                        "size and the dates:\n" % sizes[0])
    out = [head]
    out.append("// The glyphs of these sizes, one after the other, as one LZ4 block. SPLEEN_PACKED_WxH: where a size starts\n")
    for s, o in offsets:
        out.append("#define SPLEEN_PACKED_%s %u\n" % (s.upper(), o))
    out.append("#define SPLEEN_PACKED_SIZE %u\t// bytes unpacked\n" % len(data))
    out.append("#define SPLEEN_PACKED_SUM 0x%08Xu\t// of the unpacked bytes (core/ui/fonts.c)\n\n" % check_sum(data))
    out.append("static const uint8_t spleen_packed[%u] = {\n" % len(block))
    for i in range(0, len(block), 16):
        out.append("\t" + "".join("0x%02X," % b for b in block[i:i + 16]) + "\n")
    out.append("};\n")
    return "".join(out)


def self_test():
    rnd = random.Random(1)
    for n in (0, 1, 12, 13, 40, 300, 700):
        for alphabet in (1, 2, 256):
            data = bytes(rnd.randrange(alphabet) for _ in range(n))
            assert decompress(compress(data)) == data, (n, alphabet)
    assert len(compress(bytes(700))) < 20
    assert check_sum(b"ab") != check_sum(b"ba")
    print("fontpack: self-test ok")


def main():
    ap = argparse.ArgumentParser(description="Pack the bitmap fonts for BOARD_FONT_PACKED")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("--sizes", default=",".join(SIZES))
    ap.add_argument("--out", default=OUT)
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    sizes = args.sizes.split(",")
    if [s for s in SIZES if s in sizes] != sizes:
        ap.error("--sizes takes some of %s, in this order" % ",".join(SIZES))
    text = render(sizes)
    if args.check:
        with open(args.out, encoding="utf-8") as f:
            if f.read() != text:
                raise SystemExit("%s is out of date: run tools/fontpack.py" % os.path.relpath(args.out, ROOT))
        print("fontpack: up to date")
        return
    with open(args.out, "w", encoding="utf-8") as f:
        f.write(text)
    print("fontpack: %s" % args.out)


if __name__ == "__main__":
    sys.exit(main())
