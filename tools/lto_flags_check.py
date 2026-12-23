#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Which objects the build takes into the link time optimization (Makefile: LTO, LTO_3P, LTO_EXCLUDE).

    lto_flags_check.py --self-test

Dry runs (make -n) of one object of ours and two third-party ones, in a scratch build directory, on one board of each
platform that defaults to LTO_3P=1. Nothing is compiled and no compiler is needed. A file LTO_EXCLUDE names must get
-fno-lto, whether it is ours or third-party, and a change of any of the three must drop the objects of the build before.
"""
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OURS = "core/input/input_engine.c"		# not one that carries the version: a dirty tree rebuilds those on every make
KERNEL = "third_party/FreeRTOS-Kernel/"
EXCLUDED, KEPT = KERNEL + "queue.c", KERNEL + "tasks.c"


def make(*args):
    env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
    r = subprocess.run(["make", *args], cwd=ROOT, env=env, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"lto_flags_check: make {' '.join(args)} failed:\n{r.stderr[-2000:]}")
    return r.stdout


def boards():
    """{platform: its first board} for the platforms that default to LTO=1 and LTO_3P=1"""
    names = [b for b in sorted(os.listdir(os.path.join(ROOT, "boards")))
             if os.path.exists(os.path.join(ROOT, "boards", b, "board.mk"))]
    with ThreadPoolExecutor(3) as pool:
        texts = pool.map(lambda b: make("-s", f"BOARD={b}", "print-vars", "VARS=PLATFORM LTO LTO_3P"), names)
    found = {}
    for b, text in zip(names, texts):
        v = dict(re.findall(r"^(\w+)=(.*)$", text, re.M))
        if v["LTO"].strip() == v["LTO_3P"].strip() == "1":
            found.setdefault(v["PLATFORM"].strip(), b)
    return found


def in_lto(board, build, *args):
    """{source: does its compile command leave it in the optimization} (the last -flto or -fno-lto wins)"""
    objs = {s: f"{build}/{s[:-2]}.o" for s in (OURS, EXCLUDED, KEPT)}
    out = make("-n", f"BOARD={board}", f"BUILD={build}", *args, *objs.values())
    res = {}
    for src, obj in objs.items():
        cmd = [line for line in out.splitlines() if line.endswith(f" -o {obj}")]
        if len(cmd) != 1:
            sys.exit(f"lto_flags_check: {board}: {len(cmd)} compile commands for {src}, 1 expected")
        flags = re.findall(r" -f(no-)?lto\b", cmd[0])
        res[src] = bool(flags) and flags[-1] == ""
    return res


def check(what, got, want):
    print(f"{'ok' if got == want else 'FAILED'}: {what}" + ("" if got == want else f": {got}, expected {want}"))
    return got == want


def check_platform(item):
    platform, b = item
    good = True
    with tempfile.TemporaryDirectory(prefix="lto-flags-") as d:
        build = os.path.join(os.path.realpath(d), "b")
        objs = [f"{build}/{s[:-2]}{ext}" for s in (OURS, EXCLUDED, KEPT) for ext in (".o", ".ci")]
        cases = (
            ("default", (), True, True, True),
            ("a third-party file excluded", (f"LTO_EXCLUDE={EXCLUDED}",), True, False, True),
            ("one of ours excluded", (f"LTO_EXCLUDE={OURS}",), False, True, True),
            ("LTO_3P=0", ("LTO_3P=0",), True, False, False),
            ("LTO=0", ("LTO=0",), False, False, False),
            ("back to the default", (), True, True, True),
        )
        for what, args, *want in cases:
            good &= check(f"{platform}: {what}", list(in_lto(b, build, *args).values()), want)
            # the build before left objects and call graphs: a change of the flags removes them all
            good &= check(f"{platform}: {what}: no object of the build before", [o for o in objs if os.path.exists(o)], [])
            for o in objs:
                os.makedirs(os.path.dirname(o), exist_ok=True)
                open(o, "w").close()
        make("-n", f"BOARD={b}", f"BUILD={build}", objs[0])
        good &= check(f"{platform}: the same flags keep the objects", [o for o in objs if not os.path.exists(o)], [])
    return good


def self_test():
    todo = boards()
    good = check("a platform defaults to LTO_3P=1", bool(todo), True)
    with ThreadPoolExecutor(2) as pool:
        good &= all(list(pool.map(check_platform, todo.items())))
    return 0 if good else 1


if __name__ == "__main__":
    if sys.argv[1:] != ["--self-test"]:
        sys.exit(__doc__)
    sys.exit(self_test())
