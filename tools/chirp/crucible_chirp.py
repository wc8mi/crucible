# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""CHIRP driver for radios that run Crucible firmware: phase 1, analog channels on image files.

CHIRP never sees a digital channel. `--make-img` writes a synthetic image holding the codeplug's analog FM channels
and its truly empty slots, nothing else; CHIRP edits those rows as any radio's; `--merge` writes CHIRP's edits back
into the full codeplug, into those slots only, and checks every other byte before it saves. Phase 1 of
docs/crucible/chirp-plan.md (section 0.4); the design is docs/crucible/adr/017-chirp-driver.md.

The rule: a channel is analog only when every fact that proves it is verified in the bytes (a whitelist: Codeplug
below). Every other channel (DMR, every kind that has a tag: P25, NXDN, YSF, M17, trunked, another editor's; air band
AM; anything the driver cannot read) is left out of the synthetic image. Where the driver cannot tell (the settings
area is unreadable or not canonical, the layout is not ours) it writes no synthetic image at all (plan section 5).

It is written from Crucible's specs, not from any other CHIRP driver:

- docs/spec/open-firmware-cps.md: the codeplug image (channels, zones);
- docs/spec/codeplug-settings.md and docs/spec/channel-modes.md: the settings area and the channel tags.

The image layout, the classification and the merge need only the Python standard library, so `python3
crucible_chirp.py --self-test` and tests/host/chirpDriverTest.py run without CHIRP. Load the module in CHIRP with Help
> Developer Mode, then File > Load Module. Support is at Crucible's issues (ISSUES below), never at CHIRP's.

The codeplug is the flat image `tools/cps_client.py read` stores (file offset = image address, open-firmware-cps.md
7.1; the Codeplug Editor's `.bin`): exactly 0xAEE60 bytes, or 0x120000 and more. CHIRP's File > Open reads the
synthetic image's footer to find this driver. The driver has no serial code and no detection.
"""

import base64
import binascii
import errno
import hashlib
import json
import os
import re
import struct
import tempfile
import zlib

try:
    from chirp import chirp_common, directory, errors, memmap
    HAVE_CHIRP = True
except ImportError:		# the self-test and the host test run without CHIRP
    HAVE_CHIRP = False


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

ROW_EMPTY, ROW_CHANNEL = 0, 1		# a synthetic row's state: a free slot, an analog channel

MAGIC = b"\x00\xffchirp\xeeimg\x00\x01"	# CHIRP's image footer (chirp_common.CloneModeRadio.MAGIC)
VENDOR = "Crucible"


def bcd_digits(v, n=4):
    """n BCD bytes of v, least significant byte first. CrucibleError for a value that is not an int of 0 to 2n digits:
    a longer one would lose its leading digits and read back as another value"""
    if type(v) is not int or not 0 <= v < 10 ** (2 * n):
        raise CrucibleError("%r does not fit %d BCD digits" % (v, 2 * n))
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


def record_facts(rec, tx_bands):
    """Why a channel record is not proven plain analog FM by its own bytes, or None (plan section 5, facts 5-9): mode
    byte FM, a good record with a printable ASCII name, both frequencies in one of tx_bands and outside the listen bands
    (where the radio plays broadcast FM or air band AM), each tone word exactly one the spec defines, and a power byte
    of 0-10. The merge runs it on every record it writes, and set_memory on every record it makes"""
    rec = bytes(rec)
    if len(rec) != CHANNEL_SIZE:
        return "a record of %d bytes" % len(rec)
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
        if not any(lo <= hz <= hi for lo, hi in tx_bands):
            return "a channel outside the radio's transmit bands"
    for at in (CH_RX_TONE, CH_TX_TONE):
        if not tone_exact(struct.unpack_from("<H", rec, at)[0]):
            return "a channel with a tone this driver cannot read"
    if rec[CH_POWER] > POWER_MAX:
        return "a channel with a power byte this driver does not know"
    return None


# The CTCSS tones and DCS codes CHIRP's fields can hold (chirp_common.TONES and DTCS_CODES, the standard lists). A
# channel with any other tone cannot be shown or written back through CHIRP, so it is not offered
CHIRP_TONES = (67.0, 69.3, 71.9, 74.4, 77.0, 79.7, 82.5, 85.4, 88.5, 91.5, 94.8, 97.4, 100.0, 103.5, 107.2, 110.9,
               114.8, 118.8, 123.0, 127.3, 131.8, 136.5, 141.3, 146.2, 151.4, 156.7, 159.8, 162.2, 165.5, 167.9,
               171.3, 173.8, 177.3, 179.9, 183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5, 206.5, 210.7, 218.1,
               225.7, 229.1, 233.6, 241.8, 250.3, 254.1)
CHIRP_DCS = (23, 25, 26, 31, 32, 36, 43, 47, 51, 53, 54, 65, 71, 72, 73, 74, 114, 115, 116, 122, 125, 131, 132, 134, 143,
             145, 152, 155, 156, 162, 165, 172, 174, 205, 212, 223, 225, 226, 243, 244, 245, 246, 251, 252, 255, 261,
             263, 265, 266, 271, 274, 306, 311, 315, 325, 331, 332, 343, 346, 351, 356, 364, 365, 371, 411, 412, 413,
             423, 431, 432, 445, 446, 452, 454, 455, 462, 464, 465, 466, 503, 506, 516, 523, 526, 532, 546, 565, 606,
             612, 624, 627, 631, 632, 654, 662, 664, 703, 712, 723, 731, 732, 734, 743, 754)


def chirp_reason(rec):
    """Why CHIRP's fields cannot hold an analog record's tones, or None"""
    for at in (CH_RX_TONE, CH_TX_TONE):
        mode, value, _pol = tone_decode(struct.unpack_from("<H", rec, at)[0])
        if mode == "Tone" and value not in CHIRP_TONES:
            return "a channel with a tone CHIRP cannot show"
        if mode == "DTCS" and value not in CHIRP_DCS:
            return "a channel with a DCS code CHIRP cannot show"
    return None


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
    """A flat codeplug image (MEMSIZE bytes, or SPAN and more), as read: the classifier.

    The invariant: a channel is offered to CHIRP (a row of the synthetic image) only when every fact that proves it
    plain analog FM is positively verified in the bytes as read, and locked (left out) otherwise. The facts are a whitelist, never a list of known bad cases:

    - the image: the settings area proves where every tag is (area_distrust: a canonical version 1 area, nothing
      after its data), and the layout is the open-firmware one by the Codeplug Editor's rule, the radio's own subset,
      the 80-channel zone layout and no stock DMR ID beside none of ours (layout_reason);
    - the tags: no tag key names the channel, and no channel tag or system record names it as its fallback
      (tag_reason);
    - the record: in use and not erased, mode byte 0, a good record by the editor's rule with a printable ASCII name,
      both frequencies in one of the radio's transmit bands and outside the listen bands (where the radio plays
      broadcast FM or air band AM), each tone word exactly one the spec defines, and a power byte of 0-10
      (record_reason).

    A fact that is missing, unreadable or unknown locks the channel; a fact about the image gives no synthetic image. An erased settings area is unknown, never "no tags": the `qdmr` region of cps_client leaves the sector out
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
        self._image = None
        self._listed = None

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
        """Why no channel of the image is proven plain FM, or None: then no synthetic image is made, and the merge
        refuses a merged codeplug that fails it"""
        if self._image is None:
            self._image = (self.settings_reason() or self.layout_reason(),)
        return self._image[0]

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
        return record_facts(self.record(n), self.tx_bands)

    def lock_reason(self, n):
        """Why CHIRP may not change channel n, or None when every fact proves it a plain FM channel (or it is an empty
        slot). The image's facts first, then the tags', then the record's (the class docstring)"""
        if not self.occupied(n):
            return None			# no channel: free_reason decides whether a new one may go there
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

    # ── the slots CHIRP gets (plan section 0.4) ──
    def free_reason(self, n):
        """Why slot n is not truly empty, or None: no record the radio reads, no tag key, no channel tag or system
        naming it as a fallback, and no zone listing it. A new channel goes only into such a slot"""
        if self.in_use(n) and not self.erased(n):
            return "a channel"
        why = self.tag_reason(n)
        if why is not None:
            return why
        if self.zones_listing(n):
            return "a slot a zone lists"
        return None

    def offer_reason(self, n):
        """Why slot n is not a row of the synthetic image, or None: a row is an analog channel every fact proves (and
        whose tones CHIRP can hold) or a truly empty slot"""
        why = self.image_reason()
        if why is not None:
            return why
        if not self.occupied(n):
            return self.free_reason(n)
        return self.lock_reason(n) or chirp_reason(self.record(n))

    def offered(self):
        """[(slot, ROW_CHANNEL or ROW_EMPTY)] of every slot the synthetic image holds, in slot order. CrucibleError
        when the image proves no slot: the settings area or the layout is not proven, or no slot qualifies"""
        why = self.image_reason()
        if why is not None:
            raise CrucibleError("no channel can be offered to CHIRP: %s" % why)
        out = [(n, ROW_CHANNEL if self.occupied(n) else ROW_EMPTY) for n in range(1, CHANNELS + 1)
               if self.offer_reason(n) is None]
        if not out:
            raise CrucibleError("no channel can be offered to CHIRP: the codeplug has no analog channel and no free slot")
        return out

    def zones_listing(self, n):
        """The zone slots in use whose stored member list (up to its first 0) holds n, in use or not"""
        if self._listed is None:
            self._listed = {}
            for slot, _name, _members in self.zones():
                base = ZONE_DATA + slot * ZONE_SIZE + 16
                for k in range(ZONE_MEMBERS):
                    m = struct.unpack_from("<H", self.data, base + 2 * k)[0]
                    if m == 0:
                        break
                    if slot not in self._listed.setdefault(m, []):
                        self._listed[m].append(slot)
        return list(self._listed.get(n, ()))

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


# ── the synthetic image (plan section 0.4) ──
#
# CHIRP never gets the codeplug. --make-img writes a synthetic image of the analog channels and the truly empty slots,
# and --merge writes CHIRP's edits back into the codeplug, into those slots only. Layout, little endian:
#
#   header (96 bytes): "CRUCSYN1", version (1), 3 zero bytes, row count (2), 2 zero bytes, SHA-256 of the codeplug the
#                      image was made from (32), the driver class name (48, ASCII, 0x00 padded)
#   row (64 bytes):    radio slot 1-1024 (2), state (1: ROW_EMPTY or ROW_CHANNEL), the slot's state when the image
#                      was made (1), 4 zero bytes, the 56-byte channel record
#
# A free slot's row holds an erased record (0xFF), not what the slot held before: a deleted channel's bytes stay out
# of the file. The merge never writes an empty row's record. Nothing else of the codeplug is in the file.

SYN_MAGIC = b"CRUCSYN1"
SYN_VERSION = 1
SYN_HEADER = 96
SYN_ROW = 64
SYN_CLASS = 48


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


def row_of_class(name):
    """The RADIOS row of a driver class name; CrucibleError when none"""
    for row in RADIOS:
        if class_name(row) == name:
            return row
    raise CrucibleError("the image names the driver %r, which is not a Crucible radio of this driver" % name)


def tx_bands(row):
    return [(lo, hi) for lo, hi, tx, _extra in row["ranges"] if tx]


class Synthetic:
    """A synthetic image: the codeplug's SHA-256, the driver class, and its rows [slot, state, orig, record]"""

    def __init__(self, sha, cls, rows):
        self.sha = bytes(sha)
        self.cls = cls
        self.rows = [[int(s), int(st), int(o), bytes(r)] for s, st, o, r in rows]

    @classmethod
    def of(cls, cp, row):
        """The synthetic image of Codeplug cp for the RADIOS row (cp made with its transmit bands)"""
        rows = [[n, st, st, cp.record(n) if st == ROW_CHANNEL else b"\xff" * CHANNEL_SIZE] for n, st in cp.offered()]
        return cls(hashlib.sha256(cp.data).digest(), class_name(row), rows)

    def pack(self):
        out = bytearray(SYN_MAGIC + bytes([SYN_VERSION, 0, 0, 0]) + struct.pack("<H", len(self.rows)) + b"\0\0")
        out += self.sha + self.cls.encode("ascii").ljust(SYN_CLASS, b"\0")
        for slot, state, orig, rec in self.rows:
            out += struct.pack("<HBB", slot, state, orig) + b"\0" * 4 + rec
        return bytes(out)

    @classmethod
    def parse(cls, data):
        """The Synthetic of data, or CrucibleError for anything that is not exactly this layout"""
        data = bytes(data)
        if len(data) < SYN_HEADER or data[:8] != SYN_MAGIC:
            raise CrucibleError("the file is not a Crucible synthetic image (make one with --make-img)")
        if data[8] != SYN_VERSION or data[9:12] != b"\0\0\0" or data[14:16] != b"\0\0":
            raise CrucibleError("the synthetic image is version %d, which this driver does not read" % data[8])
        count = struct.unpack_from("<H", data, 12)[0]
        if len(data) != SYN_HEADER + count * SYN_ROW or not 1 <= count <= CHANNELS:
            raise CrucibleError("the synthetic image's length does not match its %d rows" % count)
        name = data[48:SYN_HEADER]
        text = name.rstrip(b"\0")
        if b"\0" in text or not text or any(c < 0x21 or c > 0x7E for c in text):
            raise CrucibleError("the synthetic image names no driver class")
        rows, last = [], 0
        for k in range(count):
            at = SYN_HEADER + k * SYN_ROW
            slot, state, orig = struct.unpack_from("<HBB", data, at)
            if not last < slot <= CHANNELS or state not in (ROW_EMPTY, ROW_CHANNEL) or \
                    orig not in (ROW_EMPTY, ROW_CHANNEL) or data[at + 4:at + 8] != b"\0" * 4:
                raise CrucibleError("row %d of the synthetic image is damaged" % (k + 1))
            rows.append([slot, state, orig, data[at + 8:at + SYN_ROW]])
            last = slot
        return cls(data[16:48], text.decode("ascii"), rows)


def make_img(flat, radio):
    """(bytes of the CHIRP .img, Codeplug) for flat (a flat codeplug image) and the radio named by `radio`: the
    synthetic image of the slots CHIRP may have, then CHIRP's footer. Refuses what Codeplug.from_flat and
    Codeplug.offered refuse"""
    row = pick_row(radio)
    cp = Codeplug.from_flat(flat, tx_bands(row))
    syn = Synthetic.of(cp, row)
    meta = {"rclass": class_name(row), "vendor": VENDOR, "model": row_model(row), "variant": ""}
    payload = syn.pack()
    if MAGIC in payload:
        raise CrucibleError("a channel record holds CHIRP's footer marker, so CHIRP could not open the file")
    return payload + MAGIC + base64.b64encode(json.dumps(meta).encode()), cp


def strip_metadata(raw):
    """(data, metadata) of a file: its bytes before CHIRP's footer and the footer's JSON, {} when there is no footer.
    A file whose footer marker is not followed by exactly one footer (a JSON object in strict base64, no second
    marker) is refused"""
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


# ── encoding a channel CHIRP edited (open-firmware-cps.md 7.3.3) ──

def blank_record():
    """The Codeplug Editor's blank channel record (records.js blankChannel): name and tones 0xFF, the vendor default of
    the per-channel DMR ID bytes at 0x28, the rest 0"""
    r = bytearray(CHANNEL_SIZE)
    r[CH_NAME:CH_NAME + 16] = b"\xff" * 16
    r[CH_RX_TONE:CH_RX_TONE + 4] = b"\xff" * 4
    r[0x28] = 0x16
    return bytes(r)


FREQ_MAX = 1000000000		# 4 BCD bytes of 10 Hz units hold 0 to 999.99999 MHz


def _int(v, what):
    """v as an int when it is an integral number, else CrucibleError (a bool, a string, a float with a fraction)"""
    if isinstance(v, bool) or not isinstance(v, (int, float)) or v != v or v in (float("inf"), float("-inf")) or \
            int(v) != v:
        raise CrucibleError("%s %r is not a whole number" % (what, v))
    return int(v)


def tone_word(mode, value, polarity):
    """The tone word of a CHIRP tone (split_tone_encode): None for no tone. CrucibleError for a mode, value or polarity
    this radio and CHIRP's lists do not have: nothing is rounded or dropped"""
    if mode in ("", None):
        return None
    if mode == "Tone":
        if isinstance(value, bool) or not isinstance(value, (int, float)) or float(value) not in CHIRP_TONES:
            raise CrucibleError("CTCSS tone %r is not one this radio has" % (value,))
        return int("%04d" % int(round(float(value) * 10)), 16)
    if mode == "DTCS":
        code = _int(value, "DCS code")
        if code not in CHIRP_DCS:
            raise CrucibleError("DCS code %r is not one this radio has" % (value,))
        if polarity not in ("N", "R"):
            raise CrucibleError("DCS polarity %r is not N or R" % (polarity,))
        return 0x8000 | int("%03d" % code, 16) | (0x4000 if polarity == "R" else 0)
    raise CrucibleError("tone mode %r is not one this radio has" % (mode,))


def _spec(spec):
    """A CHIRP tone spec (mode, value, polarity) as tone_decode reads it back"""
    mode, value, polarity = spec
    if not mode:
        return ("", None, None)
    if mode == "Tone":
        return ("Tone", round(float(value), 1), None)
    return ("DTCS", int(value), polarity)


def encode_fm(old, name, rx_hz, tx_hz, wide, rx_only, skip, power, tx_tone, rx_tone):
    """The record of an analog channel: old (a record that decodes, else the blank record) with the fields CHIRP owns
    set, each written only when its value changed, so a field that did not change keeps its bytes. tx_tone and rx_tone
    are tone words or None. Every other byte of old is kept. Every value is checked before anything is encoded:
    CrucibleError for one outside its range or of the wrong type, never a value made to fit. The caller checks the
    record with the whitelist's record facts too"""
    if not isinstance(name, str) or not 1 <= len(name) <= 16 or any(not 0x20 <= ord(c) <= 0x7E for c in name):
        raise CrucibleError("a name of 1 to 16 printable ASCII characters, not %r" % (name,))
    freqs = []
    for what, hz in (("receive", rx_hz), ("transmit", tx_hz)):
        hz = _int(hz, "the %s frequency" % what)
        if not 0 < hz < FREQ_MAX:
            raise CrucibleError("a %s frequency of %d Hz is outside 0-1000 MHz, which the record holds" % (what, hz))
        if hz % 10:
            raise CrucibleError("%d Hz is not a multiple of 10 Hz, which the radio stores" % hz)
        freqs.append(hz)
    for what, flag in (("wide", wide), ("receive only", rx_only), ("skip", skip)):
        if not isinstance(flag, bool):
            raise CrucibleError("%s must be True or False, not %r" % (what, flag))
    if type(power) is not int or not 0 <= power <= POWER_MAX:
        raise CrucibleError("power byte %r is not 0-%d" % (power, POWER_MAX))
    for word in (tx_tone, rx_tone):
        if word is not None and (type(word) is not int or not tone_exact(word) or word in (0, 0xFFFF)):
            raise CrucibleError("tone word %r is not one the spec defines" % (word,))
    if old is not None and (not isinstance(old, (bytes, bytearray)) or len(old) != CHANNEL_SIZE):
        raise CrucibleError("a record of %d bytes, not %d" % (len(old), CHANNEL_SIZE))
    r = bytearray(old if old is not None and freq_decode(old[CH_RX:CH_RX + 4]) is not None else blank_record())
    if latin_name(r[CH_NAME:CH_NAME + 16])[0] != name:
        r[CH_NAME:CH_NAME + 16] = name.encode("ascii").ljust(16, b"\xff")
    for at, hz in zip((CH_RX, CH_TX), freqs):
        if freq_decode(r[at:at + 4]) != hz:
            r[at:at + 4] = bcd_digits(hz // 10)
    r[CH_MODE] = MODE_FM
    r[CH_POWER] = power
    for at, word in ((CH_TX_TONE, tx_tone), (CH_RX_TONE, rx_tone)):
        want = tone_decode(word) if word is not None else ("", None, None)
        if tone_decode(struct.unpack_from("<H", r, at)[0]) != want:
            struct.pack_into("<H", r, at, 0xFFFF if word is None else word)
    f4 = r[CH_FLAG4] & ~(FLAG4_25K | FLAG4_RX_ONLY | FLAG4_ALL_SKIP)
    r[CH_FLAG4] = f4 | (FLAG4_25K if wide else 0) | (FLAG4_RX_ONLY if rx_only else 0) | (FLAG4_ALL_SKIP if skip else 0)
    return bytes(r)


# ── power (plan section 0.4) ──

_WATTS = re.compile(r"(?<![0-9.])([0-9]+(?:\.[0-9]+)?)\s*(mW|W)(?![A-Za-z])")


def _watts(label):
    """The watts a power label states ("2.5W", "500mW", "T (10W)"), else None ("L", "H", "-L"): a label that states no
    watts, or two different values, has none"""
    found = {float(v) / (1000.0 if unit == "mW" else 1.0) for v, unit in _WATTS.findall(label)}
    return found.pop() if len(found) == 1 else None


def level_byte(level, count, power_bytes=None):
    """The byte a channel at power level `level` (0-based) gets on a radio with count levels: the firmware's
    board_power_byte (hal/board.h), as the editor's power.js powerByte"""
    if power_bytes and level < len(power_bytes):
        return power_bytes[level]
    if count < 2:
        return level + 1
    if count >= 7:
        return level + 1 + (9 - count if count < 9 else 0)
    return (level * 9 + (count - 1) // 2) // (count - 1) + 1


def editor_watts(byte):
    """The watts the Codeplug Editor's CHIRP CSV writes for a power byte (chirp.js watts): 1-3 low, 4-6 mid (and 0, the
    radio's setting), 7-10 high"""
    if 1 <= byte <= 3:
        return 1.0 if byte == 1 else 2.0
    return 10.0 if byte >= 7 else 5.0


# The extra CHIRP power level of byte 0, the radio's own power (its default TX power setting). CHIRP tells levels apart,
# and maps them from another radio, by watts alone. 0.1 W is below every radio's lowest level and is what a CSV writes
# for it ("0.1W"), so the choice survives a copy and a CSV round trip. A wattage near or above a radio's lowest level maps
# to a real level; one under about two thirds of the lowest level maps to "Radio"
RADIO_POWER_LABEL = "Radio"
RADIO_POWER_WATTS = 0.1


def level_watts(row):
    """The watts of each of the row's base power levels: the label's own, else the editor's for the level's byte, each
    at least 0.01 W above the one below, so no two levels are equal"""
    count, out = len(row["power"]), []
    for level, label in enumerate(row["power"]):
        w = _watts(label)
        if w is None:
            w = editor_watts(level_byte(level, count, row.get("power_bytes")))
        if out and w <= out[-1]:
            w = round(out[-1] + 0.01, 2)
        out.append(w)
    return out


def band_label(row, level, hz):
    """The label the radio shows for a level at a transmit frequency: a band's own, else the base one"""
    for lo, hi, names in row.get("power_bands") or ():
        if lo <= hz <= hi:
            return names[level]
    return row["power"][level]


# ── the merge (plan section 0.4) ──

def merge(flat, syn_data):
    """(merged bytes, report lines) of CHIRP's edits in synthetic image syn_data written into flat, the codeplug it was
    made from. Refuses (CrucibleError) when flat is not that codeplug, the image's slots are not the ones flat offers,
    a written record fails the whitelist, the merged codeplug is no longer proven, or any bit differs outside the
    changed slots' records and in-use bits"""
    syn = Synthetic.parse(syn_data)
    row = row_of_class(syn.cls)
    flat = bytes(flat)
    if hashlib.sha256(flat).digest() != syn.sha:
        raise CrucibleError("the codeplug is not the one the synthetic image was made from (its SHA-256 differs); "
                            "make a new image from this codeplug and edit that")
    cp = Codeplug.from_flat(flat, tx_bands(row))
    offered = cp.offered()
    if [(s, o) for s, _st, o, _r in syn.rows] != offered:
        raise CrucibleError("the synthetic image's slots are not the ones this codeplug offers; it was changed outside "
                            "CHIRP")
    out = bytearray(flat)
    allowed = bytearray(len(out))		# per byte, the bits the merge may change
    report, written = [], []
    for slot, state, orig, rec in syn.rows:
        bitmap, bit, at = Codeplug.channel_at(slot)
        byte, mask = bitmap + bit // 8, 1 << (bit % 8)
        was_channel = orig == ROW_CHANNEL
        if state == ROW_EMPTY:
            if was_channel:
                out[byte] &= ~mask
                allowed[byte] |= mask
                zones = [name for z, name, _m in cp.zones() if z in cp.zones_listing(slot)]
                report.append("slot %d: deleted %s%s" % (slot, cp.channel(slot).name.rstrip(),
                              " (still listed in zone %s; the radio skips it)" % ", ".join(zones) if zones else ""))
            continue
        if was_channel and rec == cp.record(slot):
            continue
        out[at:at + CHANNEL_SIZE] = rec
        allowed[at:at + CHANNEL_SIZE] = b"\xff" * CHANNEL_SIZE
        out[byte] |= mask
        allowed[byte] |= mask
        written.append(slot)
        report.append("slot %d: %s %s" % (slot, "changed" if was_channel else "added",
                                            name_decode(rec[CH_NAME:CH_NAME + 16]).rstrip()))
    merged = Codeplug.from_flat(bytes(out), tx_bands(row))
    why = merged.image_reason()
    if why is not None:
        raise CrucibleError("the merged codeplug is no longer proven: %s" % why)
    for slot in written:
        why = merged.lock_reason(slot) or merged.tag_reason(slot)
        if why is not None or not merged.occupied(slot):
            raise CrucibleError("slot %d: the record CHIRP wrote is not a plain analog channel (%s)" % (
                slot, why or "not in use"))
    check_untouched(flat, out, allowed)
    return bytes(out), report


def check_untouched(before, after, allowed):
    """CrucibleError unless after differs from before only in the bits `allowed` sets (one mask byte per byte): the
    merge's last check, over the whole file"""
    if len(before) != len(after) or len(allowed) != len(before):
        raise CrucibleError("the merged codeplug is %d bytes, not %d" % (len(after), len(before)))
    for i in range(len(before)):
        if (before[i] ^ after[i]) & ~allowed[i] & 0xFF:
            raise CrucibleError("the merge changed byte %#x outside the edited slots; nothing was written" % i)


# ── files ──

# Windows' rename never replaces a file (MoveFileEx without MOVEFILE_REPLACE_EXISTING); a POSIX rename does
_RENAME_NO_REPLACE = os.name == "nt"


def _staged(path, chunks):
    """A new file beside path holding chunks, written in full and synced: its name"""
    directory = os.path.dirname(os.path.abspath(path))
    umask = os.umask(0)
    os.umask(umask)
    fd, tmp = tempfile.mkstemp(prefix="." + os.path.basename(path) + ".", suffix=".part", dir=directory)
    try:
        if hasattr(os, "fchmod"):
            os.fchmod(fd, 0o666 & ~umask)
        for chunk in chunks:
            view = memoryview(chunk)
            while view:
                done = os.write(fd, view)
                if done <= 0:
                    raise OSError(errno.EIO, "write returned %d" % done)
                view = view[done:]
        os.fsync(fd)
    except BaseException:
        os.close(fd)
        os.unlink(tmp)
        raise
    os.close(fd)
    if not hasattr(os, "fchmod"):
        os.chmod(tmp, 0o666 & ~umask)
    return tmp


def write_file(path, chunks, keep_out=()):
    """Write chunks to a new file at path, all or nothing, and never over a file that is there (the input in keep_out,
    or anything else). The data goes to a new file beside path, then gets the name in one step that fails when the
    name is taken: a hard link on POSIX, a rename on Windows. A file system that has neither is refused"""
    path = os.fspath(path)
    for other in keep_out:
        try:
            if os.path.samefile(path, other):
                raise CrucibleError("the output is the input file; name another file")
        except FileNotFoundError:
            pass
    if os.path.lexists(path):
        raise CrucibleError(_TAKEN % path)
    tmp = _staged(path, chunks)
    try:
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


def save_synthetic(path, chunks):
    """Write a synthetic image to path: a new file, or in place of a file that is itself a synthetic image (CHIRP's
    File > Save). Any other file there (a codeplug, a CSV file) is refused and left as it is"""
    path = os.fspath(path)
    if not path.lower().endswith(".img"):
        raise CrucibleError("save the image under a name ending in .img")
    if not os.path.lexists(path):
        return write_file(path, chunks)
    if os.path.islink(path) or not os.path.isfile(path):
        raise CrucibleError("%s is not a synthetic image file; name a new file" % path)
    with open(path, "rb") as f:
        head = f.read(len(SYN_MAGIC))
    if head != SYN_MAGIC:
        raise CrucibleError("%s is not a synthetic image (it could be a codeplug); this driver replaces only its own "
                            "image files, so name a new file" % path)
    tmp = _staged(path, chunks)
    try:
        os.replace(tmp, path)
    except BaseException:
        os.unlink(tmp)
        raise


_TAKEN = "%s exists; name a new file (this command never writes over a file)"
_NO_LINK_ERRNOS = {getattr(errno, n) for n in ("EPERM", "ENOTSUP", "EOPNOTSUPP", "EXDEV", "EMLINK", "ENOSYS", "EINVAL")
                   if hasattr(errno, n)}


def summary(cp, syn):
    """One short text of what a synthetic image holds, for the importer to print"""
    chans = sum(1 for _s, st, _o, _r in syn.rows if st == ROW_CHANNEL)
    left = sum(1 for k in range(1, CHANNELS + 1) if cp.occupied(k)) - chans
    return "%d analog channels and %d free slots for CHIRP; %d other channels left out (the Codeplug Editor shows them)" % (
        chans, len(syn.rows) - chans, left)


# ── CHIRP ──

if HAVE_CHIRP:
    class CrucibleRadio(chirp_common.FileBackedRadio, chirp_common.ExperimentalRadio):
        """A radio running Crucible firmware, on a synthetic image (plan section 0.4). One subclass per radio, made
        from RADIOS.

        A FileBackedRadio and not a CloneModeRadio: CHIRP's Download and Upload lists offer clone-mode and live radios,
        so this class is never offered there and nothing here opens a serial port. A radio is opened from a synthetic
        image file (File > Open, made by this module's --make-img). Its rows are the analog channels and free slots
        only; digital channels are not in the file"""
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
            self._syn = None
            if source is None:
                return			# Developer > Reload Driver: CHIRP sets _mmap, then calls process_mmap
            if isinstance(source, str):
                self.load_mmap(source)
            elif isinstance(source, memmap.MemoryMapBytes):
                self._mmap = source
            else:
                raise errors.RadioError("the Crucible driver opens synthetic image files only, never a serial port")

        @classmethod
        def _driver(cls):
            """The class this module registered for the radio. CHIRP may open an image as a subclass of it: before
            2026-12-17 File > Open returned a DynamicRadioAlias with the footer's vendor, model and variant, so nothing
            here reads this object's own class name or those three"""
            return next(c for c in cls.__mro__ if c.__dict__.get("_row") is not None)

        @property
        def _mmap(self):
            return memmap.MemoryMapBytes(self._syn.pack()) if self._syn is not None else None

        @_mmap.setter
        def _mmap(self, value):
            if value is None:
                self._syn = None
                return
            try:
                syn = Synthetic.parse(value.get_packed() if hasattr(value, "get_packed") else bytes(value))
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            name = self._driver().__name__
            if syn.cls != name:
                raise errors.RadioError("the image is for %s, not %s" % (syn.cls, name))
            self._syn = syn

        @classmethod
        def get_prompts(cls):
            rp = chirp_common.RadioPrompts()
            rp.experimental = ("This driver is Crucible's, not CHIRP's. It shows the radio's analog channels and free "
                               "slots only; DMR, P25, NXDN, YSF, M17 and trunked channels are not in this file, and the "
                               "Codeplug Editor shows them. Row numbers are not the radio's channel numbers: the "
                               "Comment names each row's slot. Write your changes back with crucible_chirp.py --merge. "
                               "Report problems at %s, never to CHIRP." % ISSUES)
            return rp

        @classmethod
        def match_model(cls, filedata, filename):
            return False		# opened by the image's footer, never by guessing

        def get_memsize(self):
            return len(self._syn.pack())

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
            try:
                with open(filename, "rb") as f:
                    data, meta = strip_metadata(f.read())
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            self._mmap = data
            self._metadata = meta

        def process_mmap(self):
            if self._syn is None:
                raise errors.RadioError("no image is loaded")

        def save(self, filename):
            self.save_mmap(filename)

        def save_mmap(self, filename):
            meta = {k: v for k, v in self._metadata.items() if k in ("chirp_version", "mem_extra")}
            driver = self._driver()
            meta.update({"rclass": driver.__name__, "vendor": driver.VENDOR, "model": driver.MODEL,
                         "variant": driver.VARIANT})
            payload = self._syn.pack()
            try:
                if MAGIC in payload:
                    raise CrucibleError("a row holds CHIRP's footer marker, so the saved file could not be opened; "
                                        "the file was not written")
                save_synthetic(filename, [payload, MAGIC, base64.b64encode(json.dumps(meta).encode())])
            except CrucibleError as e:
                raise errors.RadioError(str(e))
            except (IOError, OSError) as e:
                raise errors.RadioError("File Access Error: %s" % e)

        # ── power ──
        def _levels(self):
            """The base power labels, each a PowerLevel with the watts of level_watts, then "Radio" for byte 0. Radio
            is last, so that CHIRP's first choice for a row without a power stays the lowest level"""
            return [chirp_common.PowerLevel(label, watts=w) for label, w in zip(self._row["power"], level_watts(self._row))] + \
                [chirp_common.PowerLevel(RADIO_POWER_LABEL, watts=RADIO_POWER_WATTS)]

        def _level_of(self, power):
            """The index in _levels of a PowerLevel: one of ours by its label and watts, "Radio" also by its watts alone
            (as a CSV writes it), else the real level closest by watts"""
            levels = self._levels()
            for k, lv in enumerate(levels):
                if str(lv) == str(power) and float(lv) == float(power):
                    return k
            if float(power) == float(levels[-1]):
                return len(levels) - 1
            deltas = [abs(chirp_common.dBm_to_watts(float(power)) - chirp_common.dBm_to_watts(float(lv))) for lv in levels[:-1]]
            return deltas.index(min(deltas))

        def _byte_level(self, byte):
            """The index in _levels a power byte reads as; byte 0 (the radio's own power) as "Radio", after the real
            levels"""
            count = len(self._row["power"])
            if byte == 0:
                return count
            return min(power_level(byte, count, self._row.get("power_bytes")), count - 1)

        def get_features(self):
            rf = chirp_common.RadioFeatures()
            rf.memory_bounds = (1, len(self._syn.rows) if self._syn is not None else 1)
            rf.has_bank = False
            rf.has_ctone = True
            rf.has_cross = True
            rf.has_rx_dtcs = True
            rf.has_dtcs_polarity = True
            rf.has_tuning_step = False
            rf.has_settings = False
            rf.has_comment = True		# the row's radio slot
            rf.can_odd_split = True
            rf.valid_modes = ["FM", "NFM"]
            rf.valid_tmodes = ["", "Tone", "TSQL", "DTCS", "Cross"]
            rf.valid_cross_modes = ["Tone->Tone", "Tone->DTCS", "DTCS->Tone", "->Tone", "->DTCS", "DTCS->",
                                    "DTCS->DTCS", "Tone->"]
            rf.valid_duplexes = ["", "+", "-", "split", "off"]
            rf.valid_skips = ["", "S"]
            rf.valid_power_levels = self._levels()
            rf.valid_name_length = 16
            rf.valid_characters = chirp_common.CHARSET_ASCII
            rf.valid_tones = CHIRP_TONES
            rf.valid_dtcs_codes = CHIRP_DCS
            rf.valid_bands = self._bands()
            rf.valid_tuning_steps = [2.5, 5.0, 6.25, 10.0, 12.5, 20.0, 25.0, 50.0, 100.0]
            rf.has_nostep_tuning = True		# the record holds any 10 Hz step; _encode checks it
            return rf

        def _bands(self):
            """The radio's transmit bands without the listen bands: where an analog channel may be"""
            out = []
            for lo, hi in tx_bands(self._row):
                for llo, lhi in LISTEN_BANDS:
                    if llo <= lo < lhi:
                        lo = lhi
                    if llo < hi <= lhi:
                        hi = llo
                if lo < hi:
                    out.append((lo, hi + 1))	# CHIRP's bands are half open; the record facts take hi itself
            return out

        def _row_at(self, number):
            if self._syn is None or not 1 <= number <= len(self._syn.rows):
                raise errors.InvalidMemoryLocation("row %s is not one of this image's 1-%d" % (
                    number, len(self._syn.rows) if self._syn else 0))
            return self._syn.rows[number - 1]

        def get_raw_memory(self, number):
            return repr(self._row_at(number)[3])

        def get_memory(self, number):
            slot, state, _orig, rec = self._row_at(number)
            m = chirp_common.Memory(number)
            if state == ROW_EMPTY:
                m.empty = True
                return m
            ch = Channel(slot, rec)
            m.name = ch.name.rstrip()
            m.freq = ch.rx_hz
            if ch.rx_only:
                m.duplex, m.offset = "off", 0
            elif ch.tx_hz == ch.rx_hz:
                m.duplex, m.offset = "", 0
            elif abs(ch.tx_hz - ch.rx_hz) < 100000000:		# as the editor's CHIRP CSV (chirp.js exportChirp)
                m.duplex = "+" if ch.tx_hz > ch.rx_hz else "-"
                m.offset = abs(ch.tx_hz - ch.rx_hz)
            else:
                m.duplex, m.offset = "split", ch.tx_hz
            chirp_common.split_tone_decode(m, ch.tx_tone, ch.rx_tone)
            m.mode = "FM" if ch.wide else "NFM"
            m.skip = "S" if ch.skip else ""
            level = self._byte_level(ch.power)
            m.power = self._levels()[level]
            m.comment = "Slot %d" % slot
            # "Radio" has no band label, and a receive-only channel no TX power
            if level < len(self._row["power"]) and not ch.rx_only:
                shown = band_label(self._row, level, ch.tx_hz)
                if shown != self._row["power"][level]:
                    m.comment += ", power %s here" % shown
            return m

        _TMODES = ("", "Tone", "TSQL", "DTCS", "Cross")
        _CROSS = ("Tone->Tone", "Tone->DTCS", "DTCS->Tone", "->Tone", "->DTCS", "DTCS->", "DTCS->DTCS", "Tone->")
        _POLARITIES = ("NN", "NR", "RN", "RR")

        def _encode(self, mem):
            """(row, record) of mem written into its row: an analog FM record that passes the whitelist's record facts,
            or CrucibleError. Every field the record takes is checked against what this radio has before anything is
            encoded, and a value it does not have is refused, never rounded, dropped or made to fit: CHIRP's command line
            calls set_memory without validate_memory"""
            r = self._row_at(_int(mem.number, "the row number"))
            slot, state, _orig, rec = r
            old = rec if state == ROW_CHANNEL else None
            if mem.mode not in ("FM", "NFM"):
                raise CrucibleError("this radio's CHIRP rows are FM or NFM only, not %r" % (mem.mode,))
            if mem.tmode not in self._TMODES:
                raise CrucibleError("tone mode %r is not one this radio has" % (mem.tmode,))
            if mem.tmode == "Cross" and mem.cross_mode not in self._CROSS:
                raise CrucibleError("cross mode %r is not one this radio has" % (mem.cross_mode,))
            if mem.dtcs_polarity not in self._POLARITIES:
                raise CrucibleError("DCS polarity %r is not one this radio has" % (mem.dtcs_polarity,))
            if mem.skip not in ("", "S"):
                raise CrucibleError("skip %r is not one this radio has (none or S)" % (mem.skip,))
            rx = _int(mem.freq, "the frequency")
            if mem.duplex == "off":
                oc = Channel(slot, old) if old is not None else None
                tx = oc.tx_hz if oc is not None and oc.rx_only and oc.rx_hz == rx else rx
            elif mem.duplex == "split":
                tx = _int(mem.offset, "the transmit frequency")
            elif mem.duplex in ("+", "-"):
                offset = _int(mem.offset, "the offset")
                if offset <= 0:
                    raise CrucibleError("an offset of %d Hz with duplex %s" % (offset, mem.duplex))
                tx = rx + offset if mem.duplex == "+" else rx - offset
            elif mem.duplex == "":
                tx = rx
            else:
                raise CrucibleError("duplex %r is not one this radio has" % (mem.duplex,))
            if not isinstance(mem.name, str):
                raise CrucibleError("the name %r is not text" % (mem.name,))
            name = mem.name.rstrip()
            if not name and 0 < rx < FREQ_MAX:
                name = ("%.4f" % (rx / 1e6))[:16]	# the whitelist needs a name
            count = len(self._row["power"])
            if mem.power is None:
                byte = old[CH_POWER] if old is not None else \
                    level_byte(self._row.get("power_default") or 0, count, self._row.get("power_bytes"))
            else:
                try:
                    dbm = float(mem.power)
                except (TypeError, ValueError):
                    raise CrucibleError("power %r is not a power level" % (mem.power,))
                if dbm != dbm or dbm in (float("inf"), float("-inf")):
                    raise CrucibleError("power %r is not a power level" % (mem.power,))
                level = self._level_of(mem.power)
                if old is not None and old[CH_POWER] <= POWER_MAX and self._byte_level(old[CH_POWER]) == level:
                    byte = old[CH_POWER]		# a byte that reads as the chosen level stays as it is
                elif level == count:
                    byte = 0				# "Radio"
                else:
                    byte = level_byte(level, count, self._row.get("power_bytes"))
            txspec, rxspec = chirp_common.split_tone_encode(mem)
            new = encode_fm(old, name, rx, tx, mem.mode == "FM", mem.duplex == "off", mem.skip == "S", byte,
                            tone_word(*txspec), tone_word(*rxspec))
            why = record_facts(new, tx_bands(self._row)) or chirp_reason(new)
            if why is not None:
                raise CrucibleError("row %d cannot hold this channel: %s" % (mem.number, why))
            # the record must read back as exactly what was asked: no value was changed on the way
            back = Channel(slot, new)
            if (back.rx_hz, back.tx_hz, back.wide, back.rx_only, back.skip) != (rx, tx, mem.mode == "FM",
                                                                               mem.duplex == "off", mem.skip == "S") or \
                    back.name != name or (back.tx_tone, back.rx_tone) != (_spec(txspec), _spec(rxspec)):
                raise CrucibleError("row %d: the record does not read back as the channel asked for" % mem.number)
            return r, new

        def validate_memory(self, mem):
            if mem.empty is True:
                return []			# an empty row: set_memory deletes it, nothing to check
            if mem.empty is not False:
                return [chirp_common.ValidationError("empty %r is not True or False" % (mem.empty,))]
            try:
                msgs = super().validate_memory(mem)
            except (ValueError, TypeError, AttributeError) as e:	# CHIRP's checks assume CHIRP's types
                msgs = [chirp_common.ValidationError("a field CHIRP cannot check: %s" % e)]
            try:
                self._encode(mem)
            except (CrucibleError, ValueError, TypeError, AttributeError, errors.InvalidMemoryLocation) as e:
                msgs.append(chirp_common.ValidationError(str(e)))
            return msgs

        def set_memory(self, mem):
            if mem.empty is True:
                return self.erase_memory(mem.number)
            if mem.empty is not False:
                raise errors.RadioError("empty %r is not True or False" % (mem.empty,))
            try:
                r, new = self._encode(mem)
            except (CrucibleError, ValueError, TypeError, AttributeError, OverflowError) as e:
                raise errors.RadioError(str(e))
            r[1], r[3] = ROW_CHANNEL, new

        def erase_memory(self, number):
            self._row_at(number)[1] = ROW_EMPTY		# the merge writes no empty row; one over a channel deletes it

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
        if len(args) != 4 or args[0] != "--radio":
            print(USAGE)
            return 2
        radio, src, dst = args[1:]
        if not dst.lower().endswith(".img") or len(os.path.basename(dst)) <= 4:
            print("crucible_chirp: the output must be a new .img file: %s" % dst)
            return 2
        try:
            with open(src, "rb") as f:
                img, cp = make_img(f.read(), radio)
            write_file(dst, [img], keep_out=(src,))
        except (CrucibleError, OSError) as e:
            print("crucible_chirp: %s" % e)
            return 1
        print("crucible_chirp: wrote %s: %s" % (dst, summary(cp, Synthetic.parse(strip_metadata(img)[0]))))
        return 0
    if argv[:1] == ["--merge"]:
        args = argv[1:]
        if len(args) != 3:
            print(USAGE)
            return 2
        src, edited, dst = args
        try:
            with open(src, "rb") as f:
                flat = f.read()
            with open(edited, "rb") as f:
                data, _meta = strip_metadata(f.read())
            merged, report = merge(flat, data)
            write_file(dst, [merged], keep_out=(src, edited))
        except (CrucibleError, OSError) as e:
            print("crucible_chirp: %s; nothing was written" % e)
            return 1
        for line in report:
            print("crucible_chirp: %s" % line)
        print("crucible_chirp: wrote %s: %d %s" % (dst, len(report), "change" if len(report) == 1 else "changes"))
        return 0
    print(USAGE)
    return 2


USAGE = """usage: crucible_chirp.py --make-img --radio <board id or model> FULL.bin EDIT.img
       crucible_chirp.py --merge FULL.bin EDIT.img OUT.bin
       crucible_chirp.py --self-test

--make-img writes a synthetic image for CHIRP (File > Open, with this module loaded): the analog channels and free
slots of the flat codeplug FULL.bin, and nothing else. It refuses a codeplug whose settings area or layout it cannot
prove, since a digital channel's tag could be missing.

--merge writes the changes CHIRP saved in EDIT.img into a copy of FULL.bin, at each row's radio slot, and checks that
no other byte changed. FULL.bin must be the file EDIT.img was made from.

Each output must be a new file: an existing file is never written over. It is written in full beside its name before
it gets the name, so a failed run leaves no file. FULL.bin is never written."""

if __name__ == "__main__":
    import sys
    sys.exit(main(sys.argv[1:]))
