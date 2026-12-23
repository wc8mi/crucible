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
   Every byte of IN.bin is kept, and the command refuses a file that holds CHIRP's footer marker or whose name is IN.bin.
   An image whose settings area is erased or missing (the `qdmr` region) locks every channel, because a digital
   channel's tag could be missing; nothing in the file can say otherwise.
3. In CHIRP, turn on Help > Developer Mode and restart CHIRP. File > Load Module, then pick `crucible_chirp.py`.
4. File > Open `OUT.img`. The driver shows its channels and zones and changes nothing.

There is no download from a radio and no upload in this version; the driver is not in CHIRP's Download or Upload lists.
File > Save As writes an unchanged copy of the image. Report problems at Crucible's issues, not to CHIRP.

## What it does

| Part | Behavior |
|---|---|
| Image | The flat codeplug image of `tools/cps_client.py read`: exactly 0xAEE60 bytes, or 0x120000 and more (the editor's image), kept whole. Any other size is refused. The `.img` is those bytes and CHIRP's footer |
| Channels | 1-1024. A plain FM channel shows as FM or NFM. Anything else shows as an immutable `DMR` channel with the reason in **Crucible mode** |
| Locked | A DMR channel, any channel with a tag key (P25, NXDN, YSF, M17, D-STAR, trunked, another editor's, live or stale, even empty), every occupied channel when the settings area is newer, unreadable, continued or erased, every channel in a layout the editor's evidence rule calls foreign. A record the driver cannot decode shows as a locked placeholder |
| Zones | Banks, read only; locked channels stay in their zones |
| Writes | None. The class is a file-backed radio, not a clone-mode one: it has no `sync_in` or `sync_out` and no serial code, and `set_memory` and zone edits refuse |

## Develop

| Command | What |
|---|---|
| `python3 tools/chirp/crucible_chirp.py --self-test` | Name check vectors; no CHIRP needed |
| `python3 tools/chirp/crucible_chirp.py --make-img ...` | The importer (see Use) |
| `make -C tests/host run-cpsclient` | `chirpDriverTest.py`: the golden codeplugs and synthetic images. Set `CHIRP_PATH` to a CHIRP checkout to run the CHIRP classes too |
| `python3 tools/crucible_chirp_radios.py` | Rewrite the radio table from crucible.toml and the board registry |

The radio table between `# generated` and `# end generated` is written by `tools/crucible_chirp_radios.py`. Don't edit
it by hand: `tools/ci.sh` fails when it is stale.
