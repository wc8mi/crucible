<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# DM-36 local testing investigation

Checked 2026-11-30. This is a local development target. Do not add it to the website or publish images before
RadioFoundry's corresponding release. The owner's requested release timing is a Crucible decision, not an upstream
release commitment.

## Upstream snapshot

[RadioFoundry PR #607](https://github.com/RadioFoundry/RadioFoundry/pull/607) is open and draft at
`4a85cf8a2f0d1bfa1884163a17853e8d80708083`. GitHub reports changes requested and no checks on that head. The author
reports successful full CI on the earlier hiss-fix revision
[`234ff22b`](https://github.com/RadioFoundry/RadioFoundry/pull/607#issuecomment-7113519658); that is not proof that
our downstream configuration passes.

The port is suitable for a local bring-up branch, subject to downstream builds and tests. It is not evidence of a
finished radio port. Two-way voice listening, physical controls and RF power remain open. DMR receive frame loss and
VHF sensitivity/dropouts are also unresolved in the PR description. The author still requests a handset check of the
DMR hiss fix. [Testing and status](https://github.com/RadioFoundry/RadioFoundry/pull/607)

## Architecture and dependencies

The board
[build file](https://github.com/RadioFoundry/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/boards/dm36/board.mk)
includes the existing DM-32UV sources and supplies its own descriptor, pin definitions and linker script. Shared
driver changes therefore require DM-32UV regression checks as well as DM-36 tests. The
[review discussion](https://github.com/RadioFoundry/RadioFoundry/pull/607#discussion_r4653472953) identified an FM
audio-gate race during DMR entry; the author added a regression test and a guard before the mode-table write.

[PR #933](https://github.com/RadioFoundry/RadioFoundry/pull/933), merged 2026-11-22, fixes HR_C7000 direct DMR receive
with base-station sync and no CACH. It is already in Crucible main as `2093f64e8`; retain it when refreshing the board. It does not resolve all the
frame loss reported by the DM-36 author. Earlier broad work was split out; Bluetooth and wireless updating are not
prerequisites for this wired bring-up. [Agreed split](https://github.com/RadioFoundry/RadioFoundry/pull/607#issuecomment-6953284056)

## Installation boundaries

The
[board profile](https://github.com/RadioFoundry/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/boards/dm36/board.toml)
requires verified backups of both flashes, owner supervision and a boot-ROM recovery plan. Its stub remains marked
`tested = false`. Do not use the stock updater. Application writes start at program offset `0xC000`; preserve the
first 48 KiB. The first-install instructions keep data flash read-only and require application readback before boot.

The
[hardware reference](https://github.com/RadioFoundry/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/docs/spec/hardware-dm36.md)
describes the programming jack as UART0 at 115200 baud; battery USB-C is charging only. A codec-free image can test
the UI and debug link. DMR voice requires the matching codec from that handset's backup. Calibration, battery scale,
bezel clearance and modem SRAM need verification on another handset. Keep the conservative main-RAM linker alias.

## Local validation and release gate

1. Build the DM-36 and DM-32UV with Crucible defaults; run stack checks and the host suite, including preflash,
   receive-control, audio-route and FD6818 regressions. Check warnings and feature-off configurations affected by
   shared changes.
2. With explicit owner authorization, verify backups, recovery, calibration, boot, display, controls, wired link and
   volume-zero behavior. Then check hiss gating with quiet and soft speech, call beginnings, FM/DMR audio in both
   directions, VHF reception and measured power. RF tests require `--allow-rf`.
3. Register DM-36 in `crucible.toml [radios] boards` and `local_only`. The
   [site builder](../../tools/crucible_site.py) filters its catalog against shipped boards, excluding `local_only`; the
   [release rules](../../CRUCIBLE.md) use it too. Check generated site output for exposure before any future deploy.
4. Before release, refresh from upstream, confirm its DM-36 release and outstanding fixes, finish the radio checks,
   and make the public-support and version changes in a separate reviewed change.

## Licensing

The upstream author declares the submission to be their work under MIT in
[PR #607](https://github.com/RadioFoundry/RadioFoundry/pull/607). Board source headers retain RadioFoundry's MIT
notice; the codec placement map has an explicit
[MIT license sidecar](https://github.com/RadioFoundry/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/tools/rfoundry/rfoundry/codec_maps/dm36/dm36-nrfb-020.json.license).
Import source and metadata only, preserve notices, and credit the PR in [CREDITS.md](../../CREDITS.md). Never commit
the codec, stock images, dumps or recordings.

## Downstream integration

The `dm36` branch starts at Crucible main `b2f5f7452`. It imports the PR delta at the snapshot above without
merging unrelated upstream history. DM-36 is a Crucible board in `crucible.toml [radios] boards`, marked
`local_only`. Default CI, public lists and release packaging omit local targets. Explicit CI selection includes them.
The website also filters nested flash-loader and codec profiles, not only the visible radio picker.

The integration retains Crucible's digital audio defaults, APRS receive-gate handling and local P25 microphone
capture in the shared board implementation. Host regressions cover the receive gate and microphone route. Board
metadata parsing follows shared descriptor headers so the existing radio's codeplug power and band profile survives.
Original MIT notices remain, downstream changes carry credit, and the source revision is recorded in CREDITS.md.

Build from the worktree with `RFOUNDRY_THIRD_PARTY` pointing to the main checkout's populated `third_party/`.
The C-SKY compiler must be on `PATH` or selected with `CSKY_GCC_DIR` (here, `/opt/csky-elf/bin/`).

```sh
make BOARD=dm36
make BOARD=dm36 stack-check
JOBS=8 tools/ci.sh --board dm36 --steps firmware
make -C tests/host
```

The local application is `build/dm36/rfoundry_dm36.bin`. It contains no AMBE codec. No hardware was accessed, flashed or keyed for this investigation. No images were published and no website was deployed.

The optional P25 microphone diagnostic (`CONFIG_P25_PARROT=y`) exhausts RAM with every Crucible default retained
on both shared boards. A focused diagnostic with `CONFIG_YSF=n CONFIG_NXDN=n CONFIG_DMR_IP_GATEWAY=n` builds and
passes stack checks on both. Leave that diagnostic off for ordinary local firmware.

## Local results

Image sizes below were measured before the local commit; embedded Git version metadata can change the size.

| Check | Result |
|---|---|
| Default DM-36 | 685,088 bytes flash; 185,352 of 211,456 bytes main RAM; stack check passed |
| Maximal DM-36 | 771,632 bytes flash; 185,728 bytes main RAM; stack check passed |
| Default DM-32UV regression | 697,724 bytes flash; 183,400 bytes main RAM; stack check passed |
| Maximal DM-32UV regression | 785,736 bytes flash; 183,792 bytes main RAM; stack check passed |
| Host suite | All 191 reported suites passed, including the imported board/driver regressions |
| Shared receive-control regression | Also passed with AddressSanitizer and UndefinedBehaviorSanitizer |
| Crucible firmware matrix | Both boards passed every applicable release matrix switch off, FM minimal and maximal builds, with zero warnings |
| Additional feature-off builds | DMR, APRS and AM receive off separately on both boards; zero warnings; stack checks passed |
| Website | Local build passed; published radio and loader catalogs contain five boards; no DM-36 text in HTML, JSON, JS or CSS |

These are compile-time and host results. They do not close the hardware checks listed above.

Repository registry, Python and license CI steps passed, including 285 flashing-tool unit tests, the tool self-tests,
942 browser-flasher tests, the strict site build (zero warnings), translations and documentation links. Optional HIL
collection/helper checks were skipped because pytest/numpy were unavailable; REUSE lint was skipped because reuse
was unavailable. The ordinary license scan and submodule checks passed.
