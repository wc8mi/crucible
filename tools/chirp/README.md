<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# CHIRP driver

`crucible_chirp.py` is a CHIRP driver for radios that run Crucible firmware. It is one file, written from Crucible's
specs. The design record is [ADR 010](../../docs/crucible/adr/010-chirp-driver.md).

| Topic | Where |
|---|---|
| CPS requests and the codeplug image | [open-firmware-cps.md](../../docs/spec/open-firmware-cps.md) |
| Debug link frame, VERSION | [debuglink.md](../../docs/spec/debuglink.md) |
| CODEPLUG INFO and SUMS | [cps-fast.md](../../docs/spec/cps-fast.md) |
| Settings area, channel tags | [codeplug-settings.md](../../docs/spec/codeplug-settings.md), [channel-modes.md](../../docs/spec/channel-modes.md) |

## Use

1. In CHIRP, turn on Help > Developer Mode and restart CHIRP.
2. File > Load Module, then pick `crucible_chirp.py`.
3. Radio > Download From Radio. The vendor is Crucible; the model is the radio's maker and model.

Report problems at Crucible's issues, not to CHIRP.

## What it does

| Part | Behavior |
|---|---|
| Identify | VERSION `board=` must be the model picked. CODEPLUG INFO gives the image's address on the wire |
| Download | The EEPROM image and the flash codeplug, with `R` |
| Upload | Only the sectors that differ (CODEPLUG SUMS, else a read), each read back. Then `C 5`: the radio reloads without a restart |
| Kept from the radio | Its name and DMR ID, its settings block, the VFOs |
| Edits | FM and DMR channels, in place: the bytes CHIRP has no field for stay as they were. Zones as banks |
| Refused | A channel with a live tag (P25, NXDN, YSF, M17, trunked) is shown but immutable. A newer settings area refuses the upload |
| Delete | Clears the in-use bit, drops the channel's tag, takes the channel out of every zone |

## Develop

| Command | What |
|---|---|
| `python3 tools/chirp/crucible_chirp.py --self-test` | Layout, tags, tones, power; no CHIRP needed |
| `make -C tests/host run-cpsclient` | `chirpDriverTest.py`: a round trip against cpsSim; the CHIRP classes too when CHIRP is installed |
| `python3 tools/crucible_chirp_radios.py` | Rewrite the radio table from crucible.toml and the board registry |

The radio table between `# generated` and `# end generated` is written by `tools/crucible_chirp_radios.py`. Don't edit
it by hand: `tools/ci.sh` fails when it is stale.
