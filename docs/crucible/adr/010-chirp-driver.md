<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 010. A CHIRP driver: clone mode over the host link, written from our specs

| | |
|---|---|
| Status | Proposed |
| Date | 2026-11-29 |
| Decides | How CHIRP reads and writes a Crucible radio: the transport, what the image holds, what CHIRP may edit, where the radio table comes from, and under what license and sources the driver is written |
| Card | Regula u17 (plan approved 2026-11-29), milestone 0.5.0 |

## Context

CHIRP is the programming tool many amateur operators already have. It edits a radio's channels as a table, works
offline on saved images, and loads an outside driver from one `.py` file (Help > Developer Mode, then File > Load
Module, or `chirpwx --module`). The egzumer UV-K5 driver was shipped that way before CHIRP merged it.

Two programs read and write a Crucible codeplug today: the firmware (`core/codeplug`) and the Codeplug Editor
(`site/static/js/codeplug`). A CHIRP driver is the third. Each one that gets the layout wrong breaks radios, and the
layout is no longer only the open-firmware records:

| Part | Where | Spec |
|---|---|---|
| Channels 1-128, zones, general settings, VFOs | EEPROM image | [open-firmware-cps.md](../../spec/open-firmware-cps.md) 7.2, 7.3 |
| Channels 129-1024, contacts, RX group lists | Flash codeplug, image 0x7B000-0x8EE60 | open-firmware-cps.md 7.1, 7.3 |
| SFR and tone burst bits inside each channel record | Channel bytes 0x25, 0x2A, flag 1 | open-firmware-cps.md 7.3.3 |
| P25, NXDN, YSF, M17 and trunked channels: a tag per channel, systems, targets | RFKV area, EEPROM 0xE000 | [channel-modes.md](../../spec/channel-modes.md), [codeplug-settings.md](../../spec/codeplug-settings.md) |
| The radio's own settings block, VFO overlay | EEPROM 0x604B-0x6060, 0x7590-0x7600 | open-firmware-cps.md 7.7, 2.2 |

A digital channel is an ordinary FM or DMR record plus a tag that names its kind. The tag holds a 16-bit check of the
channel's name (channel-modes.md 2.2). If a writer renames the channel or moves it, the check no longer matches, the
tag no longer resolves, and the channel silently becomes the stand-in record, usually DMR. CHIRP knows none of this.

CHIRP's own model covers FM and DMR channels and banks. It has no M17 mode, and no field for a tag, a system or a
target.

## Decision

### 1. Transport: the host link as it is, no firmware change

The driver talks only to the radio's host port, using protocols the firmware already runs.

| Step | Protocol | Why |
|---|---|---|
| Identify | Debug link VERSION ([debuglink.md](../../spec/debuglink.md) 3.1): `board=`, `release=`, `features=` | `board=` must be a radio in crucible.toml `[radios]`, else the driver stops. `release=` goes in the image's metadata |
| Image offset | Debug link CODEPLUG INFO ([cps-fast.md](../../spec/cps-fast.md) 3.1), field `openfw_eeprom` | 0 on the STM32 radios, 0x700000 on the HR_C7000 ones. Taken from the radio, never from a table |
| Download | Open-firmware CPS `R` area 1 ([cps-protocol.md](../../spec/cps-protocol.md) 2.2) | Every Crucible build that has a host link has it (`CONFIG_CPS_OPENFW`). Up to 32 KB per request |
| Upload | CPS `X 1` / `X 2` / `X 3` per 4 KB sector (cps-protocol.md 2.3), changed sectors only | Each sector goes through the sector journal: a cut cable loses at most the sector in progress, never the old codeplug's other sectors |
| Find the changed sectors | Debug link CODEPLUG SUMS (cps-fast.md 3.2) when the radio answers it, else a read-back of the sector | Writes only what changed. SUMS reads no data over the wire |
| Finish | CPS `C 5` | The radio re-reads its codeplug (`codeplug_reload`) without a reboot. No `C 6 0`: the driver never reboots the radio |

The driver adds no command, no transport and no format. If a later need meets a limit of these, the fix goes into
the host link for every client (AGENTS.md "One way to do a thing"), not into a driver-only path.

Serial port lines: the driver opens the port with DTR and RTS as the radio's cable needs them. A radio whose
programming cable keys the transmitter on a control line is opened with that line off before the first byte.
Which radio needs what is checked on the radio (step 5) and kept in the driver's generated table (5), not here.

### 2. The specs are the source of truth; the three writers share test vectors

The driver is written from `docs/spec/`, not from the firmware's C or the editor's JavaScript. Where the specs are
silent or ambiguous, the spec is fixed first, in the same PR, and the firmware is checked against it.

Shared test vectors keep the three writers in step:

- The Codeplug Editor's golden codeplugs (`site/tests/cpgoldens.mjs`, their dumps in `tests/vectors/codeplug/`):
  synthetic images, one per mode, one for trunking, one for another editor's layout. The driver's host test reads
  each one, saves it unchanged, and must give the same bytes.
- `tests/host/cpsSim --populate` is the radio in the host test: the driver downloads from it, edits, uploads, and
  `tools/cps_client.py` reads the result back (card u17 check 2).
- An image the driver saves opens in the Codeplug Editor with the same channels, zones and modes (card check 3).

No radio dump is ever a test vector or a committed file (AGENTS.md rule 2).

### 3. What the image holds, and what stays byte for byte

The driver's image is the EEPROM image (64 KB, 0x00000-0x0FFFF) followed by the flash codeplug (image
0x7B000-0x8EE60, 81,504 bytes), then CHIRP's metadata. That is about 147 KB. The custom data region, the DMR ID
database and the voice prompts are not in it.

The whole EEPROM image is in the image, not only the regions qdmr moves, because the RFKV area at 0xE000 is what
tells a digital channel from a plain one.

Fields are edited in place with CHIRP's `bitwise`. A record is never rebuilt from CHIRP's model. These are kept
byte for byte, on download, save and upload:

| Bytes | Why |
|---|---|
| Every byte the driver does not map to a CHIRP field, including reserved and vendor fields | Other tools and later firmware use them |
| The RFKV area (EEPROM 0xE000-0xEFFF) | Tags, systems, targets, keys, settings with no open-firmware field |
| SFR byte A (0x25), SFR byte B (0x2A) and flag 1 bit 1 in each channel | Repeater roles, the tone burst, accept-invalid-CRC |
| The radio's own settings block, EEPROM 0x604B-0x6060 | Not codeplug data (open-firmware-cps.md 7.1) |
| The VFO overlay, EEPROM 0x7590-0x7600 | The live VFOs; a changed record would retune them |
| The in-use bitmaps' bits for records the user did not add or delete | Slots need not be packed |

On upload, the radio's own name and DMR ID (EEPROM 0x00E0-0x00EB) are kept from the radio when the image came from
a different radio, so one image can program a fleet without giving every radio the same ID.

### 4. What CHIRP may edit

| Item | In CHIRP | Notes |
|---|---|---|
| FM channel | Editable: name, RX and TX frequency, tones, bandwidth, power, scan skip, RX only | |
| DMR channel | Editable as CHIRP's DMR mode, with color code, timeslot, TX contact and RX group list in `mem.extra` | Contacts and RX group lists are chosen, not edited (later, 0.6.0+) |
| Zone | One CHIRP bank per zone, 80 members, order kept | Bank names are the zone names |
| P25, NXDN, YSF, M17, trunked channel | Shown, immutable: name, frequencies and mode read only, no delete, no move | An edit would make the tag's name check stale and demote the channel. CHIRP has no M17 mode |
| Power | Levels from the radio's power view; offline, from the generated table (5) | Encoded as open-firmware-cps.md 7.3.3 byte 0x19 |
| General settings, contacts, RX group lists, VFOs, keys | Not shown | Later, 0.6.0+ |

The driver refuses:

| Case | Result |
|---|---|
| The image's or the radio's RFKV version is newer than the one the driver knows | Upload refused, with the reason. The driver never writes an area it can't read (codeplug-settings.md 2.1) |
| VERSION's `board=` is not a Crucible radio | Download and upload refused |
| An image from one Crucible radio uploaded to another model | Refused. The layouts match, but bands and power levels do not |

### 5. The radio table is generated, not written by hand

The driver is one base class plus one subclass per radio. The subclasses come from a table generated from
crucible.toml `[radios]` and the board registry (`tools/boards.py json`): board id, maker and model as the site
shows them, bands, power levels, serial line settings. A Crucible tool writes the table into the driver between
`generated` markers, and its `--check` runs in `tools/ci.sh`, as `tools/crucible_mark.py --check` does. No list of
radios is typed into the driver (AGENTS.md rule 4, CRUCIBLE.md rule 4).

### 6. License and sources

| Item | Rule |
|---|---|
| The driver | GPL-3.0-or-later, `SPDX-License-Identifier` and `Copyright (c) 2026 David Behnke`, like the rest of Crucible's own files |
| Written from | Crucible's specs (2). No code copied from any CHIRP driver |
| CHIRP's library | Imported at run time (`chirp_common`, `bitwise`, `directory`, `memmap`, `errors`, `settings`). CHIRP is GPL-3.0, so this is compatible |
| Another driver's code | Not copied. If a piece of another driver is ever worth taking, that is a credit and license question for the maintainer first (AGENTS.md rule 1) |
| The DM32 fork's CHIRP attachment | Not used, not read for code: it carries no license |

## Alternatives

| Option | Why not |
|---|---|
| A native protocol (cps-protocol.md 3) for CHIRP | Not built. A firmware change for one client, and a second way to program the radio |
| Only the debug link's CODEPLUG (cps-fast) for download and upload | Faster, but a build without `CONFIG_CPS_FAST` could not be programmed. The CPS is always there; SUMS is used when present |
| Rebuild records from CHIRP's model on upload | Loses every byte CHIRP doesn't model: SFR bits, tags, vendor fields |
| Let CHIRP edit digital channels and fix the tags up | A tag-following writer is a fourth implementation of channel-modes.md. Later (0.6.0+), with the shared vectors in place |
| Read only the qdmr regions | Misses the RFKV area: digital channels would show as their stand-ins, and a write could demote them |
| A radio list in the driver | Goes stale when crucible.toml changes |

## Consequences

- Three writers of one layout. A layout change updates the spec, the firmware, the editor and the driver, and the
  shared vectors catch the one that was missed.
- No firmware change, so the driver works with every release that has a host link.
- A CHIRP user sees digital channels but can't change them in CHIRP. The Codeplug Editor stays the tool for those.
- The driver ships as a file, in the release ZIP and on the flasher site, with a docs page and a news post. Support
  goes to Crucible's issues, never to CHIRP's (CRUCIBLE.md rule 6). Nothing is offered upstream to CHIRP before
  1.0.0.

## Steps

| Step | What | Check |
|---|---|---|
| 1 | This record, accepted | Card u17 check 1 |
| 2 | The driver and its host test against cpsSim: download, edit FM and DMR channels and a zone, upload, read back; only the edited fields differ | Card check 2 |
| 3 | The golden codeplugs round-trip; a saved image opens in the Codeplug Editor; CHIRP's `tests/test_drivers.py` passes on a synthetic image of each radio | Card check 3 |
| 4 | Digital channel edits refused; a newer RFKV version refuses upload | Card check 4 |
| 5 | On the radios with the owner, no RF: one USB radio, one cable radio; reload without reboot; no PTT on connect | Card check 5 |
| 6 | Release ZIP, site, docs page, news post | Card check 6 |

## Open points

1. Deleting a plain channel that a zone lists: drop it from the zone (the zone's order otherwise kept), or refuse
   the delete. The firmware's behavior with a zone entry that names an unused channel is to be read before step 2.
2. A plain channel moved by CHIRP to a number whose RFKV tag belongs to a removed digital channel: the name check
   keeps the stale tag from resolving, but the tag stays in the area. Leave it (the editor removes such tags), or
   remove it on upload.
3. The CHIRP version the driver supports: the current CHIRP-next build at the time of step 2, recorded in the
   driver.
