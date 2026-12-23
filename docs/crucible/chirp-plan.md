<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# CHIRP support for Crucible radios: investigation and plan

Status: **Decided by Dave on 2026-12-23 (item 170); phase 1 built.** Targets `releases/0.16`. No firmware change, no radio touched. CHIRP was read from a
shallow clone of `github.com/kk7ds/chirp` at commit `d8e3d7d6e83b` (2026-12-22), kept outside this repository and
deleted afterward. File names below are in that clone's `chirp/` package unless a path starts with `docs/`, `site/`,
`tools/` or `core/`.

## 0. Decisions (Dave, 2026-12-23, item 170) and the state of 0.16

### 0.1 Decisions

| # | Decision | Effect on this plan |
|---|---|---|
| D1 | **One `Crucible` entry in CHIRP is the target, later.** Detection is **not written**: it is designed in section 14 and built last (phase 5b), and it stays off until Dave benches the probe on one radio of each family (a Mini5 and a DM-32UV-style radio). Per-radio entries that open image files ship first. Detection refuses when both protocols answer or the answer is ambiguous, and never guesses or takes the first response. CHIRP's own `Baofeng UV-5R Mini` entry keeps working unchanged | Answers Q12, Q13, Q14 and Q8. Section 14 stands. Phase 5b ships it after the bench |
| D2 | **Revive the closed `chirp/driver` work.** New branch content, the old branch never force-pushed. A new ADR with the next free number supersedes the closed PR #104 | Answers Q3 and Q11. The ADR is [017](adr/017-chirp-driver.md) (010 is taken on `main`) |
| D3 | **The work lands on `releases/0.16`** | This plan and PR #597 (which replaced #595) target that branch |

### 0.2 Answered questions

| Q | Answer |
|---|---|
| Q3 | Our own driver, revived. No CHIRP code is copied |
| Q8 | One Crucible entry that reads the identity from the radio is the target (D1); per-radio entries first, each with its own power levels from the generated table |
| Q11 | Reversed. 0.5.0's "editor, not CHIRP" choice does not apply to this work |
| Q12 | One entry, once detection is benched |
| Q13 | The stock `Baofeng UV-5R Mini` entry stays unchanged. The Crucible entry only hands back the same class |
| Q14 | Detection is off until Dave benches the probe |

Still open: Q1, Q2, Q4, Q5, Q6, Q7, Q9, Q10. Phase 1 follows my recommendation for Q1 and Q2 (any tag locks a channel; an
unreadable settings area locks the image), which Dave can relax.

### 0.3 What changed in 0.16 since the plan was written

Read from `origin/releases/0.16` (`f0346ba1a`) and the files named.

| Topic | State in 0.16 |
|---|---|
| Radio list | `crucible.toml [radios]` lists eight boards: `d578uv`, `d578uva`, `db25d`, `dm1701`, `dm32`, `dm36`, `md9600`, `mduv380` (seven radios; the AT-D578UV has two boards by MCU). `d578uv` and `dm36` are experimental. The generated driver table has nine rows (the MD-UV380 has two images). `tools/crucible_chirp_radios.py` rebuilt it from the registry without change to the tool |
| Duplicate model names | The two AT-D578UV boards share a maker and model, so the driver names the second `(AT-D578UV-AT32)`. CHIRP refuses a duplicate driver id |
| Codeplug layout | Unchanged: `open-firmware-cps.md` 7.2 and 7.3 differ only in the quick-key range. The channel record, in-use bitmaps, zone table (68 x 80) and the tag key 0x0400 + n - 1 are as before |
| Quick-key slots | EEPROM 0x7524-0x753D, 13 entries (was 10). Inside a sector the driver never writes; in phase 2 the whitelist must not include it |
| Settings area keys | New records 0x000B (WIRES-X favorites) and 0x000C (Quick Watch) in `codeplug-settings.md` 3.5 and 3.6. The driver reads the area only for tags and never writes it |
| Fast codeplug | The `CODEPLUG` command takes an area byte: area 1 voice prompts, area 2 theme packs (`cps-fast.md` 3.8 and 3.9), and the info reply is 34 bytes. These areas are outside the codeplug image and outside this driver |
| CPS shim | Unchanged apart from the key range; writes still refuse the settings ring, the journal and the native area, and calibration accepts only its own bytes (`cps-protocol.md` 2.3) |
| Air band | The Codeplug Editor's CHIRP CSV now imports air band AM rows as receive-only FM (`chirp.js`). The driver locks such a record: it shows as an immutable placeholder with its reason, since the radio plays it as AM and CHIRP's FM fields would misstate it (section 5, fact 7). Whether CHIRP should show and edit AM is open (phase 2) |
| Mini5 | **Not in 0.16.** The Mini5 work is on the unmerged `mini5` branch (docs under `docs/mini5/`, tools under `tools/mini5/`); `releases/0.16` has no `docs/mini5`, and `crucible.toml` does not list it. Section 14 still describes it from that branch |
| ADRs | 010 is the DMR talkgroup record, 015 views, 016 the computer-tethered radio. The CHIRP record is 017 |
| Codeplug regression check | Unchanged: goldens in `site/tests/cpgoldens.mjs`, vectors in `tests/vectors/codeplug` |
| Radio table check | `tools/ci.sh` registry step runs `crucible_chirp_radios.py --check` |

One thing to check in phase 3: the generated table gives `db25d` a codeplug base of 0 but `dm32` and `dm36` 0x700000, while
`open-firmware-cps.md` 7.1 says the HR_C7000 radios add 0x700000. The driver does not use the base yet. The debug link's
CODEPLUG INFO, not the table, must supply it (ADR 017, decision 3).

### 0.4 Phase 1 (built, read only)

Files: `tools/chirp/crucible_chirp.py`, `tools/crucible_chirp_radios.py`, `tests/host/chirpDriverTest.py`,
`site/tests/chirpgoldens.mjs`, [ADR 017](adr/017-chirp-driver.md), a `CREDITS.md` row, and the `tools/ci.sh` table check.
It reads an image file and shows channels and zones. It has no serial code and changes no channel, zone or setting.
It writes two kinds of file, both whole copies of the image it read: the importer's `.img` (`--make-img`, a name
ending in `.img`), and CHIRP's File > Save As of an opened image. Each is a new file: a name that is taken (the source,
an earlier Save As of the same tab, a link to either, anything else) is refused, so a change another tool made there
is never undone, and a failed write leaves no file. The name is taken in one step that fails when it exists (a hard
link, or a rename on Windows); a disk without hard links is refused. CHIRP's own File > Export (CSV), Copy, Copy
portable, paste and File > Import into another radio are refused, by objects the driver hands CHIRP: every row's
power (`CruciblePower`) raises a RadioError when CHIRP converts, compares or pickles it, so Export stops before it
opens its file; every row (`CrucibleMemory`) refuses a new number or immutable list, which paste and Import set on
their first row, before a gap can erase a destination channel, and which `import_mem` sets on its copy whatever the
destination's power levels; a row keeps its data out of its `__dict__`, so a plain copy (`Memory.clone`,
`import_mem(mem_cls=...)`) holds none of it, and `to_csv` refuses; and `chirp_common.mem_to_text` (Copy portable)
refuses a Crucible row. CHIRP's menus stay: they fail with an error, or (Copy) with an empty clipboard. CHIRP's
Export gives the driver no say over the path it writes, and CHIRP cannot carry a lock, digital settings or a power
without watts, so no transfer of a Crucible row completes. The Codeplug Editor's CHIRP CSV export is the CSV route. Tests: T1 (identity round
trip on the eight goldens), T5 (read part: every channel locked or not as the rule says), T6 (tag cases), T7 (a newer,
bad or unreadable settings area), T8 (a foreign or old zone layout), the zone read, and the CHIRP classes when CHIRP
imports. The old driver's serial code, edit methods and delete are not carried over.

### 0.5 Every way CHIRP reads or moves a Crucible row (phase 1)

Checked against CHIRP `d8e3d7d6e83b` (`chirp/wxui/memedit.py`, `bankedit.py`, `printing.py`, `chirp/import_logic.py`,
`chirp/drivers/generic_csv.py`, `chirp/cli/main.py`). A path that is not in this table is not reviewed: add it here,
with its guard and a test, before relying on it. The tests are in `tests/host/chirpDriverTest.py`; those that run
CHIRP's own code take the method from the pinned source (`chirp_method`, `chirp_methods`).

| Path | What CHIRP reads or does | Guard | Test |
|---|---|---|---|
| Grid: Frequency, Name | `format_freq(freq)`, the name | Decoded from the record; a locked row shows what decodes, `freq` and `name` immutable | goldens, fuzz |
| Grid: Tone Mode, Tone, ToneSql, DTCS Code, RX DTCS, DTCS Pol, Cross Mode | The tone fields | Decoded tone words; a locked row shows them only from a readable record whose tone words the spec defines (`tone_exact`) and CHIRP has, else none and "tones unknown" in its comment; all immutable on a locked row | `test_r3_tone_view`, `test_r7_locked_readouts` |
| Grid: Duplex, Offset | `duplex`, `format_freq(offset)` | The transmit state the radio uses (`Codeplug.transmits`): a live tag's flag bit 0 in place of the record's receive-only bit (channel-modes.md 2.3). It transmits: the editor's rule (`+`/`-` up to 100 MHz, else `split`). It does not: `off`. Not known (a record the radio cannot read, or a settings area that does not prove the tags): `off` and "transmit unknown" in the comment | `test_r4_csv_export`, `test_r5_export`, `test_r8_live_tag_tx` |
| Grid: TX Frequency (View > Use TX Frequency Workflow) | `freq + offset` (`offset` for split, `freq + offset * 1` for `off`); locked when `txfreq` is in `immutable` | The same transmit state; `txfreq` in a locked row's `immutable`; `NoTransmitOffset` makes `off` show 0.000000, never the receive frequency | `test_r7_tx_workflow`, `test_r8_live_tag_tx` |
| Grid: Mode | `mode` | FM or NFM for a proven plain channel; `DMR` for every locked row (section 5, rule 1), the real kind in **Crucible mode** and the comment | `test_tags`, fuzz |
| Grid: Skip | `skip` | `S` for the scan skip bit (0x10) of every row with a readable record, locked or not; `S` for a slot with no readable record (the radio scans none), with "skip unknown" in its comment | `test_r4_csv_export`, `test_r7_locked_readouts` |
| Grid: Power; Properties: Power | `str(power)`; the column shows only when `valid_power_levels` has entries; Properties selects the choice whose text matches, else the first | Every label, `Radio` and `Unknown` are the choices (`CruciblePower`); `Unknown` for a locked row with no readable record or a byte above 10, with "power unknown" in its comment | `test_r6_properties_power`, `test_r7_locked_readouts` |
| Grid: Comment, extras (Crucible mode, Crucible power) | Text | The lock reason, the unknown fields, a label without watts; extras immutable | `test_r4_csv_export` |
| Grid: Tuning Step | Hidden (`has_tuning_step` off) | None needed | |
| Properties dialog | A `dupe()` of the row, the same columns, immutable ones disabled | As the grid; `dupe` keeps `CrucibleMemory` | `test_r6_properties_power`, `test_r6_no_power_dest` |
| Zones (banks) view | Name and `format_freq(freq)` | Read only (`CrucibleZones` refuses changes) | `test_zones`, `test_banks` |
| File > Print | The grid's columns (`render_value`) | As the grid | |
| Developer: raw memory, `debug_dump`, `chirpc --get-mem` | `get_raw_memory`, `repr`, `str(memory)` | Text only; nothing moves | |
| Grid: Filter (`memquery`) | `freq / 1000000` and the fields, to match rows | Read only; it selects rows, nothing moves | |
| Developer: Reload Driver | In place: `rclass(None)`, then `_mmap`; with the file: `rclass(filename)` | In place is refused (the class opens image files only, and `_mmap` cannot be set); with the file, the file is read again | `test_r8_overrides`, `test_r3_constructor_alias` |
| File > Export (CSV) | `import_mem(CSVRadio, ..., mem_cls=Memory)` per row, then `CSVRadio.set_memory`, then the file | `CrucibleFreq` refuses `_import_freq`'s comparison and `CruciblePower` its conversion, so Export stops before CHIRP opens its file, for any selection (empty rows too: `CSVRadio.set_memory` converts their power) | `test_r5_export` |
| Copy, drag and drop | `pickle.dumps` of the rows and features; TSV text through `TSVRadio.set_memory` | `CruciblePower` refuses pickling and conversion; CHIRP catches both and puts nothing on the clipboard (no error is shown) | `test_r5_export`, `test_r6_portable_copy` |
| Cut | Copy, then delete the rows | As Copy; the delete is refused with an error (read only) | `test_chirp` |
| Copy portable | `chirp_common.mem_to_text(row)` | The driver wraps `chirp_common.mem_to_text` and refuses a Crucible row or a copy of one, with an error. CHIRP's copy handler looks the name up at call time; code that bound the function earlier bypasses the wrapper | `test_r6_portable_copy` |
| Paste and File > Import into another radio | `_cb_paste_memories`: clears each row's `immutable` and renumbers it, then erases gaps and imports rows | `CrucibleMemory` refuses a new `immutable`, `number` or `extd_number`, so the loop stops at its first row (always an occupied one), before a gap erases a destination channel | `test_r6_import_gap` |
| `import_logic.import_mem`, default form, any destination | `dupe()`, clear `immutable`, then the helpers | The sealed `CrucibleMemory` copy refuses the cleared list; `CrucibleFreq` refuses `_import_freq` | `test_r6_no_power_dest`, `test_r7_explicit_class` |
| `import_logic.import_mem` with `mem_cls`, with or without `overrides`, any destination (also DMR without power levels) | `mem_cls().clone(row)` (a plain Memory), clear `immutable`, apply the overrides, then the helpers | The clone holds a `Withheld` for every field it did not override; the first helper that reads one (`_import_freq`, `_import_name`, `_import_tone`, ...) gets a RadioError | `test_r7_explicit_class`, `test_r8_overrides` |
| Edits in the Crucible tab (cell, Properties, sort, move, insert, delete, `chirpc --copy-mem`, `--set-mem-*`) | `set_memory`, `erase_memory`, renumbering | `validate_memory` reports read only, `set_memory` and zone edits refuse, sealed fields refuse renumbering | `test_chirp`, fuzz |
| Paste or import into the Crucible tab, query sources | `set_memory` on this radio | Refused (read only) | `test_chirp` |
| File > Save, Save As | `save_mmap` | The snapshot, to a new file only (section 0.4) | `test_r3_file_paths`, `test_r4_save_source`, `test_r5_second_save_as`, `test_r6_no_links` |
| Download, Upload, Live | Clone-mode and live radios only | The classes are file-backed: never listed | `test_chirp` |

**The API a row could leave by.** Every public function and attribute of CHIRP `d8e3d7d6e83b` that copies or
serializes a `Memory`, and why none turns a Crucible row into an ordinary one. A row is a `CrucibleMemory`: its data
fields (`freq`, `name`, `vfo`, `rtone`, `ctone`, `dtcs`, `rx_dtcs`, `tmode`, `cross_mode`, `dtcs_polarity`, `skip`,
`power`, `duplex`, `offset`, `mode`, `tuning_step`, `comment`, `extra`) live in a store behind properties, and its
`__dict__` holds a `Withheld` under each name, which refuses every use but `repr`.

| API | What it does with a row | Guard | Test |
|---|---|---|---|
| `Memory.clone(row)` (into any Memory) | Copies `row.__dict__` | The copy gets `Withheld` fields: no data of the row | `test_r8_overrides` |
| `Memory.dupe()` | `self.__class__()`, then the `__dict__` | Stays a `CrucibleMemory` with its own copy of the store, sealed: `number`, `extd_number` and `immutable` refuse new values | `test_r6_no_power_dest`, `test_r8_overrides` |
| `vars(row)`, `copy.copy(row)` | The `__dict__` | `Withheld` fields; `copy.copy` keeps the class, the store and the seal | `test_r8_overrides` |
| `pickle`, `copy.deepcopy` | The `__dict__` and the store | `Withheld` and `CruciblePower` refuse | `test_r5_export`, `test_r8_overrides` |
| `Memory.to_csv()`, `generic_csv.write_memory`, `CSVRadio.save`/`as_string` of rows it holds | `to_csv` | `CrucibleMemory.to_csv` refuses; a clone's `to_csv` reads `Withheld` fields; `CSVRadio.set_memory` stores a `dupe()` (refused before: it clears `immutable`) | `test_r8_serializers`, `test_r5_export` |
| `Memory.__str__`, `__repr__`, `debug_dump`, `debug_diff` | Text of the fields | Text only; a clone's `str` refuses | `test_r8_serializers` |
| `chirp_common.mem_to_text` | Frequency, offset and tones as text | Wrapped: refuses a Crucible row or a copy of one | `test_r6_portable_copy` |
| `chirp_common.FrozenMemory(row)` | A subclass of the row's class, fields copied by `setattr` | Shares the row's store; `Withheld` values are skipped; frozen | `test_r6_no_power_dest` |
| `import_logic.import_mem(dst, rf, row, overrides, mem_cls)` | `dupe()` or `mem_cls().clone(row)`, then `immutable = []`, the overrides and the helpers | Default: the sealed dupe refuses `immutable = []`. `mem_cls`: `Withheld` refuses in the first helper reading an unoverridden field. Overriding every field builds a new memory from the caller's values, none from the row | `test_r6_no_power_dest`, `test_r7_explicit_class`, `test_r8_overrides` |
| `import_logic.import_bank` | Copies zone membership, not channel data | Zones are read only here; no channel data moves | `test_banks` |
| `Memory.really_from_csv`, `_from_csv`, `mem_from_text`, `mem_from_tsv` | Build a memory from text | Their input is text, and every text path out of a row refuses (above) | |
| Mode, frequency and other setters on a row | `Memory.__setattr__` | Values go to the row's own store; CHIRP's checks still run; `set_memory` refuses any change | `test_chirp` |

## 1. Summary

| Question | Answer |
|---|---|
| Does CHIRP already have a driver for our first radio? | Yes, for the **vendor firmware**: `drivers/baofeng_dm32uv.py` (2772 lines, GPL-3.0-or-later, "Copyright 2026 chaffed"). It cannot talk to a Crucible radio: wrong protocol (`PSEARCH`, `PROGRAM`), wrong codeplug layout |
| Has Crucible tried this before? | **Yes.** A complete driver, `tools/chirp/crucible_chirp.py` (1325 lines), was written on branch `chirp/driver` (PR #105, ADR 010 in PR #104). Both PRs were closed on 2026-11-30 so that 0.5.0 could improve the web editor. It edits FM **and** DMR, so it needs a stricter rule. Section 13 |
| Can we mimic an existing driver? | Yes, two ways. Revive our own driver (written from our specs, no CHIRP code in it). For patterns, `baofeng_dm32uv.py` is the closest CHIRP driver for structure, zones and tones, and `btech_uvpro.py` is the best pattern for "show digital, refuse to write it" |
| Does CHIRP support zones? | Yes, as **banks**: `BankModel`, `MTOBankModel` and `NamedBank` in `chirp_common.py`. The DM-32UV driver maps zones onto them. CSV has no zones |
| What do we ship? | One Python file, loaded in CHIRP's developer mode (**Load Module**), or later submitted to CHIRP. GPL-3.0-or-later. It copies no CHIRP code, so it carries Crucible's notice only and CREDITS.md names CHIRP |
| Firmware change? | None expected. The driver speaks the CPS shim (`CONFIG_CPS_OPENFW`) or the fast codeplug command, both already built |
| What exists already? | The Codeplug Editor reads and writes CHIRP CSV (FM only, append or replace) and the UV-5R `.img`. Section 8 |
| The Mini5 (item 169) | It is a Crucible radio on a **different CHIRP driver and wire protocol** (CHIRP's own `UV5RMini`, handshake `PROGRAMCOLORPROU`). CHIRP can tell the two families apart with one `detect_from_serial` step. Section 14 |
| Recommendation | **Revive the `chirp/driver` work for the open-firmware radios** and change its policy: every channel that is not a plain FM channel is read-only and byte-preserved. Keep the Mini5 on its own driver. Offer per-radio entries first, then **one `Crucible` entry** whose detection step picks the right driver once a bench check clears it. Either way, a second identity check runs right before any write. Start with the DM-32UV, read-only, on golden images only |

## 2. Requirements (Dave)

1. Analog channels only. CHIRP never changes a digital channel (DMR, P25, M17, NXDN, YSF).
2. What CHIRP cannot represent is kept byte for byte. A write that would touch it is refused.
3. Reuse a proven driver pattern. No driver from scratch.
4. First radio: DM-32UV, unless the evidence says otherwise.
5. Find out about zones. Do not guess.

## 3. How Crucible exposes its codeplug

| Item | Fact | Source |
|---|---|---|
| Layout | The open-firmware layout (qdmr's), one flat image: "EEPROM" part at 0, "flash" part from 0x20000. RadioFoundry and Crucible use it unchanged; channels of other digital modes are extra keyed records beside it | `docs/spec/open-firmware-cps.md` 7, `docs/spec/channel-modes.md` |
| Channel | 56 bytes. Mode byte at 0x18: 0 FM, 1 DMR. Channels 1-128 at EEPROM 0x3790 (in-use bitmap at 0x3780), 129-1024 in flash banks | `open-firmware-cps.md` 7.3.3 |
| Zone | 68 slots of 0xB0 bytes at 0x8030, 80 channel numbers each, in-use bitmap at 0x8010. The radio adds a virtual "All Channels" zone | `open-firmware-cps.md` 7.3.4 |
| Other digital modes | A keyed record per channel (key 0x0400 + n - 1) in the codeplug settings area, EEPROM 0xE000, one 4 KB sector with a CRC. The base record is a stand-in: DMR, receive only. With tag flag bit 1 the base record is "a channel of its own", and the radio shows the kind's mode in place of the record's | `channel-modes.md` 2.1 and 2.3, `codeplug-settings.md` 1 and 2 |
| Transport A: CPS shim | The open-firmware CPS that qdmr speaks: `R` reads, `X 1/2/3` writes one 4 KB sector, `C 5` closes and the radio re-reads. `X 2` merges only the bytes sent into the pending sector. No checksum | `docs/spec/cps-protocol.md` 2 |
| Transport B: fast codeplug | The debug link's `CODEPLUG` command: CRC-16 frames, block CRC-32, staged power-safe commit. For our own tools; `CONFIG_CPS_FAST` | `docs/spec/cps-fast.md` |
| Host tools | `tools/cps_client.py` (CPS), `tools/cps_fast.py` (fast), `tests/host/cpsSim` (a simulated radio on stdin and stdout) | `docs/dev/cps-and-codeplug.md` |
| DM-32UV port | A UART on the K1 accessory jack at 115200 8N1. No USB data connector. The radio's USB-C only charges | `docs/spec/hardware-dm32.md` 3.11 and UART table |
| Radios on this layout | All boards in `crucible.toml [radios]`. Per-family address offset (0 on STM32, 0x700000 on HR_C7000) and radio type come from the CPS area 9 info | `open-firmware-cps.md` 7.1, `cps-protocol.md` 2.2 |
| Stale vendor codeplug | A radio that ran the vendor firmware keeps its old codeplug in data flash. Crucible never writes there | `docs/spec/dm32-stock-codeplug.md` |

How RadioFoundry handles the same job: it ships **no CHIRP driver**. Its answer is the CHIRP CSV path in the Codeplug
Editor (`site/static/js/codeplug/chirp.js`) and one learned image reader (`chirp_img.js`, UV-5R, written without
reading CHIRP's source, `docs/spec/hardware-uv5r-chirp-image.md`). So a CHIRP driver is new ground. It adds no firmware
protocol: it is another client of the CPS shim, like qdmr and `cps_client.py`. That fits AGENTS.md rule 4, "one way to
do a thing".

## 4. Driver survey

Method: read each file for the memory map, how channels are added and removed, how digital channels are treated, and
how banks work. I did not run any driver. Tests and radios were not used.

| Driver | Radio | Memory map style | Add and remove channels | Digital channels | Zones or banks |
|---|---|---|---|---|---|
| `baofeng_dm32uv.py` | Baofeng DM-32UV, vendor firmware | `CloneModeRadio`. A logical image of 4 KB pages, one per page tag (`IMAGE_TAGS`). `bitwise` structs. Upload writes only pages that differ (`UPLOAD_TAGS`), reads each back. `NEVER_WRITE` for calibration | A channel count (`ch_count`) in the header. `set_memory` on an empty slot writes a template record, clears skipped slots, raises the count. Delete clears the record, drops it from zones and scan lists, lowers the count | `valid_modes = ['FM','NFM','DMR']`. Mode `DMR` from the channel type nibble. **Edits digital channels** and can switch a channel between analog and digital (`set_memory`, around line 2715). Not acceptable for us as is | `DM32UVZoneModel(MTOBankModel)`: 250 zones of 64 members, named, order kept, channel in many zones, one "New zone" spare |
| `btech_uvpro.py` | BTECH UV-PRO | `LiveRadio` over a framed protocol, not a memory map | Per record | `DMR` shown only so a record can display (line 381, 425). **Writes refused**: `_apply` raises (line 506), `validate_memory` adds a `ValidationError` naming the other tool (lines 574-580), and an edit of a record it did not decode is refused (lines 646-647). Edits "only CHIRP-modelled fields of a decoded record" (line 502) | None (`has_bank = False`) |
| `tyt_uvl15w.py` | TYT UVL-15W | `CloneModeRadio`, USB CDC framed packets, `bitwise` | Per channel | Not a DMR radio | `UVL15WZoneModel(MTOBankModel)`: each channel holds a bitmap of its zones and each zone an ordered channel list, "kept in step" (line 519). Closest in zone mechanics to a flat zone table |
| `anytone_iii.py` | AnyTone D878UV family | `CloneModeRadio`, `bitwise`, 2016 lines | Per slot | `valid_modes = MODES + ['AM']`: analog modes only. A digital channel is not edited | `ATBankModel(BankModel)`: banks A-J, one channel in zero or one bank (line 33) |
| `baofeng_digital.py` | Baofeng DM-1701 family and the like | `CloneModeRadio`, `bitwise` | Per slot | **Anti-pattern.** Digital channels show as `FM`/`NFM` with the tone cleared (line 318). `set_memory` calls `raw.fill_raw(b'\x00')` and rebuilds the record (lines 396-415). One edit of such a channel erases its digital fields | `has_bank = False` |
| `anytone_ht.py`, `anytone.py`, `anytone778uv.py`, `anytone_at5189.py` | AnyTone analog and HT radios | `CloneModeRadio` | Per slot | Analog only (`valid_modes` FM, NFM, AM) | No banks |

Not found in this tree: drivers for TYT MD-380, MD-UV380, MD-9600 or Retevis DMR handhelds (the `retevis_*.py` and
`radtel_*.py` files are analog radios). No driver edits a mixed analog and DMR codeplug the way we need except the
DM-32UV one, and that one edits both kinds.

### Ranking

| Rank | Candidate | Use it for | Do not take |
|---|---|---|---|
| 1 | `baofeng_dm32uv.py` | Class structure, `NamedBank` and `MTOBankModel` zones, the tone model (`TONE_MODEL`, tmode and cross modes), `get_features`, name handling, count and bitmap logic, the "write only what changed and read it back" upload, the error text style for a bad cable | Its **layout tables** (stock firmware, from a disassembly of the vendor CPS and firmware: see 7.3). Its freedom to edit `DMR` channels. Its `PSEARCH` and `PROGRAM` link |
| 2 | `btech_uvpro.py` | The refusal rules: `DMR` visible, edits refused with a message, `validate_memory` errors, edit only decoded fields and keep the rest of the raw record | Its live-radio structure |
| 3 | `tyt_uvl15w.py` | Zone mechanics with a flat table and ordered lists kept in step; USB CDC clone loop. Fallback if the DM-32UV zone code proves too tied to the stock paging | Its protocol |

`baofeng_digital.py` is the pattern to avoid.

## 5. Recommended model

A **Crucible clone-mode driver for the open-firmware layout**, registered as vendor `Crucible`, one model per
radio family where layouts or power levels differ. Not the vendor name, so it never collides with the existing
`Baofeng DM-32UV` class and users see Crucible's name (CRUCIBLE.md rule 3).

- Class: phase 1 is a `FileBackedRadio` with `ExternalMemoryProperties` and `ExperimentalRadio` (CHIRP's built-in warning), **not** a `CloneModeRadio`: CHIRP's Download and Upload dialogs list `CloneModeRadio` and `LiveRadio` classes only (`wxui/clone.py`), so a read-only driver is never offered there and cannot open a port. It becomes a `CloneModeRadio` in the phase that adds the serial link (3).
- Image: the flat open-firmware image, as `tools/cps_client.py read` stores it. A CHIRP `.img` is that image plus
  CHIRP's footer. The driver's importer (`--make-img`) adds the footer to a flat image, keeping every byte. The Codeplug Editor and
  `cps_client.py` read the flat image; the editor does not read this `.img` yet (phase 6, optional).
- `memory_bounds = (1, 1024)`. Channels 1-128 live in the EEPROM part and 129-1024 in flash banks. The record format
  is the same, so there is no reason to start at 128.
- `valid_modes = ['FM', 'NFM']` for what CHIRP may write. Digital channels are returned as `mode = 'DMR'` and **every
  field in `mem.immutable`**, so CHIRP's own check (`Memory.__setattr__`, `chirp_common.py` line 411) and
  `check_set_memory_immutable_policy` (line 1410) refuse edits before the driver runs. The driver then refuses again in
  `set_memory` and `validate_memory`, as `btech_uvpro.py` does. Two layers, because CHIRP's UI paths differ (paste,
  insert row, import).
- Edit by **read, modify the decoded fields, write the same record back**. Never `fill_raw` (the
  `baofeng_digital.py` mistake). Bytes the driver does not own (location, signaling ID, SFR bytes, flag bits, the
  reserved bytes) stay as read, as the editor's `records.js` does ("an encoder writes only the fields it owns").
- Zones: `NamedBank` and `MTOBankModel`, section 6.
- Write path: send **only the changed byte ranges** with `X 2` (the shim merges bytes into the pending sector,
  `cps-protocol.md` 2.3). One sector at a time, then read back and compare.
- Tones, offsets, power, bandwidth: as the CSV mapping in `chirp.js` already does, which is tested.

### Safety classification (the core of the design)

**The invariant.** A channel is editable only when every byte-level fact that proves it plain analog FM is verified
in the image as read. The facts are a whitelist, never a list of known bad cases: anything missing, unreadable or
unknown locks the channel, and a fact about the whole image locks every occupied channel. The driver's `Codeplug`
class states them in the same order, and `tests/host/chirpDriverTest.py` takes its expectations from the Codeplug
Editor's own code (`site/tests/chirpclassify.mjs --facts`) and the spec's literal rules, never from the driver.

| # | Fact | Why |
|---|---|---|
| 1 | **The file** is one flat image of a supported size (0xAEE60, or 0x120000 and more), with no CHIRP footer marker inside it, and its footer, when it has one, reads as one JSON object | A marker inside the image would make it end early, and Save As would drop the rest |
| 2 | **The settings area** (0xE000) is a complete, canonical version 1 area: valid, no continuation (bytes 12-15 zero), a 16-byte header, keys unique and in 0x0001-0xFFFE, every tag's fallback readable, and every byte after the data 0xFF | The driver must see every tag. Newer, bad, continued and erased areas hide them (an erased sector is unknown, never "no tags": the `qdmr` region of `cps_client` omits it and no flag or footer value is believed). The header, data length and CRC included, is outside the CRC, so a header that claims less data than the sector holds can hide a tag a writer left there; writers erase the tail (`codeplug-settings.md` 4), so a non-erased tail is unknown |
| 3 | **The layout** is an open-firmware codeplug by the editor's rule (`detect.js` `classify`: bad records at most a quarter of the good), the radio's own subset holds too, the zone layout byte (0x806F) is 0-4, the 80-channel layout, with zones in use or not, and no stock DMR ID sits beside none of ours | The shim refuses writes over another firmware's data (`docs/user/04-programming.md`, Limits). The driver refuses too |
| 4 | **No tag** key exists at 0x0400 + n - 1, live or stale, whatever its value (an empty value is a tag too), and no channel tag (2.1) or system record (7.1, key 0x0100 + n) names the channel as its fallback. A system record too short to hold its fallback (under 28 bytes) is unknown and locks the image. A slot with a tag key and a clear in-use bit is occupied: a locked placeholder, never empty | A tag with flag bit 1 makes an FM-looking base record another mode (`channel-modes.md` 2.3). A stale tag becomes a removed tag when the record is written (2.4). A fallback is bound to its channel's name by a check, and a channel on a system without a fallback of its own uses the system's (7.3; `radio_t3_fallback`), so an edit of the fallback record changes a digital channel. Other references by number (zone priority 0x1E00, Quick Watch 0x000C) carry no check and change no mode, so they do not lock |
| 5 | **The record** is in use and not erased, and its mode byte (0x18) is 0 | DMR and unknown modes are locked |
| 6 | The record is a **good record** by the editor's rule (valid BCD frequencies; a non-empty printable name with only 0x00 or 0xFF after it), and the name is ASCII | The layout rule tolerates a few bad records in an image; each bad one is still locked |
| 7 | Both frequencies are inside one of the radio's **transmit bands** (the generated table) and outside the **listen bands**: broadcast FM 65-108 MHz and the air band 108-137 MHz | The radio plays an FM record in the air band as AM (`core/radio/radio_am.c`, `airband-and-broadcast.md`), and the editor exports it to CHIRP as AM |
| 8 | Each **tone word** is one the spec defines (`open-firmware-cps.md` 7.3.3): none (0 or 0xFFFF), CTCSS of 30.0-300.0 Hz, or DCS with three octal digits and bits 12-13 clear. CHIRP's view also needs a tone CHIRP has | A word the driver reads as "no tone" but the radio may not would change on a write |
| 9 | The **power byte** (0x19) is 0-10 | 0 is the radio's own power, 1-10 a level; anything else is unknown |

**What CHIRP shows of a channel.** The columns follow the Codeplug Editor's CHIRP CSV (`chirp.js` `exportChirp`), and a
test checks them against it: Duplex `+` or `-` up to 100 MHz apart, else `split`, `off` for receive only; Skip `S` for
the scan skip bit (flag 4 bit 4, 0x10); the zone scan's own skip (bit 5, 0x20) has no CHIRP column. **Power**: the
label the radio shows, in the Power column and Properties. The choices are every label of the radio, `Radio` (byte 0)
and `Unknown` (a locked row's unread byte); none carries watts, since CHIRP converts power between radios by watts
and the driver does not invent any. A label without watts is also in the Comment (`Crucible power <label>, no
watts`), and a locked row's Comment says `Locked: <reason>`. No row leaves the driver through CHIRP (section 0.4). Phase 4 can map labels to watts if a board's registry gains measured values.

Further rules:

1. **Locked channels are returned, never dropped.** They show in CHIRP's list as `DMR` with the name and
   frequency, greyed by `immutable`. This keeps zone membership and numbering visible and stops a user from
   "filling a gap" over a digital channel.
2. **No write outside a whitelist.** Writable ranges: the analog channel records in the whitelisted slots, the in-use
   bitmaps (only the bit of an edited slot), the zone table and zone bitmap. Never: settings, the settings area
   0xE000, calibration, VFO records (EEPROM 0x7590, which the shim decodes into settings on write, `cps-protocol.md`
   2.3), quick-key slots, contacts, TG lists, DMR ID database, voice prompts. The ranges are a table in the driver and
   a test checks them.
3. **Delete and clear of a locked channel are refused.** So are copy, cut, paste, insert and move that would land on
   one.
4. **Zones.** Adding or removing an analog channel in a zone rewrites that zone's list. Locked (digital) members keep
   their position and are never removed, even when CHIRP shows the zone as a list it thinks it owns.
5. **A channel that becomes empty** (an analog channel deleted) clears its in-use bit and its tag key must not exist
   (it did not, by test 2).
6. **Back up first.** Before any write the driver saves the image it read as a `.img` next to the working file
   (CHIRP shows the path). Section 9 asks Dave to confirm.
7. **Check before write.** Re-read each sector about to be written and compare it with the image read at the start.
   If the radio changed in between (a user edited on the radio), stop and ask for a new download.
8. **Check after write.** Read everything back. Hash the locked set (digital records, tags, settings area, zone
   members of digital channels) before and after. A mismatch is reported as a failure.
9. **No reboot.** Close with `C 5` (the radio re-reads without a restart). Never `C 6 0`.
10. **The link has no checksum** on the CPS side. The DM-32UV driver's own notes say a CH340 cable flipped bit 7 of
    received bytes (1 in 50 to 1 in 700) while an FTDI cable read 2 MB clean (`baofeng_dm32uv.py`, module docstring).
    A write over CPS must therefore be verified by read-back (rule 8), or sent over the CRC-protected fast
    codeplug command (section 10).

## 6. Zones

| Question | Answer | Evidence |
|---|---|---|
| Does CHIRP core support zones? | Not by that name. It has **banks**: `MappingModel` (line 725), `BankModel` (774), `StaticBankModel` (785), `MTOBankModel` "one memory can be in multiple banks at once" (845), `NamedBank` (767). Features `has_bank`, `has_bank_index`, `has_bank_names` (lines 913-1007) | `chirp_common.py` |
| Does any driver call them zones? | Yes: `DM32UVZoneModel` (`baofeng_dm32uv.py` line 1421, `MTOBankModel`, titled "Zones"), `UVL15WZoneModel` (`tyt_uvl15w.py` line 519), `ZoneMemoryMixin` for the Kenwood TK-x180 and NX-x00 (`tk8180.py` line 387, `nx800.py`) | grep of `drivers/` |
| How many drivers have banks? | `get_bank_model` appears in 28 driver files | `grep -rl get_bank_model drivers` |
| Does CHIRP's CSV carry zones? | No. The header is `Location,Name,Frequency,Duplex,Offset,Tone,rToneFreq,cToneFreq,DtcsCode,DtcsPolarity,RxDtcsCode,CrossMode,Mode,TStep,Skip,Power,Comment`. Our own CSV import puts the rows in new zones named after the file (`docs/user/04-programming.md`) | `site/static/js/codeplug/chirp.js` line 235 |

What a Crucible zone needs from the bank model:

| Crucible | CHIRP | Fit |
|---|---|---|
| 68 zone slots, in-use bitmap | `get_num_mappings`, one spare "New zone" as the DM-32UV driver does | Fits |
| Name, 16 bytes | `NamedBank.get_name` and `set_name` | Fits |
| Up to 80 ordered channel numbers | `get_mapping_memories`, `add_memory_to_mapping` appends | Fits. Order is kept on add and remove. CHIRP cannot reorder inside a zone: lost |
| A channel in many zones | `MTOBankModel` | Fits |
| Zone holds digital channels | Returned as locked memories; never removed | Needs rule 4 above |
| Virtual "All Channels" zone | Not stored | Skip it |
| Per-zone mode records (key 0x1D00, reserved, `channel-modes.md` 5.6) | None | Locked, untouched |

**What we lose if we ignore banks:** zone membership. A CHIRP session could still rename and retune channels, but a
new channel would belong to no zone, so on the radio it shows only in "All Channels". Users would then need the
Codeplug Editor to place it. Phase 1 therefore shows zones as read-only banks; editing them is phase 2.

Open detail: zone editing needs the 80-channel zone layout. The firmware also reads an old 16-channel layout
(`open-firmware-cps.md` 7.2); current tools always write the 80-channel one. The driver refuses zone edits on the old
layout.

## 7. Licensing

### 7.1 CHIRP

`COPYING` is the GPL, version 3. Driver headers say "version 3 of the License, or (at your option) any later
version", for example `baofeng_dm32uv.py`. Crucible is GPL-3.0-or-later (`LICENSE`), so code taken from CHIRP may go
into Crucible. This is a one-way flow: the same file, once changed by us, stays GPL-3.0-or-later.

### 7.2 What a shipped driver needs

| Need | Detail |
|---|---|
| SPDX line and copyright | `# SPDX-License-Identifier: GPL-3.0-or-later` and `# Copyright (c) 2026 David Behnke`. Python files use `#` (AGENTS.md rule 3) |
| Keep CHIRP's notices | A file derived from `baofeng_dm32uv.py` keeps "Copyright 2026 chaffed" and the GPL paragraph. Our line goes **below**, never in place (CRUCIBLE.md rule 5, `FORKING.md`) |
| Credit | An entry in `CREDITS.md` in the same commit that brings the code in (AGENTS.md rule 1). Name CHIRP (kk7ds and contributors), the file, the commit hash and the licence |
| Layout facts | Our layout is RadioFoundry's, MIT. MIT into a GPL file is allowed. Keep the MIT lines of any text we copy from `docs/` |
| No clean-room duty | Crucible does not send work to RadioFoundry (AGENTS.md rule 1). CHIRP's CPS is GPL, our code GPL: no conflict |

### 7.3 One thing to confirm before copying (only if we copy)

If we revive our own driver (section 13), this section does not apply: that driver copies no CHIRP code. It matters only
if Dave prefers to start from the CHIRP file. The CHIRP DM-32UV driver says its layout "was worked out from the vendor CPS (v1.60) and radio firmware", and its
comments cite addresses in the vendor binary (for example "CPS accessors 0x482740-0x482cd0"). AGENTS.md rule 1 keeps
"disassembly of stock firmware" out. The licence of the CHIRP file is fine. The provenance of its layout tables is
what is unclear. The plan therefore takes **structure and plumbing only** and writes the layout from our own spec
(`open-firmware-cps.md`). The stock tag tables are not needed at all. Dave to confirm (section 11, Q3).

### 7.4 What we ship to operators

| Item | Detail |
|---|---|
| The driver | One file, for example `tools/chirp/crucible_openfw.py` in the tree (name open) and in the release ZIP |
| Licence text | GPL-3.0 (`LICENSE`), already in the ZIP, and `CREDITS.md` |
| Notice | The file copies no CHIRP code, so it carries Crucible's GPL-3.0-or-later notice only; [CREDITS.md](../../CREDITS.md) names CHIRP and the commit it was tested with. A short README: tested CHIRP version and commit, how to load it, what it never touches |
| Loading | CHIRP's **File > Load Module** exists only in developer mode (`wxui/main.py` line 855) and shows a long warning that a module can damage the computer or radio (line 1999). Operators must accept that. A module is a `.py` or `.mod` file |
| Hash | `SHA256SUMS`, like the images (CRUCIBLE.md, Build and package) |
| Never | No AMBE, no vendor image, no stock firmware, no recordings (AGENTS.md rule 2) |

An upstream submission to CHIRP is possible later. It would remove the developer-mode step. It sends work outside
the project, so it is Dave's call (Q6).

## 8. What exists today

| Feature | Where | Notes |
|---|---|---|
| CHIRP CSV open | Codeplug Editor, `site/static/js/codeplug/chirp.js` | Append (default) adds FM rows in a new zone named after the file. Replace puts the file's rows in place of **all** channels and zones |
| CHIRP CSV save | Same | Writes FM channels only, "since CHIRP has no DMR" (`docs/user/04-programming.md`) |
| CHIRP `.img` open | `chirp_img.js` | UV-5R only. Layout learned from one image and its CSV |
| Tests | `site/tests/chirp.test.mjs` | CSV mapping, round trip, image reader |

**Gap and risk.** Replace mode deletes digital channels in the Codeplug Editor. That is the user's explicit choice
there and is outside this plan's scope. Worth a warning in the editor when the codeplug holds digital channels
(note for a later card).

**Why a driver anyway.** CSV is a copy and paste of channel rows, with no live link to the radio. A driver gives
CHIRP's download from radio, edit, upload cycle, which is what CHIRP users expect, and CHIRP's repeater and
frequency import tools work on the radio's own channels.

## 9. Tests that prove digital channels are untouched

All run on the host. No radio. Any run that opens a port sets `RFOUNDRY_PORT`, `RFOUNDRY_DEBUG_PORT` and
`CRUCIBLE_DEBUG_PORT` to `/nonexistent/no-radio`.

| # | Test | Pass condition |
|---|---|---|
| T1 | **Identity round trip.** Load each golden image (`tests/vectors/codeplug`, the editor's `cpgoldens.mjs`: FM, DMR, DMR AES, P25, NXDN, YSF, M17, trunking, another editor's layout) in the driver. No edit. Phase 1: Save As to a new file. From phase 2: produce the upload | Zero changed ranges. Output bytes equal the input |
| T2 | **Edit an analog channel.** Change name, frequency, tone, power, bandwidth. Produce the upload | Only that channel's record differs, and only the bytes the driver owns. SHA-256 of every other byte equal |
| T3 | **Locked set hash.** In T2, hash the digital channel records, all tag keys, the settings area sector, zone members of digital channels, the VFO, settings, contacts and calibration areas | Identical before and after |
| T4 | **Add and delete analog channels** in a free slot, in a slot next to a digital channel and across the 128/129 bank boundary | Bitmaps change only at the edited slots. Neighbors unchanged |
| T5 | **Refusals.** `set_memory` on each digital channel: edit, empty, change mode to FM, paste over, insert and move. Also `validate_memory` | Every one raises or reports an error. Zero bytes changed |
| T6 | **Tag cases.** FM base record with a live tag and flag bit 1; DMR receive-only stand-in; stale tag; unknown kind byte; unknown mode byte | Each is locked |
| T7 | **Unreadable settings area.** Make it `newer`, `bad` and truncated | The whole image is read-only. Any write is refused |
| T8 | **Foreign layout and old zone layout.** An image holding another firmware's data; a 16-channel zone image | Write refused. Zone edits refused on the old layout |
| T9 | **Zones.** Add and remove an analog channel in a zone that holds digital members | Digital members keep their order. Zone length and bitmap correct. Full zone (80) refused |
| T10 | **Whitelist.** For random edit sequences (property test, fixed seed), compare the written ranges with the whitelist table | No byte outside the whitelist is ever written |
| T11 | **Fuzz.** Random analog edits on every golden | The locked-set hash never changes |
| T12 | **Against the radio code.** Drive the driver through a fake serial port wired to `tests/host/cpsSim` (as `cps_client.py --exec` does). Read, edit, write, close | `cpsSim --detail` before and after: every digital record and its mode fields equal, the edited analog channel as expected |
| T13 | **Editor cross-check.** Decode the written image with `site/tests/cpdump.mjs` | Same as the dump of T12 |
| T14 | **CHIRP's own suite.** Run `tests/test_drivers` style checks for the new class in a venv | Pass, or the exception is listed in a documented xfail with a reason. CHIRP's generic test sets random memories, so locked channels need an explicit rule there |
| T15 | **Link faults.** Flip a bit in a read reply; cut the write in the middle; the radio changes a sector between read and write | Read-back or check-before-write stops and reports |
| T16 | **Detection.** Fake cables (the Mini5 `Pipe` pattern) into `cpsSim` and into the Mini5 state machine. Probe each; wrong radio; silent port; garbage reply | The right class returns; a wrong or silent port raises; **zero write calls** reach either side; no write follows a failed identity at upload (G3) |

The test code would sit in `tests/host` (a Python test, run by the CI `python` step) with CHIRP pinned to a commit in a
`requirements` file for tests only. If CI should not depend on a network fetch of CHIRP, vendor nothing and skip the
CHIRP-suite test (T14) when CHIRP is missing, with `rfoundry_hil.skip`-style reasons as for HIL. This is an open
question (Q5). A HIL test for a real radio follows the repo rule: opt-in, entry in `tests/hil/features.toml`, marker
`@pytest.mark.feature("chirp")`.

## 10. File format and transport options

| Option | What | For | Against |
|---|---|---|---|
| F1: file only (today) | Codeplug Editor exports CHIRP CSV, opened with CHIRP's CSV driver | Already shipped, no new code | No radio link, no zones, FM only, no round trip of the radio's own state |
| F2: image file | The driver defines a `.img` of the flat image. The editor and `cps_client.py` read and write the same bytes | One image for all tools. The driver is testable on files before any radio | The editor reads only the UV-5R `.img` today; reading ours is a small job (footer check) |
| L1: live clone over CPS | The driver speaks the CPS shim (`R`, `X 1/2/3`, `C 5`) over the K1 cable or USB CDC | Exists on every radio. The same cable the vendor software and CHIRP's vendor driver use | No checksum; a bad cable can flip bits (section 5, rule 10); needs read-back verify |
| L2: live clone over the fast command | The driver speaks the debug link `CODEPLUG` command (CRC-16 frames, block CRC, staged commit) | Integrity, power-safe commit, only changed blocks move | More code to vendor in a single `.py`; needs `CONFIG_CPS_FAST` on the build |
| L3: CHIRP `LiveRadio` | Per-channel commands | None exist | Would need new firmware. Rejected |

Recommendation: **F2 then L1, with read-back verify, and L2 as a later hardening step** (Q4). Reads are the safest
first live step, and F2 lets all logic be proved on files first.

Flash and firmware impact: **none expected.** No new command, no new `CONFIG_` switch, no change to `board_t`.
Both transports are built today. If Dave chooses L2, check that the build has `CONFIG_CPS_FAST` (default on with
`CONFIG_CPS_OPENFW`). Nothing in this plan needs a feature-matrix row (`docs/build-config.md`). If a row is wanted for
"CHIRP driver", it goes with the code, not before.

## 11. Open questions for Dave

| # | Question | My recommendation |
|---|---|---|
| Q1 | Lock a channel with a **stale** tag (test 2 in the classification), or treat it as plain FM? | Lock it. It is cheap and keeps your "preserve anything unclear" rule exact. Relax later if users hit it |
| Q2 | Keep a lock on the whole image when the settings area is unreadable (test 3)? | Yes. Without the area the driver cannot tell digital from FM |
| Q3 | CHIRP's DM-32UV driver derives its layout from the vendor CPS and firmware. May we copy its structure if we take no layout tables? | Yes, structure only. Our layout is written from `open-firmware-cps.md`. If you want zero risk, start from `tyt_uvl15w.py` and `btech_uvpro.py` and use the DM-32UV driver only as a reading reference |
| Q4 | Transport: CPS with read-back verify first, or the fast command from the start? | CPS first (works on every radio, easy to simulate with `cpsSim`). Add the fast command if bench tests on a CH340 cable show faults |
| Q5 | Should CI download CHIRP to run its own driver tests (T14)? | Run T14 locally and at release only. Keep T1-T13 in CI with no network |
| Q6 | Ship as a module only, or also submit to CHIRP? | Module only for now. A submission is a separate decision. It would also bring in CHIRP's review of the driver |
| Q7 | Auto backup before each write (rule 6)? | Yes, always. The cost is one file |
| Q8 | Which name in CHIRP: `Crucible DM-32UV` per radio, or one generic `Crucible` entry that reads the radio type from area 9? | One class that reads area 9 and sets features per radio. Power levels differ by board (for example five on one radio, `board_t.power_bytes`), so this is the same table the firmware keeps |
| Q9 | Is the DM-32UV first? | Yes. Reasons: CHIRP has the closest driver for it; its K1 cable is the one CHIRP users already own; its image has the zone and DMR layout we need. A caveat: it is the only Crucible radio with no USB data port, so the cable quality risk is highest there. A STM32 radio on USB CDC would be a safer **bench** radio |
| Q10 | CHIRP's own DM-32UV driver run on a Crucible radio fails at `PSEARCH`. Should our driver print a hint when it sees no Crucible answer? | Yes: say "if this radio runs the original firmware, use CHIRP's Baofeng DM-32UV". We never send the vendor handshake ourselves |
| Q11 | The maintainer closed the earlier CHIRP PRs on 2026-11-29 and chose the web editor for 0.5.0. Is that decision reversed for this work? | Treat this request as the reversal. Reopen as a new card and a new ADR (next free number; 010 is taken on `main`) that supersedes the closed PR #104 |
| Q12 | One `Crucible` entry in CHIRP for every radio (section 14), or one entry per radio? | One entry with detection. Operators do not need to know which driver family their radio uses |
| Q13 | May the Crucible entry also take the Mini5, or does the Mini5 stay under CHIRP's own `Baofeng UV-5R Mini` entry only? | Both. The existing entry keeps working, unchanged. The Crucible entry only detects and hands back the same class, so there is no second Mini5 implementation to maintain |
| Q14 | Probe order and the bench check of detection (14.4) | VERSION first, Mini ident second. Bench both radios with a passive listener before shipping detection. Until then ship per-radio entries (option B) so nothing probes a radio of the other family |

## 12. Phased plan

Radio tests come last (Dave's rule): everything before phase 5 runs on files and the simulator.

| Phase | Work | Output | Exit |
|---|---|---|---|
| 0 | Dave answers section 11. Read `chirp/driver` (section 13) and decide revive versus restart (Q3, Q11). Confirm CHIRP's release state for `baofeng_dm32uv.py` (I read the tip of `main` only; I did not check a release) | Decisions in this file's status line | Q1-Q4 answered |
| 1 (built, 2026-12-23) | **Revive and tighten (section 13), read-only first.** Bring the `chirp/driver` work onto a new branch from `releases/0.16` (merge or cherry-pick; never force-push the old branch). Apply the four stricter rules. Image parse, channel classification, `get_memory` for all channels, locked channels as immutable `DMR`, zones as banks read-only. No `set_memory` writes. Tests T1, T5 (read part), T6-T8 | `tools/chirp/…py`, host tests on goldens | T1, T6-T8 pass; CREDITS.md entry in the same commit |
| 2 | **Edits on files.** `set_memory`, delete, whitelist, zone edits, backup, locked-set hash. Tests T2-T5, T9-T11 | Driver can write an image | All file tests pass |
| 3 | **Simulator link (L1).** CPS read, changed-range write, close, read-back, check-before-write. Fake serial to `cpsSim`. Tests T12, T13, T15 | Live clone proved without a radio | T12, T13, T15 pass; `crucible_ci.py --steps python,host` clean |
| 4 | **Other radios.** Read area 9, per-family offset, per-board power levels, band limits. Same classification. Run T12 for each radio in `crucible.toml [radios]` | One driver for all Crucible radios | `cpsSim` runs for every radio |
| 5 | **Radio bench (Dave).** DM-32UV first: read only, then one analog edit, then check with the Codeplug Editor and the radio's own list. Opt-in HIL test and `features.toml` entry. Bring-up record "untested" until Dave signs | A bench record | Dave accepts |
| 5b | **Detection (section 14).** Needs Q12-Q14. T16 on fake cables, then a bench check of the probe on one radio of each family with a passive listener. Until it passes, per-radio entries only | One `Crucible` entry | Dave accepts the bench record |
| 6 | **Docs and release.** User page in `site/crucible/docs` (STE, `requires: none`), the changelog, the release ZIP, `SHA256SUMS`. Optional: Codeplug Editor reads the driver's `.img` | Docs and package | Docs audit passes |
| 7 | Optional: submit to CHIRP (Q6); editor warning for Replace with digital channels | | Dave's call |

## 13. Prior Crucible work: the closed CHIRP driver

Found in this repository (not on `main`): local branches `chirp/adr-010` and `chirp/driver`, GitHub PRs #104 and #105
(both closed 2026-11-30, "Crucible isn't pursuing a CHIRP driver. 0.5.0 improves the web Codeplug editor instead",
branch "kept for reference"). I read it with `git show`; I did not run it.

| Part | What it has | Reuse |
|---|---|---|
| `docs/crucible/adr/010-chirp-driver.md` | Transport (debug link VERSION `board=`, CODEPLUG INFO offset, CPS `R`, changed-sector `X 1/2/3`, SUMS, `C 5`, no reboot); image = whole EEPROM part plus flash codeplug (about 147 KB); what stays byte for byte (RFKV area, SFR bits, settings block, VFO overlay); radio table generated from crucible.toml; written from specs, no CHIRP code copied | Take as the base of the new ADR. Number 010 is now used on `main` (`010-dmr-talkgroup-list.md`): use the next free number |
| `tools/chirp/crucible_chirp.py` (1325 lines) | `Codeplug`, `Tag`, `Channel` classes; `area_state` (valid, newer, bad); `immutable(n)` for live-tag channels (line 439); a `Wire` with debug link CRC-16; `download` and `upload` with a model check (lines 806-841); `--self-test`; a CHIRP class with `BAUD_RATE = 115200` and `m.immutable` on locked channels (lines 915-1070) | Revive. Most of sections 5, 9 and 10 already exist as code |
| `tools/crucible_chirp_radios.py` and `tools/ci.sh` step | The radio table written from crucible.toml and the board registry, with a stale check | Revive. It keeps radio names out of the driver (AGENTS.md rule 4) |
| `tests/host/chirpDriverTest.py` | Round trip against `cpsSim --populate`, with a crafted P25 tag, byte-for-byte flash check, refusal cases, wrong model, newer settings area | Revive as T12 and extend with T1-T11 |

Differences from Dave's current rules. The old design is **weaker** in four places:

| Old behavior | New rule |
|---|---|
| DMR channels are editable (ADR 010, 4) | Locked. Only plain FM channels are editable |
| Only a **live** tag locks a channel | Any tag locks it (classification test 2, Q1) |
| Delete clears the tag and removes the channel from every zone | Refused for locked channels. A zone edit never removes a locked member |
| A newer settings area refuses the **upload** | The whole image becomes read-only (test 3), so the user sees it at download |

Why revive instead of starting from CHIRP's DM-32UV driver: it is already ours, it was written from our specs, and it
has tests. The CHIRP driver remains the reading reference for zones, tones and error text.

## 14. Two radio families, one CHIRP entry

Dave's addition: the Mini5 is a Crucible radio too, and the plan must say how CHIRP tells it from a DM-32UV-style
radio, what the operator sees and how a wrong-driver write is avoided. The Mini5 keeps its own driver. This section
designs only the detection and the guard around both.

### 14.1 What the Mini5 work has built (read only)

Source: the `mini5` worktree and branch (114 files changed against `main`, not merged) and `docs/mini5/`. I did not edit
or run it.

| Piece | Where | Fact |
|---|---|---|
| The radio | `docs/mini5/README.md` | Baofeng UV-5R Mini, analog FM. Offline prototypes only; "neither unit is cleared for a Crucible image" (2026-12-22) |
| CHIRP driver on the PC | `docs/mini5/chirp.md` | **CHIRP's own, unchanged** `baofeng_uv17Pro.py` `UV5RMini` (pinned at the same CHIRP commit `d8e3d7d6e83b`). No Mini5 driver is written for CHIRP |
| The radio's side | `tools/mini5/chirp/wire.c`, `docs/mini5/chirp-wire.md` | A C11 state machine that answers the stock cable protocol: `PROGRAMCOLORPROU`, then `F`, `M`, `SEND!`, then 521 blocks of 64 bytes at `0x0000-0x803F`, `0x9000-0x903F`, `0xA000-0xA1BF`. Calibration never reaches a callback. Staged writes; abort on any surprise; consent at init |
| Image | `docs/mini5/chirp-image.md` | 33,344 bytes, 999 records of 32 bytes, FM only; unchanged records must match byte for byte even when undecodable |
| Tests | `tools/mini5/chirp/driver.py` | The unmodified CHIRP class driven through a RAM-only `Pipe` into the C state machine. 256 changed channels succeed, 257 roll back |
| Power | `docs/mini5/chirp.md` | Five levels; CHIRP sees -L, L, M as Low and H, H+ as High; an unchanged selection keeps its exact level |
| Cross-radio FM | `docs/mini5/share-preview.md`, `tools/mini5/editor/` | An offline FM-only projection and merge between Mini5 and DM-32UV files |

### 14.2 How CHIRP identifies a radio

CHIRP has two identification paths. Both are in the clone I read.

| Path | Mechanism | Evidence |
|---|---|---|
| Live (cable) | The operator picks vendor and model. CHIRP opens the port, then calls `rclass.detect_from_serial(pipe)`. The class may return **another class** to use. `NotImplementedError` means no detection. A `RadioError` stops the download with a message | `wxui/clone.py` lines 862-883; `DetectableInterface` in `chirp_common.py` lines 1497-1524 |
| Hidden models | `@directory.detected_by(manager)` hides a class from the picker and lists it under the manager | `directory.py` lines 86-102 |
| Image file | A saved `.img` ends with a metadata footer: vendor, model, variant. `get_radio_by_image` picks the registered class with the same three values; no footer means `match_model` | `directory.py` lines 193-245 |
| No ident bytes in the picker | CHIRP has no generic "scan the port" step. Detection runs only after the operator picked an entry | same |

Precedents for one entry picking among protocols:

- `ga510.py` line 375: the manager's `detect_from_serial` loops over its detected classes, sets each class's baud rate,
  runs that class's own ident, treats `RadioNoResponse` as "try the next" and `RadioError` as "something answered, but
  not this one", drains the port with `pipe.read(256)` between tries, and returns the matching class. It even reuses
  the UV-17Pro ident (`baofeng_uv17Pro._do_ident`) for one candidate.
- `baofeng_dm32uv.py` line 1507: a single-model check (`PSEARCH`), returns the class.

### 14.3 What tells the two families apart

| | Open-firmware radios (DM-32UV style) | Mini5 (UV-5R Mini protocol) |
|---|---|---|
| Line | 115200 8N1 on the K1 jack (DM-32UV); USB CDC on STM32 radios | 115200 (the `UV17Pro` family, `BAUD_RATE = 115200`) |
| First bytes from CHIRP | Debug link frame `A5 5A`, VERSION (read only) | `PROGRAMCOLORPROU` |
| Reply that identifies it | VERSION text with `board=<id>`; or CPS `R` area 9, 46 bytes, radio type and git hash | Ack `06`, then the cable's `F` and `M` exchange |
| What it does to a radio of the other family | CPS shim drops bytes that no request starts with; `R` and `C` fragments in the handshake string are read-only or no-ops (`cps-protocol.md` 2.1, 2.4). **No write is possible**: no `X` or `W` byte is in the string. Not tested on a radio | The Mini5 state machine "fails the session" on an unexpected request (`chirp-wire.md`) and resets. Behavior of a stock UV-5R Mini on a debug link frame is **unknown** |

So one probe can separate them without writing, but the order matters and the behavior on each radio is untested.

### 14.4 Design: one `Crucible` entry that returns the right class

```
Crucible  >  (manager class, detect_from_serial)
              ├─ open-firmware class    (our driver, section 13; one class that reads area 9 / VERSION)
              └─ Mini5 class            (a registered subclass of CHIRP's UV5RMini, or the class itself)
```

Steps in `detect_from_serial` (all read only). The probe sequence itself stays open until the bench (Q14); what is
fixed is that no result is returned before both answers are in:

1. Open the port at 115200. Drain it.
2. Send the **debug link VERSION** frame and wait its full window. Record whether a valid CRC-16 reply has `board=` of a
   radio in the generated table. Return nothing yet.
3. Drain, then send the **UV-5R Mini ident** (as `_do_ident` does) and wait its full window. Record whether the reply
   begins with the fingerprint `06`. Return nothing yet.
4. Decide only now, from both records: exactly one valid answer returns that class (ours with that radio, and its image
   offset from CODEPLUG INFO, as the old driver does; or the Mini5 class). Both answering refuses with the Q10 text.
   Neither answering raises `RadioNoResponse`. Anything else raises `RadioError` with the Q10 text. The driver never
   sends the original DM-32UV firmware's handshake.

**Ambiguity.** Both probes always run to the end of their windows before step 4, so a late answer is part of the
decision, never a second result. Detection is designed here and not written: ADR 017 item 4. If the bench shows that
sending the second probe to a radio that answered the first is unsafe, the sequence changes before anything is
written, and this section with it.

Order. Open-firmware first is my recommendation. The VERSION frame is valid input to every Crucible build that has a
host link, and the Mini5's own state machine rejects it harmlessly. The risk is a **stock** UV-5R Mini receiving bytes
it does not know. If the bench shows that is unsafe, reverse the order: the Mini ident first costs a short delay on
open-firmware radios and writes nothing. This is a question for the bench (Q14), not for the desk.

Detection touches nothing but the identification. The first write is a separate step with its own identity check.

### 14.5 What the operator sees

| Option | Operator sees | Verdict |
|---|---|---|
| A: one `Crucible` entry, detection picks the class | Vendor `Crucible`, model `Any Crucible radio`. CHIRP's status line then shows the detected radio (`wxui/clone.py` line 872) and image metadata names it | **Recommended.** Nothing to pick wrong |
| B: one entry per radio (`Crucible` / `DM-32UV`, `Crucible` / `Mini5`) | Operator picks the radio, as for other CHIRP radios | Works, and is what CHIRP users expect. A wrong pick is caught by the guards below, not by detection |
| C: no Crucible entry for the Mini5 (use `Baofeng UV-5R Mini`) | Mini5 owners use CHIRP's own entry, unchanged | Already works per the Mini5 work. Keep it working whatever we choose |

A and C coexist. The Crucible entry hands back the same class, so there is one Mini5 implementation.

### 14.6 Avoiding a wrong-driver write

| # | Guard | Where | Catches |
|---|---|---|---|
| G1 | Detection returns the class by the radio's own answer, not by the operator's pick | `detect_from_serial` | Operator picks the wrong entry |
| G2 | The image records the identity in CHIRP's footer (vendor, model, variant = board id or `mini5`). The driver reads it back on upload | image metadata | An image from one family sent to the other |
| G3 | **Re-identify before every write.** The upload starts with the same probe. The answer must equal the image's identity, else refuse with both names. For the open-firmware class this is VERSION `board=` (the old driver already refuses a mismatched model, `upload` lines 828-841) | `sync_out` | A cable moved to another radio between download and upload |
| G4 | Layout check: image size and offsets must match the family (the open-firmware image; the Mini5's 33,344 bytes) | driver | A mismatched file |
| G5 | Each family's writer reaches only its own whitelist: open-firmware channel records, bitmaps and zones (section 5, rule 2); Mini5 windows `0x0000-0x803F`, `0x9000-0x903F`, `0xA000-0xA1BF`, never calibration | driver and the Mini5 wire | A write meant for the other layout cannot land in a protected area |
| G6 | Staged commit with abort on any surprise (Mini5 wire); changed ranges only with read-back (open-firmware class) | both | A cable fault mid-write |
| G7 | Digital never touched: the classification in section 5 applies to the open-firmware family. The Mini5 has no digital channels, and its state machine rejects edits it cannot decode ("unchanged records pass byte for byte") | both | The analog-only rule on both sides |
| G8 | No vendor handshake from our code | design | Sending the original firmware's protocol to a radio that is not that model |

A device that answers both protocols (none known) makes detection refuse: both probes run to the end of their windows before any result (14.4, step 4), so a valid VERSION reply and a Mini ident answer together are ambiguity, never a first match.

### 14.7 What the Mini5 work gives us (reusable)

| Reusable piece | How |
|---|---|
| The `Pipe` in `tools/mini5/chirp/driver.py` | A RAM-only fake cable. Use it for the detection tests: one fake cable into `cpsSim`, one into the Mini5 state machine. Assert the right class comes back and that **zero** write calls reach either side |
| The wire state machine's behavior (consent, abort, windows) | The model for G5 and G6. Our open-firmware side already has an equivalent in the CPS shim's refusal list |
| The unchanged `UV5RMini` path | Proof that the Mini5 needs no CHIRP driver of its own. Q13 |
| Power mapping (five levels shown as Low and High, exact level kept when unchanged) | The same rule helps the open-firmware boards with five levels (Q8) |
| 256-change bound with full rollback | A reasonable bound for a first release of the open-firmware writer too |
| FM-only projection and merge between Mini5 and DM-32UV files (`tools/mini5/editor/`) | A way to share FM channels across the two families without CHIRP at all. Not needed for this plan |
| GPL-3.0-or-later headers, no CHIRP code copied | Same licensing posture as our revived driver |

Nothing in this plan depends on unfinished Mini5 work. The Mini5 radio side is an offline prototype, not cleared for an
image.

Open point (Q14): the bench check of the two-way probe. Before any detection code ships, Dave runs the probe order on
a DM-32UV-style radio and on a Mini5, with a passive listener on the cable, and confirms neither radio changes state.
