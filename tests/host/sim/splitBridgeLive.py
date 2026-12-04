#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""splitBridgeLive: the bridge as it runs on a Pi, in real time, against two simulated radios behind ptys. Opt-in
(about 25 s; tools/ci.sh doesn't run it). splitBridgeTest checks the core in virtual time; this checks the runner:
the serial ports, the UDP modem MMDVMHost reaches, the timing on a real clock.

    uv run --no-project --with pyserial python3 splitBridgeLive.py ./splitSim [--mmdvmhost BIN] [--keep DIR] [--verbose]

Each splitSim radio is driven at the wall clock (its own crystal and offset) behind a pty, which the bridge opens
as the radio's serial port (pyserial). The bridge's own runner (tools/split_duplex_bridge.py) is the UDP modem on
two free local ports. Then:
- without --mmdvmhost, a Python client opens that modem as MMDVMHost does and checks the open sequence and the status;
- with --mmdvmhost BIN (MMDVMHost built from tests/mmdvmhost's fetch), MMDVMHost itself opens it with a DMR-only
  duplex configuration, Protocol=udp and no network.
Either way a handheld's wake-up (BS_Dwn_Act) and then two calls (TS1 group 9, TS2 group 91) go into the RX half.
With MMDVMHost the check is that it takes the wake-up and keys, that both calls are repeated on the TX half's
outbound, each on its own slot, header first and terminator last, and that its log names both.
"""
import argparse
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
import tty

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import splitPairTest as spt  # noqa: E402
import splitBridgeTest as sbt  # noqa: E402  (the wake-up CSBK)
import split_duplex_bridge as sdb  # noqa: E402
import split_duplex_host as sdh  # noqa: E402

FIN, FOUT, CC = 433_000_000, 438_000_000, 1
T0 = time.monotonic_ns() // 1000


def now_us():
    return time.monotonic_ns() // 1000 - T0


class LiveRadio(threading.Thread):
    """A splitSim radio at the wall clock behind a pty: SimRadio's clock model, its frames on the pty's master"""

    def __init__(self, exe, name, ppm, offset_us):
        super().__init__(daemon=True)
        self.name, self.ppm, self.off = name, ppm, offset_us
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.master, self.slave = os.openpty()
        tty.setraw(self.slave)
        os.set_blocking(self.master, False)
        self.path = os.ttyname(self.slave)
        self.lock = threading.Lock()
        self.reader = sdb.FrameReader()
        self.air = []
        self.epochs = []        # (host µs, GET_EPOCH reply) as the radio sent them
        self.stop = False
        self.cmd(f"s {self.modem(now_us())}")

    def modem(self, h):
        return int(h * (1.0 + self.ppm * 1e-6) + self.off) % spt.WRAP

    def host_of(self, m, near_h):
        return near_h + sdh.wrap_diff(m, self.modem(near_h)) / (1.0 + self.ppm * 1e-6)

    def cmd(self, line, h=None):
        with self.lock:
            self.p.stdin.write(line + "\n")
            self.p.stdin.flush()
            while True:
                r = self.p.stdout.readline()
                if not r:
                    raise RuntimeError(f"{self.name}: splitSim exited")
                r = r.rstrip("\n")
                if r == ".":
                    return
                if r.startswith("o "):
                    f = bytes.fromhex(r.split(" ")[2])
                    if f[2] == sdh.RFOUNDRY_SPLIT and len(f) > 5 and f[3] == sdh.SUB_GET_EPOCH and f[4] == 0:
                        self.epochs.append((now_us(), sdh.parse_epoch(f[5:])))
                    try:
                        os.write(self.master, f)
                    except BlockingIOError:
                        pass
                elif r.startswith("a "):
                    a = r.split(" ")
                    self.air.append({"ts": int(a[3]), "kind": int(a[4]), "counter": int(a[1])})

    def run(self):
        while not self.stop:
            try:
                data = os.read(self.master, 4096)
            except (BlockingIOError, OSError):
                data = b""
            for f in self.reader.feed(data):
                self.cmd("h " + f.hex())
            self.cmd(f"t {self.modem(now_us())}")
            time.sleep(0.005)

    def burst(self, kind, index, t_start, seed, lc, h=None):
        self.cmd(f"r {kind} {index} {t_start} {seed} {lc.hex()}")

    def close(self):
        self.stop = True
        self.join(timeout=1)
        try:
            self.p.stdin.write("q\n")
            self.p.stdin.flush()
        except (BrokenPipeError, ValueError):
            pass
        self.p.wait(timeout=5)


def play_call(tx, rx):
    """A handheld's wake-up (BS_Dwn_Act on TS1), then splitPairTest's two calls, timed from the TX half's outbound,
    played into the RX half at the wall clock"""
    events = []
    w = type("W", (), {})()
    w.tx, w.rx = tx, rx
    w.at = lambda t, fn: events.append((t, fn))
    w.h = 0
    host = type("H", (), {"epochs": tx.epochs})()
    t_calls = sbt.schedule_wakeups(w, tx.epochs, now_us() + 300_000) + 500_000
    want, _ = spt.schedule_calls(w, host, t_calls)
    for t, fn in sorted(events, key=lambda e: e[0]):
        while now_us() < t:
            time.sleep(0.001)
        w.h = now_us()
        fn()
    return want


def free_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def mmdvm_ini(src, out, modem_port, host_port):
    """MMDVMHost's sample file made a DMR-only duplex repeater on the bridge's UDP modem, with no network, MQTT or
    CW ID"""
    want = {"General": {"Duplex": "1", "Daemon": "0", "Callsign": "N0CALL", "Id": "1234567"},
            "Log": {"DisplayLevel": "1", "MQTTLevel": "0"},
            "CW Id": {"Enable": "0"},
            "DMR Id Lookup": {"File": os.path.join(os.path.dirname(out), "DMRIds.dat")},
            "NXDN Id Lookup": {"File": os.path.join(os.path.dirname(out), "NXDN.csv")},
            "Modem": {"Protocol": "udp", "ModemAddress": "127.0.0.1", "ModemPort": str(modem_port),
                      "LocalAddress": "127.0.0.1", "LocalPort": str(host_port), "RXFrequency": str(FIN),
                      "TXFrequency": str(FOUT)},
            "DMR": {"Enable": "1", "ColorCode": str(CC)},
            "Remote Control": {"Enable": "0"}, "Lock File": {"Enable": "0"}}
    for s in ("D-Star", "System Fusion", "P25", "NXDN", "POCSAG", "FM", "DMR Trunking", "D-Star Network",
              "DMR Network", "System Fusion Network", "P25 Network", "NXDN Network", "POCSAG Network", "FM Network",
              "Transparent Data"):
        want.setdefault(s, {})["Enable"] = "0"
    sec, lines, seen = None, [], set()
    for line in open(src, encoding="utf-8"):
        m = re.match(r"^\[(.+)\]\s*$", line)
        if m:
            sec = m.group(1)
        else:
            k = line.split("=", 1)[0].strip()
            if sec in want and k in want[sec] and "=" in line and not line.lstrip().startswith("#"):
                line = f"{k}={want[sec][k]}\n"
                seen.add((sec, k))
        lines.append(line)
        if m:       # keys the sample lacks go right under their section
            for k, v in want.get(sec, {}).items():
                if not any(re.match(rf"^\s*{re.escape(k)}=", x) for x in section_lines(src, sec)):
                    lines.append(f"{k}={v}\n")
                    seen.add((sec, k))
    with open(out, "w") as f:
        f.writelines(lines)
    for name in ("DMRIds.dat", "NXDN.csv"):
        open(os.path.join(os.path.dirname(out), name), "w").close()


def section_lines(src, sec):
    out, cur = [], None
    for line in open(src, encoding="utf-8"):
        m = re.match(r"^\[(.+)\]\s*$", line)
        if m:
            cur = m.group(1)
        elif cur == sec:
            out.append(line)
    return out


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("splitsim", nargs="?", default=os.path.join(HERE, "..", "splitSim"))
    ap.add_argument("--mmdvmhost", help="an MMDVMHost binary (MMDVM-Host), its sample MMDVM-Host.ini beside it")
    ap.add_argument("--keep", help="keep the logs and files in this directory")
    ap.add_argument("--verbose", action="store_true", help="the bridge logs every frame (bridge.log)")
    a = ap.parse_args(argv[1:])
    tmp = a.keep or tempfile.mkdtemp(prefix="splitlive-")
    os.makedirs(tmp, exist_ok=True)
    modem_port, host_port = free_port(), free_port()
    bad = []
    tx = LiveRadio(a.splitsim, "tx", +18.0, spt.WRAP - 20_000_000)
    rx = LiveRadio(a.splitsim, "rx", -22.0, 123_456_789)
    tx.start()
    rx.start()
    blog = open(os.path.join(tmp, "bridge.log"), "w")
    bridge = subprocess.Popen([sys.executable, os.path.join(ROOT, "tools", "split_duplex_bridge.py"), "--tx", tx.path,
                               "--rx", rx.path, "--freq-in", str(FIN / 1e6), "--freq-out", str(FOUT / 1e6), "--cc",
                               str(CC), "--modem", f"127.0.0.1:{modem_port}", "--host", f"127.0.0.1:{host_port}"]
                              + (["--verbose"] if a.verbose else []), stdout=blog, stderr=subprocess.STDOUT)
    host = None
    try:
        end = time.monotonic() + 5
        blog.flush()
        while "pair ready" not in open(blog.name).read() and time.monotonic() < end and bridge.poll() is None:
            time.sleep(0.05)
        if "pair ready" not in open(blog.name).read():
            bad.append("the pair not ready in 5 s")
            raise SystemExit
        print(f"# bridge's modem on UDP 127.0.0.1:{modem_port}, MMDVMHost's side 127.0.0.1:{host_port}")
        if a.mmdvmhost:
            ini = os.path.join(tmp, "MMDVM.ini")
            mmdvm_ini(os.path.join(os.path.dirname(a.mmdvmhost), "MMDVM-Host.ini"), ini, modem_port, host_port)
            hlog = open(os.path.join(tmp, "mmdvmhost.log"), "w")
            # Its stdout on a pty: line buffered, so the log is whole when it is read (a file is block buffered)
            om, os_ = os.openpty()
            host = subprocess.Popen([a.mmdvmhost, ini], stdout=os_, stderr=os_, cwd=tmp)
            os.close(os_)

            def copy_log():
                while True:
                    try:
                        data = os.read(om, 4096)
                    except OSError:
                        return
                    if not data:
                        return
                    hlog.write(data.decode("utf-8", "replace"))
                    hlog.flush()
            threading.Thread(target=copy_log, daemon=True).start()
            end = time.monotonic() + 8
            text = ""
            while time.monotonic() < end and host.poll() is None:
                text = open(hlog.name).read()
                if "MMDVMHost-" in text and ("Modes:" in text or "protocol version" in text) and "is running" in text:
                    break
                time.sleep(0.1)
            if "protocol version: 1" not in text or host.poll() is not None:
                bad.append(f"MMDVMHost did not open the modem:\n{text[-1500:]}")
                raise SystemExit
            time.sleep(1.0)
        else:
            port = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            port.bind(("127.0.0.1", host_port))
            port.settimeout(0.05)
            r = sdb.FrameReader()

            def ask(f, want):
                port.sendto(f, ("127.0.0.1", modem_port))
                end = time.monotonic() + 0.3
                while time.monotonic() < end:
                    try:
                        data = port.recv(4096)
                    except socket.timeout:
                        continue
                    for x in r.feed(data):
                        if want(x):
                            return x
                return None
            time.sleep(2.0)     # MMDVMHost's wait after opening the port
            v = ask(sdh.frame(sdh.GET_VERSION), lambda x: x[2] == sdh.GET_VERSION)
            f = ask(sdh.frame(sdh.SET_FREQ, sdh.freq_payload(FIN, FOUT, 255)), lambda x: x[2] in (sdh.ACK, sdh.NAK))
            c = ask(sdh.frame(sdh.SET_CONFIG, sdh.config_payload(CC)), lambda x: x[2] in (sdh.ACK, sdh.NAK))
            s = ask(sdh.frame(sdh.GET_STATUS), lambda x: x[2] == sdh.GET_STATUS)
            if not (v and v.endswith(b" PAIR") and f and f[2] == sdh.ACK and c and c[2] == sdh.ACK and s):
                bad.append(f"open sequence: {v} {f} {c} {s}")
            port.sendto(sdh.frame(sdh.DMR_START, b"\x01"), ("127.0.0.1", modem_port))  # no repeat: key only
        mark = len(tx.air)
        want = play_call(tx, rx)
        time.sleep(1.5)
        air = tx.air[mark:]
        mine = [x["kind"] for x in air if x["ts"] == 1 and x["kind"] != spt.KIND_IDLE]
        if a.mmdvmhost:
            for slot in (1, 2):
                k = [x["kind"] for x in air if x["ts"] == slot and x["kind"] != spt.KIND_IDLE]
                if not (k[:1] == [spt.KIND_HEADER] and spt.KIND_TERM in k and k.count(spt.KIND_VOICE) >= 15):
                    bad.append(f"TS{slot} outbound: the call not repeated whole ({k[:4]}..{k[-3:]}, "
                               f"{k.count(spt.KIND_VOICE)} voice)")
            text = open(os.path.join(tmp, "mmdvmhost.log")).read()
            if "Downlink Activate received" not in text:
                bad.append("MMDVMHost took no wake-up (Downlink Activate)")
            if not re.search(r"DMR Slot 1, received RF (voice header|late entry)", text):
                bad.append(f"MMDVMHost's log names no RF call on slot 1:\n{text[-1500:]}")
            if not re.search(r"DMR Slot 2, received RF (voice header|late entry)", text):
                bad.append("MMDVMHost's log names no RF call on slot 2")
        elif not air:
            bad.append("the TX half sent nothing")
        print(f"# TS1 outbound kinds: {mine.count(spt.KIND_HEADER)} header, {mine.count(spt.KIND_VOICE)} voice, "
              f"{mine.count(spt.KIND_TERM)} terminator; want {len(want[1])} voice")
    except SystemExit:
        pass
    finally:
        if host is not None:
            host.terminate()
            host.wait(timeout=5)
        bridge.terminate()
        bridge.wait(timeout=5)
        tx.close()
        rx.close()
        blog.close()
    if bad:
        print(open(os.path.join(tmp, "bridge.log")).read()[-1500:])
    for b in bad:
        print(f"FAIL {b}")
    print(f"# splitBridgeLive ({'MMDVMHost' if a.mmdvmhost else 'client'}): {'FAILED' if bad else 'PASSED'}"
          f"{'' if a.keep else ''}; files in {tmp}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
