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


def cp_of(flat, read=True):
    return cc.Codeplug.from_flat(bytes(flat), settings_read=read)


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
            check(cp.locked(n) == editor_locked(c), "%s: channel %d (%s) locked=%s, the editor's model says %s" % (
                name, n, c["name"], cp.locked(n), editor_locked(c)))
        check(cp.image_reason() is None, "%s: reads as an open-firmware codeplug (%s)" % (name, cp.image_reason()))
        # without the statement that the settings area was read, an erased area locks every occupied channel
        if cp.area_state() == "empty":
            bare = cp_of(flat, read=False)
            check(all(bare.locked(n) for n in listed), "%s: an erased area not stated read locks every channel" % name)
            check(bare.image_reason() is not None, "%s: ...and the image" % name)
        # a CHIRP-less identity round trip: the importer keeps the bytes
        img, _ = cc.make_img(flat, FIRST, settings_read=True)
        check(img[:cc.MEMSIZE] == bytes(flat[:cc.MEMSIZE]), "T1 %s: the .img holds the decoded source bytes unchanged" % name)
    if "fm-dmr" in images:
        flat, channels = images["fm-dmr"]
        cp = cp_of(flat)
        check(any(not cp.locked(c["number"]) for c in channels), "T5 fm-dmr: an FM channel is editable")
        check(any(cp.locked(c["number"]) for c in channels), "T5 fm-dmr: a DMR channel is locked")
    if "other" in images:
        cp = cp_of(images["other"][0])
        check(cp.lock_reason(2) is not None and "another editor" in cp.lock_reason(2), "T6 other: kind 6 is another editor's")


def test_banks():
    """The editor's own channels at each bank edge are found, and a driver with moved addresses fails"""
    images = goldens()
    if "banks" not in images:
        return
    flat, channels = images["banks"]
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
    cp = cp_of(flat, read=False)
    check(cp.area_state() == "empty", "trust: the omitted sector reads erased")
    check(cp.lock_reason(1) is not None and cp.lock_reason(2) is not None,
          "trust: with the sector missing, no occupied channel is editable")
    check(cp.image_reason() is not None, "trust: the image is read only")
    check(cp_of(flat, read=True).lock_reason(1) is None, "trust: an erased sector the maker says was read means no tags")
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
    check(cp_of(base, read=True).lock_reason(1) is None, "T7: an erased area, stated read, leaves FM channels editable")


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
    r = run_importer("--make-img", "--radio", FIRST, "--settings-read", src, dst)
    check(r.returncode == 0 and "4 channels" in r.stdout, "importer: writes an image and says what it holds (%r %r)" % (r.stdout, r.stderr))
    raw = open(dst, "rb").read()
    check(raw[:cc.MEMSIZE] == bytes(flat) and raw[cc.MEMSIZE:].startswith(cc.MAGIC), "importer: image bytes, then the CHIRP footer")
    meta = json.loads(base64.b64decode(raw[cc.MEMSIZE + len(cc.MAGIC):]))
    check(meta["vendor"] == "Crucible" and meta["rclass"].startswith("Crucible") and meta.get("crucible_settings_read"),
          "importer: the footer names the driver and records the settings statement")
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
    check(r.returncode == 0 and "layout ok" not in r.stdout and "no settings area" in r.stdout, "importer: an image not stated read says its settings are unknown (%r)" % r.stdout)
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
    check(r2.metadata.get("crucible_settings_read") and not r2.get_memory(3).empty, "file: the saved copy reopens, statement kept")
    # the unstated image: the same plain channel is locked
    r5 = directory.get_radio_by_image(dst + "5")
    check(r5.get_memory(1).mode == "DMR" and "freq" in r5.get_memory(1).immutable,
          "file: a plain channel of an image not stated read shows as locked")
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
    radio.metadata = {"crucible_settings_read": True}
    radio.process_mmap()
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
    rd.metadata = {"crucible_settings_read": True}
    rd.process_mmap()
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
    rm.metadata = {"crucible_settings_read": True}
    rm.process_mmap()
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
            rd.metadata = {"crucible_settings_read": True}
            rd.process_mmap()
            check(str(rd.get_memory(1).power) == row["power"][want],
                  "power: %s byte %d shows %s, got %s" % (klass.MODEL, byte, row["power"][want], rd.get_memory(1).power))
    check(seen_bytes, "power: a board's own bytes decide a level the spread rule would get wrong")


def test_table():
    check(cc.RADIOS and all({"board", "board_name", "model_name", "power", "power_bytes", "ranges"} <= set(r) for r in cc.RADIOS),
          "the radio table has its fields")
    check(len({r["board_name"] for r in cc.RADIOS}) == len(cc.RADIOS), "each image has its own board name")
    check(any(r["power_bytes"] for r in cc.RADIOS), "a radio with its own power bytes carries them")
    check(cc.power_level(4, 5, [1, 5, 6, 8, 10]) == 0 and cc.power_level(4, 5) == 1, "power: bytes beat the spread rule")
    check(cc.power_level(9, 8) == 7 and cc.power_level(1, 8) == 0 and cc.power_level(200, 8) == 7, "power: the direct rule, clamped")


try:
    for t in (test_goldens, test_banks, test_mutation, test_settings_trust, test_tags, test_area, test_layout, test_zones,
              test_importer, test_chirp, test_table):
        t()
finally:
    shutil.rmtree(TMP, ignore_errors=True)
print("chirpDriverTest: %s" % ("FAILED (%d)" % failures if failures else "ok"))
sys.exit(1 if failures else 0)
