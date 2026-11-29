<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 009. Caller at a glance, My radio, one quick menu across modes, a privacy switch

| | |
|---|---|
| Status | Accepted |
| Date | 2026-11-29 |
| Decides | How Home shows a YSF or M17 caller, what Settings > My radio holds, the quick menu's tiles in each mode, the P25 radio default, the M17 destination's characters, and how DMR basic privacy turns on |

## Context

The owner tested the first full release's candidate on the radios and asked for these changes before it ships as
0.3.0 (2026-11-29). An independent review of the first draft corrected several facts; this text includes them.

1. **Callers are hard to read in YSF and M17.** A played P25 call takes Home with the caller in the large font
   (`draw_p25_call`, `CONFIG_CALLER_DETAILS`). YSF and M17 show the caller on Home's normal talk line
   ("SRC > DST", [m17.md](../../spec/m17.md) 6.4), in the normal font. Their larger caller layout is on the RX audio
   levels screen only (`draw_air_audio`, Settings `UI_SET_RX_AUDIO_LEVELS`).
2. **"DMR ID and name" undersells what it holds.** Settings > My radio has two rows: "DMR ID and name" and About. The
   first opens a screen with the DMR ID, the radio name, two boot lines, the YSF callsign, the YSF radio ID and the
   M17 callsign. The radio-wide NXDN and P25 unit ID records exist ([nxdn-codeplug.md](../../spec/nxdn-codeplug.md) 1,
   [p25-codeplug.md](../../spec/p25-codeplug.md) 1), but only the Codeplug Editor writes them. When the NXDN record
   is unset the radio sends the DMR ID if it is 65519 or lower, else unit 1 (`nxdn_unit_id_decode`). When the P25
   record is unset the radio sends the DMR ID (24 bits hold it).
3. **The quick menu differs from mode to mode.** `ui_quick_kind` (`core/ui/ui_screens.c`) has an FM table and a DMR
   table and patches tiles for YSF, NXDN and digital monitor. On a channel:

   | Mode | 3 | 5 | 6 | 8 |
   |---|---|---|---|---|
   | FM | Tone | Monitor | VOX | Bandwidth |
   | DMR | CC | Hear all | Privacy | Talk to |
   | YSF | Rooms | Monitor | Voice mode | DG-ID |
   | NXDN | Tone, dimmed | DMon | VOX, dimmed | Rate |
   | P25 | Tone, dimmed | DMon | VOX, dimmed | Bandwidth, dimmed |
   | M17 | Tone, dimmed | Monitor | VOX, dimmed | Bandwidth, dimmed |

   In the VFO a Monitor or Privacy tile becomes TX freq (`QT_SPLIT`: the offset line, or a typed TX frequency). Digital
   monitor is chosen before that, so the TX freq tile is tile 5 on FM, YSF and M17, tile 6 on DMR, and absent on NXDN
   and P25. The talk target picker, the long CONTEXT press and the Talk target side key refuse every mode but DMR
   ("Talk target: DMR channels only"), although NXDN and P25 send group and unit calls. M17's destination is set only in
   Settings > Talk & listen > M17.
4. **P25's radio default is not stored.** The VFO cycles FM, DMR, P25, NXDN, YSF, M17. In P25 it runs on the radio's
   P25 settings, which are RAM only: NAC 0x293 and group 1 after each restart. NXDN's are stored (ADR 004), and so are
   M17's.
5. **The M17 destination entry refuses '#' and '@'.** `m17_dest_ok` (`core/m17/m17_codeplug.c`) takes 0-9, A-Z, '-',
   '/', '.' and space. The address code (`m17_addr_encode`) and the M17 specification also have "#" addresses
   ("#ECHO") and the broadcast name "@ALL".
6. **The privacy tile is the only way to turn basic privacy on.** Tile 6 on a DMR channel turns it on "for now", but the
   radio saves `settings_t.privacy_active` with its other state, so it comes back after a restart. Settings > Privacy
   sets the key only. The descrambler for received calls and data is set only while privacy is on (`radio_sm.c`,
   [dmr-voice.md](../../spec/dmr-voice.md) 5). Most countries do not allow scrambled voice on amateur frequencies.

## Decision

### 1. One call screen for P25, YSF and M17

A played YSF or M17 call takes Home as a P25 call does. One shared screen (`draw_air_call`, generalized from
`draw_p25_call`) shows:

| Row | P25 | YSF | M17 |
|---|---|---|---|
| Caller, large font | the ID, name from contacts or the ID database | the callsign, "?" until heard | the callsign, "?" until heard |
| Second row | as before | `DG-ID n` and the voice mode | `CAN n > destination` |
| Then | | | the call's META text |
| Last | the RX AGC line and the signal meter | the same | the same |

- It comes before the RX audio levels screen, as P25's does.
- Large-text Home, dual watch panes, YSF room data and calls not played keep their own layouts.
- Same switch as P25's: `CONFIG_CALLER_DETAILS`, with `CONFIG_YSF` and `CONFIG_M17`.

### 2. Settings > My radio lists its rows directly

The "DMR ID and name" level goes. My radio lists:

| Row | Range | Unset shows |
|---|---|---|
| DMR ID | 1 to 16776415 | as before |
| NXDN ID | 1 to 65519; 0 removes it | what the radio sends: the DMR ID when it is 65519 or lower, else 1 |
| P25 ID | 1 to 16777214; 0 removes it | the DMR ID |
| YSF callsign | | as before |
| M17 callsign | | the YSF callsign, else the radio name's first word |
| YSF radio ID | read only | |
| Radio name, Boot line 1, Boot line 2 | | as before |
| About | | as before; also in Advanced |

The NXDN and P25 rows write the existing radio-wide records, the same bytes the Codeplug Editor writes. Find reaches
each row. This overrides ADR 007's "Options considered" row against a unit ID setting in the NXDN menu: the owner asked
for every identity in one place.

### 3. The quick menu: one layout across modes

Tiles 1, 2, 4, 7 and 9 do not change: Power; Squelch (Timeslot on DMR); Mode in the VFO, Copy to VFO on a channel;
Scan; Brightness.

| Mode | 3 | 5 | 6 | 8 |
|---|---|---|---|---|
| FM | Tone | **TX freq** | **Monitor** | Bandwidth |
| DMR | CC | **TX freq** | **DMon** | Talk to |
| YSF | Rooms | **TX freq** | Voice mode | DG-ID |
| NXDN | **Rate** | **TX freq** | **DMon** | **Talkgroup** |
| P25 | **NAC** | **TX freq** | **DMon** | **Talkgroup** |
| M17 | **CAN** | **TX freq** | **DMon** | **Target** |

Bold marks a change. Tile 3 is each mode's access code or setting; tile 6 is the monitor in every mode but YSF. The
rows of the numbered list on a 128x64 display are in the same order, so a radio without a keypad finds each one at the
same row in every mode.

1. **Tile 5 is TX freq in every mode.** In the VFO it does what it does today: Up/Down walk the offset line, digits
   type a TX frequency. On a channel it shows the channel's TX frequency or offset dimmed, and OK says to set it in the
   channel. There is no temporary TX frequency on a channel.
2. **Tile 6 is the monitor.** FM: Monitor, now in the VFO too. DMR, NXDN, P25: today's digital monitor latch
   ([ADR 007](007-nxdn-conventional.md) 2). M17: a new digital monitor latch that hears every CAN (below). YSF keeps
   Voice mode on tile 6; its Monitor stays on the Monitor key. VOX leaves the quick menu and stays in Settings.
3. **M17 DMon** is a latch like DMR's: M17 joins `radio_dmon_mode`, and the Monitor key and the Monitor toggle side
   key toggle it on M17 too. While it is on, the radio hears every CAN, on the VFO and on a stored channel. The stored
   "Hear every CAN" (Settings > Talk & listen > M17, and the channel's field) stays as it is. M17 does not filter by
   destination: a call to any destination already plays.
4. **NXDN Rate (tile 3)** keeps today's behavior, moved from tile 8: OK flips 4800 and 9600 and stores it
   (ADR 004 4).
5. **P25 NAC (tile 3)** edits the NAC sent and received, together. Digits type 0 to 9; Up/Down step the digit under
   the cursor through 0 to F. The tile always shows the NAC the radio sends, also while DMon hears every NAC. The DMon
   tile shows that.
6. **M17 CAN (tile 3)** edits in place, 0 to 15, as DMR's CC tile does.
7. **NXDN and P25 Talkgroup (tile 8)** open the talk target picker, as DMR's Talk to does, with the same rows
   (Default, Reply, Listen, Recent, "Type a number...", "Select contact..."). The long CONTEXT press and the Talk
   target side key open it in NXDN and P25 too. Groups and units both:

   | Mode | Group | Unit | All |
   |---|---|---|---|
   | NXDN | 1 to 65519 | 1 to 65519 | 65535 |
   | P25 | 1 to 65535 | 1 to 16777214 | 65535 |

   A contact or ID out of range is refused with the mode's limit. OK sets the target for now; hold OK on a group
   stores it as the radio default's talkgroup; a unit is always for now (ADR 004 3, now for P25 too).
8. **M17 Target (tile 8)** opens a list: "@ALL (broadcast)" first, then "Type a destination...". The text entry takes
   what the M17 address code takes (5 below). OK keeps it as the radio default's destination.
9. **A stored digital channel keeps its own settings.** On a stored NXDN, P25 or M17 channel, the Rate, NAC, CAN,
   Talkgroup and Target tiles show the channel's value dimmed, and OK says to set it in the channel (ADR 004 4; ADR 007,
   "Not wanted"). They are live where the radio default runs: the VFO in that mode, and a channel with no record of its
   own for that mode (as `ui_nxdn_on_settings`). DMR's tiles keep today's behavior. The DMon latches work on any
   channel. P25 means conventional P25 (trunking is off in Crucible).

### 4. A stored P25 radio default

As ADR 004 did for NXDN: a Settings > Talk & listen > P25 page with NAC (sent and received together, 0x293 by default)
and Talkgroup (1 by default, or All). The radio core takes them at start-up and on each change. A new Crucible settings
block holds them, appended after the NXDN block with its own marker; an older record reads the defaults.

### 5. The M17 destination follows the M17 address rules

The destination entry, the stored codeplug check and the Codeplug Editor take what `m17_addr_encode` takes: a callsign
(A-Z, 0-9, '-', '/', '.', up to nine characters), a "#" address, or "@ALL". Blank, "ALL" and "@ALL" all mean broadcast.
A destination that does not encode is refused at entry.

### 6. DMR basic privacy: a switch in Settings, off by default

- **Settings > Privacy gets a Privacy row: On or Off,** above the key type and key. Off by default.
- It is the radio-wide choice the radio already stores (`settings_t.privacy_active`). On needs a valid key; without one
  the row says so.
- The quick tile goes (`QT_PRIVACY` leaves the table; its enum and label stay, to keep upstream merges small). The
  Home "Priv" indicator stays while privacy is on. Back on Home no longer turns it off: privacy is a setting now, not
  a "for now" change.
- **At the first start after a firmware change, privacy turns off,** with the same firmware-change check as the audio
  defaults (ADR 003, revision 1). A radio that had privacy on from the old tile starts clean. The owner turns it on
  again in Settings.
- A channel turns encryption on for itself only through the codeplug: an AES-256 channel, as today. The native
  codeplug's per-channel key slot (`privacy_slot`, [codeplug-native.md](../../spec/codeplug-native.md)) is not
  implemented; this record does not add it.

### 7. Fixes found in review

- `ui_svc_talk_to` sends a target picked on a P25 channel down the DMR path (`core/ui/ui_svc_radio.c`). It gets a P25
  path over `radio_req_p25_settings` (`tx_dst`, `unit_call`), needed by 3.7 anyway.
- The NXDN ID row in the first build said "Same as DMR ID" for an ID the radio does not send (2 above).

## Options considered

| Option | Why not |
|---|---|
| Rename "DMR ID and name" and keep the level | The owner asked for the identity rows in one place. One level fewer is also one press fewer. |
| A call screen per mode | Three copies of the same layout. One stack (AGENTS.md rule 4). |
| DMon on tile 3 for NXDN and M17 | The monitor would move between tiles by mode, the fault this record removes. |
| A temporary TX frequency on a channel | No radio request exists for it. It touches dual watch, receive-only channels, the band check and satellite Doppler, which rewrites the TX frequency. The owner chose VFO only. |
| Quick selectors change a stored channel for now | Not wanted (owner, 2026-11-28, ADR 007). |
| An M17 destination filter behind DMon | M17 already plays every destination. |
| `CONFIG_DMR_PRIVACY=n` in Crucible | It also removes AES-256 (`CONFIG_DMR_AES` needs it). The owner chose a switch. |
| Privacy off at every start | A switch in Settings that forgets itself surprises the owner. Off once, at the update, clears the old tile's state. |
| The NAC tile shows "Any" while DMon is on | It reads as the NAC sent, which DMon does not change. |
| An "All" row in the picker | Not in the DMR picker either; All comes from a contact or a typed ID. |
| Keep VOX on a tile | The owner does not want to point users at VOX. |

## Consequences

- **RadioFoundry's files.** Upstream's `ui_screens.c` (`ui_quick_kind`, `ui_quick_tile`, the call screen), `ui_app.c`
  (tile actions, the picker gates), `ui_menus.c` (My radio, Privacy, P25 page), `ui_svc_radio.c` (the P25 talk path),
  `radio.h` and `radio_sm.c` (M17 in `radio_dmon_mode`, privacy at the update), `m17_codeplug.c` (the destination
  check) and `settings.h` (the P25 block). Keep each change in one place: one tile table, one call screen. Removed tiles
  keep their enums and labels.
- **Flash (AGENTS.md rule 5).** Measure each Crucible radio before and after. A part over 1 KB gets a `CONFIG_` switch,
  as ADR 007 4 did. The tile table and labels are not switchable.
- **Settings.** One new block of eight bytes for P25 (marker, NAC as 16 bits, talkgroup as 16 bits, reserved). No
  codeplug change: the ID rows write the existing records, and the M17 destination keeps its nine bytes.
- **Translations.** New: the P25 ID, NXDN ID and Privacy rows, Target, Talkgroup, "Type a destination...", the "set in
  the channel" toasts for TX freq, P25 and M17, the P25 ID limit, the P25 page. Each tile label needs its short
  alternate (six characters). DMon and TX freq exist. Every catalog (es, fr, it, zh).
- **Tests.** Host: the tile table per mode and per VFO/channel; M17 DMon; the P25 talk path; the P25 settings block
  read from an older record; the M17 destination characters; privacy off after a firmware change, kept across a
  restart otherwise. uiFlowTest rows that assert the old layout change (quick 5 DMon on P25 and NXDN, NXDN rate on 8,
  P25 tile 8, privacy on 6, DMR VFO TX freq on 6, FM Monitor and VOX, `gfxTest.c`). HIL: `test_ui.py` (VOX loses its
  quick-tile test; it moves to Settings), `test_nxdn.py` (rate tile). The UI gallery is regenerated.
- **Docs.** [ui.md](../../spec/ui.md) (quick settings, the picker), [nxdn.md](../../spec/nxdn.md),
  [p25.md](../../spec/p25.md), [ysf.md](../../spec/ysf.md), [m17.md](../../spec/m17.md),
  [m17-codeplug.md](../../spec/m17-codeplug.md), [dmr-voice.md](../../spec/dmr-voice.md) 5,
  `docs/ux/information-architecture.md` 5, the docs site pages (settings, dmr, nxdn, p25, ysf, m17, fm; dmr.md's
  "Push *, then 6" goes), and comments that name tile numbers (`keyassign.h`, `ui_app.c`).
- **Owners.** Muscle memory changes for DMR (DMon from 5 to 6) and FM (Monitor from 5 to 6). Release notes say so.

## Status of the work

| Part | State |
|---|---|
| 1, 2 (without the P25 ID row) | Built on `feat/callsign-myradio` (2058fce5); on the owner's DM32; NXDN ID text being fixed |
| 2 (P25 ID row), 3 to 7 | Built on `feat/callsign-myradio`; host tested (uiFlowTest, radioCoreTest, m17CodeplugTest, site tests); radio checks pending |
