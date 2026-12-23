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
DRIVER_PATH = os.environ.get("CHIRP_DRIVER") or os.path.join(ROOT, "tools", "chirp", "crucible_chirp.py")	# another copy: for mutation runs
sys.path.insert(0, os.path.dirname(os.path.abspath(DRIVER_PATH)))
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


def label_watts(label):
    """The watts a registry label states, by this test's own reading: "2.5W", "500mW", "T (10W)"; None for "L" or "H"."""
    import re
    got = {float(v) / (1000 if u == "mW" else 1) for v, u in re.findall(r"(?<![0-9.])([0-9]+(?:\.[0-9]+)?)\s*(mW|W)(?![A-Za-z])", label)}
    return got.pop() if len(got) == 1 else None


def registry_profile(row):
    if row["board_name"] not in _PROFILES:
        for p in boards.load(ROOT, only=[row["board"]])[row["board"]].codeplug()["profiles"]:
            _PROFILES[p["board_name"]] = p
    return _PROFILES[row["board_name"]]


def registry_tx_bands(row):
    """The transmit bands of a table row's profile, read from the board registry"""
    return [(r[0], r[1]) for r in registry_profile(row)["ranges"] if r[2]]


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
    r = run_importer("--make-img", "--radio", MULTI, src, dst[:-4] + "2.img")
    check(r.returncode != 0 and "several" in r.stdout and cc.row_model(MULTI_ROWS[0]) in r.stdout and cc.row_model(MULTI_ROWS[1]) in r.stdout, "importer: an ambiguous radio is refused with the choices (%r)" % r.stdout)
    r = run_importer("--make-img", "--radio", "nosuch", src, dst[:-4] + "3.img")
    check(r.returncode != 0 and not os.path.exists(dst[:-4] + "3.img"), "importer: an unknown radio is refused")
    small = os.path.join(TMP, "small.bin")
    open(small, "wb").write(b"\xff" * 147040)
    r = run_importer("--make-img", "--radio", FIRST, small, dst[:-4] + "4.img")
    check(r.returncode != 0 and not os.path.exists(dst[:-4] + "4.img"), "importer: a compact-size file is refused")
    # without the statement the erased settings area locks everything
    erased = bytearray(flat)
    erased[0xE000:0xF000] = b"\xff" * 4096
    open(src + "2", "wb").write(bytes(erased))
    r = run_importer("--make-img", "--radio", FIRST, src + "2", dst[:-4] + "5.img")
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
    r5 = directory.get_radio_by_image(dst[:-4] + "5.img")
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
            m = rd.get_memory(1)
            check(not m.immutable and m.extra["crucible_power"].value.get_value() == label,
                  "power: %s byte %d shows %s, got %s" % (klass.MODEL, byte, label, m.extra["crucible_power"].value))
            w = label_watts(label)
            levels = [str(lv) for lv in rd.get_features().valid_power_levels]
            check(str(m.power) == label and label in levels,
                  "power: %s byte %d shows %r, one of the power choices (%s W)" % (klass.MODEL, byte, m.power, w))
    check(seen_bytes, "power: a board's own bytes decide a level the spread rule would get wrong")


def test_table():
    check(cc.RADIOS and all({"board", "board_name", "model_name", "power", "power_bytes", "ranges"} <= set(r) for r in cc.RADIOS),
          "the radio table has its fields")
    check(len({r["board_name"] for r in cc.RADIOS}) == len(cc.RADIOS), "each image has its own board name")
    check(any(r["power_bytes"] for r in cc.RADIOS), "a radio with its own power bytes carries them")
    check(cc.power_level(4, 5, [1, 5, 6, 8, 10]) == 0 and cc.power_level(4, 5) == 1, "power: bytes beat the spread rule")
    check(cc.power_level(9, 8) == 7 and cc.power_level(1, 8) == 0 and cc.power_level(200, 8) == 7, "power: the direct rule, clamped")


# ── the invariant: a channel is editable only when every fact proving it plain analog FM holds. The oracle takes the
#    facts from the Codeplug Editor's own code (site/tests/chirpclassify.mjs --facts) and the spec's literal rules,
#    never from the driver ──

def editor_facts(images):
    """{index: facts} of each image (bytes), from one run of the editor's code; None without node"""
    node = shutil.which("node")
    if not node:
        return None
    d = tempfile.mkdtemp(dir=TMP)
    paths = []
    for i, img in enumerate(images):
        paths.append(os.path.join(d, "%d.bin" % i))
        with open(paths[-1], "wb") as f:
            f.write(img)
    out = json.loads(subprocess.run([node, os.path.join(ROOT, "site", "tests", "chirpclassify.mjs"), "--facts", *paths],
                                    capture_output=True, text=True, check=True, cwd=ROOT).stdout)
    shutil.rmtree(d, ignore_errors=True)
    return [out[p] for p in paths]


def oracle_area(facts):
    """Why the settings area does not prove where the tags are, by the spec (codeplug-settings.md 2, 4), or None. The
    editor's decodeArea gives the state and the entries; the header fields and the tail are read here, literally"""
    a = facts["area"]
    sector = bytes.fromhex(a["sector"])
    if a["state"] != "valid":
        return "area " + a["state"]
    if sector[12:16] != bytes(4):
        return "continued"			# 2.4: bytes 12-15 name a continuation; the editor ignores them
    if sector[5] != 16:
        return "header length"
    end = 16 + (sector[6] | sector[7] << 8)
    if sector[end:] != b"\xff" * (4096 - end):
        return "bytes after the data"		# 4: a writer leaves them erased
    keys = a["keys"]
    if len(set(keys)) != len(keys) or 0 in keys or 0xFFFF in keys:
        return "keys"
    for k, v in zip(keys, a["values"]):
        if 0x0400 <= k <= 0x07FF and oracle_fallback(bytes.fromhex(v)) is False:
            return "fallback unreadable"
        v = bytes.fromhex(v)
        if 0x0100 <= k <= 0x01FF and v and v[0] not in (0, 0xFF) and len(v) < 28:
            return "fallback unreadable"	# 7.1: a system's header is 28 bytes, its fallback at 8-9
    return None


def oracle_fallbacks(facts):
    """Every channel an area entry names as a fallback: channel tags (2.1, read here) and systems (7.1, the editor's
    decodeSystemRecord), which a channel on the system without its own inherits (7.3)"""
    out = {oracle_fallback(bytes.fromhex(v)) for k, v in zip(facts["area"]["keys"], facts["area"]["values"])
           if 0x0400 <= k <= 0x07FF}
    out |= {sy["fbChan"] for sy in facts["systems"] if sy["fbChan"]}
    return out - {None, False}


def oracle_fallback(v):
    """channel-modes.md 2.1: a fallback channel number, None, or False when the value cannot say"""
    if not v or v[0] in (0, 0xFF):
        return None
    if len(v) < 5:
        return False
    if not v[4] & 0x04:
        return None
    if len(v) < 9:
        return False
    return (v[5] | v[6] << 8) or None


def oracle_layout(facts):
    if facts["layout"] != "openfw":
        return "editor layout " + facts["layout"]
    sub = facts["sub"]
    if sub["bad"] and sub["bad"] * 4 > sub["good"]:
        return "the radio's subset"
    if not facts["zone80"]:
        return "16-channel zones"		# plan section 5, fact 3: the 80-channel layout, whatever the bitmap says
    if not facts["generalId"] and facts["stockId"]:
        return "stock DMR ID"		# detect.js: a stock ID beside none of ours means the stock software wrote last
    return None


def oracle(facts, n, bands):
    """"empty", "plain" or the first fact channel n lacks"""
    c = facts["channels"].get(str(n))
    keys = facts["area"]["keys"]
    tagged = (0x0400 + n - 1) in keys
    if c is None or not ((c["used"] and not c["erased"]) or tagged):
        return "empty"
    why = oracle_area(facts) or oracle_layout(facts)
    if why:
        return why
    if tagged:
        return "tag"
    if n in oracle_fallbacks(facts):
        return "fallback"
    if not c["used"] or c["erased"]:
        return "no record"
    if c["modeByte"] != 0:
        return "mode"
    if not c["decoded"]:
        return "frequency"
    if not c["name"]["ok"] or not c["name"]["text"] or any(ord(ch) > 0x7E for ch in c["name"]["text"]):
        return "name"
    if c["rxBand"] or c["txBand"]:
        return "listen band"
    if not all(any(lo <= hz <= hi for lo, hi in bands) for hz in (c["rxHz"], c["txHz"])):
        return "transmit band"
    for word, text in ((c["rxWord"], c["rxTone"]), (c["txWord"], c["txTone"])):
        if word in (0, 0xFFFF):
            continue
        if not text or (word & 0x8000 and word & 0x3000):	# 7.3.3: DCS is bit 15, bit 14 and three digits
            return "tone"
    if c["power"] > 10:
        return "power"
    return "plain"


def chirp_tone_ok(text):
    """The editor's tone text is one CHIRP has a value for"""
    from chirp import chirp_common
    if not text:
        return True
    if text.startswith("D"):
        return int(text[1:4]) in chirp_common.DTCS_CODES
    return float(text) in chirp_common.TONES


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
    for n in (6, 131, 258, 401, 898):		# more plain FM, so a mutation that locks one is seen
        put_channel(f, n, record("Pl%d" % n, rx=440000000 + n * 12500))
    # a DMR Tier III system whose fallback is plain FM slot 7, and a trunked channel on it with no fallback of its own
    fb = record("Fallback7")
    put_channel(f, 7, fb)
    entries.append(system_entry(0, 7, cc.name_check(fb[:16])))
    t3 = record("T3Chan", mode=1, rx_only=True)
    put_channel(f, 8, t3)
    entries.append((tag_key(8), bytes([1, 0]) + struct.pack("<H", cc.name_check(t3[:16])) + bytes([0x03])))
    put_area(f, entries)
    f[0x8010] = 1
    f[0x8030:0x8040] = b"Zone".ljust(16, b"\xff")
    struct.pack_into("<HH", f, 0x8040, 1, 2)
    return f


def system_entry(n, fb_chan, fb_check, kind=1, name="Sys"):
    """System n's record at the spec's offsets (channel-modes.md 7.1): type, flags, sharing, identity length, own ID,
    fallback channel and its check, name; no type block"""
    v = bytes([kind, 0x02, 0, 0]) + bytes(4) + struct.pack("<HH", fb_chan, fb_check) + name.encode().ljust(16, b"\xff")
    return (0x0100 + n, v)


FUZZ_SLOTS = (1, 2, 3, 4, 5, 6, 7, 8, 127, 128, 129, 130, 131, 256, 257, 258, 400, 401, 896, 897, 898, 1023, 1024)


def area_entries_literal(f):
    """The entries of the area in f, read at literal offsets (no CRC check): for mutations that keep them"""
    b = bytes(f[0xE000:0xF000])
    if b[:4] != b"RFKV":
        return []
    n, at, out = b[6] | b[7] << 8, b[5], []
    while at + 4 <= min(b[5] + n, 4096):
        k, ln = struct.unpack_from("<HH", b, at)
        out.append((k, b[at + 4:at + 4 + ln]))
        at += 4 + ln
    return out


def fuzz_mutate(rnd, base):
    f = bytearray(base)
    for _ in range(rnd.choice((1, 1, 2, 3))):
        fuzz_one(rnd, f)
    return bytes(f)


def fuzz_one(rnd, f):
    how = rnd.choice(list(range(21)) + [5, 8, 10, 10, 11, 11, 15, 15, 16, 19, 20])	# the record's own facts more often
    slot = rnd.choice(FUZZ_SLOTS)
    at = spec_channel(slot)[2]
    if how == 0:
        f[0xE000:0xF000] = b"\xff" * 4096			# the settings sector missing (qdmr region)
    elif how == 1:
        f[0xE000 + rnd.randrange(4096)] ^= 1 << rnd.randrange(8)	# a bit flip in the area
    elif how == 2:
        f[0xE00C + rnd.randrange(4)] = rnd.randrange(1, 256)		# a continuation
    elif how == 3:
        keep = [e for e in area_entries_literal(f) if rnd.random() < 0.6]
        put_area(f, keep)		# tags removed: a smaller valid set, the tail erased
    elif how == 4:
        for _ in range(rnd.randrange(1, 40)):
            f[rnd.randrange(0, 0xAEE60)] = rnd.randrange(256)	# scattered garbage
    elif how == 5:
        f[at + 0x18] = rnd.choice((0, 1, 2, 7, 0xFF))		# a mode byte
    elif how == 6:
        a = rnd.randrange(0, 0xAEE60 - 4096)
        f[a:a + 2048] = b"\xff" * 2048				# a partial image: a block erased
    elif how == 7:
        f.extend(bytes(rnd.randrange(256) for _ in range(rnd.choice((0, 7, 1000)))))		# trailing bytes
    elif how == 8:
        f[at + 0x10:at + 0x18] = bytes(rnd.randrange(256) for _ in range(8))			# frequencies
    elif how == 9:
        # the header claims fewer entries than the sector holds: data length cut to an entry boundary, CRC made
        # good again, every byte left where it was (blocker r3-1)
        ents = area_entries_literal(f)
        keep = rnd.randrange(len(ents) + 1) if ents else 0
        ln = sum(4 + len(v) for _, v in ents[:keep])
        data = bytes(f[0xE010:0xE010 + ln])
        struct.pack_into("<HI", f, 0xE006, ln, zlib.crc32(data))
    elif how == 10:
        hz = rnd.choice((121500000, 118000000, 136500000, 100100000, 88000000, 65000000, 108000000, 136999990,
                         137000000, 174000000, 174010000, 225000000, 470000000, 520000000))
        f[at + 0x10:at + 0x14] = bcd(hz // 10)		# air band, broadcast, band edges and out of band
        if rnd.random() < 0.5:
            f[at + 0x14:at + 0x18] = bcd(hz // 10)
    elif how == 11:
        k = rnd.randrange(16)
        f[at + k] = rnd.choice((0x01, 0x1F, 0x7F, 0x80, 0x9F, 0xA0, 0xE9, 0x00, 0xFF, 0x41))	# a name byte
    elif how == 12:
        ents = area_entries_literal(f)
        hdr = rnd.choice((17, 20, 32))		# a longer header, CRC good
        data = b"".join(struct.pack("<HH", k, len(v)) + v for k, v in ents)
        sec = (b"RFKV" + bytes([1, hdr]) + struct.pack("<HI", len(data), zlib.crc32(data)) + bytes(4)).ljust(hdr, b"\x00")
        f[0xE000:0xF000] = (sec + data).ljust(4096, b"\xff")
    elif how == 13:
        ents = area_entries_literal(f)
        ents.append(rnd.choice([(0, b"x"), (0xFFFF, b""), ents[0] if ents else (1, b"\x00")]))	# a key twice, or not a key
        put_area(f, ents)
    elif how == 14:
        ents = area_entries_literal(f)
        target = rnd.choice(FUZZ_SLOTS)
        v = rnd.choice([bytes([2, 0xFF, 0, 0, 0x07]) + struct.pack("<HH", target, 0) + b"\x00",
                        bytes([2, 0xFF, 0, 0, 0x07, 1]), bytes([2, 0xFF, 0]), bytes([0, 0xFF, 0, 0, 0x07])])
        ents.append((tag_key(rnd.choice((9, 10, 600))), v))	# a tag naming a fallback, or too short to say
        put_area(f, ents)
    elif how == 15:
        struct.pack_into("<H", f, at + rnd.choice((0x20, 0x22)), rnd.choice(
            (0, 0xFFFF, 0x0885, 0x1000, 0x0912, 0x3001, 0x0299, 0x4000, 0x4885, 0x8023, 0xC754, 0x9023, 0xA023, 0x8089,
             0x8000, rnd.randrange(0x10000))))
    elif how == 16:
        f[at + 0x19] = rnd.choice((0, 1, 5, 10, 11, 0xFF))
    elif how == 17:
        f[0xE8:0xEC] = rnd.choice((b"\xff" * 4, bytes(4), b"\x01\x23\x45\x67"))	# the general settings' DMR ID
        f[0x2084:0x2087] = rnd.choice((b"\x39\x30\x00", b"\xff\xff\xff"))
    elif how == 18:
        f[0x806F] = rnd.choice((0, 4, 5, 0xFF))
    elif how == 19:
        f[at:at + 56] = b"\xff" * 56				# an in-use bit over an erased record
    elif how == 20:
        ents = [e for e in area_entries_literal(f) if not 0x0100 <= e[0] <= 0x01FF]
        k, v = system_entry(rnd.randrange(3), rnd.choice(FUZZ_SLOTS), rnd.randrange(0x10000))
        v = rnd.choice((v, v[:rnd.randrange(1, 28)], bytes([0]) + v[1:], v[:8] + bytes(2) + v[10:]))
        put_area(f, ents + [(k, v)])		# a system's fallback moved, cut short, typeless or none

def test_fuzz():
    """Seeded fuzz: the driver's lock of every slot the editor lists, and of a fixed sample of the others, is exactly
    the oracle's, the CHIRP view shows it, and Save As writes the bytes read"""
    import random
    base = bytes(fuzz_base())
    rnd = random.Random(int(os.environ.get("CHIRP_FUZZ_SEED", "597")))
    rounds = int(os.environ.get("CHIRP_FUZZ_N", "300"))
    images = [fuzz_mutate(rnd, base) for _ in range(rounds)]
    facts = editor_facts(images)
    if facts is None:
        print("# chirpDriverTest: fuzz skipped (no node: the oracle is the editor's code)")
        return
    bands = registry_tx_bands(ROW)
    chirp = cc.HAVE_CHIRP
    if chirp:
        from chirp import errors, memmap
        cls = find_class(cc.row_model(ROW))
    seen = {}
    for it, (img, fa) in enumerate(zip(images, facts)):
        try:
            cp = cc.Codeplug.from_flat(img, bands)
        except cc.CrucibleError:
            seen["refused"] = seen.get("refused", 0) + 1
            check(len(img) != cc.MEMSIZE and len(img) < cc.SPAN, "fuzz %d: only an unsupported size is refused (%d)" % (it, len(img)))
            continue
        slots = sorted(set(FUZZ_SLOTS) | {int(k) for k in fa["channels"]})	# every slot the editor sees, and the edges
        want = {n: oracle(fa, n, bands) for n in slots}
        for n, w in want.items():
            seen[w] = seen.get(w, 0) + 1
            if w == "empty":
                check(not cp.occupied(n), "fuzz %d: slot %d is empty, as the editor reads it" % (it, n))
            elif w == "plain":
                check(cp.lock_reason(n) is None, "fuzz %d: channel %d is proven plain FM, the driver says %r" % (it, n, cp.lock_reason(n)))
            else:
                check(cp.occupied(n) and cp.locked(n), "fuzz %d: channel %d lacks %r, so it is locked" % (it, n, w))
        if not chirp:
            continue
        radio = cls(memmap.MemoryMapBytes(img))
        for n, w in want.items():
            if w == "empty" and n not in FUZZ_SLOTS:
                continue
            m = radio.get_memory(n)
            c = fa["channels"].get(str(n))
            if w == "empty":
                check(m.empty, "fuzz %d: CHIRP shows slot %d empty" % (it, n))
            elif w == "plain" and chirp_tone_ok(c["rxTone"]) and chirp_tone_ok(c["txTone"]):
                check(not m.empty and m.mode in ("FM", "NFM") and not m.immutable, "fuzz %d: CHIRP shows channel %d as plain FM" % (it, n))
            else:
                check(not m.empty and m.mode == "DMR" and set(cc.LOCKED_FIELDS) <= set(m.immutable),
                      "fuzz %d: CHIRP shows channel %d (%s) as immutable DMR" % (it, n, w))
                try:
                    radio.set_memory(m)
                    check(False, "fuzz %d: set_memory of channel %d refused" % (it, n))
                except errors.RadioError:
                    pass
        # neither the public map nor CHIRP's reach for _mmap changes what is saved
        for mp in (radio.get_mmap(), radio._mmap):
            for n in FUZZ_SLOTS:
                mp[spec_channel(n)[2] + 0x18] = 0
        radio.process_mmap()
        out = os.path.join(TMP, "fuzz-%d.img" % it)
        radio.save(out)
        saved = open(out, "rb").read()
        check(saved[:len(img)] == img and saved[len(img):].startswith(cc.MAGIC), "fuzz %d: Save As writes every byte as it was read" % it)
    print("# chirpDriverTest: fuzz states %r" % sorted(seen.items()))
    for state in ("plain", "empty", "tag", "mode", "listen band", "name", "tone", "power", "bytes after the data",
                  "header length", "keys", "fallback", "continued", "area empty", "area bad", "transmit band", "refused"):
        check(seen.get(state, 0) > 0, "fuzz: the mutations reach %r (%r)" % (state, seen))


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
    r = run_importer("--make-img", "--radio", FIRST, "--settings-read", src, dst[:-4] + "x.img")
    check(r.returncode != 0 and not os.path.exists(dst[:-4] + "x.img"), "B1: --settings-read is gone")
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
                got = rd.power_text(rd._cp.channel(1))
                seen_labels.add(got)
                check(got == registry_label(row, top - 1, hz), "B7: byte 10 at %d Hz shows the registry's %s, got %s" % (hz, registry_label(row, top - 1, hz), got))
            check(len(seen_labels) > 1, "B7: the top level's label changes with the band (%r)" % seen_labels)



# ── round 3: each blocker of the third review, on literal fixtures, with the editor's facts where they apply ──

def hide_tail(f, keep):
    """The review's r3-1 image: the header's data length cut to the first `keep` entries and its CRC made good, every
    byte of the sector left where it was"""
    ents = area_entries_literal(f)
    ln = sum(4 + len(v) for _, v in ents[:keep])
    struct.pack_into("<HI", f, 0xE006, ln, zlib.crc32(bytes(f[0xE010:0xE010 + ln])))


def test_r3_hidden_tag():
    f = blank_flat()
    p25 = record("P25Fm")
    put_channel(f, 1, p25)
    put_channel(f, 2, record("Plain"))
    put_channel(f, 3, record("Other"))
    put_area(f, [(0x0003, b"\x01"), tag(1, p25, 2, 0x03)])
    check(cp_of(f).lock_reason(1) == "P25 conventional" and cp_of(f).lock_reason(2) is None, "r3-1: the tagged image reads as built")
    for keep, what in ((0, "zero length"), (1, "one entry kept")):
        g = bytearray(f)
        hide_tail(g, keep)
        cp = cp_of(g)
        check(cc.area_state(cp.area()) == "valid" and bytes(g[0xE010:0xE020]) == bytes(f[0xE010:0xE020]),
              "r3-1 %s: the firmware's parser reads a valid area and the tag bytes stay" % what)
        check(cp.lock_reason(1) is not None and cp.lock_reason(2) is not None and cp.image_reason() is not None,
              "r3-1 %s: a non-erased tail hides tags, so every channel is locked (%r)" % (what, cp.lock_reason(1)))
        fa = editor_facts([bytes(g)])
        if fa:
            check(oracle(fa[0], 1, registry_tx_bands(ROW)) == "bytes after the data", "r3-1 %s: the oracle agrees" % what)
        # the same through the importer and File > Open
        d = tempfile.mkdtemp(dir=TMP)		# a new output each time: the importer never writes over a file
        src, dst = os.path.join(d, "hidden.bin"), os.path.join(d, "hidden.img")
        open(src, "wb").write(bytes(g))
        r = run_importer("--make-img", "--radio", FIRST, src, dst)
        check(r.returncode == 0 and "0 locked" not in r.stdout, "r3-1 %s: the importer says channels are locked (%r)" % (what, r.stdout))
        if cc.HAVE_CHIRP:
            from chirp import directory
            rd = directory.get_radio_by_image(dst)
            for n in (1, 2):
                m = rd.get_memory(n)
                check(m.mode == "DMR" and "mode" in m.immutable, "r3-1 %s: File > Open shows channel %d immutable DMR" % (what, n))
    # a writer's own removal (the tail erased) is no hiding: the plain channel is editable again, the tag gone
    g = bytearray(f)
    put_area(g, [(0x0003, b"\x01")])
    check(cp_of(g).lock_reason(1) is None and cp_of(g).lock_reason(2) is None, "r3-1: a removed tag with the tail erased leaves FM editable")


def test_r3_record_facts():
    """Air band, broadcast and out-of-band records, malformed names, odd tone words and power bytes lock the channel
    even where the image's layout holds (blocker r3-2)"""
    f = blank_flat()
    plan = [  # (slot, record, literal expectation: True = editable)
        (1, record("Air", rx=121500000, rx_only=True), False),
        (2, record("Air136", rx=136500000), False),
        (3, record("Bcast", rx=100100000, rx_only=True), False),
        (4, record("Ok2m", rx=146520000), True),
        (5, record("Ok70", rx=446000000), True),
        (6, record("Out", rx=225000000), False),
        (7, record("Ctl\x01Name"), False),
        (8, record("Ok8"), True),
        (9, record("Ok9"), True),
        (10, record("Caf\xe9"), False),
        (11, record("Ok11"), True),
    ]
    tail = bytearray(record("Tail"))
    tail[0x05] = 0x41			# a byte after the 0xFF that ends the name
    plan.append((12, bytes(tail), False))
    odd_tone = bytearray(record("OddTone"))
    struct.pack_into("<H", odd_tone, 0x22, 0x9023)	# DCS with bit 12 set
    plan.append((13, bytes(odd_tone), False))
    odd_pow = bytearray(record("OddPower"))
    odd_pow[0x19] = 11
    plan.append((14, bytes(odd_pow), False))
    split_air = bytearray(record("TxAir"))
    split_air[0x14:0x18] = bcd(121500000 // 10)
    plan.append((15, bytes(split_air), False))
    for n, rec, _ in plan:
        put_channel(f, n, rec.encode("latin-1") if isinstance(rec, str) else rec)
    put_area(f, [])
    fa = editor_facts([bytes(f)])
    if fa:
        check(fa[0]["channels"]["1"]["rxBand"] == "air" and fa[0]["channels"]["3"]["rxBand"] == "bcast",
              "r3-2: the editor puts 121.5 MHz in the air band and 100.1 MHz in broadcast")
    for row in cc.RADIOS:		# every radio: one with an air band receiver plays 121.5 MHz as AM
        bands = registry_tx_bands(row)
        cp = cc.Codeplug.from_flat(bytes(f), bands)
        check(cp.layout_reason() is None, "r3-2: the layout holds with the bad records among the good (%r, %r)" % (cp.evidence(), cp.layout_reason()))
        for n, rec, want in plan:
            check((cp.lock_reason(n) is None) == want, "r3-2 %s: channel %d editable=%s (%r)" % (row["board_name"], n, want, cp.lock_reason(n)))
            if fa:
                check((oracle(fa[0], n, bands) == "plain") == want, "r3-2: the editor's facts say channel %d editable=%s (%s)" % (
                    n, want, oracle(fa[0], n, bands)))
        if cc.HAVE_CHIRP:
            from chirp import memmap
            rd = find_class(cc.row_model(row))(memmap.MemoryMapBytes(bytes(f)))
            for n, _, want in plan:
                m = rd.get_memory(n)
                check((not m.immutable and m.mode in ("FM", "NFM")) if want else (m.mode == "DMR" and "mode" in m.immutable),
                      "r3-2 %s: CHIRP shows channel %d %s" % (row["board_name"], n, "editable" if want else "immutable"))


def test_r3_constructor_alias():
    """The map a radio is made from, and CHIRP's reach for _mmap, never change what the radio saves (blocker r3-3)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import errors, memmap
    base = bytes(fuzz_base())
    at = spec_channel(2)[2] + 0x18			# the P25 channel's mode byte
    cls = find_class(cc.row_model(ROW))
    mine = memmap.MemoryMapBytes(base)
    radio = cls(mine)
    mine[at] = 1
    mine[spec_channel(3)[2] + 0x18] = 0
    radio.process_mmap()
    radio._mmap[at] = 7
    radio.get_mmap()[at] = 7
    radio.process_mmap()
    out = os.path.join(TMP, "alias.img")
    radio.save(out)
    check(open(out, "rb").read()[:len(base)] == base, "r3-3: the constructor's map, _mmap and get_mmap reach no saved byte")
    check(radio.get_memory(3).mode == "DMR" and "mode" in radio.get_memory(3).immutable, "r3-3: the DMR row is still DMR")
    try:
        radio._mmap = memmap.MemoryMapBytes(base[:at] + b"\x00" + base[at + 1:])
        check(False, "r3-3: _mmap cannot be replaced")
    except errors.RadioError:
        pass
    radio.process_mmap()
    out = os.path.join(TMP, "alias2.img")
    radio.save(out)
    check(open(out, "rb").read()[:len(base)] == base, "r3-3: a refused replacement leaves the snapshot")


def test_r3_interior_footer():
    """A marker inside the image, or a footer that does not read, is refused by the driver's own file load, not cut
    off (blocker r3-5)"""
    flat = bytearray(fuzz_base()) + b"\xff" * (0x120000 - SIZE)
    good_meta = base64.b64encode(json.dumps({"rclass": cc.class_name(ROW), "vendor": "Crucible", "model": cc.row_model(ROW), "variant": ""}).encode())
    cases = {
        "marker at 0xAEE60, junk after": bytes(flat[:SIZE]) + cc.MAGIC + b"not a footer!" + bytes(flat[SIZE + 13 + len(cc.MAGIC):]) + cc.MAGIC + good_meta,
        "marker at 0xAEE60 only": bytes(flat[:SIZE]) + cc.MAGIC + b"\x00" * 64 + bytes(flat[SIZE + 64 + len(cc.MAGIC):]),
        "damaged footer": bytes(flat) + cc.MAGIC + b"@@@@",
        "footer not an object": bytes(flat) + cc.MAGIC + base64.b64encode(b"[1, 2]"),
    }
    for what, raw in cases.items():
        try:
            cc.strip_metadata(raw)
            check(False, "r3-5 %s: strip_metadata refuses" % what)
        except cc.CrucibleError:
            pass
    data, meta = cc.strip_metadata(bytes(flat) + cc.MAGIC + good_meta)
    check(data == bytes(flat) and meta["vendor"] == "Crucible", "r3-5: a whole file with its footer reads")
    if not cc.HAVE_CHIRP:
        return
    from chirp import errors
    cls = find_class(cc.row_model(ROW))
    okp = os.path.join(TMP, "whole.img")
    open(okp, "wb").write(bytes(flat) + cc.MAGIC + good_meta)
    radio = cls(okp)
    check(radio.get_memsize() == 0x120000, "r3-5: the whole file opens")
    for what, raw in cases.items():
        p = os.path.join(TMP, "interior.img")
        open(p, "wb").write(raw)
        try:
            cls(p)
            check(False, "r3-5 %s: the class's file load refuses" % what)
        except errors.RadioError:
            pass
        try:
            radio.load(p)
            check(False, "r3-5 %s: load refuses" % what)
        except errors.RadioError:
            pass
        check(radio.get_memsize() == 0x120000, "r3-5 %s: a refused load leaves the open image" % what)


def test_r3_power_export():
    """CHIRP converts power between radios by watts: each level's watts are the ones its label states, and a level
    whose label states none is no CHIRP level (blocker r3-6)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common, errors, import_logic, memmap
    from chirp.drivers import generic_csv
    csv = generic_csv.CSVRadio(None)
    for row in cc.RADIOS:
        klass = find_class(cc.row_model(row))
        f = bytearray(blank_flat())
        put_area(f, [])
        rd = klass(memmap.MemoryMapBytes(bytes(f)))
        levels = rd.get_features().valid_power_levels
        prof = registry_profile(row)
        labels = list(prof["names"]) + [n for b in prof.get("bands") or () for n in b["names"]]
        # round 6: every label a row can show is a choice (Properties shows the row's own), and none converts to watts
        check([str(lv) for lv in levels] == list(dict.fromkeys(labels + ["Radio", "Unknown"])),
              "r3-6: %s offers every label, Radio and Unknown (%r)" % (row["board_name"], [str(lv) for lv in levels]))
        for lv in levels:
            try:
                float(lv)
                check(False, "r3-6: %s level %s has no watts for CHIRP" % (row["board_name"], lv))
            except errors.RadioError:
                pass
        for byte in (0, 1, 5, 10):
            g = bytearray(f)
            rec = bytearray(record("Pw"))
            rec[0x19] = byte
            put_channel(g, 1, bytes(rec))
            m = klass(memmap.MemoryMapBytes(bytes(g))).get_memory(1)
            label = m.extra["crucible_power"].value.get_value()
            w = None if byte == 0 else label_watts(label)
            check(str(m.power) == label, "r3-6: %s byte %d shows %s (%r)" % (row["board_name"], byte, label, m.power))
            try:		# round 5: no power leaves the driver, with watts or without (test_r5_export)
                import_logic.import_mem(csv, klass(memmap.MemoryMapBytes(bytes(g))).get_features(), m)
                check(False, "r3-6: %s byte %d: the power is refused to CHIRP's CSV" % (row["board_name"], byte))
            except errors.RadioError:
                pass
    # the review's case: a band label that names a level and its watts ("T (10W)") is those watts, not its place
    import re
    named = [(row, l) for row in cc.RADIOS for b in row["power_bands"] for l in b[2] if re.match(r"^[A-Za-z+-]+ \(", l)]
    check(named, "r3-6: a band label naming a level and its watts is in the table")
    for row, l in named:
        lv = {str(x): x for x in find_class(cc.row_model(row))(memmap.MemoryMapBytes(bytes(blank_flat()))).get_features().valid_power_levels}
        check(l in lv and cc._watts(l) == label_watts(l),
              "r3-6: %s %s is a choice stating %s W, so its row needs no comment" % (row["board_name"], l, label_watts(l)))


def test_r3_tone_view():
    """The tone fields CHIRP shows for each tone pair, typed out here (blocker r3-8), and a no-op tone mapping fails"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common, memmap
    cases = [  # (tx word, rx word, tmode, rtone, ctone, dtcs, rx_dtcs, polarity, cross)
        (0xFFFF, 0xFFFF, "", None, None, None, None, None, None),
        (0x0885, 0xFFFF, "Tone", 88.5, None, None, None, None, None),
        (0x1000, 0x1000, "TSQL", None, 100.0, None, None, None, None),
        (0x8023, 0x8023, "DTCS", None, None, 23, None, "NN", None),
        (0xC023, 0x8023, "DTCS", None, None, 23, None, "RN", None),
        (0x8023, 0xC754, "Cross", None, None, 23, 754, "NR", "DTCS->DTCS"),
        (0x0000, 0x0885, "Cross", None, 88.5, None, None, None, "->Tone"),
        (0x0885, 0x1230, "Cross", 88.5, 123.0, None, None, None, "Tone->Tone"),
        (0x0885, 0x8155, "Cross", 88.5, None, None, 155, None, "Tone->DTCS"),
        (0x8155, 0x0885, "Cross", None, 88.5, 155, None, None, "DTCS->Tone"),
        (0x8263, 0xFFFF, "Cross", None, None, 263, None, None, "DTCS->"),
        (0xFFFF, 0x8263, "Cross", None, None, None, 263, None, "->DTCS"),
    ]
    f = blank_flat()
    for i, (tx, rx, *_ ) in enumerate(cases, 1):
        r = bytearray(record("T%d" % i))
        struct.pack_into("<HH", r, 0x20, rx, tx)
        put_channel(f, i, bytes(r))
    put_area(f, [])
    cls = find_class(cc.row_model(ROW))

    def run():
        rd = cls(memmap.MemoryMapBytes(bytes(f)))
        for i, (tx, rx, tmode, rtone, ctone, dtcs, rx_dtcs, pol, cross) in enumerate(cases, 1):
            m = rd.get_memory(i)
            got = (m.tmode,)
            want = (tmode,)
            if rtone is not None:
                got, want = got + (m.rtone,), want + (rtone,)
            if ctone is not None:
                got, want = got + (m.ctone,), want + (ctone,)
            if dtcs is not None:
                got, want = got + (m.dtcs,), want + (dtcs,)
            if rx_dtcs is not None:
                got, want = got + (m.rx_dtcs,), want + (rx_dtcs,)
            if pol is not None:
                got, want = got + (m.dtcs_polarity,), want + (pol,)
            if cross is not None:
                got, want = got + (m.cross_mode,), want + (cross,)
            check(not m.immutable and got == want, "r3-8: tone pair %#06x/%#06x shows %r, got %r" % (tx, rx, want, got))
    run()
    global failures, QUIET
    saved, before = chirp_common.split_tone_decode, failures
    chirp_common.split_tone_decode = lambda *a, **k: None
    QUIET = True
    try:
        run()
        caught = failures > before
    finally:
        chirp_common.split_tone_decode = saved
        failures, QUIET = before, False
    check(caught, "r3-8: a tone mapping that does nothing fails this test")


# ── file paths (blocker r3-4): the input is never written, an existing output is replaced whole or not at all ──

class Fail:
    """os.write that writes `after` bytes in all, then fails with ENOSPC (a disk that fills mid-write)"""

    def __init__(self, after):
        self.after, self.done, self.real = after, 0, os.write

    def __call__(self, fd, data):
        if self.done >= self.after:
            raise OSError(28, "No space left on device")
        n = self.real(fd, bytes(data)[:max(1, min(len(data), self.after - self.done))])
        self.done += n
        return n


def read_or_none(p):
    try:
        with open(p, "rb") as f:
            return f.read()
    except OSError:
        return None


def snapshot(d):
    """{name: (kind, bytes or link target)} of a directory"""
    out = {}
    for name in sorted(os.listdir(d)):
        p = os.path.join(d, name)
        if os.path.islink(p):
            out[name] = ("link", os.readlink(p))
        else:
            out[name] = ("file", read_or_none(p), os.stat(p).st_ino)
    return out


def import_inproc(src, dst, fail=None):
    """The importer's main() in this process, so a write failure can be injected"""
    import io
    import contextlib
    saved = cc.os.write
    if fail:
        cc.os.write = fail
    try:
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = cc.main(["--make-img", "--radio", FIRST, src, dst])
    finally:
        cc.os.write = saved
    return rc, buf.getvalue()


def test_r3_file_paths():
    import random
    flat = bytes(fuzz_base())
    want_img = cc.make_img(flat, FIRST)[0]
    old = b"OLD IMAGE " * 300
    rnd = random.Random(int(os.environ.get("CHIRP_FUZZ_SEED", "597")) + 4)
    n_cases = int(os.environ.get("CHIRP_PATH_FUZZ_N", "60"))
    fixed = [  # (source name, what sits where, fail after n bytes or None, expect success)
        ("out.img.tmp", {}, None, True),			# the review's case: the input named like the old staging file
        ("in.bin", {"out.img.tmp": "symlink-src"}, None, True),
        ("in.bin", {"out.img.tmp": "hardlink-src"}, None, True),
        ("in.bin", {"out.img": "symlink-src"}, None, False),
        ("in.bin", {"out.img": "hardlink-src"}, None, False),
        ("in.bin", {"out.img": "old"}, 2048, False),		# ENOSPC after 2048 bytes: the old output stays
        ("in.bin", {"out.img": "old"}, None, False),		# round 5: an existing output is never written over
        ("in.bin", {}, 2048, False),			# ENOSPC on a new output: no file is left
    ]
    cases = list(fixed)
    for _ in range(n_cases):
        src = rnd.choice(("in.bin", "out.img.tmp", "out.img.part", ".out.img.x.part"))
        layout = {}
        for name in ("out.img", "out.img.tmp", ".out.img.tmp", "out.img.part"):
            if name != src and rnd.random() < 0.4:
                layout[name] = rnd.choice(("old", "symlink-src", "hardlink-src", "symlink-old"))
        fail = rnd.choice((None, None, 0, 1, 2048, len(want_img) - 1))
        cases.append((src, layout, fail, fail is None and "out.img" not in layout))
    for i, (src_name, layout, fail, ok) in enumerate(cases):
        d = tempfile.mkdtemp(dir=TMP)
        src = os.path.join(d, src_name)
        open(src, "wb").write(flat)
        if any(v == "symlink-old" for v in layout.values()):
            open(os.path.join(d, "other.bin"), "wb").write(old)
        for name, what in layout.items():
            p = os.path.join(d, name)
            if what == "old":
                open(p, "wb").write(old)
            elif what == "symlink-src":
                os.symlink(src, p)
            elif what == "hardlink-src":
                os.link(src, p)
            elif what == "symlink-old":
                os.symlink(os.path.join(d, "other.bin"), p)
        before = snapshot(d)
        dst = os.path.join(d, "out.img")
        rc, text = import_inproc(src, dst, Fail(fail) if fail is not None else None)
        after = snapshot(d)
        what = "r3-4 case %d (%s, %r, fail %r)" % (i, src_name, layout, fail)
        check(read_or_none(src) == flat, "%s: the input is unchanged" % what)
        check((rc == 0) == ok, "%s: %s (%r)" % (what, "written" if ok else "refused", text))
        for name, v in before.items():
            if name != "out.img":
                check(after.get(name) == v, "%s: %s is untouched" % (what, name))
        if ok:
            check(read_or_none(dst) == want_img and not os.path.islink(dst), "%s: the output is the whole image" % what)
        else:
            check(after.get("out.img") == before.get("out.img"), "%s: the output is as it was" % what)
        check(set(after) <= set(before) | {"out.img"}, "%s: no file is left behind (%r)" % (what, sorted(set(after) - set(before))))
    # the CLI too, with the review's names
    d = tempfile.mkdtemp(dir=TMP)
    src = os.path.join(d, "OUT.img.tmp")
    open(src, "wb").write(flat)
    r = run_importer("--make-img", "--radio", FIRST, src, os.path.join(d, "OUT.img"))
    check(r.returncode == 0 and read_or_none(src) == flat, "r3-4: the CLI leaves an input named OUT.img.tmp in place (%r)" % r.stdout)
    if not cc.HAVE_CHIRP:
        return
    from chirp import errors, memmap
    radio = find_class(cc.row_model(ROW))(memmap.MemoryMapBytes(flat))
    for fail in (0, 2048, len(flat), None):
        for existing in (True, False):
            if fail is None and not existing:
                continue
            d = tempfile.mkdtemp(dir=TMP)
            dst = os.path.join(d, "keep.img")
            if existing:
                open(dst, "wb").write(old)
            saved = cc.os.write
            if fail is not None:
                cc.os.write = Fail(fail)
            try:
                radio.save(dst)
                raised = False
            except errors.RadioError:
                raised = True
            finally:
                cc.os.write = saved
            check(raised and (open(dst, "rb").read() == old and os.listdir(d) == ["keep.img"] if existing else
                              os.listdir(d) == []),
                  "r3-4: Save As %s that fails after %r bytes leaves %s and nothing beside it" % (
                      "over a file" if existing else "to a new name", fail, "the old file whole" if existing else "no file"))
    # Save As over the file it was opened from, and through a link to another image
    d = tempfile.mkdtemp(dir=TMP)
    p = os.path.join(d, "same.img")
    open(p, "wb").write(want_img)
    rd = find_class(cc.row_model(ROW))(p)
    other = os.path.join(d, "other.img")
    open(other, "wb").write(old)
    link = os.path.join(d, "link.img")
    os.symlink(other, link)
    try:
        rd.save(link)
        check(False, "r3-4: Save As to a link is refused (the name is taken)")
    except errors.RadioError:
        pass
    check(open(other, "rb").read() == old and os.path.islink(link), "r3-4: Save As to a link never writes through it")


def test_r3_table_span():
    """The driver's generated table is found by one rule, shared by the generator and check_generic (blocker r3-7)"""
    sys.path.insert(0, os.path.join(ROOT, "tools"))
    import crucible_chirp_radios as gen
    good = "head\n" + gen.BEGIN + "x\n" + gen.END + "tail\n"
    check(gen.table_span(good) is not None, "r3-7: one exact block is found")
    for what, text in (("a bare start marker before it", '"""\ngenerated: tools/crucible_chirp_radios.py; fake\n"""\n' + good),
                       ("an indented copy of the start", "    " + gen.BEGIN + good),
                       ("a second block", good + gen.BEGIN + "y\n" + gen.END),
                       ("an end marker before it", "end generated\n" + good),
                       ("no end", "head\n" + gen.BEGIN + "x\n")):
        check(gen.table_span(text) is None, "r3-7: %s is ambiguous" % what)



# ── round 4: each blocker of the fourth review ──

def test_r4_save_source():
    """Save As never replaces the file the image was opened from, by its name, a link or a hard link, so a change made
    there since (another writer's DMR record) survives (blocker r4-1)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import directory, errors
    flat = bytearray(blank_flat())
    put_channel(flat, 1, record("WasFm"))
    put_area(flat, [])
    d = tempfile.mkdtemp(dir=TMP)
    src = os.path.join(d, "radio.img")
    open(src, "wb").write(cc.make_img(bytes(flat), FIRST)[0])
    rd = directory.get_radio_by_image(src)
    # another writer makes slot 1 DMR on disk: the mode byte at the literal address
    at = spec_channel(1)[2] + 0x18
    raw = bytearray(open(src, "rb").read())
    raw[at] = 1
    open(src, "wb").write(bytes(raw))
    os.symlink(src, os.path.join(d, "sym.img"))
    os.link(src, os.path.join(d, "hard.img"))
    for name in ("radio.img", "sym.img", "hard.img", "./radio.img"):
        try:
            rd.save(os.path.join(d, name))
            refused = False
        except errors.RadioError:
            refused = True
        check(refused and open(src, "rb").read()[at] == 1,
              "r4-1: Save As onto the opened file (%s) is refused and the DMR byte stays" % name)
    # the source replaced under its name by a rename (another tool's atomic save): still the source
    tmp = os.path.join(d, "new.img")
    open(tmp, "wb").write(bytes(raw))
    os.replace(tmp, src)
    try:
        rd.save(src)
        check(False, "r4-1: Save As onto a source replaced by rename is refused")
    except errors.RadioError:
        pass
    check(open(src, "rb").read()[at] == 1, "r4-1: the replaced source keeps its DMR byte")
    out = os.path.join(d, "copy.img")
    rd.save(out)
    check(open(out, "rb").read()[:len(flat)] == bytes(flat), "r4-1: Save As to a new name writes the image as read")


def test_r4_system_fallback():
    """The reviewer's image: system 1 (key 0x0100) names FM slot 1 as its fallback with a matching check, and a live
    Tier III tag puts DMR slot 2 on that system with no fallback of its own. Slot 1 is locked (blocker r4-2)"""
    f = blank_flat()
    fb, t3 = record("Fallback"), record("T3", mode=1, rx_only=True)
    put_channel(f, 1, fb)
    put_channel(f, 2, t3)
    put_channel(f, 3, record("Plain"))
    t3tag = (tag_key(2), bytes([1, 0]) + struct.pack("<H", cc.name_check(t3[:16])) + bytes([0x03]))
    put_area(f, [system_entry(0, 1, cc.name_check(fb[:16])), t3tag])
    cp = cp_of(f)
    check(cp.settings_reason() is None, "r4-2: the area is canonical (%r)" % cp.settings_reason())
    check(cp.lock_reason(1) is not None and "fallback" in cp.lock_reason(1), "r4-2: a system's fallback is locked (%r)" % cp.lock_reason(1))
    check(cp.lock_reason(2) is not None and cp.lock_reason(3) is None, "r4-2: the trunked channel is locked, an unrelated FM one is not")
    fa = editor_facts([bytes(f)])
    if fa:
        check(fa[0]["systems"] == [{"key": 0x0100, "fbChan": 1, "fbCheck": cc.name_check(fb[:16])}],
              "r4-2: the editor reads system 1 with fallback 1 (%r)" % fa[0]["systems"])
        check(oracle(fa[0], 1, registry_tx_bands(ROW)) == "fallback", "r4-2: the oracle agrees")
    # a system's fallback is unknown when its record is too short to hold it: every channel locked
    g = bytearray(f)
    k, v = system_entry(0, 1, 0)
    put_area(g, [(k, v[:9]), t3tag])
    check(cp_of(g).lock_reason(3) is not None, "r4-2: a short system record locks the image (%r)" % cp_of(g).lock_reason(3))
    # no system (type 0) names no fallback
    g = bytearray(f)
    put_area(g, [(k, bytes([0]) + v[1:])])
    check(cp_of(g).lock_reason(1) is None, "r4-2: a typeless system record names no fallback")
    if cc.HAVE_CHIRP:
        from chirp import memmap
        m = find_class(cc.row_model(ROW))(memmap.MemoryMapBytes(bytes(f))).get_memory(1)
        check(m.mode == "DMR" and set(cc.LOCKED_FIELDS) <= set(m.immutable), "r4-2: CHIRP shows the fallback immutable")


def test_r4_zone_layout():
    """Layout byte 0x806F above 4 is the 16-channel zone layout, with zones in use or not (blocker r4-3)"""
    f = blank_flat()
    put_channel(f, 1, record("Plain"))
    put_area(f, [])
    for byte, ok in ((0, True), (4, True), (5, False), (0xFF, False)):
        g = bytearray(f)
        g[0x806F] = byte
        check(not any(g[0x8010:0x8019]), "r4-3: no zone bit is set")
        check((cp_of(g).lock_reason(1) is None) == ok, "r4-3: layout byte %#x leaves channel 1 %s (%r)" % (
            byte, "editable" if ok else "locked", cp_of(g).lock_reason(1)))
        fa = editor_facts([bytes(g)])
        if fa:
            check((oracle(fa[0], 1, registry_tx_bands(ROW)) == "plain") == ok, "r4-3: the editor's zone layout agrees (%#x)" % byte)


def csv_fixture():
    """Plain FM channels that exercise every CHIRP CSV column: duplex, offset, tones, bandwidth, both skip bits"""
    rows = []
    f = blank_flat()

    def add(n, name, rx, tx=None, txw=0xFFFF, rxw=0xFFFF, wide=True, rx_only=False, flag4=0):
        r = bytearray(record(name, rx=rx, wide=wide, rx_only=rx_only))
        r[0x14:0x18] = bcd((tx or rx) // 10)
        struct.pack_into("<HH", r, 0x20, rxw, txw)
        r[0x33] |= flag4
        put_channel(f, n, bytes(r))
        rows.append(n)
    add(1, "Simplex", 146520000)
    add(2, "Plus", 147000000, 147600000, txw=0x1000)
    add(3, "Minus", 442000000, 437000000, txw=0x1000, rxw=0x1000)
    add(4, "Split", 146520000, 446000000)
    add(5, "Wide76", 400500000, 476500000)		# 76 MHz apart in one band: the editor says +, not split
    add(6, "RxOnly", 162550000, rx_only=True)
    add(7, "Narrow", 446000000, wide=False)
    add(8, "AllSkip", 146400000, flag4=0x10)	# scan skip: CHIRP's S
    add(9, "ZoneSkip", 146420000, flag4=0x20)	# the zone scan's own skip: not CHIRP's
    add(10, "Both", 146440000, flag4=0x30)
    add(11, "Dcs", 446100000, txw=0x8023, rxw=0x8023)
    add(12, "DcsInv", 446200000, txw=0xC023, rxw=0x8023)
    add(13, "Cross", 446300000, txw=0x0885, rxw=0x8754)
    add(14, "RxTone", 446400000, rxw=0x0885)
    add(15, "TxDcs", 446500000, txw=0x8263)
    put_area(f, [])
    return f, rows


def test_r4_csv_export():
    """Each editable channel as CHIRP shows it carries what the Codeplug Editor's CHIRP CSV export (chirp.js) says,
    column by column; Skip is the all-scan bit 0x10 (blocker r4-5). A power without watts shows its label, with the
    label in the comment (blocker r4-4). CHIRP's own export of these channels is refused (test_r5_export)"""
    f, rows = csv_fixture()
    cp = cp_of(f)
    check(cp.channel(8).skip and not cp.channel(9).skip and cp.channel(10).skip, "r4-5: skip reads bit 0x10, not the zone bit 0x20")
    if not cc.HAVE_CHIRP:
        return
    from chirp import memmap
    cls = find_class(cc.row_model(ROW))
    rd = cls(memmap.MemoryMapBytes(bytes(f)))
    check([rd.get_memory(n).skip for n in (8, 9, 10)] == ["S", "", "S"], "r4-5: CHIRP's Skip shows S for 0x10 only")
    node = shutil.which("node")
    if not node:
        return
    p = os.path.join(TMP, "csv.bin")
    open(p, "wb").write(bytes(f))
    editor = json.loads(subprocess.run([node, os.path.join(ROOT, "site", "tests", "chirpclassify.mjs"), "--csv", p],
                                       capture_output=True, text=True, check=True, cwd=ROOT).stdout)[p]
    for n in rows:
        m = rd.get_memory(n)
        check(not m.immutable or m.immutable == [], "csv: channel %d is editable" % n)
        got = m
        e = editor.get(str(n))
        check(e is not None, "csv: the editor exports channel %d" % n)
        if e is None:
            continue
        mhz = lambda hz: "%.6f" % (hz / 1e6)
        cols = {"Name": got.name, "Frequency": mhz(got.freq), "Duplex": got.duplex, "Mode": got.mode, "Skip": got.skip,
                "Tone": got.tmode}
        if got.duplex in ("+", "-", "split"):
            cols["Offset"] = mhz(got.offset)
        if got.tmode == "Tone" or (got.tmode == "Cross" and got.cross_mode.startswith("Tone")):	# TSQL reads cTone
            cols["rToneFreq"] = "%.1f" % got.rtone
        if got.tmode == "TSQL" or (got.tmode == "Cross" and got.cross_mode.endswith("Tone")):
            cols["cToneFreq"] = "%.1f" % got.ctone
        if got.tmode == "DTCS" or (got.tmode == "Cross" and "DTCS" in got.cross_mode):
            cols["DtcsPolarity"] = got.dtcs_polarity
            if got.tmode == "DTCS" or got.cross_mode.startswith("DTCS"):
                cols["DtcsCode"] = "%03d" % got.dtcs
        if got.tmode == "Cross":
            cols["CrossMode"] = got.cross_mode
            if got.cross_mode.endswith("DTCS"):
                cols["RxDtcsCode"] = "%03d" % got.rx_dtcs
        for col, v in cols.items():
            check(e[col] == v, "csv: channel %d %s is the editor's %r, CHIRP's export says %r" % (n, col, e[col], v))
    # power: a label with watts exports those watts; one without carries the label in the comment
    for row in cc.RADIOS:
        klass = find_class(cc.row_model(row))
        g = bytearray(blank_flat())
        put_area(g, [])
        for byte in (0, 1, 10):
            r = bytearray(record("Pw"))
            r[0x19] = byte
            put_channel(g, 1, bytes(r))
            rdp = klass(memmap.MemoryMapBytes(bytes(g)))
            m = rdp.get_memory(1)
            label = "Radio" if byte == 0 else registry_label(row, ([l for l in range(len(row["power"]))] and
                                                                     cc.power_level(byte, len(row["power"]), row["power_bytes"])), 146520000)
            got = m
            check(str(m.power) == label, "r4-4: %s byte %d shows %s (%r)" % (row["board_name"], byte, label, m.power))
            if byte and label_watts(label) is not None:
                check(not m.comment, "r4-4: %s byte %d (%s) needs no comment" % (row["board_name"], byte, label))
            else:
                check(label in (got.comment or "") and "no watts" in got.comment,
                      "r4-4: %s byte %d: the exported comment names %s (%r)" % (row["board_name"], byte, label, got.comment))
    # a locked row says why in its comment, so an export of it never reads as an ordinary channel
    h = bytearray(blank_flat())
    put_channel(h, 1, record("Dmr", mode=1))
    put_area(h, [])
    m = cls(memmap.MemoryMapBytes(bytes(h))).get_memory(1)
    check(m.comment.startswith("Locked: ") and "DMR" in m.comment, "r4-4: a locked row's comment gives the reason (%r)" % m.comment)



# ── round 5: each blocker of the fifth review ──

def chirp_method(name):
    """A method of CHIRP's memory editor (chirp/wxui/memedit.py), its source run unchanged in this process, with wx
    left out: the caller gives it a stand-in for the grid. None when this CHIRP has no such file"""
    import ast
    import logging
    import chirp
    path = os.path.join(os.path.dirname(os.path.abspath(chirp.__file__)), "wxui", "memedit.py")
    if not os.path.exists(path):
        return None
    from chirp import chirp_common, import_logic
    from chirp.drivers import generic_csv
    fn = next(n for n in ast.walk(ast.parse(open(path).read())) if isinstance(n, ast.FunctionDef) and n.name == name)
    ns = {"LOG": logging.getLogger("memedit"), "_": str, "chirp_common": chirp_common, "import_logic": import_logic,
          "generic_csv": generic_csv}
    exec(compile(ast.Module(body=[fn], type_ignores=[]), path, "exec"), ns)
    return ns[name]


def r5_image():
    """Plain FM at a numbered level and at the radio's own power, a locked DMR repeater (442.500 receive, 432.500
    transmit), an FM record with a live P25 tag, and empty slots"""
    f = bytearray(blank_flat())
    put_channel(f, 1, record("FmLevel")[:0x19] + bytes([1]) + record("FmLevel")[0x1A:])
    put_channel(f, 2, record("FmRadio"))			# power byte 0: the radio's own power
    rpt = bytearray(record("DmrRpt", rx=442500000, mode=1))
    rpt[0x14:0x18] = bcd(432500000 // 10)
    put_channel(f, 3, bytes(rpt))
    p25 = record("P25Tag")
    put_channel(f, 4, p25)
    put_area(f, [tag(4, p25, 2, 0x03)])
    return bytes(f)


def test_r5_export():
    """CHIRP's File > Export (memedit._export_to_file, run as CHIRP has it) never writes a file from a Crucible image:
    not over the image through a link or a .csv name (blocker r5-1), not with a made-up 50 W (r5-3), not with locked
    rows as editable DMR rows (r5-4), whatever rows are selected. Copying rows out and importing them into another
    radio are refused the same way. A locked repeater shows its real duplex and offset"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common, directory, errors, import_logic
    from chirp.drivers import generic_csv
    from types import SimpleNamespace
    import pickle
    flat = r5_image()
    cp = cp_of(flat)
    check(cp.lock_reason(1) is None and cp.lock_reason(2) is None and cp.locked(3) and cp.locked(4),
          "r5: the fixture has two plain FM channels and two locked ones")
    d = tempfile.mkdtemp(dir=TMP)
    # the importer writes .img files only: a CSV name would put CHIRP's Export default on the image
    for name in ("image.csv", "image", ".img", "image.img.csv"):
        r = run_importer("--make-img", "--radio", FIRST, _r5_bin(d, flat), os.path.join(d, name))
        check(r.returncode != 0 and not os.path.lexists(os.path.join(d, name)), "r5-1: the importer refuses the output %r (%r)" % (name, r.stdout))
    src = os.path.join(d, "source.img")
    r = run_importer("--make-img", "--radio", FIRST, _r5_bin(d, flat), src)
    check(r.returncode == 0, "r5: the importer writes source.img (%r)" % r.stdout)
    raw = open(src, "rb").read()
    radio = directory.get_radio_by_image(src)
    rpt = radio.get_memory(3)
    check(rpt.duplex == "-" and rpt.offset == 10000000 and rpt.freq == 442500000,
          "r5-4: the locked repeater shows 442.500 with - 10 MHz, not simplex (%r %r)" % (rpt.duplex, rpt.offset))
    check(set(cc.LOCKED_FIELDS) <= set(rpt.immutable), "r5-4: the locked repeater stays immutable")
    export = chirp_method("_export_to_file")
    n_rows = 8
    cache = {i: radio.get_memory(i + 1) for i in range(n_rows)}
    os.symlink(src, os.path.join(d, "linked.csv"))
    if export is not None:
        for target, rows, what in (("plain.csv", [], "every row"), ("linked.csv", [], "every row through a link to the image"),
                                   ("empty.csv", [5, 6], "empty rows only"), ("locked.csv", [2, 3], "the locked rows"),
                                   ("fm.csv", [0, 1], "the plain FM rows"), ("one.csv", [0], "one plain row")):
            grid = SimpleNamespace(GetSelectedRows=lambda rows=rows: list(rows), GetNumberRows=lambda: n_rows)
            state = SimpleNamespace(_grid=grid, _memory_cache=cache, _features=radio.get_features())
            path = os.path.join(d, target)
            existed = os.path.lexists(path)
            try:
                export(state, path)
                refused = False
            except errors.RadioError:
                refused = True
            check(refused, "r5-1/3/4: File > Export of %s is refused" % what)
            check(open(src, "rb").read() == raw, "r5-1: the image is unchanged after Export of %s" % what)
            if existed:
                check(os.path.islink(path), "r5-1: the link is still a link")
            else:
                check(not os.path.exists(path), "r5-3: Export of %s writes no file (no 50 W, no DMR row)" % what)
    else:
        print("# chirpDriverTest: this CHIRP has no wxui/memedit.py; Export is checked through import_logic only")
    # the same refusal at each step Export, copy and paste take
    csv = generic_csv.CSVRadio(None, max_memory=10)
    for i in range(n_rows):
        m = cache[i]
        for step, run in (("CSVRadio.set_memory", lambda: csv.set_memory(m)),
                          ("TSVRadio.set_memory (copy as text)", lambda: generic_csv.TSVRadio(None).set_memory(m.dupe())),
                          ("pickle (copy)", lambda: pickle.dumps({"mems": [m]})),
                          ("import_mem (export)", lambda: import_logic.import_mem(csv, radio.get_features(), m, mem_cls=chirp_common.Memory)),
                          ("import_mem (paste, import)", lambda: import_logic.import_mem(_r5_dest(), radio.get_features(), m))):
            if m.empty and step.startswith("import_mem"):
                continue		# CHIRP imports no empty row
            try:
                run()
                check(False, "r5: %s of row %d is refused" % (step, i + 1))
            except errors.RadioError:
                pass
        check(str(m.power) != "" or m.empty, "r5: row %d shows its power label (%r)" % (i + 1, m.power))
    check(str(cache[1].power) == "Radio" and "Radio" in cache[1].comment, "r5-3: the radio's own power shows as Radio, no watts")


def _r5_bin(d, flat):
    p = os.path.join(d, "in.bin")
    if not os.path.exists(p):
        open(p, "wb").write(flat)
    return p


def _r5_dest():
    """A destination radio with discrete power levels and DMR, as paste and File > Import see one"""
    from chirp import chirp_common

    class Dest(chirp_common.FileBackedRadio):
        VENDOR, MODEL = "Test", "Dest"

        def __init__(self):
            pass

        def get_features(self):
            rf = chirp_common.RadioFeatures()
            rf.memory_bounds = (1, 100)
            rf.valid_modes = ["FM", "NFM", "DMR"]
            rf.valid_power_levels = [chirp_common.PowerLevel("Lo", watts=1), chirp_common.PowerLevel("Hi", watts=5)]
            rf.valid_bands = [(100000000, 500000000)]
            return rf

        def get_memory(self, n):
            return chirp_common.Memory(n, True)
    return Dest()


def test_r5_second_save_as():
    """A second Save As in the same tab never replaces the file the first one wrote (CHIRP moves the tab to it), so a
    change made there since survives (blocker r5-2). Save As writes new files only (test_r6_no_links for disks without
    hard links)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import directory, errors
    flat = r5_image()
    d = tempfile.mkdtemp(dir=TMP)
    a = os.path.join(d, "a.img")
    open(a, "wb").write(cc.make_img(flat, FIRST)[0])
    radio = directory.get_radio_by_image(a)
    b = os.path.join(d, "b.img")
    radio.save(b)
    at = spec_channel(1)[2] + 0x18		# slot 1's mode byte, at its literal address
    nm = spec_channel(3)[2]			# slot 3's name
    raw = bytearray(open(b, "rb").read())
    raw[at] = 1
    raw[nm:nm + 6] = b"Edited"
    open(b, "wb").write(bytes(raw))
    try:
        radio.save(b)
        check(False, "r5-2: a second Save As onto b.img is refused")
    except errors.RadioError:
        pass
    after = open(b, "rb").read()
    check(after[at] == 1 and after[nm:nm + 6] == b"Edited", "r5-2: the edits in b.img survive (mode %d)" % after[at])
    os.symlink(b, os.path.join(d, "c.img"))
    try:
        radio.save(os.path.join(d, "c.img"))
        check(False, "r5-2: Save As through a link to b.img is refused")
    except errors.RadioError:
        pass
    check(open(b, "rb").read() == after, "r5-2: b.img is unchanged after a Save As through a link")
    radio.save(os.path.join(d, "new.img"))
    check(open(os.path.join(d, "new.img"), "rb").read()[:len(flat)] == flat, "r5-2: Save As to a new name writes the image read")


# ── round 6: each blocker of the sixth review ──

class _Wx:
    """The few wx names CHIRP's copy and paste methods touch, without wx: dialogs answer Yes"""
    class Dialog:
        def __init__(self, *a, **k):
            pass

        def SetExtendedMessage(self, m):
            pass

        def ShowModal(self):
            return 1

    class Composite(list):
        Add = list.append

    class Custom:
        def __init__(self, *a):
            pass

        def SetData(self, data):
            self.data = data

    class Text:
        def __init__(self, text):
            self.text = text


def chirp_methods(*names):
    """CHIRP's memory editor methods by name, run from its source as chirp_method does, with the wx stand-ins"""
    import ast
    import logging
    import types
    import chirp
    from chirp import chirp_common, directory, errors, import_logic
    from chirp.drivers import generic_csv
    path = os.path.join(os.path.dirname(os.path.abspath(chirp.__file__)), "wxui", "memedit.py")
    if not os.path.exists(path):
        return None
    tree = ast.parse(open(path).read())
    wx = types.SimpleNamespace(DataObjectComposite=_Wx.Composite, CustomDataObject=_Wx.Custom, TextDataObject=_Wx.Text,
                               MessageDialog=_Wx.Dialog, ID_YES=1, ID_NO=0, ID_OK=1, YES_NO=1, ICON_WARNING=2, NO_DEFAULT=4,
                               YES=1, NO=2, YES_DEFAULT=4, ICON_ERROR=8, PostEvent=lambda *_: None,
                               propgrid=types.SimpleNamespace(EnumProperty=lambda *a: a))
    common = types.SimpleNamespace(CHIRP_DATA_MEMORY=0, EditorChanged=lambda *_: None)
    import pickle
    log = logging.getLogger("chirpDriverTest.memedit")
    log.disabled = True			# CHIRP logs each refused row with its traceback; the checks say what matters
    ns = {"LOG": log, "_": str, "chirp_common": chirp_common, "import_logic": import_logic,
          "generic_csv": generic_csv, "directory": directory, "errors": errors, "wx": wx, "common": common,
          "pickle": pickle}
    out = []
    for name in names:
        owner, _dot, name = name.rpartition(".")		# "Class.method": that class's own method
        scope = next(n for n in tree.body if isinstance(n, ast.ClassDef) and n.name == owner) if owner else tree
        fn = next(n for n in ast.walk(scope) if isinstance(n, ast.FunctionDef) and n.name == name)
        fn.decorator_list = []
        exec(compile(ast.Module(body=[fn], type_ignores=[]), path, "exec"), ns)
        out.append(ns[name])
    return out


def r6_image():
    """Slot 1 a locked receive-only DMR channel at the radio's own power, slot 2 empty (a gap), slot 3 plain FM, slot 4
    a DMR channel with an unread power byte"""
    f = bytearray(blank_flat())
    put_channel(f, 1, record("DmrRxOnly", mode=1, rx_only=True))
    put_channel(f, 3, record("PlainFm")[:0x19] + bytes([1]) + record("PlainFm")[0x1A:])
    put_channel(f, 4, record("DmrNoPower", mode=1)[:0x19] + bytes([0xFF]) + record("DmrNoPower", mode=1)[0x1A:])
    put_area(f, [])
    return bytes(f)


def r6_radio():
    from chirp import directory
    d = tempfile.mkdtemp(dir=TMP)
    p = os.path.join(d, "r6.img")
    open(p, "wb").write(cc.make_img(r6_image(), FIRST)[0])
    return directory.get_radio_by_image(p)


def r6_dest(levels):
    """An offline destination radio with DMR and the given power levels, holding "Existing" in slot 2"""
    from chirp import chirp_common

    class Dest(chirp_common.FileBackedRadio):
        VENDOR, MODEL = "Test", "Destination"

        def __init__(self):
            self.rf = chirp_common.RadioFeatures()
            self.rf.memory_bounds = (1, 6)
            self.rf.valid_modes = ["FM", "NFM", "DMR"]
            self.rf.valid_bands = [(136000000, 174000000)]
            self.rf.valid_duplexes = ["", "+", "-", "split", "off"]
            self.rf.valid_power_levels = levels
            self.mems = {n: chirp_common.Memory(n, True) for n in range(1, 7)}
            self.mems[2] = chirp_common.Memory(2)
            self.mems[2].name, self.mems[2].freq = "Existing", 146540000

        def get_features(self):
            return self.rf

        def get_memory(self, n):
            return self.mems[n].dupe()

        def set_memory(self, mem):
            self.mems[mem.number] = mem

        def erase_memory(self, n):
            self.mems[n] = chirp_common.Memory(n, True)
    return Dest()


def r6_import_all(dst, src, import_all, paste):
    """CHIRP's File > Import (memedit_import_all and _cb_paste_memories as CHIRP has them) of src into dst. True when
    CHIRP stopped with an error"""
    import contextlib
    from types import SimpleNamespace
    from chirp import errors
    ed = SimpleNamespace(is_sorted=False, _radio=dst, _features=dst.get_features(),
                         _memory_cache={n - 1: dst.get_memory(n) for n in sorted(dst.mems)},
                         mem2row=lambda n: n - 1, row2mem=lambda r: r + 1, set_memory=dst.set_memory,
                         erase_memory=dst.erase_memory, undo_context=lambda _t: contextlib.nullcontext(), GetId=lambda: 0)
    ed._cb_paste_memories = lambda *a, **k: paste(ed, *a, **k)
    try:
        import_all(ed, src)
        return False
    except errors.RadioError:
        return True


def test_r6_portable_copy():
    """Copy portable (memedit.cb_copy_getdata, portable) of any row gives no text: a locked receive-only DMR row would
    paste as editable simplex FM (blocker r6-1). Other drivers' memories still format"""
    if not cc.HAVE_CHIRP:
        return
    from types import SimpleNamespace
    from chirp import chirp_common, errors
    rd = r6_radio()
    m1 = rd.get_memory(1)
    check(m1.mode == "DMR" and m1.duplex == "off" and m1.immutable, "r6-1: slot 1 is a locked receive-only DMR row")
    plain = chirp_common.Memory(5)
    plain.freq = 146520000
    check(chirp_common.mem_to_text(plain) == "[146.520000]", "r6-1: another driver's memory still formats (%r)" % chirp_common.mem_to_text(plain))
    meths = chirp_methods("cb_copy_getdata")
    for n in (1, 3, 4):
        m = rd.get_memory(n)
        for what, run in (("mem_to_text", lambda: chirp_common.mem_to_text(m)),
                          ("mem_to_text of a copy", lambda: chirp_common.mem_to_text(m.dupe()))):
            try:
                run()
                check(False, "r6-1: %s of slot %d is refused" % (what, n))
            except errors.RadioError:
                pass
        if meths:
            ed = SimpleNamespace(get_selected_rows_safe=lambda: [0], row2mem=lambda _r, n=n: n,
                                 synchronous_get_memory=rd.get_memory, _radio=rd, GetId=lambda: 0)
            for portable in (True, False):
                try:
                    data = meths[0](ed, portable=portable)
                    texts = [x.text for x in data if isinstance(x, _Wx.Text)]
                    natives = [x for x in data if isinstance(x, _Wx.Custom)]
                    check(portable is False and not texts and not natives,
                          "r6-1: Copy%s of slot %d gives no clipboard data (%r)" % (" portable" if portable else "", n, texts))
                except errors.RadioError:
                    pass


def test_r6_import_gap():
    """File > Import of a Crucible image changes no destination channel: the gap at slot 2 used to erase the
    destination's slot 2 while every occupied row was refused (blocker r6-2), into a radio with power levels and into
    CHIRP's CSV"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common
    from chirp.drivers import generic_csv
    meths = chirp_methods("memedit_import_all", "_cb_paste_memories")
    if not meths:
        print("# chirpDriverTest: this CHIRP has no wxui/memedit.py; File > Import is not checked")
        return
    rd = r6_radio()
    check(rd.get_memory(2).empty and not rd.get_memory(1).empty and not rd.get_memory(3).empty, "r6-2: slot 2 is a gap")
    dst = r6_dest([chirp_common.PowerLevel("Lo", watts=1), chirp_common.PowerLevel("Hi", watts=5)])
    stopped = r6_import_all(dst, rd, *meths)
    check(stopped, "r6-2: File > Import stops with an error")
    check(not dst.mems[2].empty and dst.mems[2].name == "Existing", "r6-2: the destination's slot 2 is still Existing")
    check(all(dst.mems[n].empty for n in (1, 3, 4, 5, 6)), "r6-2: no destination slot took a row")
    csv = generic_csv.CSVRadio(None, max_memory=6)
    row = chirp_common.Memory(2)
    row.freq, row.name = 146540000, "Existing"
    csv.set_memory(row)
    csv.mems = {n: csv.get_memory(n) for n in range(1, 7)}
    stopped = r6_import_all(csv, rd, *meths)
    check(stopped and csv.get_memory(2).name == "Existing" and not csv.get_memory(2).empty,
          "r6-2: an import into CHIRP's CSV keeps its slot 2 (%r)" % csv.get_memory(2).name)


def test_r6_no_power_dest():
    """A destination with DMR and no power levels takes no row: import_logic's no-power branch never reads the power,
    so the row itself refuses to be renumbered or unlocked (blocker r6-3)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import errors, import_logic
    rd = r6_radio()
    for levels_case in ([],):
        dst = r6_dest(levels_case)
        for n in (1, 3, 4):
            m = rd.get_memory(n)
            for what, run in (("import_mem", lambda: import_logic.import_mem(dst, rd.get_features(), m)),
                              ("import_mem of a copy", lambda: import_logic.import_mem(dst, rd.get_features(), m.dupe())),
                              ("renumber", lambda: setattr(m, "number", 9)),
                              ("unlock", lambda: setattr(m, "immutable", []))):
                try:
                    run()
                    check(False, "r6-3: %s of slot %d into a no-power DMR radio is refused" % (what, n))
                except errors.RadioError:
                    pass
        meths = chirp_methods("memedit_import_all", "_cb_paste_memories")
        if meths:
            stopped = r6_import_all(dst, rd, *meths)
            check(stopped and dst.mems[1].empty and dst.mems[3].empty and dst.mems[4].empty and dst.mems[2].name == "Existing",
                  "r6-3: File > Import into a no-power DMR radio changes nothing (%r)" % [(k, v.mode, v.empty) for k, v in dst.mems.items()])
    # the grid's own view still works: a copy for Properties, a frozen copy for validation
    from chirp import chirp_common
    m = rd.get_memory(1)
    check(m.dupe().mode == "DMR" and chirp_common.FrozenMemory(m).mode == "DMR", "r6-3: dupe and FrozenMemory of a row still work")


def test_r6_no_links():
    """A disk without hard links: Save As is refused and touches nothing, even when another program publishes a file
    at the name while it runs; it never writes at the name itself (blocker r6-4). On Windows the name is taken by a
    rename that never replaces"""
    if not cc.HAVE_CHIRP:
        return
    import errno as _errno
    from chirp import errors
    rd = r6_radio()
    flat = r6_image()
    saved_link, saved_rename, saved_mode = cc.os.link, cc.os.rename, getattr(cc, "_RENAME_NO_REPLACE", False)
    theirs = b"ANOTHER EDITOR'S FILE"

    def check_case(what, link=None, rename=None, no_replace=False, expect_ok=False, theirs_at=None):
        d = tempfile.mkdtemp(dir=TMP)
        target = os.path.join(d, "x.img")
        try:
            cc._RENAME_NO_REPLACE = no_replace
            if link:
                cc.os.link = lambda a, b: link(a, b, target)
            if rename:
                cc.os.rename = lambda a, b: rename(a, b, target)
            try:
                rd.save(target)
                ok = True
            except errors.RadioError:
                ok = False
        finally:
            cc.os.link, cc.os.rename, cc._RENAME_NO_REPLACE = saved_link, saved_rename, saved_mode
        check(ok == expect_ok, "r6-4 %s: %s" % (what, "written" if expect_ok else "refused"))
        names = sorted(os.listdir(d))
        if theirs_at:
            check(names == ["x.img"] and open(target, "rb").read() == theirs, "r6-4 %s: the other program's file is whole (%r)" % (what, names))
        elif expect_ok:
            check(names == ["x.img"] and open(target, "rb").read()[:len(flat)] == flat, "r6-4 %s: the new file holds the image" % what)
        else:
            check(names == [], "r6-4 %s: nothing is left (%r)" % (what, names))

    def no_link(a, b, target):
        raise OSError(_errno.ENOTSUP, "no hard links on this disk")

    def race_then_no_link(a, b, target):
        with open(target + ".tmp", "wb") as f:		# another program publishes its file at the name, atomically
            f.write(theirs)
        os.replace(target + ".tmp", target)
        raise OSError(_errno.ENOTSUP, "no hard links on this disk")

    def race_then_link(a, b, target):
        with open(target + ".tmp", "wb") as f:
            f.write(theirs)
        os.replace(target + ".tmp", target)
        return saved_link(a, b)

    def windows_rename(a, b, target):			# Windows: MoveFileEx without REPLACE_EXISTING
        if os.path.lexists(b):
            raise FileExistsError(_errno.EEXIST, "exists", b)
        return saved_rename(a, b)

    def race_then_windows_rename(a, b, target):
        with open(target + ".tmp", "wb") as f:
            f.write(theirs)
        os.replace(target + ".tmp", target)
        return windows_rename(a, b, target)

    check_case("no hard links", link=no_link)
    check_case("no hard links, another program takes the name", link=race_then_no_link, theirs_at=True)
    check_case("hard links, another program takes the name", link=race_then_link, theirs_at=True)
    check_case("Windows rename", rename=windows_rename, no_replace=True, expect_ok=True)
    check_case("Windows rename, another program takes the name", rename=race_then_windows_rename, no_replace=True, theirs_at=True)
    # the review's race: a write to the name itself, another program publishing there meanwhile, then a failed write.
    # The driver never writes at the name, so this write never comes; a driver that did would delete their file
    d = tempfile.mkdtemp(dir=TMP)
    target = os.path.join(d, "x.img")
    real_write, state = cc.os.write, {"published": False}

    def racing_write(fd, data):
        try:
            at_name = os.path.samestat(os.fstat(fd), os.lstat(target))
        except OSError:
            at_name = False
        if at_name and not state["published"]:
            with open(target + ".tmp", "wb") as f:
                f.write(theirs)
            os.replace(target + ".tmp", target)
            state["published"] = True
            raise OSError(_errno.ENOSPC, "No space left on device")
        return real_write(fd, data)
    cc.os.link, cc.os.write = (lambda a, b: no_link(a, b, None)), racing_write
    try:
        rd.save(target)
        check(False, "r6-4: Save As on a disk without hard links is refused")
    except errors.RadioError:
        pass
    finally:
        cc.os.link, cc.os.write = saved_link, real_write
    if state["published"]:
        check(os.path.exists(target) and open(target, "rb").read() == theirs,
              "r6-4: a failed write at the name leaves the other program's file (deleted)")
    check(sorted(os.listdir(d)) == (["x.img"] if state["published"] else []), "r6-4: nothing else is left (%r)" % os.listdir(d))
    # the importer goes the same way
    d = tempfile.mkdtemp(dir=TMP)
    src = os.path.join(d, "in.bin")
    open(src, "wb").write(flat)
    cc.os.link = lambda a, b: no_link(a, b, None)
    try:
        rc, text = import_inproc(src, os.path.join(d, "out.img"))
    finally:
        cc.os.link = saved_link
    check(rc != 0 and sorted(os.listdir(d)) == ["in.bin"], "r6-4: the importer on a disk without hard links writes nothing (%r)" % text)
    # a case-insensitive name of an existing file is taken where the disk says so
    d = tempfile.mkdtemp(dir=TMP)
    open(os.path.join(d, "b.img"), "wb").write(theirs)
    if os.path.exists(os.path.join(d, "B.img")):		# a case-insensitive disk (macOS, Windows default)
        try:
            rd.save(os.path.join(d, "B.img"))
            check(False, "r6-4: Save As to B.img beside b.img on a case-insensitive disk is refused")
        except errors.RadioError:
            pass
        check(open(os.path.join(d, "b.img"), "rb").read() == theirs, "r6-4: b.img is whole")


def test_r6_properties_power():
    """CHIRP's Properties shows a row's own power label (ChirpChoiceColumn.get_propeditor shows the first choice for a
    label that is not one: 1W for Radio), and the Power column is shown on every radio (ChirpMemoryColumn.valid hides
    it when there are no choices) (blocker r6-5)"""
    if not cc.HAVE_CHIRP:
        return
    from types import SimpleNamespace
    from chirp import memmap
    meths = chirp_methods("ChirpChoiceColumn.get_propeditor", "ChirpMemoryColumn.valid")
    for row in cc.RADIOS:
        klass = find_class(cc.row_model(row))
        g = bytearray(blank_flat())
        for byte, mode in ((0, 1), (0, 0), (1, 0), (10, 0), (1, 1), (0xFF, 1)):
            r = bytearray(record("Pw", mode=mode))
            r[0x19] = byte
            put_channel(g, 1, bytes(r))
            put_area(g, [])
            rd = klass(memmap.MemoryMapBytes(bytes(g)))
            m = rd.get_memory(1)
            if byte == 0:
                want = "Radio"
            elif byte == 0xFF:
                want = "Unknown"		# no power the radio defines: the row is locked (round 7: never a level)
            else:
                want = registry_label(row, cc.power_level(byte, len(row["power"]), row["power_bytes"]), 146520000)
            check(want is None or str(m.power) == want, "r6-5: %s byte %d mode %d shows %s (%r)" % (row["board_name"], byte, mode, want, m.power))
            rf = rd.get_features()
            choices = rf.valid_power_levels
            if meths:
                prop = SimpleNamespace(_render_value=lambda mem, v: "" if mem.empty else str(v), value=lambda mem: mem.power,
                                       _choices=choices, _str_choices=[str(x) for x in choices], label="Power", name="power",
                                       _name="power")
                _label, _name, strs, _ids, idx = meths[0](prop, m)
                check(strs[idx] == str(m.power), "r6-5: %s byte %d mode %d: Properties shows %s, the row says %s" % (
                    row["board_name"], byte, mode, strs[idx], m.power))
                check(meths[1](SimpleNamespace(_name="power", _features=rf)), "r6-5: %s shows the Power column" % row["board_name"])
            else:
                check(str(m.power) in [str(x) for x in choices], "r6-5: %s: the row's power is a choice" % row["board_name"])


# ── round 7: each blocker of the seventh review ──

def r7_image():
    """Slot 1 a locked receive-only DMR row (146.520), slot 2 a locked DMR repeater (442.500, 432.500 transmit), slot 3
    plain FM receive only, slot 4 a locked DMR row with the scan skip bit, slot 5 a locked DMR row without it, slot 6 a
    tag only (in-use bit clear, record erased), slot 7 a locked DMR row at power byte 0xFF"""
    f = bytearray(blank_flat())
    put_channel(f, 1, record("DmrRxOnly", mode=1, rx_only=True))
    rpt = bytearray(record("DmrRpt", rx=442500000, mode=1))
    rpt[0x14:0x18] = bcd(432500000 // 10)
    rpt[0x19] = 1
    put_channel(f, 2, bytes(rpt))
    put_channel(f, 3, record("FmRxOnly", rx_only=True))
    sk = bytearray(record("DmrSkip", mode=1))
    sk[0x33] |= 0x10
    put_channel(f, 4, bytes(sk))
    put_channel(f, 5, record("DmrScan", mode=1))
    hp = bytearray(record("DmrFF", mode=1))
    hp[0x19] = 0xFF
    put_channel(f, 7, bytes(hp))
    erased = b"\xff" * 56
    put_area(f, [tag(6, erased, 2, 0x03)])
    return bytes(f)


def test_r7_tx_workflow():
    """View > Use TX Frequency Workflow: the TX Frequency cell of a locked row is locked, and a row that does not
    transmit shows 0.000000, not its receive frequency (blocker r7-1). CHIRP's own column code renders it"""
    if not cc.HAVE_CHIRP:
        return
    from types import SimpleNamespace
    from chirp import memmap
    rd = find_class(cc.row_model(ROW))(memmap.MemoryMapBytes(r7_image()))
    meths = chirp_methods("ChirpFrequencyColumn.value", "ChirpFrequencyColumn._render_value",
                          "ChirpFrequencyColumn.hidden_for", "ChirpMemoryColumn.render_value")
    want = {1: "0.000000", 2: "432.500000", 3: "0.000000"}
    for n, tx in want.items():
        m = rd.get_memory(n)
        if n != 3:
            check("txfreq" in m.immutable, "r7-1: slot %d's TX Frequency cell is locked" % n)
        if meths:
            value, render, hidden, render_value = meths
            col = SimpleNamespace(_name="txfreq", _wants_split=set())
            col.value = lambda mem, col=col: value(col, mem)
            col._render_value = lambda mem, v, col=col: render(col, mem, v)
            col.hidden_for = lambda mem, col=col: hidden(col, mem)
            got = render_value(col, m)
            check(got == tx, "r7-1: slot %d's TX Frequency shows %s, got %s" % (n, tx, got))
            off = SimpleNamespace(_name="offset", _wants_split=set())
            check(render(off, m, m.offset) == ("10.000000" if n == 2 else "0.000000"),
                  "r7-1: slot %d's Offset still shows %s" % (n, render(off, m, m.offset)))
    check(rd.get_memory(1).duplex == "off" and rd.get_memory(3).duplex == "off", "r7-1: receive-only rows say Duplex off")


def test_r7_explicit_class():
    """import_logic.import_mem with mem_cls (a plain CHIRP Memory) into a DMR radio without power levels refuses every
    row, locked or plain, as the default form does (blocker r7-2)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common, errors, import_logic
    from chirp.drivers import generic_csv
    rd = r6_radio()
    dests = (("a DMR radio without power levels", r6_dest([])),
             ("a DMR radio with power levels", r6_dest([chirp_common.PowerLevel("Lo", watts=1)])),
             ("CHIRP's CSV", generic_csv.CSVRadio(None, max_memory=10)))
    for n in (1, 3, 4):
        m = rd.get_memory(n)
        for what, dst in dests:
            for form, kw in (("mem_cls=Memory", {"mem_cls": chirp_common.Memory}), ("the default form", {})):
                try:
                    got = import_logic.import_mem(dst, rd.get_features(), m, **kw)
                    check(False, "r7-2: import_mem (%s) of slot %d into %s is refused (got %s %r)" % (
                        form, n, what, got.mode, got.immutable))
                except errors.RadioError:
                    pass


def test_r7_locked_readouts():
    """A locked row shows the power and scan skip its record holds, and Unknown power where there is no readable
    record or no defined power byte (blockers r7-3, r7-4)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import memmap
    for row in cc.RADIOS:
        rd = find_class(cc.row_model(row))(memmap.MemoryMapBytes(r7_image()))
        top = registry_label(row, len(row["power"]) - 1, 146520000)
        m6 = rd.get_memory(6)
        check(not m6.empty and "freq" in m6.immutable, "r7-3: %s slot 6 (tag only) is a locked row" % row["board_name"])
        check(str(m6.power) == "Unknown" and str(m6.power) != top,
              "r7-3: %s's tag-only slot with an erased record shows Unknown power, not %s (%r)" % (row["board_name"], top, m6.power))
        check("power" in m6.comment and "unknown" in m6.comment, "r7-3: its comment says the power is unknown (%r)" % m6.comment)
        check(str(rd.get_memory(7).power) == "Unknown", "r7-3: %s power byte 0xFF on a locked row is Unknown (%r)" % (
            row["board_name"], rd.get_memory(7).power))
        check(str(rd.get_memory(1).power) == "Radio", "r7-3: %s byte 0 on a locked row is Radio" % row["board_name"])
        want2 = registry_label(row, cc.power_level(1, len(row["power"]), row["power_bytes"]), 432500000)
        check(str(rd.get_memory(2).power) == want2, "r7-3: %s byte 1 on a locked row is %s (%r)" % (row["board_name"], want2, rd.get_memory(2).power))
        m4, m5 = rd.get_memory(4), rd.get_memory(5)
        check(m4.immutable and m4.skip == "S", "r7-4: %s: a locked row with the scan skip bit shows S (%r)" % (row["board_name"], m4.skip))
        check(m5.immutable and m5.skip == "", "r7-4: %s: a locked row without it shows blank (%r)" % (row["board_name"], m5.skip))
        check(m6.skip == "S" and "skip" in m6.comment, "r7-4: %s: the tag-only slot is not scanned, and says so" % row["board_name"])


# ── round 8: each blocker of the eighth review ──

def test_r8_overrides():
    """import_mem with mem_cls and overrides (a plain-int freq, a name) into a DMR radio without power levels refuses
    every row, and a Memory.clone of a row holds none of its fields (blocker r8-1)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common, errors, import_logic
    rd = r6_radio()
    dst = r6_dest([])
    for n in (1, 3, 4):
        m = rd.get_memory(n)
        rx = int(cc.Codeplug.from_flat(r6_image()).channel(n).rx_hz)
        for ov in ({"freq": rx}, {"freq": rx, "name": "Over"}, {"freq": rx, "name": "Over", "power": None, "mode": "DMR"}):
            for kw in ({"mem_cls": chirp_common.Memory}, {}):
                try:
                    got = import_logic.import_mem(dst, rd.get_features(), m, overrides=ov, **kw)
                    check(False, "r8-1: import_mem(%s, overrides=%s) of slot %d is refused (got %s %r)" % (
                        "mem_cls" if kw else "default", sorted(ov), n, got.mode, got.immutable))
                except errors.RadioError:
                    pass
        c = chirp_common.Memory()
        c.clone(m)
        for field in ("freq", "name", "mode", "duplex", "offset", "tmode", "rtone", "power", "skip", "comment"):
            try:
                v = getattr(c, field)
                "%s" % (v,)
                check(False, "r8-1: a clone of slot %d gives no %s (%r)" % (n, field, v))
            except errors.RadioError:
                pass
        check(m.dupe().name == m.name and m.dupe().mode == m.mode and str(m.dupe().power) == str(m.power),
              "r8-1: dupe() of slot %d keeps every field for CHIRP's own grid" % n)
        import copy
        sh = copy.copy(m)
        check(type(sh) is type(m) and sh.name == m.name, "r8-1: copy.copy of slot %d stays a Crucible row" % n)
        try:
            sh.immutable = []
            check(False, "r8-1: copy.copy of slot %d stays sealed" % n)
        except errors.RadioError:
            pass
        for what, run in (("copy.deepcopy", lambda: copy.deepcopy(m)),
                          ("a Memory from vars()", lambda: "%s" % (vars(m)["name"],))):
            try:
                run()
                check(False, "r8-1: %s of slot %d is refused" % (what, n))
            except errors.RadioError:
                pass
    try:
        type(rd)(None)		# Reload Driver in place: rclass(None), then _mmap
        check(False, "r8-1: the class refuses a construction without an image file")
    except errors.RadioError:
        pass


def r8_image(trusted=True):
    """Slot 1: a DMR receive-only stand-in with a live P25 tag that allows transmit (stored TX 147.120); slot 2: an FM
    record that allows transmit, under a live tag (flag bit 1) that inhibits it; slot 3: a DMR record that transmits,
    untagged"""
    f = bytearray(blank_flat())

    def rec(name, mode, rx_only):
        r = bytearray(record(name, mode=mode, rx_only=rx_only))
        r[0x14:0x18] = bcd(147120000 // 10)
        return bytes(r)
    r1, r2, r3 = rec("P25Tx", 1, True), rec("TagNoTx", 0, False), rec("DmrTx", 1, False)
    put_channel(f, 1, r1)
    put_channel(f, 2, r2)
    put_channel(f, 3, r3)
    if trusted:
        put_area(f, [tag(1, r1, 2, 0x01), tag(2, r2, 2, 0x02)])
    else:
        f[0xE000:0xF000] = b"\xff" * 4096
    return bytes(f)


def test_r8_live_tag_tx():
    """Duplex, Offset and TX Frequency show the transmit state the radio uses: a live tag's flag bit 0 in place of the
    record's receive-only bit, and Duplex off with "transmit unknown" when the settings area cannot prove the tags
    (blocker r8-2)"""
    if not cc.HAVE_CHIRP:
        return
    from types import SimpleNamespace
    from chirp import memmap
    cls = find_class(cc.row_model(ROW))
    meths = chirp_methods("ChirpFrequencyColumn.value", "ChirpFrequencyColumn._render_value",
                          "ChirpFrequencyColumn.hidden_for", "ChirpMemoryColumn.render_value")

    def txcell(m):
        value, render, hidden, render_value = meths
        col = SimpleNamespace(_name="txfreq", _wants_split=set())
        col.value = lambda mem: value(col, mem)
        col._render_value = lambda mem, v: render(col, mem, v)
        col.hidden_for = lambda mem: hidden(col, mem)
        return render_value(col, m)
    rd = cls(memmap.MemoryMapBytes(r8_image()))
    m1, m2, m3 = rd.get_memory(1), rd.get_memory(2), rd.get_memory(3)
    check(m1.duplex == "+" and m1.offset == 600000, "r8-2: the live tag allows transmit: + 0.6 MHz (%r %r)" % (m1.duplex, m1.offset))
    check(m2.duplex == "off", "r8-2: the live tag inhibits transmit: Duplex off (%r)" % m2.duplex)
    check(m3.duplex == "+", "r8-2: an untagged DMR record that transmits shows + (%r)" % m3.duplex)
    if meths:
        check(txcell(m1) == "147.120000", "r8-2: TX Frequency of the tag that allows transmit is 147.120000 (%s)" % txcell(m1))
        check(txcell(m2) == "0.000000", "r8-2: TX Frequency of the tag that inhibits it is 0.000000 (%s)" % txcell(m2))
    rd = cls(memmap.MemoryMapBytes(r8_image(trusted=False)))
    for n in (1, 2, 3):
        m = rd.get_memory(n)
        check(m.duplex == "off" and "transmit" in m.comment and "unknown" in m.comment,
              "r8-2: with no proven settings area slot %d says Duplex off, transmit unknown (%r %r)" % (n, m.duplex, m.comment))
        if meths:
            check(txcell(m) == "0.000000", "r8-2: and its TX Frequency is 0.000000 (%s)" % txcell(m))


def test_r8_serializers():
    """Memory.to_csv and generic_csv.write_memory refuse a Crucible row, locked or plain, and the copy a clone makes
    (blocker r8-3)"""
    if not cc.HAVE_CHIRP:
        return
    import csv as _csv
    import io
    from chirp import chirp_common, errors
    from chirp.drivers import generic_csv
    rd = r6_radio()
    for n in (1, 3, 4):
        m = rd.get_memory(n)
        c = chirp_common.Memory()
        c.clone(m)
        for what, run in (("to_csv", lambda: m.to_csv()), ("write_memory", lambda: generic_csv.write_memory(_csv.writer(io.StringIO()), m)),
                          ("to_csv of a clone", lambda: c.to_csv()), ("to_csv of a dupe", lambda: m.dupe().to_csv()),
                          ("str of a clone", lambda: str(c))):
            try:
                run()
                check(False, "r8-3: %s of slot %d is refused" % (what, n))
            except errors.RadioError:
                pass


ONLY = os.environ.get("CHIRP_TESTS", "").split(",") if os.environ.get("CHIRP_TESTS") else None
try:
    for t in (test_goldens, test_banks, test_mutation, test_settings_trust, test_tags, test_area, test_layout, test_zones,
              test_importer, test_chirp, test_blockers, test_fuzz, test_table, test_r3_hidden_tag, test_r3_record_facts,
              test_r3_constructor_alias, test_r3_interior_footer, test_r3_power_export, test_r3_tone_view,
              test_r3_file_paths, test_r3_table_span, test_r4_save_source, test_r4_system_fallback, test_r4_zone_layout,
              test_r4_csv_export, test_r5_export, test_r5_second_save_as, test_r6_portable_copy, test_r6_import_gap,
              test_r6_no_power_dest, test_r6_no_links, test_r6_properties_power, test_r7_tx_workflow,
              test_r7_explicit_class, test_r7_locked_readouts, test_r8_overrides,
              test_r8_live_tag_tx, test_r8_serializers):
        if ONLY is None or t.__name__ in ONLY:
            t()
finally:
    shutil.rmtree(TMP, ignore_errors=True)
print("chirpDriverTest: %s" % ("FAILED (%d)" % failures if failures else "ok"))
sys.exit(1 if failures else 0)
