#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Builds the host tests and runs their suites several at once (docs/dev/testing.md, "Running the suites in parallel").

  make -C tests/host                run every suite (this script), JOBS at once
  make -C tests/host JOBS=1         one at a time
  make -C tests/host run            the plain recipes, in order
  python3 tests/host/run_suites.py --self-test

The Makefile stays the only list of suites. `make run` runs with a shell of our own, which compiles as usual but writes
down each command of the run, run-* and check-run targets instead of running it. The commands then run here:

  - a command that only names a test (./fooTest --flag) starts whenever a job is free
  - any other command (a file argument, a pipeline, a script) starts when all commands before it in its target are done
  - a program never runs twice at once, nor two suites of SHARED; those of ALONE run by themselves, at the end

Every command written down must have a result, and each program it names must have started and ended well, or the run
fails: the programs are started through a script that notes both. So must every program in TESTS. A suite that runs too
long, or neither writes nor uses the CPU for too long, is stopped with its processes, and fails.
"""
import argparse
import os
import re
import shlex
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import procwatch  # noqa: E402

# Suites that use the same files (each set runs one at a time): both draw into out/*.ppm
SHARED = [{"gfxTest", "gfxTestZh"}]
# Commands with real-time limits of their own, which a busy machine could make them miss
ALONE = re.compile(r"f4stub_wire_check\.py|stubtool_frame_check\.py")
# The long ones first, so that none is left running alone at the end. The order changes no result
LONG = re.compile(r"\./uiFlowTest|\./uiSim|\./homeKeysTest")

# A program in a command. After echo it is only text; where a command starts, the shell waits for it, elsewhere a script
# gets it as an argument
PROGRAM = re.compile(r"(?<![\w./])\./(\w+)(?![\w./])")
COMMAND = re.compile(r"(?:^|[;|&({!\n]|\b(?:do|then|else|elif|if|while|until|env|exec|time))\s*(?:\w+=\S*\s+)*$")

SAMPLE = 2.0            # seconds between looks at the running suites' processes

# The recording shell: $1 is make's target ($@; missing in $(shell ...)), the last argument the command
RECORDER = r"""#!/bin/sh
for c do :; done
case $1 in
run|run-*|check-run) printf '%s\0' "$c" >> "$HOST_SUITES_RECORD/$1"; exit ;;
-*) exec /bin/sh -c "$c" ;;
esac
out=$(/bin/sh -c "$c" 2>&1); status=$?
if [ $status = 0 ]; then printf 'cc %s\n%s' "$1" "${out:+$out
}"; else printf '%s\n%s\ncc %s: FAILED, status %s\n' "$c" "$out" "$1" $status; fi
exit $status
"""


# What a command starts in place of ./<program>: "run" when the shell waits for it, "arg" when a script starts it (and
# may stop it, so nothing can stand between the two)
NOTE = {
    "run": r"""#!/bin/sh
echo "start {0}" >> "$HOST_SUITES_RAN" || exit 125
./{0} "$@"; status=$?
echo "end {0} $status" >> "$HOST_SUITES_RAN" || exit 125
exit $status
""",
    "arg": r"""#!/bin/sh
echo "start {0}" >> "$HOST_SUITES_RAN" || exit 125
exec '{1}/{0}' "$@"
"""}


class Unit:
    """One command of a run target."""

    def __init__(self, group, index, cmd):
        self.group, self.index, self.cmd = group, index, cmd
        self.calls = {}         # program: "run" or "arg", see NOTE
        for m in PROGRAM.finditer(cmd):
            kind = self.kind(m)
            if kind and self.calls.get(m.group(1)) != "run":
                self.calls[m.group(1)] = kind
        self.programs = set(self.calls)
        self.ran = set()        # the programs noted as started, and as ended with status 0 where that is known
        plain = re.fullmatch(r"\./(\w+)((?: +--?[\w-]+)*)(?: *>[^;|&]*)?(?:\s+#.*)?", cmd)
        summary = re.match(r"echo \./(\w+); \./\1 > \1\.out; ", cmd)
        self.free = bool(plain or summary)
        self.header = None if summary else cmd if cmd.startswith("./") and "\n" not in cmd \
            else f"make {group}: " + " ".join(cmd.replace("\\\n", " ").split())[:150]
        self.name = "./" + summary.group(1) if summary else self.header
        # For the status lines: no shell text, which can hold words that readers of the log look for ("passed").
        names = re.findall(r"[\w-]+\.py\b|(?<![\w.])\./\w+", cmd) or cmd.split()[:1]
        self.short = re.split(r" *[>;|&#]", self.name)[0] if self.name.startswith("./") \
            else f"make {group}: " + ", ".join(dict.fromkeys(names))
        self.alone = bool(ALONE.search(cmd))
        self.keys = set(self.programs)
        for i, names in enumerate(SHARED):
            if names & self.programs:
                self.keys.add(f"shared {i}")
        self.proc = self.out = self.watch = self.notes = self.result = None
        self.began = self.took = 0.0

    @staticmethod
    def kind(m):
        """How a command uses the program of a PROGRAM match: a key of NOTE, or None for text."""
        before = m.string[:m.start()]
        return None if re.search(r"\becho\s+$", before) else "run" if COMMAND.search(before) else "arg"

    def noted(self, directory, notes):
        """The command with each program started through its note script, written into notes."""
        def one(m):
            kind, name = self.kind(m), m.group(1)
            if not kind or not os.path.isfile(name):
                return m.group(0)
            path = os.path.join(notes, kind, name)
            if not os.path.exists(path):
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "w", encoding="utf-8") as f:
                    f.write(NOTE[kind].format(name, directory))
                os.chmod(path, 0o755)
            return path
        return PROGRAM.sub(one, self.cmd)

    def unproven(self, notes):
        """What the notes of a command that ended well leave unproven, or an empty text. Sets ran."""
        started, ended, bad = {}, {}, []
        for line in notes.splitlines():
            what, name, *status = line.split()
            if what == "start":
                started[name] = started.get(name, 0) + 1
            else:
                ended[name] = ended.get(name, 0) + 1
                if status != ["0"]:
                    bad.append(f"./{name} ended with status {status[0]}")
        for name, kind in self.calls.items():
            if not started.get(name):
                bad.append(f"./{name} DID NOT RUN")
            elif kind == "run" and ended.get(name, 0) < 1:
                bad.append(f"./{name} did not end")
        bad += [f"./{n} did not end" for n in started if self.calls.get(n) == "run" and 0 < ended.get(n, 0) < started[n]]
        self.ran = set() if bad else set(started)
        return ", ".join(bad)


def read_record(directory):
    """The commands make wrote down. ValueError when one is cut short."""
    units = []
    for group in sorted(os.listdir(directory)):
        with open(os.path.join(directory, group), encoding="utf-8") as f:
            *cmds, rest = f.read().split("\0")
        if rest or not cmds:
            raise ValueError(f"make {group}: a command was written down incompletely: {rest[:100]!r}")
        cmds = [c for c in cmds if not all(ln.lstrip().startswith("#") or not ln.strip() for ln in c.split("\n"))]
        units += [Unit(group, i, c) for i, c in enumerate(cmds)]
    return units


def say(text):
    print(text, flush=True)


class Runner:
    def __init__(self, jobs, max_time, idle_time):
        self.jobs, self.max_time, self.idle_time = jobs, max_time, idle_time
        self.sample = min([SAMPLE] + [t / 4 for t in (max_time, idle_time) if t])
        self.running = []
        self.guard = None
        self.notes = None       # directory of the note scripts and what they wrote

    # -- one command
    def start(self, unit):
        unit.out = tempfile.TemporaryFile()
        unit.began = time.monotonic()
        unit.notes = os.path.join(self.notes, f"{unit.group}.{unit.index}")
        with open(unit.notes, "w", encoding="ascii"):
            pass
        unit.proc = subprocess.Popen(["/bin/sh", "-c", unit.noted(os.getcwd(), self.notes)], stdin=subprocess.DEVNULL,
                                     stdout=unit.out, stderr=subprocess.STDOUT, preexec_fn=os.setpgrp,
                                     env={**os.environ, "HOST_SUITES_RAN": unit.notes})
        self.guard.add(unit.proc.pid)
        unit.watch = procwatch.Watch(unit.proc.pid, max_time=self.max_time, idle_time=self.idle_time)
        self.running.append(unit)

    def finish(self, unit, why=None):
        """Records the result once every process of the command is gone, and prints its output in one piece."""
        note = ""
        if why:
            unit.watch.stop(say=say)
            unit.proc.wait()
        elif procwatch.group_alive(unit.proc.pid):
            left = unit.watch.members(procwatch.processes())
            if left:
                note = "; stopped what it left running: " + ", ".join(p.cmd[:60] for p in left)
                unit.watch.stop(say=say)
        self.guard.remove(unit.proc.pid)
        self.running.remove(unit)
        unit.took = time.monotonic() - unit.began
        code = unit.proc.returncode
        if why:
            unit.result = f"STOPPED: {why}"
        elif code:
            sig = -code if code < 0 else code - 128
            unit.result = f"FAILED: status {code}"
            if 0 < sig < 65:
                try:
                    unit.result += f" ({signal.Signals(sig).name})"
                except ValueError:
                    pass
        else:
            with open(unit.notes, encoding="ascii") as f:
                missing = unit.unproven(f.read())
            unit.result = f"FAILED: status 0, but {missing}" if missing else ""
        unit.out.seek(0)
        text = unit.out.read().decode("utf-8", "replace")
        unit.out.close()
        if text and not text.endswith("\n"):
            text += "\n"
        say((unit.header + "\n" if unit.header else "") + text +
            f"  [{unit.short}: {unit.result or 'ok'}, {unit.took:.1f} s{note}]")

    def abort(self, why):
        for unit in list(self.running):
            say(f"host tests: still running: {unit.short}")
            unit.watch.members(procwatch.processes())
        for unit in list(self.running):
            self.finish(unit, why)

    # -- all of them
    def ready(self, unit, units):
        if unit.result is not None or unit in self.running:
            return False
        if self.running and (unit.alone or self.running[0].alone):
            return False
        if any(unit.keys & u.keys for u in self.running):
            return False
        if unit.alone and any(u.result is None and not u.alone and not self.after(u, unit) for u in units):
            return False
        return unit.free or not any(u.result is None for u in units if u.group == unit.group and u.index < unit.index)

    @staticmethod
    def after(unit, first):
        """Whether unit has to wait for first."""
        return unit.group == first.group and unit.index > first.index and not unit.free

    def run(self, units):
        self.notes = tempfile.mkdtemp(prefix="host-suites-notes-")
        try:
            self.run_all(units)
        finally:
            shutil.rmtree(self.notes, ignore_errors=True)

    def run_all(self, units):
        self.guard = procwatch.Guard()
        order = sorted(units, key=lambda u: not LONG.search(u.cmd))
        sampled = time.monotonic()
        try:
            while True:
                for unit in order:
                    if len(self.running) >= self.jobs:
                        break
                    if self.ready(unit, units):
                        self.start(unit)
                if not self.running:
                    return
                time.sleep(0.01)
                for unit in list(self.running):
                    if unit.proc.poll() is not None:
                        self.finish(unit)
                now = time.monotonic()
                if now - sampled >= self.sample:
                    sampled = now
                    procs = procwatch.processes()
                    for unit in list(self.running):
                        why = unit.watch.check(procs, os.fstat(unit.out.fileno()).st_size)
                        if why and unit.proc.poll() is None:
                            self.finish(unit, why)
        except BaseException:
            self.abort("the run was stopped")
            raise
        finally:
            self.guard.close()

    def command(self, argv, max_time, env):
        """Runs the build under the same watch: its status, or why it was stopped."""
        guard = procwatch.Guard()
        proc = subprocess.Popen(argv, env=env, stdin=subprocess.DEVNULL, preexec_fn=os.setpgrp)
        guard.add(proc.pid)
        watch = procwatch.Watch(proc.pid, max_time=max_time, idle_time=self.idle_time)
        try:
            while True:
                try:
                    return proc.wait(self.sample)
                except subprocess.TimeoutExpired:
                    pass
                why = watch.check(procwatch.processes())
                if why:
                    for p in watch.members(procwatch.processes()):
                        say(f"  {p.pid} {p.cmd[:150]}")
                    watch.stop(say=say)
                    proc.wait()
                    return f"STOPPED: {why}"
        except BaseException:
            watch.stop(say=say)
            proc.wait()
            raise
        finally:
            guard.close()


def problems(units, tests):
    """What makes the run a failure, by name. Empty only if every command has a good result and every test ran."""
    out = [f"{u.name}: {'NO RESULT' if u.result is None else u.result}" for u in units if u.result != ""]
    if not any(u.group == "run" for u in units):
        out.append("make recorded no command of the run target")
    ran = set().union(*(u.ran for u in units))
    named = set().union(*(u.programs for u in units if u.result))       # their command is in the list already
    return out + [f"./{t}: DID NOT RUN (no run target runs it)" for t in tests if t not in ran | named]


def make_words(flags):
    """The variables a make passes on in MAKEFLAGS, as arguments; -j and the job server stay behind. Also its -jN."""
    words = re.findall(r"(?:\\.|\S)+", flags)
    jobs = [int(m.group(1)) for m in (re.fullmatch(r"-j(\d+)", w) for w in words) if m]
    given = [re.sub(r"\\(.)", r"\1", w) for w in words if re.match(r"\w+[:+?]?=", w)]
    return [w for w in given if not re.match(r"(JOBS|SHELL)\b", w)], jobs[-1] if jobs else 0


def default_jobs(env, make_jobs):
    if env.get("JOBS"):
        return int(env["JOBS"])
    return make_jobs or os.cpu_count() or 1


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, help="compiles and suites at once (JOBS, make's -jN, or the CPU count)")
    ap.add_argument("--max-time", type=float, default=float(os.environ.get("HOST_SUITE_MAX", 1200)),
                    help="seconds one suite may run, 0: no limit (HOST_SUITE_MAX, default 1200)")
    ap.add_argument("--idle-time", type=float, default=float(os.environ.get("HOST_SUITE_IDLE", 300)),
                    help="seconds without output or CPU use before a suite counts as stuck (HOST_SUITE_IDLE, 300)")
    ap.add_argument("--build-time", type=float, default=float(os.environ.get("HOST_BUILD_MAX", 3600)),
                    help="seconds the whole build may take (HOST_BUILD_MAX, default 3600)")
    ap.add_argument("--make", default="make", help="the make to use")
    ap.add_argument("--tests", default="", help="programs that must run, separated by spaces")
    ap.add_argument("--directory", default=HERE, help=argparse.SUPPRESS)
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    variables, make_jobs = make_words(os.environ.get("MAKEFLAGS", ""))
    jobs = max(1, args.jobs or default_jobs(os.environ, make_jobs))
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    signal.signal(signal.SIGHUP, lambda *_: sys.exit(129))
    os.chdir(args.directory)
    env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
    runner = Runner(jobs, args.max_time, args.idle_time)
    tmp = tempfile.mkdtemp(prefix="host-suites-")
    try:
        recorder, record = os.path.join(tmp, "sh"), os.path.join(tmp, "record")
        os.mkdir(record)
        with open(recorder, "w", encoding="ascii") as f:
            f.write(RECORDER)
        os.chmod(recorder, 0o755)
        say(f"host tests: building, {jobs} at once")
        began = time.monotonic()
        status = runner.command([args.make, "-s", "--no-print-directory", f"-j{jobs}", "run", f"SHELL={recorder} $@",
                                 *variables], args.build_time, {**env, "HOST_SUITES_RECORD": record})
        built = time.monotonic() - began
        if status:
            say(f"host tests: FAILED: the build ended with {status} after {built:.0f} s; no suite was run")
            return 1
        try:
            units = read_record(record)
        except ValueError as e:
            say(f"host tests: FAILED {e}; no suite was run")
            return 1
        say(f"host tests: built in {built:.0f} s; running {len(units)} commands, {jobs} at once")
        began = time.monotonic()
        runner.run(units)
        ran = time.monotonic() - began
    except KeyboardInterrupt:
        return 130
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    say("host tests: slowest: " + ", ".join(f"{u.short} {u.took:.0f} s"
                                            for u in sorted(units, key=lambda u: -u.took)[:8]))
    say(f"host tests: build {built:.0f} s, suites {ran:.0f} s ({sum(u.took for u in units):.0f} s one after another), "
        f"{jobs} at once")
    bad = problems(units, args.tests.split())
    for b in bad:
        say(f"host tests: FAILED {b}")
    say(f"host tests: {len(units)} commands, " + (f"{len(bad)} FAILED" if bad else "all ok"))
    return 1 if bad else 0


def self_test():
    import unittest

    makefile = """
CC = cc
TESTS := a b c
all: run
run: run-x run-y $(TESTS)
\t./a
\techo ./b; ./b > b.out; status=$$?; tail -1 b.out; exit $$status
\t@printf 'x' > made
\t@cat made b.out
a b c d e: ; @printf '%s\\n' '#!/bin/sh' '$(BODY_$@)' > $@; chmod +x $@
run-x: c
\t./c --flag\t# a note
\t@# only a comment
run-y: d
\t./d
.PHONY: all run run-x run-y
"""

    class Tests(unittest.TestCase):
        def setUp(self):
            self.dir = tempfile.mkdtemp(prefix="host-suites-test-")
            self.addCleanup(shutil.rmtree, self.dir)
            with open(os.path.join(self.dir, "Makefile"), "w", encoding="ascii") as f:
                f.write(makefile)

        def go(self, *more, tests="a b c", recipe="", **bodies):
            """recipe: commands of one more run target, which has d and e to run"""
            if recipe:
                with open(os.path.join(self.dir, "Makefile"), "a", encoding="ascii") as f:
                    f.write("run: run-w\nrun-w: d e\n" + "".join(f"\t{c}\n" for c in recipe.split("\n")))
            env = {**os.environ, "JOBS": "3", "MAKEFLAGS": "", **{f"BODY_{k}": v for k, v in bodies.items()}}
            began = time.monotonic()
            r = subprocess.run([sys.executable, os.path.abspath(__file__), "--directory", self.dir, "--tests", tests,
                                *more], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8")
            self.took = time.monotonic() - began
            return r.returncode, r.stdout

        def test_all_good(self):
            code, out = self.go(a="echo from a", b="echo b1; echo b2", c='echo "c got $$1"')
            self.assertEqual(code, 0, out)
            self.assertIn("./a\nfrom a\n  [./a: ok", out)
            self.assertIn("./b\nb2\n  [./b: ok", out)
            self.assertIn("c got --flag\n", out)
            self.assertIn("\nxb1\nb2\n", out)
            self.assertIn("6 commands, all ok", out)

        def test_failures_are_named_and_the_rest_runs(self):
            code, out = self.go(a="echo no; exit 3", c="kill -SEGV $$$$", d="echo from d")
            self.assertEqual(code, 1)
            self.assertIn("host tests: FAILED ./a: FAILED: status 3", out)
            self.assertRegex(out, r"host tests: FAILED \./c --flag.*SIGSEGV")
            self.assertIn("from d", out)
            self.assertIn("2 FAILED", out)

        def test_a_test_no_target_runs(self):
            code, out = self.go(tests="a b c lost")
            self.assertEqual(code, 1)
            self.assertIn("FAILED ./lost: DID NOT RUN", out)

        def test_programs_in_a_group(self):
            code, out = self.go(tests="a b c d e", recipe="if true; then ./d > d.out && ./e; else ./e; fi",
                                d="echo d", e="echo from e")
            self.assertEqual(code, 0, out)
            self.assertIn("from e", out)

        def test_a_named_program_that_never_ran(self):
            for recipe in ("if false; then ./e; fi", "./d || ./e", "echo ./e", "echo starting; : ./e",
                           "sh -c 'exit 0' ./e", "./d; exit 0; ./e"):
                with self.subTest(recipe):
                    self.setUp()
                    code, out = self.go(tests="a b c d e", recipe=recipe)
                    self.assertEqual(code, 1, out)
                    self.assertRegex(out, r"host tests: FAILED .*\./e:? DID NOT RUN")
                    self.assertIn(" FAILED", out.splitlines()[-1])

        def test_a_hidden_failure(self):
            for recipe, e, want in (("./e; true", "exit 3", "./e ended with status 3"),
                                    ("./e | cat", "kill -SEGV $$$$", "./e ended with status 139"),
                                    ("./e; ./e || true", "test ! -f once && touch once", "./e ended with status 1")):
                with self.subTest(recipe):
                    self.setUp()
                    code, out = self.go(tests="a b c d e", recipe=recipe, e=e)
                    self.assertEqual(code, 1, out)
                    self.assertIn(f"status 0, but {want}", out)

        def test_a_program_a_script_starts(self):
            with open(os.path.join(self.dir, "run.sh"), "w", encoding="ascii") as f:
                f.write('"$1" & sleep 0.5; kill $!; wait; exit 0\n')
            code, out = self.go(tests="a b c d e", recipe="sh run.sh ./e", e="touch e.started; exec sleep 63.25")
            self.assertEqual(code, 0, out)
            self.assertTrue(os.path.exists(os.path.join(self.dir, "e.started")))
            self.assertFalse([p for p in procwatch.processes().values() if p.cmd.startswith("sleep 63.25")])

        def test_a_command_cut_short(self):
            record = os.path.join(self.dir, "record")
            os.mkdir(record)
            for text in ("./a\0./b", "./b", ""):
                with open(os.path.join(record, "run"), "w", encoding="ascii") as f:
                    f.write(text)
                self.assertRaisesRegex(ValueError, "make run: .*incompletely", read_record, record)
            with open(os.path.join(record, "run"), "w", encoding="ascii") as f:
                f.write("./a\0./b\0")
            self.assertEqual([u.cmd for u in read_record(record)], ["./a", "./b"])

        def test_what_a_fast_suite_leaves_running_is_stopped(self):
            code, out = self.go(a="sleep 62.25 > /dev/null 2>&1 &")
            self.assertEqual(code, 0, out)
            self.assertIn("stopped what it left running: sleep 62.25", out)
            self.assertFalse([p for p in procwatch.processes().values() if p.cmd.startswith("sleep 62.25")])

        def test_build_failure(self):
            with open(os.path.join(self.dir, "Makefile"), "a", encoding="ascii") as f:
                f.write("run: broken\nbroken: ; @echo a mistake; false\n")
            code, out = self.go(a="echo ran a")
            self.assertEqual(code, 1)
            self.assertIn("cc broken: FAILED, status 1", out)
            self.assertIn("no suite was run", out)
            self.assertNotIn("ran a", out)

        def test_hung_suite_is_stopped_and_named(self):
            code, out = self.go("--idle-time", "2", a="sleep 61.25 & sleep 61.25", c="echo from c")
            self.assertEqual(code, 1)
            self.assertIn("FAILED ./a: STOPPED: no output and no CPU use for 2 s", out)
            self.assertIn("from c", out)
            self.assertFalse([p for p in procwatch.processes().values() if p.cmd.startswith("sleep 61.25")])

        def test_silent_but_busy_suite_goes_on(self):
            code, out = self.go("--idle-time", "2", a="end=$$(($$(date +%s) + 5)); "
                                "while [ $$(date +%s) -lt $$end ]; do :; done")
            self.assertEqual(code, 0, out)
            self.assertGreater(self.took, 4)

        def test_max_time(self):
            code, out = self.go("--max-time", "2", a="while :; do :; done")
            self.assertEqual(code, 1)
            self.assertIn("FAILED ./a: STOPPED: ran longer than 2 s", out)

        def test_no_result_fails(self):
            unit = Unit("run", 0, "./a")
            self.assertEqual(problems([unit], []), ["./a: NO RESULT"])
            unit.result = ""
            self.assertEqual(problems([unit], ["a"]), ["./a: DID NOT RUN (no run target runs it)"])
            self.assertEqual(unit.unproven("start a\n"), "./a did not end")
            self.assertEqual(unit.unproven("start a\nend a 0\n"), "")
            self.assertEqual(problems([unit], ["a"]), [])
            self.assertTrue(problems([], []))

        def test_order(self):
            units = [Unit("run", i, c) for i, c in enumerate(
                ["./a", "python3 x.py out", "./b out", "./c --z", "./gfxTest", "./gfxTestZh",
                 "python3 f4stub_wire_check.py ./s", "./a > a.txt"])]
            units += [Unit("run-z", 0, "./a"), Unit("run-z", 1, "./q"),
                      Unit("run-stubtool-frame", 0, "python3 stubtool_frame_check.py")]
            r = Runner(9, 0, 0)
            can = lambda: [u.cmd for u in units if r.ready(u, units)]  # noqa: E731
            self.assertEqual(can(), ["./a", "./c --z", "./gfxTest", "./gfxTestZh", "./a > a.txt", "./a", "./q"])
            r.running = [units[0], units[4]]
            self.assertEqual(can(), ["./c --z", "./q"])
            r.running = []
            units[0].result = ""
            self.assertIn("python3 x.py out", can())
            self.assertNotIn("./b out", can())
            for u in units:
                if not u.alone:
                    u.result = ""
            self.assertEqual(can(), ["python3 f4stub_wire_check.py ./s", "python3 stubtool_frame_check.py"])
            r.running = [units[6]]
            units[3].result = None
            self.assertEqual(can(), [])

        def test_make_flags(self):
            self.assertEqual(make_words(r"w -j8 --jobserver-auth=3,4 -- CC=gcc\ -m64 SANITIZE=1 JOBS=3"),
                             (["CC=gcc -m64", "SANITIZE=1"], 8))
            self.assertEqual(make_words(" --jobserver-fds=3,4 -j - COVERAGE=1"), (["COVERAGE=1"], 0))
            self.assertEqual(default_jobs({"JOBS": "2"}, 8), 2)
            self.assertEqual(default_jobs({}, 8), 8)

    return procwatch.run_tests(Tests)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
