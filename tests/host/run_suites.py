#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Builds the host tests and runs their suites several at once (docs/dev/testing.md, "Running the suites in parallel").

  make -C tests/host                run every suite (this script), JOBS at once
  make -C tests/host JOBS=1         one at a time
  make -C tests/host run            the plain recipes, in order
  python3 tests/host/run_suites.py --self-test

The Makefile stays the only list of suites, and make gives the only verdict:

  1. `make run` compiles the tests with a shell of our own, which writes down each command of the run, run-* and
     check-run targets (its arguments and environment) instead of running it.
  2. The commands run here, exactly as make gave them, several at once. What was written down only decides when:
       - a command that only names a test (./fooTest --flag) starts whenever a job is free
       - any other command (a file argument, a pipeline, a script) starts when all commands before it in its target are
         done
       - a program never runs twice at once, nor two suites of SHARED; those of ALONE run by themselves, at the end
  3. `make run` again, one command after another. Its shell answers each command with the status it had in 2, and runs
     one that has none. The status of this make is the result.

The runner adds one rule: a suite that runs too long, or neither writes nor uses the CPU for too long, is stopped with
its processes, and the run fails.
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

# A program in a command
PROGRAM = re.compile(r"(?<![\w./])\./(\w+)(?![\w./])")

SAMPLE = 2.0            # seconds between looks at the running suites' processes

# The shells given to make. $1 is make's target ($@; missing outside a recipe), the rest what make gives any shell. A
# $(shell ...) in a recipe is not one of its commands: it writes to a pipe, and make's own output is a file (command()).
# The words in braces are quoted for the shell when they are filled in
SHELL = r"""#!/bin/sh
case $1 in
-*) exec {shell} "$@" ;;
run|run-*|check-run)
	if [ -p /dev/stdout ]; then shift; exec {shell} "$@"; fi
	at={record}/$1; shift; n=0
{command}
esac
target=$1; shift
out=$({shell} "$@" 2>&1); status=$?
for c do :; done
if [ $status = 0 ]; then printf 'cc %s\n%s' "$target" "${out:+$out
}"; else printf '%s\n%s\ncc %s: FAILED, status %s\n' "$c" "$out" "$target" $status; fi
exit $status
"""
RECORD = r"""	while [ -d "$at.$n" ]; do n=$((n+1)); done
	mkdir "$at.$n" && printf '%s\0' "$@" > "$at.$n/argv" && env -0 > "$at.$n/env"
	exit ;;"""
ANSWER = r"""	while [ -d "$at.$n" ]; do
		if [ -f "$at.$n/status" ] && printf '%s\0' "$@" | cmp -s - "$at.$n/argv"; then
			read -r status < "$at.$n/status" && rm "$at.$n/status" && exit "$status"
			exit 125
		fi
		n=$((n+1))
	done
	for c do :; done
	printf '%s\0' "$c" >> {late} || exit 125
{environment}
	exec {shell} "$@" ;;"""
# What a command sees of the make that runs it, and not of ours
MAKE_ENV = ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES", "MAKE_TERMOUT", "MAKE_TERMERR", "MAKE_RESTARTS",
            "SHELL")


def write_shell(path, command, **words):
    text = SHELL.replace("{command}", command)
    for name, word in words.items():
        text = text.replace("{" + name + "}", word)
    with open(path, "w", encoding="utf-8", errors="surrogateescape") as f:
        f.write(text)
    os.chmod(path, 0o755)


def make_env():
    """Shell lines that give a command MAKE_ENV as this program got it."""
    return "\n".join(f"\texport {k}={shlex.quote(os.environ[k])}" if k in os.environ else f"\tunset {k}"
                     for k in MAKE_ENV)


def only_comment(cmd):
    return all(ln.lstrip().startswith("#") or not ln.strip() for ln in cmd.split("\n"))


class Unit:
    """One command of a run target."""

    def __init__(self, group, index, cmd, argv=(), env=None, directory=None):
        self.group, self.index, self.cmd = group, index, cmd
        self.argv, self.env, self.directory = argv, env, directory
        self.programs = set(PROGRAM.findall(cmd))
        plain = re.fullmatch(r"\./(\w+)((?: +--?[\w-]+)*)(?: *>[^;|&]*)?(?:\s+#.*)?", cmd)
        summary = re.match(r"echo \./(\w+); \./\1 > \1\.out; ", cmd)
        self.free = bool(plain or summary)
        self.name = "./" + summary.group(1) if summary else \
            cmd.strip() if cmd.startswith("./") and "\n" not in cmd else ""
        # For the status lines: no shell text, which can hold words that readers of the log look for ("passed").
        names = re.findall(r"[\w-]+\.py\b|(?<![\w.])\./\w+", cmd) or cmd.split()[:1]
        self.short = re.split(r" *[>;|&#]", self.name)[0] if self.name else \
            f"make {group}: " + ", ".join(dict.fromkeys(names))
        self.name = self.name or self.short
        self.header = None if summary else self.name
        self.alone = bool(ALONE.search(cmd))
        self.keys = set(self.programs)
        for i, names in enumerate(SHARED):
            if names & self.programs:
                self.keys.add(f"shared {i}")
        self.proc = self.out = self.watch = self.result = None
        self.began = self.took = 0.0


def read_record(directory):
    """The commands make wrote down, without those that are only a comment."""
    units = []
    for name in sorted(os.listdir(directory)):
        path = os.path.join(directory, name)
        group, _, index = name.rpartition(".")
        argv, env = (open(os.path.join(path, f), "rb").read().split(b"\0")[:-1] for f in ("argv", "env"))
        env = {k: v for k, _, v in (os.fsdecode(e).partition("=") for e in env) if k not in MAKE_ENV}
        env.update((k, os.environ[k]) for k in MAKE_ENV if k in os.environ)
        argv = [os.fsdecode(a) for a in argv]
        if not only_comment(argv[-1]):
            units.append(Unit(group, int(index), argv[-1], argv, env, path))
    return sorted(units, key=lambda u: (u.group, u.index))


def read_text(path):
    """A file's text, empty if there is none."""
    if not os.path.exists(path):
        return ""
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def say(text):
    print(text, flush=True)


class Runner:
    def __init__(self, jobs, max_time, idle_time, shell=("/bin/sh",)):
        self.jobs, self.max_time, self.idle_time = jobs, max_time, idle_time
        self.sample = min([SAMPLE] + [t / 4 for t in (max_time, idle_time) if t])
        self.shell = list(shell)
        self.running = []
        self.left = []          # commands that ended and left processes running, as make lets them
        self.guard = None

    # -- one command
    def start(self, unit):
        unit.out = tempfile.TemporaryFile()
        unit.began = time.monotonic()
        unit.proc = subprocess.Popen([*self.shell, *unit.argv], stdin=subprocess.DEVNULL, stdout=unit.out,
                                     stderr=subprocess.STDOUT, preexec_fn=os.setpgrp, env=unit.env)
        self.guard.add(unit.proc.pid)
        unit.watch = procwatch.Watch(unit.proc.pid, max_time=self.max_time, idle_time=self.idle_time)
        self.running.append(unit)

    def finish(self, unit, why=None):
        """Records the result for make, and prints the command's output in one piece."""
        if why:
            unit.watch.stop(say=say)
            unit.proc.wait()
        if procwatch.group_alive(unit.proc.pid) and unit.watch.members(procwatch.processes()):
            unit.watch.start = unit.watch.start or "ended"      # a later process with the leader's pid is another one
            self.left.append(unit)
        else:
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
            unit.result = ""
        with open(os.path.join(unit.directory, "status"), "w", encoding="ascii") as f:
            f.write(f"{124 if why else code if code >= 0 else 128 - code}\n")
        unit.out.seek(0)
        text = unit.out.read().decode("utf-8", "replace")
        unit.out.close()
        if text and not text.endswith("\n"):
            text += "\n"
        say((unit.header + "\n" if unit.header else "") + text +
            f"  [{unit.short}: {unit.result or 'ok'}, {unit.took:.1f} s]")

    def look_after_left(self, procs, stop=False):
        """Forgets the commands whose processes have all ended. stop: ends the others."""
        for unit in list(self.left):
            procs_left = unit.watch.members(procs)
            if procs_left and not stop:
                continue
            if procs_left:
                say(f"host tests: stopping what {unit.short} left running: " +
                    ", ".join(p.cmd[:60] for p in procs_left))
                unit.watch.stop(say=say)
            self.guard.remove(unit.proc.pid)
            self.left.remove(unit)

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
                    self.look_after_left(procs)
                    for unit in list(self.running):
                        why = unit.watch.check(procs, os.fstat(unit.out.fileno()).st_size)
                        if why and unit.proc.poll() is None:
                            self.finish(unit, why)
        except BaseException:
            self.abort("the run was stopped")
            raise
        finally:
            if self.left:
                self.look_after_left(procwatch.processes(), stop=True)
            self.guard.close()

    def command(self, argv, max_time, env):
        """Runs a make under the same watch: its status, or why it was stopped."""
        guard = procwatch.Guard()
        # Its output goes through a file, never a pipe: see SHELL
        with tempfile.TemporaryFile() as out:
            proc = subprocess.Popen(argv, env=env, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                                    preexec_fn=os.setpgrp)
            guard.add(proc.pid)
            watch = procwatch.Watch(proc.pid, max_time=max_time, idle_time=self.idle_time)
            shown = 0
            sampled = time.monotonic()
            try:
                while True:
                    status = proc.poll()
                    text = os.pread(out.fileno(), 1 << 20, shown)
                    if status is None and text:
                        text = text[:text.rfind(b"\n") + 1]        # whole lines while it runs
                    shown += len(text)
                    sys.stdout.write(text.decode("utf-8", "replace"))
                    sys.stdout.flush()
                    if status is not None:
                        if text:
                            continue
                        return status
                    time.sleep(0.02)
                    if time.monotonic() - sampled < self.sample:
                        continue
                    sampled = time.monotonic()
                    why = watch.check(procwatch.processes(), shown)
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


def make_words(flags):
    """What a make passes on in MAKEFLAGS, as arguments: the flags that change what fails or which rules there are, and
    the variables. -j and the job server stay behind. Also its -jN."""
    words = re.findall(r"(?:\\.|\S)+", flags)
    jobs = [int(m.group(1)) for m in (re.fullmatch(r"-j(\d+)", w) for w in words) if m]
    # The letters come first and without a dash, or each with its own (make 3.81, after a long option)
    short = "".join(w for i, w in enumerate(words) if re.fullmatch(r"-[A-Za-z]+" if i else "-?[A-Za-z]+", w))
    letters = [f"-{c}" for c in "eikrR" if c in short]
    given = [re.sub(r"\\(.)", r"\1", w) for w in words if re.match(r"\w+[:+?]?=", w)]
    return letters + [w for w in given if not re.match(r"(JOBS|SHELL)\b", w)], jobs[-1] if jobs else 0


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
    ap.add_argument("--shell", default="/bin/sh", help="the Makefile's SHELL")
    ap.add_argument("--directory", default=HERE, help=argparse.SUPPRESS)
    ap.add_argument("--self-test", action="store_true")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    given, make_jobs = make_words(os.environ.get("MAKEFLAGS", ""))
    jobs = max(1, args.jobs or default_jobs(os.environ, make_jobs))
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    signal.signal(signal.SIGHUP, lambda *_: sys.exit(129))
    os.chdir(args.directory)
    env = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES")}
    shell = shlex.split(args.shell)
    runner = Runner(jobs, args.max_time, args.idle_time, shell)
    # Versions of make differ in how they quote the path of a shell: keep it plain
    plain = re.fullmatch(r"[\w./+-]+", tempfile.gettempdir(), re.ASCII)
    tmp = tempfile.mkdtemp(prefix="host-suites-", dir=None if plain else "/tmp")
    try:
        record, late = os.path.join(tmp, "record"), os.path.join(tmp, "late")
        os.mkdir(record)
        words = {"record": shlex.quote(record), "shell": shlex.join(shell)}
        recorder, answerer = os.path.join(tmp, "sh"), os.path.join(tmp, "answer")
        write_shell(recorder, RECORD, **words)
        write_shell(answerer, ANSWER, late=shlex.quote(late), environment=make_env(), **words)

        def make_run(sh, *more):
            return runner.command([args.make, "-s", "--no-print-directory", *more, "run", f"SHELL={sh} $@",
                                   *given], args.build_time, env)

        say(f"host tests: building, {jobs} at once")
        began = time.monotonic()
        status = make_run(recorder, f"-j{jobs}")
        built = time.monotonic() - began
        if status:
            say(f"host tests: FAILED: the build ended with {status} after {built:.0f} s; no suite was run")
            return 1
        units = read_record(record)
        say(f"host tests: built in {built:.0f} s; running {len(units)} commands, {jobs} at once")
        began = time.monotonic()
        runner.run(units)
        ran = time.monotonic() - began
        say("host tests: make run, with these results")
        status = make_run(answerer)
        late = [c for c in read_text(late).split("\0")[:-1] if not only_comment(c)]
    except KeyboardInterrupt:
        return 130
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    say("host tests: slowest: " + ", ".join(f"{u.short} {u.took:.0f} s"
                                            for u in sorted(units, key=lambda u: -u.took)[:8]))
    say(f"host tests: build {built:.0f} s, suites {ran:.0f} s ({sum(u.took for u in units):.0f} s one after another), "
        f"{jobs} at once")
    stopped = any((u.result or "").startswith("STOPPED") for u in units)
    for cmd in late:
        say("host tests: run by make itself, one after another: " + " ".join(cmd.split())[:150])
    failed = [u for u in units if u.result != ""]
    for u in failed:
        say(f"host tests: FAILED {u.name}: {u.result or 'not run'}" if status or stopped else
            f"host tests: {u.name}: {u.result}, but make run does not count it")
    if status:
        say(f"host tests: FAILED make run: {status}")
    say(f"host tests: {len(units) + len(late)} commands, " + ("FAILED" if status or stopped else "all ok"))
    return 1 if status or stopped else 0


def self_test():
    import unittest

    makefile = """
all: ; @'$(PYTHON)' '$(RUNNER)' --directory . --make '$(firstword $(MAKE_COMMAND))' --shell '$(SHELL)' $(MORE)
run: run-x run-y a b c
\t./a
\techo ./b; ./b > b.out; status=$$?; tail -1 b.out; exit $$status
\t@printf 'x' > made
\t@cat made b.out
a b c d e: ; @printf '%s\\n' '#!/bin/sh' 'echo "$$0 $$*" >> ran' '$(BODY_$@)' > $@; chmod +x $@
run-x: c
\t./c --flag\t# a note
\t@# only a comment
run-y: d
\t./d
.PHONY: all run run-x run-y
"""

    class Tests(unittest.TestCase):
        def setUp(self, name="host-suites-test-"):
            self.dir = tempfile.mkdtemp(prefix=name)
            self.addCleanup(shutil.rmtree, self.dir)
            with open(os.path.join(self.dir, "Makefile"), "w", encoding="ascii") as f:
                f.write(makefile)

        def make(self, target, *words, more="", jobs="3", **bodies):
            env = {k: v for k, v in os.environ.items() if k not in MAKE_ENV or k == "SHELL"}
            env.update({"JOBS": jobs, "TMPDIR": self.dir, "MORE": more, "PYTHON": sys.executable,
                        "RUNNER": os.path.abspath(__file__), **{f"BODY_{k}": v for k, v in bodies.items()}})
            began = time.monotonic()
            r = subprocess.run(["make", "--no-print-directory", "-C", self.dir, target, *words], env=env,
                               stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               encoding="utf-8")
            self.took = time.monotonic() - began
            return r.returncode, r.stdout

        def recipe(self, text, rules=""):
            """Adds a run target with these lines, which has d and e to run. rules: more of the Makefile."""
            with open(os.path.join(self.dir, "Makefile"), "a", encoding="ascii") as f:
                f.write("run: run-w\nrun-w: d e\n" + "".join(f"\t{c}\n" for c in text.split("\n")) + rules + "\n")

        def go(self, more="", **bodies):
            return self.make("all", more=more, **bodies)

        def ran(self):
            """What the programs wrote down of their calls since the last look."""
            path = os.path.join(self.dir, "ran")
            lines = sorted(read_text(path).splitlines())
            if lines:
                os.remove(path)
            return lines

        def same(self, text, good, words=(), name="host-suites-test-", rules="", **bodies):
            """Plain make and the runner agree on a recipe, and a good run makes the same calls. Returns the outputs."""
            outs = []
            for target in "run", "all":
                self.setUp(name)
                self.recipe(text, rules)
                with open(os.path.join(self.dir, "helper"), "w", encoding="ascii") as f:
                    f.write('"$@"\nexit 0\n')
                code, out = self.make(target, *words, **bodies)
                self.assertEqual(code == 0, good, f"make {target}: {text}\n{out}")
                outs.append((out, self.ran()))
            if good:
                self.assertEqual(outs[0][1], outs[1][1], text)
                self.assertRegex(outs[1][0], r"host tests: \d+ commands, all ok\n")
            else:
                self.assertIn("host tests: FAILED", outs[1][0])
            return outs[0][0], outs[1][0]

        def test_same_verdict_as_make(self):
            bad, once = "exit 3", "test ! -f once && touch once"
            for text, e, good in (
                    ("./e", "", True), ("./e", bad, False), ("./e", "kill -SEGV $$$$", False),
                    ("-./e", bad, True), ("@-./e --x\n./d", bad, True), ("./e; true", bad, True),
                    ("./e | cat", bad, True),
                    ("true | ./e", bad, False), ("if false; then ./e; fi", bad, True), ("./d || ./e", bad, True),
                    ("./d && ./e", bad, False), ("sh helper ./e", bad, True), ("sh helper ./no-such-program", "", True),
                    ("./no-such-program", "", False), ("./e --first && exit 0; ./e --second", "", True),
                    ("./e --first && ./e --second", "", True), ("./e\n./e", once, False), ("./e\n-./e", once, True),
                    ("./e --same\n./e --same\n./e --same", "", True),
                    ("cd . && ./e 'two  words' \"$$HOME\" \\\n\t\t'x'",
                                                                       "", True),
                    ("# ./e", bad, True), ("exit 7", "", False), ("no-such-command", "", False)):
                with self.subTest(text, e=e):
                    self.same(text, good, e=e)

        def test_a_program_without_an_interpreter(self):
            broken = "printf '\\043!/no/such/shell\\n' > x; chmod +x x\n"
            self.same(broken + "sh helper ./x", True)
            self.same(broken + "./x", False)
            self.same(broken + "sh -c ./x x", False)

        def test_odd_paths(self):
            for name in "operator's checkout ", 'two "$HOME" ':
                with self.subTest(name):
                    self.same("sh helper ./e\n./d --x\n./e > e.out", True, name=name)
                    self.same("./d --x\nsh -c ./e", False, name=name, e="exit 3")

        def test_flags_and_variables(self):
            self.same("./e", True, ["-i"], e="exit 3")
            self.same("./e", False, ["-k"], e="exit 3")
            self.same("$(SAY)", False, ["SAY=./e --a 'b  c' && exit 4"])
            self.same("[[ -n $$BASH_VERSION ]] && ./e", True, ["SHELL=/bin/bash"])

        def test_the_same_environment(self):
            # Only these: a failure prints the output, and the others can hold secrets
            names = "FOO|BAR|X|JOBS|MAKE[A-Z_]*|MFLAGS|SHELL|HOST_[A-Z_]*"
            plain, ours = (re.findall(rf"^(?:{names})=.*", out, re.M) for out in self.same(
                f"env | grep -E '^({names})=' | sort", True, ["X=a  b"],
                rules='run-w: export FOO = for "$@" only\nrun-w: BAR = no'))
            self.assertIn('FOO=for "run-w" only', plain)
            self.assertEqual(plain, ours)

        def test_a_recipe_that_depends_on_what_ran(self):
            # make expands run-v's recipe when its turn comes, after ./d: the runner had written down another command
            for body, good in ('test "$$1"', True), ("exit 3", False):
                for target in "run", "all":
                    self.setUp()
                    self.recipe("./d", "run: run-v\nrun-v: run-w ; ./e $(shell ls made-by-*)")
                    code, out = self.make(target, d="touch made-by-d", e=body)
                    self.assertEqual(code == 0, good, out)
                    self.assertIn("./e made-by-d", self.ran())
                self.assertIn("run by make itself, one after another: ./e made-by-d", out)

        def test_shell_function_in_a_recipe(self):
            self.same("test \"$(shell echo x)\" = x && ./e", True)
            self.same("test -z \"$(shell echo x)\" && ./e", False)
            self.same("$(shell echo ./e --y)\n: $(shell exit 3)", True)

        def test_what_a_command_leaves_running_serves_the_next(self):
            self.same("(sleep 1; echo x > late; exec sleep 5) > /dev/null 2>&1 &\nsleep 2; test -f late && ./e", True)

        def test_nothing_recorded(self):
            """With no result at all, make runs everything itself."""
            write_shell(os.path.join(self.dir, "sh"), ANSWER, record=shlex.quote(os.path.join(self.dir, "none")),
                        late=shlex.quote(os.path.join(self.dir, "late")), environment="", shell="/bin/sh")
            for body, good in ("", True), ("exit 3", False):
                code, out = self.make("run", f"SHELL='{self.dir}/sh' $@", c=body)
                self.assertEqual(code == 0, good, out)
                self.assertIn("./c --flag", self.ran())
                os.remove(os.path.join(self.dir, "c"))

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
            self.assertNotEqual(code, 0)
            self.assertIn("host tests: FAILED ./a: FAILED: status 3", out)
            self.assertRegex(out, r"host tests: FAILED \./c --flag.*SIGSEGV")
            self.assertIn("from d", out)
            self.assertIn("6 commands, FAILED", out)

        def test_what_a_suite_leaves_running_is_stopped_at_the_end(self):
            code, out = self.go(a="sleep 64.25 > /dev/null 2>&1 &")
            self.assertEqual(code, 0, out)
            self.assertIn("stopping what ./a left running: sleep 64.25", out)
            self.assertFalse([p for p in procwatch.processes().values() if p.cmd.startswith("sleep 64.25")])

        def test_build_failure(self):
            with open(os.path.join(self.dir, "Makefile"), "a", encoding="ascii") as f:
                f.write("run: broken\nbroken: ; @echo a mistake; false\n")
            code, out = self.go(a="echo ran a")
            self.assertNotEqual(code, 0)
            self.assertIn("cc broken: FAILED, status 1", out)
            self.assertIn("no suite was run", out)
            self.assertNotIn("ran a", out)

        def test_hung_suite_is_stopped_and_named(self):
            code, out = self.go("--idle-time 2", a="sleep 61.25 & sleep 61.25", c="echo from c")
            self.assertNotEqual(code, 0)
            self.assertIn("FAILED ./a: STOPPED: no output and no CPU use for 2 s", out)
            self.assertIn("from c", out)
            self.assertFalse([p for p in procwatch.processes().values() if p.cmd.startswith("sleep 61.25")])

        def test_silent_but_busy_suite_goes_on(self):
            code, out = self.go("--idle-time 2", a="end=$$(($$(date +%s) + 5)); "
                                "while [ $$(date +%s) -lt $$end ]; do :; done")
            self.assertEqual(code, 0, out)
            self.assertGreater(self.took, 4)

        def test_max_time(self):
            code, out = self.go("--max-time 2", a="while :; do :; done")
            self.assertNotEqual(code, 0)
            self.assertIn("FAILED ./a: STOPPED: ran longer than 2 s", out)

        def test_a_stopped_suite_fails_even_if_ignored(self):
            self.recipe("-./e")
            code, out = self.go("--max-time 2", e="while :; do :; done")
            self.assertNotEqual(code, 0)
            self.assertIn("FAILED ./e: STOPPED: ran longer than 2 s", out)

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
            self.assertEqual(make_words("kis -j2 -- K=1"), (["-i", "-k", "K=1"], 2))
            self.assertEqual(make_words(" --jobserver-fds=3,4 -j - COVERAGE=1"), (["COVERAGE=1"], 0))
            self.assertEqual(default_jobs({"JOBS": "2"}, 8), 2)
            self.assertEqual(default_jobs({}, 8), 8)

    return procwatch.run_tests(Tests)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
