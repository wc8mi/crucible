<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 David Behnke -->

# Crucible decision records

One file per decision that shapes Crucible: what was decided, why, what else was considered, and what it costs. A
record's supporting material (prototypes, screens) goes in a folder with the same number.

| No. | Decision | Status |
|---|---|---|
| [001](001-installer-two-paths.md) | The installer page: two paths, a work card, plain words | Accepted (amendment 1; revision 1: first install removed; revision 2: first install on every radio) |
| [002](002-tx-level-on-air.md) | TX level: one on-air target, a trim per radio | Superseded by 003 |
| [003](003-digital-agc.md) | Digital AGC: two switches, defaults per radio | Accepted |
| [004](004-nxdn-radio-default.md) | NXDN radio default: stored, 4800 bit/s, a quick rate switch | Proposed |
| [005](005-ysf-vw-vd1.md) | YSF VW and V/D mode 1: extend our engine, take the fork's self-contained parts | Accepted |
| [006](006-m17.md) | M17 voice: a new air mode on core/air, Codec 2 from codec2-fixed-point | Accepted |
| [007](007-nxdn-conventional.md) | Conventional NXDN: repeater access, digital monitor (NXDN and P25), dual watch | Accepted |
| [009](009-quick-menu-and-identity.md) | Caller at a glance, My radio, one quick menu across modes, a privacy switch | Accepted |
| [010](010-dmr-talkgroup-list.md) | DMR talkgroups on a channel: step the list, mark a mismatch, take the last talkgroup heard | Accepted |
| [012](012-dstar.md) | D-STAR DV: a new air mode on core/air, voice on the in-tree 2400 bit/s MBE codec, the fork's engine ported | Accepted (revision 2: D-STAR deferred) |
| [013](013-md9600-repeater-image.md) | A second image per radio: the MD-9600 repeater build (D1-D8); revision 2: a hotspot image for every radio | Accepted (revision 2: hotspot image on every radio) |
| [015](015-views-and-quick-watch-slots.md) | Views: Channel and Quick Watch as resting views, five favorite slots | Accepted (amendment 1) |
| [017](017-on-radio-power-calibration.md) | Power calibration on the radio: a menu for the slots, a backup, and the page's part | Proposed (revised 2026-12-21, item 134; ADR 018 amends it) |
| [018](018-boot-calibration.md) | Power calibration as a boot mode | Proposed, revision 7 of 2026-12-24: the owner answered Q1 to Q8; codeplug writes belong to item 195, which the menu depends on (item 134; what this branch holds: [calibration-0.18.md](../calibration-0.18.md)) |

## How to add one

1. Copy the headings of the latest record. Take the next number: `002-short-name.md`, material in `002/`.
2. Status is one of **Proposed**, **Accepted**, **Superseded by NNN** or **Rejected**. The maintainer (KF8S) accepts.
3. Do not rewrite an accepted record. Write a new one that supersedes it.
4. Write in the house style: short sentences, tables, ASD-STE100 for anything a user reads.
