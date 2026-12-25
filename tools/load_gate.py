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

The life of a run, and the one place that enforces each rule (each has its tests below):

  prepare       Keeper.prepare The process that will become the command is made first and waits for a byte. From then
                               on a thread of its own delivers all output, the gate's messages too, so a reader who
                               doesn't read holds up neither the queue, a slot nor a time limit.
  wait, admit   Gate.admit     No run starts above a limit or after --max-wait seconds: then it fails (status 75) and
                               was not started. The last check of the time comes right before the byte. Intervals are
                               measured on a clock that is the same for all processes and that nobody can set.
  take a slot   Gate.take      Only the process that has a slot's lock stops what the slot's record names, and it does
                               so before it uses the slot.
  run           Keeper.attend  The run lasts until the last of its processes is gone, not until the command ends, and
                               --max-time and --idle-time hold for all of it.
  release       Keeper.run     The keeper, a process of its own, waits in the queue and has the slot. It gives the slot
                               up when all processes of the run are gone. When it is killed, the slot's record is
                               left, and the next to take the slot stops what the record names.

The status is the command's only when every process of the run ended by itself. A run that takes longer than --max-time,
or neither writes, starts a process nor uses the CPU for --idle-time, is stopped with every process it started, and is a
failure (status 124). When this program is killed its run is stopped.
"""
import argparse
import collections
import contextlib
import ctypes
import fcntl
import json
import os
import re
import select
import signal
import subprocess
import sys
import threading
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import procwatch  # noqa: E402

INSIDE = "CRUCIBLE_LOAD_GATE"       # set for the run: a gate inside a run goes straight on
STATUS_STOPPED = 124
STATUS_NO_ROOM = 75
STATUS_KEEPER = 70                  # the keeper itself failed
MARK = "CRUCIBLE_LOAD_GATE_RUN"     # set for the run, inherited by its processes: the run's token
SAMPLE = 5.0
BACKLOG = 1 << 20                   # bytes of output kept for a slow reader; a run that writes more waits
DELIVER = 5.0                       # seconds without a reader before the output of a stopped run is dropped
SIGNALS = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)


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


def uptime():
    """Seconds on a clock that all processes share and that setting the time does not change."""
    return time.clock_gettime(time.CLOCK_MONOTONIC_RAW)


def boot_id():
    """Another text after each start of the computer."""
    try:
        with open("/proc/sys/kernel/random/boot_id", encoding="ascii") as f:
            return f.read().strip()
    except FileNotFoundError:
        return subprocess.run(["sysctl", "-n", "kern.bootsessionuuid"], stdout=subprocess.PIPE, encoding="ascii",
                              check=True).stdout.strip()


def adopt_orphans():
    """On Linux, makes orphans of the run children of this process instead of init. True where that works."""
    if not sys.platform.startswith("linux"):
        return False
    if ctypes.CDLL(None, use_errno=True).prctl(36, 1, 0, 0, 0):         # PR_SET_CHILD_SUBREAPER
        raise OSError(ctypes.get_errno(), "prctl")
    return True


def marked(token):
    """The processes with the run's token in their environment, where the system shows it."""
    text = f"{MARK}={token}"
    if not os.path.isdir("/proc/self"):
        out = subprocess.run(["ps", "-Eww", "-axo", "pid=,command="], stdout=subprocess.PIPE, encoding="utf-8",
                             errors="replace", check=True).stdout
        return {int(ln.split(None, 1)[0]) for ln in out.splitlines() if text in ln}
    pids = set()
    for name in filter(str.isdigit, os.listdir("/proc")):
        try:
            with open(f"/proc/{name}/environ", "rb") as f:
                if text.encode() in f.read().split(b"\0"):
                    pids.add(int(name))
        except OSError:
            pass
    return pids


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
    def __init__(self, args, read=reading, clock=uptime, sleep=time.sleep, say=say, boot=None):
        self.args, self.read, self.clock, self.sleep, self.say = args, read, clock, sleep, say
        self.dir = os.path.realpath(args.directory)
        self.boot = boot or boot_id()
        os.makedirs(os.path.join(self.dir, "queue"), mode=0o700, exist_ok=True)
        self.slot = self.slot_fd = self.ticket = None
        self.room = "no try was made"       # the last good reading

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
        mutex = lock(os.path.join(self.dir, "queue.lock"), wait=True)       # no file is there without its lock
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
        os.close(mutex)
        return count

    # -- the slots
    def slot_path(self, i):
        return os.path.join(self.dir, f"slot{i}")

    def take(self, i, give_up=None):
        """Takes slot i when it is free and nothing is left of a run whose keeper was killed."""
        fd = lock(self.slot_path(i))
        if fd is None:
            return False
        if not self.clear_leftover(i, give_up):
            os.close(fd)
            return False
        self.slot, self.slot_fd = i, fd
        return True

    def drop_slot(self):
        if self.slot_fd is not None:
            os.close(self.slot_fd)
        self.slot = self.slot_fd = None

    def release(self):
        """Gives up the slot, if there is one: nothing of its run is left."""
        if self.slot is not None:
            with contextlib.suppress(FileNotFoundError):
                os.unlink(self.slot_path(self.slot) + ".run")
        self.drop_slot()

    def record(self, token, watch, name):
        """Writes down what identifies the processes of the run in the slot."""
        path = self.slot_path(self.slot) + ".run"
        with open(path + ".new", "w", encoding="utf-8") as f:
            json.dump({"boot": self.boot, "token": token, "pid": watch.pid, "known": sorted(watch.known), "name": name},
                      f)
        os.replace(path + ".new", path)

    def clear_leftover(self, i, give_up):
        """Stops what the slot's record names. False when that took too long. Only for one that has the slot's lock."""
        path = self.slot_path(i) + ".run"
        try:
            with open(path, encoding="utf-8") as f:
                old = json.load(f)
        except FileNotFoundError:
            return True
        if old["boot"] == self.boot:
            # Not by the session: its number may be another's by now
            watch = procwatch.Watch(None, known=[tuple(k) for k in old["known"]])
            watch.extra = lambda _procs: marked(old["token"])
            if watch.members(procwatch.processes()):
                self.say(f"stopping what is left of a run whose keeper was killed: {old['name']}")
                if not watch.stop(say=self.say, give_up=give_up):
                    return False
        os.unlink(path)
        return True

    # -- admission
    def last_check(self, now, write=False):
        """When the load was last read, or None: not since the computer started."""
        path = os.path.join(self.dir, "last-check")
        if not write:
            try:
                with open(path, encoding="ascii") as f:
                    boot, at = f.read().split()
                if boot != self.boot:
                    return None
                if 0 <= float(at) <= now:
                    return float(at)
            except FileNotFoundError:
                return None
            except ValueError:
                pass
            # not something a gate wrote: count from now, the longest wait
        with open(path + ".new", "w", encoding="ascii") as f:
            f.write(f"{self.boot} {now!r}")
        os.replace(path + ".new", path)
        return now

    def attempt(self, give_up=None):
        """One try: None when there is room (the slot is held), else why not and the seconds until the next try. Only
        the first in the queue gets past the first check, so no two are in the rest at once."""
        a = self.args
        ahead = self.ahead()
        if ahead:
            return f"{ahead} waiting before this one", 1.0
        if not any(self.take(i, give_up) for i in range(a.slots)):
            return f"all {a.slots} slots are in use", 1.0
        now = self.clock()
        last = self.last_check(now)
        if last is not None and now < last + a.interval:
            self.drop_slot()
            return f"the load is read every {a.interval:g} s", min(1.0, last + a.interval - now)
        self.last_check(now, write=True)
        load, free = self.read()
        why = []
        if not load <= a.max_load:
            why.append(f"load {load:.2f} per core, limit {a.max_load:g}")
        if not free >= a.min_free:
            why.append(f"{free:.1f} GB of memory free, at least {a.min_free:g} needed")
        if why:
            self.drop_slot()
            return "; ".join(why), 1.0
        self.room = f"load {load:.2f} per core, {free:.1f} GB free"
        return None

    def admit(self, note=lambda: None, start=lambda: None):
        """Waits for a slot, writes the run down by note() and starts it by start(). False: --max-wait passed first."""
        began = self.clock()
        deadline = began + self.args.max_wait

        def over():
            return self.clock() >= deadline
        self.join()
        kind, told, told_at = None, "", 0.0
        try:
            while True:
                result = None if over() else self.attempt(over)
                if self.slot is not None:
                    note()
                waited = self.clock() - began
                if over():                  # whatever the try found: a try can take long too
                    self.release()
                    self.say(f"FAILED: no room within {self.args.max_wait:g} s "
                             f"({told or result and result[0] or self.room}); the run was not started")
                    return False
                if result is None:
                    start()                 # nothing comes between the check and this
                    self.say(f"starting in slot {self.slot + 1} of {self.args.slots} after {waited:.0f} s "
                             f"({self.room})")
                    return True
                why, pause = result
                # The pause between two readings is news only when there was no reading yet
                if told and why.startswith("the load is read"):
                    why = told
                if re.sub(r"[\d.]+", "", why) != kind or self.clock() - told_at >= 60:
                    kind, told, told_at = re.sub(r"[\d.]+", "", why), why, self.clock()
                    self.say(f"waiting, {waited:.0f} s so far: {why}")
                self.sleep(max(0.05, min(pause, deadline - self.clock())))
        finally:
            self.leave()

    # -- the run
    def run(self, command):
        """Runs the command under a keeper, which waits for a slot and has it; the exit status. The keeper is a second
        process so that it can stop the run when this one is killed."""
        lifeline, tell = os.pipe()          # a byte: the signal this process got; its end: this process is gone
        signal.pthread_sigmask(signal.SIG_BLOCK, SIGNALS)
        sys.stdout.flush()
        sys.stderr.flush()
        pid = os.fork()
        if not pid:
            status = STATUS_KEEPER
            keeper = Keeper(self, command, lifeline)
            try:
                os.close(tell)
                os.setsid()
                for sig in SIGNALS:
                    signal.signal(sig, signal.SIG_IGN)
                signal.pthread_sigmask(signal.SIG_UNBLOCK, SIGNALS)
                status = keeper.run()
            except BaseException:
                self.drop_slot()            # the record is left: the gate, or the next in the slot, stops the run
                keeper.out = keeper.out or Output()
                keeper.out.say("FAILED: " + traceback.format_exc())
                keeper.deliver(("the keeper failed", status))
            finally:
                os._exit(status)
        os.close(lifeline)
        out = Output()
        self.say = out.say
        for sig in SIGNALS:
            signal.signal(sig, lambda s, _frame: os.write(tell, bytes([s])))
        signal.pthread_sigmask(signal.SIG_UNBLOCK, SIGNALS)
        while True:
            try:
                got, status = os.waitpid(pid, 0)
            except BrokenPipeError:         # from the handler: the keeper is ending
                continue
            if got == pid:
                break
        if os.WIFEXITED(status) and os.WEXITSTATUS(status) != STATUS_KEEPER:
            return os.WEXITSTATUS(status)
        # The keeper was killed or failed: stop the run now instead of when its slot is next used. A command that ended
        # with this status left nothing, and take() leaves a slot alone that another gate has
        for i in range(self.args.slots):
            if self.take(i):
                self.drop_slot()
        if os.WIFSIGNALED(status):
            self.say("FAILED: the run's keeper was killed; the run was stopped")
        while out.size and time.monotonic() - out.moved < DELIVER:
            time.sleep(0.01)
        return STATUS_KEEPER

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
        print(f"waiting: {self.ahead()}")
        return 0


class Output:
    """Delivers the run's output and the gate's messages from a thread of its own, so that a reader who doesn't read
    holds up nothing else."""

    def __init__(self):
        self.queue, self.size, self.broken = collections.deque(), 0, False
        self.moved = time.monotonic()
        self.lock = threading.Lock()
        self.more = threading.Event()
        threading.Thread(target=self._deliver, daemon=True).start()

    def put(self, fd, data):
        with self.lock:
            if not self.size:
                self.moved = time.monotonic()
            self.queue.append((fd, data))
            self.size += len(data)
        self.more.set()

    def say(self, text):
        self.put(2, f"load gate: {time.strftime('%H:%M:%S')} {text}\n".encode())

    def _deliver(self):
        while True:
            self.more.wait()
            with self.lock:
                if not self.queue:
                    self.more.clear()
                    continue
                fd, data = self.queue.popleft()
            while data:
                try:
                    n = os.write(fd, data[:4096])
                except OSError:             # the reader is gone
                    self.broken = self.broken or fd == 1
                    n = len(data)
                data = data[n:]
                with self.lock:
                    self.size -= n
                    self.moved = time.monotonic()


class Told(Exception):
    """The gate wants the end while the run waits."""


class Keeper:
    """Waits for a slot, starts the command and stays until all processes of the run are gone."""

    def __init__(self, gate, command, lifeline):
        self.gate, self.args, self.command, self.lifeline = gate, gate.args, command, lifeline
        self.name = " ".join(command)[:200]
        self.token = f"{os.getpid()}-{os.urandom(8).hex()}"
        self.pid = self.watch = self.code = self.end = self.out = None
        self.written = 0

    def prepare(self):
        """Makes the process that will become the command, waiting for go(). It is made before there is a thread, and it
        ends without having run anything when this process ends before go()."""
        adopts = adopt_orphans()
        go, self.go_fd = os.pipe()
        self.error, error = os.pipe()
        self.pipe, out = os.pipe()
        env = {**os.environ, INSIDE: "1", MARK: self.token, "JOBS": str(self.args.jobs)}
        self.pid = os.fork()
        if not self.pid:
            try:
                os.close(self.go_fd)
                os.setsid()
                for sig in (*SIGNALS, signal.SIGPIPE, signal.SIGXFSZ):
                    signal.signal(sig, signal.SIG_DFL)
                os.dup2(os.open(os.devnull, os.O_RDONLY), 0)
                os.dup2(out, 1)
                os.dup2(out, 2)
                if os.read(go, 1):
                    os.execvpe(self.command[0], self.command, env)
            except OSError as e:
                os.write(error, str(e).encode())
            finally:
                os._exit(127)
        for fd in (go, error, out):
            os.close(fd)
        self.watch = procwatch.Watch(self.pid, True, self.args.max_time, self.args.idle_time)
        self.watch.extra = (lambda procs: [p.pid for p in procs.values() if p.ppid == os.getpid()]) if adopts else \
            (lambda _procs: marked(self.token))

    def note(self):
        """Writes down in the slot whose processes are the run's."""
        self.watch.members(procwatch.processes())
        self.gate.record(self.token, self.watch, self.name)

    def go(self):
        with contextlib.suppress(BrokenPipeError):      # somebody killed the process; attend() sees it
            os.write(self.go_fd, b"g")
        self.watch.began = self.watch.progress = time.monotonic()

    def rest(self, seconds):
        """The pause between two tries for a slot."""
        select.select([self.lifeline], [], [], seconds)
        if self.told():
            raise Told

    def gone(self, procs):
        """Whether every process of the run is gone; then the command's status is in self.code."""
        if self.watch.members(procs):
            return False
        # The command's status is taken only now: until then no other process can get its pid, which is also the number
        # of the run's session. From here the session doesn't count
        if self.code is None:
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if not pid:
                return False
            self.code = os.WEXITSTATUS(status) if os.WIFEXITED(status) else 128 + os.WTERMSIG(status)
            self.watch.pid = None
        # On Linux the kernel has the last word: this process has no child left, so the run has no process left
        try:
            while os.waitpid(-1, os.WNOHANG)[0]:
                pass
        except ChildProcessError:
            return True
        return False

    def told(self):
        """Why the gate wants the run to end, with the status, or None."""
        if self.end is None and select.select([self.lifeline], [], [], 0)[0]:
            data = os.read(self.lifeline, 1)
            self.end = (f"got {signal.Signals(data[0]).name}", 128 + data[0]) if data else \
                ("its gate was killed", STATUS_KEEPER)
        return self.end

    def read(self, timeout):
        """Passes on what the run wrote. False: nothing came."""
        if self.pipe is None or self.out.size >= BACKLOG:
            time.sleep(timeout)
            return False
        if not select.select([self.pipe], [], [], timeout)[0]:
            return False
        data = os.read(self.pipe, 65536)
        if not data:
            os.close(self.pipe)
            self.pipe = None
            return False
        self.written += len(data)
        self.out.put(1, data)
        return True

    def attend(self):
        """Watches the run until its last process is gone or it has to be stopped: None, or why and the status."""
        a = self.args
        longest = max(0.05, min([SAMPLE] + [t / 4 for t in (a.max_time, a.idle_time) if t]))
        pause, looked, open_, left = 0.05, 0.0, True, False
        while True:
            self.read(0.05)
            why = self.told()
            if why:
                return why
            if self.out.broken:
                return "nobody takes the output any more", 128 + signal.SIGPIPE
            if open_ and self.pipe is None:     # the output ends with the run, mostly
                open_, pause, looked = False, 0.05, 0.0
            if time.monotonic() - looked < pause:
                continue
            procs = procwatch.processes()
            if self.gone(procs):
                return None
            late = self.watch.check(procs, (self.written, [Gate.stamp(p) for p in a.progress_file]))
            self.gate.record(self.token, self.watch, self.name)
            looked, pause = time.monotonic(), min(longest, pause * 2)
            if late:
                self.out.say(f"FAILED: {self.name}: {late}; stopping it. Still running:")
                for p in self.watch.members(procs):
                    self.out.say(f"  {p.pid} {p.cmd[:150]}")
                return late, STATUS_STOPPED
            if self.pid not in procs and not left:
                left = True
                self.out.say("the command ended; the run goes on until these end: " +
                             ", ".join(f"{p.pid} {p.cmd[:60]}" for p in self.watch.members(procs)))

    def run(self):
        self.prepare()
        self.out = Output()             # a thread, so only after the last fork
        self.gate.say, self.gate.sleep = self.out.say, self.rest
        try:
            if not self.gate.admit(self.note, self.go):
                self.deliver(("no room", STATUS_NO_ROOM))
                return STATUS_NO_ROOM
        except Told:
            return self.end[1]
        why = self.attend()
        while why and not self.gone(procwatch.processes()):
            self.watch.stop(say=self.out.say)
        # The run's processes are gone, so the slot is free for the next, whatever happens to the output
        self.gate.release()
        failed = os.read(self.error, 1000).decode()
        if failed:
            self.out.say(f"FAILED: can't start {self.command[0]}: {failed}")
        while self.pipe is not None and (self.read(0) or self.out.size >= BACKLOG) and not self.late(why):
            pass
        if why:
            self.out.say(f"FAILED: {self.name}: stopped, {why[0]}. Its processes are gone and the slot is free")
        self.deliver(why)
        return why[1] if why else self.code

    def deliver(self, why):
        """Waits until the output is delivered, with neither the slot nor a place in the queue."""
        while self.out.size and not self.late(why):
            time.sleep(0.01)

    def late(self, why):
        """Whether to stop waiting for the reader of the output. A run that ended by itself waits like any command."""
        return bool(self.told()) or self.out.broken or \
            why is not None and time.monotonic() - self.out.moved > DELIVER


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
    ap.add_argument("--max-wait", type=float, default=setting("MAX_WAIT", 14400),
                    help=f"seconds a run may wait; then it fails with status {STATUS_NO_ROOM} (14400)")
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
    if not args.max_wait > 0:
        ap.error("--max-wait must be above 0")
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
    return gate.status() if args.status else gate.run(args.command)


def self_test():
    import shutil
    import tempfile
    import unittest

    me = os.path.abspath(__file__)

    class Tests(unittest.TestCase):
        def setUp(self):
            self.dir = tempfile.mkdtemp(prefix="load-gate-test-")
            self.now, self.load, self.free, self.said, self.gates = 1000.0, 0.1, 9.0, [], []
            self.boot = "boot-1"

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
                     lambda: self.now, sleep, self.said.append, self.boot)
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
            a, b, c = self.gate(), self.gate(), self.gate("--max-wait", "500")
            self.assertTrue(a.admit() and b.admit())
            self.assertFalse(c.admit())
            self.assertIn("all 2 slots are in use", self.said[-1])
            a.drop_slot()
            self.assertTrue(c.admit())
            self.assertEqual(c.slot, 0)

        # admit
        def test_never_above_a_limit(self):
            for load, free, text in ((0.51, 9.0, "load 0.51 per core, limit 0.5"), (0.1, 1.9, "1.9 GB of memory free"),
                                     (float("nan"), 9.0, "load nan")):
                for wait in ("1", "1000"):
                    with self.subTest(load=load, free=free, wait=wait):
                        self.load, self.free, self.said = load, free, []
                        self.now += 100
                        began, g = self.now, self.gate("--max-wait", wait)
                        self.assertFalse(g.admit())
                        self.assertAlmostEqual(self.now - began, float(wait), delta=1.5)
                        self.assertIsNone(g.slot)
                        self.assertIn(text, self.said[-1])
                        self.assertIn("FAILED: no room", self.said[-1])
                        self.assertEqual(os.listdir(os.path.join(self.dir, "queue")), [])

        def test_nothing_starts_after_the_deadline(self):
            slow = []

            def slow_reading(_now):             # the reading is good, but the deadline passes while it is taken
                slow.append(1)
                self.now += 60
                return 0.1
            holder = self.gate("--slots", "1")
            for case in ("slot", "load", "reading", "leftover"):
                with self.subTest(case):
                    self.now, self.load, self.said = self.now + 1000, 0.1, []
                    g = self.gate("--slots", "1", "--max-wait", "50.5")
                    end = self.now + 50.5
                    sleep = g.sleep
                    if case == "slot":
                        self.assertTrue(holder.take(0))
                        g.sleep = lambda s, sleep=sleep, end=end: (sleep(s), self.now >= end and holder.drop_slot())
                    elif case == "load":
                        g.args.interval = 1
                        self.load = lambda now, end=end: 0.9 if now < end else 0.1
                    elif case == "reading":
                        self.load = slow_reading
                    else:
                        g.clear_leftover = lambda i, give_up: setattr(self, "now", self.now + 60) or not give_up()
                    self.assertFalse(g.admit())
                    self.assertIsNone(g.slot)
                    self.assertIn("FAILED: no room within 50.5 s", self.said[-1])
                    self.assertFalse(any("starting" in t for t in self.said))
                    self.now, self.load = self.now + 1000, 0.1
                    after = self.gate("--slots", "1", "--max-wait", "50.5")      # the next normal run
                    self.assertTrue(after.admit())
                    after.drop_slot()
            self.assertEqual(slow, [1])
            with self.assertRaises(SystemExit), open(os.devnull, "w", encoding="ascii") as null, \
                    contextlib.redirect_stderr(null):
                self.gate("--max-wait", "0")

        def test_a_long_wait_starts_once_there_is_room(self):
            self.load = lambda now: 5.0 if now < 9000 else 0.5
            self.assertTrue(self.gate().admit())
            self.assertGreaterEqual(self.now, 9000)
            self.assertTrue(any("waiting" in s for s in self.said))

        def test_queue_order(self):
            a, b = self.gate(), self.gate()
            a.join()
            b.join()
            self.assertIn("1 waiting before", b.attempt()[0])
            self.assertIsNone(a.attempt())
            a.leave()
            self.now += 100
            self.assertIsNone(b.attempt())
            b.leave()

        def test_dead_waiter_leaves_the_queue(self):
            a, b = self.gate(), self.gate()
            a.join()
            b.join()
            os.close(a.ticket_fd)               # what the kernel does when it dies
            self.assertIsNone(b.attempt())
            b.leave()

        # the clock
        def test_the_clock(self):
            first = uptime()
            out = subprocess.run([sys.executable, "-c", f"import sys; sys.path.insert(0, {os.path.dirname(me)!r}); "
                                  "import load_gate; print(load_gate.uptime(), load_gate.boot_id())"],
                                 stdout=subprocess.PIPE, encoding="ascii", check=True).stdout.split()
            self.assertLessEqual(first, float(out[0]))
            self.assertLessEqual(float(out[0]), uptime())
            self.assertEqual(out[1], boot_id())

        def test_setting_the_time_admits_nobody(self):
            real = time.time
            args = parse(["--directory", self.dir, "--interval", "1000", "--", "x"])
            a, b = [Gate(args, lambda: (0, 99), sleep=None, say=self.said.append) for _ in range(2)]
            self.gates += [a, b]
            self.assertIsNone(a.attempt())
            try:
                for step in (-1, -1e6, 1e6):
                    time.time = lambda step=step: real() + step
                    self.assertIn("the load is read every", b.attempt()[0])
            finally:
                time.time = real

        def test_restart(self):
            self.now = 1e6
            self.assertTrue(self.gate().admit())
            self.boot, self.now = "boot-2", 5.0         # the clock begins again
            self.assertTrue(self.gate().admit())
            self.assertEqual(self.now, 5.0)

        def test_a_bad_last_check_waits_an_interval(self):
            for text in ("", "junk", "boot-1 nan", "boot-1 1e9"):
                with self.subTest(text):
                    with open(os.path.join(self.dir, "last-check"), "w", encoding="ascii") as f:
                        f.write(text)
                    began, g = self.now, self.gate()
                    self.assertTrue(g.admit())
                    g.drop_slot()
                    self.assertAlmostEqual(self.now - began, 100, delta=1.5)

        def test_reading(self):
            load, free = reading()
            self.assertGreaterEqual(load, 0)
            self.assertGreater(free, 0.05)

        # -- real runs, with limits no computer fails
        def start(self, script, *options, slots="1", stdout=subprocess.PIPE):
            env = {k: v for k, v in os.environ.items() if not k.startswith(INSIDE) and k != "JOBS"}
            return subprocess.Popen([sys.executable, me, "--directory", self.dir, "--slots", slots, "--interval", "0.1",
                                     "--max-load", "1e9", "--min-free", "0", *options, "--", "/bin/sh", "-c", script],
                                    env=env, stdout=stdout, stderr=subprocess.STDOUT, encoding="utf-8")

        def wait_for(self, name):
            path, end = os.path.join(self.dir, name), time.monotonic() + 30
            while not os.path.exists(path) and time.monotonic() < end:
                time.sleep(0.05)
            with open(path, encoding="ascii") as f:
                return f.read().split()

        def next_starts(self):
            """The processes there are when the next run in the slot starts."""
            out = self.start("ps -axo pid=; echo next").communicate(timeout=60)[0]
            self.assertIn("next", out)
            return out

        # the slot is held until every process of the run is gone
        def test_what_a_fast_run_leaves(self):
            detach = (f"import os,sys,time\nif os.fork(): os._exit(0)\nos.setsid()\nif os.fork(): os._exit(0)\n"
                      f"open('{self.dir}/n','w').write(str(os.getpid()))\n"
                      f"os.rename('{self.dir}/n','{self.dir}/pids')\n")
            scripts = {"session": f"sleep 60 > /dev/null 2>&1 & echo $! > {self.dir}/pids"}
            # macOS can't show whose a process is that has left the session, its parent and its environment
            for name, code in [("detached", "os.closerange(0, 100)\ntime.sleep(60)\n")] + \
                    [("bare", "os.closerange(0, 100)\nos.execve('/bin/sleep', ['sleep', '60'], {})\n")] * \
                    sys.platform.startswith("linux"):
                with open(os.path.join(self.dir, name + ".py"), "w", encoding="ascii") as f:
                    f.write(detach + code)
                scripts[name] = f"{sys.executable} {self.dir}/{name}.py"
            for name, script in scripts.items():
                with self.subTest(name):
                    p = self.start(script + "; exit 0", "--idle-time", "2")
                    pids = self.wait_for("pids")
                    self.assertFalse(set(pids) & set(self.next_starts().split()))
                    out = p.communicate(timeout=30)[0]
                    self.assertEqual(p.returncode, STATUS_STOPPED, out)      # it was stopped, so no success
                    self.assertIn("the command ended; the run goes on", out)
                    os.unlink(os.path.join(self.dir, "pids"))

        def test_the_time_limit_holds_after_the_command_ended(self):
            p = self.start("(while :; do :; done) & exit 0", "--max-time", "2")
            out = p.communicate(timeout=30)[0]
            self.assertIn("ran longer than 2 s", out)
            self.assertEqual(p.returncode, STATUS_STOPPED)
            self.next_starts()

        def test_the_end_of_a_run_leaves_the_next_alone(self):
            for status in (0, STATUS_KEEPER, STATUS_STOPPED):
                with self.subTest(status):
                    first = self.start(f"yes | head -c 500000; > {self.dir}/first; exit {status}")
                    self.wait_for("first")      # its slot is free now, but it can't end before its output is read
                    second = self.start(f"echo $$ > {self.dir}/new; mv {self.dir}/new {self.dir}/pids; sleep 3; "
                                        "echo whole")
                    self.wait_for("pids")
                    first.communicate(timeout=30)
                    self.assertEqual(first.returncode, status)
                    self.assertIsNone(second.poll())
                    self.assertIn("whole", second.communicate(timeout=30)[0])
                    self.assertEqual(second.returncode, 0)
                    os.unlink(os.path.join(self.dir, "pids"))
                    os.unlink(os.path.join(self.dir, "first"))

        def test_a_record_names_no_session(self):
            """The session's number may be another's by the time the record is read."""
            other = subprocess.Popen(["/bin/sh", "-c", "sleep 60 & echo $!"], stdout=subprocess.PIPE,
                                     encoding="ascii", start_new_session=True)
            pid = int(other.stdout.readline())
            other.wait()
            g = self.gate()
            with open(g.slot_path(0) + ".run", "w", encoding="ascii") as f:
                json.dump({"boot": "boot-1", "token": "t", "pid": other.pid, "known": [[other.pid, "x"]], "name": "x"},
                          f)
            self.assertTrue(g.take(0))
            self.assertEqual(self.alive([pid]), [pid])
            os.kill(pid, signal.SIGKILL)
            other.stdout.close()

        def test_what_ends_by_itself_is_not_stopped(self):
            p = self.start("(sleep 0.7; echo late) & echo early")
            out = p.communicate(timeout=30)[0]
            self.assertRegex(out, r"(?s)early\n.*late\n")
            self.assertNotIn("stopping", out)
            self.assertEqual(p.returncode, 0)
            p = self.start("sleep 1 > /dev/null 2>&1 & exit 3")
            p.communicate(timeout=30)
            self.assertEqual(p.returncode, 3)

        def test_nothing_runs_before_it_is_written_down(self):
            made = os.path.join(self.dir, "made")
            script = (f"import sys, os; sys.path.insert(0, {os.path.dirname(me)!r}); import load_gate as l; "
                      f"g = l.Gate(l.parse(['--directory', {self.dir!r}, '--interval', '0', '--max-load', '1e9', "
                      f"'--min-free', '0', '--', 'touch', {made!r}])); "
                      "k = l.Keeper(g, g.args.command, 0); k.prepare(); print(k.pid, flush=True); ")
            out = subprocess.run([sys.executable, "-c", script + "g.admit(k.note, lambda: os.kill(os.getpid(), 9))"],
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=False)
            self.assertEqual(out.returncode, -signal.SIGKILL)
            end = time.monotonic() + 10
            while self.alive([out.stdout]) and time.monotonic() < end:
                time.sleep(0.05)
            self.assertEqual(self.alive([out.stdout]), [])
            self.assertFalse(os.path.exists(made))
            subprocess.run([sys.executable, "-c", script + f"""
def go():
    r = open(g.slot_path(0) + '.run').read()
    assert str(k.pid) in r and k.token in r and not os.path.exists({made!r})
    k.go()
assert g.admit(k.note, go)
os.waitpid(k.pid, 0)"""], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=True)
            self.assertTrue(os.path.exists(made))

        # output nobody reads
        def full_pipe(self):
            """A pipe with no room for another byte."""
            rd, wr = os.pipe()
            os.set_blocking(wr, False)
            for size in (4096, 1):
                with contextlib.suppress(BlockingIOError):
                    while True:
                        os.write(wr, b"x" * size)
            os.set_blocking(wr, True)
            self.addCleanup(os.close, rd)
            self.addCleanup(os.close, wr)
            return rd, wr

        def drain(self, rd, p):
            out = b""
            while p.poll() is None or select.select([rd], [], [], 0)[0]:
                if select.select([rd], [], [], 0.1)[0]:
                    out += os.read(rd, 65536)
            return out.decode().lstrip("x")

        def test_a_message_nobody_reads_does_not_delay_the_start(self):
            rd, wr = self.full_pipe()
            began = time.monotonic()
            p = self.start(f"echo x > {self.dir}/pids; echo ran", "--max-wait", "5", stdout=wr)
            self.wait_for("pids")
            self.assertLess(time.monotonic() - began, 5)
            self.next_starts()                  # the slot and the queue are free although nothing was read
            self.assertIsNone(p.poll())
            out = self.drain(rd, p)
            self.assertRegex(out, r"starting in slot 1 .*\nran\n")
            self.assertEqual(p.returncode, 0)

        def test_a_message_nobody_reads_does_not_delay_the_deadline(self):
            _, wr = self.full_pipe()
            holder = self.start(f"echo x > {self.dir}/pids; sleep 4")
            self.wait_for("pids")
            began = time.monotonic()
            p = self.start(f"touch {self.dir}/ran", "--max-wait", "1", stdout=wr)
            time.sleep(0.5)
            after = self.start("echo next")     # behind it in the queue
            self.assertIn("next", after.communicate(timeout=30)[0])
            self.assertEqual(p.wait(timeout=30), STATUS_NO_ROOM)
            self.assertLess(time.monotonic() - began, 20)
            self.assertFalse(os.path.exists(os.path.join(self.dir, "ran")))
            holder.communicate()

        def test_a_message_nobody_reads_while_a_slot_is_cleared(self):
            _, wr = self.full_pipe()
            p = self.start(f"sleep 60 & echo $$ $! > {self.dir}/new; mv {self.dir}/new {self.dir}/pids; wait",
                           stdout=wr)
            pids = self.wait_for("pids")
            for q in procwatch.processes().values():
                if q.ppid == p.pid:
                    os.kill(q.pid, signal.SIGKILL)      # the keeper: the gate says what it stops
            self.assertFalse(set(pids) & set(self.next_starts().split()))
            self.assertEqual(p.wait(timeout=30), STATUS_KEEPER)

        def test_ended_while_waiting(self):
            holder = self.start(f"echo x > {self.dir}/pids; sleep 3")
            self.wait_for("pids")
            for sig, status in ((signal.SIGTERM, 143), (signal.SIGKILL, -signal.SIGKILL)):
                p = self.start(f"touch {self.dir}/ran")
                self.assertIn("waiting", p.stdout.readline())
                p.send_signal(sig)
                p.communicate(timeout=30)
                self.assertEqual(p.returncode, status)
            self.next_starts()
            holder.communicate()
            self.assertFalse(os.path.exists(os.path.join(self.dir, "ran")))

        # the limits
        def test_limits_with_an_unread_output(self):
            for script in ("yes | head -c 1000000; sleep 60", "yes"):
                with self.subTest(script):
                    began = time.monotonic()
                    p = self.start(f"echo $$ > {self.dir}/pids; {script}", "--max-time", "0.5")
                    pids = self.wait_for("pids")
                    self.assertFalse(set(pids) & set(self.next_starts().split()))
                    self.assertEqual(p.wait(timeout=30), STATUS_STOPPED)      # nothing was read so far
                    self.assertLess(time.monotonic() - began, 30)
                    p.stdout.close()
                    os.unlink(os.path.join(self.dir, "pids"))

        def test_a_slow_reader_gets_everything(self):
            p = self.start("yes | head -c 3000000; echo end")
            time.sleep(3)
            out = p.communicate(timeout=60)[0]
            self.assertEqual(p.returncode, 0)
            self.assertEqual(out.count("y\n"), 1500000)
            self.assertIn("\nend\n", out)

        def test_no_such_command(self):
            p = subprocess.run([sys.executable, me, "--directory", self.dir, "--interval", "0", "--max-load", "1e9",
                                "--min-free", "0", "--", "/no/such"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               encoding="utf-8", env={k: v for k, v in os.environ.items() if k != INSIDE}, check=False)
            self.assertEqual(p.returncode, 127)
            self.assertIn("can't start /no/such", p.stdout)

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

        def killed(self, sig, who):
            p = self.start(f"sleep 60 & echo $$ $! > {self.dir}/new; mv {self.dir}/new {self.dir}/pids; wait")
            pids = self.wait_for("pids")
            keeper = [q.pid for q in procwatch.processes().values() if q.ppid == p.pid]
            self.assertEqual(len(keeper), 1)
            p.send_signal(signal.SIGSTOP)       # so that neither acts on the other's end
            for pid in ([p.pid] if "gate" in who else []) + (keeper if "keeper" in who else []):
                os.kill(pid, sig)
            p.send_signal(signal.SIGCONT)
            out = self.next_starts()            # it can start only when the slot is free
            p.wait(30)
            p.stdout.close()
            self.assertFalse(set(pids) & set(out.split()))
            return p.returncode, out

        def test_killed_gate(self):
            self.assertEqual(self.killed(signal.SIGKILL, "gate")[0], -signal.SIGKILL)

        def test_killed_keeper(self):
            self.assertEqual(self.killed(signal.SIGKILL, "keeper")[0], STATUS_KEEPER)

        def test_killed_gate_and_keeper(self):
            self.assertIn("whose keeper was killed", self.killed(signal.SIGKILL, "gate keeper")[1])

        def test_ended_gate(self):
            self.assertEqual(self.killed(signal.SIGTERM, "gate")[0], 143)

    return procwatch.run_tests(Tests)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
