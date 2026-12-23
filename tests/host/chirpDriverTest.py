#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The CHIRP driver, phase 1 (tools/chirp/crucible_chirp.py, docs/crucible/chirp-plan.md sections 0.4 and 9): the
synthetic image and the merge, on files. Never a radio, never a serial port. CHIRP itself is optional: the CHIRP
classes are checked when CHIRP imports (CHIRP_PATH, or an installed chirp). Run by `make -C tests/host run-cpsclient`.

Expectations do not come from the driver. The goldens (node) carry the editor's own decode of every channel
(`<name>.json`: mode and kind), and synthetic images are written at literal addresses typed out here (SPEC_*), never
through the driver's address code. A mutation check proves it: with every flash bank moved one record, this module
must fail."""
import base64
import hashlib
import json
import logging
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
import builtins  # noqa: E402

builtins.__dict__.setdefault("_", lambda text: text)	# CHIRP's gettext, which its own start-up installs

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
        # T1: an unproven image gives no synthetic image; a proven one round-trips with every byte equal, and holds no
        # record of a channel the editor's model calls digital
        if cp.area_state() == "empty":
            try:
                cc.make_img(flat, FIRST)
                check(False, "T1 %s: an erased settings area gives no synthetic image" % name)
            except cc.CrucibleError:
                pass
        img, _ = cc.make_img(bytes(with_area), FIRST)
        syn = cc.Synthetic.parse(cc.strip_metadata(img)[0])
        merged, report = cc.merge(bytes(with_area), syn.pack())
        check(merged == bytes(with_area) and not report, "T1 %s: an unedited synthetic image merges to the same bytes" % name)
        slots = {s for s, _st, _o, _r in syn.rows}
        for n, c in listed.items():
            check((n in slots) == (not editor_locked(c)), "T1 %s: channel %d (%s) is a row only when the editor's model says analog" % (name, n, c["name"]))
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


def syn_rows(img):
    """[(slot, state, orig, record)] of a synthetic .img, read at the layout's literal offsets (a 96-byte header, then
    64 bytes a row: slot, state, original state, 4 zero bytes, the record), not through the driver"""
    payload = img[:img.index(cc.MAGIC)] if cc.MAGIC in img else img
    assert payload[:8] == b"CRUCSYN1"
    count = struct.unpack_from("<H", payload, 12)[0]
    out = []
    for k in range(count):
        at = 96 + 64 * k
        slot, st, orig = struct.unpack_from("<HBB", payload, at)
        out.append((slot, st, orig, payload[at + 8:at + 64]))
    return out


def test_importer():
    flat = zone_image()
    src = os.path.join(TMP, "in.bin")
    open(src, "wb").write(bytes(flat))
    dst = os.path.join(TMP, "out.img")
    r = run_importer("--make-img", "--radio", FIRST, src, dst)
    check(r.returncode == 0 and "3 analog channels" in r.stdout and "1 other" in r.stdout,
          "importer: writes a synthetic image and says what it holds (%r %r)" % (r.stdout, r.stderr))
    raw = open(dst, "rb").read()
    payload = raw[:raw.index(cc.MAGIC)]
    check(payload[:8] == b"CRUCSYN1" and hashlib.sha256(bytes(flat)).digest() == payload[16:48],
          "importer: the synthetic header names the codeplug by its SHA-256")
    rows = syn_rows(raw)
    check([s for s, st, _o, _r in rows if st == 1] == [1, 2, 4], "importer: the analog channels are rows (%r)" % [s for s, st, _o, _r in rows if st == 1])
    check(3 not in [s for s, *_ in rows], "importer: the DMR channel is not a row")
    _, _, at3 = spec_channel(3)
    check(bytes(flat[at3:at3 + 56]) not in payload, "importer: the DMR channel's record is nowhere in the file")
    meta = json.loads(base64.b64decode(raw[raw.index(cc.MAGIC) + len(cc.MAGIC):]))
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
    erased = bytearray(flat)
    erased[0xE000:0xF000] = b"\xff" * 4096
    open(src + "2", "wb").write(bytes(erased))
    r = run_importer("--make-img", "--radio", FIRST, src + "2", dst[:-4] + "5.img")
    check(r.returncode != 0 and "erased or missing" in r.stdout and not os.path.exists(dst[:-4] + "5.img"),
          "importer: an image with no settings area gives no synthetic image (%r)" % r.stdout)
    r = run_importer("--make-img", "--radio", FIRST, src, dst)
    check(r.returncode != 0 and "exists" in r.stdout and open(dst, "rb").read() == raw, "importer: an existing output is refused and kept")
    # the merge, unedited: the same bytes, a new file only
    out = os.path.join(TMP, "merged.bin")
    r = run_importer("--merge", src, dst, out)
    check(r.returncode == 0 and open(out, "rb").read() == bytes(flat) and "0 changes" in r.stdout,
          "merge: an unedited image gives the codeplug back, byte for byte (%r)" % r.stdout)
    r = run_importer("--merge", src, dst, out)
    check(r.returncode != 0 and "nothing was written" in r.stdout, "merge: an existing output is refused")
    r = run_importer("--merge", src, dst, src)
    check(r.returncode != 0 and open(src, "rb").read() == bytes(flat), "merge: the input is never the output")
    other = bytearray(flat)
    other[0x00E0] ^= 1
    open(src + "3", "wb").write(bytes(other))
    r = run_importer("--merge", src + "3", dst, out + "2")
    check(r.returncode != 0 and "SHA-256" in r.stdout and not os.path.exists(out + "2"),
          "merge: a codeplug that is not the image's source is refused (%r)" % r.stdout)
    if not cc.HAVE_CHIRP:
        return
    from chirp import directory, errors
    radio = directory.get_radio_by_image(dst)
    check(isinstance(radio, cc.CrucibleRadio) and radio.MODEL == cc.row_model(ROW), "file: File > Open finds the driver (%r)" % radio)
    check(radio.get_features().memory_bounds == (1, len(rows)), "file: one CHIRP row per synthetic row")
    m1 = radio.get_memory(1)
    check(m1.mode in ("FM", "NFM") and not m1.immutable and m1.comment == "Slot 1", "file: an analog channel opens editable, its slot in the Comment")
    check(radio.get_memory(3).comment == "Slot 4", "file: the row after the DMR channel names slot 4")
    out2 = os.path.join(TMP, "again.img")
    radio.save(out2)
    check(syn_rows(open(out2, "rb").read()) == rows, "file: Save As writes the same rows")
    r2 = directory.get_radio_by_image(out2)
    check(r2.get_memory(1).name == m1.name, "file: the saved copy reopens")
    bad = os.path.join(TMP, "bad.img")
    open(bad, "wb").write(b"\xff" * 1000 + raw[raw.index(cc.MAGIC):])
    try:
        directory.get_radio_by_image(bad)
        check(False, "file: a file that is no synthetic image is refused")
    except errors.RadioError:
        pass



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
    """The editor's tone text is one CHIRP has a value for: CHIRP's lists, or without CHIRP the driver's copy of them
    (test_chirp checks the two are equal)"""
    if cc.HAVE_CHIRP:
        from chirp import chirp_common
        tones, codes = chirp_common.TONES, chirp_common.DTCS_CODES
    else:
        tones, codes = cc.CHIRP_TONES, cc.CHIRP_DCS
    if not text:
        return True
    if text.startswith("D"):
        return int(text[1:4]) in codes
    return float(text) in tones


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
    the oracle's; the synthetic image holds exactly the analog channels and free slots; and random CHIRP edits merge
    into the edited slots only (T10, T11)"""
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
        # the synthetic image: every analog channel and free slot, nothing else; an unproven image gives none
        if cp.image_reason() is not None:
            try:
                cc.make_img(img, FIRST)
                check(False, "fuzz %d: an unproven image gives no synthetic image" % it)
            except cc.CrucibleError:
                pass
            continue
        try:
            syn = cc.Synthetic.of(cp, ROW)
        except cc.CrucibleError:
            continue				# no analog channel and no free slot
        rows = {r[0]: r[1] for r in syn.rows}
        for n, w in want.items():
            c = fa["channels"].get(str(n))
            if w == "plain" and chirp_tone_ok(c["rxTone"]) and chirp_tone_ok(c["txTone"]):
                check(rows.get(n) == cc.ROW_CHANNEL, "fuzz %d: analog channel %d is a row" % (it, n))
            elif w == "empty":
                check(rows.get(n, cc.ROW_EMPTY) == cc.ROW_EMPTY, "fuzz %d: empty slot %d is no channel row" % (it, n))
            else:
                check(n not in rows, "fuzz %d: channel %d (%s) is not in the synthetic image" % (it, n, w))
        if not chirp:
            continue
        radio = cls(memmap.MemoryMapBytes(syn.pack()))
        count = radio.get_features().memory_bounds[1]
        levels = radio.get_features().valid_power_levels
        edited = set()
        for _ in range(rnd.randint(1, 6)):
            k = rnd.randint(1, count)
            m = radio.get_memory(k)
            if not m.empty and rnd.random() < 0.3:
                radio.erase_memory(k)
            else:
                m.empty = False
                m.name = "".join(rnd.choice("ABCXYZ019 -") for _ in range(rnd.randint(0, 16)))
                m.freq = rnd.choice((144000000, 146520000, 147000000, 446000000, 440012500))
                m.duplex = rnd.choice(("", "+", "-", "off"))
                m.offset = 600000 if m.duplex in ("+", "-") else 0
                m.mode = rnd.choice(("FM", "NFM"))
                m.power = rnd.choice(levels)
                m.tmode = rnd.choice(("", "Tone", "TSQL", "DTCS"))
                try:
                    radio.set_memory(m)
                except errors.RadioError:
                    continue			# outside the radio's bands, for example: the row is as it was
            edited.add(syn.rows[k - 1][0])
        merged, report = cc.merge(img, radio._syn.pack())
        seen["merged"] = seen.get("merged", 0) + 1
        seen["merged changes"] = seen.get("merged changes", 0) + len(report)
        allowed = set()
        for n in edited:
            bitmap, bit, at = spec_channel(n)
            allowed |= set(range(at, at + 56)) | {bitmap + bit // 8}
        diff = [i for i in range(len(img)) if img[i] != merged[i]]
        check(set(diff) <= allowed, "fuzz %d: the merge changed bytes outside the edited slots (%r)" % (it, [hex(i) for i in set(diff) - allowed][:4]))
        cpm = cc.Codeplug.from_flat(merged, bands)
        for n in slots:
            if n not in rows:
                bitmap, bit, at = spec_channel(n)
                check(merged[at:at + 56] == img[at:at + 56] and cpm.in_use(n) == cp.in_use(n),
                      "fuzz %d: channel %d, not a row, is byte for byte as it was" % (it, n))
    print("# chirpDriverTest: fuzz states %r" % sorted(seen.items()))
    for state in ("plain", "empty", "tag", "mode", "listen band", "name", "tone", "power", "bytes after the data",
                  "header length", "keys", "fallback", "continued", "area empty", "area bad", "transmit band", "refused") + \
            (("merged", "merged changes") if cc.HAVE_CHIRP else ()):
        check(seen.get(state, 0) > 0, "fuzz: the mutations reach %r (%r)" % (state, seen))


def test_blockers():
    base = bytes(fuzz_base())
    # 1: an FM-base P25 channel in an image whose settings sector is missing: no synthetic image, whatever is asked
    partial = bytearray(base)
    partial[0xE000:0xF000] = b"\xff" * 4096
    src = os.path.join(TMP, "partial.bin")
    open(src, "wb").write(bytes(partial))
    dst = os.path.join(TMP, "partial.img")
    r = run_importer("--make-img", "--radio", FIRST, src, dst)
    check(r.returncode != 0 and "settings area" in r.stdout and not os.path.exists(dst), "B1: the importer refuses a missing area (%r)" % r.stdout)
    r = run_importer("--make-img", "--radio", FIRST, "--settings-read", src, dst[:-4] + "x.img")
    check(r.returncode != 0 and not os.path.exists(dst[:-4] + "x.img"), "B1: --settings-read is gone")
    if cc.HAVE_CHIRP:
        from chirp import directory
        # 2: a change made through a map CHIRP got is no change to the rows
        good = os.path.join(TMP, "good.img")
        open(good, "wb").write(cc.make_img(base, FIRST)[0])
        rd = directory.get_radio_by_image(good)
        before = rd.get_mmap().get_packed()
        mp = rd.get_mmap()
        mp[96 + 8 + 0x18] = 1
        check(rd.get_mmap().get_packed() == before, "B2: the map CHIRP gets is a fresh copy each time")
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
    # 4: every byte of a 0x120000 image survives the merge, and no output replaces an input
    big = bytearray(base) + bytes([0xFF]) * (0x120000 - len(base))
    big[0x110000:0x110004] = b"\x5a\xa5\x5a\xa5"
    bsrc = os.path.join(TMP, "big.bin")
    open(bsrc, "wb").write(bytes(big))
    bdst = os.path.join(TMP, "big.img")
    r = run_importer("--make-img", "--radio", FIRST, bsrc, bdst)
    bout = os.path.join(TMP, "big-merged.bin")
    r2 = run_importer("--merge", bsrc, bdst, bout)
    check(r.returncode == 0 and r2.returncode == 0 and open(bout, "rb").read() == bytes(big),
          "B4: a 0x120000 image keeps every byte through the merge (%r %r)" % (r.stdout, r2.stdout))
    before = open(bsrc, "rb").read()
    for target in (bsrc, os.path.join(TMP, "alias.bin")):
        if target != bsrc:
            os.symlink(bsrc, target)
        r = run_importer("--make-img", "--radio", FIRST, bsrc, target)
        check(r.returncode != 0 and open(bsrc, "rb").read() == before, "B4: an output that is the input is refused (%s)" % os.path.basename(target))
        r = run_importer("--merge", bsrc, bdst, target)
        check(r.returncode != 0 and open(bsrc, "rb").read() == before, "B4: a merge output that is the input is refused (%s)" % os.path.basename(target))
    # 5: CHIRP's footer marker: outside the rows it is no matter; in a row's record the importer refuses
    mk = bytearray(base)
    mk[0x600:0x600 + len(cc.MAGIC)] = cc.MAGIC
    img, _ = cc.make_img(bytes(mk), FIRST)
    check(cc.MAGIC not in cc.strip_metadata(img)[0], "B5: a marker outside the rows is not in the synthetic image")
    free = next(n for n in range(1, 1025) if cp_of(mk).offer_reason(n) is None and not cp_of(mk).occupied(n))
    _, _, at = spec_channel(free)
    mk[at + 0x20:at + 0x20 + len(cc.MAGIC)] = cc.MAGIC		# the leftover record of a free slot
    img, _ = cc.make_img(bytes(mk), FIRST)
    rows = syn_rows(img)
    check(cc.MAGIC not in cc.strip_metadata(img)[0] and all(r[3] == b"\xff" * 56 for r in rows if r[1] == 0),
          "B5: a free slot's leftover record is not copied; free rows hold an erased record")
    # an analog record whose bytes the driver does not own spell the marker, ending at flag 4 (0x33): the importer
    # refuses
    plain = next(n for n in range(1, 1025) if cp_of(mk).offer_reason(n) is None and cp_of(mk).occupied(n))
    _, _, at = spec_channel(plain)
    mk2 = bytearray(mk)
    m0 = 0x34 - len(cc.MAGIC)
    mk2[at + m0:at + 0x34] = cc.MAGIC		# flag 4 (0x33) = 0x01, the vendor squelch bit
    check(cp_of(mk2).offer_reason(plain) is None, "B5: the record is still a plain analog channel")
    msrc = os.path.join(TMP, "marker.bin")
    open(msrc, "wb").write(bytes(mk2))
    r = run_importer("--make-img", "--radio", FIRST, msrc, os.path.join(TMP, "marker.img"))
    check(r.returncode != 0 and not os.path.exists(os.path.join(TMP, "marker.img")), "B5: a row holding the footer marker is refused (%r)" % r.stdout)
    if cc.HAVE_CHIRP:
        # File > Save refuses when an edit makes a row spell the marker: wide (0x03) to NFM (0x01) at flag 4
        mk3 = bytearray(mk)
        mk3[at + m0:at + 0x33] = cc.MAGIC[:-1]
        mk3[at + 0x33] = 0x03
        rd, path = chirp_radio(bytes(mk3))
        before = open(path, "rb").read()
        k = row_of(rd, plain)
        m = rd.get_memory(k)
        m.mode = "NFM"
        rd.set_memory(m)
        from chirp import errors
        try:
            rd.save(path)
            check(False, "B5: File > Save refuses a row that spells the footer marker")
        except errors.RadioError:
            pass
        check(open(path, "rb").read() == before, "B5: the saved image is as it was")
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
    syn = cc.Synthetic.of(cp, ROW)
    rows = {r[0]: r[1] for r in syn.rows}
    check(3 not in rows, "B6: the DMR channel with tone word 0x4000 is not a row")
    check(6 not in rows and 7 not in rows, "B6: a plain channel with a tone CHIRP cannot show is not a row")
    check(all(rows.get(n) == cc.ROW_EMPTY for n in range(257, 385)), "B6: an erased bank is free rows")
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
                if not any(a <= hz <= b for a, b in registry_tx_bands(row)):
                    continue		# a band the radio only receives on: no row (record fact 7)
                r = bytearray(blank_flat())
                rec = bytearray(record("Pw", rx=hz))
                rec[0x19] = 10
                put_channel(r, 1, bytes(rec))
                put_area(r, [])
                img, _ = cc.make_img(bytes(r), row["board_name"])
                rd = klass(memmap.MemoryMapBytes(cc.strip_metadata(img)[0]))
                m = rd.get_memory(1)
                want = registry_label(row, top - 1, hz)
                got = want if m.comment == "Slot 1" and str(m.power) == want else m.comment.split("power ")[-1].replace(" here", "")
                seen_labels.add(got)
                check(str(m.power) == row["power"][top - 1] and got == want,
                      "B7: byte 10 at %d Hz shows the base level %s and the registry's %s (%r %r)" % (hz, row["power"][top - 1], want, str(m.power), m.comment))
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
        check(r.returncode != 0 and "after its data" in r.stdout and not os.path.exists(dst),
              "r3-1 %s: the importer gives no synthetic image (%r)" % (what, r.stdout))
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
        rows = {r[0]: r[1] for r in syn_rows(cc.make_img(bytes(f), row["board_name"])[0])}
        for n, _, want in plan:
            check(rows.get(n) == (cc.ROW_CHANNEL if want else None),
                  "r3-2 %s: channel %d is %s" % (row["board_name"], n, "a row" if want else "not in the synthetic image"))


def test_r3_constructor_alias():
    """The map a radio is made from is copied: a later change to it, or to a map CHIRP got, is no change to the rows.
    Reload Driver's _mmap takes a synthetic image only, and only of its own class (blocker r3-3)"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import errors, memmap
    payload = cc.strip_metadata(cc.make_img(bytes(fuzz_base()), FIRST)[0])[0]
    cls = find_class(cc.row_model(ROW))
    mine = memmap.MemoryMapBytes(payload)
    radio = cls(mine)
    mine[96 + 8] = 0x41
    radio.get_mmap()[96 + 8] = 0x42
    radio._mmap[96 + 8] = 0x43
    check(radio.get_mmap().get_packed() == payload, "r3-3: the constructor's map, _mmap and get_mmap reach no row")
    for bad in (bytes(fuzz_base()), payload[:-1], payload[:48] + b"CrucibleNoSuchRadio".ljust(48, b"\0") + payload[96:]):
        try:
            radio._mmap = memmap.MemoryMapBytes(bad)
            check(False, "r3-3: _mmap takes a synthetic image of its own class only")
        except errors.RadioError:
            pass
    check(radio.get_mmap().get_packed() == payload, "r3-3: a refused replacement leaves the rows")
    fresh = cls(None)			# Developer > Reload Driver in place
    fresh._mmap = radio._mmap
    fresh.process_mmap()
    check(fresh.get_memory(1).name == radio.get_memory(1).name, "r3-3: Reload Driver in place reads the same rows")


def test_r3_interior_footer():
    """A marker inside the image, or a footer that does not read, is refused by the driver's own file load, not cut
    off (blocker r3-5)"""
    flat = bytearray(cc.strip_metadata(cc.make_img(bytes(fuzz_base()), FIRST)[0])[0]) + b"\xff" * (0x120000 - SIZE)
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
    payload = cc.strip_metadata(cc.make_img(bytes(fuzz_base()), FIRST)[0])[0]
    open(okp, "wb").write(payload + cc.MAGIC + good_meta)
    radio = cls(okp)
    size = radio.get_memsize()
    check(size == len(payload), "r3-5: the whole file opens")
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
        check(radio.get_memsize() == size, "r3-5 %s: a refused load leaves the open image" % what)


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
    payload = cc.strip_metadata(want_img)[0]
    radio = find_class(cc.row_model(ROW))(memmap.MemoryMapBytes(payload))
    mine = cc.make_img(flat, FIRST)[0]		# an earlier save of the same synthetic image
    for fail in (0, 2048, len(payload), None):
        for existing in ("old", "synthetic", None):
            if fail is None and existing is None:
                continue
            d = tempfile.mkdtemp(dir=TMP)
            dst = os.path.join(d, "keep.img")
            before = {"old": old, "synthetic": mine}.get(existing)
            if before is not None:
                open(dst, "wb").write(before)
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
            if fail is None and existing == "synthetic":
                check(not raised and syn_rows(open(dst, "rb").read()) == syn_rows(want_img) and os.listdir(d) == ["keep.img"],
                      "r3-4: File > Save replaces a synthetic image in one step")
                continue
            check(raised and (open(dst, "rb").read() == before and os.listdir(d) == ["keep.img"] if existing else
                              os.listdir(d) == []),
                  "r3-4: Save %s that fails after %r bytes leaves %s and nothing beside it" % (
                      "over a %s file" % existing if existing else "to a new name", fail, "the old file whole" if existing else "no file"))
    # Save never writes over a codeplug, a CSV file or through a link
    d = tempfile.mkdtemp(dir=TMP)
    for name, data in (("codeplug.img", flat), ("radio.bin", mine), ("rows.csv", b"Location,Name\n")):
        p = os.path.join(d, name)
        open(p, "wb").write(data)
        try:
            radio.save(p)
            check(False, "r3-4: Save over %s is refused" % name)
        except errors.RadioError:
            pass
        check(open(p, "rb").read() == data, "r3-4: %s is as it was" % name)
    other = os.path.join(d, "other.img")
    open(other, "wb").write(mine)
    link = os.path.join(d, "link.img")
    os.symlink(other, link)
    try:
        radio.save(link)
        check(False, "r3-4: Save to a link is refused")
    except errors.RadioError:
        pass
    check(open(other, "rb").read() == mine and os.path.islink(link), "r3-4: Save to a link never writes through it")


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
    rows = {r[0]: r[1] for r in syn_rows(cc.make_img(bytes(f), FIRST)[0])}
    check(1 not in rows and 2 not in rows and rows.get(3) == cc.ROW_CHANNEL,
          "r4-2: the fallback and the trunked channel are not rows, the unrelated FM channel is (%r)" % sorted(rows)[:4])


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


def test_r6_no_links():
    """A disk without hard links: Save As to a new name is refused and touches nothing, even when another program
    publishes a file at the name while it runs; it never writes at the name itself (blocker r6-4). On Windows the name
    is taken by a rename that never replaces"""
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
            check(names == ["x.img"] and syn_rows(open(target, "rb").read()) == syn_rows(cc.make_img(flat, FIRST)[0]), "r6-4 %s: the new file holds the image" % what)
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


# ── the synthetic image and the merge (plan section 0.4), on literal fixtures ──

def put_zone(flat, slot, name, members):
    """Zone record `slot` at the spec's offsets (open-firmware-cps.md 7.2: bitmap 0x8010, records 0x8030 + 0xB0 each,
    a 16-byte name, then 80 channel numbers), in use"""
    flat[0x8010 + slot // 8] |= 1 << (slot % 8)
    at = 0x8030 + slot * 0xB0
    flat[at:at + 16] = name.encode().ljust(16, b"\xff")
    for k, n in enumerate(members):
        struct.pack_into("<H", flat, at + 16 + 2 * k, n)


ANALOG = (1, 2, 128, 130, 500)				# plain FM, a row each
DIGITAL = tuple(range(3, 41)) + (129,) + tuple(range(131, 200)) + tuple(range(600, 700))	# DMR
P25, NXDN, TAG_FALLBACK, AIRBAND, SYS_FALLBACK, ZONED_FREE = 41, 42, 43, 45, 46, 900


def many_digital():
    """A codeplug with many digital channels: DMR across the bank boundaries, an FM-base P25 channel with a live tag,
    an NXDN tag over a clear in-use bit, the fallbacks of a tag and of a system, an air band channel, and a zone that
    lists analog, digital and a free slot"""
    f = blank_flat()
    for n in ANALOG:
        put_channel(f, n, record("Fm%d" % n, rx=146520000 if n % 2 else 446000000))
    for n in DIGITAL:
        put_channel(f, n, record("Dmr%d" % n, rx=438500000, mode=1))
    p25 = record("P25Live")
    put_channel(f, P25, p25)
    nx = record("NxdnTag", mode=1, rx_only=True)
    put_channel(f, NXDN, nx, in_use=False)
    fb = record("TagFb")
    put_channel(f, TAG_FALLBACK, fb)
    put_channel(f, 44, record("Dmr44", mode=1, rx_only=True))
    tag44 = (tag_key(44), bytes([4, 0xFF]) + struct.pack("<H", cc.name_check(record("Dmr44", mode=1)[0:16])) +
             bytes([0x07]) + struct.pack("<HH", TAG_FALLBACK, cc.name_check(fb[0:16])))
    put_channel(f, AIRBAND, record("Air", rx=121500000, rx_only=True))
    sfb = record("SysFb")
    put_channel(f, SYS_FALLBACK, sfb)
    put_area(f, [tag(P25, p25, 2, 0x03), tag(NXDN, nx, 4, 0x03), tag44, system_entry(0, SYS_FALLBACK, cc.name_check(sfb[0:16]))])
    put_zone(f, 0, "Mixed", (1, 3, P25, 2, 128, ZONED_FREE))
    return bytes(f)


def digital_bytes(flat):
    """{slot: (record, in-use bit)} of every slot that is not a row: read at the spec's literal addresses"""
    out = {}
    for n in range(1, 1025):
        bitmap, bit, at = spec_channel(n)
        out[n] = (bytes(flat[at:at + 56]), bool(flat[bitmap + bit // 8] & (1 << (bit % 8))))
    return out


def test_synthetic():
    """T1, T3, T5: the synthetic image of a codeplug with many digital channels holds the analog channels and the free
    slots only, and round-trips with every byte equal"""
    flat = many_digital()
    img, cp = cc.make_img(flat, FIRST)
    rows = syn_rows(img)
    slots = {s: st for s, st, _o, _r in rows}
    check(sorted(s for s, st in slots.items() if st == 1) == sorted(ANALOG), "T5: the analog channels are the channel rows (%r)" % sorted(s for s, st in slots.items() if st == 1))
    for n in DIGITAL + (P25, NXDN, TAG_FALLBACK, 44, AIRBAND, SYS_FALLBACK, ZONED_FREE):
        check(n not in slots, "T5: slot %d (digital, tagged, a fallback, air band or listed by a zone) is not a row" % n)
    free = [n for n in range(1, 1025) if n not in slots]
    check(len(free) == len(DIGITAL) + 7 + len(ANALOG) - len(ANALOG), "T5: every other slot is a free row (%d left out)" % len(free))
    payload = img[:img.index(cc.MAGIC)]
    for n in DIGITAL + (P25, NXDN, 44, AIRBAND):
        _, _, at = spec_channel(n)
        check(flat[at:at + 56] not in payload, "T5: channel %d's record is nowhere in the synthetic image" % n)
    check(len(payload) == 96 + 64 * len(rows) and flat[0xE000:0xF000] not in payload, "T5: no settings area, no other byte of the codeplug")
    merged, report = cc.merge(flat, payload)
    check(merged == flat and report == [], "T1: an unedited synthetic image merges to the same codeplug, byte for byte")
    # the goldens round-trip in test_goldens; the long editor image here
    big = bytes(flat) + b"\x5a" * (0x120000 - len(flat))
    img, _ = cc.make_img(big, FIRST)
    check(cc.merge(big, cc.strip_metadata(img)[0])[0] == big, "T1: a 0x120000 image round-trips whole")


def chirp_radio(flat, row=None):
    """The CHIRP radio of flat's synthetic image, through a file and File > Open"""
    from chirp import directory
    d = tempfile.mkdtemp(dir=TMP)
    p = os.path.join(d, "edit.img")
    open(p, "wb").write(cc.make_img(flat, (row or ROW)["board_name"])[0])
    return directory.get_radio_by_image(p), p


def row_of(radio, slot):
    """The CHIRP row number of a radio slot, from the Comment"""
    for k in range(1, radio.get_features().memory_bounds[1] + 1):
        if radio.get_memory(k).comment.split(",")[0] == "Slot %d" % slot:
            return k
    return None


def changed(a, b):
    return [i for i in range(len(a)) if a[i] != b[i]]


def slot_span(n):
    bitmap, bit, at = spec_channel(n)
    return set(range(at, at + 56)) | {bitmap + bit // 8}


def test_edits():
    """T2, T3, T4: edit, add and delete analog channels through CHIRP's own memory methods; the merge changes those
    slots only, and every non-analog byte is equal"""
    if not cc.HAVE_CHIRP:
        print("# chirpDriverTest: CHIRP edits skipped (set CHIRP_PATH or install chirp)")
        return
    from chirp import chirp_common
    flat = many_digital()
    radio, path = chirp_radio(flat)
    # edit slot 1: name, frequency, tone, power, bandwidth
    k1 = row_of(radio, 1)
    m = radio.get_memory(k1)
    m.name, m.freq, m.tmode, m.rtone, m.mode = "Edited", 146550000, "Tone", 100.0, "NFM"
    m.power = radio.get_features().valid_power_levels[-1]
    check(radio.validate_memory(m) == [], "T2: the edit validates (%r)" % radio.validate_memory(m))
    radio.set_memory(m)
    got = radio.get_memory(k1)
    check((got.name, got.freq, got.tmode, got.rtone, got.mode, str(got.power)) ==
          ("Edited", 146550000, "Tone", 100.0, "NFM", str(m.power)), "T2: the row reads back as written (%r)" % got)
    # add a channel in the first free slot after a DMR neighbor, and across the 128/129 boundary
    free_rows = [k for k in range(1, radio.get_features().memory_bounds[1] + 1) if radio.get_memory(k).empty]
    add_after_dmr = next(k for k in free_rows if radio._syn.rows[k - 1][0] > 200)
    new = chirp_common.Memory(add_after_dmr)
    new.name, new.freq, new.duplex, new.offset = "Rpt", 146940000, "-", 600000
    new.power = radio.get_features().valid_power_levels[0]
    radio.set_memory(new)
    # delete slot 130 (after the bank boundary) and slot 2 (listed by a zone)
    radio.erase_memory(row_of(radio, 130))
    radio.erase_memory(row_of(radio, 2))
    radio.save(path)
    from chirp import directory
    radio2 = directory.get_radio_by_image(path)
    merged, report = cc.merge(flat, radio2._syn.pack())
    added = radio._syn.rows[add_after_dmr - 1][0]
    allowed = slot_span(1) | slot_span(added) | slot_span(130) | slot_span(2)
    diff = changed(flat, merged)
    check(diff and set(diff) <= allowed, "T2/T4: only the edited slots changed (%r)" % sorted(set(diff) - allowed)[:4])
    for n, (rec, used) in digital_bytes(flat).items():
        if n in (1, added, 130, 2):
            continue
        bitmap, bit, at = spec_channel(n)
        check(merged[at:at + 56] == rec and bool(merged[bitmap + bit // 8] & (1 << (bit % 8))) == used,
              "T3: slot %d is byte for byte as it was" % n)
    check(merged[0xE000:0xF000] == flat[0xE000:0xF000] and merged[0x8010:0x8030 + 68 * 0xB0] == flat[0x8010:0x8030 + 68 * 0xB0],
          "T3: the settings area and the zone table are as they were")
    cpm = cp_of(merged)
    check(cpm.lock_reason(1) is None and cpm.channel(1).name == "Edited" and cpm.channel(1).rx_hz == 146550000,
          "T2: slot 1 holds the edit as a plain FM channel")
    rec1 = merged[spec_channel(1)[2]:spec_channel(1)[2] + 56]
    check(struct.unpack_from("<H", rec1, 0x22)[0] == 0x1000 and rec1[0x33] & 0x02 == 0,
          "T2: TX tone 100.0 Hz is BCD tenths 0x1000, and NFM clears the 25 kHz bit")
    old1 = flat[spec_channel(1)[2]:spec_channel(1)[2] + 56]
    keep = [i for i in range(56) if i not in range(0, 0x18) and i not in (0x19, 0x20, 0x21, 0x22, 0x23, 0x33)]
    check(all(rec1[i] == old1[i] for i in keep), "T2: bytes CHIRP does not own are kept")
    na = spec_channel(added)
    check(cpm.in_use(added) and cpm.lock_reason(added) is None and merged[na[2] + 0x28] == 0x16 and
          cpm.channel(added).tx_hz == 146340000, "T4: the new channel is the editor's blank record with CHIRP's fields")
    check(not cpm.in_use(130) and merged[spec_channel(130)[2]:spec_channel(130)[2] + 56] == flat[spec_channel(130)[2]:spec_channel(130)[2] + 56],
          "T4: a deleted channel clears its in-use bit and keeps its record, as the editor deletes")
    check(any("slot 2: deleted" in line and "Mixed" in line for line in report), "T4: the merge names the zone that still lists a deleted channel (%r)" % report)
    check(cpm.zone_members(0) == [1, 3, P25, 128], "T4: the radio skips the deleted member (%r)" % cpm.zone_members(0))
    # the next image does not offer the deleted, zone-listed slot as free
    again = {s for s, *_ in syn_rows(cc.make_img(merged, FIRST)[0])}
    check(2 not in again and 130 in again and added in again, "T4: a slot a zone still lists is no free row next time")


def test_merge_refusals():
    """T5: a synthetic image changed outside CHIRP, a record that is no plain analog channel, a codeplug that is not
    the image's source: each is refused and nothing is written"""
    flat = many_digital()
    payload = bytearray(cc.strip_metadata(cc.make_img(flat, FIRST)[0])[0])
    rows = syn_rows(bytes(payload))

    def refused(data, f=flat, what=""):
        try:
            cc.merge(f, bytes(data))
            check(False, "T5: %s is refused" % what)
        except cc.CrucibleError as e:
            return str(e)
        return ""
    # a row renamed to a digital slot (a hand-edited mapping, slots still in order), with its analog record
    k = next(i for i, r in enumerate(rows) if r[0] == 2)
    check(rows[k + 1][0] > AIRBAND, "T5: the row after slot 2 is past the digital slots")
    for target in (3, P25, NXDN, AIRBAND):
        bad = bytearray(payload)
        struct.pack_into("<H", bad, 96 + 64 * k, target)
        check("not the ones this codeplug offers" in refused(bad, what="a row moved to slot %d" % target),
              "T5: the mapping check refuses a row moved to slot %d" % target)
    # a row added for a digital slot
    bad = bytearray(payload)
    struct.pack_into("<H", bad, 12, len(rows) + 1)
    bad += struct.pack("<HBB", 1024, 1, 1) + bytes(4) + record("X")
    refused(bad, what="an extra row")
    # a row's original state changed: a free slot claimed as a channel to delete
    bad = bytearray(payload)
    j = next(i for i, r in enumerate(rows) if r[1] == 0)
    bad[96 + 64 * j + 3] = 1
    refused(bad, what="a changed original state")
    # records that are no plain analog channel
    k5 = next(i for i, r in enumerate(rows) if r[0] == 500)
    for what, rec in (("a DMR record", record("Dmr", mode=1)), ("an air band record", record("Air", rx=121500000)),
                      ("a mode 7 record", record("M", mode=7)), ("an unnamed record", record("")),
                      ("a power byte of 11", record("P")[:0x19] + b"\x0b" + record("P")[0x1A:]),
                      ("a record outside the transmit bands", record("Out", rx=225000000))):
        bad = bytearray(payload)
        bad[96 + 64 * k5 + 8:96 + 64 * k5 + 64] = rec
        check("not a plain analog channel" in refused(bad, what=what), "T5: %s in a row is refused by the whitelist" % what)
    # the codeplug changed since the image was made
    other = bytearray(flat)
    other[spec_channel(3)[2]] ^= 1
    check("SHA-256" in refused(payload, f=bytes(other), what="another codeplug"), "T5: the codeplug's hash is checked")
    # damaged images
    for what, bad in (("a short image", payload[:-1]), ("a bad magic", b"X" + payload[1:]),
                      ("an unsorted row", payload[:96] + payload[96 + 64:96 + 128] + payload[96:96 + 64] + payload[96 + 128:]),
                      ("an unknown class", payload[:48] + b"CrucibleNoSuch".ljust(48, b"\0") + payload[96:])):
        refused(bad, what=what)
    # an unproven codeplug gives no image and no merge
    erased = bytearray(flat)
    erased[0xE000:0xF000] = b"\xff" * 4096
    try:
        cc.make_img(bytes(erased), FIRST)
        check(False, "T7: an erased area gives no synthetic image")
    except cc.CrucibleError:
        pass


def test_merge_bit_guard():
    """The merge's last check (check_untouched): a bit changed outside the allowed ones stops it, also one bit of an
    in-use bitmap byte the edited slot shares with seven others"""
    before = bytes(64)
    allowed = bytearray(64)
    allowed[8:16] = b"\xff" * 8
    allowed[20] = 0x04
    for what, at, bit, ok in (("inside a record", 9, 0x80, True), ("its own in-use bit", 20, 0x04, True),
                              ("a neighbor's in-use bit", 20, 0x08, False), ("a byte after the record", 16, 0x01, False),
                              ("the first byte", 0, 0x01, False)):
        after = bytearray(before)
        after[at] ^= bit
        try:
            cc.check_untouched(before, bytes(after), allowed)
            got = True
        except cc.CrucibleError:
            got = False
        check(got == ok, "merge: a change at %s is %s" % (what, "allowed" if ok else "refused"))
    try:
        cc.check_untouched(before, before + b"\0", allowed)
        check(False, "merge: a longer result is refused")
    except cc.CrucibleError:
        pass


def our_import_all(dst, src, import_all, paste):
    """CHIRP's File > Import (memedit_import_all and _cb_paste_memories as CHIRP has them) of src into dst, a Crucible
    radio. True when CHIRP stopped with an error"""
    import contextlib
    from types import SimpleNamespace
    from chirp import errors
    count = dst.get_features().memory_bounds[1]
    ed = SimpleNamespace(is_sorted=False, _radio=dst, _features=dst.get_features(),
                         _memory_cache={n - 1: dst.get_memory(n) for n in range(1, count + 1)},
                         mem2row=lambda n: n - 1, row2mem=lambda r: r + 1, set_memory=dst.set_memory,
                         erase_memory=dst.erase_memory, undo_context=lambda _t: contextlib.nullcontext(), GetId=lambda: 0)
    ed._cb_paste_memories = lambda *a, **k: paste(ed, *a, **k)
    try:
        import_all(ed, src)
        return False
    except errors.RadioError:
        return True


def foreign_radio(n_rows):
    """A CSV radio (CHIRP's generic_csv) with n_rows channels from 146.000 MHz up, every row used"""
    from chirp import chirp_common
    from chirp.drivers import generic_csv
    d = tempfile.mkdtemp(dir=TMP)
    p = os.path.join(d, "big.csv")
    src = generic_csv.CSVRadio(p)		# a new file: a blank CSV radio
    for n in range(1, n_rows + 1):
        m = chirp_common.Memory(n)
        m.name, m.freq, m.power = "Csv%d" % n, 146000000 + 5000 * n, chirp_common.AutoNamedPowerLevel(5)
        src.set_memory(m)
    return src


def test_transfers():
    """Copy, paste, import, export and clone through CHIRP's own code reach analog slots only, because no digital
    slot is a row"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common, import_logic
    from chirp.drivers import generic_csv
    flat = many_digital()
    radio, _path = chirp_radio(flat)
    count = radio.get_features().memory_bounds[1]
    # File > Import of a CSV with more rows than the image, through CHIRP's memedit code
    methods = chirp_methods("memedit_import_all", "_cb_paste_memories")
    if methods is None:
        print("# chirpDriverTest: CHIRP's wx source missing, import skipped")
        return
    src = foreign_radio(count + 40)
    our_import_all(radio, src, *methods)
    merged, report = cc.merge(flat, radio._syn.pack())
    slots = [s for s, *_ in radio._syn.rows]
    allowed = set().union(*(slot_span(s) for s in slots))
    check(set(changed(flat, merged)) <= allowed and report, "transfer: File > Import writes into row slots only (%d changes)" % len(report))
    for n, (rec, used) in digital_bytes(flat).items():
        if n not in slots:
            bitmap, bit, at = spec_channel(n)
            check(merged[at:at + 56] == rec and bool(merged[bitmap + bit // 8] & (1 << (bit % 8))) == used,
                  "transfer: after File > Import, slot %d is as it was" % n)
    # import_mem of every kind of source memory, into every row
    radio, _path = chirp_radio(flat)
    rf = src.get_features()
    for k in (1, count // 2, count):
        for cls in (None, chirp_common.Memory):
            m = src.get_memory(3)
            m.number = k
            try:
                new = import_logic.import_mem(radio, rf, m, mem_cls=cls) if cls else import_logic.import_mem(radio, rf, m)
                radio.set_memory(new)
            except import_logic.ImportError:
                pass
    try:
        bad = src.get_memory(3)
        bad.number = count + 1
        radio.set_memory(bad)
        check(False, "transfer: a row past the image's rows is refused")
    except Exception:
        pass
    merged, _ = cc.merge(flat, radio._syn.pack())
    check(set(changed(flat, merged)) <= set().union(*(slot_span(s) for s in slots)), "transfer: import_mem lands in row slots only")
    # File > Export of every row to CSV: only analog channels, each with the watts of its level
    d = tempfile.mkdtemp(dir=TMP)
    out = generic_csv.CSVRadio(os.path.join(d, "out.csv"))
    fresh, _ = chirp_radio(flat)
    for k in range(1, count + 1):
        m = fresh.get_memory(k)
        if not m.empty:
            out.set_memory(import_logic.import_mem(out, fresh.get_features(), m, mem_cls=chirp_common.Memory))
    out.save(os.path.join(d, "out.csv"))
    text = open(os.path.join(d, "out.csv")).read()
    import csv
    table = [r for r in csv.DictReader(text.splitlines()) if r["Location"] != "0"]	# 0: the CSV radio's own default row
    names = [r["Name"] for r in table]
    check(sorted(names) == sorted("Fm%d" % n for n in ANALOG), "transfer: Export writes the analog channels only (%r)" % names)
    check(not digital_values(text) and "438.500000" not in text, "transfer: no digital value is in the export")
    want = {fresh.get_memory(k).name: str(chirp_common.AutoNamedPowerLevel(chirp_common.dBm_to_watts(float(fresh.get_memory(k).power))))
            for k in range(1, count + 1) if not fresh.get_memory(k).empty}
    check(all(r["Power"] == want[r["Name"]] for r in table), "transfer: Export writes each level's watts (%r)" % [(r["Name"], r["Power"]) for r in table])


def r9_dest():
    """The review's destination: an offline DMR radio with no power levels"""
    return r6_dest([])


def r9_codeplug():
    """The reviewer's channels: an occupied P25 channel (FM base, live tag), a DMR channel, an untagged air band record
    with stored TX 147.120 MHz and the receive-only bit clear, and an analog channel"""
    f = blank_flat()
    p25 = record("P25Locked", rx=146700000)
    put_channel(f, 1, p25)
    put_channel(f, 2, record("DmrCh", rx=438500000, mode=1))
    air = bytearray(record("AirTx", rx=121500000))
    air[0x14:0x18] = bcd(147120000 // 10)
    put_channel(f, 3, bytes(air))
    put_channel(f, 4, record("Analog", rx=146520000))
    put_area(f, [tag(1, p25, 2, 0x03)])
    return bytes(f)


def digital_values(text):
    """True when text holds any value of the digital or air band channels of r9_codeplug"""
    return any(v in text for v in ("P25Locked", "DmrCh", "AirTx", "146.700000", "438.500000", "121.500000", "147.120000"))


def test_r9_frozen():
    """Round 9, finding 1: a frozen copy of any row, duped and imported into a DMR radio with no power levels, is an
    analog channel or an empty row of an analog slot: no row is the P25 channel"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common, import_logic
    flat = r9_codeplug()
    radio, _ = chirp_radio(flat)
    rows = radio._syn.rows
    check([r[0] for r in rows if r[1] == 1] == [4] and all(r[0] not in (1, 2, 3) for r in rows),
          "r9-1: the P25, DMR and air band channels are not rows")
    imported = 0
    for k in range(1, len(rows) + 1):
        fz = chirp_common.FrozenMemory(radio.get_memory(k))
        for cls in (None, chirp_common.Memory):
            dst = r9_dest()
            src = fz.dupe()
            try:
                new = import_logic.import_mem(dst, radio.get_features(), src, {"freq": src.freq} if not src.empty else {},
                                              mem_cls=cls) if cls else \
                    import_logic.import_mem(dst, radio.get_features(), src, {"freq": src.freq} if not src.empty else {})
            except import_logic.ImportError:
                check(src.empty, "r9-1: only an empty row fails to import (%r)" % src)	# 0 Hz is outside the bands
                continue
            imported += not new.empty
            check(new.empty or (new.name.lower() == "analog" and new.freq == 146520000 and new.mode in ("FM", "NFM")),
                  "r9-1: a frozen row imports as the analog channel or an empty row (%r)" % new)
            check(not digital_values(str(new)), "r9-1: no digital value reaches the destination")
    check(imported == 2, "r9-1: the analog row imports, in both forms (%d)" % imported)
    check(cc.MAGIC not in flat and b"P25Locked" not in radio._syn.pack(), "r9-1: the P25 channel's bytes are not in the image")


def test_r9_clone():
    """Round 9, finding 2: no row is locked, so clone and a cleared immutable list unlock nothing; a clone written back
    into a row reaches that row's analog slot only"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common
    flat = r9_codeplug()
    radio, _ = chirp_radio(flat)
    count = radio.get_features().memory_bounds[1]
    for k in range(1, count + 1):
        m = radio.get_memory(k)
        check(not m.immutable, "r9-2: row %d has no lock to lose" % k)
    row = radio.get_memory(1)
    row.clone(chirp_common.Memory(row.number))
    row.immutable.clear()
    row.empty, row.name, row.mode, row.freq = False, "Cloned", "FM", 146400000
    radio.set_memory(row)
    merged, report = cc.merge(flat, radio._syn.pack())
    slot = radio._syn.rows[0][0]
    check(set(changed(flat, merged)) <= slot_span(slot) and slot not in (1, 2, 3), "r9-2: the clone lands in row 1's slot %d only" % slot)
    for n in (1, 2, 3):
        _, _, at = spec_channel(n)
        check(merged[at:at + 56] == flat[at:at + 56], "r9-2: channel %d is byte for byte as it was" % n)


def test_r9_serializers():
    """Round 9, finding 3: Memory.to_csv, str and mem_from_text of every row hold analog values only, and none turns
    into a P25 or DMR row"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common
    flat = r9_codeplug()
    radio, _ = chirp_radio(flat)
    for k in range(1, radio.get_features().memory_bounds[1] + 1):
        m = radio.get_memory(k)
        texts = [str(m), repr(m)]
        if not m.empty:
            texts.append(",".join(chirp_common.Memory.to_csv(m)))
            texts.append(chirp_common.mem_to_text(m))
            back = chirp_common.mem_from_text(str(m))
            texts.append(str(back))
        check(not any(digital_values(t) for t in texts), "r9-3: row %d's text holds no digital or air band value" % k)
        check(m.empty or m.mode in ("FM", "NFM"), "r9-3: row %d is analog" % k)


def test_r9_air_band():
    """Round 9, finding 4: an air band record is not a row, so no row reports transmit on it, and set_memory refuses
    to make one"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import errors
    flat = r9_codeplug()
    radio, _ = chirp_radio(flat)
    for k in range(1, radio.get_features().memory_bounds[1] + 1):
        m = radio.get_memory(k)
        check(m.empty or m.freq == 146520000, "r9-4: row %d is not the air band channel" % k)
    k = row_of(radio, 4)
    for rx, duplex in ((121500000, ""), (121500000, "off"), (100100000, "off"), (146520000, "split")):
        m = radio.get_memory(k)
        m.freq, m.duplex = rx, duplex
        if duplex == "split":
            m.offset = 121500000
        check(radio.validate_memory(m), "r9-4: a listen-band channel does not validate (%d %s)" % (rx, duplex))
        try:
            radio.set_memory(m)
            check(False, "r9-4: set_memory refuses %d Hz (%s)" % (rx, duplex))
        except errors.RadioError:
            pass
    check(radio.get_memory(k).freq == 146520000, "r9-4: the row is as it was")


def test_chirp():
    """The CHIRP classes: file-backed only, the rows, power and refusals"""
    if not cc.HAVE_CHIRP:
        print("# chirpDriverTest: CHIRP classes skipped (set CHIRP_PATH or install chirp)")
        return
    from chirp import chirp_common, errors, memmap
    classes = [c for c in vars(cc).values() if isinstance(c, type) and issubclass(c, cc.CrucibleRadio)
               and c._row is not None]
    check(len(classes) == len(cc.RADIOS), "chirp: one class for each table row (%d)" % len(classes))
    for cls in classes:
        check(not issubclass(cls, (chirp_common.CloneModeRadio, chirp_common.LiveRadio)),
              "serial: %s is not offered by Download or Upload" % cls.__name__)
        check(not hasattr(cls, "sync_in") and not hasattr(cls, "sync_out") and not hasattr(cls, "detect_from_serial"),
              "serial: %s has no clone or detection methods" % cls.__name__)

    class Pipe:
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
    # chirp_common's tone lists are the driver's
    check(tuple(chirp_common.TONES) == cc.CHIRP_TONES and tuple(chirp_common.DTCS_CODES) == cc.CHIRP_DCS,
          "chirp: the driver's tone lists are CHIRP's")
    # power: each row's byte reads as the firmware's level, shown with its base label; watts rise
    seen_bytes = False
    for row in cc.RADIOS:
        klass = find_class(cc.row_model(row))
        count, pb = len(row["power"]), row["power_bytes"]
        for byte in range(0, 11):
            if byte == 0:
                want = count		# "Radio"
            elif pb:
                want = max(l for l in range(count) if l == 0 or pb[l] <= byte)
                seen_bytes = seen_bytes or want != ((min(byte - 1, 9)) * (count - 1) + 4) // 9
            elif count >= 7:
                want = min(max(byte - 1 - max(9 - count, 0), 0), count - 1)
            else:
                want = (min(byte - 1, 9) * (count - 1) + 4) // 9
            r = bytearray(blank_flat())
            rec = bytearray(record("Pwr"))
            rec[0x19] = byte
            put_channel(r, 1, bytes(rec))
            put_area(r, [])
            rd = klass(memmap.MemoryMapBytes(cc.strip_metadata(cc.make_img(bytes(r), row["board_name"])[0])[0]))
            m = rd.get_memory(1)
            shown = (row["power"] + ["Radio"])[want]
            check(str(m.power) == shown, "power: %s byte %d shows %s, got %s" % (klass.MODEL, byte, shown, m.power))
            # an unchanged power keeps its byte, also 0 and an equivalent one
            rd.set_memory(m)
            check(rd._syn.rows[0][3][0x19] == byte, "power: %s byte %d is kept when the level is unchanged" % (klass.MODEL, byte))
        levels = klass(memmap.MemoryMapBytes(cc.strip_metadata(cc.make_img(bytes(r), row["board_name"])[0])[0])).get_features().valid_power_levels
        watts = [10 ** (float(lv) / 10) / 1000 for lv in levels]		# exact, not CHIRP's 0.1 W rounding
        radio_lv, levels, watts = levels[-1], levels[:-1], watts[:-1]
        check(str(radio_lv) == "Radio" and all(radio_lv != lv and int(radio_lv) < int(lv) for lv in levels),
              "power: %s's last choice is Radio, below every level" % klass.MODEL)
        check([str(lv) for lv in levels] == row["power"] and all(a < b for a, b in zip(watts, watts[1:])),
              "power: %s's levels are its labels with rising watts (%r)" % (klass.MODEL, watts))
        check(all(levels[i] != levels[j] for i in range(len(levels)) for j in range(i)),
              "power: no two of %s's levels compare equal" % klass.MODEL)
        for label, w in zip(row["power"], watts):
            lw = label_watts(label)
            check(lw is None or abs(w - lw) < 0.0001, "power: %s %s carries the watts it states (%.4f)" % (klass.MODEL, label, w))
    test_radio_power()
    check(seen_bytes, "power: a board's own bytes decide a level the spread rule would get wrong")
    # a new channel without power gets the default level; a chosen level writes its byte
    flat = many_digital()
    rd, _ = chirp_radio(flat)
    k = next(k for k in range(1, 200) if rd.get_memory(k).empty)
    m = chirp_common.Memory(k)
    m.name, m.freq = "", 146430000
    rd.set_memory(m)
    rec = rd._syn.rows[k - 1][3]
    check(rec[0x19] == cc.level_byte(ROW["power_default"], len(ROW["power"]), ROW["power_bytes"]) and rec[:8] == b"146.4300",
          "chirp: a new channel without power or name gets the default level and its frequency as its name")
    check(rd.get_memory(k).comment == "Slot %d" % rd._syn.rows[k - 1][0], "chirp: the Comment names the slot")
    m = rd.get_memory(k)
    m.comment = "Slot 3"
    rd.set_memory(m)
    check(rd._syn.rows[k - 1][0] != 3 and rd.get_memory(k).comment == "Slot %d" % rd._syn.rows[k - 1][0],
          "chirp: an edited Comment moves nothing")
    for what, attr, val in (("DMR", "mode", "DMR"), ("AM", "mode", "AM"), ("a long name", "name", "x" * 17)):
        m = rd.get_memory(k)
        try:
            setattr(m, attr, val)
        except Exception:
            continue
        check(rd.validate_memory(m), "chirp: %s does not validate" % what)
        try:
            rd.set_memory(m)
            check(False, "chirp: %s is refused" % what)
        except errors.RadioError:
            pass
    for n in (0, rd.get_features().memory_bounds[1] + 1):
        try:
            rd.get_memory(n)
            check(False, "chirp: row %d does not exist" % n)
        except errors.InvalidMemoryLocation:
            pass


def test_radio_power():
    """"Radio" writes byte 0, a level writes its byte, and CHIRP's import and CSV export keep or map the choice"""
    from chirp import chirp_common, import_logic, memmap
    for row in cc.RADIOS:
        klass = find_class(cc.row_model(row))
        count, pb = len(row["power"]), row["power_bytes"]
        f = bytearray(blank_flat())
        for n, byte in ((1, 0), (2, cc.level_byte(row["power_default"], count, pb))):
            rec = bytearray(record("Pwr%d" % n))
            rec[0x19] = byte
            put_channel(f, n, bytes(rec))
        put_area(f, [])
        flat = bytes(f)
        img = cc.make_img(flat, row["board_name"])[0]
        rd = klass(memmap.MemoryMapBytes(cc.strip_metadata(img)[0]))
        rf = rd.get_features()
        levels = rf.valid_power_levels
        who = "power: %s" % klass.MODEL
        check(cc.merge(flat, rd._syn.pack())[0] == flat, "%s: an unchanged image merges with no difference" % who)
        # picking Radio on a channel with a level writes 0; picking a level on a Radio channel writes its byte
        for k, pick, byte in [(2, levels[-1], 0)] + [(1, levels[i], cc.level_byte(i, count, pb)) for i in range(count)]:
            m = rd.get_memory(k)
            m.power = pick
            check(rd.validate_memory(m) == [], "%s: %s validates" % (who, pick))
            rd.set_memory(m)
            check(rd._syn.rows[k - 1][3][0x19] == byte, "%s: picking %s writes byte %d" % (who, pick, byte))
        rd = klass(memmap.MemoryMapBytes(cc.strip_metadata(img)[0]))

        def imported(power, k=3):
            src = chirp_common.Memory(k)
            src.name, src.freq, src.power = "Imp", rd.get_memory(1).freq, power
            rd.set_memory(import_logic.import_mem(rd, rf, src, mem_cls=chirp_common.Memory))
            return rd._syn.rows[k - 1][3][0x19]
        check(imported(rd.get_memory(1).power) == 0, "%s: a copied Radio channel stays Radio" % who)
        check(imported(chirp_common.parse_power("%.1fW" % 0.1)) == 0, "%s: a CSV's 0.1W is Radio" % who)
        lowest = cc.level_watts(row)[0]
        for watts in (lowest, 0.8, 1, 4, 5, 10, 25, 50, 1500):
            check(imported(chirp_common.AutoNamedPowerLevel(watts)) != 0, "%s: %s W imports as a real level" % (who, watts))
        # CHIRP maps by the closest watts, so a power far below the lowest level lands on Radio's 0.1 W
        check(imported(chirp_common.AutoNamedPowerLevel(0.1)) == 0, "%s: 0.1 W imports as Radio" % who)
        check(imported(None) == cc.level_byte(count - 1, count, pb), "%s: a source without power gets the top level" % who)
        # without CHIRP's import mapping (the command line), set_memory maps the same way
        m = rd.get_memory(1)
        for power, want in ((chirp_common.AutoNamedPowerLevel(0.1), 0),
                            (chirp_common.AutoNamedPowerLevel(0.2), cc.level_byte(0, count, pb))):
            m.power = power
            rd.set_memory(m)
            check(rd._syn.rows[0][3][0x19] == want, "%s: set_memory of %s writes byte %d" % (who, power, want))
        # a new row with no power keeps the factory default level's byte
        m = chirp_common.Memory(4)
        m.name, m.freq = "New", rd.get_memory(1).freq
        rd.set_memory(m)
        check(rd._syn.rows[3][3][0x19] == cc.level_byte(row["power_default"], count, pb), "%s: a new row's default" % who)


# ── round 10: input values are bounded before they are encoded ──

def refuses(fn, *args, **kw):
    """True when fn refuses with CrucibleError (nothing else: a ValueError would be an unhandled crash in CHIRP)"""
    try:
        fn(*args, **kw)
    except cc.CrucibleError:
        return True
    except Exception as e:
        check(False, "r10: %s raised %s, not a refusal (%s)" % (getattr(fn, "__name__", fn), type(e).__name__, e))
        return True
    return False


def good_fm(**kw):
    """encode_fm's arguments for a plain channel, with kw replacing some"""
    args = dict(old=None, name="Ok", rx_hz=146520000, tx_hz=146520000, wide=True, rx_only=False, skip=False, power=1,
                tx_tone=None, rx_tone=None)
    args.update(kw)
    return args


def test_r10_encoders():
    """bcd_digits, tone_word and encode_fm refuse every value they cannot hold exactly; none is cut, rounded or
    dropped (blocker r10: 1465.2 MHz became 146.520 MHz)"""
    for v in (10 ** 8, 146520000, -1, 1.5, "1", True, None):
        check(refuses(cc.bcd_digits, v), "r10: bcd_digits refuses %r (8 digits hold 0-99999999)" % (v,))
    check(cc.bcd_digits(99999999) == bytes([0x99] * 4) and cc.bcd_digits(0) == bytes(4), "r10: bcd_digits takes 0-99999999")
    check(cc.encode_fm(**good_fm())[0x10:0x14] == bcd(146520000 // 10), "r10: a good channel encodes")
    for what, kw in (("1465.2 MHz receive", {"rx_hz": 1465200000}), ("1465.2 MHz transmit", {"tx_hz": 1465200000}),
                     ("1 GHz", {"rx_hz": 1000000000}), ("a negative transmit", {"tx_hz": -53480000}),
                     ("0 Hz", {"rx_hz": 0}), ("a 5 Hz step", {"rx_hz": 146520005}), ("a float", {"rx_hz": 146520000.5}),
                     ("text", {"rx_hz": "146520000"}), ("a bool", {"tx_hz": True}), ("power 11", {"power": 11}),
                     ("power -1", {"power": -1}), ("power 1.0", {"power": 1.0}), ("an empty name", {"name": ""}),
                     ("a 17-character name", {"name": "x" * 17}), ("a control character", {"name": "a\x01"}),
                     ("Latin-1", {"name": "Caf\xe9"}), ("wide 1", {"wide": 1}), ("skip 'S'", {"skip": "S"}),
                     ("tone word 0x4000", {"tx_tone": 0x4000}), ("tone word 0", {"rx_tone": 0}),
                     ("a short old record", {"old": bytes(20)})):
        check(refuses(cc.encode_fm, **good_fm(**kw)), "r10: encode_fm refuses %s" % what)
    for spec in (("DTCS-R", 23, "N"), ("Tone", 88.4, None), ("Tone", 300.0, None), ("Tone", "88.5", None),
                 ("DTCS", 24, "N"), ("DTCS", 23.5, "N"), ("DTCS", 23, "X"), ("DTCS", 23, None), ("Cross", 1, None)):
        check(refuses(cc.tone_word, *spec), "r10: tone_word refuses %r" % (spec,))
    check(cc.tone_word("Tone", 88.5, None) == 0x0885 and cc.tone_word("DTCS", 23, "R") == 0xC023 and
          cc.tone_word("", 0, None) is None, "r10: tone_word encodes the tones it has")


def test_r10_fuzz_encoders():
    """Seeded fuzz: encode_fm with one out-of-range value among good ones always refuses"""
    import random
    rnd = random.Random(int(os.environ.get("CHIRP_FUZZ_SEED", "597")) + 10)
    bad = {"rx_hz": lambda: rnd.choice((rnd.randint(10 ** 9, 10 ** 12), -rnd.randint(1, 10 ** 9), 0,
                                         rnd.randint(1, 10 ** 8) * 10 + rnd.randint(1, 9), rnd.random() * 1e8 + 0.5)),
           "power": lambda: rnd.choice((rnd.randint(11, 300), -rnd.randint(1, 50), 2.5)),
           "name": lambda: rnd.choice(("", "x" * rnd.randint(17, 40), "".join(chr(rnd.randint(0, 31)) for _ in range(3)))),
           "tx_tone": lambda: rnd.choice((0x4000, 0x9023, 0x8089, 0x0100, 0x3001, 0)),
           "wide": lambda: rnd.choice((0, 1, "y", None))}
    bad["tx_hz"] = bad["rx_hz"]
    bad["rx_tone"] = bad["tx_tone"]
    n = int(os.environ.get("CHIRP_FUZZ_N", "300"))
    for i in range(n):
        field = rnd.choice(sorted(bad))
        value = bad[field]()
        check(refuses(cc.encode_fm, **good_fm(**{field: value})), "r10 fuzz %d: encode_fm refuses %s=%r" % (i, field, value))


def r10_cases():
    """(what, field changes) a CHIRP memory can carry that this radio cannot hold"""
    return (("1465.2 MHz", {"freq": 1465200000}), ("a 1465.2 MHz split", {"duplex": "split", "offset": 1465200000}),
            ("a negative transmit", {"duplex": "-", "offset": 200000000}), ("a zero offset", {"duplex": "+", "offset": 0}),
            ("tone mode DTCS-R", {"tmode": "DTCS-R"}), ("cross mode Foo", {"tmode": "Cross", "cross_mode": "Foo->Bar"}),
            ("DCS polarity XX", {"dtcs_polarity": "XX"}), ("skip P", {"skip": "P"}), ("mode AM", {"mode": "AM"}),
            ("duplex x", {"duplex": "x"}), ("a float frequency", {"freq": 146520000.5}), ("a name of 123", {"name": 123}),
            ("a 5 Hz step", {"freq": 146520005}), ("tone 88.4", {"tmode": "Tone", "rtone": 88.4}),
            ("DCS 24", {"tmode": "DTCS", "dtcs": 24}), ("empty 1", {"empty": 1}),
            ("a 17-character name", {"name": "x" * 17}))


def r10_apply(m, changes):
    """Set fields on m past Memory's own checks, as code that skips them can (CHIRP's own values are checked there)"""
    for k, v in changes.items():
        m.__dict__[k] = v


def test_r10_set_memory():
    """Through set_memory alone (CHIRP's command line skips validate_memory), every value this radio cannot hold is a
    RadioError, the row is as it was, and the merge writes nothing"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import errors
    flat = many_digital()
    radio, _ = chirp_radio(flat)
    k = row_of(radio, 1)
    before = radio._syn.pack()
    for what, changes in r10_cases():
        m = radio.get_memory(k)
        r10_apply(m, changes)
        try:
            radio.set_memory(m)
            check(False, "r10: set_memory refuses %s" % what)
        except errors.RadioError:
            pass
        except Exception as e:
            check(False, "r10: set_memory of %s raised %s, not a RadioError (%s)" % (what, type(e).__name__, e))
        check(radio._syn.pack() == before, "r10: after %s the rows are as they were" % what)
        check(radio.validate_memory(m), "r10: %s does not validate" % what)
    merged, report = cc.merge(flat, radio._syn.pack())
    check(merged == flat and not report, "r10: the merge writes nothing")
    # an empty row: set_memory never runs into one with a bad frequency
    free = next(k for k in range(1, 50) if radio.get_memory(k).empty)
    m = radio.get_memory(free)
    r10_apply(m, {"empty": False, "freq": 1465200000, "name": "Far"})
    try:
        radio.set_memory(m)
        check(False, "r10: a new channel at 1465.2 MHz is refused")
    except errors.RadioError:
        pass
    check(radio.get_memory(free).empty, "r10: the free row stays free")


def test_r10_fuzz_set_memory():
    """Seeded fuzz: random out-of-range values through set_memory, then the merge: the codeplug is never written"""
    if not cc.HAVE_CHIRP:
        return
    import random
    from chirp import errors
    rnd = random.Random(int(os.environ.get("CHIRP_FUZZ_SEED", "597")) + 11)
    flat = many_digital()
    radio, _ = chirp_radio(flat)
    count = radio.get_features().memory_bounds[1]
    gens = (lambda: {"freq": rnd.choice((rnd.randint(10 ** 9, 10 ** 11), -rnd.randint(1, 10 ** 8), 0, rnd.randint(1, 13600000) * 10,
                                         rnd.randint(17500000, 39999999) * 10, rnd.randint(14400000, 14800000) * 10 + 5))},
            lambda: {"duplex": "split", "offset": rnd.choice((rnd.randint(10 ** 9, 10 ** 11), -5, 121500000, 0))},
            lambda: {"duplex": rnd.choice(("+", "-")), "offset": rnd.choice((rnd.randint(2 * 10 ** 8, 10 ** 10), -600000, 0))},
            lambda: {"tmode": rnd.choice(("DTCS-R", "TSQL-R", "Tone ", "x", None))},
            lambda: {"tmode": "Cross", "cross_mode": rnd.choice(("Foo->Bar", "Tone->", "->DTCS ", "", None))},
            lambda: {"dtcs_polarity": rnd.choice(("XX", "N", "NNN", "", None))},
            lambda: {"skip": rnd.choice(("P", "s", " ", None))},
            lambda: {"mode": rnd.choice(("AM", "DMR", "DV", "fm", None))},
            lambda: {"tmode": "Tone", "rtone": rnd.choice((88.4, 0.0, 301.0, -1.0, float("nan")))},
            lambda: {"tmode": "DTCS", "dtcs": rnd.choice((24, 0, 778, -23))},
            lambda: {"name": rnd.choice(("x" * rnd.randint(17, 30), "\x07bell", "Caf\xe9", 7))})
    n = int(os.environ.get("CHIRP_FUZZ_N", "300"))
    refused = 0
    for i in range(n):
        k = rnd.randint(1, count)
        m = radio.get_memory(k)
        if m.empty:
            r10_apply(m, {"empty": False, "freq": 146520000, "name": "New"})
        changes = rnd.choice(gens)()
        if changes.get("tmode") == "Cross" and changes.get("cross_mode") == "Tone->":
            changes["cross_mode"] = "Foo"	# Tone-> is a mode this radio has
        r10_apply(m, changes)
        before = radio._syn.pack()
        try:
            radio.set_memory(m)
            check(False, "r10 fuzz %d: set_memory refuses %r" % (i, changes))
        except errors.RadioError:
            refused += 1
        except Exception as e:
            check(False, "r10 fuzz %d: %r raised %s, not a RadioError" % (i, changes, type(e).__name__))
        check(radio._syn.pack() == before, "r10 fuzz %d: the rows are as they were" % i)
    merged, report = cc.merge(flat, radio._syn.pack())
    check(refused == n and merged == flat and not report, "r10 fuzz: %d of %d refused, and the merge writes nothing" % (refused, n))


def test_r10_validate():
    """validate_memory: a band's top edge and a 10 Hz step validate, an empty row validates, and a receive-only
    channel names no transmit power"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import chirp_common
    flat = many_digital()
    radio, _ = chirp_radio(flat)
    k = row_of(radio, 1)
    for hz in (174000000, 146521000, 137000000):
        m = radio.get_memory(k)
        m.freq = hz
        check(radio.validate_memory(m) == [], "r10: %d Hz validates (%r)" % (hz, [str(x) for x in radio.validate_memory(m)]))
        radio.set_memory(m)
    m = radio.get_memory(k)
    m.freq = 440000000
    m.freq = 480000000
    check(radio.validate_memory(m) == [], "r10: 480.000 MHz validates")
    check(radio.validate_memory(chirp_common.Memory(k, True)) == [], "r10: an empty memory validates")
    row = next(r for r in cc.RADIOS if r["power_bands"] and any(b[2] != r["power"] for b in r["power_bands"]))
    lo, hi, names = next(b for b in row["power_bands"] if b[2] != row["power"] and any(a <= b[0] <= c for a, c in registry_tx_bands(row)))
    f = bytearray(blank_flat())
    rec = bytearray(record("RxOnly", rx=446000000, rx_only=True))
    rec[0x14:0x18] = bcd(((lo + hi) // 2 // 10000 * 10000) // 10)
    rec[0x19] = 10
    put_channel(f, 1, bytes(rec))
    tx = bytearray(rec)
    tx[0x33] &= ~0x04
    put_channel(f, 2, bytes(tx))
    put_area(f, [])
    rd, _ = chirp_radio(bytes(f), row)
    check(rd.get_memory(1).comment == "Slot 1", "r10: a receive-only channel names no transmit power (%r)" % rd.get_memory(1).comment)
    check("power" in rd.get_memory(2).comment, "r10: a transmitting one still names its band's power (%r)" % rd.get_memory(2).comment)


def test_r10_merge_edits():
    """Without CHIRP: rows edited, added and deleted with the driver's encoder merge into those slots only; duplicate
    slots and an unproven codeplug are refused"""
    flat = many_digital()
    img, cp = cc.make_img(flat, FIRST)
    syn = cc.Synthetic.parse(cc.strip_metadata(img)[0])
    rows = {r[0]: r for r in syn.rows}
    rows[1][3] = cc.encode_fm(rows[1][3], "Edited", 146550000, 146550000, False, False, True, 3, 0x1000, None)
    new_slot = next(s for s, r in sorted(rows.items()) if r[1] == 0 and s > 200)
    rows[new_slot][1] = 1
    rows[new_slot][3] = cc.encode_fm(None, "Added", 446100000, 446100000, True, False, False, 2, None, None)
    rows[130][1] = 0
    merged, report = cc.merge(flat, syn.pack())
    allowed = slot_span(1) | slot_span(new_slot) | slot_span(130)
    check(set(changed(flat, merged)) <= allowed and len(report) == 3, "r10: edit, add and delete change those slots only (%r)" % report)
    cpm = cp_of(merged)
    check(cpm.channel(1).name == "Edited" and cpm.channel(1).skip and cpm.lock_reason(1) is None, "r10: the edit is a plain FM channel")
    check(cpm.channel(new_slot).name == "Added" and cpm.lock_reason(new_slot) is None, "r10: the new channel is a plain FM channel")
    check(not cpm.in_use(130), "r10: the deleted channel's in-use bit is clear")
    payload = cc.strip_metadata(img)[0]
    dup = bytearray(payload)
    dup[96 + 64:96 + 128] = dup[96:96 + 64]
    try:
        cc.merge(flat, bytes(dup))
        check(False, "r10: duplicate slots are refused")
    except cc.CrucibleError:
        pass
    erased = bytearray(flat)
    erased[0xE000:0xF000] = b"\xff" * 4096
    forged = bytearray(payload)
    forged[16:48] = hashlib.sha256(bytes(erased)).digest()
    try:
        cc.merge(bytes(erased), bytes(forged))
        check(False, "r10: a codeplug with an erased area is refused, even with its own SHA-256")
    except cc.CrucibleError as e:
        check("offered" in str(e), "r10: ...because no slot can be offered (%s)" % e)


# ── File > Load Module, File > Open, Save and Save As, as CHIRP does them ──

def load_module(path):
    """CHIRP's ChirpMain.load_module (chirp/wxui/main.py): re-registration allowed, the file run as chirp.loaded.<name>"""
    import importlib.util
    from chirp import directory
    directory.enable_reregistrations()
    name = "chirp.loaded.%s" % os.path.splitext(os.path.basename(path))[0]
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    module._was_loaded = True
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def open_as_alias(path):
    """File > Open of CHIRP before 2026-12-17 (31a5fe30), on any CHIRP: get_radio_by_image made a subclass named
    DynamicRadioAlias of the driver the footer names, with the footer's vendor, model and variant"""
    from chirp import directory
    meta = footer(path)
    rclass = next(c for c in directory.DRV_TO_RADIO.values()
                  if (c.VENDOR, c.MODEL) == (meta["vendor"], meta["model"]))

    class DynamicRadioAlias(rclass):
        _orig_rclass = rclass
        VENDOR = meta["vendor"]
        MODEL = meta["model"]
        VARIANT = meta.get("variant")

    return DynamicRadioAlias(path)


def footer(path):
    raw = open(path, "rb").read()
    return json.loads(base64.b64decode(raw[raw.index(cc.MAGIC) + len(cc.MAGIC):]))


def test_load_module():
    """The driver loaded twice by Load Module; every radio's image opened, saved, saved as and reopened through CHIRP's
    directory, and as the older CHIRP's alias class"""
    if not cc.HAVE_CHIRP:
        return
    from chirp import directory, errors
    saved = (dict(directory.DRV_TO_RADIO), dict(directory.RADIO_TO_DRV), directory.ALLOW_DUPS,
             sys.modules.get("chirp.loaded.crucible_chirp"))
    log = logging.getLogger("chirp.directory")
    level = log.level
    log.setLevel(logging.ERROR)		# one "Replacing existing driver id" a radio a load
    try:
        load_module(DRIVER_PATH)
        mod = load_module(DRIVER_PATH)
        flat = many_digital()
        images = {}
        for row in cc.RADIOS:
            want = {"rclass": cc.class_name(row), "vendor": cc.VENDOR, "model": cc.row_model(row), "variant": ""}
            d = tempfile.mkdtemp(dir=TMP)
            edit = os.path.join(d, "EDIT.img")
            open(edit, "wb").write(cc.make_img(flat, row["board_name"])[0])
            images[want["rclass"]] = edit
            for how, opener in (("File > Open", directory.get_radio_by_image), ("an alias class", open_as_alias)):
                what = "load module: %s by %s" % (want["model"], how)
                try:
                    radio = opener(edit)
                    check(isinstance(radio, getattr(mod, want["rclass"])), "%s gives the module loaded last" % what)
                    m = radio.get_memory(1)
                    m.name = "Renamed"
                    radio.set_memory(m)
                    for out in (edit, os.path.join(d, "as-%d.img" % (opener is open_as_alias))):
                        radio.save(out)
                        meta = footer(out)
                        check({k: meta.get(k) for k in want} == want, "%s: the saved footer names the driver (%r)" % (what, meta))
                        for again in (directory.get_radio_by_image, open_as_alias):
                            check(again(out).get_memory(1).name == "Renamed", "%s: the saved file reopens" % what)
                        r = run_importer("--merge", _flat_file(d, flat), out, out + ".bin")
                        check(r.returncode == 0 and "Renamed" in r.stdout, "%s: the saved file merges (%r)" % (what, r.stdout))
                        os.unlink(out + ".bin")
                    # CHIRP's Developer > Reload Driver: the module again, a new radio given this one's image
                    reloaded = getattr(load_module(DRIVER_PATH), want["rclass"])(None)
                    reloaded._mmap = radio._mmap
                    reloaded.process_mmap()
                    check(reloaded.get_memory(1).name == "Renamed", "%s: Reload Driver keeps the image" % what)
                    mod = sys.modules["chirp.loaded.crucible_chirp"]
                except errors.RadioError as e:
                    check(False, "%s: %s" % (what, e))
        # an image whose rows are another radio's stays refused, whatever class opens it
        mine, other = cc.class_name(cc.RADIOS[0]), cc.class_name(cc.RADIOS[-1])
        raw = open(images[mine], "rb").read()
        wrong = os.path.join(TMP, "wrong-radio.img")
        open(wrong, "wb").write(open(images[other], "rb").read().split(cc.MAGIC)[0] + raw[raw.index(cc.MAGIC):])
        for opener in (directory.get_radio_by_image, open_as_alias):
            try:
                opener(wrong)
                check(False, "load module: another radio's image is refused")
            except errors.RadioError as e:
                check(str(e) == "the image is for %s, not %s" % (other, mine), "load module: ...naming both radios (%s)" % e)
    finally:
        for table, before in ((directory.DRV_TO_RADIO, saved[0]), (directory.RADIO_TO_DRV, saved[1])):
            table.clear()
            table.update(before)
        directory.ALLOW_DUPS = saved[2]
        log.setLevel(level)
        if saved[3] is None:
            sys.modules.pop("chirp.loaded.crucible_chirp", None)
        else:
            sys.modules["chirp.loaded.crucible_chirp"] = saved[3]


def _flat_file(d, flat):
    path = os.path.join(d, "FULL.bin")
    open(path, "wb").write(bytes(flat))
    return path


ONLY = os.environ.get("CHIRP_TESTS", "").split(",") if os.environ.get("CHIRP_TESTS") else None
try:
    for t in (test_goldens, test_banks, test_mutation, test_settings_trust, test_tags, test_area, test_layout, test_zones,
              test_importer, test_chirp, test_blockers, test_fuzz, test_table, test_r3_hidden_tag, test_r3_record_facts,
              test_r3_constructor_alias, test_r3_interior_footer, test_r3_file_paths, test_r3_table_span,
              test_r4_system_fallback, test_r4_zone_layout, test_r6_no_links, test_synthetic, test_edits,
              test_merge_refusals, test_merge_bit_guard, test_transfers, test_r9_frozen, test_r9_clone,
              test_r9_serializers, test_r9_air_band, test_r10_encoders, test_r10_fuzz_encoders, test_r10_set_memory,
              test_r10_fuzz_set_memory, test_r10_validate, test_r10_merge_edits, test_load_module):
        if ONLY is None or t.__name__ in ONLY:
            t()
finally:
    shutil.rmtree(TMP, ignore_errors=True)
print("chirpDriverTest: %s" % ("FAILED (%d)" % failures if failures else "ok"))
sys.exit(1 if failures else 0)
