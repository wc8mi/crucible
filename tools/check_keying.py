#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Check that shared code keys the transmitter in one place, behind the reasons that hold transmitting off.

    tools/check_keying.py [--self-test]

core/radio/radio_sm.c key_tx() asks tx_held() before it calls the board's tx or tx_ptt, so every way to transmit (PTT,
hotspot, APRS, satellite and the rest) meets the same hold (docs/spec/settings-store.md 4.1). A second caller would go
around it. This checks that

- no C file under core/, drivers/ or platform/ names the board's tx or tx_ptt outside key_tx();
- key_tx() asks tx_held() before its first one.

Exit status 0 when both hold, 1 otherwise.
"""
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SCAN = ("core", "drivers", "platform")
KEYING_FILE = "core/radio/radio_sm.c"
# Not the board's radio driver: core->tx (debuglink_air_core_t, a request to the radio task, which keys through
# key_tx) and ops->tx (rx2_link.h, the second SoC arming the amplifier for a transmission the main SoC keys)
CALL = re.compile(r"\bradio\s*->\s*tx(?:_ptt)?\b|(?<!\bcore)(?<!\bops)->\s*tx(?:_ptt)?\s*\(")
SKIP = re.compile(r"//[^\n]*|/\*.*?\*/|\"(?:\\.|[^\"\\\n])*\"", re.S)


def strip(text):
    """The text without comments and strings, every line where it was"""
    return SKIP.sub(lambda m: "\n" * m.group().count("\n"), text)


def key_tx_span(text):
    """The start and end of key_tx()'s body, or None"""
    m = re.search(r"^static bool key_tx\([^;{]*\)\n\{\n(.*?)^\}", text, re.S | re.M)
    return m.span(1) if m else None


def problems(files):
    """files: {path: text}. The findings, one line each, and how many calls key_tx() makes"""
    out, inside = [], 0
    for path, raw in sorted(files.items()):
        text = strip(raw)
        span = key_tx_span(text) if path == KEYING_FILE else None
        if path == KEYING_FILE and span is None:
            out.append(f"{path}: no key_tx() found")
        first = None
        for m in CALL.finditer(text):
            if span and span[0] <= m.start() < span[1]:
                inside += 1
                first = m.start() if first is None else first
            else:
                line = text.count("\n", 0, m.start()) + 1
                out.append(f"{path}:{line}: keys the transmitter outside key_tx()")
        asks = r"if \(tx_held\(sm\)\) \{\s*return false;"
        if span and first is not None and not re.search(asks, text[span[0]:first]):
            out.append(f"{path}: key_tx() keys before it asks tx_held()")
    return out, inside


def self_test():
    good = ("static bool key_tx(int hz)\n{\n\tif (tx_held(sm)) {\n\t\treturn false;\n\t}\n"
            "\tif (board.radio->tx_ptt != NULL)\n\t\treturn board.radio->tx_ptt(hz);\n\treturn board.radio->tx(hz);\n}\n")
    cases = [
        ("the one place", {KEYING_FILE: good}, 0),
        ("a comment", {KEYING_FILE: good + "// board.radio->tx(hz)\n"}, 0),
        ("another function", {KEYING_FILE: good + "void f(void)\n{\n\tboard.radio->tx(hz);\n}\n"}, 1),
        ("another file", {KEYING_FILE: good, "core/a.c": "void f(void) { board.radio->tx(hz); }"}, 1),
        ("a pointer to the driver", {KEYING_FILE: good, "core/a.c": "void f(void) { r->tx_ptt(hz); }"}, 1),
        ("the other interfaces", {KEYING_FILE: good, "core/a.c": "void f(void) { core->tx(1, 2); r->ops->tx(0); }"}, 0),
        ("the function's address", {KEYING_FILE: good, "core/a.c": "f = board.radio->tx;"}, 1),
        ("no hold", {KEYING_FILE: good.replace("tx_held", "other")}, 1),
        ("no key_tx", {KEYING_FILE: "int x;\n"}, 1),
    ]
    bad = [name for name, files, n in cases if len(problems(files)[0]) != n]
    print(f"check_keying self-test: {len(cases) - len(bad)} of {len(cases)} ok" + "".join(f"\nFAIL: {b}" for b in bad))
    return 1 if bad else 0


def main():
    if "--self-test" in sys.argv[1:]:
        return self_test()
    files = {}
    for top in SCAN:
        for d, _, names in os.walk(os.path.join(ROOT, top)):
            for n in names:
                if n.endswith((".c", ".h")):
                    p = os.path.join(d, n)
                    with open(p, encoding="utf-8") as f:
                        files[os.path.relpath(p, ROOT).replace(os.sep, "/")] = f.read()
    out, inside = problems(files)
    for line in out:
        print(line)
    if out:
        return 1
    print(f"check_keying: {len(files)} files, {inside} calls, all in key_tx() behind tx_held()")
    return 0


if __name__ == "__main__":
    sys.exit(main())
