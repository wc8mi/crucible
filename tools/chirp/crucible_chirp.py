# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""CHIRP driver for radios that run Crucible firmware: phase 1, read only.

This version reads a codeplug image file and shows its channels and zones. It writes nothing: no serial port, no
radio, no set_memory. Phase 1 of docs/crucible/chirp-plan.md (section 12); the design is docs/crucible/adr/017-chirp-driver.md.

The rule: CHIRP edits plain FM channels only. Every other channel (DMR, and every kind that has a tag: P25, NXDN, YSF,
M17, trunked, another editor's) is LOCKED: it is shown, never changed. Where the driver cannot tell (the settings
area is unreadable) the whole image is locked (plan section 5, classification).

It is written from Crucible's specs, not from any other CHIRP driver:

- docs/spec/open-firmware-cps.md: the codeplug image (channels, zones);
- docs/spec/codeplug-settings.md and docs/spec/channel-modes.md: the settings area and the channel tags.

The image layout and the classification need only the Python standard library, so `python3 crucible_chirp.py
--self-test` and tests/host/chirpDriverTest.py run without CHIRP. Load the module in CHIRP with Help > Developer Mode,
then File > Load Module. Support is at Crucible's issues (ISSUES below), never at CHIRP's.

Image file: made by `python3 crucible_chirp.py --make-img --radio <radio> IN.bin OUT.img` from the flat codeplug image
`tools/cps_client.py read` stores (file offset = image address, open-firmware-cps.md 7.1; the Codeplug Editor's
`.bin`): exactly 0xAEE60 bytes, or 0x120000 and more. The .img is those bytes and CHIRP's footer. CHIRP's File > Open
reads the footer to find this driver.
"""

import base64
import json
import logging
import struct
import zlib

try:
    from chirp import chirp_common, directory, errors, memmap
    from chirp.settings import RadioSetting, RadioSettingGroup, RadioSettingValueString
    HAVE_CHIRP = True
except ImportError:		# the self-test and the host test run without CHIRP
    HAVE_CHIRP = False

LOG = logging.getLogger(__name__)

# generated: tools/crucible_chirp_radios.py; edit crucible.toml and boards/*/board.toml
ISSUES = 'https://github.com/wc8mi/crucible/issues'
RADIOS = [
    {'board': 'd578uv',
     'board_name': 'AT-D578UV',
     'model_name': 'AnyTone AT-D578UV',
     'base': 0,
     'link': 'usb',
     'power': ['1W', '10W', '25W', '45W'],
     'power_bytes': None,
     'power_default': 0,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [220000000, 225000000, False, False],
                [108000000, 136000000, False, False],
                [87500000, 108000000, False, False]]},
    {'board': 'd578uva',
     'board_name': 'AT-D578UV-AT32',
     'model_name': 'AnyTone AT-D578UV',
     'base': 0,
     'link': 'usb',
     'power': ['1W', '10W', '25W', '45W'],
     'power_bytes': None,
     'power_default': 0,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [220000000, 225000000, False, False],
                [108000000, 136000000, False, False],
                [87500000, 108000000, False, False]]},
    {'board': 'db25d',
     'board_name': 'DB25-D',
     'model_name': 'Radioddity DB25-D PRO',
     'base': 0,
     'link': 'serial-cable',
     'power': ['L--', 'L-', 'L', 'M', 'H'],
     'power_bytes': None,
     'power_default': 2,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [18000000, 136000000, False, True],
                [174000000, 400000000, False, True],
                [480000000, 660000000, False, True]]},
    {'board': 'dm1701',
     'board_name': 'DM-1701',
     'model_name': 'Baofeng DM-1701',
     'base': 0,
     'link': 'usb',
     'power': ['250mW', '500mW', '1W', '2.5W', '5W'],
     'power_bytes': None,
     'power_default': 2,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [134000000, 136000000, False, True],
                [200000000, 260000000, False, True],
                [480000000, 520000000, False, True]]},
    {'board': 'dm32',
     'board_name': 'DM-32UV',
     'model_name': 'Baofeng DM-32UV',
     'base': 7340032,
     'link': 'serial-cable',
     'power': ['-L', 'L', 'M', 'H', 'H+'],
     'power_bytes': None,
     'power_default': 1,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [108000000, 136000000, False, False],
                [65000000, 108000000, False, False],
                [16000000, 65000000, False, True],
                [174000000, 400000000, False, True],
                [480000000, 628000000, False, True],
                [761000000, 880000000, False, True]]},
    {'board': 'dm36',
     'board_name': 'Baofeng DM-36',
     'model_name': 'Baofeng DM-36',
     'base': 7340032,
     'link': 'serial-cable',
     'power': ['-L', 'L', 'M', 'H', 'H+'],
     'power_bytes': None,
     'power_default': 1,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [108000000, 136000000, False, False],
                [65000000, 108000000, False, False],
                [16000000, 65000000, False, True],
                [174000000, 400000000, False, True],
                [480000000, 628000000, False, True],
                [761000000, 880000000, False, True]]},
    {'board': 'md9600',
     'board_name': 'MD-9600',
     'model_name': 'TYT MD-9600',
     'base': 0,
     'link': 'usb',
     'power': ['-L', 'L', 'M', 'H', 'H+'],
     'power_bytes': [1, 5, 6, 8, 10],
     'power_default': 1,
     'ranges': [[136000000, 174000000, True, False], [400000000, 480000000, True, False]]},
    {'board': 'mduv380',
     'board_name': 'MD-UV380',
     'model_name': 'TYT MD-UV380 5 W',
     'base': 0,
     'link': 'usb',
     'power': ['250mW', '500mW', '750mW', '1W', '2W', '3W', '4W', '5W'],
     'power_bytes': None,
     'power_default': 3,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [134000000, 136000000, False, True],
                [200000000, 260000000, False, True],
                [480000000, 520000000, False, True]]},
    {'board': 'mduv380',
     'board_name': 'MD-UV380 10W',
     'model_name': 'TYT MD-UV380 10 W',
     'base': 0,
     'link': 'usb',
     'power': ['250mW', '500mW', '750mW', '1W', '2W', '3W', '5W', '10W'],
     'power_bytes': None,
     'power_default': 3,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [134000000, 136000000, False, True],
                [200000000, 260000000, False, True],
                [480000000, 520000000, False, True]]},
]
# end generated


class CrucibleError(Exception):
    """A refusal or a failure, with a reason a user can read"""


# ── the image (open-firmware-cps.md 7) ──
#
# The driver's memory is the flat codeplug image `tools/cps_client.py read` stores: file offset = image address (7.1).
# The EEPROM image is at 0x00000-0x0FFFF, the flash codeplug image at 0x20000 on (flash image 0x7B000-0x8EE60 is
# 0x9B000-0xAEE60). The first MEMSIZE bytes are all the driver reads; a longer file (the editor's 0x120000 span) is
# trimmed to them. No other size is a flat image.

SECTOR = 4096
FLASH_END = 0xAEE60
FLASH_IMAGE_OFFSET = 0x20000		# flash image to image address (7.1)
MEMSIZE = FLASH_END
SPAN = 0x120000				# the Codeplug Editor's whole-image span


def flash(addr):
    """The image address of flash image address addr (the spec's tables give those)"""
    return addr + FLASH_IMAGE_OFFSET


IDENTITY = (0x00E0, 0x00EC)		# the radio's name and DMR ID (7.3.2): kept from the radio on upload
SETTINGS_BLOCK = (0x604B, 0x6060)	# the radio's own settings block (7.7): never written
VFOS = (0x7590, 0x7600)			# VFO A and B (7.2): a changed record would retune the radio
AREA = (0xE000, 0xF000)			# the codeplug settings area (codeplug-settings.md)
KEPT = (IDENTITY, SETTINGS_BLOCK, VFOS)	# taken from the radio on upload

CHANNEL_SIZE = 56
CHANNELS = 1024
BANK = 128
BANK0_BITMAP = 0x3780
BANK1_BITMAP = flash(0x7B1B0)		# each further bank 0x1C10 on
BANK_STRIDE = 16 + BANK * CHANNEL_SIZE

# channel record offsets (7.3.3)
CH_NAME, CH_RX, CH_TX, CH_MODE, CH_POWER = 0x00, 0x10, 0x14, 0x18, 0x19
CH_RX_TONE, CH_TX_TONE, CH_RX_GROUP, CH_CC, CH_CONTACT = 0x20, 0x22, 0x2B, 0x2C, 0x2E
CH_FLAG2, CH_FLAG4 = 0x31, 0x33
FLAG2_TS2 = 0x40
FLAG4_ZONE_SKIP, FLAG4_RX_ONLY, FLAG4_25K = 0x20, 0x04, 0x02
MODE_FM, MODE_DMR = 0, 1

ZONE_BITMAP = 0x8010
ZONE_BITMAP_SIZE = 0x20
ZONE_DATA = 0x8030
ZONES = 68
ZONE_SIZE = 0xB0
ZONE_MEMBERS = 80
ZONE_LAYOUT_BYTE = 0x806F		# 0x00-0x04: 80 channels per zone, above: 16 (7.2)

RX_GROUP_COUNTS = flash(0x8D620)
RX_GROUPS = flash(0x8D6A0)
RX_GROUP_SIZE = 80
RX_GROUP_COUNT = 76
RX_GROUP_MEMBERS = 32

TAG_KEY = 0x0400			# + channel - 1 (channel-modes.md 2)
TAG_FLAG_STANDS = 0x02			# flag bit 1: the base record stands on its own
AREA_VERSION = 1

KINDS = {1: "DMR Tier III trunked", 2: "P25 conventional", 3: "P25 trunked", 4: "NXDN conventional",
         5: "DMR AES-256", 7: "M17 voice", 9: "D-STAR", 103: "YSF (C4FM)"}

MAGIC = b"\x00\xffchirp\xeeimg\x00\x01"	# CHIRP's image footer (chirp_common.CloneModeRadio.MAGIC)
VENDOR = "Crucible"
META_SETTINGS_READ = "crucible_settings_read"


def bcd_digits(v, n=4):
    """n BCD bytes of v, least significant byte first (for tests that build records)"""
    s = "%0*d" % (2 * n, v)
    return bytes(int(s[i:i + 2], 16) for i in range(2 * n - 2, -2, -2))


def bcd_decode(b):
    """The value of BCD bytes, least significant byte first; None for a nibble above 9"""
    v = 0
    for byte in reversed(bytes(b)):
        hi, lo = byte >> 4, byte & 15
        if hi > 9 or lo > 9:
            return None
        v = v * 100 + hi * 10 + lo
    return v


def freq_decode(b):
    """Hz of a record's 4 BCD bytes, None when invalid or zero (the editor's getFreq)"""
    v = bcd_decode(b)
    return v * 10 if v else None


def tone_decode(word):
    """(mode, value, polarity) of a tone word (7.3.3): ("", None, None), ("Tone", 88.5, None), ("DTCS", 23, "N")"""
    if word in (0, 0xFFFF):
        return ("", None, None)
    if word & 0x8000:
        code = word & 0x0FFF
        digits = "%x" % code
        if any(c not in "01234567" for c in digits):
            return ("", None, None)
        return ("DTCS", int(digits), "R" if word & 0x4000 else "N")
    tenths = bcd_decode(struct.pack("<H", word))
    if tenths is None or tenths == 0:
        return ("", None, None)
    return ("Tone", tenths / 10.0, None)


def power_level(n, count, power_bytes=None):
    """The level (0-based) that channel byte 0x19 n (1 and up) names on a radio with count levels: the firmware's
    board_power_level (hal/board.h). power_bytes is the board's level bytes, or None"""
    n &= 0xFF
    if count == 0:
        return max(n - 1, 0)
    if power_bytes:
        level = 0
        while level + 1 < count and power_bytes[level + 1] <= n:
            level += 1
        return level
    if count >= 7:				# BOARD_POWER_DIRECT_MIN
        skip = 9 - count if count < 9 else 0
        step = max(n - 1, 0)
        step = step - skip if step > skip else 0
        return count - 1 if step >= count else step
    step = min(max(n - 1, 0), 9)
    return (step * (count - 1) + 4) // 9


def latin_name(b):
    """(text, ok) of a Latin-1 name field: ok when the text is printable and only 0x00 or 0xFF follow it (the
    editor's latinName)"""
    text, ok, end = "", True, False
    for c in bytes(b):
        if end:
            if c not in (0x00, 0xFF):
                ok = False
        elif c in (0x00, 0xFF):
            end = True
        else:
            if c < 0x20 or 0x7E < c < 0xA0:
                ok = False
            text += chr(c)
    return text, ok


def name_decode(b):
    raw = bytes(b).split(b"\xff")[0].split(b"\x00")[0]
    return raw.decode("ascii", "replace")


def name_check(record_name):
    """The tag's 16-bit name check of a channel's 16 name bytes as stored (channel-modes.md 2.2)"""
    h = 2166136261
    ended = False
    for byte in bytes(record_name)[:16]:
        if byte in (0x00, 0xFF):
            ended = True
        h ^= 0 if ended else byte
        h = (h * 16777619) & 0xFFFFFFFF
    return (h ^ (h >> 16)) & 0xFFFF


def area_state(b):
    """"valid", "empty", "continued", "bad" or "newer" for the 4 KB settings area b (codeplug-settings.md 2.3).

    "continued": the header's continuation field (bytes 12-15) is set, so more entries sit in another sector this
    driver does not read; the tags there are unknown."""
    b = bytes(b)
    if len(b) != SECTOR:
        return "bad"
    if b[:4] != b"RFKV":
        return "empty" if b == b"\xff" * len(b) else "bad"
    if b[4] != AREA_VERSION:
        return "newer" if b[4] > AREA_VERSION else "bad"
    hdr, n = b[5], struct.unpack_from("<H", b, 6)[0]
    if hdr < 16 or hdr + n > SECTOR or zlib.crc32(b[hdr:hdr + n]) != struct.unpack_from("<I", b, 8)[0]:
        return "bad"
    at = 0
    while at < n:
        if n - at < 4 or struct.unpack_from("<H", b, hdr + at + 2)[0] > n - at - 4:
            return "bad"
        at += 4 + struct.unpack_from("<H", b, hdr + at + 2)[0]
    if b[12:16] != b"\x00\x00\x00\x00":
        return "continued"
    return "valid"


def area_entries(b):
    """[(key, value)] of a "valid" or "continued" area, in their order; [] for any other"""
    b = bytes(b)
    if area_state(b) not in ("valid", "continued"):
        return []
    hdr, n = b[5], struct.unpack_from("<H", b, 6)[0]
    out, at = [], hdr
    while at < hdr + n:
        key, ln = struct.unpack_from("<HH", b, at)
        out.append((key, b[at + 4:at + 4 + ln]))
        at += 4 + ln
    return out


class Channel:
    """One channel record, decoded (7.3.3)"""

    def __init__(self, number, rec):
        self.number = number
        self.raw = bytes(rec)
        self.name = name_decode(rec[CH_NAME:CH_NAME + 16])
        self.rx_hz = freq_decode(rec[CH_RX:CH_RX + 4])
        self.tx_hz = freq_decode(rec[CH_TX:CH_TX + 4])
        self.mode = rec[CH_MODE]
        self.power = rec[CH_POWER]
        self.rx_tone = tone_decode(struct.unpack_from("<H", rec, CH_RX_TONE)[0])
        self.tx_tone = tone_decode(struct.unpack_from("<H", rec, CH_TX_TONE)[0])
        self.rx_only = bool(rec[CH_FLAG4] & FLAG4_RX_ONLY)
        self.wide = bool(rec[CH_FLAG4] & FLAG4_25K)
        self.skip = bool(rec[CH_FLAG4] & FLAG4_ZONE_SKIP)
        self.color_code = rec[CH_CC] & 0x0F
        self.timeslot = 2 if rec[CH_FLAG2] & FLAG2_TS2 else 1
        self.contact = struct.unpack_from("<H", rec, CH_CONTACT)[0]
        self.rx_group = rec[CH_RX_GROUP]

    @property
    def valid(self):
        return self.rx_hz is not None and self.tx_hz is not None


class Tag:
    """A channel's tag (channel-modes.md 2.1): its kind, flags and name check. A tag with a short or empty value is
    still a tag: its kind is None and the channel it names is locked"""

    def __init__(self, value):
        value = bytes(value)
        self.kind = value[0] if value else None
        self.check = struct.unpack_from("<H", value, 2)[0] if len(value) >= 4 else None
        self.flags = value[4] if len(value) >= 5 else 0
        self.block = bytes(value[9:] if self.flags & 0x04 else value[5:])

    def other_editor(self):
        """A kind another editor writes in the same area (channel-modes.md 2.5): its 6 and 8, and its kind 5 (AM
        receive), whose block never starts with 0x25 or 0x00. Kind 9 is D-STAR, ours"""
        return self.kind in (6, 8) or (self.kind == 5 and (len(self.block) < 2 or self.block[0] not in (0x25, 0)))

    def live(self, ch):
        """Live for channel ch's record (2.3): the check of its name, and flag bit 1 or a DMR receive-only record"""
        if self.kind in (None, 0, 0xFF) or self.check is None:
            return False
        if self.check != name_check(ch.raw[CH_NAME:CH_NAME + 16]):
            return False
        return bool(self.flags & TAG_FLAG_STANDS) or (ch.mode == MODE_DMR and ch.rx_only)


def _short(text, n=80):
    return text if len(text) <= n else text[:n - 3] + "..."


class Codeplug:
    """The driver's memory (MEMSIZE bytes), read only.

    settings_read: the person who made the image says it was read with the settings area (cps_client `radio`, `codeplug`
    or `all` regions, or the editor's whole image). An erased settings area then means "no tags". Without that
    statement an erased area is unknown: the image may have been read without it (the `qdmr` region leaves the sector
    out), and a digital channel's tag would be missing."""

    def __init__(self, data, settings_read=False):
        if len(data) != MEMSIZE:
            raise CrucibleError("image of %d bytes, not %d" % (len(data), MEMSIZE))
        self.data = bytes(data)
        self.settings_read = bool(settings_read)
        self._tags = None
        self._evidence = None

    @classmethod
    def from_flat(cls, flat, settings_read=False):
        """The Codeplug of a flat image (file offset = image address, as cps_client.py read stores it): exactly MEMSIZE
        bytes, or SPAN or more (the editor's image), of which the first MEMSIZE are read. Any other size is refused"""
        flat = bytes(flat)
        if len(flat) != MEMSIZE and len(flat) < SPAN:
            raise CrucibleError("image of %d bytes: a flat codeplug image has %d, or %d and more" % (
                len(flat), MEMSIZE, SPAN))
        return cls(flat[:MEMSIZE], settings_read)

    # ── channels ──
    @staticmethod
    def channel_at(n):
        """(bitmap offset, bit, record offset) of channel n (1-1024)"""
        if not 1 <= n <= CHANNELS:
            raise CrucibleError("channel %d is not 1-%d" % (n, CHANNELS))
        i = n - 1
        bitmap = BANK0_BITMAP if i < BANK else BANK1_BITMAP + (i // BANK - 1) * BANK_STRIDE
        return bitmap, i % BANK, bitmap + 16 + (i % BANK) * CHANNEL_SIZE

    def in_use(self, n):
        bitmap, bit, _ = self.channel_at(n)
        return bool(self.data[bitmap + bit // 8] & (1 << (bit % 8)))

    def record(self, n):
        _, _, at = self.channel_at(n)
        return bytes(self.data[at:at + CHANNEL_SIZE])

    def channel(self, n):
        """The Channel at n (whatever its record holds), or None when neither its in-use bit nor a tag marks it"""
        return Channel(n, self.record(n)) if self.occupied(n) else None

    def occupied(self, n):
        """True when channel n is in use or has a tag key: a tag marks a digital channel even when the base
        record's in-use bit is clear"""
        return self.in_use(n) or self.tag(n) is not None

    # ── the settings area and the tags ──
    def area(self):
        return bytes(self.data[AREA[0]:AREA[1]])

    def area_state(self):
        return area_state(self.area())

    def tags_known(self):
        """True when the tags can be read: a valid area, or an erased one the image's maker says was read"""
        state = self.area_state()
        return state == "valid" or (state == "empty" and self.settings_read)

    def _tag_map(self):
        if self._tags is None:
            self._tags = {k: v for k, v in area_entries(self.area())}
        return self._tags

    def tag(self, n):
        """The Tag stored for channel n, live or stale, or None. Any key counts, whatever its value holds"""
        v = self._tag_map().get(TAG_KEY + n - 1)
        return None if v is None else Tag(v)

    # ── the layout (open-firmware-cps.md 2: foreign codeplugs) ──
    def evidence(self):
        """(good, bad) in-use records of the open-firmware layout by the editor's rule (detect.js openfwEvidence):
        channels, zones and RX group lists. Contacts and the general settings are left out, as the radio does"""
        if self._evidence is not None:
            return self._evidence
        d = self.data
        good = bad = 0
        for n in range(1, CHANNELS + 1):
            if not self.in_use(n):
                continue
            rec = self.record(n)
            if rec == b"\xff" * CHANNEL_SIZE:
                continue			# erased flash: a never written area, not a bad record
            if freq_decode(rec[CH_RX:CH_RX + 4]) is None or freq_decode(rec[CH_TX:CH_TX + 4]) is None:
                bad += 1
                continue
            text, ok = latin_name(rec[:16])
            if ok and text:
                good += 1
            else:
                bad += 1
        per = 80 if d[ZONE_LAYOUT_BYTE] <= 4 else 16
        size = 16 + 2 * per
        for slot in range(ZONES):
            at = ZONE_DATA + slot * size
            if self.zone_in_use(slot) and d[at:at + size] != b"\xff" * size:
                text, ok = latin_name(d[at:at + 16])
                if ok and text:
                    good += 1
                else:
                    bad += 1
        for k in range(RX_GROUP_COUNT):
            count = d[RX_GROUP_COUNTS + k]
            if count in (0, 0xFF):
                continue
            if count > RX_GROUP_MEMBERS + 1:
                bad += 1
                continue
            at = RX_GROUPS + k * RX_GROUP_SIZE
            text, ok = latin_name(d[at:at + 16])
            if ok and text:
                good += 1
            else:
                bad += 1
        self._evidence = (good, bad)
        return self._evidence

    def foreign(self):
        """True when the image does not look like an open-firmware codeplug of ours: another firmware's records (the
        editor's rule: bad records and fewer than four good ones for each), a zone layout this driver does not read
        (16 channels a zone). The radio reads only the 68 zone bits and so does this"""
        good, bad = self.evidence()
        if bad > 0 and bad * 4 > good:
            return True
        if self.data[ZONE_LAYOUT_BYTE] > 4 and any(self.zone_in_use(s) for s in range(ZONES)):
            return True
        return False

    # ── classification (plan section 5) ──
    def settings_reason(self):
        """Why the tags cannot be trusted, or None"""
        state = self.area_state()
        if state == "newer":
            return "the settings area is a newer version than this driver reads"
        if state == "bad":
            return "the settings area is unreadable"
        if state == "continued":
            return "the settings area continues in a sector this driver does not read"
        if state == "empty" and not self.settings_read:
            return "the image has no settings area, so digital channels are unknown"
        return None

    def lock_reason(self, n):
        """Why CHIRP may not change channel n, or None when it is a plain FM channel it may edit (or an empty slot).

        1. An untrusted settings area (newer, bad, continued, or erased and not stated read) locks every occupied
           channel: a digital channel's tag may be hidden.
        2. The layout is an open-firmware one we understand.
        3. Any tag key at the channel, live or stale, locks it.
        4. A DMR record, a mode byte other than FM, or a record this driver cannot decode is locked.
        """
        if not self.occupied(n):
            return None			# an empty slot: nothing to lock (phase 2 decides whether it may be filled)
        why = self.settings_reason()
        if why is not None:
            return _short(why)
        if self.foreign():
            return "the codeplug is not in the layout this driver understands"
        t = self.tag(n)
        if t is not None:
            return _short(self.tag_text(t))
        if not self.in_use(n):
            return "a channel with no record"
        ch = Channel(n, self.record(n))
        if ch.mode == MODE_DMR:
            return "a DMR channel"
        if ch.mode != MODE_FM:
            return "a channel of mode %d, which this driver does not know" % ch.mode
        if not ch.valid:
            return "a channel whose frequency this driver cannot read"
        return None

    @staticmethod
    def tag_text(t):
        if t.kind is None:
            return "a channel with an unreadable tag"
        if t.other_editor():
            return "another editor's channel (kind %d)" % t.kind
        if t.kind in KINDS:
            return KINDS[t.kind]
        return "a channel of kind %d" % t.kind

    def locked(self, n):
        return self.lock_reason(n) is not None

    def image_reason(self):
        """Why the whole image is read only, or None. Phase 1 never writes; this is what phase 2 will check."""
        why = self.settings_reason()
        if why is not None:
            return why
        if self.foreign():
            return "the codeplug is not in the layout this driver understands"
        return None

    # ── zones (7.3.4) ──
    def zone_in_use(self, slot):
        return bool(self.data[ZONE_BITMAP + slot // 8] & (1 << (slot % 8)))

    def zones(self):
        """[(slot, name, [channel numbers])] of the zones in use, in slot order (80-channel layout only)"""
        if self.data[ZONE_LAYOUT_BYTE] > 4:
            return []
        out = []
        for slot in range(ZONES):
            base = ZONE_DATA + slot * ZONE_SIZE
            if not self.zone_in_use(slot) or self.data[base] in (0x00, 0xFF):	# as the radio's index_zones
                continue
            out.append((slot, name_decode(self.data[base:base + 16]), self.zone_members(slot)))
        return out

    def zone_members(self, slot):
        """The channels of a zone as the radio lists them: stop at 0, skip references to channels past 1024 or not in use"""
        base = ZONE_DATA + slot * ZONE_SIZE + 16
        members = []
        for k in range(ZONE_MEMBERS):
            n = struct.unpack_from("<H", self.data, base + 2 * k)[0]
            if n == 0:
                break
            if n <= CHANNELS and self.in_use(n):
                members.append(n)
        return members


# ── the importer: a flat image to a CHIRP .img ──

def row_model(row, names=None):
    """The model name CHIRP shows for a RADIOS row: two images of one radio (the AT32 and GD32 boards) share a model
    name, and the board name tells them apart"""
    names = names if names is not None else [r["model_name"] for r in RADIOS]
    if names.count(row["model_name"]) == 1:
        return row["model_name"]
    return "%s (%s)" % (row["model_name"], row["board_name"])


def pick_row(radio):
    """The one RADIOS row a board id, board name or model name names; CrucibleError when none or several"""
    key = radio.strip().lower()
    names = [r["model_name"] for r in RADIOS]
    hits = [r for r in RADIOS if key in (r["board"].lower(), r["board_name"].lower(), row_model(r, names).lower())]
    if len(hits) != 1:
        choices = ", ".join(row_model(r, names) for r in (hits or RADIOS))
        raise CrucibleError("%r names %s radio; use one of: %s" % (radio, "no" if not hits else "several", choices))
    return hits[0]


def class_name(row):
    return "Crucible" + "".join(c for c in row_model(row) if c.isalnum())


def make_img(flat, radio, settings_read=False):
    """The bytes of a CHIRP .img for flat (a flat codeplug image) and the radio named by `radio`: the driver's memory,
    then CHIRP's footer. Refuses what Codeplug.from_flat refuses"""
    row = pick_row(radio)
    cp = Codeplug.from_flat(flat, settings_read)
    meta = {"rclass": class_name(row), "vendor": VENDOR, "model": row_model(row), "variant": ""}
    if settings_read:
        meta[META_SETTINGS_READ] = True
    return cp.data + MAGIC + base64.b64encode(json.dumps(meta).encode()), cp


def strip_metadata(raw):
    """(data, metadata) of a file: its bytes before CHIRP's footer and the footer's JSON, {} when there is none"""
    idx = raw.find(MAGIC)
    if idx < 0:
        return raw, {}
    try:
        meta = json.loads(base64.b64decode(raw[idx + len(MAGIC):]).decode())
    except (ValueError, TypeError):
        meta = {}
    return raw[:idx], meta if isinstance(meta, dict) else {}


def summary(cp):
    """One short text of what an image holds, for the importer to print"""
    n = sum(1 for k in range(1, CHANNELS + 1) if cp.occupied(k))
    locked = sum(1 for k in range(1, CHANNELS + 1) if cp.locked(k))
    return "%d channels (%d locked), %d zones; settings area: %s; %s" % (
        n, locked, len(cp.zones()), cp.area_state(), cp.image_reason() or "layout ok")


# ── CHIRP ──

def _watts(label):
    """The watts a power label names ("2.5W", "500mW"), else None ("L", "H")"""
    s = label.strip().lower().replace(" ", "")
    try:
        if s.endswith("mw"):
            return float(s[:-2]) / 1000.0
        if s.endswith("w"):
            return float(s[:-1])
    except ValueError:
        pass
    return None


READ_ONLY = "this version of the Crucible driver reads image files only; it cannot write or talk to a radio"

# The Memory fields a locked channel fixes
LOCKED_FIELDS = ("empty", "name", "freq", "duplex", "offset", "mode", "tmode", "rtone", "ctone", "dtcs", "rx_dtcs",
                 "dtcs_polarity", "cross_mode", "power", "skip", "tuning_step", "comment")

if HAVE_CHIRP:
    class CrucibleRadio(chirp_common.FileBackedRadio, chirp_common.ExternalMemoryProperties,
                        chirp_common.ExperimentalRadio):
        """A radio running Crucible firmware, read only (phase 1). One subclass per radio, made from RADIOS.

        A FileBackedRadio and not a CloneModeRadio: CHIRP's Download and Upload lists offer clone-mode and live radios,
        so this class is never offered there and nothing here opens a serial port. A radio is opened from an image file
        (File > Open, made by this module's --make-img)."""
        VENDOR = VENDOR
        MODEL = "Radio"
        VARIANT = ""
        FILE_EXTENSION = "img"
        MAGIC = MAGIC
        _row = None

        def __init__(self, source):
            self.errors = []
            self.pipe = None
            self._mmap = None
            self._memobj = None
            self._metadata = {}
            self._cp = None
            if isinstance(source, str):
                self.load_mmap(source)
            elif isinstance(source, memmap.MemoryMapBytes):
                self._mmap = source
                self.process_mmap()
            else:
                raise errors.RadioError("the Crucible driver opens image files only, never a serial port (%s)" %
                                        READ_ONLY)

        @classmethod
        def get_prompts(cls):
            rp = chirp_common.RadioPrompts()
            rp.experimental = ("This driver is Crucible's, not CHIRP's, and it is read only: it opens a codeplug image "
                               "file and changes nothing. DMR, P25, NXDN, YSF, M17 and trunked channels are shown "
                               "and can never be changed here. Report problems at %s, never to CHIRP." % ISSUES)
            return rp

        @classmethod
        def match_model(cls, filedata, filename):
            return False		# opened by the image's footer, never by guessing

        def get_memsize(self):
            return MEMSIZE

        def get_mmap(self):
            return self._mmap

        @property
        def metadata(self):
            return dict(self._metadata)

        @metadata.setter
        def metadata(self, values):
            self._metadata.update(values)

        def load(self, filename):
            self.load_mmap(filename)

        def load_mmap(self, filename):
            with open(filename, "rb") as f:
                data, self._metadata = strip_metadata(f.read())
            self._mmap = memmap.MemoryMapBytes(bytes(data))
            self.process_mmap()

        def save(self, filename):
            """Write the image back as it is, with its footer: the same bytes, no channel changed"""
            self.save_mmap(filename)

        def save_mmap(self, filename):
            meta = dict(self._metadata)
            meta.update({"rclass": self.__class__.__name__, "vendor": self.VENDOR, "model": self.MODEL,
                         "variant": self.VARIANT})
            try:
                with open(filename, "wb") as f:
                    f.write(self._mmap.get_packed())
                    if filename.lower().endswith(".img"):
                        f.write(MAGIC)
                        f.write(base64.b64encode(json.dumps(meta).encode()))
            except IOError:
                raise errors.RadioError("File Access Error")

        def process_mmap(self):
            try:
                self._cp = Codeplug.from_flat(self._mmap.get_packed(), self._metadata.get(META_SETTINGS_READ))
            except CrucibleError as e:
                raise errors.RadioError(str(e))

        def _levels(self):
            # "Radio": the channel runs at the radio's own power (byte 0). CHIRP compares levels by dBm and takes 0 dBm
            # for no level, so it gets a value no real level has
            out = [chirp_common.PowerLevel("Radio", dBm=-10)]
            for i, label in enumerate(self._row["power"]):
                w = _watts(label)
                out.append(chirp_common.PowerLevel(label, watts=w if w is not None else i + 1))
            return out

        def get_features(self):
            rf = chirp_common.RadioFeatures()
            rf.memory_bounds = (1, CHANNELS)
            rf.has_bank = True
            rf.has_bank_index = True
            rf.has_bank_names = True
            rf.has_ctone = True
            rf.has_cross = True
            rf.has_rx_dtcs = True
            rf.has_dtcs_polarity = True
            rf.has_tuning_step = False
            rf.has_settings = False
            rf.has_comment = False
            rf.can_odd_split = True
            rf.valid_modes = ["FM", "NFM", "DMR"]
            rf.valid_tmodes = ["", "Tone", "TSQL", "DTCS", "Cross"]
            rf.valid_cross_modes = ["Tone->Tone", "Tone->DTCS", "DTCS->Tone", "->Tone", "->DTCS", "DTCS->",
                                    "DTCS->DTCS", "Tone->"]
            rf.valid_duplexes = ["", "+", "-", "split", "off"]
            rf.valid_skips = ["", "S"]
            rf.valid_power_levels = self._levels()
            rf.valid_name_length = 16
            rf.valid_characters = chirp_common.CHARSET_ASCII
            rf.valid_bands = [(lo, hi) for lo, hi, _tx, _extra in self._row["ranges"]]
            rf.valid_tuning_steps = [2.5, 5.0, 6.25, 10.0, 12.5, 20.0, 25.0, 50.0, 100.0]
            return rf

        def get_raw_memory(self, number):
            return repr(self._cp.record(number))

        def get_memory(self, number):
            m = chirp_common.Memory(number)
            cp = self._cp
            ch = cp.channel(number)
            if ch is None:
                m.empty = True
                return m
            reason = cp.lock_reason(number)
            if not ch.valid:
                if reason is None:
                    m.empty = True			# an in-use FM slot with no frequency is no channel
                    return m
                # undecodable but occupied: a placeholder, never an empty slot
                m.name = ch.name.rstrip()
                m.freq = 0
            else:
                self._fill(m, ch)
            if reason is not None:
                # A locked channel: shown as DMR with every field fixed (plan section 5, rule 1)
                m.mode = "DMR"
                m.extra = RadioSettingGroup("extra", "Extra")
                s = RadioSetting("crucible_mode", "Crucible mode", RadioSettingValueString(0, 80, _short(reason),
                                                                                            autopad=False))
                s.value.set_mutable(False)
                m.extra.append(s)
                m.immutable = list(LOCKED_FIELDS)
            return m

        def _fill(self, m, ch):
            m.name = ch.name.rstrip()
            m.freq = ch.rx_hz
            if ch.rx_only:
                m.duplex, m.offset = "off", 0
            elif ch.tx_hz == ch.rx_hz:
                m.duplex, m.offset = "", 0
            elif abs(ch.tx_hz - ch.rx_hz) < 70000000 and self._same_band(ch.rx_hz, ch.tx_hz):
                m.duplex = "+" if ch.tx_hz > ch.rx_hz else "-"
                m.offset = abs(ch.tx_hz - ch.rx_hz)
            else:
                m.duplex, m.offset = "split", ch.tx_hz
            chirp_common.split_tone_decode(m, ch.tx_tone, ch.rx_tone)
            m.mode = "FM" if ch.wide else "NFM"
            levels = self._levels()
            count = len(self._row["power"])
            if ch.power == 0 or count == 0:
                m.power = levels[0]
            else:
                lvl = power_level(ch.power, count, self._row.get("power_bytes"))
                m.power = levels[1 + min(lvl, count - 1)]
            m.skip = "S" if ch.skip else ""

        def _same_band(self, a, b):
            return any(lo <= a < hi and lo <= b < hi for lo, hi, _tx, _extra in self._row["ranges"])

        def validate_memory(self, mem):
            return [chirp_common.ValidationError(READ_ONLY)]

        def set_memory(self, mem):
            raise errors.RadioError(READ_ONLY)

        def get_bank_model(self):
            return CrucibleZones(self)

    class CrucibleZone(chirp_common.NamedBank):
        def set_name(self, name):
            raise errors.RadioError(READ_ONLY)

    class CrucibleZones(chirp_common.MTOBankModel, chirp_common.MappingModelIndexInterface):
        """The zones as banks, read only: a channel may be in several, each keeps its order"""

        def __init__(self, radio):
            super().__init__(radio, "Zones")

        def _cp(self):
            return self._radio._cp

        def get_num_mappings(self):
            return len(self._cp().zones())

        def get_mappings(self):
            return [CrucibleZone(self, str(slot), name) for slot, name, _ in self._cp().zones()]

        def _members(self, bank):
            return self._cp().zone_members(int(bank.get_index()))

        def add_memory_to_mapping(self, memory, bank):
            raise errors.RadioError(READ_ONLY)

        def remove_memory_from_mapping(self, memory, bank):
            raise errors.RadioError(READ_ONLY)

        def get_mapping_memories(self, bank):
            return [self._radio.get_memory(n) for n in self._members(bank)]

        def get_memory_mappings(self, memory):
            return [b for b in self.get_mappings() if memory.number in self._members(b)]

        def get_index_bounds(self):
            return (0, ZONE_MEMBERS - 1)

        def get_memory_index(self, memory, bank):
            return self._members(bank).index(memory.number)

        def set_memory_index(self, memory, bank, index):
            raise errors.RadioError(READ_ONLY)

        def get_next_mapping_index(self, bank):
            raise errors.RadioError(READ_ONLY)

    def _register():
        for row in RADIOS:
            cls = type(class_name(row), (CrucibleRadio,), {"MODEL": row_model(row), "_row": row})
            globals()[cls.__name__] = directory.register(cls)

    _register()


def self_test():
    """The name check vectors of channel-modes.md 2.2 and the settings area of an erased image"""
    vectors = {b"": 0x706C, b"A": 0x18A9, b"T3 Ops": 0x1687, b"Sixteen chars!!!": 0xCDD2}
    ok = all(name_check(n.ljust(16, b"\xff")) == v for n, v in vectors.items())
    ok = ok and Codeplug(b"\xff" * MEMSIZE).area_state() == "empty"
    print("crucible_chirp self-test: %s" % ("ok" if ok else "FAILED"))
    return 0 if ok else 1


def main(argv):
    if argv == ["--self-test"]:
        return self_test()
    if argv[:1] == ["--make-img"]:
        args, flag = [a for a in argv[1:] if a != "--settings-read"], "--settings-read" in argv[1:]
        if len(args) == 4 and args[0] == "--radio":
            args = [args[1], args[2], args[3]]
        elif len(args) == 4 and args[1] == "--radio":
            args = [args[2], args[0], args[3]]
        else:
            args = None
        if args is None:
            print(USAGE)
            return 2
        radio, src, dst = args
        try:
            with open(src, "rb") as f:
                img, cp = make_img(f.read(), radio, flag)
        except (CrucibleError, OSError) as e:
            print("crucible_chirp: %s" % e)
            return 1
        with open(dst, "wb") as f:
            f.write(img)
        print("crucible_chirp: wrote %s: %s" % (dst, summary(cp)))
        return 0
    print(USAGE)
    return 2


USAGE = """usage: crucible_chirp.py --make-img --radio <board id or model> [--settings-read] IN.bin OUT.img
       crucible_chirp.py --self-test

--make-img turns a flat codeplug image into a file CHIRP opens with File > Open (and with this module loaded).
--settings-read says IN.bin was read together with the settings area (tools/cps_client.py read, regions radio, codeplug
or all, or the Codeplug Editor's image); without it an image whose settings area is erased locks every channel, since
a digital channel's tag could be missing from it."""

if __name__ == "__main__":
    import sys
    sys.exit(main(sys.argv[1:]))
