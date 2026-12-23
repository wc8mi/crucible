# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""CHIRP driver for radios that run Crucible firmware: phase 1, read only.

This version reads a codeplug image file and shows its channels and zones. It changes nothing: no serial port, no
radio, no set_memory. File > Save As writes the bytes read, unchanged, to a new file only. CHIRP's File > Export
(CSV), Copy, Copy portable, paste and File > Import into another radio are refused (CruciblePower, CrucibleMemory,
_guard_text): the Codeplug Editor's own CHIRP CSV export is the way to take channels to a CSV file. Phase 1 of docs/crucible/chirp-plan.md (section 12); the design is docs/crucible/adr/017-chirp-driver.md.

The rule: CHIRP edits plain FM channels only, and a channel is plain FM only when every fact that proves it is verified
in the bytes (a whitelist: Codeplug below). Every other channel (DMR, every kind that has a tag: P25, NXDN, YSF, M17,
trunked, another editor's; air band AM; anything the driver cannot read) is LOCKED: it is shown, never changed. Where
the driver cannot tell (the settings area is unreadable or not canonical) the whole image is locked (plan section 5).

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
import binascii
import errno
import functools
import json
import logging
import os
import re
import stat
import struct
import tempfile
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
     'power_bands': [[136000000, 174000000, ['1W', '10W', '25W', '50W']],
                     [400000000, 480000000, ['1W', '10W', '25W', '45W']],
                     [220000000, 225000000, ['1W', '10W', 'H (10W)', 'T (10W)']]],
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
     'power_bands': [[136000000, 174000000, ['1W', '10W', '25W', '50W']],
                     [400000000, 480000000, ['1W', '10W', '25W', '45W']],
                     [220000000, 225000000, ['1W', '10W', 'H (10W)', 'T (10W)']]],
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
     'power_bands': [],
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
     'power_bands': [],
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
     'power_bands': [],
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
     'power_bands': [],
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
     'power_bands': [],
     'power_default': 1,
     'ranges': [[136000000, 174000000, True, False], [400000000, 480000000, True, False]]},
    {'board': 'mduv380',
     'board_name': 'MD-UV380',
     'model_name': 'TYT MD-UV380 5 W',
     'base': 0,
     'link': 'usb',
     'power': ['250mW', '500mW', '750mW', '1W', '2W', '3W', '4W', '5W'],
     'power_bytes': None,
     'power_bands': [],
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
     'power_bands': [],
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
# kept whole, and a save writes every byte back. No other size is a flat image.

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
FLAG4_ZONE_SKIP, FLAG4_ALL_SKIP, FLAG4_RX_ONLY, FLAG4_25K = 0x20, 0x10, 0x04, 0x02
MODE_FM, MODE_DMR = 0, 1

ZONE_BITMAP = 0x8010
ZONE_BITMAP_SIZE = 0x20
ZONE_DATA = 0x8030
ZONES = 68
ZONE_SIZE = 0xB0
ZONE_MEMBERS = 80
ZONE_LAYOUT_BYTE = 0x806F		# 0x00-0x04: 80 channels per zone, above: 16 (7.2)

GENERAL = 0xE0				# the general settings: radio name (8) and DMR ID (4 BCD, most significant first)
STOCK_DMR_ID = 0x2084			# where a stock TYT codeplug keeps its DMR ID
CONTACTS = flash(0x87620)
CONTACT_SIZE = 24
CONTACT_COUNT = 1024
RX_GROUP_COUNTS = flash(0x8D620)
RX_GROUPS = flash(0x8D6A0)
RX_GROUP_SIZE = 80
RX_GROUP_COUNT = 76
RX_GROUP_MEMBERS = 32

TAG_KEY = 0x0400			# + channel - 1 (channel-modes.md 2)
TAG_KEYS = (0x0400, 0x07FF)
SYSTEM_KEYS = (0x0100, 0x01FF)		# system n's record (channel-modes.md 7.1)
SYSTEM_HDR = 28				# a system record's header: type, flags, ..., fallback (8-9), its check (10-11), name
TAG_FLAG_STANDS = 0x02			# flag bit 1: the base record stands on its own
TAG_FLAG_TX = 0x01			# flag bit 0: transmit allowed (CODEPLUG_TAG_TX), in place of the record's receive only
TAG_FLAG_FALLBACK = 0x04		# flag bit 2: bytes 5-6 name a fallback channel, 7-8 its name check
AREA_VERSION = 1
AREA_HEADER = 16			# the header length every writer of version 1 writes (codeplug-settings.md 2.1)

# The bands where the radio only listens and plays the channel as something other than narrow or wide FM: broadcast
# FM and the air band, where the receiver chooses AM by frequency (airband-and-broadcast.md, core/radio/radio_am.h)
LISTEN_BANDS = ((65000000, 108000000), (108000000, 137000000))
POWER_MAX = 10				# 0 = the radio's own power, 1-10 a level (7.3.3; qdmr writes 1-10)

KINDS = {1: "DMR Tier III trunked", 2: "P25 conventional", 3: "P25 trunked", 4: "NXDN conventional",
         5: "DMR AES-256", 7: "M17 voice", 9: "D-STAR", 103: "YSF (C4FM)"}

MAGIC = b"\x00\xffchirp\xeeimg\x00\x01"	# CHIRP's image footer (chirp_common.CloneModeRadio.MAGIC)
VENDOR = "Crucible"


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
    """(mode, value, polarity) of a tone word (7.3.3), as the editor's getTone reads it: ("", None, None), ("Tone", 88.5,
    None), ("DTCS", 23, "N"). A malformed word, a CTCSS value outside 30.0-300.0 Hz and the inverted-CTCSS bit read as
    no tone"""
    if word in (0, 0xFFFF):
        return ("", None, None)
    if word & 0x8000:
        digits = "%03x" % (word & 0x0FFF)
        if any(c not in "01234567" for c in digits):
            return ("", None, None)
        return ("DTCS", int(digits), "R" if word & 0x4000 else "N")
    if word & 0x4000:
        return ("", None, None)
    tenths = bcd_decode(struct.pack("<H", word))
    if tenths is None or tenths < 300 or tenths > 3000:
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
    """"valid", "empty", "continued", "bad" or "newer" for the 4 KB settings area b (codeplug-settings.md 2.3), as a
    version 1 parser reads it.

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


def area_distrust(b):
    """Why the settings area b does not prove which channels carry tags, or None when it does. It proves it only as a
    canonical version 1 area, the only form a writer makes (codeplug-settings.md 2 and 4): valid, no continuation, a
    16-byte header, keys unique and in 0x0001-0xFFFE, every tag's fallback readable, and every byte after the data
    erased. The header (length and CRC included) is outside the CRC, so a parser that reads a shorter data length
    sees fewer entries than the sector still holds: a non-erased tail is unknown, never "no tags"."""
    state = area_state(b)
    if state == "newer":
        return "the settings area is a newer version than this driver reads"
    if state == "bad":
        return "the settings area is unreadable"
    if state == "continued":
        return "the settings area continues in a sector this driver does not read"
    if state == "empty":
        return "the settings area is erased or missing, so digital channels are unknown"
    b = bytes(b)
    hdr, n = b[5], struct.unpack_from("<H", b, 6)[0]
    if hdr != AREA_HEADER:
        return "the settings area has a header this driver does not know"
    if b[hdr + n:] != b"\xff" * (SECTOR - hdr - n):
        return "the settings area holds bytes after its data, so a tag may be hidden"
    keys = [k for k, _ in area_entries(b)]
    if len(set(keys)) != len(keys) or any(k in (0x0000, 0xFFFF) for k in keys):
        return "the settings area has keys this driver cannot read"
    for k, v in area_entries(b):
        if entry_fallback(k, v) is False:
            return "a channel tag or system whose fallback this driver cannot read"
    return None


def system_fallback(value):
    """The fallback channel a system record names (channel-modes.md 7.1, bytes 8-9): its number, None when it names
    none or the value is no system (type 0 or 0xFF), False when a system's record is too short to tell. The firmware
    reads a short record as no system; this driver does not guess, so a short one is unknown"""
    value = bytes(value)
    if not value or value[0] in (0x00, 0xFF):
        return None
    if len(value) < SYSTEM_HDR:
        return False
    return struct.unpack_from("<H", value, 8)[0] or None


def entry_fallback(key, value):
    """The fallback channel an area entry names, None, or False when it cannot say: a channel tag's own (2.1) or a
    system's (7.1), which every channel on that system without a fallback of its own inherits. Both are bound to the
    channel by its name check, so a change to that channel's record changes a digital channel"""
    if TAG_KEYS[0] <= key <= TAG_KEYS[1]:
        return tag_fallback(value)
    if SYSTEM_KEYS[0] <= key <= SYSTEM_KEYS[1]:
        return system_fallback(value)
    return None


def tag_fallback(value):
    """The fallback channel a tag value names (channel-modes.md 2.1): its number, None when it names none, False when
    the value is too short to tell. A value starting with 0 or 0xFF (or empty) is no tag and names none"""
    value = bytes(value)
    if not value or value[0] in (0x00, 0xFF):
        return None
    if len(value) < 5:
        return False
    if not value[4] & TAG_FLAG_FALLBACK:
        return None
    if len(value) < 9:
        return False
    n = struct.unpack_from("<H", value, 5)[0]
    return n or None


def tone_exact(word):
    """True when a tone word is exactly one the spec defines (7.3.3): none (0 or 0xFFFF), CTCSS of 30.0-300.0 Hz in BCD
    tenths with bits 14-15 clear, or DCS with bit 15 set, bits 12-13 clear and three octal digits. Any other word is
    one this driver cannot read, even where tone_decode shows it as no tone"""
    if word in (0, 0xFFFF):
        return True
    if word & 0x8000:
        return not word & 0x3000 and tone_decode(word)[0] == "DTCS"
    return not word & 0xC000 and tone_decode(word)[0] == "Tone"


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
        self.skip = bool(rec[CH_FLAG4] & FLAG4_ALL_SKIP)		# scan skip on every list: CHIRP's Skip
        self.zone_skip = bool(rec[CH_FLAG4] & FLAG4_ZONE_SKIP)	# the zone scan's own: no CHIRP field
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


def _common_tx_bands():
    """The transmit bands every radio of the table has: the bands of a Codeplug made without a radio"""
    sets = [{(lo, hi) for lo, hi, tx, _extra in r["ranges"] if tx} for r in RADIOS]
    return tuple(sorted(set.intersection(*sets))) if sets else ()


class Codeplug:
    """The driver's memory: the whole flat image (MEMSIZE bytes, or SPAN and more), read only.

    The invariant: a channel is editable only when every fact that proves it plain analog FM is positively verified in
    the bytes as read, and locked otherwise. The facts are a whitelist, never a list of known bad cases:

    - the image: the settings area proves where every tag is (area_distrust: a canonical version 1 area, nothing
      after its data), and the layout is the open-firmware one by the Codeplug Editor's rule, the radio's own subset,
      the 80-channel zone layout and no stock DMR ID beside none of ours (layout_reason);
    - the tags: no tag key names the channel, and no channel tag or system record names it as its fallback
      (tag_reason);
    - the record: in use and not erased, mode byte 0, a good record by the editor's rule with a printable ASCII name,
      both frequencies in one of the radio's transmit bands and outside the listen bands (where the radio plays
      broadcast FM or air band AM), each tone word exactly one the spec defines, and a power byte of 0-10
      (record_reason).

    A fact that is missing, unreadable or unknown locks the channel; a fact about the image locks every occupied
    channel. An erased settings area is unknown, never "no tags": the `qdmr` region of cps_client leaves the sector out
    and the file cannot say so, and nothing the image's maker asserts is believed.

    tx_bands: the radio's transmit bands [(lo, hi)] in Hz; by default the ones every radio of the table has."""

    def __init__(self, data, tx_bands=None):
        if len(data) != MEMSIZE and len(data) < SPAN:
            raise CrucibleError("image of %d bytes: a flat codeplug image has %d, or %d and more" % (
                len(data), MEMSIZE, SPAN))
        self.data = bytes(data)
        self.tx_bands = tuple(tuple(b) for b in (tx_bands if tx_bands is not None else _common_tx_bands()))
        self._tags = None
        self._evidence = None

    @classmethod
    def from_flat(cls, flat, tx_bands=None):
        """The Codeplug of a flat image (file offset = image address, as cps_client.py read stores it): exactly MEMSIZE
        bytes, or SPAN or more (the editor's image). Every byte is kept: a save writes them all back. Any other size is
        refused"""
        return cls(bytes(flat), tx_bands)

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

    def erased(self, n):
        return self.record(n) == b"\xff" * CHANNEL_SIZE

    def occupied(self, n):
        """True when channel n is a record or has a tag key: a tag marks a digital channel even when the base
        record's in-use bit is clear. An in-use bit over a never-written (all 0xFF) record is not a channel, as the
        firmware treats it; its bytes stay as they are"""
        return (self.in_use(n) and not self.erased(n)) or self.tag(n) is not None

    # ── the settings area and the tags ──
    def area(self):
        return bytes(self.data[AREA[0]:AREA[1]])

    def area_state(self):
        return area_state(self.area())

    def tags_known(self):
        """True when the area proves where every tag is (area_distrust)"""
        return area_distrust(self.area()) is None

    def _tag_map(self):
        """{key: value} of every entry a version 1 parser reads (the first of a key, as a reader takes it)"""
        if self._tags is None:
            self._tags = {}
            for k, v in area_entries(self.area()):
                self._tags.setdefault(k, v)
        return self._tags

    def fallback_of(self, n):
        """The keys of the channel tags and systems that name channel n as their fallback"""
        return [k for k, v in self._tag_map().items() if entry_fallback(k, v) == n]

    def tag(self, n):
        """The Tag stored for channel n, live or stale, or None. Any key counts, whatever its value holds"""
        v = self._tag_map().get(TAG_KEY + n - 1)
        return None if v is None else Tag(v)

    def transmits(self, n):
        """Whether the radio transmits on channel n: True, False, or None when the bytes cannot tell. The radio takes
        transmit allowed from flag bit 0 of a live tag in place of the record's receive-only bit (channel-modes.md 2.3,
        codeplug_tag_apply); with no live tag, the record's bit. None for a record the radio cannot read (not in use,
        erased, a frequency that does not decode) and for an area that does not prove where every tag is, since a
        hidden live tag could say either"""
        ch = self.channel(n)
        if ch is None or not self.in_use(n) or self.erased(n) or not ch.valid:
            return None
        if not self.tags_known():
            return None
        t = self.tag(n)
        if t is not None and t.live(ch):
            return bool(t.flags & TAG_FLAG_TX)
        return not ch.rx_only

    # ── the layout (open-firmware-cps.md 2: foreign codeplugs) ──
    def evidence(self, editor=True):
        """(good, bad) in-use records of the open-firmware layout. editor=True is the Codeplug Editor's rule
        (detect.js openfwEvidence): the general settings, channels, zones, contacts and RX group lists. editor=False
        is the radio's own subset (channels, zones and RX group lists). The image must pass both"""
        if self._evidence is None:
            self._evidence = {}
        if editor in self._evidence:
            return self._evidence[editor]
        d = self.data
        good = bad = 0
        if editor:
            text, ok = latin_name(d[GENERAL:GENERAL + 8])
            if not ok:
                bad += 1
            elif text and self.general_id():
                good += 1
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
        if editor:
            for k in range(CONTACT_COUNT):
                at = CONTACTS + k * CONTACT_SIZE
                if self.contact_ok(d[at:at + CONTACT_SIZE]):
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
        self._evidence[editor] = (good, bad)
        return (good, bad)

    def general_id(self):
        """The DMR ID of the general settings (4 BCD bytes, most significant first), 0 when absent or not BCD"""
        v = bcd_decode(self.data[GENERAL + 8:GENERAL + 12][::-1])
        return 0 if v is None or v > 0xFFFFFF else v

    @staticmethod
    def contact_ok(r):
        """The editor's decodeContact: a contact record in use"""
        if r[0] == 0xFF or r[0x14] > 2:
            return False
        if r[0x14] == 2:
            return True			# a call-all contact carries no ID
        v = bcd_decode(r[0x10:0x14][::-1])
        return bool(v) and v <= 0xFFFFFF

    def stock_id(self):
        """The DMR ID a stock TYT codeplug keeps at 0x2084 (stockDmrId), 0 when none"""
        v = self.data[STOCK_DMR_ID] | (self.data[STOCK_DMR_ID + 1] << 8) | (self.data[STOCK_DMR_ID + 2] << 16)
        return v if 1 <= v <= 16776415 else 0

    def layout_reason(self):
        """Why the layout is not proven ours, or None. The editor's classify() is the rule: its evidence must hold (bad
        records at most a quarter of the good), the radio's own subset must hold too, and a stock DMR ID beside none of
        ours reads as the stock software having written last. Both readers must agree it is ours"""
        for editor in (True, False):
            good, bad = self.evidence(editor)
            if bad > 0 and bad * 4 > good:
                return "the codeplug is not in the layout this driver understands"
        if self.data[ZONE_LAYOUT_BYTE] > 4:
            return "the codeplug uses the 16-channel zone layout"	# with zones in use or not: not the documented one
        if not self.general_id() and self.stock_id():
            return "the codeplug looks like another firmware's"
        if self.evidence(True)[0] == 0:
            return "no record of the codeplug confirms its layout"
        return None

    def foreign(self):
        """True when the layout is not proven ours (layout_reason)"""
        return self.layout_reason() is not None

    # ── classification (plan section 5): a whitelist ──
    def settings_reason(self):
        """Why the settings area does not prove where every tag is, or None"""
        return area_distrust(self.area())

    def image_reason(self):
        """Why no channel of the image is proven plain FM, or None. Phase 1 never writes; this is what phase 2 will
        check too"""
        why = self.settings_reason()
        if why is not None:
            return why
        return self.layout_reason()

    def tag_reason(self, n):
        """Why the tags do not prove channel n untagged, or None"""
        t = self.tag(n)
        if t is not None:
            return self.tag_text(t)
        refs = self.fallback_of(n)
        if refs:
            return "the fallback of a digital %s" % ("system" if any(SYSTEM_KEYS[0] <= k <= SYSTEM_KEYS[1] for k in refs)
                                                     else "channel")
        return None

    def record_reason(self, n):
        """Why channel n's own record is not proven plain analog FM, or None"""
        if not self.in_use(n) or self.erased(n):
            return "a channel with no record"
        rec = self.record(n)
        if rec[CH_MODE] == MODE_DMR:
            return "a DMR channel"
        if rec[CH_MODE] != MODE_FM:
            return "a channel of mode %d, which this driver does not know" % rec[CH_MODE]
        rx, tx = freq_decode(rec[CH_RX:CH_RX + 4]), freq_decode(rec[CH_TX:CH_TX + 4])
        if rx is None or tx is None:
            return "a channel whose frequency this driver cannot read"
        text, ok = latin_name(rec[CH_NAME:CH_NAME + 16])
        if not ok or not text or any(ord(c) > 0x7E for c in text):
            return "a channel whose name this driver cannot read"
        for hz in (rx, tx):
            if any(lo <= hz < hi for lo, hi in LISTEN_BANDS):
                return "a listen-only channel (air band AM or broadcast FM)"
            if not any(lo <= hz <= hi for lo, hi in self.tx_bands):
                return "a channel outside the radio's transmit bands"
        for at in (CH_RX_TONE, CH_TX_TONE):
            if not tone_exact(struct.unpack_from("<H", rec, at)[0]):
                return "a channel with a tone this driver cannot read"
        if rec[CH_POWER] > POWER_MAX:
            return "a channel with a power byte this driver does not know"
        return None

    def lock_reason(self, n):
        """Why CHIRP may not change channel n, or None when every fact proves it a plain FM channel (or it is an empty
        slot). The image's facts first, then the tags', then the record's (the class docstring)"""
        if not self.occupied(n):
            return None			# an empty slot: nothing to lock (phase 2 decides whether it may be filled)
        for why in (self.image_reason(), self.tag_reason(n), self.record_reason(n)):
            if why is not None:
                return _short(why)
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


def make_img(flat, radio):
    """The bytes of a CHIRP .img for flat (a flat codeplug image) and the radio named by `radio`: every byte of the image,
    then CHIRP's footer. Refuses what Codeplug.from_flat refuses, and a payload that holds CHIRP's footer marker (CHIRP
    would take the first marker for the footer and fail to open the file)"""
    row = pick_row(radio)
    cp = Codeplug.from_flat(flat, [(lo, hi) for lo, hi, tx, _extra in row["ranges"] if tx])
    if MAGIC in cp.data:
        raise CrucibleError("the image holds CHIRP's footer marker, so CHIRP could not open the file made from it")
    meta = {"rclass": class_name(row), "vendor": VENDOR, "model": row_model(row), "variant": ""}
    return cp.data + MAGIC + base64.b64encode(json.dumps(meta).encode()), cp


def strip_metadata(raw):
    """(data, metadata) of a file: its bytes before CHIRP's footer and the footer's JSON, {} when there is no footer.
    A file whose footer marker is not followed by exactly one footer (a JSON object in strict base64, no second
    marker) is refused: a marker inside the image, or a damaged footer, would make the image end early and lose its
    tail on Save As"""
    raw = bytes(raw)
    idx = raw.find(MAGIC)
    if idx < 0:
        return raw, {}
    blob = raw[idx + len(MAGIC):]
    try:
        if MAGIC in blob:
            raise ValueError("a second marker")
        meta = json.loads(base64.b64decode(blob, validate=True).decode())
        if not isinstance(meta, dict):
            raise ValueError("not an object")
    except (ValueError, TypeError, binascii.Error, UnicodeDecodeError) as e:
        raise CrucibleError("the file holds CHIRP's footer marker at %#x without a readable footer after it (%s)" % (
            idx, e))
    return raw[:idx], meta


# Windows' rename never replaces a file (MoveFileEx without MOVEFILE_REPLACE_EXISTING); a POSIX rename does
_RENAME_NO_REPLACE = os.name == "nt"


def write_file(path, chunks, keep_out=()):
    """Write chunks to a new file at path, all or nothing, and never over a file that is there. Any name that is taken
    is refused before anything is written: the input (keep_out), a file this driver wrote earlier, a link, or anything
    else. A file there may hold changes made since this image was read (another tool, a second Save As in the same
    CHIRP tab), and writing the snapshot over it would undo them.

    The data goes to a new file beside path (made with O_EXCL), written in full and synced, then given the name in one
    step that fails when the name is taken: a hard link on POSIX, a rename on Windows. Nothing ever writes at path
    itself, so a failure (or another program taking the name meanwhile) touches no file but the new one, which is
    removed. A file system that has neither (FAT or exFAT on macOS or Linux, some network shares) is refused: save to
    another disk"""
    path = os.fspath(path)
    for other in keep_out:
        try:
            if os.path.samefile(path, other):
                raise CrucibleError("the output is the input file; name another file")
        except FileNotFoundError:
            pass
    if os.path.lexists(path):
        raise CrucibleError(_TAKEN % path)
    directory = os.path.dirname(os.path.abspath(path))
    umask = os.umask(0)
    os.umask(umask)
    mode = 0o666 & ~umask
    fd, tmp = tempfile.mkstemp(prefix="." + os.path.basename(path) + ".", suffix=".part", dir=directory)
    try:
        try:
            if hasattr(os, "fchmod"):
                os.fchmod(fd, mode)
            for chunk in chunks:
                view = memoryview(chunk)
                while view:
                    done = os.write(fd, view)
                    if done <= 0:
                        raise OSError(errno.EIO, "write returned %d" % done)
                    view = view[done:]
            os.fsync(fd)
        finally:
            os.close(fd)
        if not hasattr(os, "fchmod"):
            os.chmod(tmp, mode)
        try:
            if _RENAME_NO_REPLACE:
                os.rename(tmp, path)
            else:
                os.link(tmp, path)
        except FileExistsError:
            raise CrucibleError(_TAKEN % path)
        except (OSError, NotImplementedError) as e:
            if isinstance(e, OSError) and e.errno not in _NO_LINK_ERRNOS:
                raise
            raise CrucibleError("%s: this disk cannot make a new file without the risk of replacing another one (%s); "
                                "save to another disk" % (path, e))
    finally:
        try:
            os.unlink(tmp)			# after a link, path keeps the file; after a rename, tmp is gone already
        except OSError:
            pass


_TAKEN = "%s exists; name a new file (this driver never writes over a file)"
_NO_LINK_ERRNOS = {getattr(errno, n) for n in ("EPERM", "ENOTSUP", "EOPNOTSUPP", "EXDEV", "EMLINK", "ENOSYS", "EINVAL")
                   if hasattr(errno, n)}


def summary(cp):
    """One short text of what an image holds, for the importer to print"""
    n = sum(1 for k in range(1, CHANNELS + 1) if cp.occupied(k))
    locked = sum(1 for k in range(1, CHANNELS + 1) if cp.locked(k))
    return "%d channels (%d locked), %d zones; settings area: %s; %s" % (
        n, locked, len(cp.zones()), cp.area_state(), cp.image_reason() or "layout ok")


# ── CHIRP ──

_WATTS = re.compile(r"(?<![0-9.])([0-9]+(?:\.[0-9]+)?)\s*(mW|W)(?![A-Za-z])")


def _watts(label):
    """The watts a power label states ("2.5W", "500mW", "T (10W)"), else None ("L", "H", "-L"): a label that states no
    watts, or two different values, has none"""
    found = {float(v) / (1000.0 if unit == "mW" else 1.0) for v, unit in _WATTS.findall(label)}
    return found.pop() if len(found) == 1 else None


RADIO_POWER, UNKNOWN_POWER = "Radio", "Unknown"	# the labels of the radio's own power (byte 0) and of an unread one

READ_ONLY = "this version of the Crucible driver reads image files only; it cannot write or talk to a radio"

# The Memory fields a locked channel fixes
# The Memory fields a locked channel fixes. "txfreq" is no Memory field: it is the column CHIRP's View > Use TX Frequency
# Workflow shows in place of Duplex and Offset, and CHIRP locks a cell whose column name is in this list
LOCKED_FIELDS = ("empty", "name", "freq", "txfreq", "duplex", "offset", "mode", "tmode", "rtone", "ctone", "dtcs",
                 "rx_dtcs", "dtcs_polarity", "cross_mode", "power", "skip", "tuning_step", "comment")

NO_EXPORT = ("Crucible channels cannot leave this driver through CHIRP (File > Export, Copy, Copy portable, paste or "
             "File > Import into another radio): CHIRP cannot carry a channel's lock, its digital settings or a power "
             "the radio states without watts, so the copy would hold values the radio does not. Export a CHIRP CSV "
             "file from the Codeplug Editor instead.")

if HAVE_CHIRP:
    class CruciblePower(chirp_common.PowerLevel):
        """A channel's power as the radio shows it ("5W", "-L", "Radio"), for the grid only. CHIRP's grid shows a power
        with str(); everything that takes a channel out of this driver (File > Export's import_logic and CSVRadio,
        copy's pickle and TSV text, import into another radio) converts or compares it, and this level refuses that
        with a RadioError. Export stops before CHIRP opens its file, so no file is written or replaced (CHIRP's Export
        offers no hook for its path). Every memory, empty ones too, holds one, so no export of any selection
        completes"""

        def __init__(self, label):
            self._label = str(label)
            self._power = None

        def _refuse(self, *_args):
            raise errors.RadioError(NO_EXPORT)

        __int__ = __float__ = __index__ = __sub__ = __rsub__ = __add__ = __radd__ = _refuse
        __lt__ = __le__ = __gt__ = __ge__ = __ne__ = _refuse
        __reduce__ = __reduce_ex__ = __copy__ = __deepcopy__ = _refuse

        def __eq__(self, other):
            if other is self:
                return True
            self._refuse()

        __hash__ = object.__hash__

        def __bool__(self):
            return True

        def __str__(self):
            return self._label

        def __repr__(self):
            return "%s (Crucible, no export)" % self._label

    class CrucibleFreq(int):
        """A row's receive frequency: an int CHIRP formats and adds as any other, but never orders. Every
        import_logic.import_mem, with any options and into any destination, first checks the frequency against the
        destination's bands (_import_freq: lo <= freq <= hi) and gets a RadioError here, so no row reaches a
        destination, also one without power levels (where CruciblePower is never read). CHIRP's grid, Properties,
        zone view and printing format the frequency and sort the formatted text; none orders the number"""

        def _refuse(self, *_args):
            raise errors.RadioError(NO_EXPORT)

        __lt__ = __le__ = __gt__ = __ge__ = _refuse
        __hash__ = int.__hash__

    class NoTransmitOffset(int):
        """The offset of a channel that does not transmit (Duplex off): 0, as CHIRP shows Offset. CHIRP's TX Frequency
        column (View > Use TX Frequency Workflow) shows freq + offset * 1 for Duplex off; this offset makes that 0, so
        the column says 0.000000 (no transmit frequency) instead of the receive frequency"""

        def __new__(cls, rx_hz):
            o = int.__new__(cls, 0)
            o._rx = int(rx_hz or 0)
            return o

        def __mul__(self, k):
            return -self._rx * int(k)

        __rmul__ = __mul__

    _SEALED = ("number", "extd_number", "immutable")

    # A row's data fields. CrucibleMemory keeps them in a store of its own, behind properties, and leaves a Withheld in
    # the instance __dict__ under each name: what Memory.clone, import_mem(mem_cls=...) and a dict copy take
    _FIELDS = ("freq", "name", "vfo", "rtone", "ctone", "dtcs", "rx_dtcs", "tmode", "cross_mode", "dtcs_polarity", "skip",
               "power", "duplex", "offset", "mode", "tuning_step", "comment", "extra")

    class Withheld:
        """The value a copy of a Crucible row's __dict__ gets for each data field: anything that reads it as a value
        (formats, compares, converts, iterates, takes an attribute of it) gets a RadioError. So a plain Memory made from
        a row by Memory.clone (import_mem with mem_cls, with or without overrides) holds none of the row's data, and
        the first import helper or serializer that reads a field it did not override refuses. repr() works, for logs"""
        __slots__ = ()

        def _refuse(self, *_args, **_kw):
            raise errors.RadioError(NO_EXPORT)

        __str__ = __format__ = __bytes__ = __bool__ = __len__ = __iter__ = __contains__ = __getitem__ = _refuse
        __int__ = __float__ = __index__ = __complex__ = __round__ = __trunc__ = __hash__ = _refuse
        __eq__ = __ne__ = __lt__ = __le__ = __gt__ = __ge__ = _refuse
        __add__ = __radd__ = __sub__ = __rsub__ = __mul__ = __rmul__ = __truediv__ = __rtruediv__ = _refuse
        __floordiv__ = __rfloordiv__ = __mod__ = __rmod__ = __neg__ = __pos__ = __abs__ = _refuse
        __reduce__ = __reduce_ex__ = __copy__ = __deepcopy__ = _refuse

        def __getattr__(self, name):
            raise errors.RadioError(NO_EXPORT)

        def __repr__(self):
            return "<Crucible field: not exported>"

    WITHHELD = Withheld()

    def _field(name):
        def get(self):
            store = self.__dict__.get("_crucible_fields")
            if store is None or name not in store:
                return getattr(chirp_common.Memory, name, None)
            return store[name]

        def put(self, value):
            self.__dict__.setdefault("_crucible_fields", {})[name] = value
        return property(get, put)

    class CrucibleMemory(chirp_common.Memory):
        """A memory of this driver. Two rules keep its data inside the driver:

        - Its data fields live in a store of its own (properties), and the instance __dict__ holds a Withheld under each
          name. Memory.clone copies the __dict__ (import_mem with mem_cls, any overrides), so the copy is a plain
          Memory with no field of the row. dupe() keeps this class and copies the store, so CHIRP's grid, undo and
          Properties work as before. to_csv refuses.
        - Once get_memory hands it out, its number, extd_number and immutable list are fixed: File > Import and paste
          (memedit._cb_paste_memories) clear the immutable list and renumber each row first, so they stop at the first
          row, before a gap erases a destination channel; import_mem clears the list of its dupe() copy. CHIRP's grid
          and Properties never set these"""
        _crucible_sealed = False
        _crucible_fields = None

        def __init__(self, *args, **kw):
            self.__dict__["_crucible_fields"] = {}		# first in __dict__: FrozenMemory copies it before the rest
            super().__init__(*args, **kw)
            for f in _FIELDS:
                self.__dict__[f] = WITHHELD

        def __setattr__(self, name, val):
            if val is WITHHELD:
                return		# FrozenMemory and dict copies hand the placeholders back: the store keeps the value
            if name in _SEALED and self.__dict__.get("_crucible_sealed"):
                raise errors.RadioError(NO_EXPORT)
            super().__setattr__(name, val)		# Memory's checks (immutable, valid values), then its __dict__ write
            if name in _FIELDS:
                self.__dict__["_crucible_fields"][name] = self.__dict__[name]
                self.__dict__[name] = WITHHELD

        def dupe(self):
            m = super().dupe()
            m.__dict__["_crucible_fields"] = dict(self.__dict__["_crucible_fields"])
            return m

        def to_csv(self):
            raise errors.RadioError(NO_EXPORT)

    for _f in _FIELDS:
        setattr(CrucibleMemory, _f, _field(_f))
    del _f

    def _seal(m):
        m._crucible_sealed = True		# set last: FrozenMemory copies fields in order, this one after the rest
        return m

    def _guard_text():
        """CHIRP's Copy portable writes chirp_common.mem_to_text(memory), which reads only the frequency, offset and
        tones: a locked receive-only DMR row would paste as editable simplex FM. mem_to_text refuses a memory of this
        driver (and a copy of one) and passes every other memory to CHIRP's own"""
        orig = chirp_common.mem_to_text
        if getattr(orig, "_crucible_guard", False):
            return
        @functools.wraps(orig)
        def mem_to_text(mem):
            if vars(mem).get("_crucible_sealed"):
                raise errors.RadioError(NO_EXPORT)
            return orig(mem)
        mem_to_text._crucible_guard = True
        chirp_common.mem_to_text = mem_to_text

    _guard_text()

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
            self._memobj = None
            self._metadata = {}
            self._cp = None
            self._snap = None
            self._source = None		# (path, device, inode) of the file the image was read from
            if isinstance(source, str):
                self.load_mmap(source)
            elif isinstance(source, memmap.MemoryMapBytes):
                self._take(source.get_packed())		# a copy: the caller's map stays the caller's
            else:
                raise errors.RadioError("the Crucible driver opens image files only, never a serial port (%s)" %
                                        READ_ONLY)

        def _take(self, data):
            """Make data, an image just read, the radio's one snapshot. The only way the snapshot is set: from the
            constructor and from load_mmap, never from a map someone else holds"""
            data = bytes(data)
            try:
                if MAGIC in data:
                    raise CrucibleError("the image holds CHIRP's footer marker")
                cp = Codeplug.from_flat(data, [(lo, hi) for lo, hi, tx, _extra in self._row["ranges"] if tx])
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            self._snap, self._cp = data, cp

        @property
        def _mmap(self):
            """A fresh copy of the snapshot, as get_mmap: CHIRP code that reaches for the map gets one it may change"""
            return memmap.MemoryMapBytes(self._snap) if self._snap is not None else None

        @_mmap.setter
        def _mmap(self, value):
            raise errors.RadioError("the Crucible driver takes its image only from a file it reads (%s)" % READ_ONLY)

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
            return len(self._snap)

        def get_mmap(self):
            """A copy of the image: what is saved is the snapshot taken when the file was read, so no change to this map
            reaches a saved file"""
            return memmap.MemoryMapBytes(self._snap)

        @property
        def metadata(self):
            return dict(self._metadata)

        @metadata.setter
        def metadata(self, values):
            self._metadata.update(values)

        def load(self, filename):
            self.load_mmap(filename)

        def load_mmap(self, filename):
            try:
                with open(filename, "rb") as f:
                    data, meta = strip_metadata(f.read())
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            self._take(data)
            self._metadata = meta
            st = os.stat(filename)
            self._source = (os.path.abspath(filename), st.st_dev, st.st_ino)

        def save(self, filename):
            """Write the image back as it is, with its footer: the same bytes, no channel changed"""
            self.save_mmap(filename)

        def save_mmap(self, filename):
            meta = {k: v for k, v in self._metadata.items() if k in ("chirp_version", "mem_extra")}
            meta.update({"rclass": self.__class__.__name__, "vendor": self.VENDOR, "model": self.MODEL,
                         "variant": self.VARIANT})
            chunks = [self._snap]
            if filename.lower().endswith(".img"):
                chunks += [MAGIC, base64.b64encode(json.dumps(meta).encode())]
            try:
                self._refuse_source(filename)
                write_file(filename, chunks, keep_out=(self._source[0],) if self._source else ())
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            except (IOError, OSError) as e:
                raise errors.RadioError("File Access Error: %s" % e)

        def _refuse_source(self, filename):
            """Refuse a Save As onto the file the image came from, by its name, a link or the file itself: the file
            may have changed since it was read (another tool wrote a channel), and writing the snapshot back would
            undo that change. An unchanged copy goes to a new name"""
            if self._source is None:
                return
            path, dev, ino = self._source
            try:
                st = os.stat(filename)
            except FileNotFoundError:
                st = None
            if (st is not None and (st.st_dev, st.st_ino) == (dev, ino)) or \
                    os.path.realpath(filename) == os.path.realpath(path):
                raise CrucibleError("Save As would replace the file this image was opened from; name another file")

        def process_mmap(self):
            """Read the snapshot again. It takes nothing from outside: the snapshot is set only by _take"""
            if self._snap is None:
                raise errors.RadioError("no image is loaded")
            self._take(self._snap)

        def _labels(self):
            """Every power label the radio can show: the base labels and each band's own"""
            out = list(self._row["power"])
            for _lo, _hi, names in self._row.get("power_bands") or ():
                out += [n for n in names if n not in out]
            return out

        def _levels(self):
            """The power choices CHIRP's grid and Properties offer: every label a row can show, the radio's own power
            and a locked row's unknown one. CHIRP hides the Power column when there are none, and Properties shows the
            first choice for a label that is not one. Each is a CruciblePower, which CHIRP can show but never convert:
            no watts leave the driver"""
            labels = self._labels()
            return [CruciblePower(label) for label in labels + [x for x in (RADIO_POWER, UNKNOWN_POWER) if x not in labels]]

        def _power_label(self, level, tx_hz):
            """The label of power level `level` at a transmit frequency: the board's band labels, else the base ones"""
            for lo, hi, names in self._row.get("power_bands") or ():
                if lo <= tx_hz <= hi:
                    return names[level]
            return self._row["power"][level]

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
            rf.has_comment = True		# a power label with no watts; the lock reason
            rf.can_odd_split = True
            rf.valid_modes = ["FM", "NFM", "DMR"]
            rf.valid_tmodes = ["", "Tone", "TSQL", "DTCS", "Cross"]
            rf.valid_cross_modes = ["Tone->Tone", "Tone->DTCS", "DTCS->Tone", "->Tone", "->DTCS", "DTCS->",
                                    "DTCS->DTCS", "Tone->"]
            rf.valid_duplexes = ["", "+", "-", "split", "off"]
            rf.valid_skips = ["", "S"]
            rf.valid_power_levels = self._levels()		# every label a row can show, so Properties shows it
            rf.valid_name_length = 16
            rf.valid_characters = chirp_common.CHARSET_ASCII
            rf.valid_bands = [(lo, hi) for lo, hi, _tx, _extra in self._row["ranges"]]
            rf.valid_tuning_steps = [2.5, 5.0, 6.25, 10.0, 12.5, 20.0, 25.0, 50.0, 100.0]
            return rf

        def get_raw_memory(self, number):
            return repr(self._cp.record(number))

        def get_memory(self, number):
            m = CrucibleMemory(number)
            cp = self._cp
            if not cp.occupied(number):
                m.empty = True
                m.freq = CrucibleFreq(0)
                m.power = CruciblePower("")		# an export of empty rows only is refused too
                return _seal(m)
            ch = cp.channel(number)
            reason = cp.lock_reason(number)
            if reason is None:
                try:
                    reason = self._unshowable(ch)
                    if reason is None:
                        self._fill(m, ch)
                except Exception as e:		# anything the view cannot show is a locked row, never a vanished one
                    LOG.debug("channel %d: %s", number, e)
                    reason = "a channel whose fields this driver cannot show"
            if reason is not None:
                # A locked channel: shown as DMR with every field fixed (plan section 5, rule 1). Whatever it holds
                # is shown as far as it decodes, and no further
                m = CrucibleMemory(number)
                m.name = ch.name.rstrip()
                m.freq = CrucibleFreq(ch.rx_hz or 0)
                readable = cp.in_use(number) and not cp.erased(number) and ch.valid
                unknown = []
                tx = cp.transmits(number)
                if tx:
                    self._duplex(m, ch)
                else:
                    m.duplex, m.offset = "off", NoTransmitOffset(m.freq)	# receive only, or not known: none shown
                    if tx is None:
                        unknown.append("transmit")
                # power, scan skip and tones only from a record the radio reads (in use, written, both frequencies
                # decode): a tag-only slot's erased record has none of them
                if readable and ch.power <= POWER_MAX:
                    m.power = CruciblePower(self.power_text(ch))
                else:
                    m.power = CruciblePower(UNKNOWN_POWER)
                    unknown.append("power")
                if readable:
                    m.skip = "S" if ch.skip else ""
                else:
                    m.skip = "S"		# the radio scans no slot it has no readable record for
                    unknown.append("skip")
                words = [struct.unpack_from("<H", ch.raw, at)[0] for at in (CH_RX_TONE, CH_TX_TONE)]
                if readable and all(tone_exact(w) for w in words) and self._unshowable(ch) is None:
                    chirp_common.split_tone_decode(m, ch.tx_tone, ch.rx_tone)
                else:
                    unknown.append("tones")
                m.mode = "DMR"
                m.comment = _short("Locked%s: %s" % (" (%s unknown)" % ", ".join(unknown) if unknown else "", reason), 80)
                m.extra = RadioSettingGroup("extra", "Extra")
                s = RadioSetting("crucible_mode", "Crucible mode", RadioSettingValueString(0, 80, _short(reason),
                                                                                            autopad=False))
                s.value.set_mutable(False)
                m.extra.append(s)
                m.immutable = list(LOCKED_FIELDS)
            return _seal(m)

        @staticmethod
        def _unshowable(ch):
            """Why a plain FM channel cannot be shown through CHIRP's fields, or None: a tone CHIRP has no value for"""
            for tone in (ch.rx_tone, ch.tx_tone):
                if tone[0] == "Tone" and tone[1] not in chirp_common.TONES:
                    return "a channel with a tone CHIRP cannot show"
                if tone[0] == "DTCS" and tone[1] not in chirp_common.DTCS_CODES:
                    return "a channel with a DCS code CHIRP cannot show"
            return None

        def _fill(self, m, ch):
            m.name = ch.name.rstrip()
            m.freq = CrucibleFreq(ch.rx_hz)
            if not self._cp.transmits(ch.number):
                m.duplex, m.offset = "off", NoTransmitOffset(ch.rx_hz)
            else:
                self._duplex(m, ch)
            chirp_common.split_tone_decode(m, ch.tx_tone, ch.rx_tone)
            m.mode = "FM" if ch.wide else "NFM"
            label = self.power_text(ch)
            m.power = CruciblePower(label)
            if _watts(label) is None:
                m.comment = "Crucible power %s, no watts" % label
            m.extra = RadioSettingGroup("extra", "Extra")
            p = RadioSetting("crucible_power", "Crucible power", RadioSettingValueString(0, 32, label, autopad=False))
            p.value.set_mutable(False)
            m.extra.append(p)
            m.skip = "S" if ch.skip else ""

        @staticmethod
        def _duplex(m, ch):
            """Duplex and offset from the channel's receive and transmit frequencies, as the editor's CHIRP CSV
            (chirp.js exportChirp): + or - up to 100 MHz apart, else split"""
            if ch.tx_hz == ch.rx_hz:
                m.duplex, m.offset = "", 0
            elif abs(ch.tx_hz - ch.rx_hz) < 100000000:		# as the editor's CHIRP CSV (chirp.js exportChirp)
                m.duplex = "+" if ch.tx_hz > ch.rx_hz else "-"
                m.offset = abs(ch.tx_hz - ch.rx_hz)
            else:
                m.duplex, m.offset = "split", ch.tx_hz

        def power_text(self, ch):
            """The label the radio shows for a channel's power byte: "Radio" for its own power (0), else the level's
            label at the channel's transmit frequency"""
            count = len(self._row["power"])
            if ch.power == 0 or count == 0:
                return RADIO_POWER
            lvl = min(power_level(ch.power, count, self._row.get("power_bytes")), count - 1)
            return self._power_label(lvl, ch.tx_hz)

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
        args = argv[1:]
        if len(args) == 4 and args[0] == "--radio":
            radio, src, dst = args[1:]
        else:
            print(USAGE)
            return 2
        if not dst.lower().endswith(".img") or len(os.path.basename(dst)) <= 4:
            print("crucible_chirp: the output must be a new .img file (CHIRP opens it by its footer, and a CSV name "
                  "would invite File > Export onto it): %s" % dst)
            return 2
        try:
            with open(src, "rb") as f:
                img, cp = make_img(f.read(), radio)
            write_file(dst, [img], keep_out=(src,))
        except (CrucibleError, OSError) as e:
            print("crucible_chirp: %s" % e)
            return 1
        print("crucible_chirp: wrote %s: %s" % (dst, summary(cp)))
        return 0
    print(USAGE)
    return 2


USAGE = """usage: crucible_chirp.py --make-img --radio <board id or model> IN.bin OUT.img
       crucible_chirp.py --self-test

--make-img turns a flat codeplug image into a file CHIRP opens with File > Open (and with this module loaded). Every
byte of IN.bin is kept. A channel is editable in a later version only when the settings area in IN.bin is complete and
canonical; an erased, missing or damaged settings area locks every channel, since a digital channel's tag could be
missing. OUT.img must be a new file ending in .img: an existing file is never written over. It is written in full
beside its name before it gets the name, so a failed run leaves no file. IN.bin is never written."""

if __name__ == "__main__":
    import sys
    sys.exit(main(sys.argv[1:]))
