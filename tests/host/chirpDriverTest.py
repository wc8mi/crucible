#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The CHIRP driver, phase 1 (tools/chirp/crucible_chirp.py, docs/crucible/chirp-plan.md section 9): read only, on
files. Never a radio, never a serial port. CHIRP itself is optional: the CHIRP classes are checked when CHIRP imports
(CHIRP_PATH, or an installed chirp). Run by `make -C tests/host run-cpsclient`.

Expectations do not come from the driver. The goldens (node) carry the editor's own decode of every channel
(`<name>.json`: mode and kind), and synthetic images are written at literal addresses typed out here (SPEC_*), never
through the driver's address code. A mutation check proves it: with every flash bank moved one record, this module
must fail."""
import base64
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

os.environ["RFOUNDRY_PORT"] = os.environ["RFOUNDRY_DEBUG_PORT"] = os.environ["CRUCIBLE_DEBUG_PORT"] = "/nonexistent/no-radio"
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..", "..")
DRIVER_PATH = os.path.join(ROOT, "tools", "chirp", "crucible_chirp.py")
sys.path.insert(0, os.path.join(ROOT, "tools", "chirp"))
if os.environ.get("CHIRP_PATH"):
    sys.path.insert(0, os.environ["CHIRP_PATH"])
import crucible_chirp as cc  # noqa: E402

failures = 0
QUIET = False
TMP = tempfile.mkdtemp(prefix="chirp-test-")


def check(cond, what):
    global failures
    if not cond:
        if not QUIET:
            print("FAIL %s" % what)
        failures += 1


# ── synthetic images, at the spec's literal addresses (open-firmware-cps.md 7.2: a flat image's file offset is the
#    image address; bank 0 is in the EEPROM image, the others in the flash image 0x20000 on) ──

SIZE = 0xAEE60


def spec_bank(bank):
    """(bitmap address, first record address) of bank 0-7: 0x3780 for bank 0, flash image 0x7B1B0 + 0x1C10 a bank on"""
    bitmap = 0x3780 if bank == 0 else 0x20000 + 0x7B1B0 + (bank - 1) * 0x1C10
    return bitmap, bitmap + 16


def spec_channel(n):
    bitmap, first = spec_bank((n - 1) // 128)
    return bitmap, (n - 1) % 128, first + 56 * ((n - 1) % 128)


def blank_flat(size=SIZE):
    """An empty codeplug: erased flash, bitmaps and zone table cleared"""
    b = bytearray(b"\xff" * size)
    for bank in range(8):
        bm = spec_bank(bank)[0]
        b[bm:bm + 16] = bytes(16)
    b[0x8010:0x8030 + 68 * 0xB0] = bytes(0x8030 + 68 * 0xB0 - 0x8010)
    return b


def bcd(v, n=4):
    s = "%0*d" % (2 * n, v)
    return bytes(int(s[i:i + 2], 16) for i in range(2 * n - 2, -2, -2))


def record(name, rx=146520000, mode=0, rx_only=False, wide=True):
    r = bytearray(56)
    r[0:16] = name.encode().ljust(16, b"\xff")
    r[0x10:0x14] = bcd(rx // 10)
    r[0x14:0x18] = bcd(rx // 10)
    r[0x18] = mode
    struct.pack_into("<HH", r, 0x20, 0xFFFF, 0xFFFF)
    r[0x33] = (0x04 if rx_only else 0) | (0x02 if wide else 0)
    return bytes(r)


def put_channel(flat, n, rec, in_use=True):
    bitmap, bit, at = spec_channel(n)
    if in_use:
        flat[bitmap + bit // 8] |= 1 << (bit % 8)
    flat[at:at + 56] = rec


def area(entries, version=1, cont=bytes(4)):
    data = b"".join(struct.pack("<HH", k, len(v)) + v for k, v in entries)
    head = b"RFKV" + bytes([version, 16]) + struct.pack("<HI", len(data), zlib.crc32(data)) + cont
    return (head + data).ljust(4096, b"\xff")


def tag_key(n):
    return 0x0400 + n - 1


def tag(n, rec, kind=2, flags=0x03, check=None):
    c = cc.name_check(bytes(rec[0:16])) if check is None else check
    return (tag_key(n), bytes([kind, 0xFF]) + struct.pack("<H", c) + bytes([flags]))


def put_area(flat, entries, **kw):
    flat[0xE000:0xF000] = area(entries, **kw)


def cp_of(flat):
    return cc.Codeplug.from_flat(bytes(flat))


sys.path.insert(0, os.path.join(ROOT, "tools"))
import boards  # noqa: E402

_PROFILES = {}


def registry_label(row, level, hz):
    """The power label of a level at a transmit frequency, read from the board registry itself (not the driver's table)"""
    if row["board_name"] not in _PROFILES:
        for p in boards.load(ROOT, only=[row["board"]])[row["board"]].codeplug()["profiles"]:
            _PROFILES[p["board_name"]] = p
    p = _PROFILES[row["board_name"]]
    for b in p.get("bands") or ():
        if b["lo"] <= hz <= b["hi"]:
            return b["names"][level]
    return p["names"][level]


ROW = cc.RADIOS[0]
FIRST = ROW["board"]
_boards = [r["board"] for r in cc.RADIOS]
MULTI = next(b for b in _boards if _boards.count(b) > 1)		# a radio whose build options make two images
MULTI_ROWS = [r for r in cc.RADIOS if r["board"] == MULTI]


def find_class(model_part):
    for c in vars(cc).values():
        if isinstance(c, type) and getattr(c, "_row", None) and model_part in c.MODEL:
            return c
    raise KeyError(model_part)


# ── goldens: the editor's own decode says what is locked ──

def goldens():
    node = shutil.which("node")
    if not node:
        print("# chirpDriverTest: goldens skipped (no node)")
        return {}
    d = os.path.join(TMP, "goldens")
    subprocess.run([node, os.path.join(ROOT, "site", "tests", "chirpgoldens.mjs"), d], check=True, cwd=ROOT)
    out = {}
    for f in sorted(os.listdir(d)):
        if f.endswith(".bin"):
            out[f[:-4]] = (open(os.path.join(d, f), "rb").read(), json.load(open(os.path.join(d, f[:-4] + ".json"))))
    return out


def editor_locked(c):
    return c["mode"] == "dmr" or c["kind"] != 0 or c["opaque"]


def test_goldens():
    images = goldens()
    check(not images or len(images) >= 9, "all goldens written (%d)" % len(images))
    for name, (flat, channels) in images.items():
        cp = cp_of(flat)
        listed = {c["number"]: c for c in channels}
        for n in range(1, cc.CHANNELS + 1):
            c = listed.get(n)
            if c is None:
                check(not cp.occupied(n) and cp.lock_reason(n) is None, "%s: slot %d is empty" % (name, n))
                continue
            check(cp.occupied(n), "%s: channel %d (%s) is found" % (name, n, c["name"]))
            check(cp.channel(n).name == c["name"], "%s: channel %d name %r is the editor's %r" % (
                name, n, cp.channel(n).name, c["name"]))
            if cp.area_state() != "empty":
                check(cp.locked(n) == editor_locked(c), "%s: channel %d (%s) locked=%s, the editor's model says %s" % (
                    name, n, c["name"], cp.locked(n), editor_locked(c)))
        if cp.area_state() == "empty":
            # an erased settings area is unknown: nothing is editable, whatever the editor says of the tags
            check(all(cp.locked(n) for n in listed), "%s: an erased area locks every channel" % name)
            check(cp.image_reason() is not None, "%s: ...and the image" % name)
        check(cp.layout_reason() is None, "%s: reads as an open-firmware codeplug (%s)" % (name, cp.layout_reason()))
        # the same image with a valid, empty settings area: the editor's model says what is locked
        with_area = bytearray(flat)
        if cp.area_state() == "empty":
            put_area(with_area, [])
        cpa = cp_of(with_area)
        for n, c in listed.items():
            check(cpa.locked(n) == editor_locked(c), "%s: channel %d (%s) locked=%s, the editor's model says %s" % (
                name, n, c["name"], cpa.locked(n), editor_locked(c)))
        # the importer keeps every byte
        img, _ = cc.make_img(flat, FIRST)
        check(img[:len(flat)] == bytes(flat) and len(img) > len(flat), "T1 %s: the .img holds every source byte" % name)
    if "fm-dmr" in images:
        flat, channels = images["fm-dmr"]
        flat = bytearray(flat)
        put_area(flat, [])
        cp = cp_of(flat)
        check(any(not cp.locked(c["number"]) for c in channels), "T5 fm-dmr: an FM channel is editable")
        check(any(cp.locked(c["number"]) for c in channels), "T5 fm-dmr: a DMR channel is locked")
    if "other" in images:
        cp = cp_of(images["other"][0])
        check(cp.tag(2) is not None and "another editor" in cp.tag_text(cp.tag(2)), "T6 other: kind 6 is another editor's")
        check(cp.lock_reason(2) is not None and "another editor" in cp.lock_reason(2), "T6 other: kind 6 is another editor's")


def test_banks():
    """The editor's own channels at each bank edge are found, and a driver with moved addresses fails"""
    images = goldens()
    if "banks" not in images:
        return
    flat, channels = images["banks"]
    flat = bytearray(flat)
    if cp_of(flat).area_state() == "empty":
        put_area(flat, [])
    cp = cp_of(flat)
    for c in channels:
        n = c["number"]
        check(cp.channel(n) is not None and cp.channel(n).name == c["name"],
              "banks: channel %d is at the editor's address (%r)" % (n, cp.channel(n) and cp.channel(n).name))
        check(cp.locked(n) == editor_locked(c), "banks: channel %d lock matches the editor" % n)
    check(not cp.occupied(131) and not cp.occupied(2), "banks: neighbors stay empty")


def literal_boundaries():
    """Channels at the literal addresses of the bank edges, found by the driver (used by the mutation check)"""
    flat = blank_flat()
    nums = (1, 128, 129, 256, 257, 384, 385, 896, 897, 1023, 1024)
    for n in nums:
        put_channel(flat, n, record("L%d" % n))
    put_area(flat, [])
    cp = cp_of(flat)
    for n in nums:
        check(cp.channel(n) is not None and cp.channel(n).name == "L%d" % n and cp.lock_reason(n) is None,
              "literal: channel %d is read from its spec address" % n)
    check(sum(1 for n in range(1, 1025) if cp.occupied(n)) == len(nums), "literal: no other slot reads as in use")


def test_mutation():
    global failures, QUIET
    before = failures
    literal_boundaries()
    check(failures == before, "mutation: the check passes on the real driver")
    saved = cc.BANK1_BITMAP
    cc.BANK1_BITMAP = saved + cc.CHANNEL_SIZE		# every flash bank moved one record
    failures_before = failures
    QUIET = True
    try:
        literal_boundaries()
        caught = failures > failures_before
    finally:
        cc.BANK1_BITMAP = saved
        failures = failures_before
        QUIET = False
    check(caught, "mutation: a driver with the flash banks moved one record fails the literal check")


# ── blocker: a digital slot is never an editable FM channel ──

def test_settings_trust():
    flat = blank_flat()
    p25, plain = record("P25Ch", mode=1, rx_only=True), record("Plain")
    put_channel(flat, 1, plain)
    put_channel(flat, 2, p25)
    # the qdmr region leaves the settings sector out: it reads erased, and the P25 tag is missing
    cp = cp_of(flat)
    check(cp.area_state() == "empty", "trust: the omitted sector reads erased")
    check(cp.lock_reason(1) is not None and cp.lock_reason(2) is not None,
          "trust: with the sector missing, no occupied channel is editable")
    check(cp.image_reason() is not None, "trust: the image is read only")
    # nothing in the file can say otherwise: the importer has no flag, and a footer value changes nothing
    check(run_importer("--make-img", "--radio", FIRST, "--settings-read", "a", "b").returncode != 0,
          "trust: there is no --settings-read flag")
    # a continuation sector: tags may sit beyond the one read
    for cont in (b"\x00\xf0\x00\x00", b"\x01\x00\x00\x00"):
        f = bytearray(flat)
        put_area(f, [], cont=cont)
        c = cp_of(f)
        check(c.area_state() == "continued" and c.lock_reason(1) and c.image_reason(),
              "trust: a continued settings area locks every channel (%s)" % c.area_state())
    # a retained tag on a slot whose in-use bit is clear: still a digital channel
    f = bytearray(flat)
    rec = record("Gone", mode=1, rx_only=True)
    put_channel(f, 5, rec, in_use=False)
    put_area(f, [tag(5, rec, 2)])
    c = cp_of(f)
    check(c.occupied(5) and c.lock_reason(5) is not None, "trust: a tag on a clear in-use bit still locks the slot")
    check(not c.occupied(6), "trust: a slot with neither is empty")
    # a tag key whose value is empty is still a tag
    f = bytearray(flat)
    put_area(f, [(tag_key(1), b"")])
    c = cp_of(f)
    check(c.lock_reason(1) is not None, "trust: a zero-length tag value locks the channel (%r)" % c.lock_reason(1))


# ── T6 tag cases and T7 area states ──

def test_tags():
    flat = blank_flat()
    plain, fm_tag = record("Plain"), record("FmTagged")
    dmr_stand, stale = record("DmrStand", mode=1, rx_only=True), record("Stale")
    unk_kind, unk_mode, dmr = record("UnkKind", mode=1, rx_only=True), record("UnkMode", mode=7), record("Dmr", mode=1)
    dstar = record("Dstar", mode=1, rx_only=True)
    for i, r in enumerate([plain, fm_tag, dmr_stand, stale, unk_kind, unk_mode, dmr, dstar], 1):
        put_channel(flat, i, r)
    put_area(flat, [tag(2, fm_tag, 2, 0x03), tag(3, dmr_stand, 4, 0x01), tag(4, stale, 2, 0x03, check=0x1234),
                    tag(5, unk_kind, 42, 0x01), tag(8, dstar, 9, 0x01)])
    cp = cp_of(flat)
    check(cp.area_state() == "valid", "T6: the settings area is valid")
    check(cp.lock_reason(1) is None, "T6: a plain FM channel is editable")
    for n, what in ((2, "FM base record, live tag"), (3, "DMR receive-only stand-in"), (4, "stale tag"),
                    (5, "unknown kind"), (6, "unknown mode byte"), (7, "DMR channel"), (8, "D-STAR")):
        check(cp.lock_reason(n) is not None, "T6: %s is locked" % what)
    check(cp.lock_reason(9) is None and cp.channel(9) is None, "T6: an empty slot is not a channel")
    check("NXDN" in cp.lock_reason(3), "T6: the reason names the kind")
    check(cp.lock_reason(8) == "D-STAR", "T6: kind 9 is D-STAR, not another editor's (%r)" % cp.lock_reason(8))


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
        check(all(len(cp.lock_reason(n)) <= 80 for n in (1, 200)), "T7 %s: the reason fits CHIRP's 80 characters" % what)
    check(cp_of(base).lock_reason(1) is not None, "T7: an erased area locks FM channels")
    f = bytearray(base)
    put_area(f, [])
    check(cp_of(f).lock_reason(1) is None, "T7: a valid, empty area leaves FM channels editable")


# ── layout evidence ──

def test_layout():
    flat = blank_flat()
    put_channel(flat, 1, record("Plain"))
    put_area(flat, [])
    check(cp_of(flat).image_reason() is None, "layout: one good channel reads as ours")
    # one plausible FM record and three RX group lists with impossible counts (the review's case): 1 good, 3 bad
    bad = bytearray(flat)
    for k in range(3):
        bad[0x20000 + 0x8D620 + k] = 40
    c = cp_of(bad)
    check(c.evidence() == (1, 3) and c.image_reason() and c.lock_reason(1),
          "layout: bad records outweigh good ones: %r" % (c.evidence(),))
    edge = bytearray(flat)			# 4 good, 1 bad: kept (bad*4 > good is false); 3 good, 1 bad: foreign
    for n in (2, 3, 4):
        put_channel(edge, n, record("G%d" % n))
    edge[0x20000 + 0x8D620] = 40
    check(cp_of(edge).evidence() == (4, 1) and cp_of(edge).image_reason() is None, "layout: four good to one bad is ours")
    edge[0x20000 + 0x8D620 + 1] = 0xFF			# erased counts are skipped, not bad
    put_channel(edge, 4, record("G4").replace(b"G4", b"\x01\x02"))
    check(cp_of(edge).evidence() == (3, 2) and cp_of(edge).image_reason(), "layout: bad frequency or name counts against the image")
    # a bad frequency (invalid BCD) in an in-use record counts as bad
    f = bytearray(blank_flat())
    for n in (1, 2, 3, 4):
        put_channel(f, n, record("C%d" % n))
    put_area(f, [])
    put_channel(f, 5, b"\xAB" * 56)
    check(cp_of(f).evidence() == (4, 1), "layout: a record of invalid BCD is bad (%r)" % (cp_of(f).evidence(),))
    # the old 16-channel zone layout, with a zone in use
    old = bytearray(flat)
    old[0x8010] = 1
    old[0x8030:0x8030 + 16] = b"Zone".ljust(16, b"\xff")
    old[0x806F] = 0xFF
    co = cp_of(old)
    check(co.zones() == [] and co.image_reason(), "layout: the 16-channel zone layout locks the image")
    # file sizes: exactly 0xAEE60, or 0x120000 and more; the old compact size and anything between are refused
    for size, ok in ((0xAEE60, True), (0x120000, True), (0x130000, True), (147040, False), (0xAEE60 - 1, False),
                     (0xAEE60 + 1, False), (0x11FFFF, False), (0, False)):
        try:
            cc.Codeplug.from_flat(b"\xff" * size)
            got = True
        except cc.CrucibleError:
            got = False
        check(got == ok, "size: %#x bytes %s" % (size, "accepted" if ok else "refused"))


# ── zones and malformed records ──

def zone_image():
    flat = blank_flat()
    for i, name in enumerate(("A", "B", "C", "D"), 1):
        put_channel(flat, i, record(name, mode=1 if name == "C" else 0))
    put_area(flat, [])
    z = 0x8030
    flat[0x8010] = 0x03
    flat[z:z + 16] = b"Local".ljust(16, b"\xff")
    for k, n in enumerate((1, 3, 2)):
        struct.pack_into("<H", flat, z + 16 + 2 * k, n)
    z2 = z + 0xB0
    flat[z2:z2 + 16] = b"Mixed".ljust(16, b"\xff")
    struct.pack_into("<H", flat, z2 + 16, 3)
    return flat


def test_zones():
    flat = zone_image()
    cp = cp_of(flat)
    check(cp.zones() == [(0, "Local", [1, 3, 2]), (1, "Mixed", [3])], "zones: names and members in order (%r)" % cp.zones())
    check(cp.locked(3) and not cp.locked(1), "zones: the digital member of a zone is locked, not hidden")
    # the radio skips 0xFFFF, a number past 1024 and a channel not in use, and stops at 0
    odd = bytearray(flat)
    for k, n in enumerate((1, 0xFFFF, 1025, 2, 9, 3, 0, 4)):
        struct.pack_into("<H", odd, 0x8030 + 16 + 2 * k, n)
    check(cp_of(odd).zone_members(0) == [1, 2, 3], "zones: invalid references are skipped, 0 ends the list (%r)" % cp_of(odd).zone_members(0))


# ── the importer and the file entry point ──

def run_importer(*args):
    return subprocess.run([sys.executable, "-B", DRIVER_PATH, *args], capture_output=True, text=True,
                          env=dict(os.environ, PYTHONDONTWRITEBYTECODE="1"))


def test_importer():
    flat = zone_image()
    src = os.path.join(TMP, "in.bin")
    open(src, "wb").write(bytes(flat))
    dst = os.path.join(TMP, "out.img")
    r = run_importer("--make-img", "--radio", FIRST, src, dst)
    check(r.returncode == 0 and "4 channels" in r.stdout, "importer: writes an image and says what it holds (%r %r)" % (r.stdout, r.stderr))
    raw = open(dst, "rb").read()
    check(raw[:cc.MEMSIZE] == bytes(flat) and raw[cc.MEMSIZE:].startswith(cc.MAGIC), "importer: image bytes, then the CHIRP footer")
    meta = json.loads(base64.b64decode(raw[cc.MEMSIZE + len(cc.MAGIC):]))
    check(meta["vendor"] == "Crucible" and meta["rclass"].startswith("Crucible") and set(meta) == {"rclass", "vendor", "model", "variant"},
          "importer: the footer names the driver and nothing else")
    r = run_importer("--make-img", "--radio", MULTI, src, dst + "2")
    check(r.returncode != 0 and "several" in r.stdout and cc.row_model(MULTI_ROWS[0]) in r.stdout and cc.row_model(MULTI_ROWS[1]) in r.stdout, "importer: an ambiguous radio is refused with the choices (%r)" % r.stdout)
    r = run_importer("--make-img", "--radio", "nosuch", src, dst + "3")
    check(r.returncode != 0 and not os.path.exists(dst + "3"), "importer: an unknown radio is refused")
    small = os.path.join(TMP, "small.bin")
    open(small, "wb").write(b"\xff" * 147040)
    r = run_importer("--make-img", "--radio", FIRST, small, dst + "4")
    check(r.returncode != 0 and not os.path.exists(dst + "4"), "importer: a compact-size file is refused")
    # without the statement the erased settings area locks everything
    erased = bytearray(flat)
    erased[0xE000:0xF000] = b"\xff" * 4096
    open(src + "2", "wb").write(bytes(erased))
    r = run_importer("--make-img", "--radio", FIRST, src + "2", dst + "5")
    check(r.returncode == 0 and "layout ok" not in r.stdout and "erased or missing" in r.stdout, "importer: an image with no settings area says its settings are unknown (%r)" % r.stdout)
    if not cc.HAVE_CHIRP:
        return
    from chirp import directory, errors
    radio = directory.get_radio_by_image(dst)
    check(isinstance(radio, cc.CrucibleRadio) and radio.MODEL == cc.row_model(ROW), "file: File > Open finds the driver (%r)" % radio)
    m1, m3 = radio.get_memory(1), radio.get_memory(3)
    check(m1.mode in ("FM", "NFM") and not m1.immutable, "file: a plain channel opens editable")
    check(m3.mode == "DMR" and "freq" in m3.immutable, "file: a DMR channel opens immutable DMR")
    # File > Save As: the same image back, footer included
    out2 = os.path.join(TMP, "again.img")
    radio.save(out2)
    again = open(out2, "rb").read()
    check(again[:cc.MEMSIZE] == raw[:cc.MEMSIZE], "file: Save As keeps the image bytes")
    r2 = directory.get_radio_by_image(out2)
    check(not r2.get_memory(3).empty and r2.get_memory(1).mode in ("FM", "NFM"), "file: the saved copy reopens")
    # the unstated image: the same plain channel is locked
    r5 = directory.get_radio_by_image(dst + "5")
    check(r5.get_memory(1).mode == "DMR" and "freq" in r5.get_memory(1).immutable,
          "file: a plain channel of an image with no settings area shows as locked")
    # a file of the wrong size gives a RadioError, not a traceback
    bad = os.path.join(TMP, "bad.img")
    open(bad, "wb").write(b"\xff" * 1000 + raw[cc.MEMSIZE:])
    try:
        directory.get_radio_by_image(bad)
        check(False, "file: a short image is refused")
    except errors.RadioError:
        pass


# ── the CHIRP classes ──

def test_chirp():
    if not cc.HAVE_CHIRP:
        print("# chirpDriverTest: CHIRP classes skipped (set CHIRP_PATH or install chirp)")
        return
    from chirp import chirp_common, errors, memmap
    classes = [c for c in vars(cc).values() if isinstance(c, type) and issubclass(c, cc.CrucibleRadio)
               and c._row is not None]
    check(len(classes) == len(cc.RADIOS), "chirp: one class for each table row (%d)" % len(classes))
    for cls in classes:
        # CHIRP's Download and Upload dialogs list CloneModeRadio and LiveRadio classes only (wxui/clone.py)
        check(not issubclass(cls, (chirp_common.CloneModeRadio, chirp_common.LiveRadio)),
              "serial: %s is not offered by Download or Upload" % cls.__name__)
        check(issubclass(cls, chirp_common.FileBackedRadio), "serial: %s opens files" % cls.__name__)
        check(not hasattr(cls, "sync_in") and not hasattr(cls, "sync_out"),
              "serial: %s has no clone methods" % cls.__name__)

    class Pipe:
        """A serial port that fails the test on any use"""
        touched = []

        def __getattr__(self, name):
            Pipe.touched.append(name)
            raise AssertionError("serial port used: %s" % name)

    cls = find_class(cc.row_model(ROW))
    try:
        cls(Pipe())
        check(False, "serial: a pipe is refused")
    except errors.RadioError:
        pass
    check(not Pipe.touched, "serial: no port was read, written or configured (%r)" % Pipe.touched)

    flat = zone_image()
    radio = cls(memmap.MemoryMapBytes(bytes(flat)))
    m1, m2 = radio.get_memory(1), radio.get_memory(3)
    check(not m1.empty and m1.mode in ("FM", "NFM") and not m1.immutable, "chirp: a plain channel is an editable FM channel")
    check(m2.mode == "DMR" and "freq" in m2.immutable and "mode" in m2.immutable, "chirp: a DMR channel is shown as immutable DMR")
    check(radio.get_memory(9).empty, "chirp: an empty slot is empty")
    try:
        radio.set_memory(m1)
        check(False, "chirp: set_memory is refused")
    except errors.RadioError:
        pass
    check(radio.validate_memory(m1), "chirp: validate_memory refuses every write")
    zones = radio.get_bank_model()
    mappings = zones.get_mappings()
    check(len(mappings) == 2 and [m.number for m in zones.get_mapping_memories(mappings[0])] == [1, 3, 2],
          "chirp: the zone is a bank with its members in order")
    try:
        zones.add_memory_to_mapping(m1, mappings[0])
        check(False, "chirp: adding to a zone is refused")
    except errors.RadioError:
        pass

    # a digital slot never shows as editable FM, whatever is missing
    f = bytearray(blank_flat())
    put_channel(f, 1, record("P25Ch", mode=1, rx_only=True))
    put_channel(f, 2, record("FmLooks"))
    put_channel(f, 3, record("Gone", mode=1, rx_only=True), in_use=False)
    put_area(f, [tag(3, record("Gone", mode=1, rx_only=True), 2)])
    for what, area_bytes in (("omitted settings sector", None), ("continued area", area([], cont=b"\x00\xf0\x00\x00"))):
        g = bytearray(f)
        if area_bytes is None:
            g[0xE000:0xF000] = b"\xff" * 4096
        else:
            g[0xE000:0xF000] = area_bytes
        rd = cls(memmap.MemoryMapBytes(bytes(g)))
        for n in (1, 2):
            mem = rd.get_memory(n)
            check(mem.mode == "DMR" and "freq" in mem.immutable and "mode" in mem.immutable and not mem.empty,
                  "chirp: %s: channel %d is locked, not editable FM" % (what, n))
    rd = cls(memmap.MemoryMapBytes(bytes(f)))
    mem = rd.get_memory(3)
    check(not mem.empty and mem.mode == "DMR" and "freq" in mem.immutable, "chirp: a tag on a clear in-use bit is a locked placeholder")
    check(len(mem.extra["crucible_mode"].value.get_value()) <= 80, "chirp: the reason fits the field")
    # malformed: a zero-length tag, invalid BCD in a DMR channel, a zone naming channel 1025 and 0xFFFF
    h = bytearray(blank_flat())
    put_channel(h, 1, record("ZeroTag"))
    put_channel(h, 2, b"\xAB" * 16 + b"\xAB" * 8 + bytes([1]) + b"\x00" * 31)		# invalid BCD, mode 1
    put_area(h, [(tag_key(1), b"")])
    h[0x8010] = 1
    h[0x8030:0x8030 + 16] = b"Odd".ljust(16, b"\xff")
    for k, n in enumerate((1025, 0xFFFF, 1, 2)):
        struct.pack_into("<H", h, 0x8030 + 16 + 2 * k, n)
    rm = cls(memmap.MemoryMapBytes(bytes(h)))
    for n in (1, 2):
        mem = rm.get_memory(n)
        check(not mem.empty and mem.mode == "DMR" and "freq" in mem.immutable, "chirp: malformed channel %d is a locked placeholder" % n)
        check(rm.get_raw_memory(n), "chirp: its raw bytes are kept")
    zm = rm.get_bank_model()
    check([m.number for m in zm.get_mapping_memories(zm.get_mappings()[0])] == [1, 2],
          "chirp: out-of-range zone members are skipped, the valid ones listed")

    # power: the firmware's level rule (hal/board.h board_power_level) and the board's own bytes, for every row
    seen_bytes = False
    for row in cc.RADIOS:
        klass = find_class(cc.row_model(row))
        count, pb = len(row["power"]), row["power_bytes"]
        for byte in range(1, 11):
            if pb:
                want = max(l for l in range(count) if l == 0 or pb[l] <= byte)
                seen_bytes = seen_bytes or want != ((min(byte - 1, 9)) * (count - 1) + 4) // 9
            elif count >= 7:
                skip = max(9 - count, 0)
                want = min(max(byte - 1 - skip, 0), count - 1)
            else:
                want = (min(byte - 1, 9) * (count - 1) + 4) // 9
            r = bytearray(blank_flat())
            rec = bytearray(record("Pwr"))
            rec[0x19] = byte
            put_channel(r, 1, bytes(rec))
            put_area(r, [])
            rd = klass(memmap.MemoryMapBytes(bytes(r)))
            label = registry_label(row, want, 146520000)
            check(str(rd.get_memory(1).power) == label,
                  "power: %s byte %d shows %s, got %s" % (klass.MODEL, byte, label, rd.get_memory(1).power))
    check(seen_bytes, "power: a board's own bytes decide a level the spread rule would get wrong")


def test_table():
    check(cc.RADIOS and all({"board", "board_name", "model_name", "power", "power_bytes", "ranges"} <= set(r) for r in cc.RADIOS),
          "the radio table has its fields")
    check(len({r["board_name"] for r in cc.RADIOS}) == len(cc.RADIOS), "each image has its own board name")
    check(any(r["power_bytes"] for r in cc.RADIOS), "a radio with its own power bytes carries them")
    check(cc.power_level(4, 5, [1, 5, 6, 8, 10]) == 0 and cc.power_level(4, 5) == 1, "power: bytes beat the spread rule")
    check(cc.power_level(9, 8) == 7 and cc.power_level(1, 8) == 0 and cc.power_level(200, 8) == 7, "power: the direct rule, clamped")


# ── round 2: the invariant. A channel not positively proven plain analog FM is locked, and none of its bytes change ──

def oracle_area_trusted(flat):
    """An independent reading of the settings area: (trusted, {tag keys}) by the spec's own rules. Trusted only when the
    sector is a complete valid RFKV area with no continuation"""
    b = bytes(flat[0xE000:0xF000])
    if len(b) != 4096 or b[:4] != b"RFKV" or b[4] != 1 or b[12:16] != bytes(4):
        return False, set()
    hdr, n = b[5], b[6] | (b[7] << 8)
    crc = struct.unpack_from("<I", b, 8)[0]
    if hdr < 16 or hdr + n > 4096 or zlib.crc32(b[hdr:hdr + n]) != crc:
        return False, set()
    keys, at = set(), hdr
    while at < hdr + n:
        if hdr + n - at < 4:
            return False, set()
        key, ln = struct.unpack_from("<HH", b, at)
        if at + 4 + ln > hdr + n:
            return False, set()
        keys.add(key)
        at += 4 + ln
    return True, keys


def oracle_state(flat, n):
    """"empty", "plain" or "unproven" for channel n, from literal addresses and the oracle's own area reading. "plain"
    needs every proof; "unproven" is anything occupied that lacks one"""
    bitmap, bit, at = spec_channel(n)
    used = bool(flat[bitmap + bit // 8] & (1 << (bit % 8)))
    rec = bytes(flat[at:at + 56])
    trusted, keys = oracle_area_trusted(flat)
    tagged = (0x0400 + n - 1) in keys
    if not tagged and not trusted:
        # the tags are hidden: any slot with a live record may be digital
        return "unproven" if used and rec != b"\xff" * 56 else "empty"
    if tagged:
        return "unproven"
    if not used or rec == b"\xff" * 56:
        return "empty"
    rx, tx = bcd_value(rec[0x10:0x14]), bcd_value(rec[0x14:0x18])
    if rec[0x18] != 0 or not rx or not tx:
        return "unproven"
    return "plain"


def bcd_value(b):
    v = 0
    for byte in reversed(bytes(b)):
        if byte >> 4 > 9 or byte & 15 > 9:
            return None
        v = v * 100 + (byte >> 4) * 10 + (byte & 15)
    return v


def fuzz_base():
    """A codeplug with plain FM, FM-base P25, DMR, DMR stand-in and clear-bit tagged channels, across every bank"""
    f = blank_flat()
    entries = []
    for i, n in enumerate((1, 2, 3, 4, 5, 127, 128, 129, 130, 256, 257, 400, 896, 897, 1023, 1024)):
        kind = i % 5
        if kind == 0:
            put_channel(f, n, record("Fm%d" % n))
        elif kind == 1:		# FM base record under a P25 tag
            rec = record("P25_%d" % n)
            put_channel(f, n, rec)
            entries.append(tag(n, rec, 2, 0x03))
        elif kind == 2:
            put_channel(f, n, record("Dmr%d" % n, mode=1))
        elif kind == 3:
            rec = record("Ysf%d" % n, mode=1, rx_only=True)
            put_channel(f, n, rec)
            entries.append(tag(n, rec, 103, 0x01))
        else:		# tagged, in-use bit clear
            rec = record("Gone%d" % n, mode=1, rx_only=True)
            put_channel(f, n, rec, in_use=False)
            entries.append(tag(n, rec, 4, 0x01))
    put_area(f, entries)
    f[0x8010] = 1
    f[0x8030:0x8040] = b"Zone".ljust(16, b"\xff")
    struct.pack_into("<HH", f, 0x8040, 1, 2)
    return f


FUZZ_SLOTS = (1, 2, 3, 4, 5, 6, 127, 128, 129, 130, 131, 256, 257, 400, 896, 897, 1023, 1024)


def fuzz_mutate(rnd, base):
    f = bytearray(base)
    how = rnd.randrange(10)
    if how == 0:
        f[0xE000:0xF000] = b"\xff" * 4096			# the settings sector missing (qdmr region)
    elif how == 1:
        f[0xE000 + rnd.randrange(4096)] ^= 1 << rnd.randrange(8)	# a bit flip in the area
    elif how == 2:
        f[0xE00C:0xE010] = bytes(rnd.randrange(1, 256) if i == rnd.randrange(4) else 0 for i in range(4))   # a continuation
    elif how == 3:
        keep = [e for e in (tag(n, bytes(f[spec_channel(n)[2]:spec_channel(n)[2] + 56]), 2, 0x03) for n in (2, 129))
                if rnd.random() < 0.5]
        put_area(f, keep)		# tags removed or replaced by a smaller valid set
    elif how == 4:
        for _ in range(rnd.randrange(1, 40)):
            f[rnd.randrange(0, 0xAEE60)] = rnd.randrange(256)	# scattered garbage
    elif how == 5:
        n = rnd.choice(FUZZ_SLOTS)
        at = spec_channel(n)[2]
        f[at + 0x18] = rnd.choice((0, 1, 2, 7, 0xFF))		# a mode byte
    elif how == 6:
        a = rnd.randrange(0, 0xAEE60 - 4096)
        f[a:a + 2048] = b"\xff" * 2048				# a partial image: a block erased
    elif how == 7:
        f.extend(bytes(rnd.randrange(256) for _ in range(rnd.choice((0, 7, 1000)))))		# trailing bytes
    elif how == 8:
        at = spec_channel(rnd.choice(FUZZ_SLOTS))[2]
        f[at + 0x10:at + 0x18] = bytes(rnd.randrange(256) for _ in range(8))			# frequencies
    return bytes(f)


def test_fuzz():
    import random
    base = bytes(fuzz_base())
    rnd = random.Random(int(os.environ.get("CHIRP_FUZZ_SEED", "597")))
    rounds = int(os.environ.get("CHIRP_FUZZ_N", "200"))
    chirp = cc.HAVE_CHIRP
    if chirp:
        from chirp import errors, memmap
        cls = find_class(cc.row_model(ROW))
    seen = {"plain": 0, "unproven": 0, "refused": 0}
    for it in range(rounds):
        img = fuzz_mutate(rnd, base)
        try:
            cp = cc.Codeplug.from_flat(img)
        except cc.CrucibleError:
            seen["refused"] += 1
            check(len(img) != cc.MEMSIZE and len(img) < cc.SPAN, "fuzz %d: only an unsupported size is refused (%d)" % (it, len(img)))
            continue
        for n in FUZZ_SLOTS:
            st = oracle_state(img, n)
            if st == "empty":
                check(not cp.locked(n) or cp.occupied(n), "fuzz %d: empty slot %d" % (it, n))
                continue
            if st == "unproven":
                seen["unproven"] += 1
                check(cp.occupied(n) and cp.locked(n), "fuzz %d: channel %d is not proven plain FM, so it is locked" % (it, n))
            else:
                seen["plain"] += 1
        if not chirp:
            continue
        radio = cls(memmap.MemoryMapBytes(img))
        for n in FUZZ_SLOTS:
            if oracle_state(img, n) != "unproven":
                continue
            m = radio.get_memory(n)
            check(not m.empty and m.mode == "DMR" and "mode" in m.immutable and "freq" in m.immutable,
                  "fuzz %d: CHIRP shows channel %d as immutable DMR" % (it, n))
            try:
                radio.set_memory(m)
                check(False, "fuzz %d: set_memory of channel %d refused" % (it, n))
            except errors.RadioError:
                pass
        # the public map is a copy: a change to it reaches no saved file
        mp = radio.get_mmap()
        for n in FUZZ_SLOTS:
            mp[spec_channel(n)[2] + 0x18] = 0
        out = os.path.join(TMP, "fuzz.img")
        radio.save(out)
        saved = open(out, "rb").read()
        check(saved[:len(img)] == img, "fuzz %d: Save As writes every byte as it was read" % it)
        check(saved[len(img):].startswith(cc.MAGIC), "fuzz %d: and the footer" % it)
    check(seen["unproven"] > 200 and seen["plain"] > 20 and seen["refused"] > 0,
          "fuzz: the mutations reach every state (%r)" % seen)


def test_blockers():
    base = bytes(fuzz_base())
    # 1: an FM-base P25 channel in an image whose settings sector is missing, through the importer and File > Open; a
    # hand-made footer value (true, "false", 1) authorizes nothing
    partial = bytearray(base)
    partial[0xE000:0xF000] = b"\xff" * 4096
    src = os.path.join(TMP, "partial.bin")
    open(src, "wb").write(bytes(partial))
    dst = os.path.join(TMP, "partial.img")
    r = run_importer("--make-img", "--radio", FIRST, src, dst)
    check(r.returncode == 0 and "settings area" in r.stdout and "layout ok" not in r.stdout, "B1: the importer reports the missing area (%r)" % r.stdout)
    r = run_importer("--make-img", "--radio", FIRST, "--settings-read", src, dst + "x")
    check(r.returncode != 0 and not os.path.exists(dst + "x"), "B1: --settings-read is gone")
    if cc.HAVE_CHIRP:
        from chirp import directory
        raw = open(dst, "rb").read()
        for forged in (True, "false", 1, "true"):
            meta = {"rclass": cc.class_name(ROW), "vendor": "Crucible", "model": cc.row_model(ROW), "variant": "",
                    "crucible_settings_read": forged}
            fp = os.path.join(TMP, "forged.img")
            open(fp, "wb").write(raw[:raw.index(cc.MAGIC)] + cc.MAGIC + base64.b64encode(json.dumps(meta).encode()))
            rd = directory.get_radio_by_image(fp)
            for n in (1, 2, 3):
                m = rd.get_memory(n)
                check(m.mode == "DMR" and "mode" in m.immutable, "B1: footer value %r authorizes nothing (channel %d)" % (forged, n))
        # 2: a change made through the public map reaches no saved file
        good = os.path.join(TMP, "good.img")
        open(good, "wb").write(cc.make_img(base, FIRST)[0])
        rd = directory.get_radio_by_image(good)
        mp = rd.get_mmap()
        mp[spec_channel(3)[2] + 0x18] = 0
        out = os.path.join(TMP, "saved.img")
        rd.save(out)
        again = directory.get_radio_by_image(out)
        check(open(out, "rb").read()[:len(base)] == base, "B2: Save As writes the bytes read, not the public map")
        check(again.get_memory(3).mode == "DMR" and "mode" in again.get_memory(3).immutable, "B2: the DMR channel is still DMR after Save As")
        check(rd.get_mmap().get_packed() == base, "B2: the public map is a fresh copy each time")
    # 3: the editor's layout check agrees
    cases = {}
    one = blank_flat()			# the review's case: one good record
    put_channel(one, 1, record("Plain"))
    put_area(one, [])
    bad_name = bytearray(one)
    bad_name[0xE0:0xE8] = b"\x01\x02\x03\x04\x05\x06\x07\x08"		# a malformed general-settings name
    cases["badname"] = bytes(bad_name)
    stock = bytearray(base)
    stock[0x2084:0x2087] = bytes([0x39, 0x30, 0x00])		# a stock DMR ID beside none of ours
    cases["stock"] = bytes(stock)
    contacts = bytearray(base)
    for k in range(40):
        at = 0xA7620 + 24 * k
        contacts[at:at + 16] = bytes([1, 2, 3, 4]) + bytes(12)
        contacts[at + 0x10:at + 0x14] = bytes([0x12, 0x34, 0x56, 0x78])
        contacts[at + 0x14] = 0
    cases["contacts"] = bytes(contacts)
    cases["good"] = base
    cases["one"] = bytes(one)
    if shutil.which("node"):
        paths = {}
        for name, data in cases.items():
            paths[name] = os.path.join(TMP, "case-%s.bin" % name)
            open(paths[name], "wb").write(data)
        out = json.loads(subprocess.run(["node", os.path.join(ROOT, "site", "tests", "chirpclassify.mjs"), *paths.values()],
                                        capture_output=True, text=True, check=True, cwd=ROOT).stdout)
        for name, data in cases.items():
            editor = out[paths[name]]["layout"]
            cp = cp_of(data)
            if name == "stock":
                continue		# the editor falls back to "ours" without stock evidence; the driver stays locked
            if editor != "openfw":
                check(cp.layout_reason() is not None and cp.locked(1),
                      "B3 %s: the editor says %s, so the driver locks every channel (%r)" % (name, editor, cp.layout_reason()))
            else:
                check(cp.layout_reason() is None, "B3 %s: the editor says openfw, the driver agrees (%r)" % (name, cp.layout_reason()))
        check(out[paths["badname"]]["layout"] != "openfw", "B3: the oracle really calls the malformed-name image not ours")
    # 4: every byte of a 0x120000 image survives, and the output never replaces the input
    big = bytearray(base) + bytes([0xFF]) * (0x120000 - len(base))
    big[0x110000:0x110004] = b"\x5a\xa5\x5a\xa5"
    bsrc = os.path.join(TMP, "big.bin")
    open(bsrc, "wb").write(bytes(big))
    bdst = os.path.join(TMP, "big.img")
    r = run_importer("--make-img", "--radio", FIRST, bsrc, bdst)
    check(r.returncode == 0 and open(bdst, "rb").read()[:0x120000] == bytes(big), "B4: a 0x120000 image keeps every byte (%r)" % r.stdout)
    before = open(bsrc, "rb").read()
    for target in (bsrc, os.path.join(TMP, "alias.bin")):
        if target != bsrc:
            os.symlink(bsrc, target)
        r = run_importer("--make-img", "--radio", FIRST, bsrc, target)
        check(r.returncode != 0 and open(bsrc, "rb").read() == before, "B4: an output that is the input is refused (%s)" % os.path.basename(target))
    if cc.HAVE_CHIRP:
        from chirp import directory
        rd = directory.get_radio_by_image(bdst)
        out = os.path.join(TMP, "big2.img")
        rd.save(out)
        check(open(out, "rb").read()[:0x120000] == bytes(big), "B4: Save As keeps every byte of a long image")
    # 5: CHIRP's footer marker inside the payload
    mk = bytearray(base)
    mk[0x600:0x600 + len(cc.MAGIC)] = cc.MAGIC
    msrc = os.path.join(TMP, "marker.bin")
    open(msrc, "wb").write(bytes(mk))
    r = run_importer("--make-img", "--radio", FIRST, msrc, os.path.join(TMP, "marker.img"))
    check(r.returncode != 0 and not os.path.exists(os.path.join(TMP, "marker.img")), "B5: a payload holding the footer marker is refused (%r)" % r.stdout)
    # 6: tones, and erased banks
    f = bytearray(base)
    dmr_tone = record("DmrTone", mode=1)
    struct.pack_into("<H", dmr_tone := bytearray(dmr_tone), 0x22, 0x4000)
    put_channel(f, 3, bytes(dmr_tone))
    fm_odd = bytearray(record("FmOdd"))
    struct.pack_into("<H", fm_odd, 0x20, 0x0301)		# 301.0 Hz: no CHIRP tone, outside the firmware's 30-300 Hz too
    put_channel(f, 6, bytes(fm_odd))
    fm_off = bytearray(record("FmOff"))
    struct.pack_into("<H", fm_off, 0x20, 0x0912)		# 91.2 Hz: not one of CHIRP's tones
    put_channel(f, 7, bytes(fm_off))
    erased_bank = 2			# bank 2 (channels 257-384) never written: bitmap and records all 0xFF
    f[spec_bank(erased_bank)[0]:spec_bank(erased_bank)[0] + 16 + 128 * 56] = b"\xff" * (16 + 128 * 56)
    cp = cp_of(f)
    check(cp.channel(3).tx_tone == ("", None, None), "B6: word 0x4000 reads as no tone, as the editor reads it")
    for word, want in ((0x4000, ("", None, None)), (0x0100, ("", None, None)), (0x3001, ("", None, None)),
                       (0x0885, ("Tone", 88.5, None)), (0x0300, ("Tone", 30.0, None)), (0x3000, ("Tone", 300.0, None)),
                       (0x4885, ("", None, None)), (0x8023, ("DTCS", 23, "N")), (0xC023, ("DTCS", 23, "R")),
                       (0x8089, ("", None, None))):
        check(cc.tone_decode(word) == want, "B6: tone word %#06x reads as %r, got %r" % (word, want, cc.tone_decode(word)))
    check(cp.locked(3), "B6: the DMR row with it is locked")
    erased_slots = [n for n in range(257, 385) if cp.occupied(n) and not cp.tag(n)]
    check(erased_slots == [], "B6: an erased bank shows no rows (%d)" % len(erased_slots))
    if cc.HAVE_CHIRP:
        from chirp import memmap
        rd = find_class(cc.row_model(ROW))(memmap.MemoryMapBytes(bytes(f)))
        m = rd.get_memory(3)
        check(not m.empty and m.mode == "DMR" and "mode" in m.immutable, "B6: the DMR row with tone word 0x4000 is shown, immutable")
        for n in (6, 7):
            m = rd.get_memory(n)
            check(not m.empty and m.mode == "DMR" and "mode" in m.immutable, "B6: a plain channel with a tone CHIRP cannot show is a locked row (%d)" % n)
        check(all(rd.get_memory(n).empty for n in range(257, 385)), "B6: an erased bank is empty slots")
    # 7: board power labels by band, from the registry
    if cc.HAVE_CHIRP:
        from chirp import memmap
        for row in cc.RADIOS:
            prof = boards.load(ROOT, only=[row["board"]])[row["board"]].codeplug()["profiles"]
            prof = next(p for p in prof if p["board_name"] == row["board_name"])
            for band in prof.get("bands") or ():
                hz = (band["lo"] + band["hi"]) // 2 // 10000 * 10000
                for level in range(len(prof["names"])):
                    check(row["power_bands"] and any(b[0] == band["lo"] and b[2][level] == band["names"][level] for b in row["power_bands"]),
                          "B7: %s carries the %d band's labels" % (row["board_name"], band["lo"]))
        # the first row with band-specific labels shows a different label on each band
        row = next((r for r in cc.RADIOS if r["power_bands"] and len({tuple(b[2]) for b in r["power_bands"]}) > 1), None)
        check(row is not None, "B7: a radio with band-specific power labels is in the table")
        if row:
            klass = find_class(cc.row_model(row))
            top = len(row["power"])
            seen_labels = set()
            for lo, hi, names in row["power_bands"]:
                hz = (lo + hi) // 2 // 10000 * 10000
                r = bytearray(blank_flat())
                rec = bytearray(record("Pw", rx=hz))
                rec[0x19] = 10
                put_channel(r, 1, bytes(rec))
                put_area(r, [])
                rd = klass(memmap.MemoryMapBytes(bytes(r)))
                got = str(rd.get_memory(1).power)
                seen_labels.add(got)
                check(got == registry_label(row, top - 1, hz), "B7: byte 10 at %d Hz shows the registry's %s, got %s" % (hz, registry_label(row, top - 1, hz), got))
            check(len(seen_labels) > 1, "B7: the top level's label changes with the band (%r)" % seen_labels)



try:
    for t in (test_goldens, test_banks, test_mutation, test_settings_trust, test_tags, test_area, test_layout, test_zones,
              test_importer, test_chirp, test_blockers, test_fuzz, test_table):
        t()
finally:
    shutil.rmtree(TMP, ignore_errors=True)
print("chirpDriverTest: %s" % ("FAILED (%d)" % failures if failures else "ok"))
sys.exit(1 if failures else 0)
