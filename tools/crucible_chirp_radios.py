#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Write the CHIRP driver's radio table (tools/chirp/crucible_chirp.py, ADR 017) from crucible.toml [radios] and
each board's registry entry: one row per image a radio builds, with the name it reports on the debug link (board=),
its power levels, frequency ranges, codeplug base and link.

  tools/crucible_chirp_radios.py            rewrite the table
  tools/crucible_chirp_radios.py --check    fail if the table is not what this would write
  tools/crucible_chirp_radios.py --self-test
"""

import os
import pprint
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import boards		# noqa: E402
import crucible		# noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DRIVER = os.path.join(ROOT, "tools", "chirp", "crucible_chirp.py")
BEGIN = "# generated: tools/crucible_chirp_radios.py; edit crucible.toml and boards/*/board.toml\n"
END = "# end generated\n"
# Any line that looks like either marker, in any form: each must be the exact marker line, once
_LIKE_BEGIN = re.compile(r"generated:\s*tools/crucible_chirp_radios\.py")
_LIKE_END = re.compile(r"\bend\s+generated\b")


def table_span(text):
    """(start, end) character offsets of the driver's generated table, BEGIN through END inclusive, or None when the
    text has no such block or an ambiguous one: every line that looks like a marker must be one of the two exact marker
    lines, each once, BEGIN first. tools/check_generic.py uses this same rule, so the two always agree on the span"""
    lines = text.splitlines(keepends=True)
    begins = [i for i, line in enumerate(lines) if _LIKE_BEGIN.search(line)]
    ends = [i for i, line in enumerate(lines) if _LIKE_END.search(line)]
    if len(begins) != 1 or len(ends) != 1 or lines[begins[0]] != BEGIN or lines[ends[0]] != END or ends[0] < begins[0]:
        return None
    start = sum(len(line) for line in lines[:begins[0]])
    return start, sum(len(line) for line in lines[:ends[0] + 1])


def rows(root=ROOT):
    """The table's rows, sorted by board id and then image"""
    ids = crucible.board_ids(root)
    if ids is None:
        raise SystemExit("crucible_chirp_radios: no crucible.toml: the driver is Crucible's")
    out = []
    for bid, b in sorted(boards.load(root, only=sorted(ids)).items()):
        cp = b.codeplug()
        if cp is None:
            raise SystemExit("crucible_chirp_radios: boards/%s has no codeplug layout" % bid)
        for p in cp["profiles"]:
            model = "%s %s" % (b.data["maker"], b.data["model"])
            if p["title"]:
                model += " " + p["title"]
            out.append({"board": bid, "board_name": p["board_name"], "model_name": model, "base": cp["base"],
                        "link": b.link, "power": list(p["names"]), "power_bytes": p.get("bytes"),
                        "power_bands": [[b["lo"], b["hi"], list(b["names"])] for b in p.get("bands") or ()],
                        "power_default": p["default"],
                        "ranges": [list(r) for r in p["ranges"]]})
    names = [r["board_name"] for r in out]
    if len(set(names)) != len(names):
        raise SystemExit("crucible_chirp_radios: two images report the same board name")
    return out


def render(table, issues):
    body = "ISSUES = %r\nRADIOS = [\n" % issues
    for r in table:
        body += "    " + pprint.pformat(r, width=114, sort_dicts=False).replace("\n", "\n    ") + ",\n"
    return BEGIN + body + "]\n" + END


def replace(text, block):
    span = table_span(text)
    if span is None:
        raise SystemExit("crucible_chirp_radios: the driver has no generated block, or more than one marker of it")
    return text[:span[0]] + block + text[span[1]:]


def wanted(root=ROOT):
    issues = crucible.config(root)["project"]["issues"]
    with open(DRIVER) as f:
        text = f.read()
    return text, replace(text, render(rows(root), issues))


def self_test():
    sample = [{"board": "x", "board_name": "X-1", "model_name": "Maker X-1", "base": 0, "link": "usb",
               "power": ["L", "H"], "power_bytes": [1, 5], "power_bands": [[1, 2, ["A", "B"]]], "power_default": 1, "ranges": [[136000000, 174000000, True, False]]}]
    block = render(sample, "https://example.invalid/issues")
    text = "head\n" + BEGIN + "old\n" + END + "tail\n"
    new = replace(text, block)
    ns = {}
    exec(block, ns)
    ok = new.startswith("head\n") and new.endswith("tail\n") and replace(new, block) == new \
        and ns["RADIOS"] == sample and ns["ISSUES"] == "https://example.invalid/issues"
    # a fake or second marker makes the block ambiguous: refused, never a guess at which span is the table
    for bad in ('"""\ngenerated: tools/crucible_chirp_radios.py; x\n"""\n' + text, text + BEGIN + END, END + text):
        ok = ok and table_span(bad) is None
    print("crucible_chirp_radios self-test: %s" % ("ok" if ok else "FAILED"))
    return 0 if ok else 1


def main(argv):
    if argv == ["--self-test"]:
        return self_test()
    text, new = wanted()
    if argv == ["--check"]:
        if text != new:
            print("crucible_chirp_radios: tools/chirp/crucible_chirp.py's table is stale: run "
                  "tools/crucible_chirp_radios.py")
            return 1
        return 0
    if argv:
        print(__doc__)
        return 2
    if text != new:
        with open(DRIVER, "w") as f:
            f.write(new)
        print("crucible_chirp_radios: wrote the table")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
