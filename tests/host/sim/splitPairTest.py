#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 David Behnke
"""splitPairTest: the split duplex repeater end to end on two simulated radios (docs/spec/split-duplex.md).

    python3 splitPairTest.py ./splitSim

Two splitSim processes (tests/host/sim/splitSim.c: the real MMDVM core on the simulated split modem) are the TX and
RX halves, each with its own crystal (ppm) and clock offset (one wraps through 2^32 during the run), behind a USB
model with jitter and occasional spikes in both directions. The host between them is the bench pair of
split_duplex_host.py --tx/--rx: split_duplex_bridge's SplitBridge with its Repeater as the upstream (ClockSync's
min-RTT filter and rate fit, epoch_for_rx, the AT relay from the uplink): start-up as section 8.1, time sync every
1 s, epoch relay, then two overlapping mobile calls on inbound TS1 and TS2, timed from the TX half's
outbound as a subscriber would be, heard by the RX half, sent up labeled, repeated by the host into the TX half and
checked on its outbound: each call whole and in order on its own slot, TC right on every CACH, AT busy during the
calls, no driver underrun, the RX half's phase residual and the host's offset estimates within budget. Then, in
one scenario, the host goes silent: the TX half unkeys and both leases expire back to normal; in the other, the
clean stop (Pair.close) puts both radios back to normal and unkeyed at once.
"""
import heapq
import math
import os
import random
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "..", "tools"))
import split_duplex_bridge as sdb  # noqa: E402
import split_duplex_host as sdh  # noqa: E402

WRAP = 1 << 32
STEP_US = 5000
LC1 = bytes([0, 0, 0, 0, 0, 0x09, 0x98, 0x7C, 0x11])     # group call TG 9 from 0x987C11
LC2 = bytes([0, 0, 0, 0, 0, 0x5B, 0x98, 0x7C, 0x12])     # TG 91
KIND_VOICE, KIND_HEADER, KIND_TERM, KIND_IDLE = 0x10, 1, 2, 9

checks = failures = 0


def check(cond, what):
    global checks, failures
    checks += 1
    if not cond:
        failures += 1
        print(f"FAIL {what}")


class SimRadio:
    def __init__(self, exe, name, ppm, offset_us, h0):
        self.name, self.ppm, self.off = name, ppm, offset_us
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
        self.out = []           # (host µs emitted, frame)
        self.air = []           # dicts
        self.cw = []            # (h, callsign) of each CW ID keyed
        self.last_down = 0.0    # in-order delivery of host frames
        self.cmd(f"s {self.modem(h0)}", h0)

    def modem(self, h):
        return int(math.floor(h * (1.0 + self.ppm * 1e-6) + self.off)) % WRAP

    def host_of(self, m, near_h):
        return near_h + sdh.wrap_diff(m, self.modem(near_h)) / (1.0 + self.ppm * 1e-6)

    def cmd(self, line, h):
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
                _, m, hx = r.split(" ")
                self.out.append((self.host_of(int(m), h), bytes.fromhex(hx)))
            elif r.startswith("c "):
                self.cw.append((h, r[2:]))
            elif r.startswith("a "):
                f = r.split(" ")
                self.air.append({"counter": int(f[1]), "t": int(f[2]), "ts": int(f[3]), "kind": int(f[4]),
                                 "index": int(f[5]), "at": int(f[6]), "tc": int(f[7]), "lcss": int(f[8]),
                                 "bits": int(f[9], 16), "underrun": int(f[10]), "payload": bytes.fromhex(f[11][:-1]),
                                 "h": self.host_of(int(f[2]), h)})

    def advance(self, h):
        self.cmd(f"t {self.modem(h)}", h)

    def frame(self, f, h):
        self.cmd("h " + f.hex(), h)

    def burst(self, kind, index, t_start_modem, seed, lc, h):
        self.cmd(f"r {kind} {index} {t_start_modem} {seed} {lc.hex()}", h)

    def close(self):
        try:
            self.p.stdin.write("q\n")
            self.p.stdin.flush()
        except BrokenPipeError:
            pass
        self.p.wait(timeout=5)


class World:
    """Lockstep virtual time: both radios advanced together, the host's frames delivered through the USB model"""

    def __init__(self, exe, seed, ppm_tx, ppm_rx, off_tx, off_rx, spike_ms):
        self.rng = random.Random(seed)
        self.h = 0.0
        self.q = []
        self.seq = 0
        self.spike_ms = spike_ms
        self.tx = SimRadio(exe, "tx", ppm_tx, off_tx, 0.0)
        self.rx = SimRadio(exe, "rx", ppm_rx, off_rx, 0.0)
        self.handlers = []      # host side: fn(radio, h, frame)

    def usb_delay(self):
        d = self.rng.uniform(400, 2500)
        if self.rng.random() < 0.05:
            d += self.rng.uniform(0, self.spike_ms * 1000)
        return d

    def at(self, t, fn):
        self.seq += 1
        heapq.heappush(self.q, (t, self.seq, fn))

    def send(self, radio, f):
        """The host writes f to radio now; it arrives after the USB delay (in order)"""
        t = max(self.h + self.usb_delay(), radio.last_down + 1)
        radio.last_down = t
        self.at(t, lambda: radio.frame(f, self.h))

    def run_until(self, t_end):
        while self.h < t_end:
            nxt = min(self.q[0][0] if self.q else t_end, self.h + STEP_US, t_end)
            self.h = nxt
            for r in (self.tx, self.rx):
                r.advance(self.h)
            while self.q and self.q[0][0] <= self.h:
                _, _, fn = heapq.heappop(self.q)
                fn()
            for r in (self.tx, self.rx):
                outs, r.out = r.out, []
                for th, f in outs:
                    tr = th + self.usb_delay()
                    self.at(tr, (lambda rr, ff: lambda: [hd(rr, self.h, ff) for hd in self.handlers])(r, f))

    def close(self):
        self.tx.close()
        self.rx.close()


class Host:
    """The bench pair's host in virtual time: split_duplex_bridge's SplitBridge with its Repeater as the upstream
    (repeat on), the code split_duplex_host.py --tx/--rx runs (sdb.Pair), here on the World's clock. It records what
    the scenario reads: every frame from each radio, the TX half's epochs. silent: the host stops (no tick, nothing
    in or out), as a host that dies"""

    def __init__(self, w, fin, fout, cc):
        self.w = w
        self.replies = {"tx": [], "rx": []}     # (h, frame) of every frame from each radio
        self.epochs = []                        # (h, epoch dict) of the TX half's GET_EPOCH replies
        self.logs = []
        self.silent = False
        self.detached = False   # after the ending: frames still recorded, the bridge no longer fed or ticked
        self.rep = sdb.Repeater(repeat=True, post=lambda f: w.at(w.h, lambda: self.b.from_up(f, w.h)))
        self.b = sdb.SplitBridge(self.send, fin, fout, 255, cc, log=lambda m: self.logs.append((w.h, m)))
        w.handlers.append(self.on_frame)

    def send(self, dest, f):
        if self.silent:
            return
        if dest == "up":
            self.rep.deliver(f, self.w.h)
        else:
            self.w.send(self.w.tx if dest == "tx" else self.w.rx, f)

    def on_frame(self, r, h, f):
        if self.silent:
            return
        self.replies[r.name].append((h, f))
        if r.name == "tx" and f[2] == sdh.RFOUNDRY_SPLIT and f[3] == sdh.SUB_GET_EPOCH and f[4] == 0:
            self.epochs.append((h, sdh.parse_epoch(f[5:])))
        if not self.detached:
            self.b.from_radio(r.name, f, h)

    def start(self):
        self.b.start(self.w.h)
        self.w.at(self.w.h + 10_000, self.tick)

    def tick(self):
        if not (self.silent or self.detached):
            self.b.tick(self.w.h)
        self.w.at(self.w.h + 10_000, self.tick)

    @property
    def sync(self):
        return self.b.sync

    @property
    def uplink(self):
        return self.rep.uplink


def schedule_calls(w, host, t_call):
    """Two mobile calls timed from the TX half's outbound (its true clock): aligned timing, inbound TS1 runs during
    outbound TS1 and inbound TS2 during outbound TS2 (split-duplex.md 7, ETSI TS 102 361-1 5.1.1 table 5.1); a 2 ms
    air plus chip delay; each burst reported 31 ms after its slot started. Returns the expected per-slot seed
    sequences."""
    h_ep, ep = host.epochs[-1]
    t1 = ep["t_us"] + (30_000 if ep["ts"] == 2 else 0)       # an outbound TS1 boundary, TX clock
    h_t1 = w.tx.host_of(t1, h_ep)
    # The first outbound TS1 boundary after t_call
    k0 = math.ceil((t_call - h_t1) / (60_000 / (1 + w.tx.ppm * 1e-6)))
    calls = {1: (LC1, 0x40, 0), 2: (LC2, 0x80, 5)}           # slot: LC, seed base, start (frames later)
    for slot, (lc, base, start) in calls.items():
        n_voice = 18
        for j in range(n_voice + 2):
            k = k0 + start + j
            # Outbound boundary of frame k in TX time; inbound TS1 = the TS1 half of the frame
            t_out = (t1 + k * 60_000 + (30_000 if slot == 2 else 0)) % WRAP
            h_start = w.tx.host_of(t_out, t_call) + 2000.0
            if j == 0:
                kind, idx, seed = KIND_HEADER, 0, 0
            elif j <= n_voice:
                kind, idx, seed = KIND_VOICE, (j - 1) % 6, base + j
            else:
                kind, idx, seed = KIND_TERM, 0, 0
            t_rx = w.rx.modem(h_start)
            w.at(h_start + 31_000, (lambda a: lambda: w.rx.burst(*a, w.h))((kind, idx, t_rx, seed, lc)))
    return {1: [0x40 + j for j in range(1, 19)], 2: [0x80 + j for j in range(1, 19)]}, w.tx.host_of(
        (t1 + k0 * 60_000) % WRAP, t_call) + 2000.0


def scenario(exe, seed, ppm_tx, ppm_rx, off_tx, off_rx, spike_ms, label, ending="silent"):
    w = World(exe, seed, ppm_tx, ppm_rx, off_tx, off_rx, spike_ms)
    host = Host(w, 433_000_000, 438_000_000, 1)
    try:
        host.start()
        w.run_until(1_000_000)
        check(host.b.ready, f"{label}: the pair ready within 1 s ({host.logs[-2:]})")
        for name in ("tx", "rx"):
            v = [f for _, f in host.replies[name] if f[2] == sdh.GET_VERSION]
            check(v and sdh.SUFFIX_RE.search(v[0][4:]), f"{label} {name}: SPLIT suffix")
            roles = [f for _, f in host.replies[name] if f[2] == sdh.RFOUNDRY_SPLIT and f[3] == sdh.SUB_SET_ROLE]
            want = sdh.ROLE_TX if name == "tx" else sdh.ROLE_RX
            check(roles and roles[-1][4] == 0 and sdh.parse_info(roles[-1][5:])["role"] == want,
                  f"{label} {name}: SET_ROLE")
            naks = [f for _, f in host.replies[name] if f[2] == sdh.NAK]
            check(not naks, f"{label} {name}: no NAK during start-up ({[f.hex() for f in naks]})")

        # 34 s of time sync (the rate fit needs its 30 s), then the calls
        w.run_until(34_000_000)
        for name, r in (("tx", w.tx), ("rx", w.rx)):
            err = sdh.wrap_diff(host.sync[name].to_modem(w.h), r.modem(w.h))
            rate_err = (host.sync[name].rate() - r.ppm * 1e-6) * 1e6
            check(abs(err) < 1500, f"{label} {name}: offset estimate error {err} us")
            # 34 s of 1-3 ms USB asymmetry pins the rate to tens of ppm (it only scales period_ns: 0.45 ms per 10 s at
            # the bound). Over 32 seeds of these two scenarios the worst was 41 ppm with the old host, 32 ppm with
            # the bridge's core (2026-12-04)
            check(abs(rate_err) < 45.0, f"{label} {name}: rate estimate error {rate_err:.2f} ppm")
        check(host.b.counts["epochs"] >= 10, f"{label}: epochs relayed ({host.b.counts['epochs']})")
        check(host.b.relay.rejected == 0, f"{label}: no epoch held back ({host.b.relay.log[-3:]})")
        mark_up = len(host.uplink)
        mark_air = len(w.tx.air)
        want, h_first = schedule_calls(w, host, w.h + 200_000)
        w.run_until(w.h + 3_500_000)
        # RX half: each call went up whole, labeled with its own slot
        for slot, cmd in ((1, sdh.DMR_DATA1), (2, sdh.DMR_DATA2)):
            ups = [f for _, f in host.uplink[mark_up:] if f[2] == cmd]
            hdr = [f for f in ups if f[3] == 0x41]
            term = [f for f in ups if f[3] == 0x42]
            voice = [f[4] for f in ups if (f[3] & 0x40) == 0]
            check(len(hdr) == 1 and len(term) == 1, f"{label} uplink TS{slot}: header {len(hdr)} terminator {len(term)}")
            check(voice == want[slot], f"{label} uplink TS{slot}: voice {[hex(x) for x in voice]}")
        lost = [f for _, f in host.uplink[mark_up:] if f[2] in (sdh.DMR_LOST1, sdh.DMR_LOST2)]
        check(not lost, f"{label}: no DMR_LOST (both calls ended with their terminators)")
        # TX half: each call on its own outbound slot, whole and in order; TC right on every CACH; AT busy for the other
        air = w.tx.air[mark_air:]
        for slot in (1, 2):
            mine = [a for a in air if a["ts"] == slot and a["kind"] != KIND_IDLE]
            kinds = [a["kind"] for a in mine]
            voice = [a["payload"][0] for a in mine if a["kind"] == KIND_VOICE]
            check(kinds[:1] == [KIND_HEADER] and kinds[-1:] == [KIND_TERM],
                  f"{label} air TS{slot}: header first, terminator last ({kinds[:2]}..{kinds[-2:]})")
            check(voice == want[slot], f"{label} air TS{slot}: voice {[hex(x) for x in voice]}")
            idx = [a["index"] for a in mine if a["kind"] == KIND_VOICE]
            check(idx == [i % 6 for i in range(18)], f"{label} air TS{slot}: voice A-F in turn")
            # AT in the CACH before outbound TSx speaks for the other channel (aligned timing, ETSI TS 102 361-1 4.5
            # figure 4.8): busy while the other slot's call is on air
            other = [a for a in air if a["ts"] == 3 - slot and a["kind"] != KIND_IDLE]
            if other:
                span = [a for a in air if a["ts"] == slot and other[0]["counter"] < a["counter"] <= other[-1]["counter"]]
                busy = sum(1 for a in span if a["at"] == 1)
                check(busy >= 0.9 * len(span), f"{label} air TS{slot}: AT busy {busy}/{len(span)}")
                gaps = [b["counter"] - a["counter"] for a, b in zip(span, span[1:])]
                check(all(g == 2 for g in gaps), f"{label} air TS{slot}: one burst per frame")
        check(all(a["tc"] == a["ts"] - 1 for a in air), f"{label}: TC on every CACH")
        check(sum(a["underrun"] for a in air) == 0, f"{label}: no driver underrun")
        first_hdr = [a for a in air if a["ts"] == 1 and a["kind"] == KIND_HEADER]
        if first_hdr:
            delay_ms = (first_hdr[0]["h"] - h_first) / 1000
            check(60 <= delay_ms <= 400, f"{label}: repeat delay {delay_ms:.0f} ms")
        st = host.b.split_st["rx"]
        check(st is not None and st["unlabeled"] == 0, f"{label}: RX half unlabeled bursts {st and st['unlabeled']}")
        check(st is not None and abs(st["residual_us"]) < 5000, f"{label}: RX half residual {st and st['residual_us']} us")
        check(st is not None and st["labeled1"] >= 20 and st["labeled2"] >= 20, f"{label}: RX half labeled counts")

        check(host.rep.repeated[1] >= 20 and host.rep.repeated[2] >= 20, f"{label}: repeated {host.rep.repeated}")
        offsets = (sdh.wrap_diff(host.sync['tx'].to_modem(w.h), w.tx.modem(w.h)),
                   sdh.wrap_diff(host.sync['rx'].to_modem(w.h), w.rx.modem(w.h)))
        if ending == "silent":
            # The host goes silent: the TX half unkeys (2 s host silence), then both leases expire (10 s)
            host.silent = True
            w.run_until(w.h + 12_000_000)
        else:
            # The clean stop (Pair.close, the bridge's exit): both radios back to normal and unkeyed at once
            host.b.stop(w.h)
            host.silent = True
            w.run_until(w.h + 100_000)
        host.silent, host.detached = False, True
        for r in (w.tx, w.rx):
            host.replies[r.name].clear()
            w.send(r, sdh.split_frame(sdh.SUB_INFO))
        w.run_until(w.h + 100_000)
        for name in ("tx", "rx"):
            info = [f for _, f in host.replies[name] if f[2] == sdh.RFOUNDRY_SPLIT and f[3] == sdh.SUB_INFO]
            check(info and sdh.parse_info(info[-1][5:])["role"] == sdh.ROLE_NORMAL,
                  f"{label} {name}: back to normal after the {'lease' if ending == 'silent' else 'stop'}")
            check(info and not sdh.parse_info(info[-1][5:])["flags"] & sdh.FLAG_KEYED, f"{label} {name}: unkeyed")
        print(f"# {label}: tx {ppm_tx:+} ppm, rx {ppm_rx:+} ppm, spikes {spike_ms} ms: offsets "
              f"{offsets[0]}/{offsets[1]} us, residual "
              f"{st and st['residual_us']} us")
    finally:
        w.close()


def relay_rules():
    """EpochRelay and ClockSync.bound_us on their own: what a bad clock sync can and can't get through"""
    P = sdh.SLOT_NS
    r = sdh.EpochRelay()
    check(not r.decide(1_000_000, P, 12_000) and r.log[-1]["action"] == "skip", "relay: bound over the limit skipped")
    check(r.decide(1_000_000, P, 4_000), "relay: the first good epoch sent")
    check(r.decide(1_000_000 + 50 * 60_000 + 2_000, P, 4_000), "relay: 50 frames on, 2 ms off: sent")
    t_sent = 1_000_000 + 50 * 60_000 + 2_000
    # One slot off (a whole-slot clock error): held, the epoch sent stays
    check(not r.decide(t_sent + 30_000 + 200 * 60_000, P, 4_000) and r.log[-1]["action"] == "hold",
          "relay: one slot off held")
    check(abs(r.log[-1]["rem_us"]) > 29_000, f"relay: the hold's remainder ({r.log[-1]['rem_us']})")
    check(r.decide(t_sent + 300 * 60_000 - 1_000, P, 4_000) and r.held == [], "relay: an agreeing epoch clears the hold")
    # Three in a row that agree with each other but not with the one sent: the one sent was wrong
    base = t_sent + 30_000
    acts = [r.decide((base + k * 600_000 + (k * 500)) % sdh.WRAP, P, 4_000) for k in range(1, 4)]
    check(acts == [False, False, True] and r.log[-1]["action"] == "replace", f"relay: replaced after 3 ({acts})")
    check(r.decide(base + 10 * 600_000 + 1_000, P, 4_000), "relay: the replacement is the reference now")
    # Across the clock wrap
    r2 = sdh.EpochRelay()
    r2.decide(sdh.WRAP - 10_000, P, 1_000)
    check(r2.decide((sdh.WRAP - 10_000 + 7 * 60_000 + 500) % sdh.WRAP, P, 1_000), "relay: agreement across the wrap")
    check(not r2.decide((sdh.WRAP - 10_000 + 7 * 60_000 + 30_500) % sdh.WRAP, P, 1_000), "relay: a slot off across the wrap")
    # bound_us: half the worst round trip the estimate rests on
    c = sdh.ClockSync()
    check(c.bound_us() == float("inf"), "bound: no samples, no bound")
    for i, rtt in enumerate((9_000, 3_000, 5_000)):
        c.add(i * 20_000, i * 20_000 + rtt, 500_000 + i * 20_000, 500_000 + i * 20_000)
    check(c.bound_us() == 1_500, f"bound: early, the best sample ({c.bound_us()})")
    for i in range(3, 40):
        h = i * 1_000_000
        c.add(h, h + (2_000 if i != 21 else 30_000), 500_000 + h, 500_000 + h)
    check(c.bound_us() == 1_000, f"bound: fit points only (a 30 ms spike filtered out) ({c.bound_us()})")


def main(argv):
    relay_rules()
    exe = argv[1] if len(argv) > 1 else os.path.join(HERE, "..", "splitSim")
    # The TX half's clock wraps through 2^32 about 20 s into the run
    scenario(exe, 1, +18.0, -22.0, WRAP - 20_000_000, 123_456_789, 8, "drift")
    scenario(exe, 2, -35.0, +30.0, 987_654_321, WRAP - 40_000_000, 25, "jitter", ending="stop")
    print(f"# splitPairTest: {checks} checks, {'FAILED' if failures else 'PASSED'}")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
