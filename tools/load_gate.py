#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Starts a test run only when this computer has room for it (docs/dev/testing.md, "Sharing a computer between test
runs"). For Linux and macOS.

  python3 tools/load_gate.py [options] -- <command> [argument ...]
  python3 tools/load_gate.py --status
  python3 tools/load_gate.py --self-test

A run needs one of a fixed number of slots. The waiting runs form a queue, first come first served. Every --interval
seconds the load average per core and the free memory are read once, and only a good reading lets the first in the queue
start; so no two runs start on the same reading. The interval is long enough for the reading to include the run let in
last. The run gets JOBS, its share of the cores.

A slot is a lock of the kernel's, free as soon as its run ends or dies. A run that takes longer than --max-time, or
neither writes, starts a process nor uses the CPU for --idle-time, is stopped with every process it started, and is a
failure (status 124). When this program is killed its run is stopped too. The slot is free only when they are all gone.
"""
import argparse
import fcntl
import json
import os
import re
import select
import signal
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import procwatch  # noqa: E402

INSIDE = "CRUCIBLE_LOAD_GATE"       # set for the run: a gate inside a run goes straight on
STATUS_STOPPED = 124
STATUS_NO_ROOM = 75
SAMPLE = 5.0


def setting(name, default):
    return float(os.environ.get(f"CRUCIBLE_LOAD_GATE_{name}", default))


def reading():
    """The 1 minute load average per core and the free memory in GB."""
    cores = os.cpu_count() or 1
    if os.path.exists("/proc/meminfo"):
        with open("/proc/meminfo", encoding="ascii") as f:
            free = int(re.search(r"^MemAvailable: *(\d+)", f.read(), re.M).group(1)) / 1e6
    else:
        out = subprocess.run(["sysctl", "-n", "kern.memorystatus_level", "hw.memsize"], stdout=subprocess.PIPE,
                             encoding="ascii", check=True).stdout.split()
        free = int(out[0]) / 100 * int(out[1]) / 1e9
    return os.getloadavg()[0] / cores, free


def lock(path, wait=False):
    """The open file with an exclusive lock on it, or None when another has it."""
    fd = os.open(path, os.O_RDWR | os.O_CREAT | os.O_CLOEXEC, 0o600)
    try:
        fcntl.flock(fd, fcntl.LOCK_EX | (0 if wait else fcntl.LOCK_NB))
    except BlockingIOError:
        os.close(fd)
        return None
    return fd


def say(text):
    print(f"load gate: {time.strftime('%H:%M:%S')} {text}", file=sys.stderr, flush=True)


class Gate:
    def __init__(self, args, read=reading, clock=time.time, sleep=time.sleep, say=say):
        self.args, self.read, self.clock, self.sleep, self.say = args, read, clock, sleep, say
        self.dir = args.directory
        os.makedirs(os.path.join(self.dir, "queue"), mode=0o700, exist_ok=True)
        self.slot = self.slot_fd = self.ticket = None
        self.held_up = None             # when a reading first kept this run waiting

    # -- the queue: a file per waiting run, locked by it, named by its number
    def join(self):
        mutex = lock(os.path.join(self.dir, "queue.lock"), wait=True)
        path = os.path.join(self.dir, "queue.next")
        try:
            with open(path, encoding="ascii") as f:
                number = int(f.read())
        except (OSError, ValueError):
            number = max([int(n) for n in os.listdir(os.path.join(self.dir, "queue")) if n.isdigit()], default=0) + 1
        with open(path, "w", encoding="ascii") as f:
            f.write(str(number + 1))
        self.ticket = os.path.join(self.dir, "queue", f"{number:010d}")
        self.ticket_fd = lock(self.ticket)
        os.close(mutex)

    def leave(self):
        os.unlink(self.ticket)
        os.close(self.ticket_fd)

    def ahead(self):
        """The runs before this one (all of them for one not in the queue). The file of one that died is removed."""
        count = 0
        for name in sorted(os.listdir(os.path.join(self.dir, "queue"))):
            path = os.path.join(self.dir, "queue", name)
            if path == self.ticket:
                break
            try:
                fd = os.open(path, os.O_RDWR)
            except FileNotFoundError:
                continue
            try:
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                os.unlink(path)
            except BlockingIOError:
                count += 1
            except FileNotFoundError:
                pass
            finally:
                os.close(fd)
        return count

    # -- the slots
    def slot_path(self, i):
        return os.path.join(self.dir, f"slot{i}")

    def take_slot(self):
        for i in range(self.args.slots):
            fd = lock(self.slot_path(i))
            if fd is not None:
                self.clear_leftover(i)
                self.slot, self.slot_fd = i, fd
                return True
        return False

    def drop_slot(self):
        if self.slot_fd is not None:
            os.close(self.slot_fd)
        self.slot = self.slot_fd = None

    def record(self, watch, name):
        path = self.slot_path(self.slot) + ".run"
        with open(path + ".new", "w", encoding="utf-8") as f:
            json.dump({"pid": watch.pid, "start": watch.start, "known": sorted(watch.known), "name": name,
                       "since": self.clock()}, f)
        os.replace(path + ".new", path)

    def clear_leftover(self, i):
        """Stops what a run left in a free slot: its gate and the gate's guard were both killed."""
        path = self.slot_path(i) + ".run"
        try:
            with open(path, encoding="utf-8") as f:
                old = json.load(f)
        except (OSError, ValueError):
            return
        watch = procwatch.Watch(old["pid"], True, start=old["start"], known=[tuple(k) for k in old["known"]])
        if old["start"] is not None and watch.members(procwatch.processes()):
            self.say(f"stopping what is left of a run whose gate was killed: {old['name']}")
            watch.stop(say=self.say)
        os.unlink(path)

    # -- admission
    def last_check(self, write=None):
        path = os.path.join(self.dir, "last-check")
        if write is not None:
            with open(path, "w", encoding="ascii") as f:
                f.write(repr(write))
            return write
        try:
            with open(path, encoding="ascii") as f:
                return float(f.read())
        except (OSError, ValueError):
            return float("-inf")

    def attempt(self, waited):
        """One try: None when admitted (the slot is held), else why not and the seconds until the next try."""
        a = self.args
        ahead = self.ahead()
        if ahead:
            return f"{ahead} waiting before this one", 1.0
        mutex = lock(os.path.join(self.dir, "admission.lock"), wait=True)
        try:
            if not self.take_slot():
                return f"all {a.slots} slots are in use", 1.0
            now, last = self.clock(), self.last_check()
            # a time in the future is from a clock that was set back
            if last <= now < last + a.interval:
                self.drop_slot()
                return f"the load is read every {a.interval:g} s", min(1.0, last + a.interval - now)
            self.last_check(now)
            load, free = self.read()
            why = []
            if load > a.max_load:
                why.append(f"load {load:.2f} per core, limit {a.max_load:g}")
            if free < a.min_free:
                why.append(f"{free:.1f} GB of memory free, at least {a.min_free:g} needed")
            if why and self.held_up is None:
                self.held_up = now
            if why and free >= a.min_free and now - self.held_up >= a.max_wait:
                self.say(f"the load has kept this run waiting for {now - self.held_up:.0f} s: "
                         f"starting in spite of it ({why[0]})")
                why = []
            if why:
                self.drop_slot()
                return "; ".join(why), 1.0
            self.say(f"starting in slot {self.slot + 1} of {a.slots} after {waited:.0f} s "
                     f"(load {load:.2f} per core, {free:.1f} GB free)")
            return None
        finally:
            os.close(mutex)

    def admit(self):
        """Waits for a slot; False when --give-up passed first."""
        self.join()
        began = self.clock()
        kind, told, told_at = None, "", 0.0
        try:
            while True:
                waited = self.clock() - began
                result = self.attempt(waited)
                if result is None:
                    return True
                why, pause = result
                if waited >= self.args.give_up:
                    self.say(f"FAILED: no room after {waited:.0f} s ({told or why}); the run was not started")
                    return False
                # The pause between two readings is news only when there was no reading yet
                if told and why.startswith("the load is read"):
                    why = told
                if re.sub(r"[\d.]+", "", why) != kind or self.clock() - told_at >= 60:
                    kind, told, told_at = re.sub(r"[\d.]+", "", why), why, self.clock()
                    self.say(f"waiting, {waited:.0f} s so far: {why}")
                self.sleep(max(0.05, pause))
        finally:
            self.leave()

    # -- the run
    def run(self, command):
        a = self.args
        name = " ".join(command)[:200]
        env = {**os.environ, INSIDE: str(self.slot + 1), "JOBS": str(a.jobs)}
        guard = procwatch.Guard(session=True)       # it holds the slot's lock too
        proc = None

        def stopped(sig, _frame):
            raise SystemExit(128 + sig)
        for sig in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
            signal.signal(sig, stopped)
        watch = why = None
        written = 0
        try:
            proc = subprocess.Popen(command, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, start_new_session=True)
            guard.add(proc.pid)
            watch = procwatch.Watch(proc.pid, True, a.max_time, a.idle_time)
            watch.members(procwatch.processes())
            self.record(watch, name)
            pipe, sampled = proc.stdout.fileno(), time.monotonic()
            sample = min([SAMPLE] + [t / 4 for t in (a.max_time, a.idle_time) if t])
            is_open = True
            while proc.poll() is None:
                if is_open and select.select([pipe], [], [], min(sample, 0.5))[0]:
                    data = os.read(pipe, 65536)
                    is_open = bool(data)
                    written += len(data)
                    self.write(data)
                elif not is_open:
                    time.sleep(0.05)
                if time.monotonic() - sampled < sample:
                    continue
                sampled = time.monotonic()
                procs = procwatch.processes()
                why = watch.check(procs, (written, [self.stamp(p) for p in a.progress_file]))
                self.record(watch, name)
                if why and proc.poll() is None:
                    self.say(f"FAILED: {name}: {why}; stopping it. Still running:")
                    for p in watch.members(procs):
                        self.say(f"  {p.pid} {p.cmd[:150]}")
                    break
                why = None
        except FileNotFoundError:
            self.say(f"FAILED: no such command: {command[0]}")
            return 127
        finally:
            if proc:
                for sig in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
                    signal.signal(sig, signal.SIG_IGN)
                left = watch.members(procwatch.processes()) if watch else []
                if left or proc.returncode is None:
                    if proc.returncode is not None:
                        self.say("stopping what the run left: " + ", ".join(p.cmd[:60] for p in left))
                    (watch or procwatch.Watch(proc.pid, True)).stop(say=self.say)
                proc.wait()
                while select.select([proc.stdout], [], [], 0)[0]:
                    data = os.read(proc.stdout.fileno(), 65536)
                    if not data:
                        break
                    self.write(data)
                try:
                    os.unlink(self.slot_path(self.slot) + ".run")
                except FileNotFoundError:
                    pass
            guard.close()
            self.drop_slot()
        if why:
            self.say(f"FAILED: {name}: stopped, {why}. Its processes are gone and the slot is free")
            return STATUS_STOPPED
        return proc.returncode if proc.returncode >= 0 else 128 - proc.returncode

    @staticmethod
    def write(data):
        try:
            sys.stdout.buffer.write(data)
            sys.stdout.buffer.flush()
        except BrokenPipeError:
            raise SystemExit(128 + signal.SIGPIPE) from None

    @staticmethod
    def stamp(path):
        """Changes when the file, or a file in the directory, is written."""
        newest = None
        for base, _, names in os.walk(path) if os.path.isdir(path) else [("", None, [path])]:
            for n in names:
                try:
                    st = os.stat(os.path.join(base, n))
                    newest = max(newest or (0, 0), (st.st_mtime_ns, st.st_size))
                except OSError:
                    pass
        return newest

    def status(self):
        load, free = self.read()
        print(f"load {load:.2f} per core (limit {self.args.max_load:g}), {free:.1f} GB free "
              f"(at least {self.args.min_free:g})")
        for i in range(self.args.slots):
            fd = lock(self.slot_path(i))
            if fd is not None:
                os.close(fd)
                print(f"slot {i + 1}: free")
                continue
            try:
                with open(self.slot_path(i) + ".run", encoding="utf-8") as f:
                    run = json.load(f)
                print(f"slot {i + 1}: pid {run['pid']}, {run['name']}")
            except (OSError, ValueError):
                print(f"slot {i + 1}: in use")
        mutex = lock(os.path.join(self.dir, "queue.lock"), wait=True)
        print(f"waiting: {self.ahead()}")
        os.close(mutex)
        return 0


def parse(argv):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog="Each option's default can be set by CRUCIBLE_LOAD_GATE_<OPTION>, such as "
                                 "CRUCIBLE_LOAD_GATE_SLOTS. Use the same slots and directory for every run.")
    ap.add_argument("--slots", type=int, default=int(setting("SLOTS", 2)), help="runs at once (2)")
    ap.add_argument("--interval", type=float, default=setting("INTERVAL", 120),
                    help="seconds between two readings of the load; at most one run starts at each (120)")
    ap.add_argument("--max-load", type=float, default=setting("MAX_LOAD", 0.75), help="load average per core (0.75)")
    ap.add_argument("--min-free", type=float, default=setting("MIN_FREE", 3), help="GB of free memory (3)")
    ap.add_argument("--jobs", type=int, default=int(setting("JOBS", 0)),
                    help="JOBS for the run (cores / slots, or a smaller JOBS already set)")
    ap.add_argument("--max-wait", type=float, default=setting("MAX_WAIT", 1800),
                    help="seconds a high load may keep a run waiting; after them only the slots and the free memory "
                    "do (1800)")
    ap.add_argument("--give-up", type=float, default=setting("GIVE_UP", 14400),
                    help=f"seconds after which a waiting run ends with status {STATUS_NO_ROOM} (14400)")
    ap.add_argument("--max-time", type=float, default=setting("MAX_TIME", 10800),
                    help="seconds a run may take, 0: no limit (10800)")
    ap.add_argument("--idle-time", type=float, default=setting("IDLE_TIME", 1200),
                    help="seconds without output, a new process or CPU use before a run counts as stuck, 0: never "
                    "(1200)")
    ap.add_argument("--progress-file", action="append", default=[], metavar="PATH",
                    help="a log file or directory whose changes count as output: for a run whose work is done "
                    "elsewhere, such as in a container")
    ap.add_argument("--directory", help="the locks and the queue (~/.cache/crucible/load-gate)",
                    default=os.environ.get("CRUCIBLE_LOAD_GATE_DIRECTORY",
                                           os.path.expanduser("~/.cache/crucible/load-gate")))
    ap.add_argument("--status", action="store_true", help="show the slots and the load")
    ap.add_argument("--self-test", action="store_true")
    ap.add_argument("command", nargs=argparse.REMAINDER)
    args = ap.parse_args(argv)
    if args.command[:1] == ["--"]:
        del args.command[0]
    args.slots = max(1, args.slots)
    if not args.jobs:
        args.jobs = max(1, (os.cpu_count() or 1) // args.slots)
        if os.environ.get("JOBS", "").isdigit():
            args.jobs = max(1, min(args.jobs, int(os.environ["JOBS"])))
    if not args.command and not args.status and not args.self_test:
        ap.error("no command")
    return args


def main(argv):
    args = parse(argv)
    if args.self_test:
        return self_test()
    if os.environ.get(INSIDE) and not args.status:
        os.execvp(args.command[0], args.command)
    gate = Gate(args)
    if args.status:
        return gate.status()
    if not gate.admit():
        return STATUS_NO_ROOM
    return gate.run(args.command)


def self_test():
    import shutil
    import tempfile
    import unittest

    me = os.path.abspath(__file__)

    class Tests(unittest.TestCase):
        def setUp(self):
            self.dir = tempfile.mkdtemp(prefix="load-gate-test-")
            self.now, self.load, self.free, self.said, self.gates = 1000.0, 0.1, 9.0, [], []

        def tearDown(self):
            for g in self.gates:
                g.drop_slot()
            shutil.rmtree(self.dir)

        # -- admission, with made-up readings and a made-up clock
        def gate(self, *options):
            args = parse(["--directory", self.dir, "--slots", "2", "--interval", "100", "--max-load", "0.5",
                          "--min-free", "2", *options, "--", "x"])

            def sleep(s):
                self.now += s
            g = Gate(args, lambda: (self.load(self.now) if callable(self.load) else self.load, self.free),
                     lambda: self.now, sleep, self.said.append)
            self.gates.append(g)
            return g

        def test_one_run_for_each_reading(self):
            a, b = self.gate(), self.gate()
            self.assertTrue(a.admit())
            self.assertEqual(self.now, 1000)
            self.assertTrue(b.admit())          # the reading is as good as before, but it may be too old
            self.assertAlmostEqual(self.now, 1100, delta=1.5)

        def test_a_failed_reading_starts_a_new_interval(self):
            a = self.gate()
            readings = []

            def load(now):
                readings.append(now)
                return 0.9 if len(readings) < 3 else 0.2
            self.load = load
            self.assertTrue(a.admit())
            self.assertEqual(len(readings), 3)
            self.assertGreaterEqual(min(y - x for x, y in zip(readings, readings[1:])), 100)
            self.assertIn("load 0.90 per core, limit 0.5", self.said[0])

        def test_the_load_of_the_last_run_counts(self):
            a, b = self.gate(), self.gate()
            self.assertTrue(a.admit())
            self.load = lambda now: 0.8 if now < 1450 else 0.3
            self.assertTrue(b.admit())
            self.assertGreaterEqual(self.now, 1450)

        def test_slots(self):
            a, b, c = self.gate(), self.gate(), self.gate("--give-up", "500")
            self.assertTrue(a.admit() and b.admit())
            self.assertFalse(c.admit())
            self.assertIn("all 2 slots are in use", self.said[-1])
            a.drop_slot()
            self.assertTrue(c.admit())
            self.assertEqual(c.slot, 0)

        def test_memory(self):
            self.free = 1.0
            self.assertFalse(self.gate("--max-wait", "200", "--give-up", "1000").admit())
            self.assertIn("1.0 GB of memory free", self.said[0])

        def test_no_starving(self):
            self.load = 5.0
            self.assertTrue(self.gate("--max-wait", "350").admit())
            self.assertAlmostEqual(self.now, 1400, delta=5)
            self.assertTrue(any("in spite of it" in s for s in self.said))
            self.assertTrue(any("waiting" in s for s in self.said))

        def test_queue_order(self):
            a, b = self.gate(), self.gate()
            a.join()
            b.join()
            self.assertIn("1 waiting before", b.attempt(0)[0])
            self.assertIsNone(a.attempt(0))
            a.leave()
            self.now += 100
            self.assertIsNone(b.attempt(0))
            b.leave()

        def test_dead_waiter_leaves_the_queue(self):
            a, b = self.gate(), self.gate()
            a.join()
            b.join()
            os.close(a.ticket_fd)               # what the kernel does when it dies
            self.assertIsNone(b.attempt(0))
            b.leave()

        def test_clock_set_back(self):
            a = self.gate()
            a.last_check(1e9)
            self.assertTrue(a.admit())
            self.assertEqual(self.now, 1000)

        def test_reading(self):
            load, free = reading()
            self.assertGreaterEqual(load, 0)
            self.assertGreater(free, 0.05)

        # -- real runs, with limits no computer fails
        def start(self, script, *options, slots="1"):
            env = {k: v for k, v in os.environ.items() if not k.startswith(INSIDE) and k != "JOBS"}
            return subprocess.Popen([sys.executable, me, "--directory", self.dir, "--slots", slots, "--interval", "0.1",
                                     "--max-load", "1e9", "--min-free", "0", *options, "--", "/bin/sh", "-c", script],
                                    env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8")

        def wait_for(self, name):
            path, end = os.path.join(self.dir, name), time.time() + 30
            while not os.path.exists(path) and time.time() < end:
                time.sleep(0.05)
            with open(path, encoding="ascii") as f:
                return f.read().split()

        def alive(self, pids):
            procs = procwatch.processes()
            return [p for p in pids if int(p) in procs]

        def test_status_output_and_jobs(self):
            p = self.start("echo jobs $JOBS; echo err >&2; exit 7", "--jobs", "3")
            out = p.communicate()[0]
            self.assertEqual(p.returncode, 7)
            self.assertIn("jobs 3\nerr\n", out)
            p = self.start(f"{sys.executable} {me} --directory {self.dir} --slots 1 -- echo inside")
            self.assertIn("inside", p.communicate(timeout=30)[0])

        def test_hung_run(self):
            other = subprocess.Popen(["sleep", "60"])
            p = self.start(f"sleep 60 & echo $$ $! > {self.dir}/pids; wait", "--idle-time", "2")
            pids = self.wait_for("pids")
            out = p.communicate(timeout=60)[0]
            self.assertEqual(p.returncode, STATUS_STOPPED)
            self.assertIn("no output and no CPU use for 2 s", out)
            self.assertRegex(out, r"\d+ sleep 60")
            self.assertIn("the slot is free", out)
            self.assertEqual(self.alive(pids), [])
            self.assertIsNone(other.poll())
            other.kill()
            other.wait()
            p = self.start("echo next")
            self.assertIn("next", p.communicate(timeout=30)[0])

        def test_silent_but_busy_run(self):
            p = self.start("end=$(($(date +%s) + 5)); while [ $(date +%s) -lt $end ]; do :; done", "--idle-time", "2")
            out = p.communicate(timeout=60)[0]
            self.assertEqual(p.returncode, 0, out)

        def test_max_time(self):
            p = self.start("while :; do :; done", "--max-time", "2")
            self.assertIn("ran longer than 2 s", p.communicate(timeout=60)[0])
            self.assertEqual(p.returncode, STATUS_STOPPED)

        def killed(self, sig, both=False):
            p = self.start(f"sleep 60 & echo $$ $! > {self.dir}/new; mv {self.dir}/new {self.dir}/pids; wait")
            pids = self.wait_for("pids")
            self.wait_for("slot0.run")
            if both:
                for q in procwatch.processes().values():
                    if q.ppid == p.pid and str(q.pid) not in pids:
                        os.kill(q.pid, signal.SIGKILL)
            p.send_signal(sig)
            p.wait()
            if both:
                self.assertEqual(self.alive(pids), pids)
            q = self.start("ps -axo pid=; echo next")       # it can start only when the slot is free
            out = q.communicate(timeout=60)[0]
            p.stdout.close()
            self.assertIn("next", out)
            self.assertFalse(set(pids) & set(out.split()))
            return p.returncode, out

        def test_killed_wrapper(self):
            self.assertEqual(self.killed(signal.SIGKILL)[0], -signal.SIGKILL)

        def test_killed_wrapper_and_guard(self):
            self.assertIn("whose gate was killed", self.killed(signal.SIGKILL, both=True)[1])

        def test_ended_wrapper(self):
            self.assertEqual(self.killed(signal.SIGTERM)[0], 143)

    return procwatch.run_tests(Tests)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
