<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 013. A second MD-9600 image: the repeater build

| | |
|---|---|
| Status | Accepted (the owner, 2026-12-04); revision 1: the variant's folder (D1) |
| Date | 2026-12-04 |
| Decides | How Crucible ships a second image for one radio: what the MD-9600 repeater image holds, how a variant is defined, built, named, offered in the flasher and documented, and how it keeps a mobile radio safe at repeater duty |
| Card | Regula u129 |

## Context

1. **The request.** The owner (KF8S, 2026-12-04): "the 9600 has more power.. so can we just make an md9600-repeater
   build that only includes hotspot and SFR and AMBE modes? dropping p25/m17 .. basically a slimmed down whatever a
   repeater would need." And: "i want a md9600 normal build too .. but that normal build doesn't need the hotspot."
2. **Answers already given** (KF8S, 2026-12-04): split duplex is in the repeater image, and FM stays, so the radio
   still works as a normal FM radio.
3. **The radio as a modem.** In a repeater the MD-9600 is the RF modem of MMDVMHost (Pi-Star, WPSD) on a Raspberry
   Pi, over USB (the host link, [mmdvm-protocol.md](../../spec/mmdvm-protocol.md)). The Pi does the network, the
   talkgroups and the repeater logic. One radio is a simplex hotspot or a single frequency repeater
   ([sfr.md](../../spec/sfr.md)). Two radios are one duplex repeater ([split-duplex.md](../../spec/split-duplex.md)).
4. **The hotspot carries DMR only.** `core/hotspot` answers SET_MODE for DMR. Every other MMDVM mode (D-Star, YSF,
   P25, NXDN) gets NAK 2 (`MMDVM_NAK_WRONG_MODE`). So "AMBE modes" for a repeater means DMR. The radio passes raw DMR
   frames. The vocoder is not on the repeater path.
5. **Crucible ships the hotspot nowhere today.** `config/crucible.mk` turns `HOTSPOT` (with split duplex) and `SFR`
   off for flash, to make room for YSF VW and M17. The normal MD-9600 image keeps them off (u121 leaves them off). On
   release/0.10.0 the normal image with them turned back on does not link: flash is over by 4,936 B (D2).
6. **Crucible has never shipped two images for one radio.** The MD-UV380 has two images (5 W and 10 W), but those are a
   hardware build option (`board.toml [[build_options]]`): each one reports its own board name, and the flasher picks
   it from the hardware. A repeater image is the same hardware with different firmware.
7. **RadioFoundry already has release variants.** `config/variants/<name>.mk` is a named set of switches
   ([build-config.md](../../build-config.md#variants)), built with `make VARIANT=<name>`. The Makefile reads it
   after the board's `board.mk` and before the board's `config.mk` and `config/crucible.mk`, all with `?=`, so the
   variant wins over both. The radio reports it as the debug link's `preset=`. `tools/release.py --variant` names the
   files `rfoundry-<board>-<variant>-<version>` and writes `variant` in the manifest. The flasher's update logic
   (`site/static/js/flasher/update.js`) never moves a radio off its variant. Upstream's two variants (`amateur`,
   `commercial`) only turn switches off.
8. **Crucible's release index does not know variants.** `releases.js` `forRadio` picks an image by board and build
   options only. A second MD-9600 image with the same options would be ambiguous: the first one in the list would win.
9. **Duty cycle.** A mobile radio at repeater duty transmits for much longer than in normal use. Split duplex has a
   power cap and a duty guard on its TX half ([split-duplex.md](../../spec/split-duplex.md) 5.6: RF level capped at
   64, at most 180 s for one key-up, then 20 s off). The simplex hotspot and the SFR have no guard. The MD-9600's
   power per level is not yet measured with a meter ([hardware-md9600.md](../../spec/hardware-md9600.md) 17).

## Decision

### D1. A Crucible variant, `repeater`, on `boards/md9600`

The repeater image is a release variant: `config/variants/repeater.mk`, Crucible's own file, built with
`make BOARD=md9600 VARIANT=repeater`. There is no new board directory: the hardware, the pins, the calibration and the
board name are the same.

It breaks upstream's rule that a variant only turns switches off. It turns the hotspot, split duplex and SFR on
(`CONFIG_HOTSPOT ?= y`, `CONFIG_HOTSPOT_SPLIT ?= y`, `CONFIG_SFR ?= y`). The read order allows this: the variant comes
before `config/crucible.mk`. The file's header says why. It is a new file, so upstream merges never touch it.

**Revision 1 (2026-12-04, step 1): `config/crucible-variants/repeater.mk`, not `config/variants/`.** RadioFoundry's
site (`site/rfoundrysite/repo.py`) reads every file in `config/variants/` as a preset of every radio. It refuses a
`?= y` line, and it would build and list the repeater preset on every board's page. Crucible's variants have their own
folder. The Makefile looks for `VARIANT=<id>` in both folders (`VARIANT_MK`), the preset check knows both, and
`tools/release.py --variant` takes either. Each is a one-line change in a RadioFoundry file. `crucible.toml [[variants]]`
(D3) names the board each variant is for, and `tools/crucible.py` checks that its file is in the new folder.

The radio reports `preset=repeater` (the debug link's VERSION, and the update stub's identity). An update then keeps
it on the repeater image.

### D2. What the image holds

FM stays (owner, 2026-12-04). DMR stays: the hotspot needs it, and the radio stays a usable DMR radio. Everything else a
repeater does not use goes out, to give flash and RAM to the hotspot and to make the image simple to support.

| In | Why |
|---|---|
| `FM`, `SUBTONE`, `FM_TX_TONES`, `DTMF` | A normal FM radio (owner, 2026-12-04) |
| `DMR`, `DMR_TALKER_ALIAS`, `DMR_SIGNALING`, `DMR_EMERGENCY` | The repeater's air mode, and a normal DMR radio |
| `HOSTLINK`, `HOTSPOT`, `HOTSPOT_SPLIT` | MMDVMHost over USB; two radios as one duplex repeater (owner, 2026-12-04) |
| `SFR`, `SFR_DUALPATH_RX`, `SFR_CWID` | A single frequency repeater, standalone or through the host; its CW ID |
| `PA_TUNE`, `TX_POWER_MENU` | The power a repeater runs at, set per band and level |
| `DEBUGLINK`, `CPS_OPENFW`, `CPS_FAST`, `STUB_ENTRY` | The Codeplug Editor, the flasher's update path, bench tests |
| `CRASH_LOG`, `CRASH_SCREEN`, `CRASH_REPORT`, `WATCHDOG`, `SUPPORT_INFO`, `DIAG` | A radio that runs unattended must restart and say why |
| `UI_SETTINGS`, `KEY_ASSIGN`, `CHANNEL_LIST`, `CHANNEL_EDIT`, `ZONE_EDIT`, `CONTACT_EDIT`, `VFO`, `VFO_FM`, `VFO_DMR`, `BEEP`, `SIGNAL_METER`, `VOLUME_BAR` | The radio's ordinary menus and screens |
| `RX_AGC`, `TX_DC_BLOCK`, `TX_MIC_LIMITER`, `AUDIO_AGC_ON_UPDATE` | Crucible's audio on the radio's own FM and DMR calls |

| Out | Why |
|---|---|
| `P25`, `NXDN`, `YSF`, `M17`, `DSTAR` (and their sub-switches) | Not on the repeater path: the hotspot carries DMR only (Context 4). The owner asked to drop P25 and M17 |
| `APRS` (all), `SATELLITE_TLE` (and `CLOCK`, which follows it), `GPS_SKY`, `GPS_UTM` | Not repeater work |
| `SCAN`, `DUAL_WATCH`, `ZONE_PRIORITY` | A repeater stays on its channel |
| `DMR_IP_GATEWAY`, `USB_NETWORK`, the `NET_*` services, `DMR_UDP_COMPRESS` | The Pi does the network; the host link is the hotspot's |
| `DMR_PRIVACY`, `DMR_AES`, `DMR_TMS`, `DMR_ARS`, `DMR_LRRP`, `DMR_GPS`, `DMR_SMS`, `DMR_ROAMING` | Radio-side features a repeater modem does not use |
| `VOICE_PROMPTS`, `MIC_TEST`, `MIC_AUTO`, `RSSI_GRAPH`, `MDC1200`, `SQL_TONE_HOLD`, `BATTERY_SAVE`, `VOX` | Handheld and operator features |

Measured on release/0.10.0 (1c66a70f8), with the switches above set on the command line (2026-12-04). App region
737,280 B (720 KB); main RAM 131,068 B:

| Build | Image | Flash free | Main RAM, static | Stack check | Warnings |
|---|---|---|---|---|---|
| Normal (today's default) | 696,488 B | 40,792 B | 95,732 B | every task fits | 0 |
| Normal plus `HOTSPOT`, `HOTSPOT_SPLIT`, `SFR` | does not link: flash over by 4,936 B | | | | |
| Repeater (this list) | 394,224 B | 343,056 B | 60,812 B | every task fits | 0 |

The hotspot no longer fits in the normal image at all. That is why it needs its own image. The repeater image is 43 %
smaller than the normal one and leaves about 35 KB more main RAM for the hotspot's buffers.

**Measured per switch (step 1, 2026-12-04, release/0.10.0 dedcf2251).** The repeater image as built from
`config/crucible-variants/repeater.mk`: 394,344 B of flash, 69,008 B of static main RAM, 0 warnings, every task's
stack fits. Each row is one more build with that switch turned back on (a switch that needs another one off here, with
it), against that image. No build with a switch back on gave a warning. CCM RAM is 99.6 % full in every build.

| Switch turned back on | Flash | Main RAM, static |
|---|---|---|
| `M17` | +62832 B | +8544 B |
| `DSTAR`, `P25`, `MBE2400` together (the first needs the others) | +61856 B | +9880 B |
| `P25` | +48660 B | +6360 B |
| `YSF` | +42924 B | +5040 B |
| `MDC1200`, `APRS` together (the first needs the others) | +38068 B | +7936 B |
| `SATELLITE_TLE` | +34648 B | +2168 B |
| `APRS` | +33620 B | +7880 B |
| `NXDN` | +33356 B | +1552 B |
| `DUAL_WATCH`, `SCAN` together (the first needs the others) | +30096 B | +5264 B |
| `DMR_IP_GATEWAY`, `USB_NETWORK` together (the first needs the others) | +14624 B | +8496 B |
| `DMR_ROAMING` | +12712 B | +628 B |
| `DMR_AES`, `DMR_PRIVACY` together (the first needs the others) | +8416 B | +920 B |
| `VOICE_PROMPTS` | +8176 B | +2048 B |
| `ZONE_PRIORITY`, `SCAN` together (the first needs the others) | +7724 B | +136 B |
| `GPS_UTM`, `GPS_SKY` together (the first needs the others) | +6960 B | +200 B |
| `SCAN` | +6924 B | +0 B |
| `GPS_SKY` | +5680 B | +184 B |
| `USB_NETWORK` | +4708 B | +6216 B |
| `MIC_TEST` | +4144 B | +80 B |
| `DMR_LRRP` | +3972 B | +240 B |
| `DMR_TMS`, `DMR_SMS` together (the first needs the others) | +3692 B | +176 B |
| `DMR_PRIVACY` | +3064 B | +488 B |
| `DMR_SMS` | +2484 B | +152 B |
| `DMR_ARS` | +2372 B | +40 B |
| `MIC_AUTO` | +2344 B | +16 B |
| `SQL_TONE_HOLD` | +1964 B | +160 B |
| `RSSI_GRAPH` | +1736 B | +296 B |
| `DMR_GPS` | +1472 B | +16 B |
| `VOX` | +716 B | -8 B |
| `DMR_UDP_COMPRESS` | +528 B | +0 B |
| `BATTERY_SAVE` | +280 B | -16 B |

The list is a starting point. The PR that writes `repeater.mk` measures each switch it leaves out and may keep one
back if it costs nothing and a tester asks for it.

### D3. `crucible.toml [[variants]]`

A new table says which radios get which variants:

```toml
[[variants]]
id = "repeater"            # config/variants/repeater.mk
board = "md9600"           # a radio of [radios]
title = "Repeater"
note = "For an MMDVM repeater or hotspot with Pi-Star or MMDVMHost. Leaves out P25, NXDN, YSF, M17, D-STAR, APRS and scan."
```

`tools/crucible.py` checks it: the variant file exists, the board is in `[radios]`, an id is used once per board. The
radio's normal image is still the full build (no variant). This list is part of CRUCIBLE.md rule 4's exception, like
`[radios]`.

### D4. Build and CI

- `tools/kf8s_build.py` builds each `[[variants]]` entry after the board's own images, with every build option value
  of that board (the MD-9600 has none). It passes `VARIANT=<id>` to make and `--variant <id>` to `tools/release.py`,
  and records `"variant": "<id>"` on the image in `build.json`. An image without the key is the full build.
- `tools/ci.sh` builds each variant's image as a third configuration of its board (default, maximal, variant), with the
  same stack check and the zero-warnings rule. The `[ci] matrix` builds stay as they are.
- The host tests do not change: the hotspot, split and SFR suites already run in every CI run.

### D5. Names

| Where | Normal image | Repeater image |
|---|---|---|
| Image and manifest | `rfoundry-md9600-<version>.bin` | `rfoundry-md9600-repeater-<version>.bin` (release.py's existing scheme) |
| Manifest `variant` | `full` | `repeater` |
| Debug link `VERSION` | `preset=full` | `preset=repeater` |
| About | as now | a line "Repeater build" under the version |
| Release notes | as now | a line for the repeater image under the MD-9600 |

The About line is generic: any build whose preset is not `full` or `custom` shows the variant's title. The board name
stays `MD-9600`, so the Codeplug Editor and the flasher identify the radio as now.

### D6. The flasher

- **Release index.** Each image entry in `releases/index.json` gets `variant` (absent: `full`). `releases.js`
  `forRadio` takes the variant and matches it as it matches build options.
- **Install.** The MD-9600's card offers two choices: **Normal** (the default) and **Repeater**, with the variant's
  note and a warning: "This image is for a radio that runs as a repeater or hotspot. It does not have P25, NXDN, YSF,
  M17, D-STAR, APRS or scan."
- **Update.** The flasher reads `preset=` and offers the same image again, as `update.js` already does. To change from
  one image to the other, the user picks the other one on purpose, and the page shows the warning first. Settings and
  the codeplug stay: both images use the same codeplug and settings layout.
- `crucible_site.py` copies the repeater images with the others and fails the build if a `[[variants]]` entry has no
  image in a release that has its board.

### D7. Duty cycle and power

1. **One guard for every hotspot role.** The split TX half's power cap and duty guard (Context 9) apply to the simplex
   hotspot and the SFR too. This is a change in the shared `core/hotspot` code, so every build with the hotspot gets
   it, not only this image (AGENTS.md rule 4, one stack).
2. **Defaults from a measurement.** Before the first release with the repeater image, the owner runs the radio on a
   dummy load at repeater duty: each band, the levels a repeater would use, for an hour, and notes the heat sink's
   temperature. The guard's defaults (power cap, longest key-up, cool-down) come from that test, and are recorded in
   `hardware-md9600.md`. Until then the image is not released.
3. **No automatic transmission in tests.** HIL tests of the repeater image key the radio only with `--allow-rf`
   ([tests/hil/README.md](../../../tests/hil/README.md)).

### D8. Documentation

- A Crucible docs page, **Repeater** (`site/crucible/docs/`, STE, `requires: HOTSPOT SFR HOTSPOT_SPLIT`): what the
  image is, how to install it, and how to set up Pi-Star or MMDVMHost with one radio (hotspot or SFR) and with two
  radios (split duplex). The docs build already limits a page to the radios that have its switches.
- The **Radios** and **Features** pages show the variant from the build's switches, as they show the other images.
- `docs/kf8sfork/README.md` gets a section for testers: the dummy-load test (D7) and the Pi-Star checks, simplex
  and split.

## Alternatives considered

| Option | Why not |
|---|---|
| A new board, `boards/md9600r` | Copies the board's files. Every fix to the MD-9600 would have to go into both (AGENTS.md rule 4: one stack) |
| A build option in `board.toml` (like the MD-UV380's 10 W) | Build options choose hardware and change the board name the radio reports. The flasher would treat the repeater image as different hardware |
| Switches on the command line only | The radio would report `preset=custom`. The flasher could not tell it from a one-off build, and an update could move it back to the normal image |
| The hotspot in the normal image | The owner does not want it there. It costs flash that YSF VW and M17 use (Context 5) |
| A guard only in the repeater image | The hotspot code is shared. A guard that exists in one image only is a second behavior for the same code |

## Consequences

- Each release builds and packages one more image. The ZIP grows by one image and its manifest.
- `tools/kf8s_build.py`, `tools/ci.sh`, `tools/crucible.py`, `tools/crucible_site.py` and `releases.js` learn about
  variants. Each change is in Crucible's own code or in a file Crucible already changes.
- The duty guard in simplex hotspot and SFR changes behavior for anyone who builds the hotspot back into another radio.
  It is a safety limit, and its defaults are the split guard's until the owner's test sets the MD-9600's.
- `[[variants]]` can give another radio a repeater image later without a new decision. Each new radio still needs its
  own dummy-load test before it ships.

## Open points

1. **NXDN and YSF. Decided by the owner (2026-12-04): out.** The repeater image is DMR only, as in D2. The owner's
   words were "AMBE modes". NXDN and YSF DN also use AMBE, but the hotspot carries DMR only today (Context 4), so in
   this image they would only be radio modes. u122 (more hotspot modes) could bring them back later, when the hotspot
   can carry them, as `?= y` lines with their measured cost.
2. **About line. Decided by the owner (2026-12-04): as recommended.** About says "Repeater build" (D5). The boot
   screen stays as it is.

## Work after acceptance

| Step | What |
|---|---|
| 1 | `config/variants/repeater.mk`, `crucible.toml [[variants]]`, `tools/crucible.py` checks; measure flash and RAM per switch; 0 warnings, stack check |
| 2 | `kf8s_build.py`, `ci.sh`, `release.py` entries in `build.json`; `crucible_site.py` and `releases.js` variant matching; site tests |
| 3 | The duty guard in simplex hotspot and SFR (host tests); the About line |
| 4 | The flasher choice and warning; translations |
| 5 | Docs (STE): the Repeater page, the testers' section |
| 6 | Owner: the dummy-load test sets the guard's defaults; a Pi-Star check, simplex and split |
