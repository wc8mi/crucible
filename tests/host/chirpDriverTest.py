#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The CHIRP driver, phase 1 (tools/chirp/crucible_chirp.py, docs/crucible/chirp-plan.md section 9): read only, on
files. Plan tests T1 (identity round trip), T5 (refusals, read part), T6 (tag cases), T7 (an unreadable settings
area), T8 (a foreign or old layout) and the zone read. Golden images come from the Codeplug Editor's goldens (node);
synthetic images are built here. Never a radio, never a serial port. CHIRP itself is optional: the CHIRP classes are
checked when CHIRP imports (CHIRP_PATH, or an installed chirp). Run by `make -C tests/host run-cpsclient`."""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

os.environ["RFOUNDRY_PORT"] = os.environ["RFOUNDRY_DEBUG_PORT"] = os.environ["CRUCIBLE_DEBUG_PORT"] = "/nonexistent/no-radio"
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools", "chirp"))
if os.environ.get("CHIRP_PATH"):
    sys.path.insert(0, os.environ["CHIRP_PATH"])
import crucible_chirp as cc  # noqa: E402

failures = 0


def check(cond, what):
    global failures
    if not cond:
        print("FAIL %s" % what)
        failures += 1


# ── synthetic images ──

def blank_flat():
    """An empty codeplug, as CodeplugImage.blank() makes it: erased flash, bitmaps and zone table cleared"""
    b = bytearray(b"\xff" * 0x120000)
    b[0x3780:0x3790] = bytes(16)
    for bank in range(1, 8):
        a = 0x20000 + 0x7B1B0 + (bank - 1) * 0x1C10
        b[a:a + 16] = bytes(16)
    b[0x8010:0x8030 + 68 * 0xB0] = bytes(0x8030 + 68 * 0xB0 - 0x8010)
    return b


def record(name, rx=146520000, mode=0, rx_only=False, wide=True):
    r = bytearray(cc.CHANNEL_SIZE)
    r[0:16] = name.encode().ljust(16, b"\xff")
    r[0x10:0x14] = cc.bcd_digits(rx // 10)
    r[0x14:0x18] = cc.bcd_digits(rx // 10)
    r[cc.CH_MODE] = mode
    struct.pack_into("<HH", r, cc.CH_RX_TONE, 0xFFFF, 0xFFFF)
    r[cc.CH_FLAG4] = (cc.FLAG4_RX_ONLY if rx_only else 0) | (cc.FLAG4_25K if wide else 0)
    return bytes(r)


def put_channel(flat, n, rec):
    bitmap, bit, at = cc.Codeplug.channel_at(n)
    base = 0 if bitmap < cc.EEPROM_SIZE else None
    off = bitmap if base is not None else bitmap - cc.EEPROM_SIZE + cc.FLASH_START
    flat[off + bit // 8] |= 1 << (bit % 8)
    at = at if at < cc.EEPROM_SIZE else at - cc.EEPROM_SIZE + cc.FLASH_START
    flat[at:at + cc.CHANNEL_SIZE] = rec


def area(entries, version=1):
    data = b"".join(struct.pack("<HH", k, len(v)) + v for k, v in entries)
    head = b"RFKV" + bytes([version, 16]) + struct.pack("<HI", len(data), zlib.crc32(data)) + bytes(4)
    return (head + data).ljust(cc.SECTOR, b"\xff")


def tag(n, rec, kind=2, flags=0x03, check=None):
    name = bytes(rec[0:16])
    c = cc.name_check(name) if check is None else check
    return (cc.TAG_KEY + n - 1, bytes([kind, 0xFF]) + struct.pack("<H", c) + bytes([flags]))


def put_area(flat, entries, version=1):
    flat[0xE000:0xF000] = area(entries, version)


def cp_of(flat):
    return cc.Codeplug.from_flat(bytes(flat))


# ── T1: identity round trip on every golden ──

def to_flat(cp, flat):
    """The flat image with the driver's memory put back: what a save writes (phase 2 will write only changes)"""
    out = bytearray(flat)
    out[0:cc.EEPROM_SIZE] = cp.data[0:cc.EEPROM_SIZE]
    out[cc.FLASH_START:cc.FLASH_END] = cp.data[cc.EEPROM_SIZE:]
    return bytes(out)


def goldens():
    node = shutil.which("node")
    if not node:
        print("# chirpDriverTest: goldens skipped (no node)")
        return {}
    d = tempfile.mkdtemp(prefix="chirp-goldens-")
    try:
        subprocess.run([node, os.path.join(HERE, "..", "..", "site", "tests", "chirpgoldens.mjs"), d], check=True, cwd=os.path.join(HERE, "..", ".."))
        return {f[:-4]: open(os.path.join(d, f), "rb").read() for f in sorted(os.listdir(d)) if f.endswith(".bin")}
    finally:
        shutil.rmtree(d, ignore_errors=True)


def test_goldens():
    images = goldens()
    check(not images or len(images) >= 8, "all eight goldens written (%d)" % len(images))
    for name, flat in images.items():
        cp = cp_of(flat)
        check(to_flat(cp, flat) == flat, "T1 %s: identity round trip is byte-identical" % name)
        for n in range(1, cc.CHANNELS + 1):
            ch = cp.channel(n)
            reason = cp.lock_reason(n)
            if ch is None:
                check(reason is None, "T5 %s: empty channel %d is not locked" % (name, n))
                continue
            plain = ch.mode == cc.MODE_FM and cp.tag(n) is None
            check((reason is None) == plain, "T5 %s: channel %d locked iff DMR or tagged (%s)" % (name, n, reason))
        # no tag on a channel the driver leaves editable, and every tag's channel is locked
        for k, _v in cc.area_entries(cp.area()):
            if cc.TAG_KEY <= k < cc.TAG_KEY + cc.CHANNELS and cp.in_use(k - cc.TAG_KEY + 1):
                check(cp.locked(k - cc.TAG_KEY + 1), "T5 %s: tagged channel %d is locked" % (name, k - cc.TAG_KEY + 1))
        check(cp.image_reason() is None, "%s: the image reads as an open-firmware codeplug" % name)
    if "fm-dmr" in images:
        cp = cp_of(images["fm-dmr"])
        modes = {cp.channel(n).mode for n in range(1, cc.CHANNELS + 1) if cp.channel(n)}
        check(modes >= {cc.MODE_FM, cc.MODE_DMR}, "T5 fm-dmr: the golden holds FM and DMR channels")
        check(any(not cp.locked(n) for n in range(1, cc.CHANNELS + 1) if cp.channel(n)), "T5 fm-dmr: an FM channel is editable")
    if "p25" in images:
        cp = cp_of(images["p25"])
        check(any(cp.tag(n) for n in range(1, cc.CHANNELS + 1) if cp.channel(n)), "T6 p25: the golden has tags")


# ── T6: tag cases ──

def test_tags():
    flat = blank_flat()
    plain = record("Plain")
    fm_tag = record("FmTagged")			# FM base record with a live tag, flag bit 1 (the base record stands)
    dmr_stand = record("DmrStand", mode=1, rx_only=True)
    stale = record("Stale")
    unk_kind = record("UnkKind", mode=1, rx_only=True)
    unk_mode = record("UnkMode", mode=7)
    dmr = record("Dmr", mode=1)
    recs = [plain, fm_tag, dmr_stand, stale, unk_kind, unk_mode, dmr]
    for i, r in enumerate(recs, 1):
        put_channel(flat, i, r)
    put_area(flat, [tag(2, fm_tag, 2, 0x03), tag(3, dmr_stand, 4, 0x01), tag(4, stale, 2, 0x03, check=0x1234),
                    tag(5, unk_kind, 42, 0x01)])
    cp = cp_of(flat)
    check(cp.area_state() == "valid", "T6: the settings area is valid")
    check(cp.lock_reason(1) is None, "T6: a plain FM channel is editable")
    for n, what in ((2, "FM base record, live tag"), (3, "DMR receive-only stand-in"), (4, "stale tag"),
                    (5, "unknown kind"), (6, "unknown mode byte"), (7, "DMR channel")):
        check(cp.lock_reason(n) is not None, "T6: %s is locked" % what)
    check(cp.lock_reason(8) is None and cp.channel(8) is None, "T6: an empty slot is not a channel")
    check(cp.lock_reason(3) and "NXDN" in cp.lock_reason(3), "T6: the reason names the kind")


# ── T7: an unreadable settings area ──

def test_area():
    flat = blank_flat()
    put_channel(flat, 1, record("Plain"))
    put_channel(flat, 200, record("Bank2"))
    base = bytes(flat)
    for what, mutate in (("newer", lambda f: put_area(f, [], version=2)),
                         ("bad CRC", lambda f: f.__setitem__(slice(0xE00A, 0xE00B), bytes([f[0xE00A] ^ 1]))),
                         ("garbage", lambda f: f.__setitem__(slice(0xE000, 0xE004), b"JUNK")),
                         ("length past the sector", lambda f: f.__setitem__(slice(0xE006, 0xE008), struct.pack("<H", 5000)))):
        f = bytearray(base)
        put_area(f, [(1, b"x")])
        mutate(f)
        cp = cp_of(f)
        check(cp.area_state() in ("newer", "bad"), "T7 %s: the area reads as %s" % (what, cp.area_state()))
        check(cp.lock_reason(1) and cp.lock_reason(200), "T7 %s: every channel is locked" % what)
        check(cp.image_reason() is not None, "T7 %s: the whole image is read only" % what)
    f = bytearray(base)
    cp = cp_of(f)		# an erased area is valid: no tags at all
    check(cp.area_state() == "empty" and cp.lock_reason(1) is None, "T7: an erased area leaves FM channels editable")


# ── T8: foreign and old layouts, and zones ──

def test_layout_and_zones():
    flat = blank_flat()
    for i, name in enumerate(("A", "B", "C", "D"), 1):
        put_channel(flat, i, record(name, mode=1 if name == "C" else 0))
    put_area(flat, [])
    z = cc.ZONE_DATA
    flat[cc.ZONE_BITMAP] = 0x03
    flat[z:z + 16] = b"Local".ljust(16, b"\xff")
    for k, n in enumerate((1, 3, 2)):
        struct.pack_into("<H", flat, z + 16 + 2 * k, n)
    z2 = cc.ZONE_DATA + cc.ZONE_SIZE
    flat[z2:z2 + 16] = b"Mixed".ljust(16, b"\xff")
    struct.pack_into("<H", flat, z2 + 16, 3)
    cp = cp_of(flat)
    check(cp.zones() == [(0, "Local", [1, 3, 2]), (1, "Mixed", [3])], "zones: names and members in order (%r)" % cp.zones())
    check(cp.locked(3) and not cp.locked(1), "zones: the digital member of a zone is locked, not hidden")
    check(cp.image_reason() is None, "T8: the 80-channel layout is understood")
    old = bytearray(flat)
    old[cc.ZONE_LAYOUT_BYTE] = 0xFF		# the 16-channel layout's second zone name ends in 0xFF (7.2)
    cpo = cp_of(old)
    check(cpo.zones() == [] and cpo.image_reason() and cpo.lock_reason(1), "T8: the old zone layout locks the image")
    try:
        cc.Codeplug(b"\x00" * 10)
        check(False, "T8: a short image is refused")
    except cc.CrucibleError:
        pass
    try:
        cc.Codeplug.from_flat(b"\x00" * 100)
        check(False, "T8: a short flat image is refused")
    except cc.CrucibleError:
        pass


# ── the CHIRP classes, when CHIRP is there ──

def test_chirp():
    if not cc.HAVE_CHIRP:
        print("# chirpDriverTest: CHIRP classes skipped (set CHIRP_PATH or install chirp)")
        return
    from chirp import errors, memmap
    flat = blank_flat()
    plain, dmr = record("Plain"), record("Dmr", mode=1)
    put_channel(flat, 1, plain)
    put_channel(flat, 2, dmr)
    put_area(flat, [])
    flat[cc.ZONE_BITMAP] = 1
    flat[cc.ZONE_DATA:cc.ZONE_DATA + 16] = b"Z1".ljust(16, b"\xff")
    struct.pack_into("<HH", flat, cc.ZONE_DATA + 16, 1, 2)
    cls = cc.CrucibleDM32UV if hasattr(cc, "CrucibleDM32UV") else next(
        getattr(cc, n) for n in dir(cc) if n.startswith("Crucible") and isinstance(getattr(cc, n), type)
        and getattr(cc, n)._row is not None)
    radio = cls(None)
    radio._mmap = memmap.MemoryMapBytes(bytes(flat))
    radio.process_mmap()
    m1, m2 = radio.get_memory(1), radio.get_memory(2)
    check(not m1.empty and m1.mode in ("FM", "NFM") and not m1.immutable, "chirp: a plain channel is an editable FM channel")
    check(m2.mode == "DMR" and "freq" in m2.immutable and "mode" in m2.immutable, "chirp: a DMR channel is shown as immutable DMR")
    check(radio.get_memory(3).empty, "chirp: an empty slot is empty")
    for what, fn in (("set_memory", lambda: radio.set_memory(m1)), ("sync_in", radio.sync_in), ("sync_out", radio.sync_out)):
        try:
            fn()
            check(False, "chirp: %s is refused in the read-only driver" % what)
        except errors.RadioError:
            pass
    check(radio.validate_memory(m1), "chirp: validate_memory refuses every write")
    zones = radio.get_bank_model()
    mappings = zones.get_mappings()
    check(len(mappings) == 1 and [m.number for m in zones.get_mapping_memories(mappings[0])] == [1, 2],
          "chirp: the zone is a bank with its members in order")
    try:
        zones.add_memory_to_mapping(m1, mappings[0])
        check(False, "chirp: adding to a zone is refused")
    except errors.RadioError:
        pass


def test_table():
    check(cc.RADIOS and all({"board", "board_name", "model_name", "power", "ranges"} <= set(r) for r in cc.RADIOS),
          "the radio table has its fields")
    check(len({r["board_name"] for r in cc.RADIOS}) == len(cc.RADIOS), "each image has its own board name")


for t in (test_goldens, test_tags, test_area, test_layout_and_zones, test_chirp, test_table):
    t()
print("chirpDriverTest: %s" % ("FAILED (%d)" % failures if failures else "ok"))
sys.exit(1 if failures else 0)
