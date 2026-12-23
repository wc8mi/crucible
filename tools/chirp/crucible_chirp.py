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

Image file: the flat codeplug image `tools/cps_client.py read` stores (file offset = image address, open-firmware-cps.md
7.1; the Codeplug Editor's `.bin`), or a CHIRP `.img` of this driver (the same bytes the driver keeps: the EEPROM image,
then the flash codeplug).
"""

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
     'power_default': 1,
     'ranges': [[136000000, 174000000, True, False], [400000000, 480000000, True, False]]},
    {'board': 'mduv380',
     'board_name': 'MD-UV380',
     'model_name': 'TYT MD-UV380 5 W',
     'base': 0,
     'link': 'usb',
     'power': ['250mW', '500mW', '750mW', '1W', '2W', '3W', '4W', '5W'],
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
         4: ("NXDN conventional", "NXDN"), 5: ("DMR AES-256", "DMR"), 7: ("M17 voice", "DIG"), 9: ("D-STAR DV", "DIG"),
         103: ("YSF (C4FM)", "DN")}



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
    v = bcd_decode(b)
    return None if v is None else v * 10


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


def power_from_byte(n, count):
    """The power level of channel byte 0x19 n (not 0) on a radio with count levels (as the firmware reads it)"""
    step = n - 1
    if count == 0 or count >= 9:
        return min(step, count - 1) if count else step
    return (min(step, 9) * (count - 1) + 4) // 9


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
    """The driver's memory (MEMSIZE bytes), read only"""

    def __init__(self, data):
        if len(data) != MEMSIZE:
            raise CrucibleError("image of %d bytes, not %d" % (len(data), MEMSIZE))
        self.data = bytes(data)

    @classmethod
    def from_flat(cls, flat):
        """The Codeplug of a flat image (file offset = image address, as cps_client.py read stores it)"""
        flat = bytes(flat)
        if len(flat) < FLASH_END:
            raise CrucibleError("image of %d bytes: a flat codeplug image has at least %d" % (len(flat), FLASH_END))
        return cls(flat[:EEPROM_SIZE] + flat[FLASH_START:FLASH_END])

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

    def channel(self, n):
        """The Channel at n, or None when its in-use bit is clear"""
        if not self.in_use(n):
            return None
        _, _, at = self.channel_at(n)
        return Channel(n, self.data[at:at + CHANNEL_SIZE])

    def record(self, n):
        _, _, at = self.channel_at(n)
        return bytes(self.data[at:at + CHANNEL_SIZE])

    # ── the settings area and the tags ──
    def area(self):
        return bytes(self.data[AREA[0]:AREA[1]])

    def area_state(self):
        return area_state(self.area())

    def tag(self, n):
        """The Tag stored for channel n, live or stale, or None"""
        key = TAG_KEY + n - 1
        for k, v in area_entries(self.area()):
            if k == key:
                return Tag(v)
        return None

    def foreign(self):
        """True when the image does not look like an open-firmware codeplug of ours: the zone layout byte, if any zone
        is in use, must be 80-channel, and the zone bitmap's unused bits must be clear"""
        return not self.zone_layout_80()

    # ── classification (plan section 5) ──
    def lock_reason(self, n):
        """Why CHIRP may not change channel n, or None when it is a plain FM channel it may edit.

        1. The channel is in use and its mode byte is FM (0).
        2. No tag exists at its key, live or stale.
        3. The settings area reads as valid or empty. A newer, bad or unreadable area hides the tags, so it locks
           every channel.
        4. The layout is an open-firmware one we understand.
        5. A mode byte other than 0 and 1 is locked.
        """
        if not self.in_use(n):
            return None			# an empty slot: nothing to lock (phase 2 decides whether it may be filled)
        state = self.area_state()
        if state in ("newer", "bad"):
            return "the codeplug's settings area is %s: whether this is a digital channel is unknown" % (
                "a newer version than this driver knows" if state == "newer" else "unreadable")
        if self.foreign():
            return "the codeplug is not in the layout this driver understands"
        ch = self.channel(n)
        t = self.tag(n)
        if t is not None:
            return self.tag_text(t)
        if ch.mode == MODE_DMR:
            return "a DMR channel"
        if ch.mode != MODE_FM:
            return "a channel of mode %d, which this driver does not know" % ch.mode
        if not ch.valid:
            return "a channel whose frequency this driver cannot read"
        return None

    @staticmethod
    def tag_text(t):
        if t.other_editor():
            return "another editor's channel (kind %d)" % t.kind
        if t.kind in KINDS:
            return KINDS[t.kind][0]
        return "a channel of kind %d" % t.kind

    def locked(self, n):
        return self.lock_reason(n) is not None

    def image_reason(self):
        """Why the whole image is read only, or None. Phase 1 never writes; this is what phase 2 will check."""
        state = self.area_state()
        if state in ("newer", "bad"):
            return "the codeplug's settings area is %s" % ("newer than this driver" if state == "newer" else "unreadable")
        if self.foreign():
            return "the codeplug is not in the layout this driver understands"
        return None

    def kind_mode(self, n):
        """The CHIRP mode a locked channel shows: DMR for a DMR record and for every tagged kind. Always DMR in phase 1
        (the plan's section 5: locked channels are shown as immutable DMR)"""
        return "DMR"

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

if HAVE_CHIRP:
    class CrucibleRadio(chirp_common.CloneModeRadio, chirp_common.ExperimentalRadio):
        """A radio running Crucible firmware, read only (phase 1). One subclass per radio, made from RADIOS"""
        VENDOR = "Crucible"
        MODEL = "Radio"
        BAUD_RATE = 115200
        _memsize = MEMSIZE
        _row = None

        @classmethod
        def get_prompts(cls):
            rp = chirp_common.RadioPrompts()
            rp.experimental = ("This driver is Crucible's, not CHIRP's, and it is read only: it opens a codeplug image "
                               "file and changes nothing. DMR, P25, NXDN, YSF, M17 and trunked channels are shown "
                               "and can never be changed here. Report problems at %s, never to CHIRP." % ISSUES)
            return rp

        @classmethod
        def match_model(cls, filedata, filename):
            return False		# opened by name through the image's metadata, never by guessing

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

        def process_mmap(self):
            data = self._mmap.get_packed()
            try:
                self._cp = Codeplug(data) if len(data) == MEMSIZE else Codeplug.from_flat(data)
            except CrucibleError as e:
                raise errors.RadioError(str(e))

        def sync_in(self):
            raise errors.RadioError(READ_ONLY)

        def sync_out(self):
            raise errors.RadioError(READ_ONLY)

        def get_raw_memory(self, number):
            return repr(self._cp.record(number))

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
            m.mode = "FM" if ch.wide else "NFM"
            levels = self._levels()
            if ch.power == 0:
                m.power = levels[0]
            else:
                m.power = levels[1 + min(power_from_byte(ch.power, len(self._row["power"])),
                                         len(self._row["power"]) - 1)]
            m.skip = "S" if ch.skip else ""
            reason = self._cp.lock_reason(number)
            if reason is not None:
                # A locked channel: shown as DMR with every field fixed (plan section 5, rule 1)
                m.mode = "DMR"
                m.extra = RadioSettingGroup("extra", "Extra")
                s = RadioSetting("crucible_mode", "Crucible mode", RadioSettingValueString(0, 80, reason,
                                                                                            autopad=False))
                s.value.set_mutable(False)
                m.extra.append(s)
                m.immutable = list(LOCKED_FIELDS)
            return m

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
        names = [r["model_name"] for r in RADIOS]
        for row in RADIOS:
            # two images of one radio (the AT32 and GD32 boards) share a model name: the board name tells them apart
            model = row["model_name"] if names.count(row["model_name"]) == 1 else "%s (%s)" % (
                row["model_name"], row["board_name"])
            name = "Crucible" + "".join(c for c in model if c.isalnum())
            cls = type(name, (CrucibleRadio,), {"MODEL": model, "_row": row})
            globals()[name] = directory.register(cls)

    _register()

# The Memory fields a locked channel fixes
LOCKED_FIELDS = ("empty", "name", "freq", "duplex", "offset", "mode", "tmode", "rtone", "ctone", "dtcs", "rx_dtcs",
                 "dtcs_polarity", "cross_mode", "power", "skip", "tuning_step", "comment")


def self_test():
    """The name check vectors of channel-modes.md 2.2 and the settings area of an erased image"""
    vectors = {b"": 0x706C, b"A": 0x18A9, b"T3 Ops": 0x1687, b"Sixteen chars!!!": 0xCDD2}
    ok = all(name_check(n.ljust(16, b"\xff")) == v for n, v in vectors.items())
    ok = ok and Codeplug(b"\xff" * MEMSIZE).area_state() == "empty"
    print("crucible_chirp self-test: %s" % ("ok" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    import sys
    sys.exit(self_test() if sys.argv[1:] == ["--self-test"] else (print(__doc__) or 2))
