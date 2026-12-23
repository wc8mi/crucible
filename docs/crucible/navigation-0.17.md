<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Navigation, digital monitoring, reply to last and Talkgroup Lists: design for 0.17

| | |
|---|---|
| Status | Design study. Dave decided the seven questions on 2026-12-23 (section 12). One point is open: the DB25-D PRO's keys (section 3.4). Nothing is built, and no firmware, codeplug, web or test code is changed. |
| Date | 2026-12-23, second revision |
| Baseline | `releases/0.17` = `releases/0.16` at `f0346ba1a`. RadioFoundry `main` at `c23c3b197`. [PR #604](https://github.com/wc8mi/crucible/pull/604) (Last heard) at `0a03ac216`, still under review |
| Guide | OpenGD77 User Guide, 114 pages. Page numbers here are PDF pages |

**How to read the claims.** *Verified* means read in the code, in the guide, or seen in the UI simulator. *Inferred*
means reasoned and not checked. *Estimate* means a size that no build has measured. Section 11 lists what is not
verified.

## Summary for Dave

**Most of the parts are there already, under other names.** Crucible can step through a channel's talkgroups, call back
the last talkgroup, open the digital monitor and show another talkgroup in inverse colors. But these are DMR only, or
have no key by default, or come as one switch that opens everything. The work in 0.17 is mainly to separate them, give
them good places and make one set of rules for all modes.

**What you would notice:**

1. **Zones and Channels move to the top of the main menu.** On the MD-9600, Zones goes from 5 presses to 2. The Quick
   Menu keeps every number. The long *Talk & Listen* list in Settings becomes nine short pages.
2. **A Listen page (Quick Menu, 6)** has separate choices for talkgroup, timeslot and color code: match, or hear all.
   The Monitor key still opens all of them at once. Our radio chips receive any color code directly, so there is
   no slow scan as on OpenGD77.
3. **Inverse color means one thing: "received, and not what your PTT uses".** The talkgroup, timeslot and color code
   each change on their own.
4. **One press of the side key SK2 replies to the last call.** It takes the talkgroup, timeslot and color code, during
   the call or after it, and keeps them until you change channel. Hearing a call does nothing alone. On the MD-9600
   the key is **D on the microphone**.
5. **Hold the same key for a list of shortcuts** that you choose, such as Satellite. The list stays open after you let
   go, and then you press a number. You never have to hold one key and press another, so one hand is enough in a vehicle.
6. **RX Groups become Talkgroup Lists.** P1 and P2 step through the channel's list. The list also opens from the Quick
   Menu, with typing a number at the end. Codeplugs and files do not change.
7. **One rule for changes on a channel.** Power, squelch, talkgroup, timeslot and the rest are for now, have a dot, and
   go away when you leave the channel. Only holding OK saves them.
8. **A talkgroup can bring its own timeslot.** This works today, but nothing shows it. It gets a small arrow: `→TS2`.

**What you should know:**

- **Automatic reply goes off by default.** Today PTT answers the last call for about 10 seconds without being asked.
  That is the opposite of your rule (decision 1).
- **SK2 changes its job on the handhelds.** It is the A/B key today. A/B moves to holding Back on Home. On the MD-9600
  only D on the microphone changes. Orange stays Power (decision 2).
- **The DB25-D PRO still needs your answer.** I propose to hold 0 on the microphone for Reply and to hold P5 for the
  shortcut list. TONE, P6 and P7 are not touched (section 3.4).
- **The DM-1701 and MD-UV380 have almost no room left.** After Last heard, this work is expected to need 0.6 to 12 KB
  more than they have. The GPS sky plot goes first and Signaling tones second, only in an image that does not fit
  (decision 6). No digital mode and not Satellite.
- **It depends on Last heard (PR #604).** Reply to last uses the same internal record. Build it after #604's Stage 2.
  Section 5.6 lists eight points where the two designs disagree or must agree on words.

![The main menu and Quick Menu, today and proposed, 160x128](navigation-0.17/sheets/menus-160x128.png)

![A received call with the talkgroup, timeslot and color code inverted separately and together](navigation-0.17/sheets/call-240x320i10x5.png)

**About the images.** `TODAY` images are the real output of the repository's UI simulator, the code that runs on the
radio. `PROPOSED` images are **drawn, not firmware output**. They use the firmware's own fonts, colors, list and grid
code, over the simulator's screens. New menu entries borrow existing icons. Each screen is also stored at its real pixel
size in the folder of its display class (section 8).

## 1. Side by side: OpenGD77, Crucible, RadioFoundry

| Subject | OpenGD77 (guide page) | Crucible today | RadioFoundry |
|---|---|---|---|
| Main menu | Green key. Zone, RSSI, Radio Info, Contacts, Last Heard, Firmware Info, Options, Channel Details, Satellite, GPS (51-56) | OK. Contacts, Messages, Recent, Zones, Channels, Tools, Settings, APRS heard, View (`core/ui/ui_menus.c:229`) | Contacts, Messages, Recent, Zones, Channels, Tools, Settings. No APRS heard and no View |
| Quick Menu | Orange key. A list: copy, filters, CC scan, TS filter, talkaround (20-24) | `*`. Nine tiles with fixed numbers (`core/ui/ui_screens.c:6760`, [ADR 009](adr/009-quick-menu-and-identity.md)) | Tiles, without P25, NXDN and M17 monitor |
| Shortcuts | QuickKeys: SK2 + number in a menu assigns it, SK2 + number on the channel screen runs it (50) | Number keys on Home can be shortcuts in place of Search (`core/ui/ui_app.c:1712`). No side key + number | None found |
| Match talkgroup | Filter: None, TG, Contact, TG List (20) | Digital monitor opens talkgroup, timeslot and color code together (`core/radio/radio_sm.c:3249`) | The same, DMR |
| Match timeslot | Listens on one, and tries the other after about 2.5 s (21) | Both timeslots received all the time. The first call keeps the audio (`core/dmr/call/dmr_call.c:2450`) | The same |
| Any color code | A slow software scan that can miss calls. "should NOT be used for normal operation" (21) | The chip receives any color code (section 4.2) | The same |
| Mismatch display | The received talkgroup in a full-width inverse bar (27). TS and CC inverse in the header mean *filter off* (16) | Talkgroup inverted (`core/ui/ui_screens.c:3007`). TS and CC never | Not inverted |
| Reply to last | SK2 while the bar shows sets the TX talkgroup (27). Also the timeslot with the DMR filter off (17) | Call back key: DMR talkgroup only, no key by default (`core/ui/ui_app.c:3301`) | Call back key |
| Automatic reply | None | Reply window: PTT answers the last call for the channel's hang time or 10 s, 0 to 30 s by setting (`core/dmr/call/dmr_call.c:396`) | The same |
| Private call | Asks "accept call?" with Yes and No (97-98) | The reply window answers it without asking | The same |
| Talkgroup list | A TG List on the channel. Left/Right steps it. Used for RX and TX (26, 108-109) | RX group list on the channel. Step keys exist and have no key by default (`core/ui/ui_app.c:1436`, [ADR 010](adr/010-dmr-talkgroup-list.md)) | The list, no step keys |
| Manual entry | `#` opens "TG entry", `##` a private call, `###` contacts (27-28) | Hold `#`: a picker, with "Type a number..." at its end | The same |
| Temporary mark | A box around the talkgroup (27) | A dot on power, squelch, TS and CC. An inverted arrow on a talkgroup | The dot |
| Timeslot per talkgroup | A contact can carry a timeslot (108) | The same, and it works (`core/radio/radio_sm.c:3221`). Nothing on screen says so | The same |
| Temporary changes | Kept until the channel changes, SK2+Green saves (85) | Almost the same. Section 5.1 lists the differences | The same |

OpenGD77's license does not allow use of its code here, so only the published guide was read. What is reused from
RadioFoundry is already in this tree under its MIT headers, so no new attribution is needed.

The guide's menu map (48) says it is from firmware of December 2019. Its screens and menus can be out of date.

## 2. Menus: before and after

**Usage ranking is judgment.** There is no usage data. The ranking used: change channel or zone, see who was heard, reply,
change talkgroup, change power, listen wider, start a scan, then all the rest.

### 2.1 Main menu

| Key | Today | Proposed | Change |
|---|---|---|---|
| 1 | Contacts | **Zones** | Swap with 4 |
| 2 | Messages | **Channels** | Swap with 5 |
| 3 | Recent | **Last heard** (#604) | Same place, better list |
| 4 | Zones | Contacts | Swap with 1 |
| 5 | Channels | Messages | Swap with 2 |
| 6 | Tools | Tools | |
| 7 | Settings | Settings | |
| 8 | APRS heard | **Talkgroups** | APRS heard stays in Tools > APRS, where it also is today |
| 9 | View | View | |

- Two swaps and one replacement. Four of nine numbers do not move, and 8 becomes the same number as in the Quick Menu.
- The reason is the mobile radios: a list of five rows and a knob. What is at the top costs least there.
- Recent also lists outgoing calls, so it stays. It goes to Tools > More > 8, where View is listed a second time today.
  Holding `#` away from Home still opens it.
- **It breaks two agreed rules**: #604 adds its row at the end "so that no digit shortcut moves", and ADR 009 has fixed
  numbers. Dave accepted this (decision 3). ADR 009 gets a revision in the same pull request.

| Display | Sheet |
|---|---|
| 240×320 (DM-32UV, DM-36) | [menus](navigation-0.17/sheets/menus-240x320i10x5.png) |
| 160×128 (MD-UV380, DB25-D PRO) | [menus](navigation-0.17/sheets/menus-160x128.png) |
| 160×120 (DM-1701) | [menus](navigation-0.17/sheets/menus-160x120i5.png) |
| 128×64 mono (MD-9600) | below |

![Main menu and Quick Menu on the MD-9600](navigation-0.17/sheets/menus-128x64.png)

### 2.2 Quick Menu

No number moves. Two tiles change, and one is renamed.

| Tile | Today, digital channel | Proposed | FM channel, proposed |
|---|---|---|---|
| 1 | Power | Power | Power |
| 2 | Timeslot (DMR) or squelch | The same | Squelch |
| 3 | CC, NAC, rate, CAN or rooms | The same | Tone |
| 4 | Copy to VFO | The same | The same |
| 5 | TX freq: dimmed "Off", does nothing on a channel | **Reply**: the last talkgroup heard. OK sets it for now | **Talkaround**: repeater or direct |
| 6 | DMon: opens everything | **Listen**: opens the Listen page | Monitor, as today |
| 7 | Dual watch | The same | The same |
| 8 | Talk to | **Talkgroup**: the channel's list | Width |
| 9 | Brightness | The same | The same |
| 0 | All settings | The same | The same |

- In the VFO, tile 5 stays TX freq. Reply is then on the key only.
- YSF: tile 6 stays Voice mode. Tile 8 (DG-ID) gets a Listen row, because the DG-ID is its only filter.
- On stored P25, NXDN and M17 channels some tiles are dimmed today. They become usable through #604's override record.

### 2.3 Settings

The nine numbers of the first page do not change, because they are in good order and users know them. Only *Talk & Listen*
changes. Today it is one list of up to about 45 rows, in the order they were added (`core/ui/ui_menus.c:9168`).

| Key | New page | Rows that go there |
|---|---|---|
| 1 | Listen to | Talkgroup, Timeslot, Color code (the defaults; replaces Monitor by default), Show talker alias |
| 2 | Reply & TX | Automatic reply (today Reply window), TX timeout, Default TX power |
| 3 | Scan & dual | Scan resume, delay, hold; Dual watch talk back, delay |
| 4 | Mic | Mic gain, test, AGC, noise reduction, input |
| 5 | RX audio | Digital AGC RX, one RX AGC row per mode, P25 RX smooth |
| 6 | TX audio | Digital AGC TX, one TX level row per mode |
| 7 | FM & VFO | Default squelch, Pass squelch, VFO step, FM broadcast step, MDC-1200 |
| 8 | Digital modes | M17, YSF, NXDN, P25 pages, P25 contact lookup |
| 9 | Repeater | SFR receive, SFR CW ID |

A page with nothing in it on a radio is dimmed and keeps its number. Settings > Keys gets one new row, *Shortcuts*.
Settings search finds every row by the same words as today.

![Settings and Talk & Listen, today and proposed](navigation-0.17/sheets/settings-160x128.png)

Other sizes: [240×320](navigation-0.17/sheets/settings-240x320i10x5.png),
[160×120](navigation-0.17/sheets/settings-160x120i5.png), [128×64](navigation-0.17/sheets/settings-128x64.png).

### 2.4 Presses for common tasks

"Today" is from the simulator and the key tables. "After" is counted on the design. *Keypad* is a color handheld. *Knob*
is the MD-9600 front panel alone, where each step of the knob and each click counts as a press. The MD-9600 with its
keypad microphone is in the second table.

| Task | Keypad today | Keypad after | Knob today | Knob after |
|---|---|---|---|---|
| Open Zones | 2 | 2 | 5 | **2** |
| Open Channels | 2 | 2 | 6 | **3** |
| Open the list of calls heard | 2 | 2 | 4 | 4 |
| Reply to the last talkgroup | No key by default | **1** | No key by default | 6 (Quick Menu 5), or 1 on a front key that you assign |
| Next talkgroup in the list | No key by default | **1** | 3 (P4, one step, OK) | 3 |
| Open the talkgroup list | 1 (hold `#`) | 1 | 1 (P4) | 1 |
| Hear every talkgroup, same TS and CC | Not possible | 3 | Not possible | 8 |
| Open the monitor fully | 1 (SK1) | 1 | 1 (P3) | 1 |
| The same from the Quick Menu | 2 | **3** (worse) | 7 | **11** (worse) |
| Open Satellite | 3 | **2** with a shortcut (hold SK2, number) | 13 | 13 |
| Reach Digital AGC RX | 3, then about 20 rows down | **4** | 11, then about 20 rows | **16** |
| Reach Mic gain | 3, then 4 or 5 rows down | **4** | 11, then 4 or 5 rows | 15 |
| Open Contacts | 2 | 2 | 2 | **5** (worse) |
| Open Messages | 2 | 2 | 3 | **6** (worse) |
| Dual watch on or off | 1 (hold SK2) | **2** (worse) | 1 (hold P4) | 1 |
| Switch A/B | 1 (SK2) | 1 (hold Back) | No front key by default | **1** (hold Back) |
| Power, MD-9600 | | | 1 (Orange) | 1 |

| MD-9600, on the microphone with one hand | Today | After |
|---|---|---|
| Reply to the last talkgroup | No key by default | **1** (D) |
| Run a shortcut, such as Satellite | Only when the number keys are set to shortcuts | **2** (hold D, number) |
| Next talkgroup in the list | No key by default | **1** (A or B) |
| Open the talkgroup list | 1 (D, or hold `#`) | 1 (hold `#`) |
| Open the monitor fully | 1 (C) | 1 |

## 3. Keys

### 3.1 Assignments

| Radio | Key | Today | Proposed press | Proposed hold |
|---|---|---|---|---|
| DM-1701 | SK1 | Monitor | The same | The same |
| | SK2 | A/B, hold Dual watch | **Reply to last** | **Shortcuts** |
| | SK3 | Power | The same | The same |
| | P1, P2 | Previous, next zone (press and hold) | **Previous, next talkgroup** | Previous, next zone |
| MD-UV380 | SK1 | Monitor | The same | The same |
| | SK2 | A/B, hold Dual watch | **Reply to last** | **Shortcuts** |
| | Up, Down on Home | Channel, as the knob | **Next, previous talkgroup** | Scan, as today |
| DM-32UV, DM-36 | SK1 | Monitor | The same | The same |
| | SK2 | A/B, hold Dual watch | **Reply to last** | **Shortcuts** |
| | P1, P2 | Left, Right; hold for zones | **Previous, next talkgroup** on Home | Previous, next zone |
| MD-9600 | P1 to P4 | Quick, Context, Monitor, Talk target (hold Dual watch) | The same | The same |
| | Orange | Power | The same | The same |
| | Mic A, B | Previous, next zone | **Previous, next talkgroup** | Previous, next zone |
| | Mic C | Monitor | The same | The same |
| | Mic D | Talk target (press and hold) | **Reply to last** | **Shortcuts** (section 3.3) |
| DB25-D PRO | P1 to P3, VOL | Quick, Context, Monitor, knob job | The same | The same |
| | TONE | A/B, hold Dual watch | The same | The same |
| | Mic P6 | Quick | **Repeater reverse** (Dave) | Quick stays on hold `*` and on P1 |
| | Mic P7 | Context | **Talkaround** (Dave) | Context stays on hold `#` and on P2 |
| | Mic 0 on Home | Search; hold only says that speed dial is empty | The same | **Reply to last** *(proposed, section 3.4)* |
| | Mic P5 (Back) on Home | Undo one thing; hold does nothing | The same | **Shortcuts** *(proposed, section 3.4)* |
| The handhelds and the MD-9600 | Back on Home | Undo one thing; hold does nothing | The same | **A/B** (VFO or channel, or the other dual watch side) |
| AT-D578UV | All | | No change | No change |

Sources: `boards/dm1701/board.c:111`, `boards/mduv380/board.c:139`, `boards/dm32/board_keys.h:17`,
`boards/md9600/board.c:50`, `boards/db25d/board.c:46`.

- SK2 is OpenGD77's own key for this (27), and SK2 + number is its shortcut key (45, 50). Holding Back for A/B is like
  its Red key, which switches between VFO and channel (16).
- The next and previous talkgroup keys do on YSF what the DG-ID keys do today (functions 37 and 38). On FM they show
  `No talkgroups on FM` (quick win 2 gives them squelch).
- **No job on any radio needs two keys at the same time.** The mobiles' microphones report one key at a time, and a
  driver has one hand. SK2 and a number together also works on the handhelds, as an extra.
- P6 and P7 as Repeater reverse and Talkaround are Dave's decision, but the code at the baseline does not have it: there
  they are Quick and Context (`boards/db25d/board.c:46`). I found no branch, pull request or board entry that builds it.
  The change needs an owner. The two functions exist already.

### 3.2 What existing users must relearn

| Change | Who feels it | Softened by |
|---|---|---|
| SK2 is no longer A/B | Handheld users with VFO or dual watch habits | `A/B: hold Back` shows the first three times after the update that SK2 is pressed with dual watch or the VFO on |
| Holding SK2 is no longer Dual watch | Handheld users of dual watch | Quick Menu 7, and shortcut 7 by default |
| P1, P2 press is a talkgroup, not a zone | DM-1701 users most | Holding them is the zone, as today |
| MD-UV380 Up/Down on Home is a talkgroup | | The channel knob has the channel. Settings > Keys > Up/Down on Home sets it back |
| Mic D does not open the talkgroup list | MD-9600 | P4 and hold `#` on the microphone open it, as today. Also Quick Menu 8 and main menu 8 |
| Mic A, B press is a talkgroup, not a zone | MD-9600 | Holding them is the zone, as today |
| Main menu 1, 2, 4, 5, 8 | Users who type digits | The labels show it |
| PTT does not answer by itself | Everyone on DMR | The hint line names the key: `SK2 Reply TG 91`, or `Mic D Reply TG 91` |

**Default keys are not stored in the radio** (`core/input/keyassign.c:135`), so a new default changes the key for each
user who never assigned it. A key that the user did assign does not change. Both facts go in the release notes.

### 3.3 The MD-9600 microphone

**Decided (Dave, 2026-12-23).** Reaching for the front panel and holding Orange while pressing something else is hard in a
vehicle, so both jobs are on the microphone, one key at a time.

| Do this | Result |
|---|---|
| Press D | Reply to last |
| Hold D until the beep | The shortcut list opens, and stays open when D is released |
| Then press 0 to 9 | The shortcut runs and the list closes |
| Or use Up, Down and the A/B key | Moves in the list and selects, still on the microphone |
| Press D again, press Back on the front, or wait 5 s | The list closes and nothing runs |

**Checked in the code: it works.** The right column has what must be built in.

| Subject | Finding | What the design does |
|---|---|---|
| Hold time | A hold counts from 0.6 s, not a full second. Users can set 0.4 to 1.2 s in Settings (`core/input/input.h:11`) | Uses the normal long press |
| Press and hold on one key | The input engine sends a press on release, or one hold, never both | A hold never also replies |
| Jobs lost | D has the same job on press and hold today, Talk target (`boards/md9600/board.c:50`). No other hold is lost | P4 and hold `#` still open the list on DMR |
| Back | **The microphone has no Back key.** Back is only the red key on the front | **D again closes the list.** In the list, D never replies |
| A slow number press | A number held longer than the long-press time sends only a hold, no press | The list accepts both |
| DTMF | On FM with PTT down, the input task keeps D for the DTMF tone and nothing else sees it (`core/input/input_task.c`) | No change |
| PTT with D down, other cases | PTT is a separate input, so it works. But in the digital modes, or when D goes down just before PTT, D's press or hold still reaches the screen code, also while transmitting | **A Reply or Shortcuts key that is down at any moment together with PTT does nothing.** The input task drops it, as it does for DTMF |
| PTT with the list open | | The list closes, and PTT sends to the target in use |
| Keys locked | D is blocked, as the other keys | No change |
| A microphone without a number pad | It has no D, and the radio cannot tell: the inputs look the same as with no key pressed | Quick Menu 5 has Reply. *Reply to last* and *Shortcuts* can be assigned to a front key in Settings > Keys, for example Orange's hold. The list then works with the knob and OK |
| Two microphone keys at once | The keys share two analog inputs. What the radio reads for two keys is not known. It could be a third key | The list stays open, so D can be released before the number. Nothing needs two keys. Bench check in stage 6 |

A user who assigned Mic D keeps that function, and Reply is then in Quick Menu 5 only.

### 3.4 The DB25-D PRO microphone

**Proposed, awaiting Dave.** P6 is Repeater reverse and P7 is Talkaround by Dave's decision, so neither can also be Reply
on a press. No other microphone key is free for both a press and a hold. Two free holds do the work:

| Do this on the microphone | Result | If you let go too early |
|---|---|---|
| Hold 0 on Home or during a call | Reply to last | Search opens with a 0. Back closes it |
| Hold P5 (Back) on Home | The shortcut list opens and stays open. Then press a number, or use `*`, `#` and P4. P5 closes it | Back: undoes one thing. With a reply set, that is the reply, and PTT goes to the channel's own talkgroup |
| Hold `*`, then 5 | Reply, from the Quick Menu. Works with no new key | |

TONE keeps A/B and Dual watch, so there is nothing to relearn. A/B is not on held Back on this radio, because TONE has it.

**The choices compared**

| Choice | For | Against |
|---|---|---|
| **Hold 0 for Reply, hold P5 for the list** (recommended) | One hand, one key at a time. Letting go early never moves PTT to another frequency | Two keys in place of one. Not the same as on the MD-9600 |
| Hold P7 for Reply, hold P6 for the list | Next to each other, easy to find by touch | **Letting go early switches Talkaround or Reverse on, so the next PTT is on another frequency.** The screen shows it, but a driver may not look |
| TONE: press Reply, hold list | One key, as on the MD-9600 | On the front panel, not the microphone. A/B and Dual watch must move |
| Hold a number on Home to run that shortcut directly, hold 0 for Reply | One step in place of two. The radio can already give each number a hold job (`core/ui/ui_app.c:1840`) | The list is not shown, so the user must remember it. It uses the hold jobs that some users have set |

**Checked in the code**

- By default, holding a number on Home only says that its speed dial is empty (`core/ui/ui_app.c:1851`). When *Number
  keys* is set to shortcuts, holding 0 opens the list of the hold jobs (`core/ui/ui_app.c:1845`). Reply would take its
  place, and that list stays in Settings > Keys. In the VFO, holding 0 types a 0 today. Reply would take it only when no
  frequency is being typed.
- A user who assigned P5's hold keeps that job. The new job applies on Home only. In menus, P5 stays Back.
- PTT is a separate contact. On FM with PTT down, the number keys, P6 and P7 are DTMF. The PTT rule of section 3.3 applies.
- **When a computer talks to the radio over the programming cable, microphone keys stop for 1 s.** They share one
  serial line (`drivers/input/serialmic/serialmic.h:9`). A key held at that moment is released early. This is another
  reason to keep Reply and the list off P6 and P7.
- With P6 and P7 moved, held `*` and held `#` are the only Quick and Context keys on the microphone. They work today.
- Repeater reverse works on FM only, and Talkaround on FM and DMR (`core/radio/radio_sm.c:714`). On other channels P6 and
  P7 say `Repeater operation unavailable`.

## 4. Digital monitoring

### 4.1 The Listen page

| Row | Match | Open |
|---|---|---|
| 1 Talkgroup | The talkgroup PTT uses, the talkgroups in the channel's Talkgroup List, and all call | All |
| 2 Timeslot | The timeslot PTT uses | Both |
| 3 Color code | The color code PTT uses | Any |
| 4 Open all three | | Sets the three rows, as the digital monitor today |

- OK changes a row for now: until the channel changes, or Back on Home. Holding OK makes it the default.
- The rows are independent. For example, Talkgroup All with the other two on Match is "what else is on my timeslot?".
- **None of them ever changes what PTT sends.**
- After a reply is set (section 5), "PTT uses" is the reply's values, so the answer is heard.
- The Monitor key opens everything. A second press puts the three rows back to what they were, not all to Match. With
  the *Monitor (hold)* function (35), releasing the key does it.
- Defaults: DMR from Settings > Talk & Listen > Listen to. P25, NXDN and M17 from the channel's own squelch setting, as
  today, so a channel set to hear all talkgroups starts at All.
- Migration: *Monitor by default* On becomes All, Both and Any. Off becomes Match for each. The stored byte gets two
  more bits, and an old value reads correctly.
- When a row is open, the strip on Home shows `MON`, as the digital monitor does now.

### 4.2 What the hardware can do

| Radio | Chip | Any color code | Both timeslots |
|---|---|---|---|
| DM-1701, MD-UV380, MD-9600 | HR_C6000 | Yes, in the chip: register 0x41 bit 3 (`drivers/modem/hrc_common/hrc6000_dmr.c:422`, [spec](../spec/modem-hrc6000.md) 5.4) | Yes |
| DM-32UV, DM-36, DB25-D PRO | HR_C7000 | Yes, in the chip, which reports the color code heard (`drivers/modem/hrc7000/hrc7000_dmr.c:62`, [spec](../spec/modem-hrc7000.md)) | Yes |
| AT-D578UV | SCT | Yes ([spec](../spec/modem-sct.md)) | No new feature |

- So OpenGD77's warning does not apply. **Any color code misses nothing by scanning.** One limit is in the spec: joining
  a call in the middle on another color code can start with an unknown voice frame number.
- The stack already has three separate flags: `hear_all`, `any_cc`, `both_ts` (`core/dmr/call/dmr_call.h:89`). The radio
  core sets them together. Splitting them is a small change, not new receiver work.
- One radio plays one call at a time. With both timeslots open, a call on the other timeslot is not heard while the
  first one lasts ([dmr-voice.md](../spec/dmr-voice.md)).
- The timeslot is locked only through a repeater. In direct mode there is nothing to match, so the row is dimmed with
  `Direct: one slot`.

### 4.3 Each mode

| Mode | Talkgroup | Timeslot | Code | Listen page | Work needed |
|---|---|---|---|---|---|
| DMR | Yes | Yes | CC | All rows | Split the latch |
| P25 | Yes | None | NAC | Talkgroup, NAC, Open both | Split `monitored()` (`core/radio/radio_p25.c:412`), and match a list of groups in place of one |
| NXDN | Yes | None | RAN | Talkgroup, RAN, Open both | The same (`core/radio/radio_nxdn.c:216`) |
| M17 | A destination, never used as a filter ([spec](../spec/m17.md) 6.2) | None | CAN | CAN only | None, only the page |
| YSF | None | None | DG-ID | One row on the DG-ID page | New: YSF has no digital monitor today (`core/radio/radio.h:1026`) |
| FM | None | None | Tone | No page. Monitor opens the squelch | None |
| D-STAR, DMR Tier III, P25 trunking | | | | Off in Crucible | None |

An encrypted call stays silent with every row open, as today.

![The Listen page for DMR and NXDN](navigation-0.17/sheets/listen-160x128.png)

Other sizes: [240×320](navigation-0.17/sheets/listen-240x320i10x5.png),
[160×120](navigation-0.17/sheets/listen-160x120i5.png), [128×64](navigation-0.17/sheets/listen-128x64.png).

### 4.4 The inverse-color rule

> A received value is drawn inverse when it is different from the value that PTT would send **now**. No other value
> on Home or the call screen is drawn inverse.

| Item | Compared with | Not inverted when |
|---|---|---|
| Talkgroup | The talkgroup PTT uses, including one set for now or by Reply | All call. A private call to this radio |
| Timeslot | The timeslot PTT uses | Unknown (`rx_ts` 0), or direct mode |
| CC, NAC, RAN, CAN, DG-ID | The transmit code | Unknown. On a channel with separate receive and transmit codes, when the code heard is the channel's receive code |
| M17 destination | The destination PTT uses | |

- **A talkgroup of the Talkgroup List is inverted too** when it is not the one PTT uses. Hearing it is normal, but your
  PTT would go somewhere else, and that is what the color tells you.
- After Reply is pressed, the values agree, so the inverse goes away. That is the confirmation.
- The call screen gets a row that always says where PTT goes: `PTT TG 3100 TS1 CC1`. The 240×320 screens have room to
  name the key too: `SK2 replies to this call`. In this document, text on a screen that names SK2 names the radio's own
  key: `Mic D` on the MD-9600 and, if section 3.4 is accepted, `Hold 0` on the DB25-D PRO.

**How it is drawn.** The text changes places with the background: `gfx_text_bg(font, x, y, text, ui_col.bg, <the item's
own color>)`. This is how the talkgroup line is drawn today.

| Display or theme | Result |
|---|---|
| Dark, Light | The talkgroup in its cyan or teal, TS and CC in their purple |
| High contrast, Night, theme packs | These have one text color for all items, so all three become the same bar |
| Mono | A black box with light text |
| Theme highlight colors | Not used, so a pack cannot make a mismatch look like a selected row |

No new color is needed. The contrast is the same as for the normal text, because it is the same two colors.

**What must change to make inverse mean one thing.** Today a talkgroup set for now and the reply window are also shown
with an inverted arrow (`core/ui/ui_screens.c:2185`). They change to the dot of section 5.1. A selected row in a list is still a
filled bar. On mono that bar looks like inverse, but only in lists.

![The call screen on the MD-9600](navigation-0.17/sheets/call-128x64.png)

Other sizes: [160×128](navigation-0.17/sheets/call-160x128.png), [160×120](navigation-0.17/sheets/call-160x120i5.png),
Light theme: [240×320](navigation-0.17/sheets/light-240x320i10x5.png), [160×128](navigation-0.17/sheets/light-160x128.png),
[160×120](navigation-0.17/sheets/light-160x120i5.png). On the mono screen the caller's name is one size smaller than
today, to make room for the PTT row.

## 5. Changes for now, and reply to last

### 5.1 One rule for temporary changes

> A change made on a channel is for now. It is marked with a dot, it goes away when you leave the channel, and it is
> saved only when you hold OK.

It covers power, squelch, bandwidth, tones, timeslot, color code (or its equivalent), mode, talkgroup, reply to last and
the Listen rows. Brightness, volume and dual watch are not channel settings. The VFO is not a channel: it keeps its
changes, as today, and shows no dots.

**The marker** is a middle dot before the value, on Home, in the Quick Menu and in lists. The dot and the value are in
the theme's warning color. The channel's name also gets a dot when anything has changed. The dot is a shape, so it works in mono. It is never
inverse. The hint line reads `Hold OK save  Back undo`.

**What Back does on Home**, one step per press, as today (`core/ui/ui_app.c:1895`): stop a scan, then close the monitor,
then undo all changes for now, then leave dual watch.

**Where today is different** (all verified):

| Today | Proposed |
|---|---|
| A talkgroup for now has an inverted arrow, no dot, and the name has no dot | A dot on both |
| With only a talkgroup changed, holding OK says "Nothing to save" (`core/ui/ui_app.c:1257`) | It is saved, when the talkgroup is a contact. If not: `Save TG 3126 as a contact first` |
| The picker's own hold saves a talkgroup, a second way | Kept. It does the same thing |
| Saving squelch on a channel with no squelch of its own changes the **whole radio's** default (`core/ui/ui_svc_storage.c:2133`) | Saved in the channel. This needs the "own squelch" value written, which the codeplug has |
| Quick Menu dots are gold, Home's are amber | One color |
| P25, NXDN and M17 tiles on a channel that uses the radio default change that default at once | For now first, then hold OK |
| A timeslot chosen by hand stays when another talkgroup is picked | The last deliberate choice wins (section 5.2) |
| Talkaround and reverse are not saved | The same. They have a dot, and holding OK leaves them out |

![Temporary changes on Home](navigation-0.17/sheets/temporary-240x320i10x5.png)

Other sizes: [160×128](navigation-0.17/sheets/temporary-160x128.png),
[160×120](navigation-0.17/sheets/temporary-160x120i5.png), [128×64](navigation-0.17/sheets/temporary-128x64.png).

### 5.2 Which value wins

| Order | Talkgroup | Timeslot | Color code, NAC, RAN, CAN, DG-ID |
|---|---|---|---|
| 1 | Emergency | Emergency | Emergency |
| 2 | A row highlighted by hand in a list, for that call (#604, or the picker) | That row's | That row's |
| 3 | Reply to last, or a jump from Last heard | The one heard | The one heard (#604's split-code table) |
| 4 | Automatic reply, only when the user turned it on | The call's | The call's |
| 5 | Picked, typed or stepped for now | Chosen by hand after that pick | Chosen by hand |
| 6 | | The talkgroup's own | |
| 7 | The channel's | The channel's | The channel's |

Rows 3 and 5 never exist together, because each new choice ends the one before:

| You have | Then you | Result |
|---|---|---|
| TG 93 picked | Press Reply | Reply's talkgroup, timeslot and code. TG 93 is forgotten |
| Reply TG 91 TS2 CC7 | Pick TG 93 | The whole reply ends (#604 rule J6). TG 93, on its own or the channel's timeslot, the channel's CC |
| Reply TG 91 TS2 CC7 | Change the timeslot by hand | The whole reply ends, then the timeslot applies: the channel's TG and CC, the new TS. All of it is on screen |
| Timeslot 2 by hand | Pick TG 3125, which has TS1 of its own | TS1. The hand-set timeslot ends |
| Timeslot 2 by hand | Pick TG 93, which has none | **The channel's timeslot.** The hand-set timeslot ends |
| TG 3125 with its own TS2 | Change to TS1 by hand | TS1 with a dot |
| Any of these | Change power or squelch | Only that value changes |

### 5.3 The default timeslot of a talkgroup

- **Where it is stored:** in the contact, as today. Contact record byte 0x17, bits 0 and 1
  ([codeplug-port.md](../spec/codeplug-port.md)). The codeplug, the CPS, CSV (`Timeslot`) and qdmr
  (`timeSlotOverride`) already read and write it. **No format changes.** RadioFoundry and OpenGD77 use the same place.
- The same talkgroup on both timeslots is two contacts, each with its own timeslot, as today.
- **When it applies:** each time the talkgroup becomes the target on a channel: from the list, by the next and previous
  keys, from Contacts, or as the channel's own talkgroup. A typed number that matches one contact uses it too. With two
  contacts of that number, it uses the channel's timeslot.
- **Not** for Reply, which uses the timeslot heard. **Not** in the VFO, as today, where the timeslot is the VFO's own.
- **In the Quick Menu**, tile 2 shows `→TS2`. Changing it by hand gives `·TS1`.
- **The marker** is a small arrow, `→TS2`: "this came with the talkgroup". A dot means "you changed it". They are
  different, so the user can see why the channel is not on its own timeslot. Pickers show the timeslot on every row, with
  the arrow where it is the talkgroup's own.
- **Saving** a channel whose contact has a timeslot warns today that the contact's timeslot wins. That stays.
- **Other modes** have no timeslot. P25, NXDN, M17, YSF and FM show nothing and ignore the value. In direct DMR it
  applies as the transmit timeslot, as today.

### 5.4 Reply to last

**The rule.** Press the key during a call or after it. The talkgroup, timeslot and color code of the last call heard
on this channel become the target for now. Nothing transmits, and nothing is written to the codeplug. They stay until you
leave the channel.

| Mode | What is taken |
|---|---|
| DMR | Talkgroup, timeslot, color code |
| P25 | Talkgroup, NAC |
| NXDN | Talkgroup, RAN |
| YSF | DG-ID |
| M17 | Destination (`@ALL`, a `#` group, or the channel's stored destination), CAN |
| FM | Nothing: `Nothing to reply to on FM` |

**Which call.** The newest group call on this channel **that was played**. #604's store also has calls that were decoded
and not played. Reply does not use those, because the user did not hear them. All call, a private call between others and
an encrypted call that this channel cannot answer are never used.

| State | The key does | PTT then |
|---|---|---|
| Call in progress, all values match | `Already on TG 3100` | The channel's target |
| Call in progress, something differs | Sets the heard values. The inverse goes away | The heard values, when the channel is free to transmit |
| After the call, any time later | Sets the values. A message gives the age: `Reply TG 91, heard 5m ago` | The heard values |
| Reply is set, same call is still the newest | Goes back to the channel's own values | The channel's target |
| Reply is set, a newer call on another talkgroup | Sets the newer one | The newer one |
| Private call to this radio | `Q1ABC: OK to reply privately`. OK sets it for now | Before OK: the channel's target. After: the caller |
| Nothing heard on this channel | `Nothing heard on this channel` | The channel's target |
| The newest call was on another channel (after a scan, or the other dual watch side) | `TG 91 on Valley: OK to tune` | Before OK: the channel's target. After: #604's jump |
| While transmitting, or PTT goes down before the key is released | Nothing (section 3.3) | The target of a transmission never changes |
| Keys locked | Nothing | As today |

- *Automatic reply* off is a new default, for users who never set the reply window. A value that the user did set stays.
  The AnyTone radios have no Reply key, so they keep today's default.
- Leaving the channel ends it, by any path in #604 section 6. Coming back gives the channel's saved values. So does
  selecting the same channel again.
- Holding OK saves it to the channel by section 5.1.
- Spoken where voice prompts are built and a pack is loaded: "Reply", the talkgroup and the timeslot. A mismatch is not
  spoken, because it would cover the call.

![Reply ready after a call, and reply set](navigation-0.17/sheets/reply-160x120i5.png)

Other sizes: [240×320](navigation-0.17/sheets/reply-240x320i10x5.png),
[160×128](navigation-0.17/sheets/reply-160x128.png), [128×64](navigation-0.17/sheets/reply-128x64.png).

### 5.5 What PTT does in every state

**PTT sends to what the screen shows, or does not transmit.** All of today's transmit checks still run, and every refusal
has a message (`tx_check()`, `core/radio/radio_sm.c:2741`).

| State | PTT sends to |
|---|---|
| Idle, nothing changed | The channel's talkgroup, timeslot and code |
| Idle, a talkgroup picked, typed or stepped | That talkgroup, on the timeslot shown |
| During a call you did not answer | The channel's target, never the call's. The call screen says so: `PTT TG 3100 TS1 CC1`. Busy lockout still refuses where it is set |
| After a call, Reply not pressed | The channel's target. **Changed from today**, where it is the caller's talkgroup for about 10 s |
| After a call, *Automatic reply* turned on by the user | The call's talkgroup for the time set. Home shows it with a dot and the seconds left |
| Reply set | The heard values, until the channel changes |
| Talkgroup List open, nothing moved | The target in use. The list opens with that row selected |
| Talkgroup List open, another row selected | That row, for this one call, as today. The row shows its timeslot |
| Typing a number, not confirmed with OK | The target in use, not the digits |
| Last heard open | #604 section 3, unchanged |
| Listen page, menus | The target in use |
| Shortcut list open | The target in use. PTT closes the list |
| Reply or Shortcuts key held | The target in use. PTT cancels the key, and a number pressed after it does nothing |
| Listen rows open (monitor) | The target in use. What is heard never changes PTT |
| Quick Watch | The marked slot, by ADR 015. A reply set there belongs to that slot. It ends when the marker moves or Quick Watch ends |
| Dual watch | The selected side. A reply belongs to the side it was set on |
| Scan, stopped on a call | As today: talks on the channel where the scan stopped. Reply there stops the scan and stays on that channel |
| Scan, moving | As today: goes back to the start channel |
| Private call to you | The channel's target, until *OK to reply privately*. **Changed from today** |
| All call received | The channel's target. Reply does not use an all call |
| RX-only channel, transmit inhibited, no TX frequency, out of band | Refused, with today's message. Reply can be set, but PTT stays refused |
| Code heard cannot be answered (split codes) | Reply refuses at the key press with `Code differs`. PTT stays the channel's |
| The channel was edited or deleted under a reply | Refused, `Channel changed` (#604 identity check) |
| Emergency (off in Crucible releases) | Its own channel and target |

Pressing Reply and then PTT at once is safe only with #604's key order (Stage 1), which holds PTT until the keys before it are done.
This is one more reason to build after #604.

### 5.6 Where this meets PR #604

"Agree" means that both use the same rule. The others need a decision in one document or the other.

| No. | Subject | #604 | This design | Proposed answer |
|---|---|---|---|---|
| 1 | Automatic reply window | Stays. An override cancels it | Off by default | Off by default (decision 1). #604 needs no change |
| 2 | How long it lasts | Highlight: 30 s. Jump: until the channel changes | Until the channel changes | Agree: reply is as the jump, not as the highlight |
| 3 | Private calls | *Reply privately* is a deliberate action | OK after the key | Agree. Use the words "Reply privately" in both |
| 4 | Internal record | One record: none, highlight, slot, jump | Needs an owner "reply" | Add the owner in #604's Stage 2, or as the first step here |
| 5 | Question Q9: does the reply window open after a jump? | Proposed No | The same | Agree |
| 6 | Calls decoded but not played | Recorded (Q8) | Not used for Reply | Store one bit, "played", in the entry. Best added in Stage 1 |
| 7 | *Call back* ends an override | Listed as an ending action | Call back **becomes** Reply to last | Change that row of #604's table |
| 8 | Inverse text | The target line is inverse on mono | Inverse only for a mismatch | #604's line is in a list, not on Home. Show it in normal text there, with `PTT:` in front |
| 9 | Main menu | Last heard after the existing rows, no digit moves | Row 3, and rows move | Rows move (decision 3). Build #604 as written, and move the row in stage 7 |

## 6. Number-key shortcuts

| Rule | |
|---|---|
| Open the list | On Home, hold the Shortcuts key: SK2 on the handhelds, D on the MD-9600 microphone. After the long-press time the list opens. It stays open when the key is released |
| Run | Press 0 to 9, or select a row and press OK. A short and a long press of the number do the same |
| Close | Press the Shortcuts key again, Back, or PTT. It also closes 5 s after the last key |
| Faster, handhelds only | Hold SK2 and press the number at once, before the list opens |
| Assign from a menu | Select a menu entry and hold the Shortcuts key. The hint changes to `Satellite: press 0-9`. Release, and press a number: `9: Satellite? OK`. OK confirms, any other key cancels |
| Assign from Settings | Settings > Keys > Shortcuts. Ten rows. OK opens the list of what can be assigned |
| Clear | In that list, `#`, or choose *Not set*. A radio with no `#` uses *Not set* |
| Replace | Assigning over a number that is used names the old one: `9: Satellite, not Display. OK` |
| Not on Home and not on a menu entry | `Not here`, and nothing else. In number and text entry the digits type as usual |
| No reply is set by mistake | A press of the key that had a number, that opened the list or that closed it does not also reply |

**What can be assigned.** The jobs that the number keys have today (Scan, Power, Talkgroups, Zones, Channels, Contacts,
Dual watch, Monitor, Satellite, Display toggle), any main menu, Tools or Settings page, any Quick Menu tile, and
Settings rows that step or toggle. A step setting steps once per press, and the message shows the new value.

**A shortcut never keys the transmitter.** Three guards, each with a test:

1. The list of targets is a fixed table, and nothing in it transmits. Tone burst, Emergency, APRS send, messages and
   WIRES-X commands cannot be assigned. The same rule is written in the code today (`core/ui/ui_app.c:1711`).
2. While PTT is down, shortcuts do nothing. Numbers stay DTMF on FM.
3. PTT while the key is held or the list is open ends the shortcut. The radio transmits to the target in use, as on
   every screen.

**Conflicts per radio**

| Radio | Key | Numbers | Conflict |
|---|---|---|---|
| DM-1701, MD-UV380, DM-32UV, DM-36 | SK2 | Keypad | Dual watch on hold moves (section 3) |
| MD-9600 | Mic D | Microphone keypad, after D is released | Talk target moves from D. It stays on P4 and hold `#` |
| DB25-D PRO *(proposed)* | Mic P5, held | Microphone keypad, after P5 is released | None |
| A mobile with a microphone without numbers | A front key that the user assigns | None | The list with the knob and OK |
| AT-D578UV | | | Not built |

**Voice prompts**, where they are built (the DM-32UV and DM-36 today), speak the shortcut's name when it runs or is
assigned, and the Listen rows when they change, with the words that menus already use.

**The number keys on Home do not change.** They stay Search, or shortcuts when the user chose that. The two sets are
separate. The defaults of the new set are the same jobs (1 Scan, 2 Power, 3 Talkgroups, 4 Zones, 5 Channels, 6 Contacts,
7 Dual watch, 8 Monitor, 9 Display toggle), and 0 is the Listen page.

**Storage.** One byte for each of the ten keys, in a new record of its own beside the one that holds the number-key jobs
(`CODEPLUG_KEY_HOME_FN`, `core/codeplug/codeplug_kv.h:31`). That record is not made longer, because older firmware writes
it at its own length and would cut the new bytes off. Without the new record, the defaults apply. Codes are only added,
never renumbered. An unknown code shows `Not used here`. The Codeplug Editor gets the same ten rows.

![Shortcuts: the list, assigning, and Settings](navigation-0.17/sheets/shortcuts-160x128.png)

Other sizes: [240×320](navigation-0.17/sheets/shortcuts-240x320i10x5.png),
[160×120](navigation-0.17/sheets/shortcuts-160x120i5.png), [128×64](navigation-0.17/sheets/shortcuts-128x64.png).

## 7. Talkgroup Lists

### 7.1 Data model and rename

| | Today | 0.17 |
|---|---|---|
| Stored | 76 lists, each a name and up to 32 contacts (`core/codeplug/codeplug.h:280`) | The same bytes |
| On the channel | One byte, the list's number, 0 for none (`core/codeplug/codeplug.h:42`) | The same byte |
| On the radio | "RX group list" | "Talkgroup List" |
| In the Codeplug Editor | "RX Group List", "RX groups" | "Talkgroup List", "Talkgroup Lists" |
| In the docs | "RX group list", "listen list" | "Talkgroup List" |

**Migration: names only.** No codeplug byte, record number, JavaScript field, qdmr key (`groupLists`) or saved backup
changes. An old codeplug opens in the new editor, and a new one opens in the old editor.

**CSV:** the exported column stays `RX Group List`, so that older editors and other tools can still read the file. The
import accepts `Talkgroup List` and `TG List` as well (`site/static/js/codeplug/csv.js:394`).

The translation keys are renamed with `tools/i18n.py --rename`, and each catalog gets new text. The rename also shows
on the AnyTone radios, because the text is shared. It is not a feature.

### 7.2 Assigning

- **On the channel:** the channel editor on the radio has the field today. It is renamed.
- **One difference from OpenGD77, kept on purpose:** there a channel has a list *or* a contact (83). Here it has both.
  The contact is the default target, and the list is what else can be picked and heard. Codeplugs from OpenGD77 keep
  working: with no contact, the first talkgroup of the list is the default (`codeplug_channel_talk_contact()`).
- Lists are made in the Codeplug Editor. The radio has no list editor, and none is proposed (flash).

### 7.3 Using

| Action | Result |
|---|---|
| Next, previous talkgroup | The channel's own talkgroup, then the list in order, and around again. Each step is for now and has a dot. Back at the channel's own, the dot goes away |
| Next, from a talkgroup that is not in the list (typed, or a reply) | The first one of the list. Previous: the last one |
| Quick Menu 8, main menu 8, hold `#`, the Talk target key (P4 on the MD-9600) | The picker |
| OK on a row | For now |
| Hold OK | Saved as the channel's talkgroup |
| PTT on a row | One call to it, as today |

**The picker, in order:** *Reply* (only when Reply has something to use), *Channel* (the default), the list,
*Type a number...*, *Select contact...*. Each row has its timeslot. The title has the list's name.

**Manual entry:** digits, with the contact's name as soon as the number matches one. The line under it says what
timeslot and color code it will use. `#` changes between talkgroup and private call. OK uses it for now.
The limits are the mode's: 16776415 for DMR, 65535 for P25 and 65519 for NXDN. A wrong number is refused with the limit.

![The Talkgroup List picker and manual entry](navigation-0.17/sheets/talkgroups-240x320i10x5.png)

Other sizes: [160×128](navigation-0.17/sheets/talkgroups-160x128.png),
[160×120](navigation-0.17/sheets/talkgroups-160x120i5.png), [128×64](navigation-0.17/sheets/talkgroups-128x64.png).

### 7.4 Empty, missing and damaged lists

| Case | Next, previous | Picker | Match talkgroup hears |
|---|---|---|---|
| No list on the channel | `No Talkgroup List` | Channel, Type a number, Select contact | The channel's talkgroup and all call |
| The list is empty, or was deleted | The same | The same, title `Talkgroups` | The same |
| The list has only the channel's talkgroup | The same | One row | The same |
| A contact in the list was deleted | Skipped | Not shown | Skipped |
| No contact on the channel | Starts at the list's first | *Channel* is the list's first | The list |
| No contact and no list | `No Talkgroup List` | TG 9 as *Channel*, as today | TG 9 |
| VFO | `No Talkgroup List` | As with no list. The VFO has none today | The VFO's target |

### 7.5 Match talkgroup, and other modes

- A talkgroup picked for now is heard, with the list. The channel's own talkgroup is not heard then unless it is in
  the list. This is so today.
- **P25 and NXDN** channels have the same list byte, but conventional P25 does not use it, and NXDN uses only the first
  entry (`docs/spec/p25-codeplug.md`, `docs/spec/nxdn-codeplug.md`). 0.17 uses it for stepping, picking and Match.
  **This can change what a P25 or NXDN channel plays**: with a list on the channel and Match set, it now also plays the
  groups of that list. The release notes must say so.
- **M17 and YSF** records keep the byte and do not read it. M17: the picker has Reply, Channel and Type a number. YSF:
  the keys step the DG-ID.

## 8. The screens

| Display | Radios | Usable pixels | Rows in a list | Folder |
|---|---|---|---|---|
| 240×320 color | DM-32UV, DM-36 | 220×310 | 10 | [240x320i10x5](navigation-0.17/240x320i10x5) |
| 160×128 color | MD-UV380, DB25-D PRO | 160×128 | 8 | [160x128](navigation-0.17/160x128) |
| 160×120 color | DM-1701 | 150×120 | 7 | [160x120i5](navigation-0.17/160x120i5) |
| 128×64 mono | MD-9600 | 128×64 | 5 | [128x64](navigation-0.17/128x64) |

Each folder has the screens one by one at their real pixel size. [`sheets`](navigation-0.17/sheets) has them
enlarged, 2 times for 240×320 and 3 times for the others, with TODAY and PROPOSED above each. To draw them again, run
`docs/crucible/navigation-0.17/mockup/render.sh`. The generator is only in this folder. No firmware or test build uses it.
All callsigns and IDs are fictional.

The 160×128 sheets show the MD-UV380's key, SK2. On the DB25-D PRO the same places name its own keys (section 4.4).

The key screens as text, at the real character widths:

```
MD-9600, 128x64, 25 characters           MD-9600, a call that differs in all three
+-------------------------+              +-------------------------+
|IDLE DMR           ## 84%|              |RX      TG 91 World      |
|3 COUNTY DMR·            |              |Q1ABC                    |
|→·TG 91 World            |              |Joe             [TS2][CC7]
|·TS2 ·CC7 1W             |              |[TG 91 World]            |
|Q1ABC Joe    TG 91 5s ago|              |PTT TG 3100 TS1 CC1      |
|Hold OK save    Back undo|              |+22 ############      -71|
+-------------------------+              +-------------------------+
[ ] = inverse    · = changed for now    → before TS = the talkgroup's own timeslot

MD-9600, D held on Home, then released   MD-9600, D held on a menu entry
+-------------------------+              +-------------------------+
|        Shortcuts        |              |          Tools          |
|1 Scan                   |              |3 Tone search            |
|2 Power                  |              |4 APRS                   |
|3 Talkgroups             |              |5 Position               |
|4 Zones                  |              |6 Satellite              |
|Press 0-9        D closes|              |Satellite: press 0-9     |
+-------------------------+              +-------------------------+

DM-1701, 150x120, 25 characters          MD-UV380, 160x128, 26 characters
+-------------------------+              +--------------------------+
|  Talkgroups Mass list   |              |    Listen COUNTY DMR     |
|Reply: 91 World   TS2 CC7|              |1 Talkgroup            All|
|Channel: 3100 USA     TS1|              |2 Timeslot       Match TS1|
|91 World              TS1|              |3 Color code     Match CC1|
|93 N.Amer             TS1|              |4 Open all three          |
|3125 Mass            →TS2|              |                          |
|310 TAC 310          →TS2|              |                          |
|Type a number...         |              |                          |
|OK use  Hold OK save     |              |OK change  Hold default   |
+-------------------------+              +--------------------------+
```

## 9. Quick wins

The three that Dave moved into the core design are in sections 5.1, 5.3 and 6. "Size" is an estimate of flash.
"RadioFoundry" is a search of `c23c3b197`, not a full review. Ranked by value against size.

| Rank | Candidate (guide page) | Crucible today | RadioFoundry | Size | Advice |
|---|---|---|---|---|---|
| 1 | Hold-to-monitor: opens all filters, restores on release (37) | Yes, function *Monitor (hold)* (`core/input/keyassign.c:32`, `core/ui/ui_app.c:1175`). Not a default | No | 0 to 100 | **Take.** Section 4.1 makes it restore the three rows. Leave SK1 as a toggle, and offer it in Settings > Keys |
| 2 | Next/previous talkgroup keys change squelch on FM (30-32) | No | No | 100 | **Take**, with the default keys of section 3 |
| 3 | Scan nuisance skip, for this scan only (39) | Yes, function *Scan skip* (`core/ui/ui_app.c:3612`), and a skip mark per channel (`core/codeplug/codeplug.h:48`) | Yes | 50 | **Take the hint only**: `# skip` on the scan's hint line |
| 4 | Talkaround on Quick Menu tile 5, FM | Only a key function (31) | No tile | 150 | **Take** (section 2.2) |
| 5 | Repeater shift presets (82) | In the VFO, by band (`core/ui/ui_app.c:1991`). The channel editor has no presets | Yes, in the VFO | 200 to 400 | **Later**: the same steps in the channel editor |
| 6 | Channel lock against permanent edits (61) | No | No | 200 to 400 | **Later.** With one save rule, only a held OK can change a channel |
| 7 | Last heard details on hold (72) | Caller actions on `#`, not on hold | *Last caller* in the main menu of radios with few keys | Part of #604 | **Later**, in #604's action menu |
| 8 | Distance to the repeater, nearest zone first, bearing (69, 85) | Distance to a **caller** only (`core/aprs/aprs_fmt.c:755`). Channels have no position in the codeplug | No | 1,500 or more, and a new codeplug field | **Later**, as its own project |
| 9 | PTT latch, only with a timeout set (63) | No | Only on a Bluetooth button | 200 | **Skip.** It can leave a radio transmitting |
| 10 | Channel contact and last talker in turn (69) | Home shows both at once, one above the other (`draw_heard`, `core/ui/ui_screens.c:3545`) | Not on Home | 0 | **Skip**, nothing to gain |
| | Remembered audio level per station (72) | Yes, 10 callers (`core/audio/rx_agc.h:14`) | No | 0 | Have it |
| | Automatic lock of keypad and PTT (57) | Yes (`core/ui/ui_app.c:4384`, PTT when locked `:193`) | Yes | 0 | Have it |
| | Start beep only when the repeater is up (70) | Yes (`core/radio/beep.h:26`) | Yes | 0 | Have it |
| | End-of-talker beep (70) | Yes, *Call end tone* (`core/radio/beep.h:28`) | Yes | 0 | Have it |
| | Timeout warning beep (70) | Yes, 10 s before (`core/radio/radio_sm.c:328`) | Yes | 0 | Have it |
| | Eco, beep and squelch per channel (84-85) | Yes (`core/codeplug/codeplug.h:36`, `:50`, `:51`) | Yes | 0 | Have it |
| | Temporary talkgroup marker (27) | An inverted arrow | The arrow | Section 5.1 | In the core design |

For the ones marked "Have it", the only work is a short page in the documentation: *Coming from OpenGD77*. It is the
cheapest item here, and it costs no flash.

## 10. Build stages

### 10.1 What fits

Free flash is from #604's measured table. The estimates for this work are based on the size of the present functions in
a default MD-UV380 build of the baseline: `call_back_key` 288 bytes, `ui_talk_step` 412, `ui_quick_tile` 1,260,
`draw_dmr_call` 1,916, `save_channel_job` 280, the Talk & Listen table 864, the Keys table 1,224.

| | DM-1701 default | MD-UV380 default | MD-9600 default | DM-32UV, DM-36, DB25-D PRO |
|---|---|---|---|---|
| Free today (measured) | 3,904 | 2,236 | 19,452 | 66,900 to 105,400 |
| After the two drops approved for #604 (their sum) | About 8,500 | About 6,800 | 19,452 | The same |
| After Last heard, 3,300 to 7,500 (estimate) | 1,000 to 5,200 | -700 to 3,500 | 11,900 to 16,200 | More than 59,000 |
| This work, 5,800 to 11,200 (estimate) | | | | |
| **Left** | **-10,200 to -600** | **-11,900 to -2,300** | 700 to 10,400 | More than 48,000 |

- RAM: about 150 bytes (estimate). The least free today is 24,164.
- The hotspot images have more than 170,000 bytes free.
- The DM-1701 maximal and DMR IP images are bench and CI images. They are already full before this work.

**Drops on the DM-1701 and MD-UV380.** Decided (Dave, 2026-12-23): the GPS sky plot first, then Signaling tones if it is
still needed, and only in an image that does not fit. The other rows are for information. All sizes are measured in #604.
No digital mode and not Satellite.

| Drop | DM-1701 | MD-UV380 | What the user loses |
|---|---|---|---|
| GPS sky plot | 6,776 | 6,792 | The picture of satellites. Position and coordinates stay. **Decided: first** |
| Signaling tones | 4,656 | 4,668 | Two-tone and similar calls. **Decided: second, if needed.** Off on the MD-9600 already |
| Battery graph | 3,084 | 3,112 | The graph. The percentage stays |
| Mode search | 2,820 | 2,800 | Identify signal in Tools |
| RSSI graph | 1,756 | 1,772 | Already off on the MD-9600 |
| Tone search | 1,376 | 1,360 | Finding a repeater's tone |
| Zone priority | 968 | 948 | Priority in a zone scan |

The first two give about 11,400 bytes, which covers all but the very worst estimate on the MD-UV380. If that worst case
comes, the work stops and Dave is asked again. The alternative is to leave stage 6 out of these two radios.

### 10.2 The stages

Each stage is one pull request to `releases/0.17`, complete and useful alone. Each new feature has a switch
(`CONFIG_`), off on the AnyTone boards. The stages need #604's Stage 2 where the table says so.

| Stage | Contents | Flash (estimate) | Needs |
|---|---|---|---|
| 1. Names and marks | Talkgroup List rename everywhere, one temporary rule, dots, the `→TS2` arrow, the squelch and talkgroup save | 800 to 1,500 | Nothing |
| 2. Listen | Three rows, defaults, migration, Monitor key restores | 1,000 to 2,000 | Nothing |
| 3. Mismatch | TS and CC inverse, the PTT row, NXDN, P25, M17, YSF | 600 to 1,200 | Stage 1 |
| 4. Reply to last | The key (SK2, mic D), the rule that PTT cancels it, Quick Menu 5, automatic reply off, private calls | 700 to 1,500 | #604 Stage 2 |
| 5. Talkgroup Lists | Picker, manual entry, default next and previous keys, P25 and NXDN lists | 900 to 1,700 | Stage 1 |
| 6. Shortcuts | The list on a held key, assigning, key + number on the handhelds, editor rows | 1,300 to 2,400 | Stage 4 |
| 7. Menus | Main menu order, Talk & Listen pages, Recent moves | 500 to 900 | #604 Stage 1 |

The Reply key gets its press in stage 4 and its hold in stage 6. Until stage 6, holding SK2 stays Dual watch and holding
mic D stays Talk target. **A/B moves to Back in stage 4**, so that no build is without it. The DB25-D PRO gets its keys in
the same stages, after Dave answers section 3.4. Until then it has Reply in Quick Menu 5 only.

Before stage 1: measure the space again when #604 is merged. If a stage does not fit, it stops and reports the bytes.

### 10.3 Host tests

The usual checks apply to each stage: the switch off, the gallery, `uiFlowTest` flows for each new screen on each
display size, and the AnyTone gallery and image size unchanged except for the renamed text.

| Stage | Tests (in `tests/host`) |
|---|---|
| 1 | `radioFeaturesTest`: each kind of change ends on channel, zone, VFO and same-channel selection. The codeplug image is the same before and after, until OK is held. Saving a talkgroup with and without a contact. Squelch is saved in the channel, and the radio's default does not change. Section 5.2's table, one case for each row. Editor tests: old codeplug, CSV with old and new header, qdmr file, each byte for byte |
| 2 | `dmrCallTest`: the 8 combinations of the three rows against calls that differ in each value. `radioMonitorScenarioTest`: the Monitor key restores a mixed set. `settingsTest`: the old byte. P25, NXDN, M17 and YSF: each row alone. **In each case, PTT's target is asserted unchanged** |
| 3 | For each mode: match, each item alone, all of them. Unknown timeslot, direct mode, split codes. The pixels of each theme and of mono: the item's colors are exchanged, and nothing else on the screen is inverse |
| 4 | Section 5.4's and 5.5's tables, one case for each row, and in every shipped digital mode. The transmit hook of #604 asserts destination, code, timeslot and frequency. Reply then PTT with a delayed UI. `inputTest`: the key down before, during and after PTT, on FM and on each digital mode, gives no reply when they overlap. No codeplug write |
| 5 | Section 7.4's table. Stepping both ways and around. Typed limits per mode. PTT with digits typed and not confirmed. P25 and NXDN with 0, 1 and 32 groups |
| 6 | `inputTest`: number before and after the long-press time, two numbers, key released first, PTT in the middle, a microphone that reports one key. The list: a short and a long number, the key again closes it with no reply, the 5 s limit, PTT closes it. `keyassignTest`: a user's own key is unchanged. **A test runs every assignable target and asserts that the transmitter was never keyed.** A missing record, and an unknown code |
| 7 | Each number on each screen opens the entry the table says. Every row of today's Talk & Listen is found once in the new pages. Settings search still finds each |

### 10.4 Shortest bench check

Into a dummy load, with a second radio. About five minutes for each stage.

| Stage | Check |
|---|---|
| 1 | Change power and talkgroup. See the dots. Change channel and come back: both are gone. Change again, hold OK, turn the radio off and on: both are there. Pick a talkgroup that has its own timeslot and see `→TS2` |
| 2 | Second radio on another talkgroup, then timeslot (through a repeater or hotspot), then color code. Open only the matching row each time: heard. Close it: not heard. **Do the color code check on one HR_C6000 and one HR_C7000 radio, five calls, no missed start** |
| 3 | The same three calls. Only the item that differs is inverse. Look at the MD-9600 in daylight |
| 4 | Receive a call on another talkgroup. Press PTT: it goes to the channel's. Press SK2, then PTT: it goes to the heard one. Wait two minutes and try again. Change channel and back: the channel's. Repeat once each in P25, NXDN, YSF and M17. MD-9600: the same with mic D. Then hold PTT on a DMR channel and press D: nothing changes |
| 5 | Step through a list and around. Type a number. Transmit on each |
| 6 | Hold SK2 and press 1, 20 times, fast and slow. The scan starts each time, and never a reply. **Watch the second radio: nothing is transmitted.** This also proves that each handheld can read SK2 and a number together. MD-9600: hold D, release, press a number, 20 times, with one hand. Then press a number with D still held, and write down what the radio reads |
| 7 | Find Zones, Mic gain and Satellite without help |

## 11. What is not verified

| Subject | State |
|---|---|
| Any size of this work | Estimate. No code was written |
| The sum of #604's costs and drops | #604's own estimate |
| SK2 and a number key at the same time on the handhelds | Inferred: SK2 is a separate input and the numbers are a matrix. Stage 6 bench check |
| Two keys at the same time on the MD-9600 microphone | Not known. The design does not need it. Stage 6 bench check |
| MD-9600 mic D, press and hold | The key was read correctly on a radio on 2026-11-02 ([hardware](../spec/hardware-md9600.md) 9.3). The new jobs are not built |
| An MD-9600 microphone without a number pad | That it has no D is inferred. None was tested |
| Any color code on the air with only that row open | The chip behavior is in the specs from earlier bench work. The combination of rows is new |
| Which menu entries are used most | Judgment, no data |
| RadioFoundry's quick-win features | Found by name in its code, not read line by line |
| OpenGD77 itself | Only the guide was read. No radio with it was used |
| Presses "after" | Counted on the design, not in a build |
| Texts at the longest translation | Not checked. English is the only language in Crucible's releases |

Open pull requests that touch the same places: #604, #591 (dual watch saves), #590 (FM Quick Monitor), #588 (Quick Menu
Tone), #602 (PTT), #603 (DMR data when the target changes), #605 (Quick Watch rows). Stage 1 starts after they are merged.

## 12. Decisions

Dave, 2026-12-23:

| No. | Subject | Decision |
|---|---|---|
| 1 | Automatic reply | Off by default. PTT does not answer the last call by itself, and a private call needs OK first. Users can turn it on in Settings |
| 2 | Keys, handhelds | SK2: press for Reply to last, hold for Shortcuts. A/B moves to holding Back on Home |
| 2 | Keys, MD-9600 | Mic D: press for Reply to last, hold for the shortcut list, which stays open after release, then a number on the microphone. Orange stays Power, mic C stays Monitor, and Talk target stays on P4 |
| 3 | Main menu | Zones and Channels move to 1 and 2. Contacts and Messages become 4 and 5. A line in the release notes says so |
| 4 | P1 and P2 | They step talkgroups. Holding them steps zones |
| 5 | Which calls Reply uses | Only calls that were heard, not calls that the radio decoded silently |
| 6 | Space on the DM-1701 and MD-UV380 | The GPS sky plot goes first, then Signaling tones if needed, only in an image that does not fit |
| 7 | P25 and NXDN channels with a list | They play every group in the list. The release notes say so |

**Still open**

| Subject | Question | Recommended answer |
|---|---|---|
| Keys, DB25-D PRO | On the microphone, hold 0 for Reply to last, and hold P5 for the shortcut list. TONE stays A/B and Dual watch, P6 Repeater reverse, P7 Talkaround. Good? | **Yes** (section 3.4). Holding P6 and P7 for these jobs is easier to find, but letting go too early changes the frequency that PTT uses |
