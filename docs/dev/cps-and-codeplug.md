<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->

# CPS, Codeplug and Settings

A radio is programmed three ways: the [Codeplug Editor](codeplug-editor.md) in the browser (the recommended way, over
the debug link's fast codeplug protocol, [cps-fast.md](../spec/cps-fast.md)), qdmr through a shim that speaks the
open-firmware CPS protocol qdmr already supports, and `tools/cps_client.py` for scripts. All three use the codeplug
layout qdmr writes. Users: [Programming the radio](../user/04-programming.md).

## The CPS shim

| Part | Where |
|---|---|
| Protocol engine (no RTOS, no USB) | `core/cps/cps_openfw.c` |
| Hook to the host link and reboot | `core/cps/cps_port.c` |
| Dispatch on the host port | `core/hostlink` (first byte: `0xE0` MMDVM, `A5 5A` debug link, other bytes CPS) |
| Switch | `CONFIG_CPS_OPENFW` |
| Host tests | `tests/host/cpsTest.c`, and `tests/host/cpsSim` serving the engine on stdin and stdout |
| Test client | `tools/cps_client.py` (`info`, `read`, `write`, `verify`) |

The session ends at `C 5` or after 10 s without a byte. The shim refuses writes to the radio's own areas (settings,
journal). It writes the quick-key slots like the rest: the side key assignment lives there
([ui.md](../spec/ui.md) 3.1).

| Document | Covers |
|---|---|
| [cps-protocol.md](../spec/cps-protocol.md) | The shim: requests, reads, writes, control commands, what qdmr sends, counters, open decisions |
| [open-firmware-cps.md](../spec/open-firmware-cps.md) | The wire protocol and the codeplug layout in prose |

`tools/cps_client.py` transfers the same regions qdmr does, so it is the stand-in for qdmr in tests:

```
python3 tools/cps_client.py read backup.bin
python3 tools/cps_client.py --exec "tests/host/cpsSim --populate" info     # against the simulator
```

## The codeplug

The radio reads the open-firmware layout in place (`core/codeplug`): zones, channels, contacts, talkgroup lists, the DMR ID
database. Edits made on the radio (save a temporary change, rename, add a contact) go through the editing model in
[codeplug-native.md](../spec/codeplug-native.md) section 2 and are written by the housekeeping task as storage jobs.
A native codeplug format is planned in the same document and only partly built. Channels of other digital modes, their systems
and keys are keyed records beside the layout: [channel-modes.md](../spec/channel-modes.md), and
[Adding a mode](adding-a-mode.md).

## Regression check

`site/tests/cpcheck.sh` (`tools/ci.sh` step `codeplug`; the python step's site tests run it too) checks that the radio
and the Codeplug Editor read the same codeplugs the same way, in every build a release may ship. Host only: no radio.

| Part | What |
|---|---|
| Goldens | Synthetic codeplugs built by the editor's model (`site/tests/cpgoldens.mjs`): FM and DMR (tones, power, flags, Accept Invalid CRC), DMR AES (a key, no key), P25 (NACs, squelch, unit ID, octet 5 encrypted), NXDN (rates, RANs, scrambler key), YSF (DN, VW, V/D mode 1), M17 (CAN, hear every CAN, destination, callsign), trunking, another editor's layout ([channel-modes.md](../spec/channel-modes.md) 2.5). Never a radio's codeplug |
| Dump | `tests/host/cpsSim --detail`: every record the radio reads, and per tagged channel its kind as read, whether the build runs it, its block and its mode's fields. `site/tests/cpdump.mjs` prints the same from the editor's model |
| Vectors | `tests/vectors/codeplug/<name>.txt`: the radio's dump and the image's SHA-256. A change to either fails the check |
| Builds | `cpsSim-san` (every mode) and `cpsSim-no-<SWITCH>`, each under ASan and UBSan. The switches are those that gate a channel kind (`codeplug_modes.h`) and that `crucible.toml [ci] matrix` or `config/crucible.mk` turns off |
| Radios | `cpsSim` as each image of each radio (`sim_radios`), narrowed to `crucible.toml [radios]` |

Each golden must:

- match its vector;
- decode in the editor to the radio's dump, and encode back to the same bytes;
- read without a sanitizer report in every switch-off build, each record as the full build reads it, and a channel of
  a kind the build lacks as that kind with `runs 0`: unsupported, never a plain FM or DMR channel;
- read the same on each radio at its codeplug base, at the power level the editor's Made For shows. Made For flags a
  channel's mode on a radio exactly when that radio's firmware lacks the mode, and the band edges are the radio's.

A change that alters what the radio reads, or the bytes the editor writes, updates the vectors on purpose:

```
RFOUNDRY_CP_GOLDEN=update site/tests/cpcheck.sh
git diff tests/vectors/codeplug    # review every line
```

A new mode adds a golden in `cpgoldens.mjs`, its fields to `mode_line` in `cpsSim.c` and to `cpdump.mjs`, and its
source file to `SIMDL` in `tests/host/Makefile`.

## Settings and safe writes

Radio settings (not the codeplug) live in a ring of records with a sector journal for power-safe writes:
[settings-store.md](../spec/settings-store.md).

| Topic | Section |
|---|---|
| The flash areas on each radio | 1 |
| Record format, versions, defaults | 2 |
| Adding a field: append only | 3 |
| Who writes and when | 3.0 |
| Privacy key slots | 3.1 |
| The sector journal | 4 |
| The foreign region guard (a radio coming from stock firmware) | 5 |

A new setting is appended to the record, gets a default, and goes into the settings reference of the user manual,
[Settings](../user/17-settings.md), with its status.
