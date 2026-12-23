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

1. In CHIRP, turn on Help > Developer Mode and restart CHIRP.
2. File > Load Module, then pick `crucible_chirp.py`.
3. Open a CHIRP image (`.img`) of a Crucible codeplug. The driver shows its channels and zones and changes nothing.

There is no download from a radio and no upload in this version. Report problems at Crucible's issues, not to CHIRP.

## What it does

| Part | Behavior |
|---|---|
| Image | The flat codeplug image of `tools/cps_client.py read` (or the same bytes in a CHIRP `.img`): the EEPROM image, then the flash codeplug |
| Channels | 1-1024. A plain FM channel shows as FM or NFM. Anything else shows as an immutable `DMR` channel with the reason in **Crucible mode** |
| Locked | A DMR channel, any channel with a tag (P25, NXDN, YSF, M17, trunked, another editor's, live or stale), every channel when the settings area is newer or unreadable, every channel in a layout the driver does not know |
| Zones | Banks, read only; locked channels stay in their zones |
| Writes | None. `set_memory`, `sync_in`, `sync_out` and zone edits refuse |

## Develop

| Command | What |
|---|---|
| `python3 tools/chirp/crucible_chirp.py --self-test` | Name check vectors; no CHIRP needed |
| `make -C tests/host run-cpsclient` | `chirpDriverTest.py`: the golden codeplugs and synthetic images. Set `CHIRP_PATH` to a CHIRP checkout to run the CHIRP classes too |
| `python3 tools/crucible_chirp_radios.py` | Rewrite the radio table from crucible.toml and the board registry |

The radio table between `# generated` and `# end generated` is written by `tools/crucible_chirp_radios.py`. Don't edit
it by hand: `tools/ci.sh` fails when it is stale.
