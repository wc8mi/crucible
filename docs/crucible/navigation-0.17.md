<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Navigation, digital monitoring, reply to last and Talkgroup Lists: design for 0.17

| | |
|---|---|
| Status | Design study. Dave decided the main questions and the DB25-D PRO's microphone keys on 2026-12-23 (section 12). Two questions are open there. Nothing is built, and no firmware, codeplug, web or test code is changed. |
| Date | 2026-12-23, eleventh revision, after the ninth independent review |
| Baseline | `releases/0.17` = `releases/0.16` at `f0346ba1a`. RadioFoundry `main` at `c23c3b197`. [PR #604](https://github.com/wc8mi/crucible/pull/604) (Last heard) at `0a03ac216`, still under review |
| Guide | OpenGD77 User Guide, 114 pages. Page numbers here are PDF pages |

**How to read the claims.** *Verified* means read in the code, in the guide, or seen in the UI simulator. *Inferred*
means reasoned and not checked. *Estimate* means a size that no build has measured. Section 11 lists what is not
verified. The appendices hold the detailed tables for whoever builds and tests this.

## Summary for Dave

**Most of the parts are there already, under other names.** Crucible can step through a channel's talkgroups, call back
the last talkgroup, open the digital monitor and show another talkgroup in inverse colors. But these are DMR only, or
have no key by default, or come as one switch that opens everything. The work in 0.17 is mainly to separate them, give
them good places and make one set of rules for all modes.

**What you would notice:**

1. **PTT sends what the screen shows, or it sends nothing.** Seven short rules (section 5.1) for the operator's PTT
   replace the special cases. Hotspot, SFR repeater, APRS and other automatic transmissions stay as they are. The rules
   come first in the build, because the review found cases in today's firmware where PTT can send on another channel
   than the one shown.
2. **Zones and Channels move to the top of the main menu.** On the MD-9600, Zones goes from 5 presses to 2. The Quick
   Menu keeps every number. The long *Talk & Listen* list in Settings becomes nine short pages.
3. **A Listen page (Quick Menu, 6)** has separate choices for talkgroup, timeslot and color code: match, or hear all.
   The Monitor key still opens all of them at once. Our radio chips receive any color code directly, so there is
   no slow scan as on OpenGD77.
4. **Inverse color means one thing: "received, and not what your PTT uses".** The talkgroup, timeslot and color code
   each change on their own.
5. **One press of the side key SK2 replies to the last call you heard on this channel.** It takes the talkgroup,
   timeslot and color code, during the call or after it, and keeps them until you change channel. Hearing a call does
   nothing alone. A private call asks for OK first. On the MD-9600 the key is **D on the microphone**.
6. **Hold the same key for a list of shortcuts** that you choose, such as Satellite. The list stays open after you let
   go, and then you press a number. You never have to hold one key and press another, so one hand is enough in a
   vehicle.
7. **RX Groups become Talkgroup Lists.** P1 and P2 step through the channel's list. The list also opens from the Quick
   Menu, with typing a number at the end. Pressing PTT on a selected talkgroup keeps it until you leave the channel, the
   same as OK. Codeplugs and files do not change.
8. **One rule for changes on a channel.** Power, squelch, talkgroup, timeslot and the rest are for now, have a dot, and
   go away when you leave the channel. Only holding OK saves them.
9. **The DB25-D PRO microphone gets your new keys.** P6 is OK, P7 is Back, P4 is the Quick Menu and P5 is yours to
   assign. Holding P4 opens the shortcut list, and holding P7 skips a channel while the scan is stopped on a call
   (section 3.4).

**What you should know:**

- **Automatic reply goes off by default.** Today PTT answers the last call for about 10 seconds without being asked.
  That is the opposite of your rule (decision 1).
- **SK2 changes its job on the handhelds.** It is the A/B key today. A/B moves to holding Back on Home. On the MD-9600
  only D on the microphone changes. Orange stays Power (decision 2).
- **Your own DB25-D PRO keeps Repeater reverse on P6 and Talkaround on P7** until you clear those two assignments. They
  are your settings, not a default for everyone. Until then the microphone has no OK or Back press, and the shortcut
  list closes with P4, with B/E on the front, or after 5 seconds.
- **The DM-1701 and MD-UV380 have almost no room left.** The sizes are estimates (appendix D). Only two features may be
  dropped, each only in an image that needs it: `CONFIG_GPS_SKY` first, then `CONFIG_SIG_TONES` (decision 6). Satellite
  loses nothing by them: its FM tones and its tracking sky plot stay. At the worst estimate, five images still do not
  fit then, among them the normal MD-UV380 image and, by a few bytes, the normal MD-9600 image. In that case the stage
  stops and you get the measured size. No digital mode is dropped, and not Satellite.
- **If you go back to an older firmware, a mixed Listen default can be lost.** Example: talkgroup All, timeslot and
  color code Match. If you then save some other setting in the older firmware, all three are on Match when you come
  back. If you turn its *Monitor by default* on there, all three are open. This is the one open question (section 12).
- **It depends on Last heard (PR #604).** Reply to last uses the same internal record. Section 5.7 lists the points
  where the two designs must agree.

![The main menu and Quick Menu, today and proposed, 160x128](navigation-0.17/sheets/menus-160x128.png)

![A received call with the talkgroup, timeslot and color code inverted separately and together](navigation-0.17/sheets/call-240x320i10x5.png)

**About the images.** `TODAY` images are the real output of the repository's UI simulator, the code that runs on the
radio. `PROPOSED` images are **drawn, not firmware output**. They use the firmware's own fonts, colors, list and grid
code, over the simulator's screens. New menu entries borrow existing icons. Each screen is also stored at its real pixel
size in the folder of its display class (section 8). The DB25-D PRO has a folder of its own, because its keys differ.

## 1. Side by side: OpenGD77, Crucible, RadioFoundry

| Subject | OpenGD77 (guide page) | Crucible today | RadioFoundry |
|---|---|---|---|
| Main menu | Green key. Zone, RSSI, Radio Info, Contacts, Last Heard, Firmware Info, Options, Channel Details, Satellite, GPS (51-56) | OK. Contacts, Messages, Recent, Zones, Channels, Tools, Settings, APRS heard, View (`core/ui/ui_menus.c:229`) | Contacts, Messages, Recent, Zones, Channels, Tools, Settings. No APRS heard and no View |
| Quick Menu | Orange key. A list: copy, filters, CC scan, TS filter, talkaround (20-24) | `*`. Nine tiles with fixed numbers (`core/ui/ui_screens.c:6760`, [ADR 009](adr/009-quick-menu-and-identity.md)) | Tiles, without P25, NXDN and M17 monitor |
| Shortcuts | QuickKeys: SK2 + number in a menu assigns it, SK2 + number on the channel screen runs it (50) | Number keys on Home can be shortcuts in place of Search (`core/ui/ui_app.c:1712`). No side key + number | None found |
| Match talkgroup | Filter: None, TG, Contact, TG List (20) | Digital monitor opens talkgroup, timeslot and color code together (`core/radio/radio_sm.c:3249`) | The same, DMR |
| Match timeslot | Listens on one, and tries the other after about 2.5 s (21) | With the monitor open, a call on either timeslot can take the one audio path, and keeps it until it ends (`core/dmr/call/dmr_call.c:2450`) | The same |
| Any color code | A slow software scan that can miss calls. "should NOT be used for normal operation" (21) | The chip receives any color code (section 4.2) | The same |
| Mismatch display | The received talkgroup in a full-width inverse bar (27). TS and CC inverse in the header mean *filter off* (16) | Talkgroup inverted (`core/ui/ui_screens.c:3007`). TS and CC never | Not inverted |
| Reply to last | SK2 while the bar shows sets the TX talkgroup (27). Also the timeslot with the DMR filter off (17) | Call back key: DMR talkgroup only, no key by default (`core/ui/ui_app.c:3301`) | Call back key |
| Automatic reply | None | Reply window: PTT answers the last call for the channel's hang time or 10 s, 0 to 30 s by setting (`core/dmr/call/dmr_call.c:396`) | The same |
| Private call | Asks "accept call?" with Yes and No (97-98) | The reply window answers it without asking | The same |
| Talkgroup list | A TG List on the channel. Left/Right steps it. Used for RX and TX (26, 108-109) | RX group list on the channel. Step keys exist and have no key by default (`core/ui/ui_app.c:1436`, [ADR 010](adr/010-dmr-talkgroup-list.md)) | The list, no step keys |
| Manual entry | `#` opens "TG entry", `##` a private call, `###` contacts (27-28) | Hold `#`: a picker, with "Type a number..." at its end | The same |
| Temporary mark | A box around the talkgroup (27) | A dot on power, squelch, TS and CC. An inverted arrow on a talkgroup | The dot |
| Timeslot per talkgroup | A contact can carry a timeslot (108) | The same. It works only for the channel's own contact (`core/radio/radio_sm.c:3221`), not for a contact chosen in a list, with OK or with PTT (`core/ui/ui_svc_radio.c:434`). Nothing on screen says so | The same |
| Temporary changes | Kept until the channel changes, SK2+Green saves (85) | Almost the same. Section 5.2 lists the differences | The same |

OpenGD77's license does not allow use of its code here, so only the published guide was read. What is reused from
RadioFoundry is already in this tree under its MIT headers, so no new attribution is needed.

The guide's menu map (48) says it is from firmware of December 2019. Its screens and menus can be out of date.

## 2. Menus: before and after

**Usage ranking is judgment.** There is no usage data. The ranking used: change channel or zone, see who was heard,
reply, change talkgroup, change power, listen wider, start a scan, then all the rest.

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
  On a radio with a key lock, holding `#` away from Home still opens it, as today. On the DB25-D PRO it never did.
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
| 5 | TX freq: dimmed "Off", does nothing on a channel | **Reply**: the last call heard on this channel. OK sets it for now | **Talkaround**: repeater or direct |
| 6 | DMon: opens everything | **Listen**: opens the Listen page | Monitor, as today |
| 7 | Dual watch | The same | The same |
| 8 | Talk to | **Talkgroup**: the channel's list | Width |
| 9 | Brightness | The same | The same |
| 0 | All settings | The same | The same |

- In the VFO, tile 5 stays TX freq. Reply is then on the key only.
- YSF: tile 6 stays Voice mode. Tile 8 (DG-ID) gets a Listen row, because the DG-ID is its only filter.
- A value set with Reply or picked from a list shows in its tile with a dot.
- The tiles show and change the channel in use (section 5.1). In Quick Watch and dual watch that is not always the one
  you hear. Only Monitor opens what is heard now.
- On stored P25, NXDN and M17 channels some tiles are dimmed today. They become usable through #604's override record.

### 2.3 Settings

The nine numbers of the first page do not change, because they are in good order and users know them. Only *Talk &
Listen* changes. Today it is one list of up to about 45 rows, in the order they were added (`core/ui/ui_menus.c:9168`).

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
| Reply to the last talkgroup | No key by default | **1** | No key by default | 6 (Quick Menu 5), or 1 on a front key that you assign. A private call needs one more, OK |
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

| DB25-D PRO, on the microphone with one hand | Today | After |
|---|---|---|
| Reply to the last talkgroup | No key by default | **1** (hold 0) |
| Run a shortcut, such as Satellite | Only when the number keys are set to shortcuts | **2** (hold P4, number) |
| Open the Quick Menu | 1 (P6, or hold `*`) | 1 (P4, or hold `*`) |
| Open the talkgroup list | 1 (hold `#`) | 1 |
| Next talkgroup in the list | No key by default | 1, when you assign it to P5 |
| Skip a channel while scanning | 1 (`#`) | 1 (`#`, or hold P7) |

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
| | Mic D | Talk target, on the press and on the hold | **Reply to last** | **Shortcuts** (section 3.3) |
| DB25-D PRO | P1 to P3, VOL, knob, B/E, TONE | Quick, Context, Monitor, knob job, OK, Back, A/B (hold Dual watch) | The same | The same |
| | Mic P4 | OK | **Quick Menu** | **Shortcuts** |
| | Mic P5 | Back | **Yours to assign** | **Yours to assign** |
| | Mic P6 | Quick Menu | **OK** | **OK held**: saves on Home |
| | Mic P7 | Context | **Back** | **Scan skip**, else Home (section 3.4) |
| | Mic 0 | A digit; hold only says that speed dial is empty | The same | **Reply to last** |
| | Mic `*`, `#` | Down (hold Quick), Up (hold Context) | The same | The same |
| The handhelds and the MD-9600 | Back on Home | Undo one thing; hold does nothing | The same | **A/B** (VFO or channel, or the other dual watch side) |
| AT-D578UV | All | | No change | No change |

Sources: `boards/dm1701/board.c:111`, `boards/mduv380/board.c:139`, `boards/dm32/board_keys.h:17`,
`boards/md9600/board.c:50`, `boards/db25d/board.c:46`.

- SK2 is OpenGD77's own key for this (27). Holding Back for A/B is like its Red key, which switches between VFO and
  channel (16).
- The next and previous talkgroup keys do on YSF what the DG-ID keys do today (functions 37 and 38). On FM they show
  `No talkgroups on FM` (quick win 2 gives them squelch).
- **No job on any radio needs two keys at the same time.** The mobiles' microphones report one key at a time, and a
  driver has one hand. The second revision also had "hold SK2 and press a number" before the list opens. That is
  removed: it made the meaning of a number depend on timing. When the list is open, a number works whether the key is
  still held or not.
- Every key can be assigned in Settings > Keys, as today. An assignment that a user made is kept.

### 3.2 What existing users must relearn

| Change | Who feels it | Softened by |
|---|---|---|
| SK2 is no longer A/B | Handheld users with VFO or dual watch habits | `A/B: hold Back` shows the first three times after the update that SK2 is pressed with dual watch or the VFO on |
| Holding SK2 is no longer Dual watch | Handheld users of dual watch | Quick Menu 7, and shortcut 7 by default |
| P1, P2 press is a talkgroup, not a zone | DM-1701 users most | Holding them is the zone, as today |
| MD-UV380 Up/Down on Home is a talkgroup | | The channel knob has the channel. Settings > Keys > Up/Down on Home sets it back |
| Mic D does not open the talkgroup list | MD-9600 | P4 and hold `#` on the microphone open it, as today. Also Quick Menu 8 and main menu 8 |
| Mic A, B press is a talkgroup, not a zone | MD-9600 | Holding them is the zone, as today |
| P4 is no longer OK, P5 is no longer Back | DB25-D PRO | OK is P6 and Back is P7, side by side. The hint lines name the new keys. The knob and B/E on the front do not change |
| P6 is no longer Quick, P7 is no longer Context | DB25-D PRO | P4 is Quick, and hold `*` still is. Context is hold `#`, or P2 on the front |
| Main menu 1, 2, 4, 5, 8 | Users who type digits | The labels show it |
| PTT does not answer by itself | Everyone on DMR | The hint line names the key: `SK2 Reply TG 91`, `Mic D Reply TG 91` or `Hold 0 Reply TG 91` |

**Default keys are not stored in the radio** (`core/input/keyassign.c:135`), so a new default changes the key for each
user who never assigned it. A key that the user did assign does not change. Both facts go in the release notes.

### 3.3 The MD-9600 microphone

**Decided (Dave, 2026-12-23).** Reaching for the front panel and holding Orange while pressing something else is hard in
a vehicle, so both jobs are on the microphone, one key at a time.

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
| Hold time | A hold counts from 0.6 s by default. Users can set 0.4 to 1.2 s (`core/input/input.h:11`, `core/ui/ui_menus.c:9433`) | Uses the normal long press |
| Press and hold on one key | The input engine sends a press on release, or one hold, never both | A hold never also replies |
| Jobs lost | D has the same job on press and hold today, Talk target (`boards/md9600/board.c:50`). It does not repeat. No other hold is lost | P4 and hold `#` still open the list on DMR |
| Select on the microphone | The A/B key is OK only on the screens that send it there | The shortcut list is one of those screens |
| Back | **The microphone has no Back key.** Back is only the red key on the front | **D again closes the list.** In the list, D never replies |
| A slow number press | A number held longer than the long-press time sends only a hold, no press | The list accepts both |
| DTMF | On FM with PTT down, the input task keeps D for the DTMF tone and nothing else sees it (`core/input/input_task.c`) | No change |
| PTT with D down, other cases | PTT is a separate input, so it works. But in the digital modes, or when D goes down just before PTT, D's press or hold still reaches the screen code, also while transmitting | Rule 5 in section 5.1: a key that is down together with PTT does nothing |
| PTT with the list open | | The list closes, and PTT sends what Home shows, under rules 1 to 3 |
| Keys locked | D is blocked, as the other keys | No change |
| A microphone without a number pad | It has no D, and the radio cannot tell: the inputs look the same as with no key pressed | Quick Menu 5 has Reply. *Reply to last* and *Shortcuts* can be assigned to a front key in Settings > Keys, for example Orange's hold. The list then works with the knob and OK |
| Two microphone keys at once | The keys share two analog inputs. What the radio reads for two keys is not known. It could be a third key | Nothing needs two keys. Bench check in stage 7 |

A user who assigned Mic D keeps that function. Reply is then in Quick Menu 5 only.

### 3.4 The DB25-D PRO microphone

**Decided (Dave, 2026-12-23): all of P4 to P7, press and hold.**

| Key | Press | Hold |
|---|---|---|
| P4 | Quick Menu | The shortcut list. It stays open after release |
| P5 | Yours to assign. Until then it only shows `P5: set in Settings > Keys` | The same, assigned separately |
| P6 | OK | What holding OK does on that screen, and nothing where it does nothing. On Home it saves, as P4 does today |
| P7 | Back | Scan skip while the scan is stopped on a call. While the scan is searching: nothing. At all other times: Home, as holding Back does today |
| 0 | Types 0 | Reply to last, on Home and during a call |
| `*`, `#` | Down, Up | Quick Menu, Context |

The front panel does not change. TONE keeps A/B and Dual watch, so holding Back is not A/B on this radio.

![The DB25-D PRO's screens with its own key names](navigation-0.17/sheets/db25d-160x128-db25d.png)

**Scan skip on hold P7**

| Subject | Rule |
|---|---|
| What a skip is | For this session only. It is in RAM, and nothing is saved to the codeplug (`core/radio/radio_sm.c:8038`) |
| Which scans | The zone scan and the VFO scan. Dual watch has no skip. In Quick Watch, P7 held goes Home. The separate key function *Scan skip* still works in Quick Watch, as today, and does not change what PTT uses there |
| Stopped on a call | The channel that is on the screen is skipped, and the scan moves on |
| Searching | `Nothing to skip`. Today the function skips whatever the scan is passing, which the user cannot aim at |
| No scan | Today the function only says `Not scanning` (`core/ui/ui_app.c:1422`). That would waste the hold and lose *hold Back = Home*, so P7 held goes Home, in menus too |
| Only the channel that was meant | Today the radio core skips whatever the receiver is on when the request arrives. So the request names the scan, the channel and the stop. If the scan has moved on or stopped again meanwhile, nothing is skipped: `Already moved on` |
| PTT after a skip | PTT goes back to the channel where the scan started, not to the one that was just heard. The radio core changes the target and starts the refusal of rule 3 in the same step as the skip. **PTT is refused for one full second, even if the new `PTT:` row is already on the screen** |
| The start channel cannot be tuned | PTT is refused (rule 2) |
| PTT is down | A skip is ignored, as today |

**What relied on P4 as OK and P7 or P5 as Back**

| Where | After |
|---|---|
| Confirmations, private call question, pickers, number entry, saving by hold | P6 is OK in all of them. P7 is Back. Pressing the front knob and B/E do the same, as today |
| The shortcut list | Closes with P4 (the key that opened it), P7, B/E, PTT, or 5 s. A number, or `*`, `#` and P6, runs a shortcut |
| Hotspot screen | Hold B/E stops the hotspot, as today. Hold P7 does the same there, because no scan runs |
| Letting go of P4 too early | The Quick Menu opens in place of the list. Someone who wanted shortcut 5 would then press tile 5, which is Talkaround on FM. So when P4 opened the Quick Menu, **the numbers 2, 3, 4, 5 and 7 only select their tile, and OK (P6) does the job**. These tiles can change the target, the frequency or the channel. The other numbers act at once, as today. A beep marks the hold |
| Hold P4 on a menu entry | Starts assigning a number to it (section 6) |
| The private call question | Only a new press of P6 answers it. P6 held does nothing there, and it never saves on Home after the question has closed |
| Hints | `OK` and `Back` in a hint name the job, as on every radio. Context is on two keys, hold `#` on the microphone and P2 on the front, so its hint names both: `Hold # / P2 clear`. Today it is only `P2` (`boards/db25d/board.c:159`). Where there is no room, the microphone key is named, because that is the one in the hand. A hint always names the key that has the job now, so a changed assignment changes the hint |

**Context on hold `#` does not work everywhere today.** On a DMR channel, holding `#` opens the talkgroup picker from
any screen (`core/ui/ui_app.c:3581`). So these jobs cannot be reached from the microphone: the scan menu, the caller's
actions, the menus of lists, the banner, dual watch, rooms, the Bluetooth entry, the satellite screen, and changing
between letters and digits while typing. With P7 gone, this matters more. The design changes one rule for radios without
a key lock: **holding `#` opens the talkgroup picker only on Home, when no call, scan or question is on it. Everywhere
else it is Context.** While typing text, it changes the letters. Until this is built, P2 on the front does all of them.

**Assigning P4 to P7**

| Subject | Rule |
|---|---|
| Which keys | All four, with separate press and hold jobs, on Home and in menus. The fault where assignments were ignored in menus is corrected already (PR #560, `28ba43ba1`), and P5 uses the same path |
| P5 with nothing assigned | It needs a small default job of its own that shows the hint. The existing *Nothing* job stays silent, for a user who chooses that |
| Always another OK | Pressing the front knob is OK and cannot be assigned (`boards/db25d/board.c:46`) |
| Always another way out | B/E is Back. Settings refuses an assignment that removes the last Back (`core/input/keyassign.c:289`). **A codeplug from the web editor or CPS is not checked today** (`core/ui/ui_svc_storage.c:2812`). The design checks at every start, after every codeplug write and after every change in Settings. While no key has Back on its press, pressing B/E is Back. The stored assignment is not rewritten, and it works again when another key gets Back |
| A key with a job of its own in the list or in a question | P4, P6 and P7 do there only what the list or question gives them. With another job assigned, they do nothing there. The press that closes the list or answers the question is used up: its release or hold does nothing else |
| Existing assignments | Kept, for press and hold separately |
| DTMF | On FM with PTT down, A, B, C and D stay on the physical keys P4, P5, P6 and P7, and 0 is the digit, whatever is assigned. A key that was down before the radio could send DTMF does nothing until it is released |

**Dave's radio.** It has Repeater reverse on P6 and Talkaround on P7 (item 121). Those are assignments, not defaults.
They stay after the update. If only the presses are assigned, the holds take the new defaults.

| Until the two are cleared | |
|---|---|
| OK and Back on the microphone | None on a press. The knob and B/E on the front do it |
| The shortcut list | Opens with hold P4. Runs with a number. Closes with P4, B/E or 5 s. P6 and P7 do nothing while the list or a question is open, so they cannot change the transmit frequency there |
| After | Clear both in Settings > Keys. P6 is then OK and P7 is Back |

Repeater reverse works on FM only, and Talkaround on FM and DMR (`core/radio/radio_sm.c:714`). On other channels the two
keys say `Repeater operation unavailable`. Both change the transmit frequency, so the PTT row on Home shows `Direct` or
`Reverse`, and rules 1 to 3 apply.

**When a computer talks to the radio over the programming cable, microphone keys stop for 1 s.** They share one serial
line (`drivers/input/serialmic/serialmic.h:9`). A key held at that moment is released early, and today that sends a
short press: hold P4 would open the Quick Menu, and hold 0 would type a 0. Rule 5 cancels the key instead.

## 4. Digital monitoring

### 4.1 The Listen page

| Row | Match | Open |
|---|---|---|
| 1 Talkgroup | The target PTT uses, the channel's Talkgroup List, calls to your own ID, and all call. With a reply, a highlighted row, one call, a jump, or the heard values of a marked slot, also the channel's own talkgroup (as in #604) | All |
| 2 Timeslot | The timeslot in use | Both |
| 3 Color code | The channel's **receive** code, or the one set by Reply | Any |
| 4 Open all three | | Sets the three rows, as the digital monitor today |

- OK changes a row for now: until the channel changes, or Back on Home. Holding OK does the same, so this page cannot
  change a default by accident. The defaults are in Settings and in the channel editor.
- The rows are independent. For example, Talkgroup All with the other two on Match is "what else is on my timeslot?".
- **None of them ever changes what PTT sends.**
- The page shows and sets the channel in use (section 5.1). While Quick Watch or dual watch listens on another channel,
  that channel's own values and defaults count there.
- After a reply is set (section 5), Match uses the reply's values by the table in section 5.6, so the answer is heard.
- On a channel with separate receive and transmit codes, Match never uses the transmit code (section 5.6).
- The Monitor key opens everything. A second press puts the three rows back to what they were, not all to Match. With
  the *Monitor (hold)* function (35), releasing the key does it.
- Defaults: DMR from Settings > Talk & Listen > Listen to. P25, NXDN and M17 from the channel's own squelch setting, as
  today, so a channel set to hear all talkgroups starts at All.
- Migration: *Monitor by default* On becomes All, Both and Any. Off becomes Match for each (section 10.5).
- When a row is open, the strip on Home shows `MON`, as the digital monitor does now.

### 4.2 What the hardware can do

| Radio | Chip | Any color code | Both timeslots |
|---|---|---|---|
| DM-1701, MD-UV380, MD-9600 | HR_C6000 | Yes, in the chip: register 0x41 bit 3 (`drivers/modem/hrc_common/hrc6000_dmr.c:422`, [spec](../spec/modem-hrc6000.md) 5.4) | Yes |
| DM-32UV, DM-36, DB25-D PRO | HR_C7000 | Yes, in the chip, which reports the color code heard (`drivers/modem/hrc7000/hrc7000_dmr.c:62`, [spec](../spec/modem-hrc7000.md)) | Yes |
| AT-D578UV | SCT | Yes ([spec](../spec/modem-sct.md)) | No new feature |

- So OpenGD77's warning does not apply. **Any color code misses nothing by scanning.** Two limits are in the specs, and
  both are about **joining a call in the middle** on another color code. The HR_C6000 can start with a wrong voice frame
  number ([spec](../spec/modem-hrc6000.md)), and the HR_C7000 keeps a fixed sync threshold
  ([spec](../spec/modem-hrc7000.md)). So the bench check measures calls heard from the start and calls joined late apart
  from each other.
- The stack already has three separate flags: `hear_all`, `any_cc`, `both_ts` (`core/dmr/call/dmr_call.h:89`). The radio
  core sets them together. Splitting them is a small change, not new receiver work.
- **"Both" means that either timeslot can take the one audio path, not that you hear two calls.** A call on the other
  timeslot is not heard while the first one lasts ([dmr-voice.md](../spec/dmr-voice.md)).
- The timeslot is locked only through a repeater. In direct mode there is nothing to match, so the row is dimmed with
  `Direct: one slot`. A single-frequency repeater (SFR) channel is different: which copy of a call is played is the
  setting *SFR receive*, not the Listen page. The row is dimmed there with `SFR: see SFR receive`.

### 4.3 Each mode

| Mode | Talkgroup | Timeslot | Code | Listen page | Work needed |
|---|---|---|---|---|---|
| DMR | Yes | Yes | CC | All rows | Split the latch |
| P25 | Yes | None | NAC | Talkgroup, NAC, Open both | Split `monitored()` (`core/radio/radio_p25.c:412`), and match a list of groups in place of one |
| NXDN | Yes | None | RAN | Talkgroup, RAN, Open both | The same (`core/radio/radio_nxdn.c:216`) |
| M17 | A destination, never used as a filter ([spec](../spec/m17.md) 6.2) | None | CAN | CAN only | None, only the page |
| YSF | None | None | DG-ID | One row on the DG-ID page | Small: DG-ID 0 on receive hears all already. The row sets that for now, and leaves the transmit DG-ID as it is |
| FM | None | None | Tone | No page. Monitor opens the squelch | None |
| D-STAR, DMR Tier III, P25 trunking | | | | Off in Crucible | None |

An encrypted call that the channel has no key for stays silent with every row open, as today. Section 5.6 says what each
mode compares, sends and takes for Reply.

![The Listen page for DMR and NXDN](navigation-0.17/sheets/listen-160x128.png)

Other sizes: [DB25-D PRO](navigation-0.17/sheets/listen-160x128-db25d.png), [240×320](navigation-0.17/sheets/listen-240x320i10x5.png),
[160×120](navigation-0.17/sheets/listen-160x120i5.png), [128×64](navigation-0.17/sheets/listen-128x64.png).

### 4.4 The inverse-color rule

> A received value is drawn inverse when it is different from the value that PTT would send **now**. No other
> target, timeslot or code on Home or the call screen is drawn inverse.

| Item | Compared with | Not inverted when |
|---|---|---|
| Talkgroup | The talkgroup PTT uses, including one set for now or by Reply | All call. A private call to this radio |
| Timeslot | The timeslot PTT uses | Unknown (`rx_ts` 0), direct mode, or an SFR channel |
| CC, NAC, RAN, CAN, DG-ID | The transmit code | Unknown. The code heard is the channel's own receive code, on a channel with separate codes. On an SFR channel, its inbound or its outbound code |
| M17 destination | The destination PTT uses | `@ALL` |

- **A talkgroup of the Talkgroup List is inverted too** when it is not the one PTT uses. Hearing it is normal, but your
  PTT would go somewhere else, and that is what the color tells you.
- The rule is about values. Status badges (`IDLE`, `RX`, `MON`), selected rows, buttons and notices keep the filled
  boxes they have today.
- When you hear another channel than the channel in use (section 5.1), the talkgroup is always inverted, and the PTT row
  names the channel that PTT uses: `PTT: LOCAL FM`. Examples: dual watch plays the side that is not selected, or Quick
  Watch plays a slot while PTT uses another slot or the chosen channel.
- After Reply is pressed, the values agree, so the inverse goes away. That is the confirmation.
- The call screen gets a row that always says where PTT goes: `PTT TG 3100 TS1 CC1`. **It comes in stage 1**, as plain
  text on today's call screen, in every digital mode. It replaces the hint `PTT replies`, which is wrong from then on.
  When there is room for one hint only, it goes before `MON: digital monitor` and `Call back: this TG`. The new colors
  and the rest of this section come in stage 4.
- The 240×320 screens have room to name the key too: `SK2 replies to this call` (stage 5, with the key). This hint is
  shown only when the call on the screen is on the channel in use and can be answered there (section 5.5). In this
  document, text on a screen that names SK2 names the radio's own key: `Mic D` on the MD-9600 and `Hold 0` on the DB25-D
  PRO.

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
with an inverted arrow (`core/ui/ui_screens.c:2185`). They change to the dot of section 5.2. A selected row in a list is
still a filled bar. On mono that bar looks like inverse, but only in lists.

![The call screen on the MD-9600](navigation-0.17/sheets/call-128x64.png)

Other sizes: [160×128](navigation-0.17/sheets/call-160x128.png), [DB25-D PRO](navigation-0.17/sheets/call-160x128-db25d.png), [160×120](navigation-0.17/sheets/call-160x120i5.png),
Light theme: [240×320](navigation-0.17/sheets/light-240x320i10x5.png), [160×128](navigation-0.17/sheets/light-160x128.png),
[160×120](navigation-0.17/sheets/light-160x120i5.png). On the mono screen the caller's name is one size smaller than
today, to make room for the PTT row, also in stage 1. The image marked `STAGE 1` is the call screen after stage 1. The
ones marked `PROPOSED` are the finished design.

## 5. PTT, changes for now, and reply to last

### 5.1 Seven rules for PTT

These rules are for **the operator's PTT**: the PTT key on the radio or a microphone, a Bluetooth button, VOX, the 1750
Hz tone key, and a computer that presses PTT (rigctl, host audio). They apply in every mode and on every screen.

**Everything else that can transmit keeps today's checks and its own destination:** hotspot traffic, the SFR repeater,
CW identification, DMR data and position, APRS, roaming probes, WIRES-X commands, the Satellite arm burst and the bench
tools. These never read the operator's target, and the operator's target never blocks them, except where the table in
appendix E says so. Appendix E has one row for every way this firmware can start a transmission.

**The channel in use.** Everywhere in this document, this is the channel that PTT would use **now**. It is not always
the one you hear:

| State | The channel in use |
|---|---|
| Home | The selected channel, or the selected side (A or B) of the VFO |
| Dual watch | The selected side's, also while the other side is heard |
| A scan that searches | The start channel |
| A scan that stopped on a call, **also in the wait after the call, until it moves on** | The channel where it stopped ("held" in this document) |
| Quick Watch, with a chosen channel after *Talk here* | **The chosen channel** (section 5.8), never the marked slot |
| Quick Watch, with no chosen channel | The marked slot's, also while another slot is heard |
| Quick Watch with no filled slot (its Empty view) | None. PTT is refused: `No slot: add a channel` |
| Satellite, while it tracks | None. PTT uses the uplink and tone of the tracked satellite (below), and no target, timeslot, code or tone that you set for a channel changes them |
| Menus, lists and Settings | They change nothing: the row of this table for the state that the radio is in under them applies |

**The same channel** means the same number in the codeplug, with the same stored receive frequency and mode. That is the
check that #604 makes for a row (its S7). An edit of any other field, such as the transmit frequency, is A47. In the VFO
it means the same side and the same tuning. For that, the radio core gives each side a number that goes up when you
change its receive or transmit frequency, mode or SFR role, also when only the transmit frequency changes. So a target
for now does not come back when the VFO returns to a frequency. A receiver that is only tuned elsewhere, by a scan, dual
watch, Quick Watch or Satellite, does not change that number. A VFO scan keeps the start tuning and the held one apart,
and when it ends on the held one, that becomes the side's tuning and keeps its plan. A row of Last heard keeps #604's
check for the VFO: the same side, frequency and mode (its S8).

These all work on the channel in use, and on no other one: the PTT row, Reply and its question, automatic reply, *Call
back*, the Quick Menu, the Talkgroup List and its step keys, a typed number, a timeslot or code set by hand, every other
change for now, Back and saving, and the comparison for inverse colors. Reply and automatic reply take only a call that
was heard **on that channel**.

*Call back* is different, because it is a choice by hand, like a row of Recent. As today, it takes the call on the
screen, else the newest one in Recent, from any channel. It takes only the talkgroup or the caller, and sets it on the
channel in use. The new plan has to be on the screen before PTT sends it (rule 3).

**1. Shown, or not sent.** The radio core keeps one *send plan*: the channel, transmit frequency, target and its type,
timeslot and transmit code, or the reason why PTT is refused. The PTT row is drawn from it, on Home, on the call screen
and in the lists, and PTT transmits it and nothing else. Section 10.2 has every screen and the stage that brings the
row. The row also shows `Direct`, `Reverse` or the transmit frequency when that is not the usual one. The plan is copied
once, when the transmit checks have passed, and does not change until the transmission ends. **When PTT ends a scan, it
sends the plan that the scan screen shows**, for the start channel or the held one. Ending the scan does not make a new
plan. A start that has to wait, for a permit tone, tones before the voice or the repeater, uses that copy and never
reads the channel again. Letting go of PTT while it waits cancels it.

**2. Checked on the channel that will transmit.** First the plan's channel is found and its fixed limits are checked:
receive-only, no transmit frequency, band, mode, transmit inhibit. Then the receiver is tuned to it if necessary. Then
the busy checks run there. If a step fails, nothing is sent. **Another channel is never used in its place.**

**3. A change you have not seen is not sent.** After your own key press, PTT waits until the result is on the screen,
for 0.5 s at most (#604's key order). "On the screen" means that a picture with this plan's number was drawn. That the
screen code has accepted the key is not enough. Letting go of PTT while it waits cancels it. When the plan changes by
itself, for example because the scan moved on, and after a scan skip, **every PTT in the first full second is refused**
with `Not sent: target changed`, also when the new target is already on the screen.

**In a menu, the shortcut list or another page with no PTT row**, PTT sends only a plan that was drawn since it last
changed. After your own change there, the page draws the plan with the result. If the plan changed by itself and was not
drawn yet, the first press only draws it (`PTT TG 3100 TS1 CC1`) and is used up. The shortcut list closes, and the page
under it draws the plan. That picture counts as drawn. A fresh press sends when the full second since the change is
over, the same plan is still in use, and all checks pass. Within that second it is refused, as everywhere. If the plan
has changed again, the press draws the new one, and the second of that change counts.

**4. One owner.** Only one thing at a time can replace the channel's own target (section 5.2). A new one ends the old
one, and an old one never comes back.

**5. PTT wins over other keys.** A key that is down when PTT goes down, or that goes down while transmitting, does
nothing until it is released and pressed again. This covers all keys of the same reading of the keyboard, keys that
still wait in the queue, and a full queue. A hold that has already acted, with its result on the screen, before PTT goes
down is finished and is not undone. Only DTMF on FM, the volume and the release of the Monitor key work while
transmitting. The release of a DTMF key after the end of the transmission does nothing. A microphone key that is cut off
by the cable or by a bad contact is canceled, and never becomes a press. After a hold has acted, the key must be
released before it acts again.

**6. A question about the target stops PTT.** While `OK to reply privately` or a question about saving a target is on
the screen, PTT says `OK or Back first`. If PTT is held while OK is pressed, it must be released and pressed again. Only
an OK that was pressed after the question appeared answers it. The question closes by itself after 10 s, as with Back.

**7. Nothing you can assign transmits.** A shortcut opens a page or does one of ten named actions (section 6). None of
them keys the transmitter, or arms something that can.

**Satellite.** While Satellite tracks, PTT sends voice on the satellite's uplink with its tone, as today, and the PTT
row shows both, with the satellite's name, on every satellite screen. That is always the satellite that is **tracked**,
also while another one is highlighted. A Doppler step only corrects the frequency. It is not a new plan, so it never
delays or refuses PTT, and the correction in force is copied with the plan. A listen-only satellite refuses PTT, as
today. The SO-50 arm burst is a separate action (hold OK on the satellite screen) with its own tone, 74.4 Hz. It stays
as it is today: it starts at once or is refused, and it never waits for a picture. So its plan is copied while that tone
is set, and the channel's own tone comes back afterwards. What PTT uses after tracking is in A51a to A51c.

**Hotspot.** The operator's PTT is refused in hotspot mode, as today. Traffic from the host goes out on the hotspot's
frequency with the host's own destination and timeslot, as today, and these rules do not touch it.

**PTT during a call.** It goes to the target in use, never to the target of the call that you hear, unless they are the
same. Keying up ends the reception, and that cannot change the plan. A call that your PTT cut off does not start an
automatic reply. An automatic reply can start only after a group call that ended by itself.

**A refused PTT during a scan.** The checks look at the channel that would transmit, without ending the scan. The scan,
dual watch or Quick Watch ends or pauses only when the transmitter has started. So after a refusal, also a late one from
the transmitter itself, the receiver goes back to where it was and the scan goes on, even while the key is still down.
Today a zone or VFO scan is stopped before the refusal (`core/radio/radio_sm.c:10321`), and a watch that stays on waits
until the key is released (`:15546`). **The refused press is used up.** A key that is still held does not transmit when
the scan stops on a call, when the channel becomes free, or when the second of rule 3 ends. It must be released and
pressed again.

Emergency (off in Crucible releases) uses its own channel and target, and does not wait for rule 3 or 6.

**What these rules correct in today's firmware** (all verified at the baseline):

| Today | Where | Rule |
|---|---|---|
| The transmit checks run on the channel in view, before PTT moves to another one | `core/radio/radio_sm.c:2741`, `10300` | 2 |
| Quick Watch: when the marked slot is empty, PTT uses the first filled slot. A failed tune is ignored | `core/radio/radio_sm.c:7051` | 2 |
| Dual watch: when tuning to the selected side fails, the watch stops and PTT goes on | `core/radio/radio_sm.c:7507` | 2 |
| PTT **during** a call goes to the caller's talkgroup while the reply window is on, and the screen does not say so | `core/dmr/call/dmr_call.c:1738` | 1, 4 |
| An unknown color code is replaced by the channel's, and then looks like a code that was heard | `core/dmr/call/dmr_call.c:769` | 1 |
| A key held before PTT still acts during the transmission in digital modes | `core/input/input_task.c:56` | 5 |
| A digital transmission that waits for its permit tone reads the channel again when the tone ends | `core/radio/radio_sm.c:9740`, `:10204` | 1 |
| A refused PTT ends the scan first | `core/radio/radio_sm.c:10321` | 2 |
| VOX starts a transmission by its own path | `core/radio/radio_sm.c:15235` | All |

These corrections are stage 1. Of today's reply window, stage 1 keeps only the part **after a group call that ended**.
PTT during a call, and PTT after a private call, no longer answer the caller. Stage 5 then turns the rest off by default
(section 5.5). Appendix B has PTT's result in every state.

### 5.2 One owner for the target

| Owner | Starts with | Replaces | Ends when |
|---|---|---|---|
| None | | | The channel's own values are in use |
| Picked | OK or PTT on a talkgroup in a list, a typed number, the next and previous keys, a timeslot or code set by hand (section 5.3). Also *Call back* | Target, timeslot or code | You leave the channel, press Back on Home, or start another owner |
| Reply | The Reply key, or Quick Menu 5 | Target, timeslot and code together | The same |
| One call | PTT on a highlighted contact or caller in a list that is not the Talkgroup List (below). DMR only, as today | Target | That call and the time after it (below) end, you leave the channel, or another owner starts |
| Row | A row highlighted in Last heard (#604) | Target, timeslot and code | You leave the list, or #604's 30 s |
| Slot | In Quick Watch, you move the marker by hand to a slot with a group call that can be answered (#604 Stage 3) | Target, timeslot and code of the marked slot | #604's 30 s, where the marker stays, the marker moves, *Release hold*, or another owner starts |
| Jump | In Last heard (#604): OK on a **group call that can be answered**, *Reply privately*, or in Quick Watch *Talk here* on such a call | The channel, and target, timeslot and code | The same as Picked. After *Talk here* also when the chosen channel ends (section 5.8) |
| Automatic | The end of a group call, only when automatic reply is on | Target only. The timeslot and code stay the channel's own | The time that the user set |

**OK on any other row of Last heard only tunes.** FM, a private call, an all call, a call with no target, and a code
that this channel cannot answer give no owner: the radio goes to the channel, with the channel's own target. So the next
PTT on Home can never call a person, or everyone, that you did not choose. Only *Reply privately* sets a caller. If the
channel was deleted, edited or moved, or the VFO was changed, OK changes nothing and says `Channel changed`.

In the table, "target, timeslot and code" are the values that section 5.6 makes from a heard call. They are not always
the values that were heard.

> A change made on a channel is for now. It is marked with a dot, it goes away when you leave the channel, and it is
> saved only when you hold OK.

- The rule also covers power, squelch, bandwidth, tones, mode and the Listen rows. These have no owner: they stand
  beside it, and a new target does not change them.
- **Leaving the channel** is any change of the channel in use, and selecting the same channel again. So a scan leaves
  the start channel when it stops on a call, and the held one when it moves on. Starting a scan, starting or ending
  Quick Watch, and starting Satellite without dual watch count as leaving too (A32, A39, A49). A scan that searches or
  looks at the priority channel, dual watch or Quick Watch that only listens elsewhere for a moment is not leaving, and
  neither is stopping a scan or dual watch on the channel in use. Dual watch has one record for each side, and selecting
  the other side is not leaving either.
- **An owner that was replaced never returns.** For example, with a reply set, you pick TG 93 in the Talkgroup List.
  Back on Home then gives the channel's own talkgroup, not the reply.
- **Moving in the Talkgroup List replaces nothing yet.** The selected row is a candidate. OK, or a PTT that really
  transmits, makes it Picked. Back, or a PTT that was refused, leaves the owner as it was.
- **The other lists** are Contacts, Find, Recent, Messages and a caller's actions, and until stage 6 also today's
  talkgroup picker. PTT on a highlighted row is for one call there, as today. The radio core makes the plan by section
  5.6, as for a row that is picked, and the bottom line shows the whole PTT row before PTT is pressed. Two results are
  different from today. First, the list also gives the core the contact of the row, so section 5.6 can use its timeslot.
  Today it gives only the number and its type (`core/ui/ui_app.c:199`), so the contact's timeslot is ignored, and a row
  with the same number and type as the target in use changes nothing (`core/radio/radio_sm.c:4034`). Second, when the
  one call is over, the channel's own target is in use (rule 4), with rule 3. It is over when the time after it has
  passed: the time that the user set for automatic reply, or 10 s when that is Off. In P25, NXDN, YSF, M17 and FM such a
  row does nothing for PTT, as today, and the bottom line shows the target in use.
- **From stage 6**, the Talkgroup List and the contact list opened from it set Picked (decision 9). The other lists stay
  as above.
- **In the VFO**, a picked talkgroup is the VFO's own, as today, and has no dot. A reply is for now there too: it
  belongs to that VFO, frequency and mode, has a dot, ends when one of them changes, and is never stored in the VFO.
- If the channel is edited or deleted, PTT is refused with `Channel changed` until you select a channel.
- Brightness, volume and dual watch are not channel settings.

**The dot** is a middle dot before the value, on Home, in the Quick Menu and in lists. It and the value are in the
theme's warning color. The channel's name also gets a dot when anything has changed. The dot is a shape, so it works in
mono. It is never inverse. The hint line reads `Hold OK save  Back undo`.

**What Back does on Home**, one step per press, in today's order (`core/ui/ui_app.c:1895`): ends an entry, closes the
banner, stops a scan, ends the automatic reply, closes the monitor, undoes all changes for now, then leaves dual watch.
A message names the target after the undo: `Changes undone: TG 3100`.

**Where today is different** (all verified):

| Today | Proposed |
|---|---|
| A talkgroup for now has an inverted arrow, no dot, and the name has no dot | A dot on both |
| With only a talkgroup changed, holding OK says "Nothing to save" (`core/ui/ui_app.c:1257`) | It is saved, by the rules below |
| The picker's own hold saves a talkgroup, a second way | Kept. It does the same thing |
| Saving squelch on a channel with no squelch of its own changes the **whole radio's** default (`core/ui/ui_svc_storage.c:2133`) | Saved in the channel. This needs the "own squelch" value written, which the codeplug has |
| Quick Menu dots are gold, Home's are amber | One color |
| P25, NXDN and M17 tiles on a channel that uses the radio default change that default at once | For now first, then hold OK |
| A timeslot chosen by hand stays when another talkgroup is picked | The last deliberate choice wins (section 5.3) |

**Saving with hold OK.** The save writes the target that is on the screen, or it writes nothing. **It checks before it
writes:**

1. It takes the storage lock, so that no other write to the codeplug can come between the steps.
2. It reads the channel. If it is not the channel that was on the screen when the key went down: `Channel changed`.
3. It works out what the channel would send after the save, with the same function that makes the PTT row. If that is
   not exactly what is on the screen, it writes nothing and says why.
4. It writes, reads the channel back and compares. If that fails: `Not saved: check the channel`.

| Case | Result |
|---|---|
| The talkgroup is a contact, and the channel would then send exactly what is shown | Saved. The change for now ends, and the dot goes away |
| The talkgroup is not a contact | `Save TG 3126 as a contact first` |
| After the save, section 5.6 would give the contact's own timeslot, and that is not the one shown | `Contact has TS1: cannot save TS2` |
| Several contacts have this number | The contact that was picked, not the first one with the number |
| A highlighted row, the heard values of a marked slot, or a jump, also one from *Talk here* | `TG 91 is for now only`. Power, squelch and the rest are saved |
| Talkaround and Reverse | Left out, as today, and the message says so |
| The channel changed between the key and the write | Nothing is written: `Channel changed` |

![Temporary changes on Home](navigation-0.17/sheets/temporary-240x320i10x5.png)

Other sizes: [160×128](navigation-0.17/sheets/temporary-160x128.png),
[160×120](navigation-0.17/sheets/temporary-160x120i5.png), [128×64](navigation-0.17/sheets/temporary-128x64.png).

### 5.3 Which value wins

| Order | Talkgroup | Timeslot | Color code, NAC, RAN, CAN, DG-ID |
|---|---|---|---|
| 1 | Emergency | Emergency | Emergency |
| 2 | The owner's (section 5.2) | By section 5.6 | By section 5.6 |
| 3 | The channel's | By section 5.6 | By section 5.6 |

Examples, all on a memory channel through a repeater:

| You have | Then you | Result |
|---|---|---|
| TG 93 picked | Press Reply | Reply's talkgroup, timeslot and code. TG 93 is forgotten |
| Reply TG 91 TS2 CC7 | Pick TG 93 | The whole reply ends (#604 rule J6). TG 93, as if it was picked with no reply before it |
| Reply TG 91 TS2 CC7 | Select TG 3125 (TS2 of its own) in the list and press PTT there | The same as OK. The PTT row in the list showed `TG 3125 TS2 CC1` before you pressed: the timeslot is the talkgroup's own, and the code is the channel's, not the reply's |
| The same, but PTT is refused | | Nothing changes: Reply TG 91 TS2 CC7 |
| Reply TG 91 TS2 CC7, on a channel with TG 3100 TS1 CC1 | Set timeslot 1 by hand | TG 3100 TS1 **CC1**. The whole reply ends, also its code |
| The same | Set color code 5 by hand | TG 3100 **TS1** CC5. The whole reply ends, also its timeslot |
| TG 93 picked, and timeslot 2 by hand | Set color code 5 by hand | TG 93 TS2 CC5. Both belong to TG 93 |
| Timeslot 2 by hand | Pick TG 3125, which has TS1 of its own | TS1. The hand-set timeslot ends |
| Timeslot 2 by hand | Pick TG 93, which has none | **The channel's timeslot.** The hand-set timeslot ends |
| TG 3125 with its own TS2 | Change to TS1 by hand | TS1 with a dot |
| The channel has TS1 stored, and its contact TG 3100 has TS2 of its own | Hear a call to TG 91 that ends, with automatic reply on | TG 91 **TS2** for the time set. Only the talkgroup changes |
| Any of these | Change power or squelch | Only that value changes |

**A timeslot or code set by hand.** This is the only place with this rule. "Code" is the color code, NAC, RAN, CAN or
DG-ID.

| The owner is | What happens | What stays |
|---|---|---|
| None or Picked (A10) | The new value is added to the plan in use | The target, and the other value, also when that one was set by hand for this same target |
| Any other: Reply, Jump, One call, Automatic, Slot or Row (A11) | First the **whole** old plan ends. Then Own of the channel in use (section 5.1) is worked out by section 5.6. In Quick Watch with a chosen channel that is the chosen channel, not the marked slot. Then only the new value is put in it | Nothing of the old plan: not its target, timeslot or code |

- Both values end when another target is chosen or another owner starts, also when only one of the two was set.
- In the VFO the value is stored as the VFO's own, as today, so it does not end.
- For an SFR user the timeslot cannot be set by hand (A12). A code set by hand there is the inbound code, as today.

Appendix A has every change of owner, with the channel, dual watch, scan and Quick Watch cases.

### 5.4 The default timeslot of a talkgroup

- **Where it is stored:** in the contact, as today. Contact record byte 0x17, bits 0 and 1
  ([codeplug-port.md](../spec/codeplug-port.md)). The codeplug, the CPS, CSV (`Timeslot`) and qdmr
  (`timeSlotOverride`) already read and write it. **No format changes.** RadioFoundry and OpenGD77 use the same place.
- The same talkgroup on both timeslots is two contacts, each with its own timeslot, as today.
- **When it applies:** section 5.6 has the rule for every kind of channel and every way to choose a talkgroup.
- **In the Quick Menu**, tile 2 shows `→TS2`. Changing it by hand gives `·TS1`.
- **The arrow**, `→TS2`, means: "this came with the talkgroup". A dot means "you changed it". They are
  different, so the user can see why the channel is not on its own timeslot. Pickers show the timeslot that would be
  sent on every row, with the arrow where it is the talkgroup's own.
- **Saving** a channel whose contact has a timeslot warns today that the contact's timeslot wins. That stays.
- **Other modes** show nothing and ignore the value.

### 5.5 Reply to last

**The rule.** Press the key during a call or after it. The talkgroup, timeslot and color code of the last call heard on
this channel become the target for now, by section 5.6. Nothing transmits, and nothing is written to the codeplug. They
stay until you leave the channel.

**Which call.** The radio core keeps one call for the channel in use, section 5.1 (dual watch: one for each side): the
newest call that **was played through the speaker** since you selected the channel, and that this channel can answer. It
keeps the caller, target, time, and which of the timeslot and code are really known.

- "Played" means that its voice was sent to the open speaker, at any volume. A call that was only decoded is not used.
- All call, a private call between others, and a call that was silent or could not be decoded are never kept. In M17,
  `@ALL` is not an all call but the ordinary general call, so it is kept.
- **In Quick Watch** it keeps one call for each slot, and one for a chosen channel that is in no slot. That one starts
  with the call of the row you selected with *Talk here*, if it can be answered, because you chose it yourself.
- A call on another channel is not used. That is a job for Last heard, where the channel is on the screen. This removes
  the `OK to tune` step of the second revision.
- There is no age limit. The message gives the age.
- The key takes the call that was on the screen when the key went down. If a newer one came in that moment, it says
  `New call: press again`.
- **A call on the screen that cannot be answered is refused with its reason, also when an older call could be
  answered.** When it has gone from the screen, the hint line offers the older one with its age (`SK2 Reply TG 91 5m
  ago`), and the key then takes that one.

| State | The key does | PTT then |
|---|---|---|
| Call in progress, all values match | `Already on TG 3100` | No change |
| Call in progress, something differs | Sets the heard values. The inverse goes away | The heard values, when the channel is free to transmit |
| After the call, any time later | Sets the values. A message gives the age: `Reply TG 91, heard 5m ago` | The heard values |
| Reply is set to that call already | `Already set`. Back on Home undoes it | No change |
| Reply is set, and a newer call was heard | Sets the newer one | The newer one |
| Private call to this radio | `Q1ABC: OK to reply privately`. OK sets it for now | Refused while the question is open. After OK: the caller. After Back: as before |
| An all call is on the screen | `All call: PTT stays TG 3100` | No change |
| The timeslot or code is not known yet | `Code not known yet` | No change |
| The code heard cannot be answered on this channel | `Code differs: PTT stays TG 3100` | No change |
| Nothing heard on the channel in use. While a scan searches, that is the start channel | `Nothing heard on this channel` | No change |
| The scan is stopped on a group call | Stops the scan, stays on that channel and sets the reply, as one step | The heard values, on that channel |
| The scan is stopped on a private call to you | Asks first. The scan stays on that channel while the question is open. OK stops the scan and sets the reply, as one step. Back lets the scan go on | Refused while the question is open. After OK: the caller, on that channel |
| Dual watch, and the call is on the other side | `Call on B: select B first` | No change |
| Quick Watch, before #604's Stage 3 | `Not in Quick Watch` | No change |
| Quick Watch, after it | Looks **only on the channel in use**: the chosen channel if there is one, else the marked slot's. It sets the newest call from there that can be answered, on that channel. All other rows of this table count too: not known, `Code differs`, all call, the private question, and an older call offered with its age. Quick Watch goes on Hold, so that the marker stays. Moving the marker or *Release hold* ends the reply | The heard values, on that channel |
| The same, and there is no such call on that channel | `Nothing heard on this channel`, also when another slot has one. With a chosen channel, the marked slot's call is never taken | No change |
| The same, and the call on the screen is on another channel than the one in use | `Call on 2: select 2 first`, with the number of its slot | No change |
| While transmitting, or PTT goes down before the key is released | Nothing (rule 5) | The target of a transmission never changes |
| Keys locked | Nothing | As today |

- **A private reply always asks**, from the key, from Quick Menu 5 and from the Talkgroup List. In Last heard, #604's
  own action *Reply privately* is the answer already, so nothing asks a second time.
- **What the question keeps.** When it opens, the radio core stores the call: the caller, the channel (in dual watch the
  side), and the timeslot and code to send. A new call does not change it, and in Quick Watch Auto does not move the
  marker while it is open. At OK the core checks that this channel is still the one in use and was not edited. Then it
  does everything in one step. If the check fails, nothing is set: `Call gone`. While the question is open, all keys but
  OK and Back are ignored.
- **In direct mode and on an SFR channel** not every heard value is taken: section 5.6.
- **Automatic reply** is off for users who never set the reply window. When a user turns it on, it takes the talkgroup
  of DMR group calls and nothing else (section 5.6), and never a private call. It starts when a call **on the channel in
  use** ends, never during one. A call on another slot of Quick Watch or on the other side of dual watch starts nothing.
  If talk back then selects that side, that side's own record is in use (A29). The core compares the call's channel with
  the one in use at the moment when the call ends, before talk back, the scan or the marker selects another one in the
  same turn of the radio task. When Auto had moved the marker to the slot during its call, that slot is the channel in
  use, and the call counts. Home shows it with a dot and the seconds left. Its start and its end are changes by
  themselves, so rule 3 refuses PTT for the first second. Another call on the same talkgroup changes nothing on the
  screen and only starts the time again, so a conversation is not interrupted. The end of your own transmission to that
  talkgroup does the same, as today (`core/dmr/call/dmr_call.c:2136`). Today there are two times, one for group and one
  for private calls: the codeplug's hang time of each kind, or 10 s where that is empty. A time of 0 to 30 s set by the
  user replaces both (`core/radio/radio_sm.c:3257`). The time for private calls is not used any more from stage 5. The
  AnyTone radios have no Reply key, so they keep today's default.
- Holding OK saves the reply to the channel by section 5.2.
- Spoken where voice prompts are built and a pack is loaded: "Reply", the talkgroup and the timeslot. A mismatch is not
  spoken, because it would cover the call.

![Reply ready after a call, and reply set](navigation-0.17/sheets/reply-160x120i5.png)

Other sizes: [240×320](navigation-0.17/sheets/reply-240x320i10x5.png), [160×128](navigation-0.17/sheets/reply-160x128.png),
[DB25-D PRO](navigation-0.17/sheets/reply-160x128-db25d.png), [128×64](navigation-0.17/sheets/reply-128x64.png).

### 5.6 One table for each mode

**One function decides what is sent, for every place that offers a target.** Each place only names a *candidate*: a
channel, a target and its type, and for a heard call the timeslot and code, each with a mark whether it is known. The
function returns the target, timeslot and code to send on that channel, or the reason for a refusal. It runs before the
values are shown, and PTT sends that same result. No place has a rule of its own.

This table has every candidate in DMR, what it brings and what comes from the channel. The two tables after it have the
rules for "heard" and "chosen".

| Candidate | Target and type | Timeslot | Color code | Against today's code |
|---|---|---|---|---|
| **Own:** the channel in use (section 5.1) with nothing changed on it: on Home, in dual watch, in a scan or in Quick Watch | The own contact (below), or TG 9 with none. In the VFO: the VFO's | Chosen, with the own contact. So that contact's timeslot counts | The channel's | The same (`core/radio/radio_sm.c:3113`, `:3221`) |
| **Set by hand:** the timeslot or the code | The target in use, or Own, as section 5.3 says | The one set by hand. If only the code was set: that target's, by the table for chosen targets | The one set by hand. If only the timeslot was set: that target's, in the same way | Different on purpose: the values end with their target. Today they stay when another one is chosen |
| **A contact:** a Talkgroup List row, a contact picked, the step keys, One call on such a row | The contact's | Chosen, with this contact | The channel's | **Different on purpose.** Today the lists and the step keys send only the number and type, with OK and with PTT (`core/ui/ui_svc_radio.c:434`), so the radio's present timeslot (below) is used. Only the debug link can set a contact with its timeslot (`core/radio/radio_sm.c:13005`) |
| **A number:** a typed one, or a row that has no contact of its own (Recent, Messages, a caller's actions) | The number, as group or private | Chosen, with the contact found for the number (below) | The channel's | **Different on purpose.** Today never a contact's (`core/radio/radio_sm.c:14530`) |
| **Automatic** | The talkgroup of the group call that ended | **Own's result.** Never the heard one, and never one from a contact of the heard talkgroup | **Own's result** | The same: the reply window replaces only the target (`core/dmr/call/dmr_call.c:408`, `:1784`). When it starts is different on purpose (section 5.5) |
| **Call back** | The talkgroup, or the caller of a private call, as today: of the DMR call on the screen, else of the newest received DMR call in Recent, from any channel. None: `No calls heard yet` | Chosen, with no contact. So the one stored in the channel, also when the own contact has another | The channel's | The same call and the same values (`core/ui/ui_app.c:3298`), but a value set by hand before it ends. A second press for the same call gives Own, as today |
| **Reply**, also a private one after OK | The heard call that Reply keeps | Heard | Heard | **Different on purpose.** Today neither the reply window nor *Call back* uses a heard timeslot or code |
| **Last heard** (#604): a highlighted row, OK, *Reply privately*, and *Talk here* in Quick Watch | The heard call of that row | Heard | Heard | **Different on purpose**, by #604. *Talk here* is there today: it takes the talkgroup only, with the radio's present timeslot (`core/ui/ui_quickwatch.c:1568`) |
| **A Quick Watch slot marked by hand**, from #604's Stage 3 | The newest group call heard on the slot's channel. With none, or when it is refused: Own of that channel | Heard | Heard | **Different on purpose**, by #604. Today always Own of that channel (`core/radio/radio_sm.c:7051`) |

*Call back* stays as it is in every stage, also beside the Reply key. Limiting it to calls heard on the channel in use
is only an option: it takes away something that operators have today, so it needs Dave's approval.

**The own contact** is the contact stored in the channel. If there is none, it is the first group of the channel's
Talkgroup List, with its own timeslot, as today (`core/codeplug/codeplug_talk.c:10`).

**The radio's present timeslot**, in the column about today: the timeslot set by hand if there is one, else the one
stored in the channel, and for an SFR user the inbound one. PTT on a highlighted row with the same number and type as
the target in use changes nothing today, so the timeslot of that target stays (`core/radio/radio_sm.c:3221`, `:4034`).
The timeslot of the row's own contact is never passed on. It can only be the same by chance.

**Automatic changes the talkgroup and nothing else.** The function makes Own's plan for the channel and puts the
talkgroup in it. This is so on every kind of channel: a memory channel, direct, the VFO and SFR. So the timeslot and
code on the PTT row are the same before, during and after the time. *Call back* is not the same: it is a target that you
chose, so the own contact is no longer in use, and its timeslot goes with it, as today.

**The contact for a number:** the own contact, when it has this number and type. Else the contact with this
number and type, when there is exactly one. Else none. So the channel's own talkgroup never changes its timeslot
because it was typed, or called from Recent.

**What it makes of a heard DMR call**

| Channel | Target | Timeslot | Color code | Refused |
|---|---|---|---|---|
| Repeater | Heard | Heard | Heard | The timeslot or the code is not known: `Code not known yet` |
| Direct | Heard | **Own's**, so as on Home | Heard | The code is not known |
| SFR user, extended range | Heard | **The repeater's inbound one**, with its sync | **The inbound one** | The code is not known, or is neither the inbound nor the outbound one: `Code differs` |

**What it makes of a chosen DMR target.** This is the only place with the rule for its timeslot. All other sections
point here.

| Channel | Timeslot | Color code |
|---|---|---|
| Memory channel, through a repeater or direct | The first that there is: 1. set by hand after the target was chosen. 2. the contact's own. 3. the one stored in the channel | The channel's, when the target is chosen. One that is set by hand after that replaces it (section 5.3) |
| VFO | **Always the VFO's own.** A timeslot set by hand is stored as the VFO's own, and a contact's is ignored, as today (`core/radio/radio_sm.c:3094`, `:3391`) | The VFO's own |
| SFR user, extended range, also in the VFO | **Always the repeater's inbound one**, with its sync. A contact's is ignored, and it cannot be set by hand | **The inbound one** |

The other modes have no timeslot, and a chosen target goes out with the channel's transmit code. Their rules for a heard
code are below, and a code that is not known is refused there too.

Example: the inbound pair is TS1 CC1, and the repeat of a call to TG 91 is heard on TS2 CC7. The list can show `TS2 CC7`
as heard, but the PTT row shows `TG 91 TS1 CC1`, and that is sent. It is the same from Reply, a private reply, a row in
Last heard, a jump, the picker's *Reply* row and a slot marked by hand in Quick Watch.

**This amends #604.** Its plan sends the heard timeslot and color code in every DMR case (rules H3 and Q-1, and the DMR
row in its section 6), and uses the channel's timeslot when the heard one is not known. For SFR and direct channels, and
for values that are not known, the table above is right instead (section 5.7, numbers 15 and 16).

The same four questions for each mode. "Heard code" is a code that the receiver reported, never one that was filled in.
The fourth column is for every heard call: Reply, Last heard and Quick Watch.

| Mode | Match hears | PTT sends | A heard call gives | Never taken from a heard call |
|---|---|---|---|---|
| DMR, repeater | The target in use, the Talkgroup List, your own ID, all call. Timeslot and color code in use | Target, timeslot, color code | Talkgroup, timeslot, color code. A private call after OK: the caller's ID | All call (16777215), a private call between others |
| DMR, direct | The same, without a timeslot | The same. The timeslot is only the radio's own timing | Talkgroup and color code. A private call after OK | The same |
| DMR, SFR user | The target in use, the list, your own ID, all call. Which copy is played: the setting *SFR receive* | Target, with the timeslot, sync and color code of the tables above | Talkgroup, or the caller after OK | The same, and the timeslot and code of the copy that was heard |
| DMR, SFR extended range (ERDM) | The same, and the outbound color code | The same as SFR user | The same as SFR user | The same |
| P25 | The target in use, the list, your own unit number, all call. The receive NAC | Group 1 to 65535 or unit 1 to 16777214, with the transmit NAC | Group and NAC. A private call after OK: the caller's unit number | Group 0 and 65535 |
| NXDN | The same, with the receive RAN | Group 1 to 65519, all call 65535 if the channel has it stored, no group (RAN only), or unit 1 to 65519, with the transmit RAN. The channel's own cipher and key | Group and RAN. A private call after OK: the caller's unit number | No group (0), 65520 to 65535 |
| YSF | The receive DG-ID. 0 hears all. A call with DG-ID 0 or 127 is played by all | The transmit DG-ID, 0 to 99. 0 is a real value here | The transmit DG-ID, by the next table. The receive DG-ID changes only in the case named below | DG-ID 127: `Code differs`. All WIRES-X commands: they use the channel's own DG-ID, and are refused while a row is highlighted (#604) |
| M17 | The CAN. The destination never filters | Destination and CAN | `@ALL`, a `#` group or the channel's own destination, and the CAN. A call to your own callsign is private: after OK, the **caller's** callsign | A private call between others, reserved addresses |
| FM, and Satellite | The squelch and tone | Frequency and tone | Nothing: `Nothing to reply to on FM` | |

**SFR.** A user of a single-frequency repeater can hear two copies of a call, the talker's own and the repeat, on
different timeslots and even with different color codes. Only the inbound pair opens the repeater
(`core/radio/radio_sfr.c:42`, `core/radio/radio_sm.c:3225`). So on these channels the timeslot is never inverse and
never followed, and tile 2 of the Quick Menu is dimmed with `Fixed by SFR`, because a timeslot set by hand has no effect
there today either. A radio in the repeater role refuses PTT, as today.

**Channels with separate receive and transmit codes** use #604's table, in one shared function:

| Channel's receive code | Heard | PTT sends, after Reply, a jump, or on a row or slot |
|---|---|---|
| Any | Any code | The heard code |
| One code, the same as transmit | The same | The same |
| One code, the same as transmit | Another (with the monitor open) | The heard code |
| One code, not the same as transmit | The channel's receive code | The channel's own transmit code |
| One code, not the same as transmit | Another | Nothing: `Code differs` |

This table is for P25, NXDN and YSF. DMR on a repeater or in direct mode and M17 have one code, so they send the heard
one. SFR has its own rule above.

**What a heard call does to the receive DG-ID on YSF.** The table is for Reply, Row, Slot and Jump. Only when the
channel has one DG-ID for both directions and the call has another one from 1 to 99, both change, so that the answer is
heard. In all other cases the receive DG-ID stays:

| Receive / transmit | Heard | Then receives on / sends |
|---|---|---|
| 12 / 34 | 12 | 12 / 34 |
| 12 / 34 | 0 | Nothing: `Code differs` |
| 12 / 12 | 34 (Listen open) | 34 / 34 |
| 12 / 12 | 0 | 12 / 0. A call on 0 is always heard |
| 0 / 12 | 34 | 0 / 34 |
| 0 / 12 | 0 | 0 / 0 |
| Any | 127 | Nothing: `Code differs` |

- **Values that cannot be sent are never made into others.** Today a P25 or NXDN contact with a number out of range
  becomes talkgroup 1 (`core/p25/p25_codeplug.h:22`, `core/nxdn/nxdn_codeplug.h:13`), and an M17 destination that is not
  a valid callsign becomes `@ALL` (`core/radio/radio_m17.c:173`). The design skips such an entry in a list, refuses it
  where it is typed, and refuses PTT when the channel itself has one: `Talkgroup not valid` or `Callsign not valid`.
- **A channel with no contact** sends what it sends today, and the PTT row now shows it. DMR, P25 and NXDN: the first
  group of the channel's list. With no list either, DMR sends TG 9, P25 sends talkgroup 1, and NXDN sends no group, only
  the RAN (`RAN 1, no group`, where 1 is an example: the channel's own transmit RAN is sent). M17 with an empty
  destination sends `@ALL`.
- An all call that is stored on a P25 or NXDN channel stays valid and is sent, as today. The last column of the
  first table is only about heard calls.
- An NXDN channel whose key or system is missing, and an encrypted P25 channel, refuse PTT as today. Reply changes no
  cipher.
- The NACs `F7E` and `F7F` and an "any" code are receive settings, and are never sent.
- In M17, "type a number" is "type a callsign".
- Stepping the DG-ID on YSF sets receive and transmit together, as today. Reply follows the table above, and Listen
  changes only what is heard.
- A DMR data message uses the channel's own values. A target change ends a waiting one (PR #603).

### 5.7 Where this meets PR #604

"Agree" means that both use the same rule. #604 has not changed since the second revision (`0a03ac216`). This table is
for its author. That pull request is not edited from here.

| No. | Subject | #604 | This design | Proposed answer |
|---|---|---|---|---|
| 1 | Automatic reply window | Stays. An override cancels it | Off by default | Off by default (decision 1). #604 needs no change |
| 2 | How long it lasts | Highlight: 30 s. Jump: until the channel changes | Until the channel changes | Agree: reply is as the jump, not as the highlight |
| 3 | Private calls | *Reply privately* is a deliberate action in the entry's menu. OK on a private row only tunes | The same. Reply on Home asks for OK | Agree. The named action is the consent, so Last heard does not ask again. Use the words "Reply privately" in both |
| 4 | Internal record | One record: none, highlight, slot, jump | The same record. Row is its highlight, Slot its slot. Picked, Reply and Automatic are added | Stage 1 here adds them after #604's Stage 2 |
| 5 | Question Q9: does the reply window open after a jump? | Proposed No | The same | Agree |
| 6 | Calls decoded but not played | Recorded (Q8) | Not used for Reply | Reply keeps its own one call in the radio core. **#604's store does not need a "played" bit** |
| 7 | *Call back* ends an override | Listed as an ending action | The same: it sets Picked, which ends every other owner | Agree |
| 8 | Inverse text | The target line is inverse on mono | Inverse only for a mismatch | #604's line is in a list, not on Home. Show it in normal text there, with `PTT:` in front |
| 9 | Main menu | Last heard after the existing rows, no digit moves | Row 3, and rows move | Rows move (decision 3). Build #604 as written, and move the row in stage 8 |
| 10 | Check before PTT | The first step of `ptt_down()`, against the highlight | Rules 1 to 3, for every plan | One function. #604's check becomes a part of it |
| 11 | Key order | PTT waits 0.5 s at most, else `Press PTT again` | The same, plus canceled keys (rule 5) | Agree |
| 12 | In Quick Watch, a highlighted row of another channel | PTT is refused. "Another" is another than the marked slot's (H11, S14) | PTT is refused. "Another" is another than the channel in use (section 5.1), so with a chosen channel than that one | Agree that a highlight never moves PTT. **#604 is amended**, together with number 19: H11 and S14 compare the row with the channel in use |
| 13 | The marker in Quick Watch | Moved by hand: the slot's newest group call for 30 s. Moved by Auto: the stored values (Q-1 to Q-4) | The same, with the values of section 5.6 | Agree on when. Number 15 changes the values. Reply is a separate, deliberate step, and lasts until the marker moves or *Release hold* |
| 14 | The highlight's 30 s | A row in Last heard goes back after 30 s | A row picked with PTT in the Talkgroup List stays | Both stay as they are. The Talkgroup List has no time limit, and its choice does not change #604's list |
| 15 | DMR timeslot and color code | As heard, in every case (H3, section 6, Q-1) | By section 5.6. SFR and direct channels are different from #604 | **#604 is amended**: row, slot and jump use the function of section 5.6, for the `PTT:` line and for PTT |
| 16 | A timeslot or code that is not known | The channel's timeslot is used (section 2). Its store does not say that a code was filled in | Refused where section 5.6 says so | **#604 is amended**: the store keeps a mark for "known" for each, and such a row is tune-only |
| 17 | OK on a row that cannot be answered | Tunes, stored target, no override (section 3) | The same: no owner (section 5.2) | Agree |
| 18 | PTT during a scan is refused | A highlighted row is refused before anything stops or tunes (S14) | The same for what can be checked without tuning. A refusal that comes after a trial tune (rule 2) puts the receiver back, and the scan goes on. The press is used up | Agree on the result. One test for each of the two cases |
| 19 | *Talk here* in Quick Watch | Works as today in its Stage 1. Later stages do not name it, and its section 8 (lines 440 to 448) says that the marker decides the channel | Section 5.8 | **#604 is amended**: *Talk here* uses the same function as OK, and the chosen channel is the one that H11 and S14 compare with (number 12). If Dave agrees with question 2 of section 12, a channel in no slot can also be the one PTT uses |

### 5.8 *Talk here* in Quick Watch: the chosen channel

**This is the recommendation. It waits for Dave (question 2 in section 12).** It is the only place with this rule. It is
part of stage 1 and does not need #604's Stage 3.

*Talk here* on a row of Last heard makes the channel of that row the **chosen channel**. The radio core keeps it in one
record, apart from the owner of the target, so a row that gives no owner keeps its channel too.

| | Rule |
|---|---|
| Which rows | Every row with a channel, in a slot or not |
| Its plan | A group call that can be answered: a Jump, with the heard values by section 5.6. Any other row (FM, a private call, an all call, a code that cannot be answered): Own of that channel |
| When it starts | The core checks that the channel is still the one that was heard, with the check that #604 uses for OK. It then tunes to it. **Only when both succeed**, it sets the chosen channel, the owner and the plan, as one step |
| When a check or the tuning fails | `Channel changed`, or the reason. The channel, target, marker and Hold are as before. The same when no slot is filled, because Quick Watch does not run then |
| What comes with it | Quick Watch goes on Hold, as with Reply, so Auto does not move the marker. This is the Hold that the menu sets (`RQW_HOLD`, `core/radio/radio_sm.c:7393`), not only the pause of the scan that *Talk here* sets today (`:7410`). If the channel is in a slot, the marker moves to that slot. Else the marker stays where it is |
| What it replaces | **While there is a chosen channel, it is the channel in use (section 5.1) in place of the marked slot**, for PTT, Reply and everything else there, also when the marked slot is empty, deleted or not tunable |
| What the screen shows | The PTT line names the chosen channel and its full plan. On FM that is the frequency and the tone. No slot is marked as the one that PTT uses, unless the channel is in it |
| Changes on it | A target, timeslot or code that you change belongs to the chosen channel and does not end it (sections 5.2 and 5.3) |
| Listening | As today: first the chosen channel, then the slots again. After a transmission the radio listens there first, as it does on a marked slot. To transmit it tunes back, by rule 2 |
| If it is edited, deleted or cannot be tuned later | PTT is refused, with the reason. It never uses the marked slot instead |
| It ends when | You move the marker, also with the number of the slot that it is on. You select *Release hold*. While there is a chosen channel, it is in the menu that OK opens, from stage 1, also when the marked slot is empty. You select *Clear slot* on any slot, which ends Hold today too (`core/ui/ui_quickwatch.c:1356`). *Talk here* chooses another row. No slot is filled any more, by *Clear slot* or by a computer: Quick Watch then shows its Empty view, as today. Quick Watch ends |

**One step ends it.** The chosen channel, its owner and the values set by hand on it go together. PTT then uses the
marked slot: after a move of the marker by A40 or A41, after *Release hold* or *Clear slot* its Own. *Clear slot* on the
marked slot first moves the marker to the next filled slot, as today. If the marked slot is empty, deleted or not
tunable, PTT is refused. In the Empty view there is no channel in use, and PTT is refused until you add a slot or leave
Quick Watch (A39a). When Quick Watch has ended, PTT uses the selected channel (A39). The new plan is subject to rule 3,
so PTT sends nothing until the screen shows it.

**Why not leave it as today.** Today *Talk here* tunes to the channel, but PTT goes there only while Quick Watch still
counts the marked slot as the one it listens to. Else PTT goes to the marked slot (`core/radio/radio_sm.c:7410`,
`:10314`). And the talkgroup is set also when the tuning failed (`core/ui/ui_quickwatch.c:1568`). So something must
change, whichever answer Dave gives.

**If the answer is "always the marked slot":** both answers are safe, because the PTT line shows the channel that is
used. These parts are then different:

- **A channel in no slot is only listened to**, and the action is called *Listen here* for it. It takes nothing from the
  row, and it starts and ends nothing: the marker, Hold and the plan stay as they are, also when that plan came from an
  earlier *Talk here* on a channel in a slot. PTT is refused when the marked slot cannot be used.
- **A channel in a slot** follows the table above, but only **while the marked slot still has that channel**. When the
  slot is cleared or gets another channel, also from a computer, the choice and its owner end at once. PTT then uses Own
  of the marked slot, by rule 3, or is refused when it is empty.
- **The tables.** Section 5.1 and appendix B: a chosen channel is always the marked slot's. A46b: no change for a
  channel in no slot. A46c: also when the slot loses the channel. Section 10.2: the PTT line always names the marked
  slot. Appendix C has the cases.
- **ADR 015.** Its PTT lines stay as they are. Only the name of the action (430, 431 and 469) and *Clear slot* on any
  slot (124, 471 and 472) need a line.

**If the answer is yes**, these lines of [ADR 015](adr/015-views-and-quick-watch-slots.md) need an amendment. They are
not changed here:

| Lines | They say | To add |
|---|---|---|
| 338 to 349 (A1, which replaces D5) | PTT tunes the marked slot and keys. The host test expects that | The chosen channel comes before the marked slot, and a test for it |
| 420 and 421 (A5) | The strip marks the PTT slot | No slot is marked when the chosen channel is in none |
| 430 and 431 (A5) | *Talk here* stays in the view and tunes that channel | It also makes that channel the one PTT uses, puts Quick Watch on Hold, and says when that ends |
| 124 (D4), 471 and 472 (A6) | *Clear slot* releases Hold on the marked slot, or on the one that Hold names | On any slot, and it ends a chosen channel |
| 135 and 136 (D5) | PTT tunes the marked slot. A1 replaces this already | A reference to the new rule |
| 459 (A6, Empty) | No scan, and PTT does not key | Clearing the last slot leads here, as today, and ends a chosen channel. PTT stays refused, with a message |
| 460 to 465 and 467 (A6) | "tune the marked slot, key" in each state | The same exception |
| 466 (A6, Missing) | PTT does not key | With a chosen channel, PTT uses that one |
| 469 (A6) | *Talk here* stays in the view | A reference to the new rule. #604 changes the PTT part of this row already |

#604's plan says in its section 8 (lines 440 to 448) that the marker decides the channel, and its Stage 1 (lines 583 to
587) leaves *Talk here* as it is. Both need the same exception, and H11 and S14 the comparison of number 12 above.

## 6. Number-key shortcuts

| Rule | |
|---|---|
| Open the list | On Home, hold the Shortcuts key: SK2 on the handhelds, D on the MD-9600 microphone, P4 on the DB25-D PRO microphone. After the long-press time the list opens. It stays open when the key is released |
| Run | Press 0 to 9, or select a row and press OK. A short and a long press of the number do the same |
| Close | Press the Shortcuts key again, Back, or PTT. It also closes 5 s after the last key |
| Assign from a menu | Select a menu entry that can be assigned and hold the Shortcuts key. The hint line changes to `Satellite: press 0-9`. Press a number: `9: Satellite? OK`. OK confirms, any other key cancels. PTT cancels too, by rule 5 |
| Assign from Settings | Settings > Keys > Shortcuts. Ten rows. OK opens the list of what can be assigned |
| Clear | In that list, `#`, or choose *Not set*. A radio with no `#` uses *Not set* |
| Replace | Assigning over a number that is used names the old job: `9 replaces Display. OK` |
| Not on Home and not on a menu entry | `Not here`, and nothing else. In number and text entry the digits type as usual |
| The key's press | A press that opened or closed the list, or assigned a number, does nothing else. It does not also reply |

**What can be assigned**, a fixed list:

| Kind | Which |
|---|---|
| Ten actions | Scan, Power, Talkgroups, Zones, Channels, Contacts, Dual watch, Monitor, Display toggle, Listen |
| Pages | Any main menu, Tools or Settings page that only opens |
| Never | Anything that transmits or arms a transmission: VOX, tone burst, Emergency, APRS send and beacon, messages, WIRES-X, hotspot, repeater mode, Bluetooth PTT |

The second revision also allowed Quick Menu tiles and any setting that steps. Those are removed: a fixed list is easier
to check, it uses less flash, and a page is one press away from the setting.

**Which channel.** Power, Talkgroups and Listen act on the channel in use (section 5.1), also when you hear another one.
Monitor opens what is heard now.

**What two of the actions do without their feature.** *Talkgroups* opens the picker of stage 6, or today's picker in a
build without it. *Listen* says `Not used here` in a build without stage 3.

**A shortcut never keys the transmitter** (rule 7). A test runs every entry of the list and asserts that nothing was
transmitted or armed. Rule 5 covers PTT with the list open or a key down: the list closes, the keys are canceled, and
the numbers are DTMF on FM. The code has a similar rule for the number keys today (`core/ui/ui_app.c:1711`).

**Keys for each radio**

| Radio | Shortcuts key | Numbers | What moves |
|---|---|---|---|
| DM-1701, MD-UV380, DM-32UV, DM-36 | SK2 | Keypad | Dual watch on hold (section 3) |
| MD-9600 | Mic D | Microphone keypad | Talk target moves from D. It stays on P4 and hold `#` |
| MD-9600, a microphone without numbers | A front key that the user assigns | None | The list works with the knob, OK and Back |
| DB25-D PRO | Mic P4 | Microphone keypad | OK moves to P6 |
| AT-D578UV | | | Not built |

**Voice prompts**, where they are built (the DM-32UV and DM-36 today), speak the shortcut's name when it runs or is
assigned, and the Listen rows when they change, with the words that menus already use.

**The number keys on Home do not change.** They stay Search, or shortcuts when the user chose that. The two sets are
separate. The defaults of the new set are the same jobs (1 Scan, 2 Power, 3 Talkgroups, 4 Zones, 5 Channels, 6 Contacts,
7 Dual watch, 8 Monitor, 9 Display toggle), and 0 is the Listen page.

**Storage.** One byte for each of the ten keys, in a new record of its own beside the one that holds the number-key jobs
(`CODEPLUG_KEY_HOME_FN`, `core/codeplug/codeplug_kv.h:31`). That record is not made longer, because older firmware
writes it at its own length and would cut the new bytes off. Codes are only added, never renumbered. An unknown code
shows `Not used here`. The Codeplug Editor gets the same ten rows. It shows them as defaults, and writes the record only
when the user changes one. A record that it does not know is kept unchanged when it reads, edits and writes the radio.
When the codeplug has no room for the record, the save is refused with today's message for a full codeplug, and nothing
else is removed. Section 10.5 has old firmware, old editors and files.

![Shortcuts: the list, assigning, and Settings](navigation-0.17/sheets/shortcuts-160x128.png)

Other sizes: [DB25-D PRO](navigation-0.17/sheets/shortcuts-160x128-db25d.png),
[240×320](navigation-0.17/sheets/shortcuts-240x320i10x5.png), [160×120](navigation-0.17/sheets/shortcuts-160x120i5.png),
[128×64](navigation-0.17/sheets/shortcuts-128x64.png). In these, `9` is Satellite because the user assigned it.

## 7. Talkgroup Lists

### 7.1 Data model and rename

| | Today | 0.17 |
|---|---|---|
| Stored | 76 lists, each a name and up to 32 contacts (`core/codeplug/codeplug.h:280`) | The same bytes |
| On the channel | One byte in the codeplug, the list's number, 0 for none (16 bits in memory, `core/codeplug/codeplug.h:42`) | The same byte |
| On the radio | "RX group list" | "Talkgroup List" |
| In the Codeplug Editor | "RX Group List", "RX groups" | "Talkgroup List", "Talkgroup Lists" |
| In the docs | "RX group list", "listen list" | "Talkgroup List" |

**Migration of lists: names only.** No codeplug byte, record number, JavaScript field, qdmr key (`groupLists`,
`timeSlotOverride`) or saved backup changes. An old codeplug opens in the new editor, and a new one opens in the old
editor.

**CSV:** the exported columns keep their names, so that older editors and other tools can still read the files. The
import accepts `Talkgroup List` and `TG List` as well, in two places: the channel's list column
(`site/static/js/codeplug/csv.js:466`) and the name column of the lists' own table (line 394).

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
| Move in the list | Nothing is set yet. The bottom line shows the full PTT row of the selected row, for example `PTT TG 3125 TS2 CC1`, worked out by the radio core |
| OK on a row | Set for now, until you leave the channel. The row *Channel* gives the channel's own values back |
| Hold OK | Saved as the channel's talkgroup |
| PTT on a talkgroup row | The same as OK, and transmits. The list closes, and the talkgroup stays until you leave the channel (decision 9). Today it is for one call only |
| PTT on a talkgroup row, refused | The list stays open with the reason, and nothing is set |
| PTT on a contact for a private call | The same as a talkgroup. The row and the PTT row name the person, so nothing asks again |
| PTT on *Reply*, *Type a number...* or *Select contact...* | `OK first`. Nothing is sent |
| Back | Closes the list. The target from before is unchanged |

**Which channel.** The list, the step keys, typing and saving are for the channel in use (section 5.1). In Quick Watch
that is the chosen channel or the marked slot's, not the slot that is heard at the moment.

**A row is a contact, not only a number.** The same talkgroup can be in a list twice, with different timeslots. Today
the step keys and the save find a contact by its number, and can take the other one (`core/ui/ui_app.c:1436`,
`core/ui/ui_svc_storage.c:2388`). The design carries the contact, talkgroup, timeslot and code of the row through every
step: what the row shows is what is set, sent and saved.

**The picker, in order:** *Reply* (only when Reply has something to use and is not set already), *Channel* (the
default), the list, *Type a number...*, *Select contact...*. Each row has its timeslot. The title has the list's name.
It opens on the target in use. If that is not a row of the list (typed, a reply), no talkgroup row is selected: the
bottom line shows the target in use, and PTT sends that until you move.

**Manual entry:** digits, with the contact's name as soon as the number matches one. The line under it says what
timeslot and color code it will use. `#` changes between talkgroup and private call. OK uses it for now.
PTT before OK sends nothing: `OK or Back first`. In M17 a callsign or `#` group is typed, on today's address page.
The limits are the mode's: 16776415 for DMR, 65535 for P25 and 65519 for NXDN. A wrong number is refused with the limit.

![The Talkgroup List picker and manual entry](navigation-0.17/sheets/talkgroups-240x320i10x5.png)

Other sizes: [160×128](navigation-0.17/sheets/talkgroups-160x128.png),
[DB25-D PRO](navigation-0.17/sheets/talkgroups-160x128-db25d.png),
[160×120](navigation-0.17/sheets/talkgroups-160x120i5.png), [128×64](navigation-0.17/sheets/talkgroups-128x64.png).

### 7.4 Empty, missing and damaged lists

| Case | Next, previous | Picker | Match talkgroup hears |
|---|---|---|---|
| No list on the channel | `No Talkgroup List` | Channel, Type a number, Select contact | The channel's talkgroup and all call |
| An entry that this mode cannot send (section 5.6) | Skipped | Not shown | Skipped |
| The list is empty, or was deleted | The same | The same, title `Talkgroups` | The same |
| The list has only the channel's talkgroup | The same | One row | The same |
| A contact in the list was deleted | Skipped | Not shown | Skipped |
| No contact on the channel | Starts at the list's first | DMR, P25 and NXDN: *Channel* is the list's first, as today. M17 and YSF do not read the list | The list, in DMR, P25 and NXDN |
| No contact and no list | `No Talkgroup List` | *Channel* is what section 5.6 says | The same |
| VFO | `No Talkgroup List` | As with no list. The VFO has none today | The VFO's target |

### 7.5 Match talkgroup, and other modes

- A talkgroup picked for now is heard, with the list. The channel's own talkgroup is not heard then unless it is in
  the list. This is so today. After a reply it is still heard, as #604 has it for its rows.
- **P25 and NXDN** channels have the same list byte. Today both use only its first group, as the transmit talkgroup of a
  channel with no contact. That stays. 0.17 also uses the list for stepping, picking and Match.
  **This can change what a P25 or NXDN channel plays**: with a list on the channel and Match set, it now also plays the
  groups of that list. The release notes must say so.
- **M17 and YSF** records keep the byte and do not read it. M17: the picker has Reply, Channel and Type a number. YSF:
  the keys step the DG-ID.

## 8. The screens

| Display | Radios | Usable pixels | Rows in a list | Folder |
|---|---|---|---|---|
| 240×320 color | DM-32UV, DM-36 | 220×310 | 10 | [240x320i10x5](navigation-0.17/240x320i10x5) |
| 160×128 color | MD-UV380 | 160×128 | 8 | [160x128](navigation-0.17/160x128) |
| 160×128 color | DB25-D PRO, with its own keys | 160×128 | 8 | [160x128-db25d](navigation-0.17/160x128-db25d) |
| 160×120 color | DM-1701 | 150×120 | 7 | [160x120i5](navigation-0.17/160x120i5) |
| 128×64 mono | MD-9600 | 128×64 | 5 | [128x64](navigation-0.17/128x64) |

Each folder has the screens one by one at their real pixel size. [`sheets`](navigation-0.17/sheets) has them enlarged, 2
times for 240×320 and 3 times for the others, with TODAY and PROPOSED above each. To draw them again, run
`docs/crucible/navigation-0.17/mockup/render.sh`. The generator is only in this folder. No firmware or test build uses
it. All callsigns and IDs are fictional.

The DB25-D PRO has sheets for the screens where its keys matter. Its menus and Settings pages are the same as on the
MD-UV380.

The longest legal values were drawn too, to see that nothing important is cut:

![Longest values](navigation-0.17/sheets/longest-160x120i5.png)

Other sizes: [240×320](navigation-0.17/sheets/longest-240x320i10x5.png), [160×128](navigation-0.17/sheets/longest-160x128.png),
[128×64](navigation-0.17/sheets/longest-128x64.png). Three rules come from them:

- A name is cut at its end. Today a long text is cut in the middle (`gfx_text_fit`), which would hide digits of a long
  talkgroup number.
- When the PTT row is too long, an arrow replaces the word `PTT`: `→TG 16776414 CC14 Direct`.
- In a Quick Menu tile, a long number is shown without `TG`, and its dot moves to the tile's name.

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
|Press 0-9  D closes      |              |Satellite: press 0-9     |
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
|PTT TG 3125 TS2 CC1      |              |OK change             Back|
+-------------------------+              +--------------------------+
```

## 9. Quick wins

The three that Dave moved into the core design are in sections 5.2, 5.4 and 6. "Size" is an estimate of flash.
"RadioFoundry" is a search of `c23c3b197`, not a full review. Ranked by value against size.

| Rank | Candidate (guide page) | Crucible today | RadioFoundry | Size | Advice |
|---|---|---|---|---|---|
| 1 | Hold-to-monitor: opens all filters, restores on release (37) | Yes, function *Monitor (hold)* (`core/input/keyassign.c:32`, `core/ui/ui_app.c:1175`). Not a default | No | 0 to 100 | **Take.** Section 4.1 makes it restore the three rows. Leave SK1 as a toggle, and offer it in Settings > Keys |
| 2 | Next/previous talkgroup keys change squelch on FM (30-32) | No | No | 100 | **Take**, with the default keys of section 3 |
| 3 | Scan nuisance skip, for this scan only (39) | Yes, function *Scan skip* (`core/ui/ui_app.c:3612`), and a skip mark per channel (`core/codeplug/codeplug.h:48`) | Yes | 0 to 50 | **Have it, with a hint** (`# skip`) on Home while scanning. New: in a zone or VFO scan it is also on hold P7 of the DB25-D PRO |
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
| | A sign for a temporary talkgroup (27) | An inverted arrow | The arrow | Section 5.2 | In the core design |

For the ones marked "Have it", the only work is a short page in the documentation: *Coming from OpenGD77*. It is the
cheapest item here, and it costs no flash.

## 10. Build stages

### 10.1 What fits

Free flash is from #604's measured table. All sizes of this work are **estimates**, based on the size of the present
functions in a default MD-UV380 build of the baseline: `call_back_key` 288 bytes, `ui_talk_step` 412, `ui_quick_tile`
1,260, `draw_dmr_call` 1,916, `save_channel_job` 280, the Talk & Listen table 864, the Keys table 1,224.

- This work: 6,200 to 12,000 bytes. Last heard: 3,300 to 7,500 bytes. RAM: 300 to 400 bytes, and the least free today
  is 24,164.
- **The DM-32UV, DM-36, DB25-D PRO and all hotspot images have room**, at least 27,000 bytes at the worst estimate.
- **The DM-1701, MD-UV380 and MD-9600 images may not fit.** Appendix D has each image.

**Drops on the DM-1701 and MD-UV380.** Decided (Dave, 2026-12-23). Only two switches may be turned off, in this order,
and each only in an image that does not fit without it:

| Order | Switch | DM-1701 | MD-UV380 | What the user loses |
|---|---|---|---|---|
| 1 | `CONFIG_GPS_SKY` | 6,776 | 6,792 | The GPS sky and signal pages, and the UTM line (`config/features.mk:497`, `core/ui/ui_gps.c`). The page with position, coordinates and time stays |
| 2 | `CONFIG_SIG_TONES` | 4,656 | 4,668 | Settings > Signaling tones: the chains of tones for the start and end of a transmission and the end of a call, on FM and DMR (`config/features.mk:255`). Off on the MD-9600 already |

The sizes are measured in #604.

**What stays, because Satellite needs it:** `CONFIG_FM_TX_TONES`, CTCSS transmit, and the sky plot of the Satellite
tracking screen, which belongs to `CONFIG_SATELLITE_TLE` (`core/ui/ui_satellite.c:535`) and not to `CONFIG_GPS_SKY`. An
image with both drops must pass the Satellite tests of appendix C: the tracking screen draws its plot, an uplink with
CTCSS sends the tone, and the SO-50 arm burst sends 74.4 Hz.

**For information only, not approved:** Battery graph (3,084 and 3,112 bytes), Mode search (2,820 and 2,800), RSSI graph
(1,756 and 1,772), Tone search (1,376 and 1,360), Zone priority (968 and 948). No digital mode and not Satellite is ever
on such a list.

**If a stage does not fit** after the two approved drops, it stops, reports the measured bytes for that image, and Dave
decides. Nothing else is dropped without an answer.

### 10.2 The stages

Each stage is one pull request to `releases/0.17`, complete and useful alone. Each new feature has a switch
(`CONFIG_`), off on the AnyTone boards. This is the only table of what must come first.

| Stage | Contents | Flash (estimate) | Needs before it |
|---|---|---|---|
| 1. PTT rules | The send plan, checks on the right channel, owners, canceled keys, the chosen channel of Quick Watch (section 5.8), the PTT row, **also as a plain line on today's call screen in every mode, in place of `PTT replies`**, the function of section 5.6. Of today's reply window, only the part after a group call stays | 850 to 1,700 | #604 Stages 1 and 2, #602, #603 |
| 2. Names and marks | Talkgroup List rename, dots, the `→TS2` arrow, saving a talkgroup and squelch | 800 to 1,500 | Stage 1, #588, #591 |
| 3. Listen | Three rows, defaults, migration, Monitor key restores | 900 to 1,800 | Stage 1, #590 |
| 4. Mismatch | TS and CC inverse, and the rest of the call screen in section 4.4, the same for NXDN, P25, M17 and YSF | 450 to 900 | Stages 1 and 2 |
| 5. Reply to last | The heard call, the keys, Quick Menu 5, automatic reply off, private question. The DB25-D PRO's new presses, hold 0, hold P4 (Quick Menu until stage 7), hold P7 and the hold `#` rule | 600 to 1,300 | Stages 1 and 4. In Quick Watch: #604 Stage 3 |
| 6. Talkgroup Lists | Picker, manual entry, next and previous keys, P25 and NXDN lists | 900 to 1,700 | Stages 1 and 2 |
| 7. Shortcuts | The list on a held key, assigning, editor rows | 1,200 to 2,200 | Stage 5 |
| 8. Menus | Main menu order, Talk & Listen pages, Recent moves | 500 to 900 | Stage 6, #604 Stage 1 |

**Where the screen shows what PTT sends.** No stage may let PTT use a target that its own screens do not show:

| The operator is on | What shows it | From stage |
|---|---|---|
| Home in every mode and in large text, the VFO, and each side of dual watch | The PTT row | 1 |
| A call that is received, in every digital mode: also in large text, with the monitor open, on either side of dual watch, and while a scan is stopped on it | The PTT line on the call screen | 1 |
| The scan screen, searching or stopped | The `PTT:` line, with the start channel or the held one | 1 |
| Quick Watch | The PTT line, for the channel in use (section 5.1): the chosen channel, else the marked slot's. It is there today, and gets the timeslot and code. With no filled slot: `No slot: add a channel` | 1. A heard call on the slot: #604 Stage 3 |
| The notice after a private call or a call alert | `PTT TG 3100 TS1 CC1` in place of `PTT replies` | 1 |
| Last heard, and today's lists with a row that PTT can use | The `PTT:` line of #604, and the bottom line | 1 |
| FM, on Home, on the call screen, on the scan screen and in Quick Watch | The PTT row, or the `PTT:` line, with the transmit frequency and the transmit tone if one is sent. With Reverse or Talkaround: the frequency and tone that are sent then, with `Reverse` or `Direct` | 1 |
| Any satellite screen while Satellite tracks: the list, the compact and the full view, the passes and the TLE view, **also while another satellite is highlighted** | The name, uplink and tone of the satellite that is tracked. Today they are drawn only when it is also the highlighted one (`core/ui/ui_satellite.c:903`, `:921`). A screen that does not show them refuses PTT | 1 |
| The PA level guide waits for PTT (a bench tool on a computer) | Home shows the FM channel. The guide starts only there: on the same receive and transmit frequency, with no tone (`core/radio/radio_sm.c:2880`). So the carrier is on the frequency that Home shows, and the guide on the computer names the power. Any change to the radio, except the volume, ends the guide's test, and PTT is then an ordinary FM transmission by rules 1 to 3. On another screen, that screen's row of this table counts for the guide too | 1 |
| The new Talkgroup List | The bottom line | 6 |
| A menu, a Settings page, the Listen page, the shortcut list | Nothing, until your own change or a PTT press draws the plan there. PTT uses the target in use, but only when **the plan that is in use now** was drawn: on Home, on the call screen, or there. An older picture does not count. What each press does is in rule 3 | 1, the shortcut list 7 |
| Number entry, or an open question | PTT is refused | 1, the questions 2 and 5 |

Reply (stage 5) and the dots (stage 2) add no place: a reply is shown in the rows above.

**What each half-finished build does**

| After | State |
|---|---|
| Stages 1 to 4, during a call | PTT goes to the target in use, and the call screen shows it as a plain line from stage 1. **Changed from today**, where it answers the caller |
| Stages 1 to 4, after a group call | The reply window is still on by default, as today. The PTT row shows the call's talkgroup while it lasts, with rule 3 at its start and end |
| Stages 1 to 4, after a private call | PTT goes to the target in use. **Changed from today**, where it answers the caller. *Call back* still answers the caller, as a deliberate key. There is no Reply key and no question yet |
| Stages 1 to 5, the lists | PTT on a row of today's talkgroup picker is for one call, as today. New: the bottom line shows the whole PTT row, with the timeslot by section 5.6 |
| Stage 5 | A/B moves to hold Back in this stage, so that no build is without it. Holding SK2 stays Dual watch, and holding mic D stays Talk target. Hold P4 opens the Quick Menu |
| Before stage 6 | P1 and P2 keep their zone jobs |
| Stage 6 without stage 5 | The picker has no *Reply* row |
| Stage 7 | The holds change to Shortcuts. Without stage 6 or stage 3, *Talkgroups* and *Listen* do what section 6 says |
| Before stage 8 | Main menu 8 stays APRS heard |
| Quick Watch without #604's Stage 3 | A **marked slot** starts with its stored values, also when a call was heard there, and Reply says `Not in Quick Watch`, also with a chosen channel. *Talk here* is complete, with the heard values of its row and *Release hold* (section 5.8) |

**The names can ship alone at any time:** the words on the radio, in the editor and in the docs, and the two new CSV
headers. They change no behavior and need no other stage.

**A check of the space comes before the first code.** When #604 is merged, build every image of appendix D, also the
MD-UV380 10 W and MD-9600 images that are not measured yet, and write the free bytes into that table. An image that is
over its limit at that point gets the first approved drop, then the second, and is measured again. Stage 1 starts only
when every image fits. The same check comes before each later stage, and a stage is merged only when every image still
fits. A drop is made only when a measured build does not fit, never on an estimate. #605 (Quick Watch rows) also changes
the space on the MD-UV380.

### 10.3 Host tests

Appendix C has the cases for each stage. The usual checks apply to each one: the new switch off alone and together with
the other new switches, the gallery, `uiFlowTest` flows for each new screen on each display size, and the AnyTone
gallery and image size unchanged except for the renamed text.

### 10.4 Shortest bench check

Into a dummy load, with a second radio. About five minutes for each stage.

| Stage | Check |
|---|---|
| 1 | The channel is on TG 3100. Open the monitor. The second radio calls TG 91. During the call, first read `PTT TG 3100 TS1 CC1` on the call screen, then press PTT: it goes to 3100. After a call that ended by itself, wait a second and press PTT: it goes to 91, as the PTT row shows. In Last heard, press OK on a private call, then PTT on Home: it goes to the channel's talkgroup. Satellite: one tracked uplink with its tone, one SO-50 arm burst, and a listen-only pass, where PTT is refused. Hotspot, where built: one call from the host in each timeslot. Then dual watch with one side receive-only: press PTT on each side while the other is heard. Scan: press PTT at the moment the scan moves on, 10 times. **The second radio never hears a transmission that the screen did not name** |
| 2 | Change power and talkgroup. See the dots. Change channel and come back: both are gone. Change again, hold OK, turn the radio off and on: both are there. Pick a talkgroup that has its own timeslot and see `→TS2` |
| 3 | Second radio on another talkgroup, then timeslot (through a repeater or hotspot), then color code. Open only the matching row each time: heard. Close it: not heard. **Do the color code check on one HR_C6000 and one HR_C7000 radio: five calls heard from the start, then five calls joined late, counted apart** |
| 4 | The same three calls. Only the item that differs is inverse. Look at the MD-9600 in daylight |
| 5 | Receive a call on another talkgroup. Press PTT: it goes to the channel's. Press SK2, then PTT: it goes to the heard one. Wait two minutes and try again. Change channel and back: the channel's. Repeat once each in P25, NXDN, YSF and M17. MD-9600: the same with mic D. DB25-D PRO: the same with hold 0, and then each of P4 to P7, press and hold, on Home and in a menu. Hold P7 on a scan stopped on a call, and press PTT at once: refused, then one second later it goes to the channel on the screen. A private call: PTT is refused until OK. Then hold PTT on a DMR channel and press the Reply key: nothing changes |
| 6 | Step through a list and around. Type a number. Transmit on each |
| 7 | Hold the Shortcuts key, release, press 1, 20 times. The scan starts each time, and never a reply. **Watch the second radio: nothing is transmitted.** MD-9600: with one hand. Then press a number with D still held, and write down what the radio reads. DB25-D PRO: pull the programming cable in and out while P4 is held |
| 8 | Find Zones, Mic gain and Satellite without help |

### 10.5 Upgrade, downgrade and files

| Item | Upgrade | Older firmware afterwards | Old editor, CSV, qdmr |
|---|---|---|---|
| Automatic reply | "From the codeplug" is also the value of a radio that was never changed (`core/settings/settings.c:123`), and the two cannot be told apart. Both become **Off**, on radios with a Reply key. A time of 0 to 30 s that the user set stays, but a private call still asks. The release notes say so | Reads its own value, which was not rewritten. It behaves as before | Not in files |
| Listen defaults | A new byte has the three rows, and the number of the save that it belongs to. When that is not the newest save, the byte is not used, and *Monitor by default* decides: On is all open, Off is all Match | Sees only *Monitor by default*: On when all three rows are open, else Off. **Any setting that is saved there makes the new byte invalid.** See below | Not in files |
| Shortcuts | No record: the defaults | Keeps the record and does not use it (`core/codeplug/codeplug_kv.c:265`) | An old editor that reads, edits and writes the radio keeps the record (`site/static/js/codeplug/channelmodes.js:319`). Writing an **older backup file** is something else: it replaces the whole codeplug, with the shortcuts it had then. CSV and qdmr have no shortcuts. An import leaves those of the open codeplug and creates none |
| Talkgroup Lists | Names only | No change | No change. New CSV headers are read by the new editor only |
| Default keys | New defaults for keys that were never assigned | The old defaults come back | No change |
| Channels | Nothing is written until OK is held | No change | No change |

**The limit of the Listen defaults.** Older firmware saves only the parts of the settings that it knows
(`core/settings/settings.c:187`, `:527`). The layout and the place of every setting of today stay the same, so that it
can read them. The new byte can stay behind in flash after such a save. It is tied to the save that it was written with,
as the VFO memory is today (`core/settings/settings.c:831`), so an old byte never brings back an old mix. After such a
save only *Monitor by default* is left, and it decides at the next upgrade:

| Before the downgrade | Nothing saved there | Some other setting saved there | *Monitor by default* turned On there | *Monitor by default* turned Off there |
|---|---|---|---|---|
| All three on Match | The same | All on Match | **All open** | All on Match |
| All three open | The same | All open | All open | **All on Match** |
| Any mix, for example only the color code open | The same | **All on Match** | **All open** | **All on Match** |

So a mix is lost after any save there. What comes back is all Match, or all open if you turned the old monitor on
yourself. PTT is not affected in any case. A user who only upgrades never sees this. A format that survives would need a
second record in the codeplug's own area, read and kept in step at each start. That is more flash and one more place for
the same setting, for a rare case. The release notes state the limit (question 1 in section 12).

## 11. What is not verified

| Subject | State |
|---|---|
| Any size of this work | Estimate. No code was written |
| The sum of #604's costs and drops | #604's own estimate |
| Two keys at the same time on the MD-9600 microphone | Not known. The design does not need it. Stage 7 bench check |
| MD-9600 mic D, press and hold | The key was read correctly on a radio on 2026-11-02 ([hardware](../spec/hardware-md9600.md) 9.3). The new jobs are not built |
| An MD-9600 microphone without a number pad | That it has no D is inferred. None was tested |
| Any color code on the air with only that row open | The chip behavior is in the specs from earlier bench work. The combination of rows is new |
| The DB25-D PRO's new key jobs | Checked in the code only. No radio was used |
| Whether Dave's P6 and P7 assignments are on the press only | Not known. Section 3.4 covers the press. If the holds are assigned too, they also stay |
| That 0.5 s is enough for the screen to follow a key, on each radio | #604's figure, not measured |
| Which menu entries are used most | Judgment, no data |
| RadioFoundry's quick-win features | Found by name in its code, not read line by line |
| OpenGD77 itself | Only the guide was read. No radio with it was used |
| Presses "after" | Counted on the design, not in a build |
| Texts at the longest translation | Not checked. English is the only language in Crucible's releases |

Open pull requests that touch the same places: #604, #591 (dual watch saves), #590 (FM Quick Monitor), #588 (Quick Menu
Tone), #602 (PTT), #603 (DMR data when the target changes), #605 (Quick Watch rows). Section 10.2 says which stage needs
which.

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
| 6 | Space on the DM-1701 and MD-UV380 | The GPS sky plot goes first, then Signaling tones if needed, only in an image that does not fit. The switches are `CONFIG_GPS_SKY` and `CONFIG_SIG_TONES`. The FM tones, CTCSS transmit and the Satellite tracking plot stay |
| 7 | P25 and NXDN channels with a list | They play every group in the list. The release notes say so |
| 8 | DB25-D PRO microphone, for everyone | P4 press Quick Menu. P5 press and hold for the user to assign. P6 OK, press and hold. P7 press Back. Accepted with the holds: P4 opens the shortcut list, P7 skips when a zone or VFO scan is stopped on a call, says `Nothing to skip` while it searches, and goes Home when no scan runs and in Quick Watch |
| 9 | PTT on a selected Talkgroup List row | It keeps that talkgroup until you leave the channel, the same as OK |

Repeater reverse on P6 and Talkaround on P7 are the assignments on Dave's own DB25-D PRO, not a decision for everyone.
The second revision had this wrong.

**Questions for Dave**

| No. | Question | Recommended answer |
|---|---|---|
| 1 | Suppose that you set a mix of the three Listen defaults, for example only the color code open. You go back to an older firmware, save some other setting there, and update again. The mix is then lost, and all three are on Match. If you turned the old *Monitor by default* on there, all three are open. Is it acceptable to lose the mix? | **Yes.** All open and all Match come back, unless you change the old monitor setting yourself. PTT is not affected. Keeping the mix costs flash for a rare case (section 10.5) |
| 2 | In Quick Watch you select *Talk here* on a station in Last heard, and its channel is in none of the five slots. Should PTT then use that channel, or always the marked slot? | **That channel**, until you move the marker or select *Release hold*. The PTT line names it all the time. It is what "Talk here" says. The other answer is safe too, but then the action only listens (section 5.8) |

## Appendix A. Changes of owner

"Own" is the channel's own talkgroup, timeslot and code. Where a row names no channel, it is about the channel in use
(section 5.1), so in Quick Watch about the chosen channel if there is one. Power, squelch and the *Listen* rows go back
to the channel's values in the rows that change the channel in use or select it again (A1, A2, A18, A27a to A27c, A30,
A32, A33, A33a, A36, A37 on another channel, A39 to A42, A46 to A46c, A47, A49 and A51a without dual watch, A52, A54 and
A58, in dual watch only on the side that changes) and with Back on Home (A3). A row that only replaces the target does
not change them.

"From" is the first stage in which the row is true, and the stage that tests it first. #604's Stages 1 and 2 are there
before stage 1. Its Stage 3 can come before or after, so a row that needs two stages starts with the later one. **Until
stage 2, Home has no dots.** Where the last column says "dot", the tests of stage 1 check the PTT row, and from stage 2
they check the dot too. The list was made from the requests that the radio core accepts (`radio_req_type_t`,
`core/radio/radio_sm.h:213`) and from what it changes by itself.

**By the operator, on a channel**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A1 | 1 | Any | Another channel by the knob, a number, a zone, a list, a shortcut, a computer | Own of the new channel | No dots |
| A2 | 1 | Any | The same channel selected again | Own | `Changes undone: TG 3100` |
| A3 | 1 | Any | Back on Home, when nothing before it in the order is open | Own | `Changes undone: TG 3100` |
| A4 | 1 | Any | OK on a talkgroup in the list or on a contact, a typed number and OK, or the *Call back* key | Picked. On the row *Channel*, or *Call back* again for the same call: own | Dot. When own: no dots |
| A5 | 1 | Any | The next or previous talkgroup key on Home | Picked, or own when the step comes back to the channel's talkgroup | Dot |
| A6 | 1 | Any | A move in the Talkgroup List | No change. The row is a candidate. The same in the other lists | The bottom line shows the row's PTT row |
| A7 | 1 | Any | Back from the list | No change | |
| A8a | 6 | Any | PTT on a row of the Talkgroup List, or of the contact list opened from it, and the transmission starts | Picked, as A4 | The list closes. Dot |
| A8b | 1 | Any | PTT on a row of another list, until stage 6 also of today's picker, and the transmission starts. DMR | One call. When it is over: own | The bottom line before. Rule 3 when it is over |
| A9 | 1 | Any | PTT on a row of any list, refused | No change | The reason. The list stays open |
| A10 | 1 | None, Picked | Timeslot or code set by hand | Picked, by section 5.3: the target in use, and the other value, stay | Dot on each value set by hand |
| A11 | 1. Reply: 5. Slot: #604 Stage 3 | Any other owner | The same | Picked, by section 5.3: Own with only the new value | Dot on that value only |
| A12 | 1 | Any | Timeslot by hand on an SFR channel | No change | `Fixed by SFR` |
| A13 | 1 | Any | Mode changed for now, or found by Mode search and accepted | Own, in the new mode | Dot on the mode |
| A14 | 1 | Any | Bandwidth, squelch or a tone changed, also by Tone search | No change. The plan has the new tone or bandwidth | Dot on that value |
| A15 | 1 | Any | Talkaround or Reverse | The owner stays. The plan's frequency changes | `Direct` or `Reverse` in the PTT row |
| A16 | 1 | Any | The settings of P25, NXDN, YSF or M17 changed, for a channel that uses the radio's default | The owner stays. The channel's own value under it is the new one | As after any key press |
| A17 | 1 | Any | The channel copied to the VFO | The VFO's own. The channel's own values and a picked talkgroup are copied, as today. A reply, row, slot or jump is not | No dots |
| A18 | 1 | VFO, any | Frequency, transmit frequency, SFR role or mode changed, or A/B. In dual watch, A/B is A28 | The VFO's own | No dots |

**Reply, Last heard and dual watch**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A19 | 5 | Any | Reply to a group call | Reply | Dots on all values taken |
| A20 | 5 | Any | Reply to a private call | No change until OK, then Reply | The question. PTT is refused |
| A21 | 5 | Automatic | Reply on the same call | Reply. The seconds go away | Dots |
| A22 | 1 | None, Automatic | A group call on the channel in use ends by itself, automatic reply on | Automatic. For the same talkgroup only the time starts again | Dot and seconds. A new talkgroup: rule 3 |
| A22a | 1 | Any | A call is received, or your PTT cuts it off | No change | The call screen |
| A22b | 1 | Any | A group call on another channel ends: another slot of Quick Watch, or the other side of dual watch | No automatic reply, also when talk back or the marker selects that channel in the same turn (section 5.5). That selection itself is A29 or A42 | |
| A23 | 1 | Any other | A group call ends, automatic reply on | No change. Automatic never replaces a deliberate choice | |
| A24 | 1 | Automatic | The time ends | Own | Rule 3 |
| A25 | 1 | Any | In Last heard, a row is highlighted (#604) | Row, with the values of section 5.6. A row that cannot be answered: PTT is refused | `PTT:` line in the list |
| A26 | 1 | Row | The list closed, 30 s, or the row gone | Own | By itself: `Row timed out`, rule 3 |
| A27a | 1 | Any | In Last heard, OK on a group call that can be answered | Jump, on that row's channel, with the values of section 5.6 | Dots |
| A27b | 1 | Any | In Last heard, OK on FM, a private call, an all call, a call with no target, a code that cannot be answered or is not known, or a timeslot that is not known through a repeater | Own of that row's channel. No owner | No dots |
| A27c | 1 | Any | In Last heard, *Reply privately*, for a call that can be answered | Jump, with the caller as private target and the values of section 5.6 | Dots, and the caller in the PTT row |
| A27d | 1 | Any | In Last heard, OK or *Reply privately*, and the channel was deleted, edited or moved, or the VFO changed | No change: nothing is tuned, and the row stays highlighted. When the list closes: A26 | `Channel changed` |
| A28 | 1 | Any | Dual watch side changed by the operator | That side's own record | That side's values |
| A29 | 1 | Any | Dual watch talk back selects the other side (a setting, off by default) | That side's own record | By itself: rule 3 |
| A30 | 1 | Any | A side's channel changed | Own for that side. The other side is kept | |
| A31 | 1 | Any | The watch stops | No change: the selected side stays the channel in use, with its record, as today. The other side's record ends | That side's values |

**Scan and Quick Watch**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A32 | 1 | Any | A scan starts | Own of the start channel | Scan screen, `PTT:` line |
| A33 | 1 | Scan | It stops on a call | Own of the held channel. While it is held, all rows of this appendix count there: *Call back* and a pick (A4), a value by hand (A10, A11), Automatic (A22) | Rule 3. The `PTT:` line has each change |
| A33a | 1 | Scan held, any | It moves on by itself | Own of the start channel. Everything that was set for now on the held channel ends | Rule 3 |
| A33b | 1 | Scan held, any | It looks at the priority channel for a moment and comes back | No change: the held channel stays in use, and PTT tunes back to it. **Changed from today**, where PTT in that moment goes to the start channel (`core/radio/radio_sm.c:10323`). If the scan stops there on a call: A33 | No change |
| A34 | 5 | Scan held on a group call | Reply | The scan ends. Reply on the held channel | Dots |
| A35 | 5 | Scan held on a private call | Reply, then OK | The scan is held during the question, then as A34 | The question |
| A36 | 1 | Scan held on a call, zone or VFO scan | Scan skip | Own of the start channel | Rule 3 |
| A37 | 1 | Scan | The operator stops it with the scan key or Back | The radio stays on the channel that it is on, as today. Held: no change. Searching: own of that channel | Home, with that channel |
| A37a | 1 | Scan | OK in the scan's own list of channels heard opens Last heard (#604) | No change, and the scan goes on. Then a row there is A25 to A27d: a jump ends the scan, and a refused one changes nothing | Last heard |
| A38 | 1 | Scan | PTT, and the transmission starts | No change. The scan ends on the channel in use, held or start, and the plan that was shown is sent (section 5.1, rule 1) | The transmit screen |
| A38a | 1 | Scan, dual watch, Quick Watch | PTT is refused | No change. The scan or watch goes on, and the press is used up | The reason |
| A39 | 1 | Any | Quick Watch starts or ends | Starts: own of the marked slot. Ends: own of the channel that is then selected | Rule 3 if it ended by itself |
| A39a | 1 | Quick Watch | No slot is filled any more | No channel in use, and a chosen channel ends too. PTT is refused until a slot is added (then own of it) or Quick Watch ends (A39) | The Empty view, `No slot: add a channel` |
| A40 | #604 Stage 3 | Quick Watch | The marker is moved by hand (#604 Stage 3), and the newest group call heard on that slot can be answered | Slot, with the values of section 5.6 | The marked slot's PTT row |
| A41 | 1 | Quick Watch | The marker is moved by hand: no group call heard on that slot, the newest one cannot be answered, or before #604's Stage 3 | Own of the marked slot, its stored values | The same |
| A42 | 1 | Quick Watch | Auto moves the marker | Own of the marked slot, its stored values | Rule 3 |
| A43 | #604 Stage 3 | Slot | 30 s without activity | Own of the marked slot. The marker stays | Rule 3 |
| A44 | 1 | Quick Watch | The receiver goes to another slot to listen | No change | |
| A45 | 5 and #604 Stage 3 | Quick Watch | Reply (after #604's Stage 3) | Reply, with a call heard on the channel in use and on that channel: the chosen one if there is one, else the marked slot's. No such call: no change (section 5.5). Quick Watch is on Hold, so Auto does not move the marker | Dots, `Hold` |
| A46 | 5 and #604 Stage 3 | Quick Watch, Reply, with no chosen channel | The marker is moved by hand | As A40 or A41 | |
| A46a | #604 Stage 3. For Reply also 5 | Quick Watch, Slot or Reply | *Release hold*, with no chosen channel | Own of the marked slot | The marked slot's PTT row |
| A46b | 1 | Quick Watch | *Talk here* on a row of Last heard | The chosen channel of section 5.8: Jump, or own of that channel. No change when that section refuses it | That channel's PTT row, `HOLD` |
| A46c | 1 | Quick Watch, with a chosen channel | The marker is moved by hand, *Release hold* or *Clear slot* | The chosen channel ends (section 5.8). Then the marked slot, as A40, A41 or A46a, or refused. *Clear slot* on the last filled slot: A39a | The PTT row of the channel that is then in use, or the reason |

**By itself, or by another function**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A47 | 1 | Any | The channel is edited or deleted, or a codeplug is loaded | Refused until a channel is selected | `Channel changed` |
| A48 | 1 | Any | Zone changed, the same channel record stays in use | No change | |
| A49 | 1 | Any | Satellite tracking starts | PTT uses the satellite's uplink and tone (section 5.1). Dual watch waits, and the record of each side and the selected side are kept. Without dual watch no owner is kept, and a scan or Quick Watch ends, as today | Satellite screen |
| A50 | 1 | Satellite | Doppler step | No change, and no new plan | The frequency |
| A51a | 1 | Satellite, without dual watch before it | Tracking ends | Own of the channel from before | Drawn before PTT is allowed. If tracking ended by itself: rule 3 with its full second |
| A51b | 1 | Satellite, with dual watch that waits | Tracking ends, or is refused at its start | Dual watch goes on. The side that was selected is in use again, with its kept record, so a picked target stays. The other side has its own | The same |
| A51c | 1 | Satellite, any | You select another channel, or start a VFO scan | Tracking ends, and that action's own row counts: A1, or A32. In dual watch A30: the other side keeps its record | As in that row |
| A52 | 1 | Any | Roaming selects another site | Own of the new channel | Rule 3 |
| A53 | 1 | Any | Hotspot or the SFR repeater role starts | PTT is refused | Its screen |
| A54 | 1 | Hotspot or repeater | It ends | Own | |
| A55 | 1 | Any | APRS, a DMR data message, a WIRES-X command or a debug link detour uses the radio for a moment | No change. A record is used only on the channel it was made for. A command that has to end a scan or a watch does so as today. If another channel is then in use: own of that one | |
| A56 | 1 | Any | The operator's PTT starts a transmission | No change of the target, except A8a and A8b. A scan ends: A38. Other transmissions: A55 | |
| A57 | 1 | Any | A transmission ends | No change. Only when it was the operator's own, to the talkgroup of Automatic, the time of Automatic starts again (section 5.5) | |
| A58 | 1 | Any | The radio is turned off or restarts | Own | |

Monitor, squelch, volume, power, beeps, the microphone test and the *Listen* rows change no target and no owner.

## Appendix B. What the operator's PTT does in every state

Rules 1 to 7 apply to each row, and every heard value goes through the function of section 5.6. "The channel" is the
channel in use, and which one that is stands only in the table of section 5.1. "The target in use" is the plan on the
screen: Own when nothing was changed. A refusal always has a message (`tx_check()`, `core/radio/radio_sm.c:2741`).
"From" is the first stage in which the row is true. Before it, the state does not exist or is as today, with rule 1.

| State | From | PTT sends to |
|---|---|---|
| Idle, nothing changed | 1 | The channel's talkgroup, timeslot and code |
| Idle, a talkgroup picked, typed or stepped | 1 | That talkgroup, on the timeslot and code shown |
| A timeslot or code was set by hand, after any owner | 1. After Reply: 5. After Slot: #604 Stage 3 | The plan of section 5.3, as the PTT row shows |
| During a call, and Reply was not pressed for it | 1 | The target in use from before the call. The call itself does not change it. **Changed from today**, where PTT answers the caller. The call screen says so from stage 1: `PTT TG 3100 TS1 CC1`. Busy lockout still refuses where it is set. When your transmission ends, no automatic reply starts for the call that it cut off |
| After a group call on the channel in use that ended by itself, automatic reply on, no other owner | 1 | The call's talkgroup for the time set, on the same timeslot and code as before the call. The PTT row shows it. In the first second after it starts or ends: refused. Until stage 5 this is the default |
| After a group call on another slot of Quick Watch or on the other side of dual watch | 1 | The target in use, on the channel in use |
| After a group call, automatic reply off, Reply not pressed | 5 | The target in use. **Changed from today**, where it is the caller's talkgroup for about 10 s |
| After a private call to you | 1 | The target in use. The call itself does not select its caller, only *Call back* or a reply does. **Changed from today** |
| All call received | 1 | The target in use |
| The *Call back* key was pressed | 1 | The talkgroup or caller that it took, from a call on any channel, as today. It is sent on the channel in use, when the PTT row shows it |
| Reply set | 5 | The values that section 5.6 makes from the call in that mode, until the channel changes |
| *OK to reply privately* is open | 5 | Refused: `OK or Back first`. After OK and a new press: the caller |
| Talkgroup List open, nothing moved | 6 | The target in use, also when it is not in the list. The bottom line shows it |
| Talkgroup List open, a talkgroup row selected | 6 | That row's talkgroup, timeslot and code, all three as the bottom line shows them. It then stays as after OK |
| Today's talkgroup picker, a row highlighted | 1 to 5 | DMR: that row's target for one call, with the values of section 5.6, as the bottom line shows. Other modes: the target in use, as the bottom line shows |
| Contacts, Find, Recent, Messages or a caller's actions, a row highlighted | 1 | The same, also after stage 6 |
| After that one call, in the time that follows it | 1 | The same target, as the PTT row shows. Then the channel's own, and in the first second of that: refused |
| Talkgroup List, on *Reply*, *Type a number...* or *Select contact...* | 6 | Refused: `OK first` |
| A number being typed | 1 | Refused: `OK or Back first`. **Changed from today**, where the digits are ignored |
| A question about saving is open | 2 | Refused: `OK or Back first` |
| Last heard open, no row highlighted | 1 | The target in use |
| Last heard, a group call that can be answered, or an FM row, of the channel in use | 1 | The values of section 5.6, as the `PTT:` line shows |
| Last heard, any other row | 1 | Refused, with the text of #604 section 3 |
| On Home, after OK in Last heard on a group call that can be answered | 1 | That call's values by section 5.6, on its channel, until the channel changes |
| On Home, after OK in Last heard on FM, a private call, an all call, a call with no target, a code that cannot be answered or is not known, or a timeslot that is not known through a repeater | 1 | That channel's **own** stored values. Nothing is taken from the call |
| On Home, after *Reply privately* in Last heard | 1 | The caller, with the values of section 5.6, on that channel |
| After `Channel changed` in Last heard | 1 | On the row: refused. After the list is closed: the same channel as before, with its own target |
| Listen page, menus | 1 | The target in use, if its plan was drawn since it last changed. If not: this press draws it and sends nothing. A fresh press sends it after the full second (section 5.1, rule 3) |
| Shortcut list open | 7 | The list closes. Then the same as in a menu |
| Any other key held | 1 | The target in use. PTT cancels the key |
| Listen rows open, monitor open | 1 | The target in use. What is heard never changes PTT |
| Quick Watch, with a chosen channel after *Talk here* | 1 | The chosen channel, with the plan of section 5.8, also when the marked slot cannot be used. If the chosen channel itself cannot be used, the row that refuses it wins. The four rows after the next one are for Quick Watch with no chosen channel |
| Quick Watch, with a chosen channel, Reply set | 5 and #604 Stage 3 | The chosen channel, with the values of a call heard on it. With no such call: as before the key. Never a call of the marked slot, and never on its frequency |
| Quick Watch, marker moved by hand, and the newest group call heard on that slot can be answered | #604 Stage 3 | The marked slot's channel, with the values of section 5.6, for 30 s. Then, and after *Release hold*, its stored values. After another change on it: the target in use |
| Quick Watch, any other marker, also one that Auto moved | 1 | The target in use, on the marked slot's channel. It starts with the slot's stored values. In the first second after Auto moved it: refused |
| Quick Watch, Reply set | 5 and #604 Stage 3 | The marked slot's channel, with the reply's values |
| Quick Watch, marked slot empty, deleted or not tunable | 1 | Refused |
| Quick Watch, no slot filled | 1 | Refused: `No slot: add a channel`. After you leave it: the selected channel, with its own target |
| Quick Watch, and the chosen channel was edited, deleted or cannot be tuned | 1 | Refused, with the reason. Never the marked slot |
| Quick Watch, a row of another channel than the one in use highlighted in Last heard. With a chosen channel, that is also a row of the marked slot | 1 | Refused |
| Dual watch | 1 | The target in use, on the selected side, also while the other side is heard. If the radio cannot tune to it: refused |
| Dual watch, the first second after talk back selected the other side | 1 | Refused |
| Scan, stopped on a call, also during a look at the priority channel, and in the wait after it | 1 | The target in use, on the held channel, as the scan screen shows it. So after *Call back*, a value set by hand or an automatic reply, that one. The scan ends there |
| Scan, searching | 1 | The target in use, on the start channel, as the scan screen shows it. The scan ends there |
| Scan, and PTT is refused: busy, receive-only, or by the transmitter itself | 1 | Nothing. The scan goes on, also while the key is still held. **Changed from today**, where a refused PTT also ends the scan (`core/radio/radio_sm.c:10324`) |
| The refused key is still held, and the scan stops, the channel becomes free, or the second of rule 3 ends | 1 | Nothing, until PTT is released and pressed again |
| Scan, the first second after it stopped, went on or skipped | 1 | Refused, and the new target is shown |
| SFR user or extended range | 1 | The target in use, with the values of section 5.6 |
| SFR repeater role | Today | Refused |
| Satellite, tracking, also while another satellite is highlighted | 1 | The uplink and tone of the tracked satellite, corrected for Doppler. Nothing that is set for a channel changes that. Reply says `Nothing to reply to on FM` |
| After Satellite, without dual watch before it | 1 | The channel from before, with its own target (A51a) |
| After Satellite, with dual watch before it | 1 | The side that was selected, with the plan that it had before, also a picked target (A51b) |
| Satellite, a pass that can only be received | Today | Refused |
| Satellite, while the SO-50 arm burst is sent | Today | The burst goes on. PTT does nothing until it is pressed again |
| Hotspot | Today | Refused |
| Receive-only, transmit inhibited, no transmit frequency, out of band | 1 | Refused, with today's message. Reply can be set, but PTT stays refused |
| The channel was edited or deleted | 1 | Refused: `Channel changed` |
| A digital start waits for the permit tone, and the channel or frequency changes | 1 | The plan of the press, or nothing. PTT released while it waits: nothing |
| VOX, a computer, Bluetooth, the 1750 Hz key | 1 | The same as the PTT key. VOX does not start at all when PTT would be refused |
| PTT released, transmission ending | 1 | The target stays locked until the end of the transmission. PTT again: the same transmission goes on, or a new one starts with all checks (appendix E) |
| Emergency (off in Crucible releases) | Today | Its own channel and target |

## Appendix C. Host tests for each stage

"Asserts the plan" means: the transmit hook of #604 checks channel, frequency, target, type, timeslot and code, or that
nothing was sent. Each row of appendices A, B and E has at least one test.

**When a row is tested.** For the first time in the stage of its "From" column, and in every stage after that. A row
that ends with a later stage ("1 to 5") is tested until then. A row that needs #604's Stage 3 is tested by the pull
request that comes last. In appendix E, the operator's sources are tested with appendix B, one press that is sent and
one that is refused for each source, and all others in "1, not the operator". Both are stage 1.

**Heard DMR calls, the sets of values.** SFR user and extended range: inbound TS1 CC1, a call to TG 91 heard as the
repeat on TS2 CC7. The plan is TG 91 TS1 CC1 with the inbound sync. Direct: the channel has TS1 CC1, the call is heard
on TS2 CC7. The plan is TG 91 TS1 CC7. Refused, and only tuned by OK: a code that is not known, a timeslot that is not
known through a repeater, and on SFR a code that is neither CC1 nor CC7. Each set goes through every place that offers
it, as a group and as a private call, and checks both the PTT row and the plan:

| Place | Stage |
|---|---|
| Last heard: a highlighted row, OK, *Reply privately* | 1 |
| Quick Watch, *Talk here*: the group calls. A refused one, or a private call, gives Own of the channel | 1 |
| Quick Watch, a slot marked by hand | #604 Stage 3 |
| Reply, Quick Menu 5, and a private reply after OK | 5 |
| Reply in Quick Watch, on the marked slot and on a chosen channel | 5 and #604 Stage 3 |
| The picker's *Reply* row | 5 and 6 |

**Chosen DMR targets, the set of values.** One contact, TG 91 with its own TS2, on four channels with TS1 CC1:

| Channel | The plan |
|---|---|
| Memory channel through a repeater, and direct | TG 91 TS2 CC1 |
| The VFO | TG 91 TS1 CC1 |
| SFR user, inbound TS1 CC1 | TG 91 TS1 CC1, with the inbound sync |

- **Stage 1:** today's picker and Contacts, by PTT on the highlighted row and by OK.
- **Stage 6:** the Talkgroup List, the step keys and a typed number.
- A second contact with TG 91 and its own TS1 is in the same list. On the memory channel each of the two rows gives its
  own timeslot, also when TG 91 is the target in use already. Typed: the one stored in the channel. On a channel whose
  own contact is one of the two, a typed 91 gives that contact's timeslot. The same when it is the own contact only as
  the first group of the channel's list.
- TG 92 is in exactly one contact, with its own TS2. On the memory channel a typed 92 gives TG 92 TS2 CC1, and so does a
  row for 92 in Recent, in Messages or in a caller's actions. A private call to the number 92 does not use that contact:
  TS1.
- The highlight moves from one row to the other, and the screen still has the picture of the first: PTT waits (rule 3),
  and never sends the first row's values. The same when the channel changes between the four.

**Automatic keeps the channel's own timeslot, the set of values** (stage 1). A memory channel through a repeater has TS1
CC1 stored. Its contact is TG 3100 with its own TS2. TG 91 is in its Talkgroup List, with no timeslot. Automatic reply
is on. A group call to TG 91 on TS2 CC1 ends by itself. Each row checks both the PTT row that was drawn and the plan of
a PTT press:

| When | Shown and sent |
|---|---|
| Before the call, and during it | TG 3100 TS2 CC1 |
| The first second after the call | TG 91 TS2 CC1 shown. PTT is refused |
| After it, while the time runs | TG 91 TS2 CC1 |
| After your own transmission to TG 91, for the full time again | TG 91 TS2 CC1 |
| The first second after the time ends | TG 3100 TS2 CC1 shown. PTT is refused |
| Later | TG 3100 TS2 CC1 |

- The same results when TG 91's contact has its own TS1, and when the call was heard on TS1 with the monitor open.
- In the VFO with TS1 the timeslot is TS1 in every row, and for an SFR user it is the inbound one, with its sync.
- The other candidates on this channel, for contrast: *Call back* gives TG 91 TS1, and so does TG 91 picked in the list.

**A value set by hand, the set of values** (section 5.3). The channel is a memory channel through a repeater with TG
3100 TS1 CC1, and TG 3100 has no timeslot of its own. The old plan is from a call to TG 91 heard on TS2 CC7:

| The old plan | Then set | Shown and sent | Then set | Shown and sent | Then pick TG 93 |
|---|---|---|---|---|---|
| TG 91 TS2 CC7 | Timeslot 1 | TG 3100 TS1 CC1 | Color code 5 | TG 3100 TS1 CC5 | TG 93 TS1 CC1 |
| TG 91 TS2 CC7 | Color code 5 | TG 3100 TS1 CC5 | Timeslot 2 | TG 3100 TS2 CC5 | TG 93 TS1 CC1 |

- In stage 1 the old plan comes from a jump, by OK in Last heard and by *Talk here*. In stage 5 also from Reply, and
  with #604's Stage 3 from a marked slot.
- One call to TG 91, and Automatic with TG 91, each with both edits: TG 3100, with only the new value.
- TG 93 picked, then both values set in either order: TG 93 with both.
- TG 3100 with its own TS2, and the call heard on TS1 CC7: color code 5 gives TG 3100 TS2 CC5.
- The VFO: the new value is stored in the VFO, and the other one is the VFO's. SFR user: timeslot 1 or 2 changes
  nothing, and the old plan stays. Color code 5 gives TG 3100 with the inbound timeslot and CC5.

***Talk here*, the set of cases** (section 5.8, stage 1, each with and without #604's Stage 3 in the build). Slot 1 is
marked and has channel A, TG 3100 TS1 CC1. Channel B is in no slot. The screen that was drawn is checked with the plan:

| Case | Shown and sent |
|---|---|
| B is a DMR channel, and the row is a call to TG 91 on TS2 CC7 | B, TG 91 TS2 CC7 |
| B is an FM channel | B, its frequency and tone |
| The row is a private call, an all call or a call with a code that is not known | B, its own target |
| The channel is in slot 3 | Its channel, with the same rule. The marker is on slot 3 |
| Quick Watch was on Auto, and a call comes on slot 2. Or the receiver has gone on to the slots. Or #604's 30 s pass | No change: B |
| Slot 1 is cleared by a computer while another slot is filled, or its channel is deleted | No change: B |
| The marker is moved to slot 2, or the number 1 is pressed. PTT is pressed before and after the new line is drawn | The plan of that slot. PTT waits for the picture, and never sends on B |
| *Release hold*, which is offered in each build, also with slot 1 empty. Or *Clear slot* on slot 3, while another slot is filled | A, TG 3100 TS1 CC1. With slot 1 empty: refused |
| *Clear slot* on slot 1, with slot 2 filled | The marker goes to slot 2: its own plan |
| *Clear slot* on the only filled slot | The Empty view. Refused: `No slot: add a channel`. After you leave Quick Watch: the selected channel, with its own plan, and nothing of B |
| *Release hold*, or a move of the marker, and the channel of the marked slot is deleted or cannot be tuned | Refused |
| The row's channel was edited, moved or deleted before *Talk here* | `Channel changed`. A as before, and the marker and Hold too |
| B cannot be tuned at *Talk here* | The reason. A as before, with its own target and not TG 91 |
| B is edited or deleted afterwards, or cannot be tuned at PTT. Also while PTT is held, and when another channel gets B's number | Refused, until a new press on a valid plan. Never A |
| *Talk here* on another row | That row's channel. Nothing of B |

If Dave's answer to question 2 is "always the marked slot", the cases with B in no slot are these instead:

| Case | Shown and sent |
|---|---|
| *Listen here* on B, in no slot | A, TG 3100 TS1 CC1. Refused when slot 1 cannot be used |
| *Talk here* on slot 3 with TG 91 TS2 CC7, then *Listen here* on B | No change: slot 3, TG 91 TS2 CC7. Nothing of B |
| *Talk here* on slot 3, then a computer clears slot 3 | Refused, until the marker is on a filled slot |
| *Talk here* on slot 3, then a computer puts another channel in slot 3 | Own of that channel, after rule 3 |

**The channel in use, the set of cases** (section 5.1, stage 1). Quick Watch is on Hold, slot 1 is marked and has
channel A, and a call to TG 91 plays on slot 2, on another frequency. Each case is run again with channel B chosen by
*Talk here*, where B takes the place of A, and in dual watch with side A selected and the call on side B:

| Then | Shown and sent |
|---|---|
| The step key, OK on a talkgroup, a timeslot or code by hand, power | The new value, on A |
| *Call back*, during the call on slot 2 or after it | A, TG 91 TS1 CC1, on A's frequency. PTT waits until this is drawn. A second press: A, TG 3100 TS1 CC1 |
| The call ends, with automatic reply on | No change: A, with the target from before |
| Hold OK | The change is saved in A. The channel of slot 2 is the same byte for byte |
| From stage 4: the call screen | TG 91 is inverted, and the PTT line names A |
| From stage 5: the call screen on 240×320 | No `SK2 replies to this call` |

Automatic reply is on in these cases too. The end of the call is compared with the channel in use at that moment:

| Case | Shown and sent |
|---|---|
| Quick Watch on Auto: a call to TG 91 on slot 2 moves the marker there, and then ends by itself | Slot 2's channel, TG 91, with that channel's own timeslot and code. In the first second: refused |
| The call on slot 2 ends, and the marker moves to slot 2 in the same turn | Slot 2's own plan. No automatic reply |
| Dual watch: the call on side B ends, and talk back selects B in the same turn | B's own record. No automatic reply |
| A scan: the call on the held channel ends, and the scan moves on in the same turn | The start channel, with its own plan |

**A scan that is held, the set of cases** (section 5.1 and A33 to A38, stage 1). A zone scan starts on channel A with TG
3120 TS1 CC1. It stops on channel B, on another frequency, with TG 3100 TS1 CC1, on a call to TG 91. TG 91 is in B's
Talkgroup List, with no timeslot of its own. Each case runs during the call and in the wait after it. The third runs
only in the wait. PTT is pressed after the new line is drawn and the second of rule 3 is over:

| On B | Shown and sent |
|---|---|
| Nothing else | B, TG 3100 TS1 CC1 |
| *Call back* | B, TG 91 TS1 CC1 |
| The call has ended by itself, with automatic reply on | B, TG 91 TS1 CC1 |
| Timeslot 2 by hand | B, TG 3100 TS2 CC1 |
| *Call back*, and then the scan key or Back | The scan has ended. No change: B, TG 91 TS1 CC1 |
| Each of these, and then the scan moves on | In the first second: refused. Then A, TG 3120 TS1 CC1, and nothing of B |
| Each of these, and the scan stops on B once more | B, TG 3100 TS1 CC1 |

- Each case checks B's frequency, and that no plan is made between the press and the start of the transmission.
- PTT before the new line is drawn waits, and never sends the plan from before the key.
- A VFO scan: the frequency where it is held takes the place of B, with the same cases. What the VFO stores as its own
  (section 5.2) stays there also after the scan moves on.
- *Call back* while the scan searches: A, TG 91 TS1 CC1.
- A zone with a priority channel P. *Call back* on B, and PTT during a look at P, 1 ms before the look and 1 ms after
  it: B, TG 91 TS1 CC1, on B's frequency. When the scan stops on a call on P: in the first second refused, then P with
  its own plan.
- The scan searches, and the scan key or Back is pressed while the receiver is on channel C: C, with its own plan, and
  not A.

**Satellite and the VFO, two more sets** (section 5.1, stage 1):

- Satellite tracks. The step key, a typed number, *Call back*, a timeslot, a code and a tone set for the channel change
  nothing in what is shown and sent: the tracked satellite's uplink and tone.
- Dual watch, side A selected. A has TG 3100 as its own and TG 91 picked, B has TG 3120 as its own and TG 93 picked.
  Tracking starts and ends. The first PTT afterwards sends A, TG 91 TS1 CC1, and after a change to side B: TG 93. The
  same when tracking is refused at its start. No PTT is sent before the new picture is drawn, and when tracking ends by
  itself, none in the first second.
- The same without dual watch, with TG 91 picked before: the first PTT afterwards sends TG 3100 TS1 CC1.
- VFO A has a jump to TG 91. Its frequency is changed and then set back: the VFO's own target. The same for the mode,
  the SFR role and a change of only the transmit frequency. VFO B on the same frequency and mode is another channel.
  Dual watch that listens to B and comes back does not end the jump on A.

**PTT in a menu, the set of cases** (section 5.1, rule 3, stage 1). The own target is TG 3100, and an automatic reply to
TG 91 is in use. Settings is open when its time ends. The times count from that change:

| PTT | Result |
|---|---|
| Pressed at 0.1 s | Nothing is sent. The menu draws `PTT TG 3100 TS1 CC1` |
| Pressed again at 0.3 s | Refused: `Not sent: target changed` |
| Pressed again at 1.1 s | TG 3100 TS1 CC1 |
| Pressed at 0.1 s and held down past 1 s | Nothing, until it is released and pressed again |
| Not pressed before 1.5 s, then pressed twice | The first press only draws the plan. The second sends TG 3100 TS1 CC1 |
| Pressed at 0.1 s. At 0.6 s the plan changes by itself again. Pressed at 0.8 s and at 1.1 s | The press at 0.8 s only draws the new plan. The one at 1.1 s is refused |
| Then pressed at 1.7 s | The new plan |
| The plan changes 1 ms before or after the second press | Never the new plan with that press |
| Home drew the plan before the menu was opened, and more than a second has passed | The first press sends |

The same cases with the shortcut list open, from stage 7. There the first press also closes the list.

**Reply in Quick Watch with a chosen channel, the set of cases** (section 5.5, stage 5 and #604's Stage 3). Slot 1 is
marked and has channel A, TG 3100 TS1 CC1, with a recent call to TG 93 on TS2 CC1. Channel B is in no slot, has another
frequency and TG 3120 TS1 CC1, and was chosen by *Talk here* on a call to TG 91 on TS2 CC7. **Each case also checks the
frequency, and that nothing of A is in the plan:**

| Before the key | Reply says or does | Shown and sent |
|---|---|---|
| Nothing else | Takes the call to TG 91 | B, TG 91 TS2 CC7 |
| TG 94 was picked on B | The same | B, TG 91 TS2 CC7 |
| A newer call to TG 95 on TS1 CC7 was heard on B | Takes that one | B, TG 95 TS1 CC7 |
| A newer call was heard on A or on slot 2, and has gone from the screen | Takes the call to TG 91 | B, TG 91 TS2 CC7 |
| That newer call is on the screen | `Call on 1: select 1 first`, or 2 | No change: B |
| The row was an all call or had a code that is not known, and B has no other call | `Nothing heard on this channel` | B, TG 3120 TS1 CC1 |
| A call on B is on the screen, with a code that is not known, or one that B cannot answer | `Code not known yet`, or `Code differs: PTT stays TG 91` | No change: B, TG 91 TS2 CC7 |
| The row was a private call | The question. Back: no change | Refused while it is open. After OK: the caller, on B. After Back: B, TG 3120 TS1 CC1 |
| The question is open, and B is edited | `Call gone` | Refused: `Channel changed` |
| B is an FM channel | `Nothing to reply to on FM` | B, its frequency and tone |
| After *Release hold* | Takes the call to TG 93 | A, TG 93 TS2 CC1. The only case with A |

If the answer to question 2 is "always the marked slot", B is in slot 3 in this table, and there is one more case: after
*Listen here* on a channel in no slot, Reply takes the call of the marked slot.

| Stage | Tests (in `tests/host`) |
|---|---|
| 1 | **Every row of appendix B that starts with 1, asserts the plan.** A call to TG 91 on a channel with TG 3100, reply window on: **the call screen that was drawn shows `PTT TG 3100 TS1 CC1` before the first PTT**, and `PTT replies` is nowhere. Then PTT during the call sends 3100 and no window follows. The same line in P25, NXDN, YSF and M17, on each display size, in large text, with the monitor open, with a scan stopped on the call, and in dual watch with the call on either side. The notice after a private call shows the line too. PTT after the call ended by itself sends 91 after the first second. After a private call: 3100. Last heard: OK on each kind of row (group, FM, private, all call, no target, code that differs, code not known, channel deleted, edited and moved, VFO changed) and *Reply privately*, **then PTT on Home**: A27a to A27d. Today's picker and each other list: a contact with no timeslot, with the same one and with another one, a caller with no contact, after a timeslot set by hand, after a jump, during the time after the call and when it ends, and in each other mode. **The later parts are not there yet**: no Reply key (*Call back* only), no private question, a marked slot of Quick Watch with stored values only when it is built without #604's Stage 3, one call from the picker, no shortcut list. Receive-only channel A with transmit channel B, both ways round, in dual watch, Quick Watch and scan. The marked slot empty, deleted, or not tunable. The dual side not tunable. PTT 1 ms before and after: a scan stops, a scan moves on, the marker moves by itself, talk back, the reply window ends, a row times out. The sets above for a value set by hand, *Talk here*, the channel in use, a held scan, Satellite, the VFO and a menu. The PA level guide, with its test armed: something ends the test while PTT is held, and nothing is sent until PTT is released and pressed again (`pa_wait_release`, `core/radio/radio_sm.c:14326`). FM with and without a transmit tone, and with Reverse and Talkaround: the frequency and tone on the screen are those sent. PTT refused while the scan searches and while it is stopped: busy, receive-only, and refused late by the transmitter. The scan goes on with the key held. It then stops on a free channel, and the second of rule 3 ends: nothing is sent until a new press. A digital start whose permit tone is delayed (P25, NXDN, YSF, M17 and DMR), and in that time the channel or frequency changes, or PTT is released: never the new channel, and no second try. The scan, Quick Watch and dual watch moving to another channel **while PTT waits**. The channel edited or deleted during a call |
| 1, not the operator | **Every row of appendix E that is not the operator's PTT, asserts the plan**, with a target picked by the operator that must not appear in it. Hotspot: a host burst for each timeslot and mode, before, during and after a refused PTT key. Satellite: PTT on an uplink with CTCSS during a Doppler step, 1 ms before and after it, refused in no case. Satellite A tracked and B highlighted, on every satellite screen and size: the screen that was drawn names A with its uplink and tone, and PTT sends those, or PTT is refused. The arm burst sends 74.4 Hz, and the tone of the channel is back afterwards. A listen-only pass refuses PTT and the arm burst. SFR user and extended range: the values of section 5.6. Repeater role: PTT is refused, and the repeat goes on. A private call never opens the reply window |
| 1, keys | `inputTest`, on FM and on each digital mode: a key and PTT in the same sample, in both orders of the key map. A key whose action still waits in the queue, and a full queue. A frame drawn with the plan before: PTT waits. The key accepted but no frame drawn: PTT waits. PTT released while it waits: nothing is sent. A DTMF key held past the end of the transmission: nothing. PTT just before and just after the hold time. PTT released before the number. A key down before DTMF is ready. A lost microphone link while a key is held, then PTT. Keys locked. Press and hold assigned to different jobs, and Reverse or Talkaround on either. The screen 100, 499 and 600 ms late. VOX, a computer, Bluetooth and the 1750 Hz key in each |
| 1, owners | Every row of appendix A that starts with 1, and leaving channel A and coming back. A waiting DMR data message at each change. WIRES-X |
| 2 | The dots in appendix A, in the rows tested since stage 1. The codeplug image is the same before and after, until OK is held. Each row of the save table in section 5.2, then a restart, asserts the plan. Two contacts with one number and different timeslots. A save, then a channel change or PTT before it is written. The channel edited by a computer between the check and the write: nothing is written. A save that would give another timeslot than the one shown: nothing is written. Squelch is saved in the channel, and the radio's default does not change. Section 5.3's table. Editor tests: old codeplug, CSV with old and new headers in both tables, qdmr file, each byte for byte |
| 3 | `dmrCallTest`: the 8 combinations of the three rows against calls that differ in each value, to your own ID and all call. `radioMonitorScenarioTest`: the Monitor key restores a mixed set. `settingsTest`: the old byte, and up, down and up again for all 8 combinations, with the settings code of v0.16 in between. Each column of the table in section 10.5 is one case with its own expected result: nothing saved there, another setting saved, *Monitor by default* turned On, and turned Off. The byte of an older save that is still in flash is not used. P25, NXDN, M17 and YSF: each row alone. P25 with receive NAC 123 and transmit NAC 456: the repeater is heard. **In each case the plan is unchanged** |
| 4 | For each mode: match, each item alone, all of them. Unknown timeslot and code, direct mode, separate codes. The pixels of each theme and of mono: the item's colors are exchanged, and only badges, selected rows and notices are also filled |
| 5 | The rows of appendices A and B that start with 5. One call from Contacts with automatic reply Off: 10 s, then the channel's own. Section 5.5's table in every shipped digital mode, asserts the plan. Section 5.6's table: each edge value (0, 1, 65519, 65520, 65535, DG-ID 0, 99 and 127, reserved M17 addresses, a P25 unit above 65535) and each separate-code row. The same caller and talkgroup played on A, then decoded silently on B or on another code: Reply on A is unchanged. More calls than #604's store holds. A code that becomes known late. A call decoded with the speaker closed is not kept. The newest call cannot be answered and an older one can: refused while it is on the screen, then the older one with its age. SFR user and extended range: both copies, all three settings of *SFR receive*, equal and different color codes. YSF: every row of the DG-ID table, with 12 and 34. A private call while the scan is held: a new call, the end of the hold time, a skip key, an edited channel, 10 s and Back, and PTT held all the time. The table above for Reply with a chosen channel. Quick Watch with no chosen channel, TG 3100 TS1 stored and TG 91 TS2 heard: moved by hand, by Auto, after 30 s, after Reply, and after *Release hold*. The marked slot shows a newer all call: Reply gives that reason, and after it has gone from the screen the older group call with its age. All call as the newest, with an older group call. Every way to a private reply asks: the key, Quick Menu 5, the list. PTT held while OK is pressed. The setting's old values: group and private hang time, and 0, 10 and 30 s set by the user. No codeplug write |
| 5, DB25-D PRO | P4 to P7, press and hold, on Home, in a menu, in a question, in number and text entry, while scanning (searching and stopped), in dual watch and on the hotspot screen. P5 with nothing assigned, with press only, with hold only. P6 and P7 as Reverse and Talkaround: a way out of every screen. A codeplug that takes Back from every key. Hold P7: on a scan stopped on a call, while it searches, with no scan in a menu, in Quick Watch, when the scan moves on before the skip arrives, and when the skip cannot tune; then PTT within 1 s. Hold P4 released early, then a digit, then PTT: only a tile is selected. Hold `#` on each screen in section 3.4 reaches Context. DTMF A to D from the physical keys with every assignment |
| 6 | The rows of appendices A and B that start with 6. The other lists still make one call. Section 7.4's table. Stepping both ways and around, with the same number twice. Typed limits per mode. PTT with digits typed and not confirmed, and on each row type. PTT on a selected row: a second PTT goes to the same talkgroup, another channel and back gives the channel's own. A refused PTT and then Back: the target from before, also a reply. A row with its own timeslot: the bottom line, the plan and the transmission are equal. A target that is not in the list. P25 and NXDN with 0, 1 and 32 groups, and with entries that cannot be sent |
| 7 | The row of appendix B that starts with 7. A short and a long number, two numbers, a number before the list opens, the key again closes it with no reply, the 5 s limit, PTT closes it, a microphone that reports one key, no keypad. `keyassignTest`: a user's own key is unchanged. **A test runs every assignable entry and asserts that nothing was transmitted or armed.** A missing record, an unknown code, and a write by an old editor. The editor keeps an unknown record byte for byte through read, edit and write, creates none from CSV or qdmr, and refuses a save when there is no room. *Talkgroups* and *Listen* in a build without stage 6 or 3 |
| 8 | Each number on each screen opens the entry the table says. Every row of today's Talk & Listen is found once in the new pages. Settings search still finds each |

## Appendix D. Flash for each image

Bytes. "Free today" is measured in #604. **All other figures are estimates**: 3,300 to 7,500 for Last heard and 6,200 to
12,000 for this work. A negative number does not fit. The columns are sums, and dropping several features together can
save less than the sum.

| Image | Free today | #604's own drops (crash log screen, task stacks) | Left at the best, with no 0.17 drop | Left at the best, with `CONFIG_GPS_SKY` off | Left at the worst, with `CONFIG_GPS_SKY` and `CONFIG_SIG_TONES` off |
|---|---|---|---|---|---|
| DM-1701 default | 3,904 | 4,600 | **-996** | 5,780 | 436 |
| DM-1701 maximal | 104 | 4,600 | **-4,796** | 1,980 | **-3,364** |
| DM-1701 DMR IP extra | 664 | 4,600 | **-4,236** | 2,540 | **-2,804** |
| DM-1701 bench diagnostics | 3,620 | 4,600 | **-1,280** | 5,496 | 152 |
| MD-UV380 default | 2,236 | 4,592 | **-2,672** | 4,120 | **-1,212** |
| MD-UV380 maximal | 2,232 | 4,592 | **-2,676** | 4,116 | **-1,216** |
| MD-UV380 10 W | Not measured | | | | |
| MD-9600 default | 19,452 | None needed | 9,952 | Off already | **-48** |
| MD-9600 maximal | 25,336 | None needed | 15,836 | Off already | 5,836 |
| MD-9600 extras | Not measured | | | | |
| DM-32UV default, maximal | 66,904, 46,784 | None | 57,404, 37,284 | None needed | 47,404, 27,284 |
| DM-36 default, maximal | 78,480, 58,920 | None | 68,980, 49,420 | None needed | 58,980, 39,420 |
| DB25-D PRO default, maximal | 105,356, 76,912 | None | 95,856, 67,412 | None needed | 85,856, 57,412 |
| All hotspot images | 176,068 or more | None | 166,568 or more | None needed | 156,568 or more |
| AnyTone | Not measured | | No new feature, only the renamed text | | |

**After stage 1 alone.** Stage 1 is now 850 to 1,700, because the PTT line on the call screen moved there from stage 4,
which is now 450 to 900. The total did not change, and so the table above did not. Free after Last heard, #604's own
drops and stage 1:

| Image | At the best | At the worst | At the worst, with `CONFIG_GPS_SKY` off |
|---|---|---|---|
| DM-1701 default | 4,354 | **-696** | 6,080 |
| DM-1701 maximal | 554 | **-4,496** | 2,280 |
| DM-1701 DMR IP extra | 1,114 | **-3,936** | 2,840 |
| DM-1701 bench diagnostics | 4,070 | **-980** | 5,796 |
| MD-UV380 default | 2,678 | **-2,372** | 4,420 |
| MD-UV380 maximal | 2,674 | **-2,376** | 4,416 |
| MD-9600 default, maximal | 15,302, 21,186 | 10,252, 16,136 | Off already |

**This is an estimate, not a result.** By it, stage 1 fits in every image whose free space was measured, with the first
drop at most, but only if #604 really saves what the first table lists for its own drops, in each image. Without those
4,600 bytes, the DM-1701 maximal would be 2,320 bytes over at the worst, also with `CONFIG_GPS_SKY` off. The two checks
of section 10.2 decide with measured builds, before stage 1 and before each stage is merged. This table allows no drop.

- #604's drops were approved for #604, only in images where it needs them. If #604 fits without them, they are **not** a
  saving that this work can take. Using them here would be a new question for Dave.
- `CONFIG_FM_TX_TONES`, CTCSS transmit and the Satellite tracking plot are in every image, and are not in these sums as
  a saving.
- "Not measured" is measured before stage 1 (section 10.2). No drop is planned for these images until then.
- A drop in a maximal image also needs a line in that board's `MAXIMAL_SKIP` (`boards/dm1701/config.mk:35`,
  `boards/mduv380/config.mk:36`).
- In the worst case, five images do not fit: DM-1701 maximal and DMR IP extra, MD-UV380 default and maximal, and the
  MD-9600 default. The maximal and DMR IP images are for the bench and CI. The two default images are for users.

## Appendix E. Every way to start a transmission

From the code at the baseline. The transmitter is keyed in one function only, `key_tx()` (`core/radio/radio_sm.c:2676`),
and these are all paths to it. Transmit inhibit, a critical battery and the test limit are checked there for all of
them, as today.

**The 12 places that call it.** All are in `core/radio/radio_sm.c`, and only `key_tx()` starts the radio's transmitter
(`:2702`, `:2725`, `:2739`). The two tables after this one list what leads to these places.

| Line | Used by | Whose transmission |
|---|---|---|
| 3550 | SFR repeater: the repeat and the beacon | Its own |
| 4126 | DMR voice | The operator |
| 4282 | DMR data | Its own |
| 4993 | DMR Tier III control (off in Crucible) | Its own |
| 8368 | Roaming probe | Its own |
| 8708 | APRS on FM | Its own |
| 10012 | `air_key()`: P25, NXDN, YSF and M17 voice. Also WIRES-X commands, and P25 trunked voice (off in Crucible) | The operator. WIRES-X: its own |
| 10105 | P25 trunking control (off in Crucible) | Its own |
| 10435 | FM voice, with its tones and VOX, satellite voice, and the SO-50 arm burst | The operator. The arm burst: its own |
| 10675 | Hotspot | Its own |
| 10779 | CW identification | Its own |
| 11037 | Bench signals | Its own |

**The operator's PTT: rules 1 to 7 and appendix B**

| Source | Where |
|---|---|
| The PTT key on the radio or a microphone, Bluetooth | `core/input/input_forward.c:12`, `ptt_request()` at `core/radio/radio_sm.c:12739` |
| The PTT key while a calibration or bench screen asks for it | `core/input/input_task.c:200`. The PA level guide's carrier needs PTT on exactly its own frequency (`radio_sm.c:2690`), as today. Section 10.2 says what shows it |
| A computer: rigctl | `core/net/rigctld.c:178` |
| A computer: host audio | `core/usbaudio/usrp_net.c:77` |
| VOX (FM) | `vox_poll()`, `radio_sm.c:15247`. Today it does not pass the checks of `ptt_request()` |
| The 1750 Hz key and the channel's own burst (FM) | `tone_burst()`, `channel_burst()`, `radio_sm.c:12488`, `:12541` |
| Tones before the voice (FM) | `fm_prekey_poll()`, `radio_sm.c:9386`. It starts later, with the plan of its PTT press, or it is canceled |
| A digital start that waits for the permit tone (P25, NXDN, YSF, M17) | `air_hold()`, `radio_sm.c:9740`, then `air_tick()`, `:10204`. Today it reads the channel's frequency again at that time. It starts with the plan of its PTT press, or it is canceled |
| A DMR start that waits for the permit tone | `dmr_call.c:1982`, `:2208`. The same |
| PTT again during the tones or the tail at the end, and PTT during VOX or a burst | The start of `ptt_down()`, `radio_sm.c:10258`, and `ptt_request()`. The same transmission goes on, with its plan |
| PTT again while a digital transmission ends | `air_tick()`, `radio_sm.c:10158`. A new transmission, with a new plan and all checks |

**All others: their own destination, as today**

| Source | Destination | Where | What this design changes |
|---|---|---|---|
| Hotspot, a burst from the host | The hotspot's transmit frequency, the host's destination and timeslot | `hotspot_arm()`, `radio_sm.c:10675` | Nothing |
| SFR repeater, the repeat and the idle beacon | The channel's frequency, the outbound slot and code | `sfr_rpt_begin()`, `radio_sm.c:3523` | Nothing |
| CW identification of the hotspot and the repeater | Their frequency | `cw_begin()`, `radio_sm.c:10760` | Nothing |
| Satellite, the SO-50 arm burst | The tracked uplink, 74.4 Hz, 2 s | `satellite_arm()`, `radio_sm.c:10480` | Nothing. It cannot be a shortcut |
| DMR data: messages, acknowledgments, position, registration, IP | The channel's own values, never a changed target | `data_send()`, `radio_sm.c:4276` | Nothing beyond #603: a change of timeslot or code makes it wait, or refuses it |
| Roaming probe | The site that is tested | `roam_probe()`, `radio_sm.c:8359` | Nothing |
| APRS on FM | Its own frequency, then back | `aprs_rf_service()`, `radio_sm.c:8677` | Nothing |
| WIRES-X command | The channel's own DG-ID | `ysf_wx_request()`, `radio_sm.c:13887` | Refused while a row is highlighted (#604) |
| Bench signals (a build option) | The channel's frequency at the lowest power | `bench_key()`, `radio_sm.c:11031` | Nothing |
| Emergency and trunking (off in Crucible releases) | Their own | `radio_sm.c:4676`, `:4993`, `:5866`, `:6027`, `:10105`, and trunked voice through `air_key()` from `:10130` | Nothing |

**These never transmit:** the microphone test, the P25 test loop, Tone search, Mode search, a DTMF key without PTT, a
voice prompt, a satellite pass scan, Reply to last, the Talkgroup List and every shortcut.
