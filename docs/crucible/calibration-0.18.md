<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Power calibration work kept for 0.18

The branch `calibration/0.18` keeps the newest power calibration work, which moved from 0.16 to 0.18 (item 134,
2026-12-24). It is a starting point to take code from, not a branch to merge as it is. It is based on
`releases/0.16`.

## In this branch

| Part | Where |
|---|---|
| The DM-32UV's calibration menu on the radio, 0.16 version | PR 599 at `e4ce11bcd`: `core/ui/ui_pacal.c`, `core/radio/pa_presets.c`, the calibration parts of `core/radio/radio_sm.c`, `core/settings/settings.c` and `core/debuglink/`, with host tests and docs |
| The web editor without its Power tuning page | PR 599, `65d650751` |
| [ADR 017](adr/017-on-radio-power-calibration.md): steps, slots, bounds, file backup | From `releases/0.15` (PR 575, revision of 2026-12-21) |
| [ADR 018](adr/018-boot-calibration.md): calibration as a boot mode | Revision 7 of 2026-12-24: answers the 16 review findings, makes the later reviews' corrections, and records the owner's answers to Q1 to Q8 and on writes (e6614, e6623, e6636). Codeplug writes belong to item 195: a radio without it does not get the menu in 0.18. The open items for item 195 are in section 10. No code yet |

ADR 018 replaces how the menu opens and runs. Its last review found three open blockers in the PR 599 design (an SNMP
write, a debug link reboot that loses a Save, a TFTP upload left open after PPP ends). The boot mode is meant to
remove that class of fault, so the refusals and gates that PR 599 adds to the running radio are mostly not needed.

## In other branches

These histories conflict with this branch, so they were not merged. Take changes from them by hand.

| Branch | Head | What | State |
|---|---|---|---|
| `dbehnke/item134-016-backup-r2` | `f27e030fb` | Backup and restore of the calibration slots: editor, `tools/crucible_calibration.py`, held writes, restore token, block guard | Newest backup work. Built on PR 599 at `f9f721223` |
| `dbehnke/item134-016-backup` | `0bcac490a` | PR 600, the same backup before the restore token and block guard | Superseded by `-r2` |
| `dbehnke/item134-016-cal` | see branch | PR 582, menu and backup together for 0.16 | Superseded by PR 599 and `-r2` |
| `dbehnke/item134-016-ptt-trial` | `c156d58fd` | The rework of the armed power test, moved out of PR 599 | Not in PR 599 |
| `releases/0.15` | see branch | The first menu (PRs 573, 576, 577) and `site/static/js/editor/pa_calfile.js`. Merged after v0.15.9, never released | Superseded by PR 599 |
| `dbehnke/item134-015-fix` | `e00012b65` | PR 596, fixes to the 0.15 menu | Superseded by PR 599 |
| `dbehnke/item134-web-cal-removal` | `dec2b2be8` | PR 578, the web page removal for 0.15 | Superseded by the removal in `releases/0.16` |
| `dbehnke/md9600-uhf-low-calibration-015x` | `e9487640c` | PR 523, the slot wizard on the web page, for `main` | Superseded: the page is removed |
| `calibration/archive-016-menu-ptt-epoch` | `0df297bae` | An alternative fix for PTT presses still queued at a menu exit | Was local only. PR 599 solved the same fault another way |
| `calibration/archive-016-cal-local` | `41afb943f` | The local line of PR 582 before it was rebased | Was local only, superseded |
| `calibration/archive-guided-wizard-web` | `07ad96b73` | Test packages and help for the web wizard, v0.15.5 and v0.15.6 | Was local only, superseded |
| `calibration/archive-dm32-audio-trial` | `b4ad56974` | A DM-32UV audio trial with an early preview of guided calibration | Was local only. The preview shipped in v0.9.0; the audio commits are separate work |

## What a radio already stores

Released firmware stores calibration in two places and uses both on every transmission. 0.18 must keep reading them:

- own rows and older guided profiles, in the board's own tuning sector (`boards/*/pa_tune_*.c`)
- up to three exact-frequency slots, in the settings (`settings_pa_profile_t`)

The untagged 0.15.10 menu build also wrote a fourth slot. PR 599 loads its records (`tests/host/settingsTest.c`,
`test_pa_015_record`).
