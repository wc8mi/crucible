# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Save the radio's power calibration slots to a file and load them back (crucible-calibration/1).

docs/spec/ui.md 2.8 and docs/spec/debuglink.md 3.31: the radio calibrates itself, and backup and restore are a
computer's job. The debug link's slot operations want the radio tuned to the slot's frequency, so this tunes the VFO
there (FM, simplex, no tone) and puts it back afterwards, its transmit frequency too. Nothing here transmits.

Used by `rfoundry_debug.py patune slots`, which passes itself in as `dbg`: the command numbers and the error type are
its own.
"""
import datetime
import json
import struct
import time

FORMAT = "crucible-calibration/1"
# A file and a radio hold 3 slots, or 4 on a radio with the calibration menu's 10 MHz blocks (SETTINGS_PA_PROFILES)
SLOT_COUNTS, LEVELS = (3, 4), 8
BLOCK_HZ = 10000000
EMPTY = (0, (0,) * LEVELS)          # a slot: (frequency in Hz, stored drive per level; 0: the factory's)
HOPS = (145000000, 435000000)       # tuning by way of the other band drops a repeater offset the VFO may have


class CalibrationError(Exception):
    pass


def slot_list(dbg, link):
    """The radio's slots, [(hz, drives)]."""
    data = link.request(dbg.PATUNE, bytes([dbg.PATUNE_OP_SLOT_LIST]))[1]
    size = 4 + 2 * LEVELS
    if len(data) % size or len(data) // size not in SLOT_COUNTS:
        raise CalibrationError(f"the radio sent {len(data)} bytes of slots, not {' or '.join(str(n * size) for n in SLOT_COUNTS)}")
    out = []
    for i in range(len(data) // size):
        hz, *drive = struct.unpack_from(f"<I{LEVELS}H", data, i * size)
        out.append((hz, tuple(drive)))
    return out


def store_request(dbg, slot, new, old, flags=0):
    """SLOT_STORE's payload: new = (hz, drives), old = what the slot holds now. flags: PATUNE_SLOT_* (debuglink.md
    3.31), 0 for none."""
    out = struct.pack(f"<BBII{LEVELS}H{LEVELS}H", dbg.PATUNE_OP_SLOT_STORE, slot, new[0], old[0], *new[1], *old[1])
    return out + (bytes([flags]) if flags else b"")


def restore_flags(dbg, info, n, count):
    """The flags of a restore's write n of count. A radio with patune.level_check=1 keeps the slots from before the
    restore for Undo; one with the calibration menu shows the restore after its last write."""
    flags = dbg.PATUNE_SLOT_LAST if info.get("patune.level_menu") == "1" and n == count - 1 else 0
    if info.get("patune.level_check") == "1":
        flags |= dbg.PATUNE_SLOT_RESTORE | (dbg.PATUNE_SLOT_FIRST if n == 0 else 0)
    return flags


def describe(dbg, link):
    """(patune INFO's keys, VERSION's keys); refuses a radio whose firmware keeps no slots."""
    try:
        info = dbg.parse_kv(link.request(dbg.PATUNE, bytes([dbg.PATUNE_OP_INFO]))[1].decode("ascii", "replace"))
    except dbg.DebugLinkError as e:
        raise CalibrationError(f"this radio has no power calibration ({e})") from e
    if info.get("patune.level_slots") != "1":
        raise CalibrationError("this firmware keeps no calibration slots")
    return info, link.version()


def radio_id(dbg, link):
    """The chip's unique ID as INFO_CHIP's 12 bytes in hex (the page's form too), or None where the radio doesn't say."""
    try:
        uid = link.chip()["uid"]
    except dbg.DebugLinkError:
        return None
    return struct.pack("<3I", *uid).hex() if any(uid) else None


class Tuner:
    """Holds the VFO on the frequencies the slots need, and puts back what the radio was doing."""

    def __init__(self, dbg, link, wait_s=3.0, sleep=time.sleep):
        self.dbg, self.link, self.wait_s, self.sleep = dbg, link, wait_s, sleep
        self.was_vfo = None
        self.vfo = None             # the VFO's own settings before
        self.note = None            # set when the VFO couldn't be put back

    def _wait(self, check, what):
        for _ in range(max(1, int(self.wait_s / 0.1))):
            got = check()
            if got is not None:
                return got
            self.sleep(0.1)
        raise CalibrationError(what)

    def _view(self):
        return self.link.view(["core", "channel"])

    def __enter__(self):
        core = self.link.view(["core"])
        self.was_vfo = core.get("vfo") == "1"
        try:
            if not self.was_vfo:
                self.link.vfo(True)
            v = self._wait(lambda: (b := self._view()).get("vfo") == "1" and b or None,
                           "the radio didn't switch to its VFO. Close menus on the radio and try again")
            rx, tx = int(v["rx_hz"]), int(v["tx_hz"])
            if tx != rx:
                # Tuning drops a split (the hop by the other band), and only RADIO op 122 puts it back: a firmware
                # without it is found out here, before anything is tuned. The probe sets what the VFO holds already
                try:
                    self.link.vfo_tx(tx)
                except self.dbg.DebugLinkError as e:
                    raise CalibrationError(
                        f"this radio's firmware can't put back the VFO's split ({rx / 1e6:.5f} MHz receive, "
                        f"{tx / 1e6:.5f} MHz transmit) after the calibration ({e}). Nothing was changed. Set the VFO to "
                        "simplex, or update the firmware, and try again") from e
        except BaseException as e:
            self._mode_back()
            if self.note and isinstance(e, (CalibrationError, self.dbg.DebugLinkError)):
                raise CalibrationError(f"{e}. {self.note}") from e
            raise
        self.vfo = v
        return self

    def _mode_back(self):
        """Memory mode again where the radio was in it, checked; a warning in self.note when it stays in the VFO."""
        if self.was_vfo is not False:
            return
        try:
            self.link.vfo(False)
            self._wait(lambda: self.link.view(["core"]).get("vfo") == "0" or None, "the radio stayed in its VFO")
        except (self.dbg.DebugLinkError, CalibrationError, KeyError, ValueError) as e:
            self._warn(f"Warning: the radio didn't go back to its channel ({e}). Select the channel on the radio "
                       "before you transmit.")

    def _warn(self, text):
        self.note = f"{self.note} {text}" if self.note else text

    def __exit__(self, kind, err, tb):
        v = self.vfo
        # The VFO and the channel mode are put back each on its own: a VFO that can't be put back still leaves the
        # radio on its channel, where it was
        try:
            if v is not None:
                rx, tx = int(v["rx_hz"]), int(v["tx_hz"])
                self._set(rx, v.get("ch.mode", "fm"), v.get("ch.rx_tone"), v.get("ch.tx_tone"))
                # The hop by the other band left the transmit frequency on the receive one: put the split back
                if tx != rx:
                    self.link.vfo_tx(tx)
                self._wait(lambda: (b := self._view()).get("vfo") == "1" and int(b.get("rx_hz", 0)) == rx and
                           int(b.get("tx_hz", 0)) == tx or None,
                           f"the VFO stayed off {rx / 1e6:.5f} MHz receive, {tx / 1e6:.5f} MHz transmit")
        except (self.dbg.DebugLinkError, CalibrationError, KeyError, ValueError) as e:
            what = (f" It was on {int(v['rx_hz']) / 1e6:.5f} MHz receive and {int(v['tx_hz']) / 1e6:.5f} MHz transmit."
                    if v is not None and "rx_hz" in v and "tx_hz" in v else "")
            self._warn(f"Warning: the radio's VFO couldn't be put back ({e}).{what} Check the VFO's frequencies, "
                       "mode and tones on the radio before you transmit.")
        self._mode_back()
        if self.note and err is not None and isinstance(err, (CalibrationError, self.dbg.DebugLinkError)):
            raise CalibrationError(f"{err}. {self.note}") from err     # the failure and the VFO's state, together
        return False

    def _set(self, hz, mode, rx_tone, tx_tone):
        self.link.vfo_set(HOPS[1] if hz < 300000000 else HOPS[0])
        self.link.vfo_set(hz)
        self.link.dmr_fields(mode=mode)
        for which, tone in ((2, rx_tone), (1, tx_tone)):    # RADIO_TONE_TX 1, RADIO_TONE_RX 2
            kind, _, value = (tone or "none:0").partition(":")
            self.link.tone(which, kind, int(value or 0))

    def level_info(self, hz):
        """Tune to hz and return LEVEL_INFO's keys once the radio is there."""
        self._set(hz, "fm", None, None)

        def ready():
            data = self.link.request(self.dbg.PATUNE, bytes([self.dbg.PATUNE_OP_LEVEL_INFO]))[1]
            kv = self.dbg.parse_kv(data.decode("ascii", "replace"))
            return kv if kv.get("hz") == str(hz) and kv.get("ready") == "1" else None

        return self._wait(ready, f"the radio didn't tune to {hz / 1e6:.5f} MHz in FM. Close menus on the radio, check "
                                 "that it may transmit there, and try again")


def levels_of(info):
    """LEVEL_INFO's levels: [{name, reference, min, max, alias}]; reference 0: the level can't be adjusted."""
    out = []
    for l in range(int(info.get("levels", "0"))):
        ref, lo, hi, _own, name = info[f"level.{l}"].split("|", 4)
        out.append({"name": name, "reference": int(ref), "min": int(lo), "max": int(hi),
                    "alias": int(info.get(f"alias.{l}", l)), "free": info.get("free") == "1"})
    return out


def fits(levels, l, d):
    """Whether the radio takes the drive d for level l (LEVEL_INFO's bounds)."""
    lv = levels[l] if l < len(levels) else None
    return bool(lv and lv["alias"] == l and lv["reference"] and lv["min"] <= d <= lv["max"])


def disorder(levels, drives):
    """The first level the radio refuses as lower than the one under it (core/radio/pa_presets.c), or None."""
    if any(lv.get("free") for lv in levels):    # the radio leaves its levels to the user
        return None
    prev = prev_ref = 0
    for l, lv in enumerate(levels[:LEVELS]):
        if lv["alias"] != l:
            continue
        at = drives[l] or lv["reference"]
        if l and lv["reference"] >= prev_ref and at < prev:
            return l
        prev, prev_ref = at, lv["reference"]
    return None


def refused(levels, drives):
    """The first level the radio refuses in drives as a whole slot, or None: the firmware's own rule
    (core/debuglink/debuglink_patune.c SLOT_STORE, radio_pa_drive_bounds_for), for a radio that can't check a slot
    without writing it (no patune.level_check). Each override inside the floor and the top level's drive and between
    its neighbors' effective drives (an override, else the factory's), and no level under one overridden below it.
    A radio that leaves its levels to the user (free) only bounds each level."""
    if any(lv.get("free") for lv in levels):
        for l, d in enumerate(drives):
            if d and not fits(levels, l, d):
                return l
        return None
    act = [l for l, lv in enumerate(levels[:LEVELS]) if lv["alias"] == l and lv["reference"]]
    for l, d in enumerate(drives):
        if d and l not in act:
            return l        # beyond the radio's levels, an alias of another or a level without a drive of its own
    if not act:
        return None
    eff = {l: drives[l] or levels[l]["reference"] for l in act}
    floor, top = levels[act[0]]["min"], levels[act[-1]]["reference"]
    for l in act:
        if drives[l]:
            lo = max([floor] + [eff[p] for p in act if p < l])
            hi = min([top] + [eff[n] for n in act if n > l])
            if not lo <= drives[l] <= hi:
                return l
    max_prev = last = 0
    over = False
    for l in act:
        if drives[l] and eff[l] < max_prev or over and eff[l] < last:
            return l
        max_prev = max(max_prev, eff[l])
        if drives[l]:
            over, last = True, eff[l]
    return None


def usable(levels, drives):
    """A slot's drives as the radio's menu takes them: a value outside the limits or out of order is the radio's own
    (0). Older firmware stored values that newer limits don't allow, and a load refuses them."""
    out = [d if d and fits(levels, l, d) else 0 for l, d in enumerate(drives)]
    for l in range(len(out)):
        if disorder(levels, out) is None:
            break
        out[l] = 0
    return tuple(out)


def save(dbg, link, now=None, tuner_args=None):
    """The calibration as the file's dict, and a note for the user (or None)."""
    info, version = describe(dbg, link)
    slots = slot_list(dbg, link)
    out = []
    note = None
    dropped = False
    if any(hz for hz, _ in slots):
        with Tuner(dbg, link, **(tuner_args or {})) as tuner:
            for hz, drive in slots:
                if not hz:
                    out.append({"hz": 0, "levels": []})
                    continue
                levels = levels_of(tuner.level_info(hz))
                kept = usable(levels, drive)
                dropped = dropped or kept != drive
                if not any(kept):
                    out.append({"hz": 0, "levels": []})
                    continue
                out.append({"hz": hz, "levels": [{"name": lv["name"], "drive": kept[l], "reference": lv["reference"]}
                                                 for l, lv in enumerate(levels[:LEVELS])]})
        if info.get("patune.level_menu") == "1":
            # An older firmware's slots that share a 10 MHz block each serve their own frequency (settings-store.md
            # 2.1): the file says so, and a restore puts them back as a pair
            used = [s["hz"] for s in out if s["hz"]]
            for s in out:
                if s["hz"] and sum(1 for hz in used if hz // BLOCK_HZ == s["hz"] // BLOCK_HZ) > 1:
                    s["exact"] = True
        left = ("Some stored values don't fit this radio's limits. The file leaves them out, so those levels use the "
                "radio's own drive.") if dropped else None
        note = " ".join(n for n in (left, tuner.note) if n) or None
    else:
        out = [{"hz": 0, "levels": []} for _ in slots]
    now = now or datetime.datetime.now(datetime.timezone.utc)
    return {"format": FORMAT, "board": version.get("board"), "radio": radio_id(dbg, link),
            "firmware": version.get("release") or version.get("git"),
            "saved": now.strftime("%Y-%m-%dT%H:%M:%SZ"),
            "unit_step": int(info.get("patune.level_step", "1")), "slots": out}, note


def _int(v, lo, hi):
    return isinstance(v, int) and not isinstance(v, bool) and lo <= v <= hi


def parse(data):
    """The file's slots [(hz, drives, references, exact)], checked. exact: the slot shares its 10 MHz block with
    another, as an older firmware's slots can (a backup of such a pair)."""
    bad = CalibrationError(f"not a {FORMAT} file")
    if not isinstance(data, dict) or data.get("format") != FORMAT or not isinstance(data.get("board"), str):
        raise bad
    slots = data.get("slots")
    if not isinstance(slots, list) or len(slots) not in SLOT_COUNTS:
        raise bad
    out = []
    for s in slots:
        if not isinstance(s, dict) or not _int(s.get("hz"), 0, 0xFFFFFFFF) or not isinstance(s.get("exact", False), bool):
            raise bad
        levels = s.get("levels")
        if not isinstance(levels, list) or len(levels) > LEVELS or not all(
                isinstance(lv, dict) and _int(lv.get("drive"), 0, 0xFFFF) and _int(lv.get("reference"), 0, 0xFFFF)
                for lv in levels):
            raise bad
        drive = tuple(lv["drive"] for lv in levels) + (0,) * (LEVELS - len(levels))
        # A slot with every level at the factory's is an empty one, as the radio stores it
        hz = s["hz"] if any(drive) else 0
        out.append((hz, drive if hz else EMPTY[1], tuple(lv["reference"] for lv in levels), bool(hz and s.get("exact"))))
    used = [hz for hz, _, _, _ in out if hz]
    if len(used) != len(set(used)):
        raise CalibrationError("the file has two slots on one frequency")
    return out


def shared_blocks(slots):
    """The 10 MHz blocks that hold more than one of slots [(hz, ...)]."""
    blocks = [s[0] // BLOCK_HZ for s in slots if s[0]]
    return {b for b in blocks if blocks.count(b) > 1}


def blockers(now, i, hz, blocks, pairs=frozenset()):
    """The slots that keep slot i from taking the frequency hz, as the radio decides (core/settings/settings.c
    pa_store): another slot on hz, and with blocks (the calibration menu's radios) another slot in hz's 10 MHz block,
    unless slot i already holds hz or the block is one of pairs (a restore puts an older firmware's pair back). A clear
    is never kept back."""
    if not hz:
        return []
    by_block = blocks and hz // BLOCK_HZ not in pairs
    return [j for j, (other, _) in enumerate(now) if j != i and other and
            (other == hz or (by_block and now[i][0] != hz and other // BLOCK_HZ == hz // BLOCK_HZ))]


def plan(current, target, blocks=False):
    """The writes that turn current into target, both [(hz, drives)]: [(slot, new, old)]. A slot is written after the
    slots that keep it from its new frequency have let theirs go (blockers); two slots that trade frequencies or
    blocks need one cleared first. new = EMPTY clears: the request names the old frequency. A block the target holds
    two slots in is planned by frequency: the restore's writes may put the pair there."""
    now = list(current)
    ops = []
    pairs = shared_blocks(target) if blocks else frozenset()
    pending = [i for i in range(len(target)) if now[i] != target[i]]
    while pending:
        free = next((i for i in pending if not blockers(now, i, target[i][0], blocks, pairs)), None)
        if free is None:
            held = next(j for i in pending for j in blockers(now, i, target[i][0], blocks, pairs))
            ops.append((held, EMPTY, now[held]))
            now[held] = EMPTY
            if now[held] != target[held] and held not in pending:
                pending.append(held)
            continue
        if now[free] != target[free]:
            ops.append((free, target[free], now[free]))
            now[free] = target[free]
        pending.remove(free)
    return ops


def load(dbg, link, data, tuner_args=None, retries=20):
    """Write the file's slots to the radio. Returns the lines to show the user."""
    wanted = parse(data)
    info, version = describe(dbg, link)
    if data["board"] != version.get("board"):
        raise CalibrationError(f"the file is for a {data['board']} and this radio is a {version.get('board')}")
    lines = []
    mine = radio_id(dbg, link)
    if data.get("radio") and mine and data["radio"] != mine:
        lines.append("Warning: the file came from another radio of this model. Check each level with a wattmeter.")
    current = slot_list(dbg, link)
    # A file with fewer slots than the radio leaves the others empty; one with more needs them empty
    if len(wanted) > len(current) and any(hz for hz, _, _, _ in wanted[len(current):]):
        raise CalibrationError(f"the file has {len(wanted)} slots in use and this radio has {len(current)}")
    exact_file = len(wanted) == SLOT_COUNTS[0]  # three slots: a radio that kept each slot on its own frequency
    wanted = (wanted + [(0, EMPTY[1], (), False)] * len(current))[:len(current)]
    target = [(hz, drive) for hz, drive, _, _ in wanted]
    if info.get("patune.level_menu") == "1":
        # A 10 MHz block holds one slot. Two only come back as a backup of an older firmware's pair: from a file of
        # three exact-frequency slots, or marked exact by the radio that saved it, and through a restore's writes
        for b in shared_blocks(target):
            pair = [w for w in wanted if w[0] and w[0] // BLOCK_HZ == b]
            if info.get("patune.level_check") != "1" or not (exact_file or all(w[3] for w in pair)):
                raise CalibrationError("the file has two slots in one 10 MHz block")
    ops = plan(current, target, blocks=info.get("patune.level_menu") == "1")
    if not ops:
        return lines + ["The radio already holds this calibration."]
    # The radio checks a slot's levels as it would write them (patune.level_check=1): every slot before the first
    # write. An older firmware gets the checks of its LEVEL_INFO bounds
    preflight = info.get("patune.level_check") == "1"

    def send(request, retry_sleep):
        for attempt in range(retries):
            try:
                link.request(dbg.PATUNE, request)
                return
            except dbg.DebugLinkError as e:
                # a busy frequency refuses until the radio is idle; levels the radio doesn't take stay refused
                if attempt == retries - 1 or e.status == dbg.ST_BAD_ARG:
                    raise
                retry_sleep(0.25)

    with Tuner(dbg, link, **(tuner_args or {})) as tuner:
        # Every frequency is checked before the first write
        for slot, (hz, drive, refs, _) in enumerate(wanted):
            if not hz:
                continue
            levels = levels_of(tuner.level_info(hz))
            for l, d in enumerate(drive):
                if not d:
                    continue
                lv = levels[l] if l < len(levels) else None
                if not (lv and lv["alias"] == l and lv["reference"]):
                    name = lv["name"] if lv else f"level {l}"
                    raise CalibrationError(f"{hz / 1e6:.5f} MHz, {name}: the radio doesn't allow the drive {d}")
                if l < len(refs) and refs[l] and refs[l] != lv["reference"]:
                    lines.append(f"Note: {hz / 1e6:.5f} MHz, {lv['name']}: the radio's own drive is "
                                 f"{lv['reference']}, and the file's was {refs[l]}.")
            if preflight:
                try:
                    send(store_request(dbg, slot, (hz, drive), current[slot], dbg.PATUNE_SLOT_CHECK), tuner.sleep)
                except dbg.DebugLinkError as e:
                    raise CalibrationError(f"{hz / 1e6:.5f} MHz: the radio doesn't take these levels together ({e}). "
                                           "Nothing was written.") from e
                continue
            # No check on the radio: the firmware's rule for a whole slot, here, so no file loads in part
            bad = refused(levels, drive)
            if bad is not None:
                name = levels[bad]["name"] if bad < len(levels) else f"level {bad}"
                raise CalibrationError(f"{hz / 1e6:.5f} MHz, {name}: the radio doesn't allow the drive "
                                       f"{drive[bad] or levels[bad]['reference']} with the other levels of the slot. "
                                       "Nothing was written.")
        for n, (slot, new, old) in enumerate(ops):
            hz = new[0] or old[0]       # the radio must be on the frequency the request names
            tuner.level_info(hz)
            try:
                send(store_request(dbg, slot, (hz, new[1]), old, restore_flags(dbg, info, n, len(ops))), tuner.sleep)
            except dbg.DebugLinkError as e:
                done = f"{n} of {len(ops)} writes were made. " if n else "Nothing was written. "
                undo = ("Undo last save in a written slot of the radio's Power calibration menu puts back the slots from "
                        "before. " if n and preflight and
                        info.get("patune.level_menu") == "1" else "")
                raise CalibrationError(f"the radio refused to write slot {slot + 1} ({e}). {done}{undo}"
                                       "Load the file again when the frequency is clear.") from e
    after = slot_list(dbg, link)
    if after != target:
        raise CalibrationError("the radio's slots don't match the file after writing. Load the file again" +
                               (f". {tuner.note}" if tuner.note else ""))
    if tuner.note:
        lines.append(tuner.note)
    return lines + ["Calibration loaded."]


def command(dbg, link, a):
    """`patune slots [--save FILE | --load FILE]`."""
    try:
        if a.save:
            data, note = save(dbg, link)
            with open(a.save, "w", encoding="utf-8") as f:
                json.dump(data, f, indent=1)
                f.write("\n")
            used = sum(1 for s in data["slots"] if s["hz"])
            print(f"saved {used} of {len(data['slots'])} slots to {a.save}")
            if note:
                print(note)
        elif a.load:
            try:
                with open(a.load, encoding="utf-8") as f:
                    data = json.load(f)
            except (OSError, ValueError) as e:
                raise CalibrationError(f"{a.load}: {e}") from e
            for line in load(dbg, link, data):
                print(line)
        else:
            describe(dbg, link)
            for i, (hz, drive) in enumerate(slot_list(dbg, link)):
                print(f"slot {i + 1}: " + (f"{hz / 1e6:.5f} MHz  {' '.join(map(str, drive))}" if hz else "empty"))
        return 0
    except CalibrationError as e:
        print(f"patune slots: {e}", file=dbg.sys.stderr)
        return 1


# ---- self-test: a stand-in radio that keeps slots as the firmware does ----

class _FakeRadio:
    """Just enough of a DebugLink: the slot operations with the radio's refusals, and a VFO."""

    REFERENCE = (1040, 1040, 1400, 2600, 2600)
    NAMES = ("-L", "L", "M", "H", "H+")

    def __init__(self, dbg, board="Fake", uid=(1, 2, 3), slots=(), menu=True, free=False, count=3, check=True,
                 reference=None):
        self.free, self.check = free, check     # check: the firmware has patune.level_check=1
        self.dbg, self.board, self.uid, self.menu = dbg, board, uid, menu
        self.reference = reference or self.REFERENCE
        self.slots = list(slots) + [EMPTY] * (count - len(slots))
        self.in_vfo, self.hz, self.tx_hz, self.mode = False, 446000000, 441000000, "dmr"
        self.tones = {1: "ctcss:885", 2: "none:0"}
        self.restored = 0
        self.stores = []        # (slot, flags) of each write
        self.checks = []        # the slots checked (PATUNE_SLOT_CHECK)
        self.busy = 0           # how many stores to refuse, as a busy frequency does
        self.tx_stuck = False   # the radio ignores a transmit frequency (VFO_TX)
        self.no_vfo_tx = False  # a firmware without VFO_TX (0.15.10): the op is refused
        self.mode_stuck = False  # the radio stays in its VFO when asked back to memory mode
        self.lose = None        # a slot the radio loses after a write (the read back differs)

    def version(self):
        return {"board": self.board, "release": "v0.15.10", "git": "abc"}

    def chip(self):
        return {"uid": self.uid}

    def view(self, sections=None):
        return {"vfo": "1" if self.in_vfo else "0", "rx_hz": str(self.hz), "tx_hz": str(self.tx_hz),
                "ch.mode": self.mode, "ch.rx_tone": self.tones[2], "ch.tx_tone": self.tones[1]}

    def vfo(self, on):
        if on or not self.mode_stuck:
            self.in_vfo = on

    def vfo_set(self, hz):
        offset = self.tx_hz - self.hz if (hz < 300000000) == (self.hz < 300000000) else 0
        self.hz, self.tx_hz = hz, hz + offset

    def vfo_tx(self, hz):
        if self.no_vfo_tx:
            raise self.dbg.DebugLinkError("bad argument", self.dbg.ST_BAD_ARG)
        if self.in_vfo and not self.tx_stuck:
            self.tx_hz = hz or self.hz

    def dmr_fields(self, mode=None):
        self.mode = mode

    def tone(self, which, kind, value):
        self.tones[which] = f"{kind}:{value}"

    def request(self, cmd, payload=b""):
        dbg, op = self.dbg, payload[0]
        assert cmd == dbg.PATUNE
        if op == dbg.PATUNE_OP_INFO:
            text = ("patune.level_slots=1\npatune.level_step=16\n" + ("patune.level_menu=1\n" if self.menu else "") +
                    ("patune.level_check=1\n" if self.check else ""))
            return 0, text.encode()
        if op == dbg.PATUNE_OP_SLOT_LIST:
            slots = [EMPTY if i == self.lose else s for i, s in enumerate(self.slots)]
            return 0, b"".join(struct.pack(f"<I{LEVELS}H", hz, *d) for hz, d in slots)
        if op == dbg.PATUNE_OP_LEVEL_INFO:
            ready = self.in_vfo and self.mode == "fm" and self.hz == self.tx_hz and self.tones[1] == "none:0"
            text = f"hz={self.tx_hz}\nready={int(ready)}\nlevels=5\n" + ("free=1\n" if self.free else "")
            for l, (ref, name) in enumerate(zip(self.reference, self.NAMES)):
                text += f"level.{l}={ref}|{max(994, ref - 100)}|{ref + 100}|0|{name}\n"
            return 0, text.encode()
        assert op == dbg.PATUNE_OP_SLOT_STORE
        slot = payload[1]
        hz, old_hz, *rest = struct.unpack_from(f"<II{LEVELS}H{LEVELS}H", payload, 2)
        new, old = tuple(rest[:LEVELS]), tuple(rest[LEVELS:])
        clear = not any(new)
        flags = payload[-1] if len(payload) == 11 + 4 * LEVELS else 0
        known = (dbg.PATUNE_SLOT_LAST | dbg.PATUNE_SLOT_CHECK | dbg.PATUNE_SLOT_RESTORE | dbg.PATUNE_SLOT_FIRST
                 if self.check else dbg.PATUNE_SLOT_LAST if self.menu else 0)
        refused = dbg.DebugLinkError("refused", dbg.ST_REFUSED)
        if flags & ~known or (flags & dbg.PATUNE_SLOT_CHECK and flags != dbg.PATUNE_SLOT_CHECK):
            raise dbg.DebugLinkError("bad argument", dbg.ST_BAD_ARG)
        if self.busy:
            self.busy -= 1
            raise refused
        if not self.in_vfo or self.hz != hz or self.tx_hz != hz or self.mode != "fm":
            raise refused
        if not clear and (self.out_of_order(new) or any(   # core/debuglink/debuglink_patune.c, the proposed slot whole
                d and not max(994, ref - 100) <= d <= ref + 100 for d, ref in zip(new, self.reference))):
            raise dbg.DebugLinkError("bad argument", dbg.ST_BAD_ARG)
        if flags == dbg.PATUNE_SLOT_CHECK:
            self.checks.append(slot)
            return 0, b""
        in_place = self.slots[slot][0] == hz
        if (self.slots[slot] != (old_hz, old) or
                (not clear and any(i != slot and s[0] == hz for i, s in enumerate(self.slots))) or
                # core/settings/settings.c pa_store: one slot a block, but a restore may put an older pair back
                (not clear and self.menu and not in_place and not flags & dbg.PATUNE_SLOT_RESTORE and
                 any(i != slot and s[0] and s[0] // BLOCK_HZ == hz // BLOCK_HZ for i, s in enumerate(self.slots)))):
            raise refused
        self.slots[slot] = EMPTY if clear else (hz, new)
        self.stores.append((slot, flags))
        self.restored += bool(flags & dbg.PATUNE_SLOT_LAST)
        return 0, b""

    def out_of_order(self, drives):
        """The firmware's order check on the levels as proposed (a free radio takes any order)."""
        if self.free:
            return False
        top = last = 0
        overridden = False
        for l, ref in enumerate(self.reference):
            d = drives[l]
            at = d or ref
            if (d and at < top) or (overridden and at < last):
                return True
            top = max(top, at)
            if d:
                overridden, last = True, at
        return False


def self_test():
    import rfoundry_debug as dbg

    fails = []

    def check(cond, what):
        if not cond:
            fails.append(what)

    def refuses(f, what):
        try:
            f()
        except CalibrationError:
            return
        fails.append(what)

    quick = {"sleep": lambda _s: None, "wait_s": 0.3}

    def put(link, data, **kw):
        return load(dbg, link, data, tuner_args=quick, **kw)

    def drives(**levels):
        return tuple(levels.get(f"l{l}", 0) for l in range(LEVELS))

    a, b = (446000000, drives(l1=1088)), (146520000, drives(l2=1464))
    src = _FakeRadio(dbg, slots=[a, b])
    data, note = save(dbg, src, tuner_args=quick)
    check(data["format"] == FORMAT and data["board"] == "Fake" and data["unit_step"] == 16, "header")
    check(data["radio"] == "010000000200000003000000" and data["firmware"] == "v0.15.10", "identity")
    check([s["hz"] for s in data["slots"]] == [446000000, 146520000, 0], "slot frequencies")
    check(data["slots"][0]["levels"][1] == {"name": "L", "drive": 1088, "reference": 1040}, "a level")
    # the VFO is as it was, its split too (the hop by the other band drops it)
    check(not src.in_vfo and src.hz == 446000000 and src.mode == "dmr" and src.tones[1] == "ctcss:885", "restore")
    check(src.tx_hz == 441000000 and note is None, "the transmit frequency is put back")
    data = json.loads(json.dumps(data))

    empty = _FakeRadio(dbg)
    lines = put(empty, data)
    check(empty.slots == src.slots and "Calibration loaded." in lines, "load into empty")
    first, rest, last = (dbg.PATUNE_SLOT_RESTORE | dbg.PATUNE_SLOT_FIRST, dbg.PATUNE_SLOT_RESTORE,
                         dbg.PATUNE_SLOT_RESTORE | dbg.PATUNE_SLOT_LAST)
    check(empty.restored == 1 and empty.stores == [(0, first), (1, last)], "a restore's flags, the last says restored")
    check(sorted(empty.checks) == [0, 1], "every slot is checked before the first write")
    check(empty.tx_hz == 441000000 and empty.hz == 446000000, "a load puts the split back")
    n = len(empty.stores)
    check("already" in put(empty, data)[-1] and len(empty.stores) == n, "the same file writes nothing")

    older = _FakeRadio(dbg, menu=False, check=False)
    put(older, data)
    check(older.stores == [(0, 0), (1, 0)] and not older.checks, "no flag for a firmware without the check or menu")
    older = _FakeRadio(dbg, check=False)
    put(older, data)
    check(older.stores == [(0, 0), (1, dbg.PATUNE_SLOT_LAST)], "LAST alone for a menu firmware without the check")
    guide = _FakeRadio(dbg, menu=False)
    put(guide, data)
    check(guide.stores == [(0, first), (1, rest)], "no LAST without the menu")

    swapped = _FakeRadio(dbg, slots=[b, a])
    put(swapped, data)
    check(swapped.slots == src.slots and swapped.restored == 1, "slots that trade frequencies")
    check(len(swapped.stores) == 3 and swapped.stores[0][1] == first and swapped.stores[1][1] == rest and
          swapped.stores[2][1] == last, "a swap's writes are one restore for Undo")

    moved = _FakeRadio(dbg, slots=[EMPTY, a, (435000000, drives(l2=1416))])
    put(moved, data)
    check(moved.slots == src.slots, "a frequency that moves, and a slot the file leaves empty")

    # a radio with four slots: a file of three loads with the fourth empty, a file of four needs a radio of four
    four = _FakeRadio(dbg, count=4)
    put(four, data)
    check(four.slots == src.slots + [EMPTY], "a three-slot file loads on a four-slot radio")
    data4, _ = save(dbg, four, tuner_args=quick)
    check(len(data4["slots"]) == 4, "a four-slot radio saves four slots")
    third = (466000000, drives(l1=1100))
    fourth = _FakeRadio(dbg, slots=[a, b, EMPTY, third], count=4)
    d4 = json.loads(json.dumps(save(dbg, fourth, tuner_args=quick)[0]))
    refuses(lambda: put(_FakeRadio(dbg), d4), "a four-slot file with the fourth in use is refused on three slots")
    put(_FakeRadio(dbg, count=4), d4)
    clash = json.loads(json.dumps(d4))
    clash["slots"][2] = dict(clash["slots"][3])
    clash["slots"][2]["hz"] = 460500000
    r = _FakeRadio(dbg, count=4)
    refuses(lambda: put(r, clash), "two slots in one 10 MHz block are refused")
    check(not r.stores, "before any write")

    other = _FakeRadio(dbg, uid=(9, 9, 9))
    check(any("another radio" in line for line in put(other, data)), "another radio of the model warns")

    wrong = _FakeRadio(dbg, board="Other")
    refuses(lambda: put(wrong, data), "another board is refused")
    check(not wrong.stores, "and nothing written")

    far = json.loads(json.dumps(data))
    far["slots"][1]["levels"][2]["drive"] = 2500
    r = _FakeRadio(dbg)
    refuses(lambda: put(r, far), "a drive outside the bounds is refused")
    check(not r.stores, "before any write")

    # values older firmware stored: left out of the file, which then loads
    stale = _FakeRadio(dbg, slots=[(446000000, drives(l0=600, l1=1088)), (146520000, drives(l0=1))])
    old, note = save(dbg, stale, tuner_args=quick)
    check([lv["drive"] for lv in old["slots"][0]["levels"]][:2] == [0, 1088], "an ignored value is left out")
    check(old["slots"][1] == {"hz": 0, "levels": []}, "a slot of ignored values is empty")
    check(note is not None and "leaves them out" in note, "and said")
    r = _FakeRadio(dbg)
    put(r, json.loads(json.dumps(old)))
    check(r.slots[0] == (446000000, drives(l1=1088)), "the file loads")
    _, note = save(dbg, _FakeRadio(dbg, slots=[(446000000, drives(l0=1090, l1=1040))]), tuner_args=quick)
    check(note is not None and "leaves them out" in note, "an order the radio refuses is left out too")

    unordered = json.loads(json.dumps(data))
    unordered["slots"][1]["levels"][0]["drive"] = 1090
    unordered["slots"][1]["levels"][1]["drive"] = 1040
    r = _FakeRadio(dbg)
    refuses(lambda: put(r, unordered), "a level under the one below it is refused")
    check(not r.stores, "before any write")

    # a radio that leaves its levels to the user (LEVEL_INFO free=1) takes them in any order
    r = _FakeRadio(dbg, free=True)
    put(r, unordered)
    check(r.slots[1][1][:2] == (1090, 1040), "any order where the radio says free")

    twice = json.loads(json.dumps(data))
    twice["slots"][2] = twice["slots"][0]
    refuses(lambda: put(_FakeRadio(dbg), twice), "two slots on one frequency")
    for bad in ({}, {"format": FORMAT}, dict(data, slots=data["slots"][:2]), dict(data, format="other/1")):
        refuses(lambda bad=bad: put(_FakeRadio(dbg), bad), f"not a calibration file: {str(bad)[:40]}")

    busy = _FakeRadio(dbg)
    busy.busy = 3
    put(busy, data)
    check(busy.slots == src.slots, "a busy frequency is retried")
    busy = _FakeRadio(dbg)
    busy.busy = 100
    refuses(lambda: put(busy, data, retries=2), "a radio that keeps refusing is reported")

    # A frequency moves to another slot in its 10 MHz block while the block's old slot is cleared: the radio keeps one
    # slot a block, so the clear goes first (core/settings/settings.c pa_store), and nothing is left half written
    u1, u2, v1 = (446000000, drives(l1=1088)), (446500000, drives(l1=1100)), (435000000, drives(l2=1416))
    file = json.loads(json.dumps(save(dbg, _FakeRadio(dbg, slots=[(435000000, drives(l2=1420)), u2], count=4),
                                      tuner_args=quick)[0]))
    r = _FakeRadio(dbg, slots=[v1, EMPTY, u1], count=4)
    put(r, file)
    check(r.slots == [(435000000, drives(l2=1420)), u2, EMPTY, EMPTY], "a frequency that moves in its block")
    check([slot for slot, _ in r.stores].index(2) < [slot for slot, _ in r.stores].index(1), "the block's clear first")
    check(plan([v1, EMPTY, u1], [v1, u2, EMPTY], blocks=True) == [(2, EMPTY, u1), (1, u2, EMPTY)],
          "the plan by block")
    check(plan([v1, EMPTY, u1], [v1, u2, EMPTY]) == [(1, u2, EMPTY), (2, EMPTY, u1)], "the plan by frequency")
    # Two slots that trade blocks: one is cleared first
    w1, w2 = (446000000, drives(l1=1088)), (436000000, drives(l1=1100))
    x1, x2 = (436500000, drives(l1=1090)), (446500000, drives(l1=1095))
    ops = plan([w1, w2], [x1, x2], blocks=True)
    check(len(ops) == 3 and ops[0][1] == EMPTY, "slots that trade blocks")
    # A slot an older firmware left in a block another slot holds may change on its own frequency
    check(plan([w1, (449000000, drives(l1=1090))], [w1, (449000000, drives(l1=1100))], blocks=True) ==
          [(1, (449000000, drives(l1=1100)), (449000000, drives(l1=1090)))], "a migrated block's slot in place")

    # The radio checks the levels of each slot as a whole before the first write (patune.level_check=1). Factory
    # 1200/1000/1400 and a stored 0/1200/0: the file's 1100/0/0 leaves the second level at the factory's 1000, under
    # the first, which LEVEL_INFO's bounds of the stored slot don't show
    dip = (1200, 1000, 1400, 2600, 2600)
    good, bad_slot = (146520000, drives(l2=1450)), (446000000, drives(l0=1100))
    r = _FakeRadio(dbg, slots=[(146520000, drives(l2=1464)), (446000000, drives(l1=1200))], reference=dip)
    file = json.loads(json.dumps(save(dbg, _FakeRadio(dbg, slots=[good, bad_slot], reference=dip, free=True),
                                      tuner_args=quick)[0]))
    refuses(lambda: put(r, file), "levels the radio refuses together are refused")
    check(not r.stores and r.slots[1] == (446000000, drives(l1=1200)), "before any write")
    r = _FakeRadio(dbg, slots=[(146520000, drives(l2=1464)), (446000000, drives(l1=1200))], reference=dip, free=True)
    put(r, file)
    check(r.slots[:2] == [good, bad_slot], "a radio that leaves the order to the user takes them")

    # The VFO that can't be put back: said after a load, and together with the error of one that fails
    r = _FakeRadio(dbg)
    r.tx_stuck = True
    lines = put(r, data)
    check(any("couldn't be put back" in line and "441.00000" in line for line in lines), "a VFO not put back is said")
    r = _FakeRadio(dbg)
    r.tx_stuck, r.busy = True, 100
    try:
        put(r, data, retries=2)
        fails.append("a refused load fails")
    except CalibrationError as e:
        check("refused" in str(e) and "couldn't be put back" in str(e), "the error and the VFO together")

    # PR #582 round 2, blocker 2: a firmware without VFO_TX (0.15.10) and a VFO with a split, the radio in memory
    # mode. Nothing is tuned, the split stays and the radio goes back to its channel
    for job in ("save", "load"):
        r = _FakeRadio(dbg, slots=[a, b] if job == "save" else [])
        r.no_vfo_tx = True
        try:
            save(dbg, r, tuner_args=quick) if job == "save" else put(r, data)
            fails.append(f"a {job} with a split the firmware can't put back is refused")
        except CalibrationError as e:
            check("split" in str(e) and "Nothing was changed" in str(e), f"the {job}'s refusal says why")
        check(not r.in_vfo and (r.hz, r.tx_hz) == (446000000, 441000000) and r.mode == "dmr" and not r.stores,
              f"a {job} refused for the split leaves the radio as it was, in memory mode")
    r = _FakeRadio(dbg)
    r.no_vfo_tx, r.tx_hz = True, 446000000      # simplex: nothing to put back, so the firmware is fine
    put(r, data)
    check(r.slots == src.slots and not r.in_vfo and r.tx_hz == 446000000, "a simplex VFO needs no VFO_TX")
    # The VFO can't be put back: the radio still goes back to memory mode, and the warning stays with a mismatch
    r = _FakeRadio(dbg)
    r.tx_stuck = True
    lines = put(r, data)
    check(not r.in_vfo, "memory mode comes back when the split doesn't")
    r = _FakeRadio(dbg)
    r.mode_stuck = True
    lines = put(r, data)
    check(any("channel" in line and "Warning" in line for line in lines), "a radio left in its VFO is said")
    r = _FakeRadio(dbg)
    r.tx_stuck, r.lose = True, 1
    try:
        put(r, data)
        fails.append("a load the radio doesn't hold fails")
    except CalibrationError as e:
        check("don't match" in str(e) and "couldn't be put back" in str(e), "the mismatch and the VFO together")

    # Blocker 5: an older firmware's pair in one block. Saved marked exact, and loaded back on the same radio and on
    # an empty one, through the restore's writes; a pair the file doesn't mark is still refused
    p1, p2 = (446000000, drives(l1=1088)), (449000000, drives(l1=1100))
    pair = _FakeRadio(dbg, slots=[p1, p2], count=4)
    pdata = json.loads(json.dumps(save(dbg, pair, tuner_args=quick)[0]))
    check([s.get("exact") for s in pdata["slots"]] == [True, True, None, None], "a pair is saved marked exact")
    check("already" in put(pair, pdata)[-1], "a pair loads back on its own radio")
    r = _FakeRadio(dbg, count=4)
    put(r, pdata)
    check(r.slots == [p1, p2, EMPTY, EMPTY], "a pair loads on an empty radio")
    check(r.stores[0][1] & dbg.PATUNE_SLOT_RESTORE and r.stores[1][1] & dbg.PATUNE_SLOT_RESTORE, "as a restore")
    r = _FakeRadio(dbg, slots=[EMPTY, EMPTY, p2, (435000000, drives(l2=1416))], count=4)
    put(r, pdata)
    check(r.slots == [p1, p2, EMPTY, EMPTY], "a pair loads over other slots")
    unmarked = json.loads(json.dumps(pdata))
    for sl in unmarked["slots"]:
        sl.pop("exact", None)
    r = _FakeRadio(dbg, count=4)
    refuses(lambda: put(r, unmarked), "a pair the file doesn't mark is refused")
    check(not r.stores, "before any write")
    three = json.loads(json.dumps(unmarked))
    three["slots"] = three["slots"][:3]
    r = _FakeRadio(dbg, count=4)
    put(r, three)
    check(r.slots == [p1, p2, EMPTY, EMPTY], "a three-slot file's pair loads: its slots were exact")
    refuses(lambda: put(_FakeRadio(dbg, count=4, check=False), pdata), "a pair needs the restore's writes")

    # Blocker 7: no check on the radio (0.15.10). Factory 1200/1000/1400, stored 0/1200/0; the file's 1100/0/0 leaves
    # the second level at its factory 1000, under the first. Refused before any write
    r = _FakeRadio(dbg, slots=[(146520000, drives(l2=1464)), (446000000, drives(l1=1200))], reference=dip, check=False)
    refuses(lambda: put(r, file), "without the radio's check, the firmware's slot rule refuses the file")
    check(not r.stores and r.slots[1] == (446000000, drives(l1=1200)), "and nothing is written")
    dip_levels = levels_of({"levels": "5", **{f"level.{l}": f"{ref}|{max(994, ref - 100)}|{ref + 100}|0|x"
                                              for l, ref in enumerate(dip)}})
    check(refused(dip_levels, drives(l0=1100)) == 0, "the rule refuses the override over the next level's factory")
    check(refused(dip_levels, drives(l1=1200)) is None and refused(dip_levels, drives(l2=2700)) == 2,
          "an override over its neighbor's dip, and one above the top level's drive")

    print(f"crucible_calibration self-test: {'FAILED: ' + '; '.join(fails) if fails else 'passed'}")
    return 1 if fails else 0


if __name__ == "__main__":
    import sys
    if sys.argv[1:] == ["--self-test"]:
        sys.exit(self_test())
    sys.exit("use rfoundry_debug.py patune slots --save FILE or --load FILE; --self-test checks this module")
