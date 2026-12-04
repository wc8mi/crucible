#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# u138: how much the translation catalogs shrink with order-0 Huffman (canonical, one table per language) or with
# byte-pair encoding, laid out as the firmware would hold them. Reads a build's gen/lang_tables.h.
import heapq
import re
import sys
from collections import Counter

STRIDE = 8


def c_literals(src, name):
    m = re.search(r'static const char %s\[\] =\n(.*?)\n\t;' % name, src, re.S)
    if not m:
        return None
    out = bytearray()
    for lit in re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1)):
        i = 0
        while i < len(lit):
            c = lit[i]
            if c != '\\':
                out += c.encode('utf-8')
                i += 1
                continue
            n = lit[i + 1]
            if n in '01234567':
                j = i + 1
                while j < len(lit) and j < i + 4 and lit[j] in '01234567':
                    j += 1
                out.append(int(lit[i + 1:j], 8))
                i = j
            elif n == 'x':
                j = i + 2
                while j < len(lit) and lit[j] in '0123456789abcdefABCDEF':
                    j += 1
                out.append(int(lit[i + 2:j], 16) & 0xFF)
                i = j
            else:
                out += {'n': b'\n', 't': b'\t', '"': b'"', '\\': b'\\', "'": b"'", '?': b'?'}[n]
                i += 2
    strs = bytes(out).split(b'\0')
    if strs and strs[-1] == b'':
        strs = strs[:-1]
    return strs


def huff_lengths(freq, maxlen=15):
    heap = [(f, i, (s,)) for i, (s, f) in enumerate(sorted(freq.items()))]
    heapq.heapify(heap)
    depth = Counter()
    n = len(heap)
    while len(heap) > 1:
        f1, _, a = heapq.heappop(heap)
        f2, _, b = heapq.heappop(heap)
        for s in a + b:
            depth[s] += 1
        n += 1
        heapq.heappush(heap, (f1 + f2, n, a + b))
    if max(depth.values()) > maxlen:
        raise SystemExit('code longer than %d' % maxlen)
    return depth


def huffman(strs):
    # The NUL ends each string in the bitstream (one symbol, so decode needs no length)
    freq = Counter()
    for s in strs:
        freq.update(s)
        freq[0] += 1
    L = huff_lengths(freq)
    bits_per_str = [sum(L[c] for c in s) + L[0] for s in strs]
    # blocks of STRIDE strings start on a byte: the index holds a uint16 byte offset per block
    stream = 0
    for k in range(0, len(strs), STRIDE):
        stream += (sum(bits_per_str[k:k + STRIDE]) + 7) // 8
    maxlen = max(L.values())
    table = len(L) + maxlen  # canonical: the symbols in code order, and how many codes of each length
    index = 2 * ((len(strs) + STRIDE - 1) // STRIDE)
    avg_syms = sum(len(s) + 1 for s in strs) / len(strs)
    return dict(stream=stream, table=table, index=index, total=stream + table + index, symbols=len(L),
                maxlen=maxlen, avg_bits=sum(L[c] * f for c, f in freq.items()) / sum(freq.values()),
                avg_syms=avg_syms)


def bpe(strs, max_codes=None):
    # Byte pairs replaced by bytes the text never uses; a pair can hold codes (nested); decode expands with a stack
    seqs = [list(s) for s in strs]
    used = set(b for s in strs for b in s) | {0}
    free = [b for b in range(1, 256) if b not in used]
    if max_codes is not None:
        free = free[:max_codes]
    pairs = {}
    for code in free:
        cnt = Counter()
        for s in seqs:
            for a, b in zip(s, s[1:]):
                cnt[(a, b)] += 1
        if not cnt:
            break
        (a, b), n = cnt.most_common(1)[0]
        if n < 3:
            break
        pairs[code] = (a, b)
        for i, s in enumerate(seqs):
            o, j = [], 0
            while j < len(s):
                if j + 1 < len(s) and s[j] == a and s[j + 1] == b:
                    o.append(code)
                    j += 2
                else:
                    o.append(s[j])
                    j += 1
            seqs[i] = o
    text = sum(len(s) + 1 for s in seqs)
    table = 2 * len(pairs)
    return dict(text=text, table=table, total=text + table, codes=len(pairs))


def main():
    src = open(sys.argv[1], encoding='utf-8').read()
    for lang in ('en', 'es', 'fr', 'it', 'zh'):
        strs = c_literals(src, 'lang_%s_text' % lang)
        if strs is None:
            continue
        raw = sum(len(s) + 1 for s in strs)
        idx = 2 * ((len(strs) + STRIDE - 1) // STRIDE)
        h = huffman(strs)
        b = bpe(strs)
        print('%s: %d strings, raw %d + index %d = %d' % (lang, len(strs), raw, idx, raw + idx))
        print('   huffman: stream %d + table %d + index %d = %d (saves %d, %.0f%%); %d symbols, codes <= %d bits, '
              '%.2f bits/symbol, %.1f symbols a string'
              % (h['stream'], h['table'], h['index'], h['total'], raw + idx - h['total'],
                 100.0 * (raw + idx - h['total']) / (raw + idx), h['symbols'], h['maxlen'], h['avg_bits'],
                 h['avg_syms']))
        print('   bpe:     text %d + pairs %d + index %d = %d (saves %d, %.0f%%); %d pair codes'
              % (b['text'], b['table'], idx, b['total'] + idx, raw - b['total'],
                 100.0 * (raw - b['total']) / (raw + idx), b['codes']))


main()
