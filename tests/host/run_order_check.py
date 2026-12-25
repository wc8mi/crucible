#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""What `make run` of this directory's Makefile runs with -j, and when: every command a serial run has, also with -k
after a failure, the frame timing check once, last and by itself, a failure as the status, and a complete next run.

The Makefile is the real one, but its shell is the one below, which writes each command down instead of running it. So
nothing is built or changed, and it takes seconds. Run it with
`make -C tests/host run-order`: make writes out/gen while it reads the Makefile, and this needs the files."""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FRAME = "python3 stubtool_frame_check.py"
FAILS = "./maidenheadTest"


# make's shell: only the make inside make is run. set -f and "$*" put a command on one line. The log has a compile
# without its sources and flags and 400 characters at most: sh writes a long line in pieces, and another could split it
SHELL = r"""#!/bin/sh
case "$2" in *HOST_SUITES=1*) exec /bin/sh -c "$2" ;; esac
set -f
set -- $2
short=
for word; do case $word in -[DIW]*|*.c) ;; *) short="$short $word" ;; esac; done
printf 'start%.400s\n' "$short" >> "$RUN_ORDER_LOG"
if [ "$*" = "$RUN_ORDER_FRAME" ]; then sleep 0.5; fi    # time for another command to start beside it
printf 'end%.400s\n' "$short" >> "$RUN_ORDER_LOG"
[ "$*" != "$RUN_ORDER_FAIL" ]
"""


class Run:
    def __init__(self, make, directory, name, *options, fail=""):
        self.name, self.log = name, os.path.join(directory, name)
        theirs = ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEFILES", "HOST_SUITES")    # of the make that runs this
        env = {k: v for k, v in os.environ.items() if k not in theirs}
        env.update(RUN_ORDER_LOG=self.log, RUN_ORDER_FRAME=FRAME, RUN_ORDER_FAIL=fail)
        # -B: the same commands whatever is built already
        command = [make, "-B", "SHELL=" + os.path.join(directory, "shell"), *options, "run"]
        self.make = subprocess.Popen(command, cwd=HERE, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                     encoding="utf-8", errors="replace")

    def result(self):
        self.output = self.make.communicate()[0]
        with open(self.log, encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
        self.commands = sorted(ln[6:] for ln in lines if ln.startswith("start "))
        self.frame = [i for i, ln in enumerate(lines) if ln == "start " + FRAME]
        self.last = lines[-2:] == ["start " + FRAME, "end " + FRAME]
        return self


def main():
    make = sys.argv[1] if len(sys.argv) > 1 else "make"
    bad = []

    def check(run, what, ok):
        if not ok:
            bad.append(run)
            print(f"{run.name}: {what}\n" + "\n".join(ln[:200] for ln in run.output.splitlines()[-8:]))

    with tempfile.TemporaryDirectory() as d:
        with open(os.path.join(d, "shell"), "w", encoding="ascii") as f:
            f.write(SHELL)
            os.fchmod(f.fileno(), 0o700)
        missing = os.path.join(d, "missing.mk")
        with open(missing, "w", encoding="ascii") as f:
            f.write("run-maidenhead: /nonexistent/prerequisite\n")
        both = ("-f", "Makefile", "-f", missing)
        first = [Run(make, d, "serial"), Run(make, d, "serial-k-fail", "-k", fail=FAILS),
                 Run(make, d, "j-k-fail", "-j4", "-k", fail=FAILS), Run(make, d, "j-k-missing", "-j4", "-k", *both),
                 Run(make, d, "j-fail", "-j4", fail=FAILS), Run(make, d, "j-frame-fail", "-j4", fail=FRAME)]
        serial, *failing = [r.result() for r in first]
        after = Run(make, d, "j-next", "-j4").result()      # the run after the failing ones

        check(serial, "no complete list of tests", FAILS in serial.commands and len(serial.commands) > 500)
        for run in (serial, after):
            check(run, "a clean run fails", run.make.returncode == 0)
        for run in failing:
            check(run, f"status {run.make.returncode} after a failure, not 2", run.make.returncode == 2)
        for run in (serial, after, *failing):
            if run.name == "j-fail":        # without -k make starts nothing after a failure
                check(run, "the frame timing check runs after a failure without -k", not run.frame)
                continue
            want = [c for c in serial.commands if run.name != "j-k-missing" or c != FAILS]
            lost, more = ([c[:80] for c in sorted(set(a) - set(b))[:5]] for a, b in
                          ((want, run.commands), (run.commands, want)))
            check(run, f"not run: {lost}; not in a serial run: {more}", run.commands == want)
            check(run, "the frame timing check does not run once, last and by itself", len(run.frame) == 1 and run.last)

    with open(os.path.join(HERE, "Makefile"), encoding="utf-8") as f:
        ends = re.search(r"\nendif\t# the last line[^\n]*\n$", f.read())
    if not ends:
        print("Makefile: a target after the last endif is in both steps of run: move it above")
    if bad or not ends:
        return 1
    print(f"run_order_check: all passed ({len(serial.commands)} commands, {len(first) + 1} runs)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
