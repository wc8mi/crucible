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

## Use (phase 1: analog channels on image files)

CHIRP never gets the codeplug. It gets a synthetic image of the radio's analog channels and free slots, and the merge
writes your changes back into the codeplug. Digital channels are not in CHIRP; the Codeplug Editor shows them.

1. Read the codeplug to a flat image: `tools/cps_client.py read` (regions `radio`, `codeplug` or `all`, so the settings
   area is in it), or save the Codeplug Editor's `.bin`.
2. Make the image for CHIRP:
   `python3 tools/chirp/crucible_chirp.py --make-img --radio <board id or model> FULL.bin EDIT.img`.
   A radio with two images (the 5 W and 10 W builds) needs the exact model, and the command lists the choices.
   The command refuses a codeplug whose settings area is erased, missing (the `qdmr` region) or not canonical, or
   whose layout is not Crucible's, because a digital channel could then look like an analog one. EDIT.img must be a
   new file whose name ends in `.img`.
3. In CHIRP, turn on Help > Developer Mode and restart CHIRP. File > Load Module, then pick `crucible_chirp.py`.
   The driver is tested with CHIRP at commits `d8e3d7d6e83b` (2026-12-22) and `9c04f357` (2026-12-17, before CHIRP
   stopped opening images as `DynamicRadioAlias`).
4. File > Open `EDIT.img`. Edit, add and delete channels, then File > Save. CHIRP's row numbers are not the radio's
   channel numbers: the Comment shows each row's radio slot (`Slot 12`).
5. Write the changes into a copy of the codeplug:
   `python3 tools/chirp/crucible_chirp.py --merge FULL.bin EDIT.img OUT.bin`. The command lists each changed slot.
   FULL.bin must be the file EDIT.img was made from. OUT.bin must be a new file.
6. Load OUT.bin into the Codeplug Editor and check the channels, then write the codeplug to the radio from there.

The merge refuses, and writes nothing, when FULL.bin is not the file EDIT.img came from, when EDIT.img was changed
outside CHIRP, when a row holds a channel that is not plain analog FM, or when any other byte of the codeplug would
change. A deleted channel stays in the zones that list it; the radio skips it there, and the merge names those zones.

CHIRP's File > Export, Copy, Paste and File > Import work as for any radio: they move analog channels only, because
the image holds no other kind. Report problems at Crucible's issues, not to CHIRP.

## What it does

| Part | Behavior |
|---|---|
| Codeplug | The flat image of `tools/cps_client.py read`: exactly 0xAEE60 bytes, or 0x120000 and more (the editor's image). Any other size is refused |
| Synthetic image | A header with the codeplug's SHA-256, then one row per analog channel and per free slot, in slot order: the radio slot and the 56-byte channel record. No other byte of the codeplug. CHIRP's footer follows |
| Analog channel | A channel every fact proves plain FM ([the plan, section 5](../../docs/crucible/chirp-plan.md#safety-classification-the-core-of-the-design)): a complete, canonical settings area with nothing after its data; the editor's layout rule; no tag at the channel and no channel tag or system naming it as a fallback; the 80-channel zone layout; mode byte FM; a readable record with a printable ASCII name; both frequencies in the radio's transmit bands and outside the air band and broadcast FM; tone words the spec defines and CHIRP has; a power byte of 0-10 |
| Free slot | No record the radio reads, no tag, no fallback reference, and no zone that lists the slot |
| Left out | Everything else: DMR channels, any channel with a tag key (live or stale, even empty), air band and broadcast FM channels, channels the driver cannot read |
| Rows | FM or NFM, receive frequency, Duplex and Offset (`off` for receive only), tones, Skip (the scan skip bit 0x10), power, and the slot in the Comment. A change writes only the fields that changed; other bytes of the record stay as read. A new channel starts from the Codeplug Editor's blank record; without a name it gets its receive frequency as its name. A value the record or the radio cannot hold (1 GHz or more, a negative transmit frequency, a tone mode, tone, DCS polarity or skip the radio does not have) is refused, never cut or rounded |
| Power | The radio's base labels. Each carries the watts it states, else the watts of the Codeplug Editor's CHIRP CSV for its byte (1, 2, 5 or 10 W, at least 0.01 W above the level below). The choice **Radio** is the radio's own power (byte 0, its **Default TX power** setting), which the Codeplug Editor calls **Radio Default**. A channel whose level does not change keeps its byte. A new channel without a power gets the radio's factory default level. **Radio** carries 0.1 W, so a copy or a CHIRP CSV keeps the choice; any other wattage, from a CSV or another radio, becomes the nearest real level (a power under about two thirds of the radio's lowest level also becomes **Radio**, and another radio reads **Radio** as its lowest level). A channel from a radio without power levels gets the highest level. A band whose label differs is named in the Comment |
| Zones | Not shown or changed in this version |
| Files | `--make-img` and `--merge` write new files only and never their input. File > Save replaces only a synthetic image; a codeplug, a CSV file or a link is refused. A failed write leaves no file |

## Develop

| Command | What |
|---|---|
| `python3 tools/chirp/crucible_chirp.py --self-test` | Name check vectors; no CHIRP needed |
| `python3 tools/chirp/crucible_chirp.py --make-img ...` | The synthetic image (see Use) |
| `python3 tools/chirp/crucible_chirp.py --merge ...` | The merge (see Use) |
| `make -C tests/host run-cpsclient` | `chirpDriverTest.py`: the golden codeplugs, literal fixtures, the merge and a seeded fuzz (`CHIRP_FUZZ_SEED`, `CHIRP_FUZZ_N`). Set `CHIRP_PATH` to a CHIRP checkout to run the CHIRP classes and CHIRP's own import code too |
| `python3 tools/crucible_chirp_radios.py` | Rewrite the radio table from crucible.toml and the board registry |

The radio table between `# generated` and `# end generated` is written by `tools/crucible_chirp_radios.py`. Don't edit
it by hand: `tools/ci.sh` fails when it is stale.
