<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# CHIRP driver

`crucible_chirp.py` is a CHIRP driver for radios that run Crucible firmware. It is one file, written from Crucible's
specs. The design record is [ADR 017](../../docs/crucible/adr/017-chirp-driver.md) and the plan is [chirp-plan.md](../../docs/crucible/chirp-plan.md).

| Topic | Where |
|---|---|
| CPS requests and the codeplug image | [open-firmware-cps.md](../../docs/spec/open-firmware-cps.md) |
| Debug link frame, VERSION | [debuglink.md](../../docs/spec/debuglink.md) |
| CODEPLUG INFO and SUMS | [cps-fast.md](../../docs/spec/cps-fast.md) |
| Settings area, channel tags | [codeplug-settings.md](../../docs/spec/codeplug-settings.md), [channel-modes.md](../../docs/spec/channel-modes.md) |

## Use (phase 1: read only)

1. Read the codeplug to a flat image: `tools/cps_client.py read` (regions `radio`, `codeplug` or `all`, so the settings
   area is in it), or save the Codeplug Editor's `.bin`.
2. Make a CHIRP image:
   `python3 tools/chirp/crucible_chirp.py --make-img --radio <board id or model> IN.bin OUT.img`.
   A radio with two images (the 5 W and 10 W builds) needs the exact model, and the command lists the choices.
   Every byte of IN.bin is kept, and the command refuses a file that holds CHIRP's footer marker. OUT.img must be a
   new file whose name ends in `.img`: the command never writes over a file, IN.bin or any other. OUT.img is written in
   full beside its name before it gets the name, so a failed run leaves no file. IN.bin is never written.
   An image whose settings area is erased or missing (the `qdmr` region) locks every channel, because a digital
   channel's tag could be missing; nothing in the file can say otherwise.
3. In CHIRP, turn on Help > Developer Mode and restart CHIRP. File > Load Module, then pick `crucible_chirp.py`.
   The driver is tested with CHIRP at commit `d8e3d7d6e83b` (2026-12-22). Some of its refusals depend on how that
   CHIRP calls its own code (the plan's [section 0.5](../../docs/crucible/chirp-plan.md#05-every-way-chirp-reads-or-moves-a-crucible-row-phase-1)
   lists each one), so check a newer CHIRP before you rely on them.
4. File > Open `OUT.img`. The driver shows its channels and zones and changes nothing.

There is no download from a radio and no upload in this version; the driver is not in CHIRP's Download or Upload lists.
File > Save As writes an unchanged copy of the image to a new file only, the same way. It refuses every name that is
taken: the file the image was opened from, the file an earlier Save As in the same tab wrote (CHIRP moves the tab to
it), and a link to either. A change another tool made in such a file is never undone. The new file gets its name in
one step that fails when the name is taken (a hard link, or on Windows a rename); a disk that has no hard links
(FAT or exFAT on macOS or Linux, some network shares) is refused, so save to another disk.

File > Export (CSV), Copy portable, paste and File > Import into another radio are refused with an error. Copy and
drag and drop put nothing on the clipboard, without an error. None of them writes a file or changes a channel of
the other radio. CHIRP cannot carry a channel's lock, its digital
settings or a power without watts: an export wrote 50 W and editable DMR rows, a portable copy of a locked
receive-only DMR row pasted as editable simplex FM, and an import erased the other radio's channels at the image's
empty slots. CHIRP's Export also gives a driver no say over the file it writes. To get a CHIRP CSV file, use the
Codeplug Editor's CHIRP CSV export. The driver's own file load refuses a file
whose CHIRP footer does not read, so an image never ends early. Report problems at Crucible's issues, not to CHIRP.

## What it does

| Part | Behavior |
|---|---|
| Image | The flat codeplug image of `tools/cps_client.py read`: exactly 0xAEE60 bytes, or 0x120000 and more (the editor's image), kept whole. Any other size is refused. The `.img` is those bytes and CHIRP's footer |
| Channels | 1-1024. A channel proven plain FM shows as FM or NFM. Anything else shows as an immutable `DMR` channel with the reason in **Crucible mode** |
| Editable | Only a channel for which every fact is proven ([the plan, section 5](../../docs/crucible/chirp-plan.md#safety-classification-the-core-of-the-design)): a complete, canonical settings area with nothing after its data; the editor's layout rule; no tag at the channel and no channel tag or system naming it as a fallback; the 80-channel zone layout; mode byte FM; a readable record with a printable ASCII name; both frequencies in the radio's transmit bands and outside the air band and broadcast FM; tone words the spec defines; a power byte of 0-10 |
| Locked | Everything else, for example a DMR channel, any channel with a tag key (live or stale, even empty), an air band channel (the radio receives it as AM), and every occupied channel when the settings area is newer, unreadable, continued, erased or holds bytes after its data. A record the driver cannot decode shows as a locked placeholder. A locked row shows its receive frequency and, when both frequencies decode, its real duplex and offset; with no transmit frequency read, Duplex is `off` |
| Power | The label the radio shows ("5W", "T (10W)", "L", "Radio" for the radio's own power, "Unknown" for a locked row with no readable record or a power byte above 10), in the Power column and in Properties. Every label is a power choice, and none carries watts to CHIRP: no power leaves the driver. A label without watts is also in the Comment and the **Crucible power** field |
| Skip | `S` for the scan skip bit (0x10) of every row with a readable record, locked or not, as the Codeplug Editor's CHIRP CSV. A slot with no readable record (a tag over an erased record) shows `S`, because the radio does not scan it, and its comment says the skip is unknown. The zone scan's own skip has no CHIRP column |
| Comment | A locked row's reason (`Locked: ...`, or `Locked (transmit, power, skip, tones unknown): ...` for what its record cannot give), or a power label that states no watts |
| Duplex, TX Frequency | The transmit state the radio uses: a live tag's transmit-allowed bit in place of the record's receive-only bit. A row that does not transmit shows Duplex `off` and, with View > Use TX Frequency Workflow, TX Frequency 0.000000. Where the image cannot prove the state (an unreadable record, or a settings area that does not prove the tags), the row shows `off` and its comment says the transmit state is unknown. The TX Frequency cell of a locked row is locked |
| Zones | Banks, read only; locked channels stay in their zones |
| Writes | No channel, zone or setting changes. The class is a file-backed radio, not a clone-mode one: it has no `sync_in` or `sync_out` and no serial code, and `set_memory` and zone edits refuse. Files: the importer's `.img` and Save As copies, each a whole copy of the image as read and a new file: an existing name is refused, and a failed write leaves no file. Export and copying out are refused |

## Develop

| Command | What |
|---|---|
| `python3 tools/chirp/crucible_chirp.py --self-test` | Name check vectors; no CHIRP needed |
| `python3 tools/chirp/crucible_chirp.py --make-img ...` | The importer (see Use) |
| `make -C tests/host run-cpsclient` | `chirpDriverTest.py`: the golden codeplugs and synthetic images. Set `CHIRP_PATH` to a CHIRP checkout to run the CHIRP classes too |
| `python3 tools/crucible_chirp_radios.py` | Rewrite the radio table from crucible.toml and the board registry |

The radio table between `# generated` and `# end generated` is written by `tools/crucible_chirp_radios.py`. Don't edit
it by hand: `tools/ci.sh` fails when it is stale.
