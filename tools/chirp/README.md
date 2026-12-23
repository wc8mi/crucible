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
   Every byte of IN.bin is kept, and the command refuses a file that holds CHIRP's footer marker, or an output that is
   IN.bin or a link to it. OUT.img is written in full beside its name and then renamed over it, so a failed run leaves
   an existing OUT.img as it was. IN.bin is never written.
   An image whose settings area is erased or missing (the `qdmr` region) locks every channel, because a digital
   channel's tag could be missing; nothing in the file can say otherwise.
3. In CHIRP, turn on Help > Developer Mode and restart CHIRP. File > Load Module, then pick `crucible_chirp.py`.
4. File > Open `OUT.img`. The driver shows its channels and zones and changes nothing.

There is no download from a radio and no upload in this version; the driver is not in CHIRP's Download or Upload lists.
File > Save As writes an unchanged copy of the image to a new name, the same way: in full, then renamed over the old
file. It refuses the file the image was opened from (by its name, a link or a hard link), so a change another tool made
there is never undone. File > Export (CSV) is CHIRP's own writer: it follows links, so export to a new file. The
driver's own file load refuses a file whose CHIRP footer does not read, so an image never ends early. Report problems
at Crucible's issues, not to CHIRP.

## What it does

| Part | Behavior |
|---|---|
| Image | The flat codeplug image of `tools/cps_client.py read`: exactly 0xAEE60 bytes, or 0x120000 and more (the editor's image), kept whole. Any other size is refused. The `.img` is those bytes and CHIRP's footer |
| Channels | 1-1024. A channel proven plain FM shows as FM or NFM. Anything else shows as an immutable `DMR` channel with the reason in **Crucible mode** |
| Editable | Only a channel for which every fact is proven ([the plan, section 5](../../docs/crucible/chirp-plan.md#safety-classification-the-core-of-the-design)): a complete, canonical settings area with nothing after its data; the editor's layout rule; no tag at the channel and no channel tag or system naming it as a fallback; the 80-channel zone layout; mode byte FM; a readable record with a printable ASCII name; both frequencies in the radio's transmit bands and outside the air band and broadcast FM; tone words the spec defines; a power byte of 0-10 |
| Locked | Everything else, for example a DMR channel, any channel with a tag key (live or stale, even empty), an air band channel (the radio receives it as AM), and every occupied channel when the settings area is newer, unreadable, continued, erased or holds bytes after its data. A record the driver cannot decode shows as a locked placeholder |
| Power | A level whose label states watts ("5W", "T (10W)") is a CHIRP power level of those watts. A level whose label states none ("L", "H") and the radio's own power show no CHIRP power: CHIRP converts power between radios by watts, so none is made up. The label is in the channel's **Crucible power** field and its Comment. CHIRP's CSV cannot store "no power" and writes 50 W for such a row, so read the Comment, not the Power column |
| Skip | `S` for the scan skip bit (0x10), as the Codeplug Editor's CHIRP CSV. The zone scan's own skip has no CHIRP column |
| Comment | A locked row's reason (`Locked: ...`), or the power label a CSV cannot carry |
| Zones | Banks, read only; locked channels stay in their zones |
| Writes | No channel, zone or setting changes. The class is a file-backed radio, not a clone-mode one: it has no `sync_in` or `sync_out` and no serial code, and `set_memory` and zone edits refuse. Files: the importer's `.img` and Save As copies, each a whole copy of the image as read, written beside its name and renamed over it, never onto its source |

## Develop

| Command | What |
|---|---|
| `python3 tools/chirp/crucible_chirp.py --self-test` | Name check vectors; no CHIRP needed |
| `python3 tools/chirp/crucible_chirp.py --make-img ...` | The importer (see Use) |
| `make -C tests/host run-cpsclient` | `chirpDriverTest.py`: the golden codeplugs and synthetic images. Set `CHIRP_PATH` to a CHIRP checkout to run the CHIRP classes too |
| `python3 tools/crucible_chirp_radios.py` | Rewrite the radio table from crucible.toml and the board registry |

The radio table between `# generated` and `# end generated` is written by `tools/crucible_chirp_radios.py`. Don't edit
it by hand: `tools/ci.sh` fails when it is stale.
