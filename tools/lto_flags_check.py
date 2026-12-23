#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Which objects the build takes into the link time optimization (Makefile: LTO, LTO_3P, LTO_EXCLUDE).

    lto_flags_check.py --self-test

Dry runs (make -n) of one object of ours and two third-party ones, in a scratch build directory, on one board of each
platform that defaults to LTO_3P=1. Nothing is compiled, and neither a compiler nor the third_party/ submodules are
needed: a submodule that is not checked out is replaced by empty source files. A file LTO_EXCLUDE names must get
-fno-lto, whether it is ours or third-party. A change of any of the three must drop the objects of the build before, the
same settings must keep them, and a build directory from a release that left an excluded third-party file in the
optimization must not keep its objects.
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
ABSENT = KERNEL + "absent.c"			# in no build, so naming it takes nothing out


def stand_in(top):
    """A third_party/ under top for the submodules this tree hasn't checked out (platform/third_party.mk)"""
    tp = os.path.join(top, "third_party")
    for m in os.listdir(os.path.join(ROOT, "third_party")):
        os.makedirs(os.path.join(tp, m))
        open(os.path.join(tp, m, "stand-in"), "w").close()
    for src in (EXCLUDED, KEPT):
        open(os.path.join(top, src), "w").close()
    return tp


def make(*args, third_party=None):
    env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "RFOUNDRY_THIRD_PARTY")}
    if third_party:
        env["RFOUNDRY_THIRD_PARTY"] = third_party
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


def in_lto(run, build, *args):
    """{source: does its compile command leave it in the optimization} (the last -flto or -fno-lto wins)"""
    objs = {s: f"{build}/{s[:-2]}.o" for s in (OURS, EXCLUDED, KEPT)}
    out = run(*args, *objs.values())
    res = {}
    for src, obj in objs.items():
        cmd = [line for line in out.splitlines() if line.endswith(f" -o {obj}")]
        if len(cmd) != 1:
            sys.exit(f"lto_flags_check: {build}: {len(cmd)} compile commands for {src}, 1 expected")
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
        d = os.path.realpath(d)
        build, tp = os.path.join(d, "b"), stand_in(d)
        stamp = os.path.join(build, "flags")
        objs = [f"{build}/{s[:-2]}{ext}" for s in (OURS, EXCLUDED, KEPT) for ext in (".o", ".ci")]

        def run(*args):
            return make("-n", f"BOARD={b}", f"BUILD={build}", *args, third_party=tp)

        def seed():
            for o in objs:
                os.makedirs(os.path.dirname(o), exist_ok=True)
                open(o, "w").close()

        def left():
            return [o for o in objs if os.path.exists(o)]

        exclude = f"LTO_EXCLUDE={EXCLUDED}"
        cases = (
            ("default", (), True, True, True),
            ("a third-party file excluded", (exclude,), True, False, True),
            ("one of ours excluded", (f"LTO_EXCLUDE={OURS}",), False, True, True),
            ("LTO_3P=0", ("LTO_3P=0",), True, False, False),
            ("LTO_3P=0, a third-party file excluded", ("LTO_3P=0", exclude), True, False, False),
            ("LTO=0", ("LTO=0",), False, False, False),
            ("back to the default", (), True, True, True),
        )
        for what, args, *want in cases:
            good &= check(f"{platform}: {what}", list(in_lto(run, build, *args).values()), want)
            # the build before left objects and call graphs: a change of the flags removes them all
            good &= check(f"{platform}: {what}: no object of the build before", left(), [])
            seed()
            run(*args, objs[0])
            good &= check(f"{platform}: {what}: the same again keeps the objects", left(), objs)
        # The stamp of a release that ignored a third-party file in LTO_EXCLUDE: what naming a file outside the build
        # writes, with the name put right. Its queue.o is in the optimization, so it must go without a make clean
        for what, args, want in (("", (), []), (", LTO_3P=0", ("LTO_3P=0",), objs)):
            run(*args, f"LTO_EXCLUDE={ABSENT}", objs[0])
            with open(stamp) as f:
                old = f.read()
            good &= check(f"{platform}: the stamp names LTO_EXCLUDE's files{what}", old.count(ABSENT), 1)
            with open(stamp, "w") as f:
                f.write(old.replace(ABSENT, EXCLUDED))
            seed()
            run(*args, exclude, objs[0])
            good &= check(f"{platform}: upgrade, a third-party file excluded{what}: "
                          f"{'the objects are still good' if want else 'no object of the release'}", left(), want)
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
