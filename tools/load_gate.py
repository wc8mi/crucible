#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Starts a test run when this computer has room for it (docs/dev/testing.md, "Sharing a computer between test runs").

  python3 tools/load_gate.py [options] -- <command> [argument ...]
  python3 tools/load_gate.py --status
  python3 tools/load_gate.py --self-test

At most SLOTS runs go side by side. A waiting run reads the load every --interval seconds, and at most one run starts per
interval, so the load of the run let in last shows before the next one is let in.

The gate becomes the command (exec), so there is nothing left to supervise: the status, the output and the signals are the
command's own, and the slot is a file lock that the kernel frees when the run's processes are gone, however they ended.
A run held too long, or one that uses no CPU, is reported to the runs that wait. Nothing is stopped.
"""
import argparse
import contextlib
import fcntl
import os
import re
import signal
import subprocess
import sys
import time

SLOTS = 2                           # fixed, so all runs on a computer agree on it
NO_ROOM = 75                        # the status when the run was not started
INSIDE = "CRUCIBLE_LOAD_GATE"       # set for the command: a gate inside a run starts its command at once
CLOCK = getattr(time, "CLOCK_BOOTTIME", None) or time.CLOCK_MONOTONIC_RAW   # one for all processes, counts sleep too


def now():
    return time.clock_gettime(CLOCK)


def load():
    return os.getloadavg()[0] / (os.cpu_count() or 1)


def say(text):
    print(f"load gate: {time.strftime('%H:%M:%S')} {text}", file=sys.stderr, flush=True)


def lock(path):
    """The open file with an exclusive lock on it, or None when another process has it."""
    fd = os.open(path, os.O_RDWR | os.O_CREAT, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        os.close(fd)
        return None
    return fd


def write(fd, text):
    os.ftruncate(fd, 0)
    os.pwrite(fd, text.encode(), 0)


def cpu(pid):
    """The CPU time of the process and of each one below it. Empty when it is gone."""
    out = subprocess.run(["ps", "-axo", "pid=,ppid=,time="], stdout=subprocess.PIPE, encoding="ascii", check=True).stdout
    rows = [ln.split() for ln in out.splitlines()]
    tree = {str(pid)}
    while more := {p for p, parent, _ in rows if parent in tree} - tree:
        tree |= more
    return frozenset((p, t) for p, _, t in rows if p in tree)


class Gate:
    def __init__(self, args):
        self.args = args
        self.caller = os.getppid()
        self.deadline = now() + args.max_wait
        self.seen = {}              # slot: its run, its CPU times, since when they are the same
        os.makedirs(args.directory, mode=0o700, exist_ok=True)

    def path(self, name):
        return os.path.join(self.args.directory, str(name))

    def runs(self):
        """The slots in use: number, pid, seconds held, command."""
        for n in range(SLOTS):
            with contextlib.suppress(OSError, ValueError):
                fd = lock(self.path(n))
                if fd is not None:
                    os.close(fd)
                    continue
                with open(self.path(n), encoding="utf-8", errors="replace") as f:
                    pid, start, command = f.read().split(" ", 2)
                yield n, int(pid), now() - float(start), command

    def problems(self):
        """Why a run that holds a slot needs a look."""
        for n, pid, held, command in self.runs():
            use = cpu(pid)
            if self.seen.get(n, (0, 0))[:2] != (pid, use):
                self.seen[n] = pid, use, now()
            still = now() - self.seen[n][2]
            what = f"slot {n}, pid {pid}, held for {held / 60:.0f} min: {command}"
            if not use:
                yield f"the command has ended, but something it started still runs: {what}"
            elif still >= self.args.stuck:
                yield f"it looks stuck, no CPU use for {still / 60:.0f} min: {what}"
            elif held >= self.args.long:
                yield f"it takes long: {what}"

    def attempt(self):
        """Becomes the command if there is room, else returns why not and the seconds until the next look."""
        door = lock(self.path("door"))          # closed by exec, so held until the run has started
        if door is None:
            return "another run is starting", 1
        try:
            with contextlib.suppress(ValueError):
                left = float(os.pread(door, 64, 0)) + self.args.interval - now()
                if 0 < left <= self.args.interval:
                    return "a run started less than an interval ago", left
            if (at := load()) > self.args.max_load:
                return f"the load is {at:.2f} per core, the limit {self.args.max_load:.2f}", self.args.interval
            for n in range(SLOTS):
                slot = lock(self.path(n))
                if slot is not None:
                    break
            else:
                return f"{SLOTS} runs are going", self.args.interval
            write(door, str(now()))
            write(slot, f"{os.getpid()} {now()} {' '.join(self.args.command)}")
            os.set_inheritable(slot, True)      # held by the command, and by what inherits it
            try:
                self.launch()
            finally:
                os.close(slot)
        finally:
            os.close(door)

    def launch(self):
        """The only place that starts a run, and the only one that decides whether it is too late. A signal that cancels
        the wait needs no check: it ends this process, which would have become the run."""
        environment = {**os.environ, INSIDE: "1"}
        if os.getppid() != self.caller and signal.getsignal(signal.SIGHUP) != signal.SIG_IGN:
            sys.exit("load gate: the program that asked for the run is gone. The run was not started")
        if now() >= self.deadline:
            raise TimeoutError
        os.execvpe(self.args.command[0], self.args.command, environment)

    def wait(self):
        said = None
        while True:
            why, pause = self.attempt()
            told = [why, *self.problems()]
            if (news := [re.sub(r"[\d.]+", "", t) for t in told]) != said:     # not again for a new number alone
                say("waiting: " + "\n  ".join(told))
                said = news
            if now() >= self.deadline:
                raise TimeoutError
            time.sleep(max(0, min(pause, self.args.interval, self.deadline - now())))


def main():
    ap = argparse.ArgumentParser(description="Starts a test run when this computer has room for it.")
    ap.add_argument("--interval", type=float, default=120, help="seconds between two looks at the load (120)")
    ap.add_argument("--max-load", type=float, default=0.75, help="load average per core (0.75)")
    ap.add_argument("--max-wait", type=float, default=14400, help="seconds a run may wait (14400)")
    ap.add_argument("--long", type=float, default=10800, help="seconds before a run is reported as long (10800)")
    ap.add_argument("--stuck", type=float, default=1200, help="seconds without CPU use before it is reported (1200)")
    ap.add_argument("--directory", default=os.path.expanduser("~/.cache/crucible/load-gate"), help=argparse.SUPPRESS)
    ap.add_argument("--status", action="store_true", help="show the runs and the load")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("command", nargs=argparse.REMAINDER)
    args = ap.parse_args()
    args.command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if args.self_test:
        return self_test()
    # as if this program had never been here: Python's own handlers and ignored signals are not for the command
    if signal.getsignal(signal.SIGINT) is signal.default_int_handler:
        signal.signal(signal.SIGINT, signal.SIG_DFL)
    signal.signal(signal.SIGPIPE, signal.SIG_DFL)
    signal.signal(signal.SIGXFSZ, signal.SIG_DFL)
    if args.status:
        gate = Gate(args)
        for n, pid, held, command in gate.runs():
            print(f"slot {n}: pid {pid}, {held / 60:.0f} min: {command}{'' if held < args.long else '  (long)'}")
        print(f"load {load():.2f} per core, {os.cpu_count()} cores, {SLOTS} slots")
        return 0
    if not args.command:
        ap.error("a command is needed")
    try:
        if os.environ.get(INSIDE):
            os.execvp(args.command[0], args.command)
        Gate(args).wait()
    except TimeoutError:
        say(f"no room within {args.max_wait:.0f} s. The run was not started")
        return NO_ROOM
    except OSError as e:
        say(f"the run was not started: {e}")
        return 127


def self_test():
    import tempfile
    import unittest
    me = os.path.abspath(__file__)

    class Tests(unittest.TestCase):
        def setUp(self):
            d = tempfile.TemporaryDirectory()
            self.addCleanup(d.cleanup)
            self.dir, self.ran = d.name, os.path.join(d.name, "ran")
            self.env = {k: v for k, v in os.environ.items() if k != INSIDE}

        def start(self, script, *options, patch="", **kw):
            opts = ["--directory", self.dir, "--interval", "0.2", "--max-load", "1e9", "--max-wait", "20", *options]
            argv = [me, *opts, "--", "/bin/sh", "-c", script]
            code = f"import sys, os, time; sys.path.insert(0, {os.path.dirname(me)!r}); import load_gate as g\n" \
                   f"def late(f): return lambda *a: (f(*a), time.sleep(1.5))[0]\n{patch}\n" \
                   f"sys.argv = {argv!r}; sys.exit(g.main())"
            p = subprocess.Popen([sys.executable, "-c", code], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 encoding="utf-8", env=self.env, **kw)
            self.addCleanup(lambda: (p.poll() is None and p.kill(), p.communicate()))
            return p

        def until(self, true, seconds=15):
            end = time.monotonic() + seconds
            while not true():
                self.assertLess(time.monotonic(), end, "nothing happened")
                time.sleep(0.02)

        def lines(self):
            try:
                with open(self.ran, encoding="ascii") as f:
                    return f.read().split()
            except FileNotFoundError:
                return []

        def hold(self, *options, script="exec sleep 60"):
            had = len(self.lines())
            p = self.start(f"echo x >> {self.ran}; {script}", *options)
            self.until(lambda: len(self.lines()) > had)
            return p

        def next_run_works(self):
            p = self.start(f"echo next; echo err >&2; test -n \"${INSIDE}\"; exit 7")
            out = p.communicate(timeout=15)[0]
            self.assertEqual((p.returncode, "next" in out, "err" in out), (7, True, True), out)

        def test_status_output_and_side_by_side(self):
            self.next_run_works()
            self.hold()
            self.hold()                                 # two at once
            p = self.start("echo third", "--max-wait", "1")
            out = p.communicate(timeout=15)[0]
            self.assertEqual(p.returncode, NO_ROOM, out)
            self.assertNotIn("third", out)

        def test_one_run_starts_per_interval(self):
            for _ in range(2):
                self.start(f"date +%s >> {self.ran}", "--interval", "3")
            self.until(lambda: len(self.lines()) == 2)
            a, b = map(int, self.lines())
            self.assertGreaterEqual(b - a, 2)

        def test_waits_for_a_low_load(self):
            p = self.start(f"echo x >> {self.ran}", "--max-load", "0.5",
                           patch=f"g.load = lambda: 0.1 if os.path.exists({self.dir!r} + '/low') else 0.9")
            self.assertIn("the load is 0.90", p.stdout.readline())
            self.assertEqual(self.lines(), [])
            open(os.path.join(self.dir, "low"), "w").close()
            self.assertEqual(p.wait(15), 0)
            self.assertEqual(len(self.lines()), 1)

        def test_nothing_starts_after_the_deadline(self):
            # each step before the start in turn takes longer than the run may wait
            for step in ("load", "lock", "write", "Gate.launch"):
                late = "real = g.Gate.launch\ndef slow(s): time.sleep(1.5); real(s)\ng.Gate.launch = slow" \
                    if step == "Gate.launch" else f"g.{step} = late(g.{step})"
                with self.subTest(step):
                    p = self.start(f"echo x >> {self.ran}", "--max-wait", "1", patch=late)
                    out = p.communicate(timeout=30)[0]
                    self.assertEqual((p.returncode, self.lines()), (NO_ROOM, []), out)
            self.next_run_works()

        def test_nothing_starts_after_a_stop_past_the_deadline(self):
            p = self.start(f"echo x >> {self.ran}", "--max-load", "-1", "--max-wait", "2")
            p.stdout.readline()
            p.send_signal(signal.SIGSTOP)
            time.sleep(2.5)
            p.send_signal(signal.SIGCONT)
            self.assertEqual((p.wait(15), self.lines()), (NO_ROOM, []))

        def test_a_cancelled_or_killed_wait_starts_nothing(self):
            for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP, signal.SIGKILL):
                with self.subTest(sig):
                    p = self.start(f"echo x >> {self.ran}", "--max-load", "0.5",
                                   patch=f"g.load = lambda: 0.1 if os.path.exists({self.dir!r} + '/low{sig}') else 0.9")
                    p.stdout.readline()
                    p.send_signal(sig)
                    self.assertEqual(p.wait(15), -sig)
                    open(os.path.join(self.dir, f"low{sig}"), "w").close()
            time.sleep(0.5)
            self.assertEqual(self.lines(), [])
            self.next_run_works()

        def test_nothing_starts_when_the_caller_is_gone(self):
            code = f"import subprocess, sys, time; subprocess.Popen({[sys.executable, me]!r} + ['--directory', " \
                   f"{self.dir!r}, '--interval', '1', '--max-load', '1e9', '--', 'touch', {self.ran!r}]); time.sleep(60)"
            door = lock(os.path.join(self.dir, "door"))
            caller = subprocess.Popen([sys.executable, "-c", code], env=self.env, stderr=subprocess.PIPE)
            self.assertIn(b"waiting", caller.stderr.readline())
            caller.kill()
            caller.wait()
            os.close(door)
            self.assertIn(b"is gone", caller.stderr.read())     # until the gate has ended
            caller.stderr.close()
            self.assertEqual(self.lines(), [])

        def test_the_next_run_after_a_killed_one(self):
            for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGKILL):
                with self.subTest(sig):
                    for p in (self.hold(), self.hold()):
                        p.send_signal(sig)
                        self.assertEqual(p.wait(15), -sig)      # the run itself gets the signal
                    self.next_run_works()

        def test_a_stuck_and_a_long_run_are_reported(self):
            a, b = self.hold(), self.hold(script="while :; do :; done")
            p = self.start("echo x", "--max-wait", "6", "--stuck", "2", "--long", "4", "--interval", "0.5")
            out = p.communicate(timeout=20)[0]
            self.assertRegex(out, f"stuck, no CPU use for 0 min: slot ., pid {a.pid}")
            self.assertRegex(out, f"takes long: slot ., pid {b.pid}")
            self.assertNotRegex(out, f"stuck.*pid {b.pid}")
            self.assertEqual((p.returncode, a.poll(), b.poll()), (NO_ROOM, None, None))     # reported, not stopped

        def test_what_a_run_leaves_keeps_its_slot(self):
            pids = os.path.join(self.dir, "pids")
            for _ in range(2):
                p = self.hold(script=f"sleep 60 > /dev/null 2>&1 & echo $! >> {pids}")
                self.assertEqual(p.wait(15), 0)
            p = self.start("echo x", "--max-wait", "1")
            self.assertIn("something it started still runs", p.communicate(timeout=15)[0])
            with open(pids, encoding="ascii") as f:
                for pid in f.read().split():
                    os.kill(int(pid), signal.SIGKILL)
            self.next_run_works()

        def test_no_such_command_and_a_gate_inside_a_run(self):
            base = [sys.executable, me, "--directory", self.dir, "--interval", "0.1", "--max-load", "1e9", "--"]
            p = subprocess.run([*base, "/no/such"], stderr=subprocess.PIPE, env=self.env, timeout=15)
            self.assertEqual(p.returncode, 127)
            self.hold()
            p = self.start(" ".join([*base, "echo", "inside"]))
            self.assertIn("inside", p.communicate(timeout=15)[0])

    # the tests mostly sleep, so each runs in a process of its own, all at once
    names = unittest.TestLoader().getTestCaseNames(Tests)
    if one := os.environ.get("LOAD_GATE_TEST"):
        return not unittest.TextTestRunner(stream=sys.stdout).run(Tests(one)).wasSuccessful()
    ps = {n: subprocess.Popen([sys.executable, me, "--self-test"], env={**os.environ, "LOAD_GATE_TEST": n},
                              stdout=subprocess.PIPE, encoding="utf-8") for n in names}
    bad = [n for n, p in ps.items() if (out := p.communicate()[0], p.returncode)[1] and not print(out)]
    print(f"load_gate: {len(names)} tests, {len(bad)} failed {' '.join(bad)}")
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
