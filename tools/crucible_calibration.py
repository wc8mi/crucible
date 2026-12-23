# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Save the radio's power calibration slots to a file and load them back (crucible-calibration/1).

ADR 017, docs/crucible/adr/017-on-radio-power-calibration.md: the radio calibrates itself, and backup and restore are a
computer's job. The debug link's slot operations want the radio tuned to the slot's frequency, so this tunes the VFO
there (FM, simplex, no tone) and puts it back afterwards. Nothing here transmits.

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


# SLOT_STORE's flag byte (debuglink.md 3.31): the last write of a restore, or a check that stores nothing
FLAG_RESTORED, FLAG_CHECK = 1, 2


def store_request(dbg, slot, new, old, restored=False, flag=None):
    """SLOT_STORE's payload: new = (hz, drives), old = what the slot holds now. restored marks a restore's last write;
    flag, when given, is the flag byte itself."""
    out = struct.pack(f"<BBII{LEVELS}H{LEVELS}H", dbg.PATUNE_OP_SLOT_STORE, slot, new[0], old[0], *new[1], *old[1])
    if flag is None and restored:
        flag = FLAG_RESTORED
    return out + (bytes([flag]) if flag is not None else b"")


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
        self.note = None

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
        if not self.was_vfo:
            self.link.vfo(True)
        self.vfo = self._wait(lambda: (v := self._view()).get("vfo") == "1" and v or None,
                              "the radio didn't switch to its VFO. Close menus on the radio and try again")
        return self

    def __exit__(self, *exc):
        v = self.vfo
        try:
            if v is not None:
                self._set(int(v["rx_hz"]), v.get("ch.mode", "fm"), v.get("ch.rx_tone"), v.get("ch.tx_tone"))
                if v.get("tx_hz") != v.get("rx_hz"):
                    self.note = "The VFO's transmit offset was cleared. Set it again on the radio."
            if self.was_vfo is False:
                self.link.vfo(False)
        except (self.dbg.DebugLinkError, KeyError, ValueError) as e:
            self.note = f"The radio's VFO couldn't be put back: {e}"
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
    """The file's slots [(hz, drives, references)], checked."""
    bad = CalibrationError(f"not a {FORMAT} file")
    if not isinstance(data, dict) or data.get("format") != FORMAT or not isinstance(data.get("board"), str):
        raise bad
    slots = data.get("slots")
    if not isinstance(slots, list) or len(slots) not in SLOT_COUNTS:
        raise bad
    out = []
    for s in slots:
        if not isinstance(s, dict) or not _int(s.get("hz"), 0, 0xFFFFFFFF):
            raise bad
        levels = s.get("levels")
        if not isinstance(levels, list) or len(levels) > LEVELS or not all(
                isinstance(lv, dict) and _int(lv.get("drive"), 0, 0xFFFF) and _int(lv.get("reference"), 0, 0xFFFF)
                for lv in levels):
            raise bad
        drive = tuple(lv["drive"] for lv in levels) + (0,) * (LEVELS - len(levels))
        # A slot with every level at the factory's is an empty one, as the radio stores it
        hz = s["hz"] if any(drive) else 0
        out.append((hz, drive if hz else EMPTY[1], tuple(lv["reference"] for lv in levels)))
    used = [hz for hz, _, _ in out if hz]
    if len(used) != len(set(used)):
        raise CalibrationError("the file has two slots on one frequency")
    return out


def _same(blocks):
    """Whether two slot frequencies clash on the radio: the same frequency, or with blocks the same 10 MHz block."""
    return (lambda a, b: a // BLOCK_HZ == b // BLOCK_HZ) if blocks else (lambda a, b: a == b)


def plan(current, target, blocks=False):
    """The writes that turn current into target, both [(hz, drives)]: [(slot, new, old)]. The radio keeps each
    frequency in one slot only (with blocks, each 10 MHz block), so a slot is written after the one that holds its new
    frequency or block has let it go; two slots that trade them need one cleared first. new = EMPTY clears: the
    request names the old frequency."""
    same = _same(blocks)
    now = list(current)
    ops = []
    pending = [i for i in range(len(target)) if now[i] != target[i]]

    def holders(i):
        return [j for j in range(len(now)) if j != i and now[j][0] and same(now[j][0], target[i][0])]

    while pending:
        free = next((i for i in pending if not target[i][0] or not holders(i)), None)
        if free is None:
            held = next(j for i in pending for j in holders(i))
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


def simulate(current, ops, blocks=False):
    """Runs ops against current as the radio's SLOT_STORE does (core/settings/settings.c pa_store): the slot must hold
    what the request expects, a frequency lives in one slot, and with blocks a save may not go into a 10 MHz block
    another slot holds (a clear may). Returns the slots after, or raises CalibrationError for the first refused
    write."""
    same = _same(blocks)
    now = list(current)
    for n, (slot, new, old) in enumerate(ops):
        hz = new[0] or old[0]
        clear = not any(new[1])
        why = None
        if now[slot] != old:
            why = "it doesn't hold what the write expects"
        elif clear and now[slot][0] != hz:
            why = "a clear names another frequency"
        else:
            for i, (other, _) in enumerate(now):
                if i != slot and other and (other == hz or (not clear and blocks and same(other, hz))):
                    why = f"slot {i + 1} holds {'that frequency' if other == hz else 'its 10 MHz block'}"
                    break
        if why:
            raise CalibrationError(f"write {n + 1} of {len(ops)} would be refused: slot {slot + 1}, {why}. Nothing "
                                   "was written")
        now[slot] = EMPTY if clear else (hz, tuple(new[1]))
    return now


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
    if len(wanted) > len(current) and any(hz for hz, _, _ in wanted[len(current):]):
        raise CalibrationError(f"the file has {len(wanted)} slots in use and this radio has {len(current)}")
    wanted = (wanted + [(0, EMPTY[1], ())] * len(current))[:len(current)]
    target = [(hz, drive) for hz, drive, _ in wanted]
    flag = blocks = info.get("patune.level_menu") == "1"     # a 10 MHz block holds one slot
    if blocks:
        used = [hz // BLOCK_HZ for hz, _ in target if hz]
        if len(used) != len(set(used)):
            raise CalibrationError("the file has two slots in one 10 MHz block")
    ops = plan(current, target, blocks)
    if not ops:
        return lines + ["The radio already holds this calibration."]
    # Every write is checked before the first one: in order, against the slots each one finds
    if simulate(current, ops, blocks) != target:
        raise CalibrationError("these writes wouldn't give the file's slots. Nothing was written")
    check = info.get("patune.slot_check") == "1"     # the radio checks a slot's drives without storing them
    with Tuner(dbg, link, **(tuner_args or {})) as tuner:
        # Every frequency is checked before the first write
        for hz, drive, refs in wanted:
            if not hz:
                continue
            levels = levels_of(tuner.level_info(hz))
            for l, d in enumerate(drive):
                if not d:
                    continue
                lv = levels[l] if l < len(levels) else None
                if not fits(levels, l, d):
                    name = lv["name"] if lv else f"level {l}"
                    raise CalibrationError(f"{hz / 1e6:.5f} MHz, {name}: the radio doesn't allow the drive {d}")
                if l < len(refs) and refs[l] and refs[l] != lv["reference"]:
                    lines.append(f"Note: {hz / 1e6:.5f} MHz, {lv['name']}: the radio's own drive is "
                                 f"{lv['reference']}, and the file's was {refs[l]}.")
            bad = disorder(levels, drive)
            if bad is not None:
                raise CalibrationError(f"{hz / 1e6:.5f} MHz, {levels[bad]['name']}: the drive is lower than the level "
                                       "under it")
            if check:   # and by the radio's own rules, which store nothing here
                slot = wanted.index((hz, drive, refs))
                try:
                    link.request(dbg.PATUNE, store_request(dbg, slot, (hz, drive), current[slot], flag=FLAG_CHECK))
                except dbg.DebugLinkError as e:
                    raise CalibrationError(f"{hz / 1e6:.5f} MHz: the radio doesn't allow these drives ({e}). Nothing "
                                           "was written") from e
        for n, (slot, new, old) in enumerate(ops):
            hz = new[0] or old[0]       # the radio must be on the frequency the request names
            tuner.level_info(hz)
            request = store_request(dbg, slot, (hz, new[1]), old, restored=flag and n == len(ops) - 1)
            for attempt in range(retries):
                try:
                    link.request(dbg.PATUNE, request)
                    break
                except dbg.DebugLinkError as e:
                    if attempt == retries - 1:       # a busy frequency refuses until the radio is idle
                        done = f"{n} of {len(ops)} writes were made. " if n else "Nothing was written. "
                        raise CalibrationError(f"the radio refused to write slot {slot + 1} ({e}). {done}"
                                               "Load the file again when the frequency is clear.") from e
                    tuner.sleep(0.25)
    if tuner.note:
        lines.append(tuner.note)
    after = slot_list(dbg, link)
    if after != target:
        raise CalibrationError("the radio's slots don't match the file after writing. Load the file again")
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

    def __init__(self, dbg, board="Fake", uid=(1, 2, 3), slots=(), menu=True, free=False, count=3, check=False):
        self.free, self.check = free, check
        self.reject = set()     # frequencies whose drives the radio's own rules refuse, which LEVEL_INFO can't show
        self.dbg, self.board, self.uid, self.menu = dbg, board, uid, menu
        self.slots = list(slots) + [EMPTY] * (count - len(slots))
        self.in_vfo, self.hz, self.tx_hz, self.mode = False, 446000000, 441000000, "dmr"
        self.tones = {1: "ctcss:885", 2: "none:0"}
        self.restored = 0
        self.stores = []
        self.checks = []        # slots checked with FLAG_CHECK
        self.busy = 0           # how many stores to refuse, as a busy frequency does

    def version(self):
        return {"board": self.board, "release": "v0.15.10", "git": "abc"}

    def chip(self):
        return {"uid": self.uid}

    def view(self, sections=None):
        return {"vfo": "1" if self.in_vfo else "0", "rx_hz": str(self.hz), "tx_hz": str(self.tx_hz),
                "ch.mode": self.mode, "ch.rx_tone": self.tones[2], "ch.tx_tone": self.tones[1]}

    def vfo(self, on):
        self.in_vfo = on

    def vfo_set(self, hz):
        offset = self.tx_hz - self.hz if (hz < 300000000) == (self.hz < 300000000) else 0
        self.hz, self.tx_hz = hz, hz + offset

    def dmr_fields(self, mode=None):
        self.mode = mode

    def tone(self, which, kind, value):
        self.tones[which] = f"{kind}:{value}"

    def request(self, cmd, payload=b""):
        dbg, op = self.dbg, payload[0]
        assert cmd == dbg.PATUNE
        if op == dbg.PATUNE_OP_INFO:
            text = "patune.level_slots=1\npatune.level_step=16\n" + ("patune.level_menu=1\n" if self.menu else "")
            text += "patune.slot_check=1\n" if self.check else ""
            return 0, text.encode()
        if op == dbg.PATUNE_OP_SLOT_LIST:
            return 0, b"".join(struct.pack(f"<I{LEVELS}H", hz, *d) for hz, d in self.slots)
        if op == dbg.PATUNE_OP_LEVEL_INFO:
            ready = self.in_vfo and self.mode == "fm" and self.hz == self.tx_hz and self.tones[1] == "none:0"
            text = f"hz={self.tx_hz}\nready={int(ready)}\nlevels=5\n" + ("free=1\n" if self.free else "")
            for l, (lv, name) in enumerate(zip(self._levels(), self.NAMES)):
                text += f"level.{l}={lv['reference']}|{lv['min']}|{lv['max']}|0|{name}\n"
            return 0, text.encode()
        assert op == dbg.PATUNE_OP_SLOT_STORE
        slot = payload[1]
        hz, old_hz, *rest = struct.unpack_from(f"<II{LEVELS}H{LEVELS}H", payload, 2)
        new, old = tuple(rest[:LEVELS]), tuple(rest[LEVELS:])
        clear = not any(new)
        flagged = len(payload) == 11 + 4 * LEVELS
        flag = payload[-1] if flagged else 0
        if flagged and (not self.menu or flag > (FLAG_CHECK if self.check else FLAG_RESTORED)):
            raise dbg.DebugLinkError("bad argument")
        if not self.in_vfo or self.hz != hz or self.tx_hz != hz or self.mode != "fm":
            raise dbg.DebugLinkError("refused")
        # The drives first, as debuglink_patune.c does (pa_presets_valid): the bounds and the order
        levels = self._levels()
        if hz in self.reject or not all(not d or fits(levels, l, d) for l, d in enumerate(new)) or \
                disorder(levels, new) is not None:
            raise dbg.DebugLinkError("bad argument")
        if flag == FLAG_CHECK:
            self.checks.append(slot)
            return 0, b""
        if self.busy:
            self.busy -= 1
            raise dbg.DebugLinkError("refused")
        # As pa_store: one slot per frequency and, with the menu, a save never into a block another slot holds
        for i, (other, _) in enumerate(self.slots):
            if self.menu and not clear and other and i != slot and other != hz and other // BLOCK_HZ == hz // BLOCK_HZ:
                raise dbg.DebugLinkError("refused")
            if other == hz:
                if i != slot:
                    raise dbg.DebugLinkError("refused")
                break
        if self.slots[slot] != (old_hz, old) or (clear and old_hz != hz):
            raise dbg.DebugLinkError("refused")
        self.slots[slot] = EMPTY if clear else (hz, new)
        self.stores.append((slot, flagged))
        self.restored += flag == FLAG_RESTORED
        return 0, b""

    def _levels(self):
        return [{"name": name, "reference": ref, "min": max(994, ref - 100), "max": ref + 100, "alias": l,
                 "free": self.free} for l, (ref, name) in enumerate(zip(self.REFERENCE, self.NAMES))]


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
    # the VFO is as it was, but for the offset, which the user is told about
    check(not src.in_vfo and src.hz == 446000000 and src.mode == "dmr" and src.tones[1] == "ctcss:885", "restore")
    check(note is not None and "offset" in note, "offset note")
    data = json.loads(json.dumps(data))

    empty = _FakeRadio(dbg)
    lines = put(empty, data)
    check(empty.slots == src.slots and "Calibration loaded." in lines, "load into empty")
    check(empty.restored == 1 and empty.stores == [(0, False), (1, True)], "only the last write says restored")
    n = len(empty.stores)
    check("already" in put(empty, data)[-1] and len(empty.stores) == n, "the same file writes nothing")

    older = _FakeRadio(dbg, menu=False)
    put(older, data)
    check(older.stores == [(0, False), (1, False)], "no flag without the menu")

    swapped = _FakeRadio(dbg, slots=[b, a])
    put(swapped, data)
    check(swapped.slots == src.slots and swapped.restored == 1, "slots that trade frequencies")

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

    # A slot whose block another slot still holds is written after that one moves (item 134: the first write went in,
    # then the radio refused the second); the writes are checked in order before the first one
    blk = [(466000000, drives(l1=1100)), (447000000, drives(l1=1090)), (146000000, drives(l2=1450))]
    blk_data = json.loads(json.dumps(save(dbg, _FakeRadio(dbg, slots=blk), tuner_args=quick)[0]))
    held = [(146520000, drives(l2=1464)), EMPTY, (446000000, drives(l1=1088))]
    exact = plan(held, blk)
    try:
        simulate(held, exact, blocks=True)
        fails.append("the frequency-only order is refused by the block rule before any write")
    except CalibrationError as e:
        check("write 2 of" in str(e) and "Nothing was written" in str(e), "and says which write")
    check(simulate(held, plan(held, blk, blocks=True), blocks=True) == blk, "the block order works")
    r = _FakeRadio(dbg, slots=held)
    put(r, blk_data)
    check(r.slots == blk and r.restored == 1, "a block another slot holds is written after it moves")
    r = _FakeRadio(dbg, slots=[blk[1], blk[0], EMPTY])
    put(r, json.loads(json.dumps(save(dbg, _FakeRadio(dbg, slots=[blk[0], blk[1]]), tuner_args=quick)[0])))
    check(r.slots == [blk[0], blk[1], EMPTY], "two slots that trade blocks")
    # Where the radio checks a slot itself (patune.slot_check), it does so for every slot before any write
    r = _FakeRadio(dbg, slots=held, check=True)
    put(r, blk_data)
    check(r.slots == blk and sorted(r.checks) == [0, 1, 2], "each slot checked by the radio")
    r = _FakeRadio(dbg, slots=held, check=True)
    r.reject.add(146000000)
    refuses(lambda: put(r, blk_data), "a slot the radio's own check refuses")
    check(not r.stores and r.slots == held, "before any write")
    r = _FakeRadio(dbg, slots=held)
    put(r, blk_data)
    check(not r.checks, "no check where the radio doesn't offer it")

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

    print(f"crucible_calibration self-test: {'FAILED: ' + '; '.join(fails) if fails else 'passed'}")
    return 1 if fails else 0


if __name__ == "__main__":
    import sys
    if sys.argv[1:] == ["--self-test"]:
        sys.exit(self_test())
    sys.exit("use rfoundry_debug.py patune slots --save FILE or --load FILE; --self-test checks this module")
