#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The CHIRP driver's layout and protocol (tools/chirp/crucible_chirp.py, ADR 010) against cpsSim --populate: download,
edit an FM and a DMR channel, delete a zone member, add a channel to a zone, upload, read back, and check that only
the edited bytes changed and the P25 channel (a live tag) stayed as it was. Synthetic images only; CHIRP itself is not
needed. Run by `make -C tests/host`."""
import os
import select
import shlex
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "chirp"))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import crucible_chirp as cc  # noqa: E402
import cps_client  # noqa: E402

SIM = os.path.join(HERE, "cpsSim")
JOURNAL = (0x019000, 0x01B000)	# cpsSim's sector journal (journal_addr, 2 sectors: settings-store.md 4)
failures = 0


def check(cond, what):
    global failures
    if not cond:
        print("FAIL %s" % what)
        failures += 1


class SimPipe:
    """cpsSim on stdin / stdout as the driver's pipe: write(bytes), read(n) returning what came within 50 ms"""

    def __init__(self, args):
        self.p = subprocess.Popen([SIM] + args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
        os.set_blocking(self.p.stdout.fileno(), False)

    def write(self, b):
        self.p.stdin.write(b)
        self.p.stdin.flush()

    def read(self, n):
        fd = self.p.stdout.fileno()
        if not select.select([fd], [], [], 0.05)[0]:
            return b""
        try:
            return os.read(fd, n)
        except BlockingIOError:
            return b""

    def close(self):
        self.p.stdin.close()
        self.p.wait(timeout=20)
        self.p.stdout.close()


def area(entries):
    data = b"".join(struct.pack("<HH", k, len(v)) + v for k, v in entries)
    head = b"RFKV" + bytes([1, 16]) + struct.pack("<HI", len(data), zlib.crc32(data)) + bytes(4)
    return (head + data).ljust(cc.SECTOR, b"\xff")


def detail(dump):
    out = subprocess.run([SIM, "--image", dump, "--detail"], stdin=subprocess.DEVNULL, capture_output=True,
                         text=True, check=True).stdout
    return out.splitlines()


def flash_bytes(dump):
    with open(dump, "rb") as f:
        return f.read()


def session(dump, name, fn):
    pipe = SimPipe(["--image", dump, "--dump", dump, "--board-name", name])
    try:
        return fn(pipe)
    finally:
        pipe.close()


def chirp_glue(mem):
    """The CHIRP classes on the downloaded image, when CHIRP is installed: the memories, an edit, a new channel, a
    delete out of a zone, the digital channel refused"""
    if not cc.HAVE_CHIRP:
        print("# chirpDriverTest: CHIRP not installed, its classes not checked")
        return
    from chirp import chirp_common, errors, memmap
    r = cc.CrucibleBaofengDM1701(memmap.MemoryMapBytes(bytes(mem)))
    levels = r.get_features().valid_power_levels
    m = r.get_memory(1)
    check((m.name, m.freq, m.mode, str(m.power)) == ("Sim 1", 446012500, "NFM", "Radio"), "CHIRP: channel 1")
    m.name, m.tmode, m.rtone, m.power = "Edited", "Tone", 123.0, levels[3]
    r.set_memory(m)
    m = r.get_memory(1)
    check((m.name, m.tmode, m.rtone, str(m.power)) == ("Edited", "Tone", 123.0, str(levels[3])), "CHIRP: an edit")
    p25 = r.get_memory(2)
    check(p25.mode == "P25" and "freq" in p25.immutable, "CHIRP: the P25 channel is shown, immutable")
    r.set_memory(p25)		# unchanged: accepted, nothing written
    try:
        p25.name = "Changed"
        check(False, "CHIRP: the P25 memory's fields are immutable")
    except chirp_common.ImmutableValueError:
        pass
    for empty in (False, True):		# a pasted memory, or a delete, over the P25 channel
        other = chirp_common.Memory(2)
        other.freq, other.name, other.mode, other.empty = 446025000, "Pasted", "FM", empty
        try:
            r.set_memory(other)
            check(False, "CHIRP: a %s over the P25 channel is refused" % ("delete" if empty else "paste"))
        except errors.RadioError:
            pass
    n = chirp_common.Memory(50)
    n.freq, n.name, n.mode, n.duplex, n.offset = 146940000, "Repeater", "FM", "-", 600000
    r.set_memory(n)
    n = r.get_memory(50)
    check((n.freq, n.duplex, n.offset, n.mode, str(n.power)) == (146940000, "-", 600000, "FM", "Radio"),
          "CHIRP: a new channel, at the radio's power")
    zones = r.get_bank_model()
    z = zones.get_mappings()[0]
    zones.add_memory_to_mapping(n, z)
    d = r.get_memory(7)
    d.empty = True
    r.set_memory(d)
    check([x.number for x in zones.get_mapping_memories(z)] == [1, 4, 10, 13, 16, 19, 22, 25, 28, 50],
          "CHIRP: zone membership, a delete leaves the zone")
    check(r.get_memory(7).empty and bytes(r.get_mmap().get_packed()) == bytes(r._cp.data), "CHIRP: the memory map")


def main():
    with tempfile.TemporaryDirectory(prefix="crucible chirp ") as d:
        dump = os.path.join(d, "flash.bin")
        subprocess.run([SIM, "--populate", "--dump", dump], stdin=subprocess.DEVNULL, check=True)

        # a P25 channel at 2: the populated DMR record made receive-only, a tag with its name check (channel-modes.md)
        raw = bytearray(flash_bytes(dump))
        _, _, rec = cc.Codeplug.channel_at(2)
        raw[rec + cc.CH_FLAG4] |= cc.FLAG4_RX_ONLY
        p25 = bytes([2, 0xFF]) + struct.pack("<H", cc.name_check(raw[rec:rec + 16])) + bytes([0x01, 0x93, 0x02])
        raw[cc.AREA[0]:cc.AREA[1]] = area([(cc.TAG_KEY + 1, p25), (0x0001, struct.pack("<I", 3100111))])
        with open(dump, "wb") as f:
            f.write(raw)

        mem, version = session(dump, "DM-1701", lambda p: cc.download(p, cc.RADIOS, "DM-1701"))
        check(version.get("board") == "DM-1701", "VERSION board= read")
        check(bytes(mem[:cc.EEPROM_SIZE]) == bytes(raw[:cc.EEPROM_SIZE])
              and bytes(mem[cc.EEPROM_SIZE:]) == bytes(raw[cc.FLASH_START:cc.FLASH_END]),
              "the download is the radio's image")
        try:
            session(dump, "DM-1701", lambda p: cc.download(p, cc.RADIOS, "DM-32UV"))
            check(False, "a download for another model is refused")
        except cc.CrucibleError:
            pass

        chirp_glue(mem)
        cp = cc.Codeplug(mem)
        check(cp.immutable(2) and cp.kind_mode(2) == "P25", "channel 2 shows as P25 and can't be changed")
        check(not cp.immutable(1) and not cp.immutable(4), "the plain channels can be changed")
        check(cp.zones() and cp.zones()[0][2] == [1, 4, 7, 10, 13, 16, 19, 22, 25, 28], "the populated zone")
        before_detail = detail(dump)

        # the edits: an FM channel's name and tones, a DMR channel's color code, timeslot and power, a delete (in the
        # zone), a new channel added to the zone, and the zone's name
        cp.set_channel(1, name="Simplex", rx_tone=("Tone", 100.0, None), tx_tone=("DTCS", 754, "R"))
        cp.set_channel(4, color_code=3, timeslot=2, power=cc.power_to_byte(4, 5))
        cp.delete_channel(7)
        cp.set_channel(41, name="New 41", rx_hz=438500000, tx_hz=431100000, mode=cc.MODE_FM, wide=False, power=0)
        slot = cp.zones()[0][0]
        cp.set_zone_members(slot, cp.zone_members(slot) + [41])
        cp.set_zone_name(slot, "Edited zone")
        for what, f in (("edit", lambda: cp.set_channel(2, name="X")), ("delete", lambda: cp.delete_channel(2))):
            try:
                f()
                check(False, "a %s of the P25 channel is refused" % what)
            except cc.CrucibleError:
                pass
        edited = bytes(cp.data)

        try:
            session(dump, "DM-1701", lambda p: cc.upload(p, cc.RADIOS, edited, "DM-32UV"))
            check(False, "an upload of another model's image is refused")
        except cc.CrucibleError:
            pass
        check(flash_bytes(dump) == bytes(raw), "a refused upload writes nothing")

        written = session(dump, "DM-1701", lambda p: cc.upload(p, cc.RADIOS, edited, "DM-1701"))
        after = flash_bytes(dump)
        check(0 < written <= 4, "only the changed sectors are written (%d)" % written)

        # byte for byte: only the edited fields changed
        def span(n, *offs):
            at = cc.Codeplug.channel_at(n)[2]
            return {at + o for o in offs}

        allowed = set()
        allowed |= {cc.Codeplug.channel_at(1)[2] + i for i in range(16)}
        allowed |= span(1, 0x20, 0x21, 0x22, 0x23)
        allowed |= span(4, cc.CH_CC, cc.CH_FLAG2, cc.CH_POWER)
        allowed |= {cc.Codeplug.channel_at(n)[0] + cc.Codeplug.channel_at(n)[1] // 8 for n in (7, 41)}	# in use
        allowed |= {cc.Codeplug.channel_at(41)[2] + i for i in range(cc.CHANNEL_SIZE)}
        zone = cc.ZONE_DATA + slot * cc.ZONE_SIZE
        allowed |= set(range(zone, zone + cc.ZONE_SIZE))
        allowed |= set(range(*JOURNAL))
        changed = {i for i in range(len(after)) if after[i] != raw[i]}
        check(changed and changed <= allowed, "only the edited bytes changed (others: %s)"
              % ", ".join("%#x" % i for i in sorted(changed - allowed)[:8]))
        check(bytes(after[cc.AREA[0]:cc.AREA[1]]) == bytes(raw[cc.AREA[0]:cc.AREA[1]]), "the settings area stayed")
        check(after[cc.Codeplug.channel_at(7)[2]:cc.Codeplug.channel_at(7)[2] + cc.CHANNEL_SIZE]
              == raw[cc.Codeplug.channel_at(7)[2]:cc.Codeplug.channel_at(7)[2] + cc.CHANNEL_SIZE],
              "a delete clears the in-use bit only")

        # as the radio reads it
        lines = detail(dump)
        gone = set(before_detail) - set(lines)
        new = set(lines) - set(before_detail)
        heads = sorted({" ".join(x.split()[:2]) for x in gone | new})
        check(all(h in ('channel 1', 'channel 4', 'channel 7', 'channel 41') or h.startswith("zone") for h in heads),
              "the radio sees only the edited records change (%s)" % ", ".join(heads))
        ch = next((x for x in lines if x.startswith('channel 1 ')), "")
        check('"Simplex"' in ch and " rxtone 100.0 txtone D754I " in ch,
              "channel 1 renamed, CTCSS 100.0 and DCS D754I as the radio reads them")
        ch4 = next((x for x in lines if x.startswith('channel 4 ')), "")
        check(" cc 3 " in ch4 and " ts 2 " in ch4, "channel 4 color code 3, timeslot 2")
        check(not any(x.startswith('channel 7 ') for x in lines), "channel 7 deleted")
        zl = next((x for x in lines if x.startswith("zone ")), "")
        check('"Edited zone"' in zl and zl.split(":", 1)[1].split()[-1] == "41" and " 7 " not in zl + " ",
              "the radio's zone: renamed, 41 last, 7 gone (%s)" % zl)
        ch41 = next((x for x in lines if x.startswith('channel 41 ')), "")
        check("rx 438500000 tx 431100000" in ch41, "channel 41 added")
        ch2 = [x for x in lines if x.startswith('channel 2 ')]
        check(ch2 == [x for x in before_detail if x.startswith('channel 2 ')], "the P25 channel is as it was")

        # read back: the radio holds the edited image
        back, _ = session(dump, "DM-1701", lambda p: cc.download(p, cc.RADIOS, "DM-1701"))
        check(bytes(back) == edited, "the read back is the uploaded image")
        check(cc.Codeplug(back).zones()[0][1:] == ("Edited zone", [1, 4, 10, 13, 16, 19, 22, 25, 28, 41]),
              "the zone: renamed, 7 out, 41 in, the order kept")

        # read back with the other client, cps_client.py: the same image
        link = cps_client.open_cps(exec_cmd="%s --image %s --dump %s --board-name DM-1701"
                                   % tuple(shlex.quote(x) for x in (SIM, dump, dump)))
        try:
            link.opening(False)
            other = b"".join(link.read(1, a, min(cc.CPS_READ_MAX, hi - a))
                             for lo, hi in cc.REGIONS for a in range(lo, hi, cc.CPS_READ_MAX))
            link.control(5)
        finally:
            link.close()
        check(other == edited, "cps_client.py reads back the uploaded image")

        # an upload with nothing changed writes nothing
        check(session(dump, "DM-1701", lambda p: cc.upload(p, cc.RADIOS, edited, "DM-1701")) == 0,
              "an unchanged image writes no sector")

        # a radio whose settings area is newer is never written
        raw2 = bytearray(flash_bytes(dump))
        raw2[cc.AREA[0] + 4] = 2
        with open(dump, "wb") as f:
            f.write(raw2)
        cp2 = cc.Codeplug(edited)
        cp2.set_channel(1, name="Again")
        try:
            session(dump, "DM-1701", lambda p: cc.upload(p, cc.RADIOS, bytes(cp2.data), "DM-1701"))
            check(False, "an upload to a radio with a newer settings area is refused")
        except cc.CrucibleError:
            pass
        check(flash_bytes(dump) == bytes(raw2), "the refused upload wrote nothing")

    print("chirpDriverTest: %s" % ("%d failed" % failures if failures else "ok"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
