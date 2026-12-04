#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""check_ram_placement: the code a linker script places by object file name is where the script says, after a link.

A rule such as `*hrc7000_dmr.o(.text .text.*)` in an output section matches the object's file name. Under LTO an
object's code moves to the link's partitions and has no file name left, so the rule matches nothing and the code falls
into .text: on the HR_C7000 the modem slot engine would run from flash. Such sources are compiled without LTO
(LTO_EXCLUDE); this check fails the build when one isn't, or when the map shows the placement didn't happen.

    check_ram_placement.py --map FILE.map --lto 0|1 --lto-exclude 'a.c b.c' SCRIPT.ld [SCRIPT.ld ...]
    check_ram_placement.py --self-test

For each by-name rule in the scripts: with LTO on, its source must be in --lto-exclude; in the map, the object must
put code into the output section the rule names, and none of its .text into another section beyond what a rule there
names (for example the slot engine's set-up, which common.ld keeps in flash) or .flashfunc (HRC_FLASHFUNC).
"""
import argparse
import os
import re
import sys

OUT_RE = re.compile(r"^\s*(\.[\w.]+)\s*(?:\([^)]*\))?\s*:")
RULE_RE = re.compile(r"\*([\w.+-]+\.o)\s*\(([^()]*)\)")


def rules(scripts):
    """[(output section, object name, [input section patterns])] for every by-name rule in the scripts"""
    out = []
    for path in scripts:
        text = re.sub(r"/\*.*?\*/", " ", open(path, encoding="utf-8").read(), flags=re.S)
        section = None
        depth = 0
        for line in text.split("\n"):
            m = OUT_RE.match(line)
            if m and depth == 1:
                section = m.group(1)
            # EXCLUDE_FILE(*a.o *b.o) never matches RULE_RE: its names aren't followed by "("
            for obj, pats in RULE_RE.findall(re.sub(r"EXCLUDE_FILE\s*\([^)]*\)", " ", line)):
                if section is not None and depth >= 2:
                    out.append((section, obj, pats.split()))
            depth += line.count("{") - line.count("}")
    return out


def map_loaded(path):
    """The basenames of the objects the link read (the map's LOAD lines): a source a board doesn't build isn't there"""
    return {os.path.basename(m.group(1)) for m in
            (re.match(r"^LOAD (\S+\.o)\s*$", line) for line in open(path, encoding="utf-8", errors="replace")) if m}


def map_native(path):
    """The basenames of the objects with sections of their own in the map, kept or discarded. An object compiled
    with LTO has none: only its LOAD line, its code being in the link's partitions"""
    rx = re.compile(r"0x[0-9a-fA-F]+\s+0x[0-9a-fA-F]+\s+(\S+\.o)\s*$")
    return {os.path.basename(m.group(1)) for m in (rx.search(line) for line in
                                                   open(path, encoding="utf-8", errors="replace")) if m}


def map_inputs(path):
    """[(output section, input section, object basename, size)] from a GNU ld map's memory map"""
    out = []
    section = None
    pending = None
    started = False
    for line in open(path, encoding="utf-8", errors="replace"):
        if line.startswith("Linker script and memory map"):
            started = True
            continue
        if not started:
            continue
        m = re.match(r"^(\.[\w.]+)\s", line) or re.match(r"^(\.[\w.]+)$", line.rstrip("\n"))
        if m:
            section = m.group(1)
            pending = None
            continue
        m = re.match(r"^ (\.[^\s]+)\s*$", line)
        if m:
            pending = m.group(1)
            continue
        m = re.match(r"^ (\.[^\s]+)?\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)\s+(\S+\.o)\s*$", line)
        if m and section is not None:
            name = m.group(1) or pending
            size = int(m.group(3), 16)
            if name and size:
                out.append((section, name, os.path.basename(m.group(4)), size))
        pending = None
    return out


def check(scripts, map_path, lto, lto_exclude):
    bad = []
    rs = rules(scripts)
    excluded = {os.path.splitext(os.path.basename(p))[0] for p in lto_exclude.split()}
    by_obj = {}
    for section, obj, pats in rs:
        by_obj.setdefault(obj, []).append((section, pats))
    if lto:
        for obj in sorted(by_obj):
            if os.path.splitext(obj)[0] not in excluded:
                bad.append(f"{obj}: placed by file name, but its source is not in LTO_EXCLUDE: under LTO it has no "
                           "name to match")
    inputs = map_inputs(map_path)
    loaded, native = map_loaded(map_path), map_native(map_path)
    for obj, places in sorted(by_obj.items()):
        if obj not in loaded:
            continue        # not in this build (the board or its switches leave the source out)
        if obj not in native:
            bad.append(f"{obj}: compiled with LTO (the map has no section of it), so no rule can place it: is its "
                       "path in LTO_EXCLUDE the one the build compiles?")
            continue
        mine = [(s, n, z) for s, n, o, z in inputs if o == obj]
        code = [m for m in mine if m[1] == ".text" or m[1].startswith(".text.")]
        for section, pats in places:
            # No code kept at all is the garbage collection's doing (nothing in the file is called on this board)
            if any(p in (".text", ".text.*") for p in pats) and code and not any(s == section for s, _, _ in mine):
                bad.append(f"{obj}: no code of it in {section}, where the linker script places it")
        named = {p for _, pats in places for p in pats if not p.endswith("*") and p != ".text"}
        homes = {s for s, pats in places if any(p in (".text", ".text.*") for p in pats)}
        for s, n, z in mine:
            if (n == ".text" or n.startswith(".text.")) and s not in homes and n not in named:
                bad.append(f"{obj}: {n} ({z} bytes) is in {s}, not in {' or '.join(sorted(homes))}")
    return bad, len(by_obj)


SELF_LD = """
SECTIONS
{
	.text :
	{
		*(EXCLUDE_FILE(*eng.o *glue.o) .text EXCLUDE_FILE(*eng.o *glue.o) .text.*)
		*(.flashfunc .flashfunc.*)	/* task-side code of the files below */
		*eng.o(.text.eng_init)
	} >FLASH
	.ramfunc :
	{
		*(.ramfunc .ramfunc.*)
		*eng.o(.text .text.*)
		*glue.o(.text .text.*)
	} >RAM AT>FLASH
}
"""

SELF_MAP = """Discarded input sections

 .comment       0x00000000       0x13 build/b/core/app.o
{discarded}
Memory Configuration
Linker script and memory map

LOAD build/b/core/app.o
LOAD build/b/drivers/eng.o
LOAD build/b/platform/glue.o{loads}

.text           0x03000000      0x200
 .text.main     0x03000000       0x40 build/b/core/app.o
 .text.eng_init
                0x03000040       0x20 build/b/drivers/eng.o
 .flashfunc     0x03000060       0x10 build/b/platform/glue.o
{extra_text}
.ramfunc        0x00010000      0x100 load address 0x03000200
 .ramfunc       0x00010000       0x20 build/b/platform/clock.o
{ram}
"""


def self_test():
    import tempfile
    fails = []
    good_ram = (" .text.eng_isr  0x00010020       0x60 build/b/drivers/eng.o\n"
                " .text.glue_isr 0x00010080       0x40 build/b/platform/glue.o")
    cases = [
        ("placed, LTO with both excluded", 1, "drivers/eng.c platform/glue.c", "", good_ram, 0),
        ("placed, no LTO: no exclusion needed", 0, "", "", good_ram, 0),
        ("LTO without the exclusion", 1, "drivers/eng.c", "", good_ram, 1),
        ("LTO took glue.o anyway (only its LOAD line)", 1, "drivers/eng.c platform/glue.c", "",
         " .text.eng_isr  0x00010020       0x60 build/b/drivers/eng.o", 1),
        ("glue.o's code all collected as unused", 0, "", "",
         " .text.eng_isr  0x00010020       0x60 build/b/drivers/eng.o", 0),
        ("an engine function fell into .text", 0, "", " .text.eng_isr  0x03000070       0x60 build/b/drivers/eng.o",
         good_ram, 1),
    ]
    with tempfile.TemporaryDirectory() as tmp:
        ld = os.path.join(tmp, "x.ld")
        with open(ld, "w") as f:
            f.write(SELF_LD)
        r = rules([ld])
        if sorted((s, o) for s, o, _ in r) != [(".ramfunc", "eng.o"), (".ramfunc", "glue.o"), (".text", "eng.o")]:
            fails.append(f"rules: {r}")
        for what, lto, excl, extra, ram, want in cases:
            discarded = " .comment       0x00000000       0x13 build/b/drivers/eng.o"
            if "LTO took" not in what:
                discarded += "\n .comment       0x00000000       0x13 build/b/platform/glue.o"
            mp = os.path.join(tmp, "x.map")
            with open(mp, "w") as f:
                text = SELF_MAP.format(extra_text=extra, ram=ram, loads="", discarded=discarded)
                if "LTO took" in what:      # an LTO object has no section lines at all
                    text = text.replace(" .flashfunc     0x03000060       0x10 build/b/platform/glue.o\n", "")
                f.write(text)
            bad, _ = check([ld], mp, lto, excl)
            ok = (len(bad) == want)
            print(f"{'ok' if ok else 'FAIL'} {what}" + ("" if ok else f": {bad}"))
            if not ok:
                fails.append(what)
    # A source this build doesn't have: nothing to check for it
    with tempfile.TemporaryDirectory() as tmp:
        ld, mp = os.path.join(tmp, "x.ld"), os.path.join(tmp, "x.map")
        with open(ld, "w") as f:
            f.write(SELF_LD.replace("*glue.o(.text .text.*)", "*glue.o(.text .text.*)\n\t\t*absent.o(.text .text.*)"))
        with open(mp, "w") as f:
            f.write(SELF_MAP.format(extra_text="", ram=good_ram, loads="", discarded=""))
        bad, _ = check([ld], mp, 0, "")
        print(f"{'ok' if not bad else 'FAIL'} a placed source not in this build")
        if bad:
            fails.append(f"absent source: {bad}")
    print("check_ram_placement self-test: %s" % ("ok" if not fails else "FAILED " + "; ".join(fails)))
    return 0 if not fails else 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("scripts", nargs="*", help="the linker scripts of the link")
    ap.add_argument("--map")
    ap.add_argument("--lto", type=int, default=0)
    ap.add_argument("--lto-exclude", default="")
    ap.add_argument("--self-test", action="store_true")
    a = ap.parse_args(argv)
    if a.self_test:
        return self_test()
    if not a.map or not a.scripts:
        ap.error("--map and the linker scripts")
    bad, n = check(a.scripts, a.map, a.lto, a.lto_exclude)
    for b in bad:
        print(f"check_ram_placement: {b}", file=sys.stderr)
    if bad:
        print(f"check_ram_placement: {len(bad)} problem(s) ({a.map})", file=sys.stderr)
        return 1
    print(f"placement: {n} object(s) placed by name, all where the linker script says"
          + (" (LTO: compiled without it)" if a.lto and n else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
