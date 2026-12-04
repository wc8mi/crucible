<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 010. DMR talkgroups on a channel: step the list, mark a mismatch, take the last talkgroup heard

| | |
|---|---|
| Status | Accepted (2026-12-04, KF8S) |
| Date | 2026-12-03 |
| Milestone | 0.9.0 |
| Decides | How a user steps through a DMR channel's talkgroups, how Home shows a call on a talkgroup that PTT does not send to, and what the call back key does on a second press. Other digital modes follow in a later record |

## Context

The owner asked for a comparison with OpenGD77's user interface, which many DMR users know, and named one feature
first (2026-12-03): a repeater carries only a few talkgroups (for example 51 and 52), so the channel's RX group list
should be a list of talkgroups that the user can select on that channel. When a call is heard on a talkgroup that is
not the one the user talks to, Home shows that talkgroup inverted. A key takes the last talkgroup heard, for hotspot
users.

The comparison used OpenGD77's public user guide only
([OpenGD77_User_Guide.md](https://github.com/open-ham/OpenGD77/blob/main/docs/OpenGD77_User_Guide.md)). Its code
stays out ([AGENTS.md](../../../AGENTS.md) rule 1: its license forbids commercial use). The section names below are
the guide's.

### What Crucible has now

Most of the request exists, under other names ([dmr-voice.md](../../spec/dmr-voice.md) 1 and 2):

| Need | Crucible now | Where |
|---|---|---|
| The channel's talkgroups as a list | Settings > Keys, Up/Down on Home: **Talk target**. Up/Down step the channel's own talkgroup, then each contact of its RX group list. Each one is a talk target for now; a toast names it; Back on Home goes back to the channel's talkgroup | `ui_talk_step` (core/ui/ui_app.c), `updown_home` 2 |
| Hear the list's talkgroups | Group calls to the talk target, all call, the RX group list, the reply target, or everything with digital monitor | dmr-voice.md 1 |
| Talk back to a call | The reply window: after a call, PTT sends to the call's talkgroup (or caller) for the hang time or Settings > Talk & listen > Reply time. Home shows an inverted reply icon, the talkgroup in the warn color and the seconds left | dmr-voice.md 2 item 1, `draw_talk_dmr` |
| Take the last talkgroup heard | The **Call back** key action: the last call heard becomes the talk target for now (its talkgroup, or its caller for a private call) | `call_back_key` |
| Pick or type a talkgroup | The talk target picker (Talk target key, long Context) | `SCR_PICKER` |
| A talk target chosen for now is visible | Only the hint line ("Back: channel's talkgroup"). The talk line looks the same as the channel's own talkgroup | ui_screens.c |

### The gaps

1. **Stepping takes Up/Down.** With Talk target set, Up/Down no longer change the channel. No key action or knob job
   steps talkgroups on its own. OpenGD77 uses Left/Right, which most Crucible radios do not have.
2. **No mismatch mark.** During a call on another talkgroup (an RX group list talkgroup, or any talkgroup with digital
   monitor), the talk line still shows the talk target in the normal colors. The user cannot see that PTT after the
   reply window would go somewhere else. With Reply time 0, there is no reply window, so nothing on Home says it.
3. **Call back is one way.** A second press does nothing new. A hotspot user who follows a talkgroup for a while must
   press Back to go back.
4. **A talk target chosen for now looks like the channel's own.** Only the hint line says that it is not.

### OpenGD77 compared with Crucible, in general

The owner asked for the gaps in general too. The rows marked "check" need a closer look before they become cards.

| OpenGD77 (user guide section) | Crucible | Gap |
|---|---|---|
| Talkgroup selection from the Rx Group list | Up/Down set to Talk target | Gap 1 |
| TalkGroup displayed in inverse video; Function sets TX TG = RX TG | Reply window, Call back | Gaps 2, 3 |
| Manual TalkGroup number entry, Digital Contact selection | Talk target picker: typed ID, contacts | None |
| Last Heard (32 stations) | The Recent list | None |
| Private calls: accept, Function + Red returns | Reply window to the caller, Back ends it | None |
| Changing Timeslot (Star), Color Code | Quick settings, temporary | None |
| Filter: None / TG / Ct / RxG; CC and TS filters | Digital monitor (any talkgroup and color code) | Check: a timeslot filter off (both slots) |
| Monitor mode (hold Function: all filters open, FM fallback) | Monitor key, digital monitor | Check: a hold that opens every filter for the press only |
| Channel scanning: nuisance delete, Hold / Pause / Stop | Scan skip, 5 s scan delay | Check: a scan mode setting (stop on a signal) |
| Tone Scan (VFO) | None found | Small gap, FM |
| QuickKeys (a number key opens a menu item or setting) | Key actions on side keys, Quick menu | Check: number keys on Home |
| Voice prompts (keys, menus, channel and talkgroup names) | None | Large gap: accessibility; needs voice data in flash |
| Talker Alias display, order Contact / DB / TA | Talker alias, DMR ID database | None |
| Channel Details editing on the radio | Channel edit | None |
| Eco level | Battery saving (u30) | Planned |
| Hotspot mode | Off in Crucible (flash) | By choice |
| Satellite, Dual Watch | Satellite tracking, dual watch | None |

## Decision

DMR first. The parts below change the UI only. They use the existing talk target requests
(`radio_req_dmr_target`, `radio_req_dmr_contact`, `radio_req_dmr_target_clear`), so the radio core does not change.

### D1. The channel's talkgroup list, on any key or knob

- The list stays what `ui_talk_step` makes now: the channel's own talkgroup first, then each contact of the RX group
  list, without duplicates. Private contacts in the list are included, as now.
- Two new key actions: **Next talkgroup** and **Previous talkgroup**. Each one steps the list and wraps. They are in
  Settings > Keys and in the Codeplug Editor's key mapping, on every radio.
- The Home knob job (u74: Channel, Volume, Zone) gets a fourth value: **Talkgroup**, on radios with a knob.
- Up/Down set to Talk target stays as it is.
- A channel with no RX group list (or with only its own talkgroup) has no list: the toast says "No talkgroup list".
- In the DMR VFO the list is empty (the VFO has no RX group list). The keys show the same toast.

### D2. Home marks a talkgroup chosen for now

- When the talk target is not the channel's own (`dmr.target_manual`), the talk line's arrow is drawn inverted, as the
  reply icon is. The name stays in the normal color. This shows on a monochrome display too.
- The hint line stays: "Back: channel's talkgroup".

### D3. The call screen marks a call that PTT does not answer

During a DMR call the call screen takes over, so Home's talk line is not drawn (changed 2026-12-03, found while u78
was written; the first draft is in Options considered).

- While a group call plays that is not an all call and whose talkgroup is not the talk target, the call screen draws
  its own talkgroup line ("TG 3100 …") **inverted** (the text in the background color on the foreground color). This
  works on a monochrome display and on 128x64, and costs no row, as in OpenGD77.
- Calls heard with digital monitor are included (D7, 2).
- The hint line says what PTT does:
  - "Call back: this TG" when a key is mapped to Call back.
  - "PTT: <talk target>" with Reply time 0.
- A private call to us and an all call are not inverted: the reply window covers them.
- After the call, Home's talk line works as now:
  - With a reply window (Reply time above 0), PTT sends to the call's talkgroup: the reply icon and the warn color
    show it.
  - With Reply time 0, the talk line is normal: PTT sends to the talk target.
- During the inverted call, the **Call back** key takes the call's talkgroup at once (D4), as OpenGD77's Function key
  does.

### D4. Call back toggles

- First press: the last call heard becomes the talk target for now, as now. During a call, the call now playing.
- A press when the talk target already is that call's talkgroup (or caller): back to the channel's own talkgroup, as
  Back on Home does. The toast says "Default: TG 51 …", as the talkgroup steps do.
- The action keeps its name in Settings > Keys. Its help text says "Press again to go back".
- A hotspot user maps it to a side key: one press follows the last talkgroup heard; the next press goes back.

### D5. The other digital modes

Not in this record. Each mode has its own idea of a talk target: NXDN group IDs (a temporary talk target exists,
`nxdn_talk_temporary`), P25 talkgroups, M17 destinations, YSF DG-ID and rooms. A later record applies D1 to D4 to
each mode, with the same key actions, once DMR has had a release.

### D6. What does not change

- A talkgroup chosen for now lasts until the channel changes or Back on Home, as now (D7, 1). Hold OK saves it to the channel,
  as now.
- No new setting. The new key actions and the knob job use the existing settings fields.
- No radio is named in core. Every radio with DMR gets D1 to D4.

### D7. The owner's answers (2026-12-03)

The owner took every recommended answer ("all recommended for the adrs").

| Question | Decided |
|---|---|
| 1. Keep the talkgroup chosen on each channel after a channel change, until power off? | No, not in the first step. A talkgroup chosen for now ends with a channel change (D6) |
| 2. D3 with digital monitor on: invert for every call not on the talk target? | Yes. Every call not on the talk target is marked inverted (on the call screen, D3), on a busy hotspot too |
| 3. Which "check" rows of the general table become cards? | Voice prompts get their own record (ADR 011: flash and data cost). The other "check" rows become small cards after a check |

## Options considered

| Option | Why not |
|---|---|
| Keep the talkgroup chosen on each channel after a channel change (in RAM until power off) | Useful on a repeater channel that the user visits often. It needs a table of 1 talk target per channel in RAM and rules for a codeplug change. Decided: not in the first step (D7, 1) |
| A separate talkgroup list per channel (not the RX group list) | Codeplugs already use the RX group list for this. A second list needs the Codeplug Editor, the CPS import and the storage, for little gain |
| D3 as first drafted: Home's talk line shows the talk target inverted during the call | Home's talk line is not drawn during a DMR call: the call screen takes over. Showing it there needs an extra row, which a 128x64 display does not have |
| Invert the whole talk line for D2 (a talkgroup chosen for now) | An inverted line would then mean two things: D3 inverts the call screen's talkgroup line. The arrow alone keeps them apart |
| Hear only the selected talkgroup (OpenGD77's TG filter) | The RX group list is what the repeater carries; the user wants to hear it. Digital monitor already covers the other way |
| Use Left/Right, as OpenGD77 does | Most Crucible radios have no Left/Right on Home. Key actions and the knob reach every radio |

## Consequences

- Flash: a few hundred bytes of UI code and 4 to 6 strings. No `CONFIG_` switch (AGENTS.md rule 5 asks for one only
  for real code size); the code stays under `CONFIG_DMR`.
- Translations: the new strings in every catalog.
- Tests: `uiFlowTest` flows for D1 (keys and knob, wrap, no list, VFO), D2 (the arrow), D3 (a call on an RX group
  list talkgroup with Reply time 0 and 10 s, digital monitor), D4 (press, press again, during a call). The UI gallery
  gets the new Home state (D2) and call screen state (D3).
- Docs: [dmr-voice.md](../../spec/dmr-voice.md) 2, [ui.md](../../spec/ui.md) (key actions, Home), the user guide's
  DMR page and the STE pages.
- The owner checks on a radio at the end: a repeater channel with an RX group list, and a hotspot.

## Status of the work

| Part | State |
|---|---|
| This record | Accepted 2026-12-03, with the recommended answers (D7) |
| D1 to D4 | Not started. Regula card u78, 0.9.0 |
| D5 | A later record |
