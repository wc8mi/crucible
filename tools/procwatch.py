#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Watches commands and stops one that takes too long or is stuck, with every process it started and no other.
For Linux and macOS. The host suite runner (tests/host/run_suites.py) and the load gate (tools/load_gate.py) use it.

A command is started as the leader of a process group or of a session. Its processes are the members of that group or
session, plus every descendant seen while it ran, each known by its pid and start time, so a reused pid is never taken
for one of them. A command makes progress when it writes output, starts a process or uses CPU.

  python3 tools/procwatch.py --self-test
"""
import os
import re
import select
import signal
import subprocess
import sys
import time

GRACE = 5.0             # seconds between SIGTERM and SIGKILL
CPU_SHARE = 0.01        # less CPU than this share of the no-progress time counts as none


class Proc:
    __slots__ = ("pid", "ppid", "pgid", "sid", "start", "cpu", "cmd")

    def __init__(self, pid, ppid, pgid, sid, start, cpu, cmd):
        self.pid, self.ppid, self.pgid, self.sid = pid, ppid, pgid, sid
        self.start, self.cpu, self.cmd = start, cpu, cmd

    @property
    def key(self):
        return self.pid, self.start


def _seconds(text):
    """ps's [[dd-]hh:]mm:ss[.ff] in seconds."""
    days, _, rest = text.rpartition("-")
    total = 0.0
    for part in rest.split(":"):
        total = total * 60 + float(part)
    return total + int(days or 0) * 86400


def _linux():
    tick = os.sysconf("SC_CLK_TCK")
    out = {}
    for name in os.listdir("/proc"):
        if not name.isdigit():
            continue
        try:
            with open(f"/proc/{name}/stat", encoding="utf-8", errors="replace") as f:
                text = f.read()
            with open(f"/proc/{name}/cmdline", encoding="utf-8", errors="replace") as f:
                cmd = f.read().replace("\0", " ").strip()
        except OSError:
            continue
        comm = text[text.index("(") + 1:text.rindex(")")]
        f = text[text.rindex(")") + 2:].split()
        if f[0] in "ZX":
            continue
        out[int(name)] = Proc(int(name), int(f[1]), int(f[2]), int(f[3]), f[19], (int(f[11]) + int(f[12])) / tick,
                              cmd or comm)
    return out


def _ps():
    text = subprocess.run(["ps", "-axo", "pid=,ppid=,pgid=,stat=,time=,lstart=,command="], stdout=subprocess.PIPE,
                          encoding="utf-8", errors="replace", check=True, env={**os.environ, "LC_ALL": "C"}).stdout
    out = {}
    for line in text.splitlines():
        f = line.split(None, 10)
        if len(f) < 10 or f[3].startswith("Z"):
            continue
        pid = int(f[0])
        try:
            sid = os.getsid(pid)
        except OSError:
            sid = -1
        out[pid] = Proc(pid, int(f[1]), int(f[2]), sid, " ".join(f[5:10]), _seconds(f[4]), f[10] if len(f) > 10 else "")
    return out


def processes():
    """Every live process by pid; zombies are left out."""
    return _linux() if os.path.isdir("/proc/self") else _ps()


class Watch:
    """One started command, given by its leader's pid. session: it leads a session, else a process group."""

    def __init__(self, pid, session=False, max_time=0, idle_time=0, start=None, known=(), now=None):
        self.pid, self.session = pid, session
        self.max_time, self.idle_time = max_time, idle_time
        self.start = start              # the leader's start time, None until it was seen
        self.known = set(known)         # (pid, start) of each process seen
        self.extra = None               # called with the live processes: the pids of more that are the command's
        self.cpu = {}
        self.used = 0.0                 # CPU seconds seen in all
        self.output = None
        self.began = self.progress = time.monotonic() if now is None else now
        self.progress_used = 0.0

    def members(self, procs):
        """The command's live processes, and remembers them."""
        leader = procs.get(self.pid)
        if leader and self.start is None:
            self.start = leader.start
        # A pid is not reused while a group or session has it, so its members are ours unless the leader is another. That
        # holds for a leader that ended before it was ever seen here
        ours = leader is None or leader.start == self.start
        found = {p.pid: p for p in procs.values() if p.key in self.known}
        if ours:
            found.update((p.pid, p) for p in procs.values() if (p.sid if self.session else p.pgid) == self.pid)
        if self.extra:
            found.update((pid, procs[pid]) for pid in self.extra(procs) if pid in procs)
        while True:
            more = [p for p in procs.values() if p.pid not in found and p.ppid in found]
            if not more:
                break
            found.update((p.pid, p) for p in more)
        self.known.update(p.key for p in found.values())
        return list(found.values())

    def check(self, procs, output=None, now=None):
        """Why the command must be stopped, or None. output: any value that changes when it writes something."""
        now = time.monotonic() if now is None else now
        fresh = False
        for p in self.members(procs):
            before = self.cpu.get(p.key)
            fresh = fresh or before is None
            self.used += max(0.0, p.cpu - (before or 0.0))
            self.cpu[p.key] = p.cpu
        if fresh or output != self.output or self.used - self.progress_used > CPU_SHARE * self.idle_time:
            self.progress, self.progress_used, self.output = now, self.used, output
        if self.max_time and now - self.began > self.max_time:
            return f"ran longer than {self.max_time:g} s"
        if self.idle_time and now - self.progress > self.idle_time:
            return f"no output and no CPU use for {self.idle_time:g} s"
        return None

    def stop(self, grace=GRACE, say=None, snapshot=processes, give_up=None):
        """Stops every process of the command and returns True when none is left, or False once give_up() says so. A
        leader that is the caller's child must not have been waited for yet: its pid stays taken until then."""
        began = time.monotonic()
        told = began
        termed = set()
        while True:
            left = self.members(snapshot())
            if not left:
                return True
            if give_up and give_up():
                return False
            now = time.monotonic()
            for p in left:
                if now - began >= grace:
                    sig = signal.SIGKILL
                elif p.key not in termed:
                    sig = signal.SIGTERM
                else:
                    continue
                termed.add(p.key)
                try:
                    os.kill(p.pid, sig)
                    if sig == signal.SIGTERM:
                        os.kill(p.pid, signal.SIGCONT)      # a stopped process acts on SIGTERM once it goes on
                except OSError:
                    pass
            if say and now - told > 30:
                told = now
                say("still waiting for these to end: " + ", ".join(f"{p.pid} {p.cmd[:60]}" for p in left))
            time.sleep(0.1)


def group_alive(pgid):
    """Whether a process group has a live member. Cheap; a no is certain."""
    try:
        os.killpg(pgid, 0)
        return True
    except ProcessLookupError:
        return False
    except PermissionError:
        return True


class Guard:
    """A small process that stops the started commands when the program that started them dies, even by SIGKILL.
    It holds the descriptors in keep (a lock) until those commands are gone."""

    def __init__(self, session=False, keep=()):
        rd, self.fd = os.pipe()
        sys.stdout.flush()
        sys.stderr.flush()
        self.pid = os.fork()
        if self.pid:
            os.close(rd)
            os.set_inheritable(self.fd, False)
            return
        try:
            os.close(self.fd)
            os.setsid()
            for sig in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
                signal.signal(sig, signal.SIG_IGN)
            os.dup2(os.open(os.devnull, os.O_RDWR), 0)
            self._watch(rd, session)
        finally:
            os._exit(0)

    @staticmethod
    def _watch(rd, session):
        watches = {}
        text = b""
        while True:
            # Most commands are gone within a second: only the others cost a look at the process table
            if not select.select([rd], [], [], 1.0)[0]:
                fresh = [w for w in watches.values() if w.start is None]
                procs = processes() if fresh else {}
                for w in fresh:
                    w.members(procs)
                continue
            data = os.read(rd, 65536)
            if not data:
                break
            *lines, text = (text + data).split(b"\n")
            for line in lines:
                op, pid = line.split()
                if op == b"add":
                    watches[int(pid)] = Watch(int(pid), session)
                else:
                    watches.pop(int(pid), None)
        for w in watches.values():
            w.stop()

    def _tell(self, op, pid):
        try:
            os.write(self.fd, f"{op} {pid}\n".encode())
        except OSError:
            pass

    def add(self, pid):
        self._tell("add", pid)

    def remove(self, pid):
        self._tell("del", pid)

    def close(self):
        os.close(self.fd)
        os.waitpid(self.pid, 0)


def run_tests(case, jobs=4):
    """Runs the tests of a unittest.TestCase that share nothing, several at once. The exit status."""
    import concurrent.futures
    import unittest
    tests = [case(n) for n in unittest.defaultTestLoader.getTestCaseNames(case)]

    def run(test):
        return test.run(unittest.TestResult())
    if jobs > 1:
        with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
            results = list(pool.map(run, tests))
    else:
        results = [run(t) for t in tests]
    bad = [(t.id(), text) for r in results for t, text in r.errors + r.failures]
    for name, text in bad:
        print(f"FAILED {name}\n{text}")
    ran = sum(r.testsRun for r in results)
    print(f"{ran} tests, " + (f"{len(bad)} FAILED" if bad else "all ok"))
    return 1 if bad or not ran else 0


def self_test():
    import tempfile
    import unittest

    def spawn(script, session=False):
        return subprocess.Popen(["/bin/sh", "-c", script], stdin=subprocess.DEVNULL, start_new_session=session,
                                preexec_fn=None if session else os.setpgrp)

    def fake(cpu=0.0, pid=10, ppid=1, group=10, start="a"):
        return Proc(pid, ppid, group, group, start, cpu, "x")

    class Tests(unittest.TestCase):
        def test_seconds(self):
            self.assertEqual(_seconds("0:01.50"), 1.5)
            self.assertEqual(_seconds("1-02:03:04"), 93784)

        def test_max_time(self):
            w = Watch(10, max_time=100, idle_time=0, now=0)
            self.assertIsNone(w.check({10: fake()}, now=100))
            self.assertIn("longer than 100 s", w.check({10: fake(50)}, 1, now=101))

        def test_idle(self):
            w = Watch(10, idle_time=100, now=0)
            self.assertIsNone(w.check({10: fake(1)}, 0, now=1))
            self.assertIsNone(w.check({10: fake(1)}, 0, now=101))
            self.assertIn("no output and no CPU", w.check({10: fake(1.5)}, 0, now=102))

        def test_silent_but_busy(self):
            w = Watch(10, idle_time=100, now=0)
            for t in range(0, 2000, 50):
                self.assertIsNone(w.check({10: fake(t * 0.05)}, 0, now=t))

        def test_output_only(self):
            w = Watch(10, idle_time=100, now=0)
            for t in range(0, 2000, 50):
                self.assertIsNone(w.check({10: fake()}, t, now=t))

        def test_reused_pid_is_not_ours(self):
            w = Watch(10)
            w.members({10: fake(), 11: fake(pid=11, ppid=10, group=11)})
            self.assertEqual(w.members({10: fake(start="b"), 12: fake(pid=12)}), [])
            self.assertEqual([p.pid for p in w.members({10: fake(start="b"), 11: fake(pid=11, group=11)})], [11])

        def test_leader_gone_before_the_first_look(self):
            self.assertEqual([p.pid for p in Watch(10).members({11: fake(pid=11), 12: fake(pid=12, group=12)})], [11])
            p = spawn("sleep 60 > /dev/null 2>&1 &")
            p.wait()
            w = Watch(p.pid)
            self.assertTrue(group_alive(p.pid))
            self.assertEqual([m.cmd for m in w.members(processes())], ["sleep 60"])
            w.stop()
            self.assertFalse(group_alive(p.pid))

        def test_stop_takes_the_tree_and_nothing_else(self):
            other = spawn("sleep 60")
            # one child ignores SIGTERM, one leaves the group
            p = spawn("sh -c 'trap \"\" TERM; while :; do sleep 0.2; done' & python3 -c 'import os,time; os.setsid(); "
                      "time.sleep(60)' & wait")
            w = Watch(p.pid)
            end = time.time() + 20
            while len(w.members(processes())) < 4 and time.time() < end:
                time.sleep(0.1)
            self.assertGreaterEqual(len(w.known), 4)
            w.stop(grace=1)
            p.wait()
            left = processes()
            self.assertFalse([k for k in w.known if k[0] in left and left[k[0]].key == k])
            self.assertIsNone(other.poll())
            Watch(other.pid).stop()
            other.wait()

        def test_guard(self):
            with tempfile.TemporaryDirectory() as d:
                note = os.path.join(d, "pid")
                pid = os.fork()
                if not pid:
                    g = Guard()
                    p = spawn("sleep 60")
                    g.add(p.pid)
                    with open(note + ".new", "w", encoding="ascii") as f:
                        f.write(str(p.pid))
                    os.rename(note + ".new", note)
                    time.sleep(60)
                    os._exit(0)
                while not os.path.exists(note):
                    time.sleep(0.05)
                with open(note, encoding="ascii") as f:
                    child = int(f.read())
                time.sleep(0.5)
                self.assertIn(child, processes())
                os.kill(pid, signal.SIGKILL)
                os.waitpid(pid, 0)
                end = time.time() + 20
                while child in processes() and time.time() < end:
                    time.sleep(0.1)
                self.assertNotIn(child, processes())

    return run_tests(Tests, 1)     # one starts a process by fork, which threads don't go with


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        sys.exit(self_test())
    print(re.sub(r"(?s).*\n\n", "", __doc__.rstrip()))
    sys.exit(2)
