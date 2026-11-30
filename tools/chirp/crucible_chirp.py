# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""CHIRP driver for radios that run Crucible firmware.

Load it in CHIRP with Help > Developer Mode, then File > Load Module, or start CHIRP with `chirpwx --module` and this
file. Support is at Crucible's issues (ISSUES below), never at CHIRP's.

The design is docs/crucible/adr/010-chirp-driver.md. The driver is written from Crucible's specs, not from any other
driver:

- docs/spec/open-firmware-cps.md: the CPS requests (R, X, C) and the codeplug image (channels, zones, contacts);
- docs/spec/cps-protocol.md: the radio's side of those requests (the reload at C 5);
- docs/spec/debuglink.md: the debug link frame and VERSION;
- docs/spec/cps-fast.md: CODEPLUG INFO and SUMS;
- docs/spec/codeplug-settings.md and docs/spec/channel-modes.md: the settings area and the channel tags.

The layout and the protocol (everything above the CHIRP classes) need only the Python standard library, so
`python3 crucible_chirp.py --self-test` and the host test (tests/host/chirpDriverTest.py) run without CHIRP.
"""

import logging
import struct
import time
import zlib

try:
    from chirp import chirp_common, directory, errors, memmap
    from chirp.settings import (RadioSetting, RadioSettingGroup, RadioSettingValueInteger, RadioSettingValueList,
                                RadioSettingValueString)
    HAVE_CHIRP = True
except ImportError:		# the self-test and the host test run without CHIRP
    HAVE_CHIRP = False

LOG = logging.getLogger(__name__)

# generated: tools/crucible_chirp_radios.py; edit crucible.toml and boards/*/board.toml
ISSUES = 'https://github.com/wc8mi/crucible/issues'
RADIOS = [
    {'board': 'db25d',
     'board_name': 'DB25-D',
     'model_name': 'Radioddity DB25-D PRO',
     'base': 0,
     'link': 'serial-cable',
     'power': ['L--', 'L-', 'L', 'M', 'H'],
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
     'power': ['100mW', '500mW', '1W', '2.5W', '5W'],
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
     'power': ['L-', 'L', 'M', 'M+', 'H'],
     'power_default': 1,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [108000000, 136000000, False, False],
                [65000000, 108000000, False, False],
                [16000000, 65000000, False, True],
                [174000000, 400000000, False, True],
                [480000000, 740000000, False, True]]},
    {'board': 'md9600',
     'board_name': 'MD-9600',
     'model_name': 'TYT MD-9600',
     'base': 0,
     'link': 'usb',
     'power': ['100mW', '1W', '5W', '25W', '45W'],
     'power_default': 2,
     'ranges': [[136000000, 174000000, True, False], [400000000, 480000000, True, False]]},
    {'board': 'mduv380',
     'board_name': 'MD-UV380',
     'model_name': 'TYT MD-UV380 5 W',
     'base': 0,
     'link': 'usb',
     'power': ['50mW', '250mW', '500mW', '750mW', '1W', '2W', '3W', '4W', '5W'],
     'power_default': 4,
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
     'power': ['50mW', '250mW', '500mW', '750mW', '1W', '2W', '3W', '5W', '10W'],
     'power_default': 4,
     'ranges': [[136000000, 174000000, True, False],
                [400000000, 480000000, True, False],
                [134000000, 136000000, False, True],
                [200000000, 260000000, False, True],
                [480000000, 520000000, False, True]]},
]
# end generated


class CrucibleError(Exception):
    """A refusal or a protocol failure, with a reason a user can read"""


# ── the image (open-firmware-cps.md 7) ──
#
# Image addresses are the radio's flash addresses less its openfw_eeprom: the EEPROM image at 0x00000-0x0FFFF and
# the flash codeplug at 0x9B000-0xAEE60 (flash image 0x7B000-0x8EE60 plus the 128 KB offset, 7.1). The driver's
# memory holds the two one after the other.

SECTOR = 4096
EEPROM_SIZE = 0x10000
FLASH_START = 0x9B000
FLASH_END = 0xAEE60
FLASH_IMAGE_OFFSET = 0x20000		# flash image to image address (7.1)
MEMSIZE = EEPROM_SIZE + FLASH_END - FLASH_START
REGIONS = ((0, EEPROM_SIZE), (FLASH_START, FLASH_END))


def mem_offset(addr):
    """The driver's memory offset of image address addr"""
    if 0 <= addr < EEPROM_SIZE:
        return addr
    if FLASH_START <= addr < FLASH_END:
        return EEPROM_SIZE + addr - FLASH_START
    raise ValueError("image address %#x is not in the codeplug" % addr)


def flash(addr):
    """The driver's memory offset of flash image address addr (the spec's tables give those)"""
    return mem_offset(addr + FLASH_IMAGE_OFFSET)


IDENTITY = (0x00E0, 0x00EC)		# the radio's name and DMR ID (7.3.2): kept from the radio on upload
SETTINGS_BLOCK = (0x604B, 0x6060)	# the radio's own settings block (7.7): never written
VFOS = (0x7590, 0x7600)			# VFO A and B (7.2): a changed record would retune the radio
AREA = (0xE000, 0xF000)			# the codeplug settings area (codeplug-settings.md)
KEPT = (IDENTITY, SETTINGS_BLOCK, VFOS)	# taken from the radio on upload

CHANNEL_SIZE = 56
CHANNELS = 1024
BANK = 128
BANK0_BITMAP = 0x3780
BANK1_BITMAP = 0x7B1B0			# flash image; each further bank 0x1C10 on
BANK_STRIDE = 16 + BANK * CHANNEL_SIZE

# channel record offsets (7.3.3)
CH_NAME, CH_RX, CH_TX, CH_MODE, CH_POWER = 0x00, 0x10, 0x14, 0x18, 0x19
CH_RX_TONE, CH_TX_TONE, CH_RX_GROUP, CH_CC, CH_CONTACT = 0x20, 0x22, 0x2B, 0x2C, 0x2E
CH_FLAG2, CH_FLAG4 = 0x31, 0x33
FLAG2_TS2 = 0x40
FLAG4_ZONE_SKIP, FLAG4_RX_ONLY, FLAG4_25K = 0x20, 0x04, 0x02
MODE_FM, MODE_DMR = 0, 1

ZONE_BITMAP = 0x8010
ZONE_DATA = 0x8030
ZONES = 68
ZONE_SIZE = 0xB0
ZONE_MEMBERS = 80
ZONE_LAYOUT_BYTE = 0x806F		# 0x00-0x04: 80 channels per zone (7.2)

CONTACTS = 0x87620			# flash image, 24 bytes each
CONTACT_COUNT = 1024
RX_GROUP_COUNTS = 0x8D620		# flash image
RX_GROUPS = 0x8D6A0
RX_GROUP_COUNT = 76

TAG_KEY = 0x0400			# + channel - 1 (channel-modes.md 2)
TAG_FLAG_STANDS = 0x02			# flag bit 1: the base record stands on its own
AREA_VERSION = 1

KINDS = {1: ("DMR Tier III trunked", "DMR"), 2: ("P25 conventional", "P25"), 3: ("P25 trunked", "P25"),
         4: ("NXDN conventional", "NXDN"), 5: ("DMR AES-256", "DMR"), 7: ("M17 voice", "DIG"),
         103: ("YSF (C4FM)", "DN")}


def bcd_decode(b):
    """The value of BCD bytes, least significant byte first; None for a nibble above 9"""
    v = 0
    for byte in reversed(bytes(b)):
        hi, lo = byte >> 4, byte & 15
        if hi > 9 or lo > 9:
            return None
        v = v * 100 + hi * 10 + lo
    return v


def bcd_encode(v, n):
    """n BCD bytes of v, least significant byte first"""
    s = "%0*d" % (2 * n, v)
    if len(s) != 2 * n:
        raise CrucibleError("value %d does not fit %d BCD bytes" % (v, n))
    return bytes(int(s[i:i + 2], 16) for i in range(2 * n - 2, -2, -2))


def freq_decode(b):
    v = bcd_decode(b)
    return None if v is None else v * 10


def freq_encode(hz):
    if not 0 < hz // 10 < 10 ** 8 or hz % 10:
        raise CrucibleError("frequency %d Hz cannot be stored (10 Hz steps, below 1 GHz)" % hz)
    return bcd_encode(hz // 10, 4)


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


def tone_encode(mode, value, polarity):
    if not mode:
        return 0xFFFF
    if mode == "Tone":
        return int("%04d" % int(round(value * 10)), 16)
    if mode == "DTCS":
        return 0x8000 | (0x4000 if polarity == "R" else 0) | int("%03d" % value, 16)
    raise CrucibleError("tone mode %r" % mode)


def power_from_byte(n, count):
    """The power level of channel byte 0x19 n (not 0) on a radio with count levels (as the firmware reads it)"""
    step = n - 1
    if count == 0 or count >= 9:
        return min(step, count - 1) if count else step
    return (min(step, 9) * (count - 1) + 4) // 9


def power_to_byte(level, count):
    if count < 2 or count >= 9:
        return level + 1
    return (level * 9 + (count - 1) // 2) // (count - 1) + 1


def name_decode(b):
    raw = bytes(b).split(b"\xff")[0].split(b"\x00")[0]
    return raw.decode("ascii", "replace")


def name_encode(s, n):
    raw = s.encode("ascii", "replace")[:n]
    return raw + b"\xff" * (n - len(raw))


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
    """"valid", "empty", "bad" or "newer" for the 4 KB settings area b (codeplug-settings.md 2.3)"""
    b = bytes(b)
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
    return "valid"


def area_entries(b):
    """[(key, value)] of a valid area, in their order; [] for any other"""
    b = bytes(b)
    if area_state(b) != "valid":
        return []
    hdr, n = b[5], struct.unpack_from("<H", b, 6)[0]
    out, at = [], hdr
    while at < hdr + n:
        key, ln = struct.unpack_from("<HH", b, at)
        out.append((key, b[at + 4:at + 4 + ln]))
        at += 4 + ln
    return out


def area_without(b, keys):
    """Area b with the entries of keys removed: the header's other fields kept, the length and CRC new, the room
    after the entries erased. b itself when it is not valid or holds none of them."""
    b = bytes(b)
    entries = area_entries(b)
    if not any(k in keys for k, _ in entries):
        return b
    hdr = b[5]
    data = b"".join(struct.pack("<HH", k, len(v)) + v for k, v in entries if k not in keys)
    head = bytearray(b[:hdr])
    struct.pack_into("<HI", head, 6, len(data), zlib.crc32(data))
    return (bytes(head) + data).ljust(SECTOR, b"\xff")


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
    """A channel's tag (channel-modes.md 2.1): its kind, flags and name check"""

    def __init__(self, value):
        self.kind = value[0]
        self.check = struct.unpack_from("<H", value, 2)[0] if len(value) >= 4 else None
        self.flags = value[4] if len(value) >= 5 else 0
        self.block = bytes(value[9:] if self.flags & 0x04 else value[5:])

    def other_editor(self):
        """A kind another editor writes in the same area (channel-modes.md 2.5): its 6, 8 and 9, and its kind 5 (AM
        receive), whose block never starts with 0x25 or 0x00"""
        return self.kind in (6, 8, 9) or (self.kind == 5 and (len(self.block) < 2 or self.block[0] not in (0x25, 0)))

    def live(self, ch):
        """Live for channel ch's record (2.3): the check of its name, and flag bit 1 or a DMR receive-only record"""
        if self.kind in (0, 0xFF) or self.check is None:
            return False
        if self.check != name_check(ch.raw[CH_NAME:CH_NAME + 16]):
            return False
        return bool(self.flags & TAG_FLAG_STANDS) or (ch.mode == MODE_DMR and ch.rx_only)


class Codeplug:
    """The driver's memory (MEMSIZE bytes) and the edits CHIRP makes to it, in place: a record is never rebuilt"""

    def __init__(self, data):
        if len(data) != MEMSIZE:
            raise CrucibleError("image of %d bytes, not %d" % (len(data), MEMSIZE))
        self.data = bytearray(data)

    # ── channels ──
    @staticmethod
    def channel_at(n):
        """(bitmap offset, bit, record offset) of channel n (1-1024)"""
        if not 1 <= n <= CHANNELS:
            raise CrucibleError("channel %d is not 1-%d" % (n, CHANNELS))
        i = n - 1
        if i < BANK:
            bitmap = BANK0_BITMAP
        else:
            bitmap = flash(BANK1_BITMAP + (i // BANK - 1) * BANK_STRIDE)
        return bitmap, i % BANK, bitmap + 16 + (i % BANK) * CHANNEL_SIZE

    def in_use(self, n):
        bitmap, bit, _ = self.channel_at(n)
        return bool(self.data[bitmap + bit // 8] & (1 << (bit % 8)))

    def _set_in_use(self, n, on):
        bitmap, bit, _ = self.channel_at(n)
        if on:
            self.data[bitmap + bit // 8] |= 1 << (bit % 8)
        else:
            self.data[bitmap + bit // 8] &= ~(1 << (bit % 8)) & 0xFF

    def channel(self, n):
        """The Channel at n, or None when its in-use bit is clear"""
        if not self.in_use(n):
            return None
        _, _, at = self.channel_at(n)
        return Channel(n, self.data[at:at + CHANNEL_SIZE])

    def record(self, n):
        _, _, at = self.channel_at(n)
        return bytes(self.data[at:at + CHANNEL_SIZE])

    # ── tags ──
    def area(self):
        return bytes(self.data[AREA[0]:AREA[1]])

    def area_state(self):
        return area_state(self.area())

    def tag(self, n):
        key = TAG_KEY + n - 1
        for k, v in area_entries(self.area()):
            if k == key:
                return Tag(v)
        return None

    def live_tag(self, n):
        """The live Tag of channel n, or None (a plain channel)"""
        ch = self.channel(n)
        t = self.tag(n) if ch else None
        return t if t and t.live(ch) else None

    def immutable(self, n):
        """True when CHIRP must not change channel n: a live tag makes it a digital kind (ADR 010, 4), and a newer
        settings area hides whether it is one"""
        if self.area_state() == "newer":
            return self.in_use(n)
        return self.live_tag(n) is not None

    def _drop_tags(self, numbers):
        self.data[AREA[0]:AREA[1]] = area_without(self.area(), {TAG_KEY + n - 1 for n in numbers})

    # ── channel edits (channel-modes.md 2.4 for the tags) ──
    def set_channel(self, n, name=None, rx_hz=None, tx_hz=None, mode=None, power=None, rx_tone=None,
                    tx_tone=None, rx_only=None, wide=None, skip=None, color_code=None, timeslot=None,
                    contact=None, rx_group=None):
        """Write the given fields of channel n in place; a channel not in use starts from a new record. Other bytes
        of the record stay as they are."""
        if self.immutable(n):
            raise CrucibleError("channel %d is a digital channel (%s): edit it with the Codeplug Editor"
                                % (n, self.kind_name(n)))
        _, _, at = self.channel_at(n)
        old = self.channel(n)
        if old is None:
            self.data[at:at + CHANNEL_SIZE] = new_record()
        r = self.data
        old_check = name_check(r[at:at + 16])
        if name is not None:
            r[at + CH_NAME:at + CH_NAME + 16] = name_encode(name, 16)
        if rx_hz is not None:
            r[at + CH_RX:at + CH_RX + 4] = freq_encode(rx_hz)
        if tx_hz is not None:
            r[at + CH_TX:at + CH_TX + 4] = freq_encode(tx_hz)
        if mode is not None:
            r[at + CH_MODE] = mode
        if power is not None:
            r[at + CH_POWER] = power
        if rx_tone is not None:
            struct.pack_into("<H", r, at + CH_RX_TONE, tone_encode(*rx_tone))
        if tx_tone is not None:
            struct.pack_into("<H", r, at + CH_TX_TONE, tone_encode(*tx_tone))
        for flag, on in ((FLAG4_RX_ONLY, rx_only), (FLAG4_25K, wide), (FLAG4_ZONE_SKIP, skip)):
            if on is not None:
                r[at + CH_FLAG4] = (r[at + CH_FLAG4] & ~flag & 0xFF) | (flag if on else 0)
        if color_code is not None:
            r[at + CH_CC] = (r[at + CH_CC] & 0xF0) | (color_code & 0x0F)
        if timeslot is not None:
            r[at + CH_FLAG2] = (r[at + CH_FLAG2] & ~FLAG2_TS2 & 0xFF) | (FLAG2_TS2 if timeslot == 2 else 0)
        if contact is not None:
            struct.pack_into("<H", r, at + CH_CONTACT, contact)
        if rx_group is not None:
            r[at + CH_RX_GROUP] = rx_group
        self._set_in_use(n, True)
        t = self.tag(n)
        if t is not None and (old is None or t.check in (old_check, name_check(r[at:at + 16]))):
            self._drop_tags([n])	# a new channel starts plain; a tag that was or would be live goes

    def delete_channel(self, n):
        """Clear channel n's in-use bit, drop its tag and take it out of every zone (ADR 010, open point 1)"""
        if self.immutable(n):
            raise CrucibleError("channel %d is a digital channel (%s): delete it with the Codeplug Editor"
                                % (n, self.kind_name(n)))
        if not self.in_use(n):
            return
        self._set_in_use(n, False)
        self._drop_tags([n])
        for slot, _, members in self.zones():
            if n in members:
                self.set_zone_members(slot, [m for m in members if m != n])

    def kind_name(self, n):
        if self.area_state() == "newer":
            return "unknown: the codeplug's settings area is newer than this driver"
        t = self.live_tag(n)
        if t is None:
            return None
        if t.other_editor():
            return "another editor's channel (kind %d)" % t.kind
        return KINDS.get(t.kind, ("kind %d" % t.kind, "DIG"))[0]

    def kind_mode(self, n):
        """The CHIRP mode a digital channel shows, or None for a plain one"""
        if self.area_state() == "newer":
            return None
        t = self.live_tag(n)
        if t is None:
            return None
        return "DIG" if t.other_editor() else KINDS.get(t.kind, ("", "DIG"))[1]

    # ── zones (7.3.4) ──
    def zone_layout_80(self):
        return self.data[ZONE_LAYOUT_BYTE] <= 4 or not any(self.zone_in_use(s) for s in range(ZONES))

    def zone_in_use(self, slot):
        return bool(self.data[ZONE_BITMAP + slot // 8] & (1 << (slot % 8)))

    def zones(self):
        """[(slot, name, [channel numbers])] of the zones in use, in slot order (80-channel layout only)"""
        if not self.zone_layout_80():
            return []
        out = []
        for slot in range(ZONES):
            base = ZONE_DATA + slot * ZONE_SIZE
            if not self.zone_in_use(slot) or self.data[base] == 0xFF:
                continue
            out.append((slot, name_decode(self.data[base:base + 16]), self.zone_members(slot)))
        return out

    def zone_members(self, slot):
        base = ZONE_DATA + slot * ZONE_SIZE + 16
        members = []
        for k in range(ZONE_MEMBERS):
            n = struct.unpack_from("<H", self.data, base + 2 * k)[0]
            if n in (0, 0xFFFF):
                break
            members.append(n)
        return members

    def set_zone_members(self, slot, members):
        """Rewrite zone slot's list: members in order, then zeros (the first 0 ends the list)"""
        if not self.zone_layout_80():
            raise CrucibleError("the zones are in the 16-channel layout, which this driver does not write")
        if len(members) > ZONE_MEMBERS:
            raise CrucibleError("a zone holds at most %d channels" % ZONE_MEMBERS)
        base = ZONE_DATA + slot * ZONE_SIZE + 16
        for k in range(ZONE_MEMBERS):
            struct.pack_into("<H", self.data, base + 2 * k, members[k] if k < len(members) else 0)

    def zone_name(self, slot):
        base = ZONE_DATA + slot * ZONE_SIZE
        return name_decode(self.data[base:base + 16])

    def set_zone_name(self, slot, name):
        base = ZONE_DATA + slot * ZONE_SIZE
        self.data[base:base + 16] = name_encode(name, 16)

    # ── contacts and RX group lists, for the DMR choices (7.3.5, 7.3.6) ──
    def contacts(self):
        """[(index, name)] of the contacts in use"""
        out = []
        for i in range(CONTACT_COUNT):
            at = flash(CONTACTS) + 24 * i
            if self.data[at] != 0xFF and self.data[at + 0x14] != 0xFF:
                out.append((i + 1, name_decode(self.data[at:at + 16])))
        return out

    def rx_groups(self):
        """[(index, name)] of the RX group lists in use"""
        out = []
        for i in range(RX_GROUP_COUNT):
            if self.data[flash(RX_GROUP_COUNTS) + i] not in (0, 0xFF):
                at = flash(RX_GROUPS) + 80 * i
                out.append((i + 1, name_decode(self.data[at:at + 16])))
        return out

    # ── upload checks ──
    def upload_refusal(self):
        """Why this image must not be written, or None"""
        if self.area_state() == "newer":
            return ("the codeplug's settings area is a newer version than this driver knows: update the driver, "
                    "or use the Codeplug Editor")
        return None


def new_record():
    """A channel record for a number that held none: FM, 12.5 kHz, the radio's power, no tones, the vendor defaults
    in 0x27-0x29 (7.3.3)"""
    r = bytearray(CHANNEL_SIZE)
    r[0:16] = b"\xff" * 16
    struct.pack_into("<HH", r, CH_RX_TONE, 0xFFFF, 0xFFFF)
    r[0x27:0x2A] = b"\x00\x16\x00"
    r[CH_CC] = 1
    return bytes(r)


# ── the wire: the debug link (debuglink.md 2) and the CPS (open-firmware-cps.md 2) ──

DL_SOF = b"\xA5\x5A"
DL_VERSION = 0x02
DL_CODEPLUG = 0x1C
CP_INFO, CP_SUMS = 0, 1
CPS_DATA_MAX = 1024			# bytes per X 2 (a request holds at most 2048: cps-protocol.md 2)
CPS_READ_MAX = 32768			# bytes per R reply (open-firmware-cps.md 2.1)


def crc16_ccitt(data):
    """CRC-16/CCITT-FALSE (debuglink.md 2)"""
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


class Wire:
    """A byte pipe: CHIRP's serial port, or any object with write(bytes) and read(n) that returns what arrived
    within its timeout"""

    def __init__(self, pipe, timeout=2.0):
        self.pipe = pipe
        self.timeout = timeout

    def write(self, b):
        self.pipe.write(bytes(b))

    def read(self, n, timeout=None):
        end = time.monotonic() + (self.timeout if timeout is None else timeout)
        out = bytearray()
        while len(out) < n and time.monotonic() < end:
            got = self.pipe.read(n - len(out))
            if got:
                out += got
        return bytes(out)

    def drain(self):
        time.sleep(0.1)
        while self.read(4096, 0.1):
            pass


class Radio:
    """One session with a radio: identify it, read and write the codeplug"""

    def __init__(self, pipe, timeout=2.0):
        self.w = Wire(pipe, timeout)
        self.seq = 0
        self.offset = None		# openfw_eeprom: image address to wire address
        self.fast = False		# CODEPLUG SUMS answered

    # ── debug link ──
    def dl(self, cmd, payload=b""):
        """(status, reply payload after the status) of one debug link request"""
        self.seq = (self.seq + 1) & 0xFF
        body = struct.pack("<BBH", cmd, self.seq, len(payload)) + payload
        self.w.write(DL_SOF + body + struct.pack("<H", crc16_ccitt(body)))
        head = self.w.read(6)
        if len(head) < 6 or head[:2] != DL_SOF:
            raise CrucibleError("no debug link reply: is this a Crucible radio, with its firmware running?")
        rcmd, rseq, ln = struct.unpack_from("<BBH", head, 2)
        rest = self.w.read(ln + 2, self.w.timeout * 2)
        if len(rest) != ln + 2 or crc16_ccitt(head[2:] + rest[:ln]) != struct.unpack_from("<H", rest, ln)[0]:
            raise CrucibleError("debug link reply damaged")
        if rcmd != (cmd | 0x80) or rseq != self.seq or ln < 1:
            raise CrucibleError("debug link reply to another request (%#x)" % rcmd)
        return rest[0], rest[1:ln]

    def version(self):
        """VERSION's keys (debuglink.md 3.1)"""
        st, text = self.dl(DL_VERSION)
        if st != 0:
            raise CrucibleError("VERSION refused (status %d)" % st)
        out = {}
        for line in text.decode("ascii", "replace").splitlines():
            k, _, v = line.partition("=")
            if k:
                out[k.strip()] = v.strip()
        return out

    def codeplug_info(self):
        """CODEPLUG INFO's layout (cps-fast.md 3.1), or None without CONFIG_CPS_FAST"""
        st, d = self.dl(DL_CODEPLUG, bytes([CP_INFO]))
        if st != 0 or len(d) < 24:
            return None
        return {"block": struct.unpack_from("<H", d, 2)[0], "per_sums": d[4],
                "eeprom_size": struct.unpack_from("<I", d, 8)[0], "flash_start": struct.unpack_from("<I", d, 12)[0],
                "end": struct.unpack_from("<I", d, 16)[0], "openfw_eeprom": struct.unpack_from("<I", d, 20)[0]}

    def sums(self, addr, count):
        """[CRC-32] of count 4 KB blocks from image address addr (cps-fast.md 3.2)"""
        st, d = self.dl(DL_CODEPLUG, struct.pack("<BIB", CP_SUMS, addr, count))
        if st != 0 or len(d) < 7 + 4 * count:
            raise CrucibleError("CODEPLUG SUMS %#x refused (status %d)" % (addr, st))
        return list(struct.unpack_from("<%dI" % count, d, 7))

    def identify(self, table, base=None):
        """The table row of the radio on the line, from VERSION's board= (ADR 010, 1); sets the image offset from
        CODEPLUG INFO, else from the row"""
        v = self.version()
        board = v.get("board", "")
        row = next((r for r in table if r["board_name"] == board), None)
        if row is None:
            raise CrucibleError("the radio reports board=%r, which is not a Crucible radio this driver knows" % board)
        info = self.codeplug_info()
        if info is not None:
            if info["flash_start"] != FLASH_IMAGE_OFFSET or info["eeprom_size"] != EEPROM_SIZE \
                    or info["end"] < FLASH_END:
                raise CrucibleError("the radio's codeplug layout is not the one this driver knows")
            self.offset = info["openfw_eeprom"]
            self.fast = info["block"] == SECTOR
        else:
            self.offset = row["base"] if base is None else base
        return row, v

    # ── CPS ──
    def control(self, sub, args=b""):
        self.w.write(bytes([0x43, sub]) + args)
        r = self.w.read(1)
        if r != b"-":
            raise CrucibleError("C %d: reply %r" % (sub, r))

    def text(self, y, s):
        self.w.write(bytes([0x43, 2, 0, y, 1, 1, 0]) + s.encode("ascii")[:16] + b"\0")
        if self.w.read(1) != b"-":
            raise CrucibleError("C 2: no reply")

    def opening(self, writing):
        """The session's opening (open-firmware-cps.md 2.3): the CPS screen, the LED, the VFOs saved"""
        self.control(0)
        self.control(1)
        self.text(0, "Crucible")
        self.text(16, "CHIRP")
        self.text(32, "Writing" if writing else "Reading")
        self.control(3)
        self.control(6, bytes([4 if writing else 3]))
        self.control(6, bytes([2]))

    def read(self, addr, n, retries=2):
        """n bytes from image address addr (R area 1), read again after a damaged reply"""
        for attempt in range(retries + 1):
            self.w.write(b"R\x01" + struct.pack(">IH", addr + self.offset, n))
            h = self.w.read(3, self.w.timeout + n / 5000.0)
            if len(h) == 3 and h[0:1] == b"R" and struct.unpack_from(">H", h, 1)[0] == n:
                d = self.w.read(n, self.w.timeout + n / 5000.0)
                if len(d) == n:
                    return d
            if attempt == retries:
                raise CrucibleError("read %#x (%d bytes) failed" % (addr, n))
            self.w.drain()

    def read_range(self, lo, hi, progress=None):
        out = bytearray()
        while lo + len(out) < hi:
            n = min(CPS_READ_MAX, hi - lo - len(out))
            out += self.read(lo + len(out), n)
            if progress:
                progress(n)
        return bytes(out)

    def _ack(self, what, sub):
        r = self.w.read(2, self.w.timeout * 3)	# a commit erases and programs a sector
        if r != bytes([0x58, sub]):
            raise CrucibleError("%s: reply %r" % (what, r))

    def write_sector(self, sector_addr, lo, hi, data):
        """Write data (image bytes lo..hi, inside the sector at sector_addr) with X 1/2/3; the rest of the sector
        stays as the radio holds it"""
        wire = (sector_addr + self.offset) // SECTOR
        self.w.write(b"X\x01" + wire.to_bytes(3, "big"))
        self._ack("prepare sector %#x" % sector_addr, 1)
        a = lo
        while a < hi:
            n = min(CPS_DATA_MAX, hi - a)
            self.w.write(b"X\x02" + struct.pack(">IH", a + self.offset, n) + bytes(data[a - lo:a - lo + n]))
            self._ack("data %#x" % a, 2)
            a += n
        self.w.write(b"X\x03")
        self._ack("commit sector %#x" % sector_addr, 3)


def _parts():
    """[(sector address, lo, hi)] of the codeplug's sectors and the image part each holds"""
    out = []
    for start, end in REGIONS:
        for s in range(start // SECTOR * SECTOR, end, SECTOR):
            out.append((s, max(s, start), min(s + SECTOR, end)))
    return out


def download(pipe, table, want=None, progress=None):
    """(memory, VERSION keys) of the radio on pipe. want: the board name the user picked; another radio refuses."""
    r = Radio(pipe)
    row, v = r.identify(table)
    if want is not None and row["board_name"] != want:
        raise CrucibleError("the radio is a %s, not a %s: pick that model" % (row["model_name"], want))
    total = MEMSIZE
    done = [0]

    def step(n):
        done[0] += n
        if progress:
            progress(done[0], total)

    r.opening(False)
    mem = bytearray()
    for lo, hi in REGIONS:
        mem += r.read_range(lo, hi, step)
    r.control(5)
    return mem, v


def upload(pipe, table, mem, want, progress=None):
    """Write memory to the radio on pipe: only the sectors that differ, then C 5 (the radio reloads, no reboot). The
    radio's name and DMR ID, its settings block and the VFOs are kept from the radio (ADR 010, 3). Returns the
    number of sectors written."""
    cp = Codeplug(mem)
    why = cp.upload_refusal()
    if why:
        raise CrucibleError("upload refused: " + why)
    r = Radio(pipe)
    row, v = r.identify(table)
    if row["board_name"] != want:
        raise CrucibleError("upload refused: the radio is a %s, the image is for a %s" % (row["model_name"], want))
    radio_area = r.read(AREA[0], 16)		# the header tells a newer version (codeplug-settings.md 2.1)
    if radio_area[:4] == b"RFKV" and radio_area[4] > AREA_VERSION:
        raise CrucibleError("upload refused: the radio's codeplug settings area is newer than this driver knows")
    r.opening(True)
    target = bytearray(cp.data)
    parts = _parts()
    kept_sectors = {lo // SECTOR * SECTOR for a, b in KEPT for lo in (a, b - 1)}
    radio_crc = {}
    if r.fast:
        for start, end in REGIONS:
            first, last = start // SECTOR, (end + SECTOR - 1) // SECTOR
            for s in range(first, last, 16):
                n = min(16, last - s)
                for i, c in enumerate(r.sums(s * SECTOR, n)):
                    radio_crc[(s + i) * SECTOR] = c
    jobs = []
    for i, (s, lo, hi) in enumerate(parts):
        whole = lo == s and hi == s + SECTOR
        mine = bytes(target[mem_offset(lo):mem_offset(lo) + hi - lo])
        if s in kept_sectors or not whole or s not in radio_crc:
            theirs = r.read(lo, hi - lo)
            if s in kept_sectors:
                for a, b in KEPT:
                    if lo < b and a < hi:
                        x, y = max(a, lo), min(b, hi)
                        target[mem_offset(x):mem_offset(x) + y - x] = theirs[x - lo:y - lo]
                mine = bytes(target[mem_offset(lo):mem_offset(lo) + hi - lo])
            if mine != theirs:
                jobs.append((s, lo, hi))
        elif zlib.crc32(mine) != radio_crc[s]:
            jobs.append((s, lo, hi))
        if progress:
            progress(i + 1, len(parts) + len(jobs))
    for k, (s, lo, hi) in enumerate(jobs):
        data = bytes(target[mem_offset(lo):mem_offset(lo) + hi - lo])
        for attempt in range(3):
            try:
                r.write_sector(s, lo, hi, data)
                back = r.read(lo, hi - lo)
                if all(back[i] == data[i] for i in range(hi - lo) if not VFOS[0] <= lo + i < VFOS[1]):
                    break
                err = CrucibleError("sector %#x: read back differs" % s)
            except CrucibleError as e:
                err = e
            if attempt == 2:
                raise err
            r.w.drain()
        if progress:
            progress(len(parts) + k + 1, len(parts) + len(jobs))
    r.control(5)
    return len(jobs)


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


if HAVE_CHIRP:
    NO_CHOICE = "None"

    class CrucibleRadio(chirp_common.CloneModeRadio, chirp_common.ExperimentalRadio):
        """A radio running Crucible firmware. One subclass per radio, made from RADIOS"""
        VENDOR = "Crucible"
        MODEL = "Radio"
        BAUD_RATE = 115200
        _memsize = MEMSIZE
        _row = None

        @classmethod
        def get_prompts(cls):
            rp = chirp_common.RadioPrompts()
            rp.experimental = ("This driver is Crucible's, not CHIRP's. Report problems at %s, never to CHIRP. "
                               "P25, NXDN, YSF, M17 and trunked channels are shown but can't be changed here: use "
                               "the Codeplug Editor for those." % ISSUES)
            rp.pre_download = "Connect the radio, turned on with Crucible firmware running."
            rp.pre_upload = ("Connect the radio, turned on. Only what changed is written; the radio reloads its "
                             "channels without a restart. Its name and DMR ID stay the radio's own.")
            return rp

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
            rf.valid_modes = ["FM", "NFM", "DMR", "P25", "NXDN", "DN", "DIG"]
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

        def process_mmap(self):
            self._cp = Codeplug(self._mmap.get_packed())

        def _commit(self):
            self._mmap = memmap.MemoryMapBytes(bytes(self._cp.data))

        def _status(self, msg):
            def report(cur, total):
                st = chirp_common.Status()
                st.msg, st.cur, st.max = msg, cur, total
                if self.status_fn:
                    self.status_fn(st)
            return report

        def sync_in(self):
            try:
                mem, v = download(self.pipe, RADIOS, self._row["board_name"], self._status("Reading"))
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            self._metadata["crucible_release"] = v.get("release", "")
            self._metadata["crucible_git"] = v.get("git", "")
            self._mmap = memmap.MemoryMapBytes(bytes(mem))
            self.process_mmap()

        def sync_out(self):
            try:
                upload(self.pipe, RADIOS, bytes(self._cp.data), self._row["board_name"], self._status("Writing"))
            except CrucibleError as e:
                raise errors.RadioError(str(e))

        def get_raw_memory(self, number):
            return repr(self._cp.record(number))

        @staticmethod
        def _pick(items, current):
            """A list of NO_CHOICE and "index: name" for items, at current (a number with no name when it names
            nothing in use, so it stays as it was)"""
            names = [NO_CHOICE] + ["%d: %s" % (i, n) for i, n in items]
            at = 0 if current == 0 else next((k + 1 for k, (i, _) in enumerate(items) if i == current), None)
            if at is None:
                names.append("%d" % current)
                at = len(names) - 1
            return RadioSettingValueList(names, current_index=at)

        def get_memory(self, number):
            m = chirp_common.Memory(number)
            ch = self._cp.channel(number)
            if ch is None or not ch.valid:
                m.empty = True
                return m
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
            m.mode = "DMR" if ch.mode == MODE_DMR else ("FM" if ch.wide else "NFM")
            levels = self._levels()
            m.power = levels[0] if ch.power == 0 else levels[
                1 + power_from_byte(ch.power, len(self._row["power"]))]
            m.skip = "S" if ch.skip else ""
            kind = self._cp.kind_mode(number)
            m.extra = RadioSettingGroup("extra", "Extra")
            if ch.mode == MODE_DMR:
                cc = RadioSetting("color_code", "Color code", RadioSettingValueInteger(0, 15, ch.color_code))
                ts = RadioSetting("timeslot", "Timeslot", RadioSettingValueList(["1", "2"],
                                                                                 current_index=ch.timeslot - 1))
                contact = RadioSetting("contact", "TX contact", self._pick(self._cp.contacts(), ch.contact))
                group = RadioSetting("rx_group", "RX group list", self._pick(self._cp.rx_groups(), ch.rx_group))
                m.extra.append(cc)
                m.extra.append(ts)
                m.extra.append(contact)
                m.extra.append(group)
            if self._cp.immutable(number):
                what = self._cp.kind_name(number)
                m.extra.append(RadioSetting("crucible_mode", "Crucible mode", RadioSettingValueString(
                    0, 64, what, autopad=False)))
                for s in m.extra:
                    s.value.set_mutable(False)
                if kind:
                    m.mode = kind
                m.immutable = ["empty", "name", "freq", "duplex", "offset", "mode", "tmode", "rtone", "ctone",
                               "dtcs", "rx_dtcs", "dtcs_polarity", "cross_mode", "power", "skip"]
            return m

        def _same_band(self, a, b):
            return any(lo <= a < hi and lo <= b < hi for lo, hi, _tx, _extra in self._row["ranges"])

        def validate_memory(self, mem):
            msgs = super().validate_memory(mem)
            if not mem.empty and mem.mode in ("P25", "NXDN", "DN", "DIG") and not self._cp.immutable(mem.number):
                msgs.append(chirp_common.ValidationError(
                    "%s channels are made with the Codeplug Editor, not in CHIRP" % mem.mode))
            return msgs

        def set_memory(self, mem):
            n = mem.number
            try:
                if self._cp.immutable(n):
                    if mem.empty or self._changed(self.get_memory(n), mem):
                        raise CrucibleError("channel %d is a digital channel (%s): change it with the Codeplug "
                                            "Editor" % (n, self._cp.kind_name(n)))
                    return
                if mem.empty:
                    self._cp.delete_channel(n)
                    return
                if mem.mode not in ("FM", "NFM", "DMR"):
                    raise CrucibleError("%s channels are made with the Codeplug Editor" % mem.mode)
                tx = {"": mem.freq, "+": mem.freq + mem.offset, "-": mem.freq - mem.offset, "split": mem.offset,
                      "off": None}[mem.duplex]
                old = self._cp.channel(n)
                if tx is None:
                    tx = old.tx_hz if old is not None and old.valid else mem.freq
                txt, rxt = chirp_common.split_tone_encode(mem)
                levels = self._levels()
                power = None
                if mem.power is not None:
                    i = next((k for k, lv in enumerate(levels) if str(lv) == str(mem.power)), None)
                    if i is not None:
                        power = 0 if i == 0 else power_to_byte(i - 1, len(self._row["power"]))
                elif old is None:
                    power = 0
                fields = dict(name=mem.name, rx_hz=mem.freq, tx_hz=tx, rx_only=mem.duplex == "off",
                              mode=MODE_DMR if mem.mode == "DMR" else MODE_FM, tx_tone=txt, rx_tone=rxt,
                              skip=mem.skip == "S", power=power)
                if mem.mode != "DMR":
                    fields["wide"] = mem.mode == "FM"
                for s in mem.extra or []:
                    name, val = s.get_name(), str(s.value)
                    if name == "color_code":
                        fields["color_code"] = int(s.value)
                    elif name == "timeslot":
                        fields["timeslot"] = int(val)
                    elif name in ("contact", "rx_group"):
                        fields[name] = 0 if val == NO_CHOICE else int(val.split(":")[0])
                self._cp.set_channel(n, **fields)
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            finally:
                self._commit()

        @staticmethod
        def _changed(a, b):
            fields = ("name", "freq", "duplex", "offset", "mode", "tmode", "rtone", "ctone", "dtcs", "rx_dtcs",
                      "dtcs_polarity", "cross_mode", "skip")
            return any(getattr(a, f) != getattr(b, f) for f in fields) or str(a.power) != str(b.power)

        def get_bank_model(self):
            return CrucibleZones(self)

    class CrucibleZone(chirp_common.NamedBank):
        def set_name(self, name):
            cp = self._model._radio._cp
            cp.set_zone_name(self.get_index(), name)
            self._model._radio._commit()
            super().set_name(name)

    class CrucibleZones(chirp_common.MTOBankModel, chirp_common.MappingModelIndexInterface):
        """The zones as banks: a channel may be in several, each keeps its order (ADR 010, 4)"""

        def __init__(self, radio):
            super().__init__(radio, "Zones")

        def _cp(self):
            return self._radio._cp

        def get_num_mappings(self):
            return len(self._cp().zones())

        def get_mappings(self):
            return [CrucibleZone(self, slot, name) for slot, name, _ in self._cp().zones()]

        def _members(self, bank):
            return self._cp().zone_members(bank.get_index())

        def _set(self, bank, members):
            try:
                self._cp().set_zone_members(bank.get_index(), members)
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            self._radio._commit()

        def add_memory_to_mapping(self, memory, bank):
            members = self._members(bank)
            if memory.number not in members:
                self._set(bank, members + [memory.number])

        def remove_memory_from_mapping(self, memory, bank):
            members = self._members(bank)
            if memory.number not in members:
                raise Exception("Memory %d is not in zone %s" % (memory.number, bank))
            self._set(bank, [m for m in members if m != memory.number])

        def get_mapping_memories(self, bank):
            return [self._radio.get_memory(n) for n in self._members(bank)]

        def get_memory_mappings(self, memory):
            return [b for b in self.get_mappings() if memory.number in self._members(b)]

        def get_index_bounds(self):
            return (0, ZONE_MEMBERS - 1)

        def get_memory_index(self, memory, bank):
            return self._members(bank).index(memory.number)

        def set_memory_index(self, memory, bank, index):
            members = [m for m in self._members(bank) if m != memory.number]
            members.insert(min(index, len(members)), memory.number)
            self._set(bank, members)

        def get_next_mapping_index(self, bank):
            members = self._members(bank)
            if len(members) >= ZONE_MEMBERS:
                raise errors.RadioError("zone %s is full" % bank)
            return len(members)

    def _register():
        for row in RADIOS:
            name = "Crucible" + "".join(c for c in row["model_name"] if c.isalnum())
            cls = type(name, (CrucibleRadio,), {"MODEL": row["model_name"], "_row": row,
                                                "WANTS_DTR": row["link"] != "serial-cable",
                                                "WANTS_RTS": row["link"] != "serial-cable"})
            globals()[name] = directory.register(cls)

    _register()


# ── self-test (no CHIRP, no radio) ──

def _blank():
    cp = Codeplug(b"\xff" * MEMSIZE)
    cp.data[ZONE_BITMAP:ZONE_DATA + ZONES * ZONE_SIZE] = bytes(ZONE_DATA + ZONES * ZONE_SIZE - ZONE_BITMAP)
    cp.data[BANK0_BITMAP:BANK0_BITMAP + 16] = bytes(16)
    for b in range(7):
        at = flash(BANK1_BITMAP + b * BANK_STRIDE)
        cp.data[at:at + 16] = bytes(16)
    return cp


def _area(entries, version=AREA_VERSION):
    data = b"".join(struct.pack("<HH", k, len(v)) + v for k, v in entries)
    head = b"RFKV" + bytes([version, 16]) + struct.pack("<HI", len(data), zlib.crc32(data)) + bytes(4)
    return (head + data).ljust(SECTOR, b"\xff")


def self_test():
    fails = []

    def check(cond, what):
        if not cond:
            fails.append(what)
            print("FAIL", what)

    # the spec's vectors
    check([name_check(name_encode(s, 16)) for s in ("", "A", "T3 Ops", "Sixteen chars!!!")]
          == [0x706C, 0x18A9, 0x1687, 0xCDD2], "name check vectors (channel-modes.md 2.2)")
    check(name_check(b"A" + b"\x00" + b"junk" + b"\xff" * 10) == 0x18A9, "name check stops at the first 0x00")
    check(crc16_ccitt(b"123456789") == 0x29B1, "CRC-16/CCITT-FALSE check value (debuglink.md 2)")
    check(freq_encode(438500000) == bytes([0x00, 0x00, 0x85, 0x43]), "438.500 MHz encodes as 00 00 85 43")
    check(freq_decode(bytes([0x00, 0x00, 0x85, 0x43])) == 438500000, "438.500 MHz decodes")
    check(freq_decode(b"\xff\xff\xff\xff") is None, "a non-BCD frequency is not valid")
    check(tone_decode(0x0885) == ("Tone", 88.5, None) and tone_encode("Tone", 88.5, None) == 0x0885, "CTCSS 88.5")
    check(tone_decode(0x8023) == ("DTCS", 23, "N") and tone_decode(0xC023) == ("DTCS", 23, "R"), "DCS D023N/I")
    check(tone_encode("DTCS", 754, "R") == 0xC754 and tone_decode(0xFFFF) == ("", None, None), "DCS D754I; none")
    check([power_to_byte(i, 5) for i in range(5)] == [1, 3, 6, 8, 10], "power bytes, 5 levels")
    check(all(power_from_byte(power_to_byte(i, c), c) == i for c in (2, 5, 9) for i in range(c)),
          "power level round trip, 2, 5 and 9 levels")
    check(mem_offset(FLASH_START) == EEPROM_SIZE and flash(CONTACTS) == EEPROM_SIZE + 0xC620, "memory offsets")
    check(Codeplug.channel_at(129)[2] == flash(0x7B1C0)
          and Codeplug.channel_at(257)[2] == flash(0x7B1C0 + 0x1C10), "channel 129 and 257 addresses (7.3.3)")

    # edits in place: only the edited bytes change
    cp = _blank()
    cp.set_channel(1, name="Plain", rx_hz=446006250, tx_hz=446006250, mode=MODE_FM, wide=False, power=0)
    before = bytes(cp.data)
    cp.data[cp.channel_at(1)[2] + 0x25] = 0x5A		# SFR byte A: not CHIRP's
    cp.set_channel(1, rx_tone=("Tone", 100.0, None))
    ch = cp.channel(1)
    check(ch.rx_tone == ("Tone", 100.0, None) and ch.raw[0x25] == 0x5A, "an edit keeps the bytes it doesn't map")
    diff = [i for i in range(MEMSIZE) if cp.data[i] != before[i]]
    at = cp.channel_at(1)[2]
    check(diff == [at + 0x20, at + 0x21, at + 0x25], "only the RX tone (and the planted byte) changed")

    # tags: a live digital channel is immutable; a stale tag under a renamed plain channel goes
    cp = _blank()
    cp.set_channel(2, name="P25 ch", rx_hz=453000000, tx_hz=453000000, mode=MODE_DMR, rx_only=True)
    cp.set_channel(3, name="Plain", rx_hz=446100000, tx_hz=446100000, mode=MODE_FM)
    p25 = bytes([2, 0xFF]) + struct.pack("<H", name_check(cp.record(2)[:16])) + bytes([1, 0x11, 0x22])
    stale = bytes([4, 0xFF]) + struct.pack("<H", name_check(name_encode("Other", 16))) + bytes([1])
    cp.data[AREA[0]:AREA[1]] = _area([(TAG_KEY + 1, p25), (TAG_KEY + 2, stale), (0x0001, b"\x01\x02")])
    check(cp.area_state() == "valid" and cp.immutable(2) and not cp.immutable(3), "the P25 tag is live")
    check(cp.kind_mode(2) == "P25" and cp.kind_name(2) == "P25 conventional", "the P25 channel's mode")
    for what, f in (("edit", lambda: cp.set_channel(2, name="X")), ("delete", lambda: cp.delete_channel(2))):
        try:
            f()
            check(False, "a %s of the P25 channel is refused" % what)
        except CrucibleError:
            pass
    cp.set_channel(3, name="Renamed")
    check(cp.tag(3) is not None, "a stale tag whose check is neither name stays (2.4)")
    cp.set_channel(3, name="Other")
    check(cp.tag(3) is None and cp.tag(2) is not None, "a tag the new name would make live goes; others stay")
    check([k for k, _ in area_entries(cp.area())] == [TAG_KEY + 1, 0x0001], "the other keys stay, in order")
    check(cp.area_state() == "valid", "the rewritten area is valid")
    cp.data[AREA[0]:AREA[1]] = _area([(TAG_KEY + 3, p25)])
    cp.set_channel(5, name="New", rx_hz=446000000, tx_hz=446000000, mode=MODE_FM)
    check(cp.tag(4) is not None, "a tag under another number stays")
    cp.data[AREA[0]:AREA[1]] = _area([(TAG_KEY + 5, p25)])
    cp.delete_channel(5)
    check(cp.tag(5) is None and not cp.in_use(5), "a delete drops the channel's tag")
    cp.data[AREA[0]:AREA[1]] = _area([(TAG_KEY + 5, p25)])
    cp.set_channel(6, name="Six", rx_hz=446000000, tx_hz=446000000, mode=MODE_FM)
    cp.data[AREA[0]:AREA[1]] = _area([(TAG_KEY + 6, p25)])
    cp.delete_channel(6)
    cp.data[AREA[0]:AREA[1]] = _area([(TAG_KEY + 6, p25)])
    cp.set_channel(6, name="Six again", rx_hz=446000000, tx_hz=446000000, mode=MODE_FM)
    check(cp.tag(6) is None, "a new channel starts plain: the tag at its number goes")

    # another editor's kind 5 (AM receive) is not ours (2.5): still immutable, never named AES
    am = bytes([5, 0xFF]) + struct.pack("<H", name_check(cp.record(2)[:16])) + bytes([0x02])
    aes = am + bytes([0x25, 0x01])
    cp.data[AREA[0]:AREA[1]] = _area([(TAG_KEY + 1, am)])
    check(cp.immutable(2) and cp.kind_mode(2) == "DIG" and "another editor" in cp.kind_name(2),
          "another editor's kind 5 shows as theirs")
    cp.data[AREA[0]:AREA[1]] = _area([(TAG_KEY + 1, aes)])
    check(cp.kind_mode(2) == "DMR" and cp.kind_name(2) == "DMR AES-256", "our kind 5 is AES")

    # a newer settings area: every channel immutable, upload refused
    cp.data[AREA[0]:AREA[1]] = _area([], version=2)
    check(cp.area_state() == "newer" and cp.immutable(3) and cp.upload_refusal(), "a newer area refuses")

    # zones: a delete takes the channel out, the order stays
    cp = _blank()
    for n in (1, 2, 3, 4):
        cp.set_channel(n, name="Ch %d" % n, rx_hz=446000000 + n * 12500, tx_hz=446000000 + n * 12500, mode=MODE_FM)
    cp.data[ZONE_BITMAP] |= 1
    cp.set_zone_name(0, "Zone A")
    cp.set_zone_members(0, [4, 2, 3, 1])
    cp.delete_channel(2)
    check(cp.zones() == [(0, "Zone A", [4, 3, 1])], "a deleted channel leaves its zone, the order kept")

    # the generated table
    check(all({"board_name", "model_name", "base", "link", "power", "ranges"} <= set(r) for r in RADIOS),
          "every table row has its keys")
    print("crucible_chirp self-test: %s" % ("%d failed" % len(fails) if fails else "ok"))
    return 1 if fails else 0


if __name__ == "__main__":
    import sys
    if sys.argv[1:] == ["--self-test"]:
        sys.exit(self_test())
    print("usage: %s --self-test   (in CHIRP: Help > Developer Mode, then File > Load Module)" % sys.argv[0])
    sys.exit(2)
