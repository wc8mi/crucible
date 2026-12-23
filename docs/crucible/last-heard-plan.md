<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Last heard: the plan for 0.16

| | |
|---|---|
| Status | Plan, for independent review. No firmware is written until the plan is accepted. |
| Date | 2026-12-23 |
| Baseline | `releases/0.16` at `f0346ba1a` |
| Decides | One Last heard list for the whole radio, where PTT goes from it, the screens, the stages and their tests |
| Changes | [ADR 015](adr/015-views-and-quick-watch-slots.md), A5 (Talk here) and A6 (the Last heard page row), by an Amendment 2 written in Stage 1 |

Each rule is marked by where it comes from:

- **Dave**: agreed with the owner.
- **Default**: proposed to Dave and not confirmed. Built as written, and kept in one place so that it is easy to change.
- **Plan**: decided here to make the agreed rules complete. Open to objection.

Sizes marked "estimate" are not measured. Every other size comes from a build of the baseline.

## 1. The list

| No. | Rule | From |
|---|---|---|
| L1 | There is one Last heard list for the whole radio. Changing the channel or zone never filters, swaps or clears it. | Dave |
| L2 | The store and the full list page hold up to 20 entries. When full, the oldest entry drops off. | Dave |
| L3 | The list opens with the newest entry on top. | Dave |
| L4 | Other views show about five entries, or as many as fit, and scroll. | Dave |
| L5 | The short list on the main view opens the full page. The page is also reachable wherever the operator is. | Dave |
| L6 | The same caller on the same talkgroup refreshes its entry and moves it to the top. The same caller on another talkgroup is a new entry. | Dave |
| L7 | The channel is not part of the key. A refreshed entry points to the channel where the caller was last heard. | Dave ("where it was last heard") |
| L8 | TS1 and TS2 are different talkgroups. | Default |
| L9 | FM keeps one entry per channel. | Default |
| L10 | The list is in RAM only and is empty after power-on. | Default |
| L11 | The highlighted row shows its zone name. | Default |
| L12 | Starting a scan or Quick Watch no longer clears the list. Both clear their own list today. | Plan, follows from L1 |
| L13 | The radio's own transmissions are not recorded. | Plan, as Home today |

### What makes an entry

| Kind | Key | Recorded when |
|---|---|---|
| DMR | Caller ID, destination, group or private, timeslot | The call is played, or a scan or Quick Watch stops for it |
| P25, NXDN | Caller ID, destination, group or private | The same |
| YSF | Callsign, DG-ID | The same |
| M17 | Callsign, destination | The same |
| FM | Channel | The squelch is open with the channel's tone matched, or, with no tone set, open for one second (ADR 015 D7) |

- The color code, NAC, RAN and CAN are not in the key. A change updates the entry.
- A call with no caller ID yet is not recorded. If the ID arrives late in the call, the entry is made then.
- One call updates its entry once per change, not once per frame. The age counts from the end of the call.
- An encrypted call is recorded with a mark, because it was heard. The key and cipher are never stored.
- A call heard on the VFO is recorded with its frequency and `VFO` in place of the channel number.

### The entry

One entry holds: a serial number that is never reused, the receive frequency, the time, the caller ID and callsign,
the destination (an ID or an M17 callsign), the channel number, zone and position, the mode, the timeslot, the code
(CC, NAC, RAN, CAN or DG-ID) and flags. The estimate is at most 60 bytes.

The store is one array in the radio core (`core/radio`), written by the radio task and copied to the UI under the
sequence lock that the scan list uses now. The UI never holds a second list.

### What it replaces

| Today | Holds | In this plan |
|---|---|---|
| Home, "stations heard" (`CONFIG_HEARD_LIST`, `ui_screens.c`) | 5 stations, played digital calls | Draws the store |
| Scan "Last caller" (`scan_heard()`, `radio_sm.c`) | 5 channels, cleared at scan start | Draws the store |
| Quick Watch Last heard, page and Talk here (`ui_quickwatch.c`) | The scan's 5 entries | Draws the store. Pin to a slot stays, as an action on an entry |
| `Recent` screen (`ui_app.c`) | 12 DMR and YSF calls, in and out, with GPS distance | Stays as it is. It also lists outgoing calls, so it is a call log (question Q6) |

## 2. The two lines of a row

| Mode | Line 1 | Line 2 (longest form) | Characters |
|---|---|---|---|
| DMR | Number, callsign or ID, age | `DMR TG 16777215 TS2 CC15` | 24 |
| P25 | the same | `P25 TG 65535 NAC 293` | 20 |
| NXDN | the same | `NXDN TG 65519 RAN 63` | 20 |
| YSF | the same | `YSF DG-ID 99` | 12 |
| M17 | the same | `M17 > N0CALL-12 CAN 15` | 22 |
| FM | Number, channel name, age | `FM 141.3 Hz`, `FM D023N` or `FM` | 11 |

- The number is the channel's number within its zone. The age is `30s`, `5m`, `2h`, then `1d`.
- A private call shows `Private` in place of the talkgroup. An encrypted call shows a lock or `ENC`.
- If line 1 is too long, the callsign or channel name is cut. The number and age are never cut.

### What each mode gives the firmware today

| Mode | Caller | Destination | Code heard | Not available |
|---|---|---|---|---|
| DMR | ID, alias or database name | Group or private ID | TS and CC (`view.dmr.rx_ts`, `rx_cc`) | `rx_ts` 0 means unknown. The channel's timeslot is then used |
| P25 | ID | Group or unit ID | NAC | Callsign, unless the ID is in the database |
| NXDN | ID | Group or unit ID | RAN | Callsign, unless the ID is in the database |
| YSF | Callsign, sometimes a radio ID | **None** | DG-ID | YSF has no talkgroup. The DG-ID takes its place in the key and for PTT |
| M17 | Callsign | Callsign or `@ALL` | CAN | |
| FM | **None** (MDC-1200 only where its receive is built) | None | **The channel's stored tone** | The tone heard is not decoded into a value, so line 2 shows the stored tone |

DMR Tier III, P25 trunking and D-STAR are off in Crucible and are not part of this plan.

## 3. Opening, highlighting and PTT

| No. | Rule | From |
|---|---|---|
| H1 | Opening or viewing the list changes nothing. No row is highlighted and PTT works as it did before. | Dave |
| H2 | The first press of Up or Down highlights an entry. Only then does the override start. | Dave |
| H3 | While an entry heard on the current channel is highlighted, PTT uses its TG, CC and TS, or the equivalent in its mode. The screen shows the target. | Dave |
| H4 | The highlight stays on the same entry when a new call reorders the list. Another entry never moves under it. | Dave |
| H5 | The override ends 30 seconds after the last activity. | Dave |
| H6 | Highlighting or selecting never keys the radio. Nothing is written to the codeplug. | Dave |
| H7 | The first Up or Down highlights the newest entry. OK does nothing until an entry is highlighted. | Plan |
| H8 | The highlight and its effect on PTT start and end together. When the 30 seconds end, the highlight goes away too. While a row is highlighted, PTT either goes to the target shown or is refused, never anywhere else. The exception is a private entry (section 5). | Plan |
| H9 | Activity is a key press in the list, the end of the operator's own transmission, or a call from the highlighted caller or to the highlighted target. Other calls do not extend it. | Plan |
| H10 | Leaving the list ends the override at once. | Plan |
| H11 | While an entry heard on another channel is highlighted, PTT never tunes or transmits on that channel. The operator must press OK first, which jumps there (section 4). | Dave |
| H11a | PTT on such an entry is refused: nothing is transmitted on any channel, and the screen says `Press OK to go to the channel`. The row shows this before PTT is pressed. A refused PTT does not stop a scan, Quick Watch or dual watch. | Plan |
| H11b | The current channel is the one PTT would use with no highlight: the channel on screen, the marked slot in Quick Watch, the selected channel in dual watch. In a scan it is the held channel, or the start channel while searching. It is checked when PTT is pressed, by channel number and zone, not by frequency. | Plan |
| H12 | A new call from the highlighted caller can change the entry's channel or code. The override and the highlighted row keep the values shown when the operator highlighted it, until the highlight moves. | Plan |
| H13 | If the highlighted entry is dropped as the 21st, the highlight and the override end. During a transmission they end after PTT is released. | Plan |

Moving the highlight never changes the channel, and the radio goes on receiving as before until PTT. During a
transmission and the wait for replies, the receive settings follow the target, so that the reply is heard.

## 4. Selecting an entry: the jump

| No. | Rule | From |
|---|---|---|
| J1 | OK on a highlighted entry opens the channel view on that entry's channel with the heard values set. | Dave |
| J2 | The values stay until the operator leaves the channel. The stored channel settings then return. | Dave |
| J3 | The values are marked on screen as temporary. | Dave |
| J4 | There is no 30-second revert after a jump. | Dave |
| J5 | Clear temporary, where it exists today, also ends the override and stays on the channel. | Plan |
| J6 | A target that the operator dials or picks after the jump replaces the override. The latest deliberate choice wins. | Plan |
| J7 | A jump to an FM entry tunes the channel. There is nothing to override. | Plan |

## 5. Private calls

A private call needs a deliberate reply action (Default).

- Highlighting a private entry does not set an override. An override from the row before it ends. The screen shows
  the target that PTT will use, which is the channel's own.
- If the private entry was heard on another channel, PTT is refused, as for any other entry (H11).
- OK on a private entry jumps to the channel with its stored target.
- **Reply privately** is a separate action in the entry's menu. It jumps to the channel and sets the caller's ID as a
  temporary private target. The operator must still press PTT.
- An all call (DMR 16777215, and the everyone address in P25 and NXDN) is shown but never set as a target.
- M17: a call to `@ALL` sets `@ALL`. A call to one station's callsign is treated as private.

## 6. The override

### One record, applied when the transmitter is set up

The radio core holds one record: its owner (none, highlight or jump), a copy of the target values, the channel
number and the deadline. A highlight never changes the channel, so there is no origin to save or
return to. The mode code reads the record only where the channel's settings become the air interface's settings:

| Mode | Where | Today |
|---|---|---|
| DMR | `dmr_configure` | A temporary target exists. TS and CC need the record |
| P25, NXDN, M17 | Each mode's `params` | A stored channel reads only its own record, so this path is new |
| YSF | The temporary DG-ID (`radio_ysf_channel`) | The mechanism exists and is reused. The record drives it, so that there is one owner |

The record is never written to `view.ch`, the codeplug, the VFO memory or the settings store.

Order of precedence for the target: an emergency, then the override, then what the channel view had. Only one
temporary target exists at a time: starting an override ends the talk target picker's one-time target, and the reverse.

### Receive and transmit codes that differ

A P25 or NXDN channel can have one code for receive and another for transmit. The code heard is the repeater's
output, and sending it to the repeater's input could fail to open the repeater. The rules:

- The code heard matches the channel's receive code: transmit the channel's own transmit code.
- The channel receives any code: transmit the code heard.
- DMR: use the color code and timeslot heard. They differ from the channel's only in digital monitor.

### Safety cases

The aim of every case is that the radio transmits to what the screen shows, or does not transmit.

| No. | Case | Behavior | Test |
|---|---|---|---|
| S1 | The channel is left by any path | The clear is in the shared channel-set function, so no path can miss it. Paths: channel up, down and knob; zone change; number entry; channel picker; VFO on, off, swap, step and copy; mode change; mode search; scan start, step and stop; Quick Watch; dual watch; roaming; satellite; the debug link's detour, both ways; host tuning; hotspot and repeater mode; leaving the emergency channel | One table-driven test with a row for each path. It checks the target, TS, code and mark, and that the stored values are back |
| S2 | The same channel is selected again | Counts as leaving. The stored values return | Yes |
| S3 | The 30 seconds end during PTT | The target is fixed for the whole transmission. The revert waits for release, and the 30 seconds then start again | Yes, with the time running out before, at and after the PTT press |
| S4 | The highlight moves during PTT | List keys do not change the target while transmitting | Yes |
| S5 | PTT is pressed right after Up or Down | Both go through the radio task in order. The screen shows the target that the core reports, never the UI's own request | Yes, both orders |
| S6 | A new call arrives as PTT is pressed | The record is a copy, so a reordered list cannot change it | Yes |
| S7 | The entry's channel was deleted, moved or edited | Before use, the number, zone, receive frequency and mode must all match the codeplug. If not, the row is marked, PTT on it is refused with a message, and OK does nothing but show the message. The existing zone selection falls back to a nearby channel, so it is not used | Yes, one for each field |
| S8 | A VFO entry | Usable only while the VFO still has the same frequency and mode. Otherwise as S7 | Yes |
| S9 | The codeplug is reloaded or written | The override ends and every entry is checked again. A reload during PTT waits, as it does today | Yes |
| S10 | The channel is receive-only, transmit is inhibited, or the busy lockout applies | All transmit checks still run, against the current channel, after a jump too. The override never skips one | Yes, one for each check |
| S11 | The channel uses encryption, or the heard call was encrypted | The channel's own privacy setting is kept. Nothing about encryption comes from the entry, so a call never becomes clear or encrypted because of the list | Yes |
| S12 | An emergency starts | The emergency's own channel and target win. The override ends | Yes |
| S13 | Power-off or restart with an override active | A highlight leaves the saved channel as it was. After a jump, the new channel is saved without the values | Yes |
| S14 | PTT with a highlighted entry during a scan, Quick Watch or dual watch | On the current channel (H11b), PTT acts as it does today, with the override's values: Quick Watch stays in Quick Watch (ADR 015 A1), a scan stops. On another channel, PTT is refused before anything stops or tunes | Yes, each one with a current and another channel, and with the scan moving on while the entry is highlighted |
| S15 | PTT from VOX, Bluetooth, USB or a host | The same path and the same target as the PTT key | Yes |
| S16 | A DMR data request is waiting when the target changes | PR #603 defines this: the request ends or is cut. The override uses that path | Yes, after #603 merges |
| S17 | No write to the codeplug or the settings | The test compares the codeplug image and the settings record before and after every flow | Yes |
| S18 | PTT with an entry from another channel highlighted, from any PTT source | Nothing is transmitted, no channel is tuned, and the message shows. PTT held while OK is pressed does not transmit after the jump: PTT must be released and pressed again. If the jump fails, the radio stays on its channel with no override | Yes. The test asserts no transmission and no retune |
| S19 | The clock wraps, or the list is a day old | Ages and deadlines use the wrap-safe difference, and the age stops counting at a fixed maximum | Yes |

A transmit test hook in the host simulation records the destination, code, timeslot and frequency of every
transmission. Each test asserts these values, not only the view.

## 7. Screens and keys

| Screen | Boards | Font | Rows on the full page | Fits the longest line |
|---|---|---|---|---|
| 128×64, mono | MD-9600 | 5×8, 25 characters | 2 entries | Yes, by one character |
| 160×128 | MD-UV380, DB25-D PRO | 6×12, 26 characters | 4 entries | Yes |
| 160×120 visible | DM-1701 | 6×12, 26 characters | 3 entries, 4 if the rows close up by one pixel | Yes |
| 240×320 | DM-32UV, DM-36 | 8×16 or 9×18, 30 or 26 characters | 6 entries | Yes |
| 160×128 | AnyTone AT-D578UV | | No page (section 9) | |

The counts come from the font and body sizes. Stage 1 checks them with the layout check and the gallery. A row marker
or scroll bar takes about one character, which the MD-9600 has to spare only at the longest DMR ID. If it does not
fit, `DMR` becomes `D` on that screen.

The title strip shows `Last heard` and the position. When a row is highlighted, it shows the zone name. A line in the
warning color, or inverse on a mono screen, shows the target that PTT will use, or `Press OK to go to the channel` for
an entry heard on another channel. The small screen needs a shorter form if this does not fit in 25 characters.

| Reach | How |
|---|---|
| Main view | The short list. Its place and rows are as Home draws them today |
| Main menu | A new `Last heard` row |
| Any screen | A new key function that the user can assign. It has no key by default (question Q3) |
| Quick Watch and scan | Down past the last row, as now |

In the list: Up and Down highlight, OK jumps, Back leaves, and the menu key opens the entry's actions (Reply
privately, Pin to Quick Watch). On a radio without a separate menu key, a long OK opens them.

ADR 015 A6 says that PTT does not key on the Last heard page. Amendment 2 replaces that row: PTT works as on the view
the list was opened from until an entry is highlighted.

## 8. Quick Watch slots

| No. | Rule | From |
|---|---|---|
| Q-1 | Highlighting a slot makes PTT use the heard TG, CC and TS, or the equivalent. The screen shows it. It reverts 30 seconds after the last activity | Dave |
| Q-2 | The values are those of the newest group entry heard on that slot's channel. With no such entry, the slot's stored values are used | Plan |
| Q-3 | Only the operator's Up, Down or digit key starts it. In Auto, the marker follows calls and PTT uses the slot's stored values | Plan, question Q2 |
| Q-4 | After the revert, the marker stays on the slot. Only the values go back | Plan |

The marker still decides the channel (ADR 015 D5 and A1). This stage changes only the target on that channel.

## 9. Boards and the switch

A new switch, `CONFIG_LAST_HEARD`, builds the store of 20, the page, the jump and the override.

| Image | Switch | Effect |
|---|---|---|
| Default and maximal, the six handheld and mobile radios in section 7 | On | Everything |
| Hotspot images | On, if Stage 1 finds that a hotspot user reaches it. Otherwise off | They have neither scan nor Quick Watch |
| AnyTone (`d578uv`, `d578uva`) | Off | No new feature. Home's list of five stations looks and works as it does now |

With the switch off, the Home list is built from the same store code at five entries, so there is one implementation.

## 10. Flash and RAM

### Flash and RAM free today

Baseline `f0346ba1a`, Arm GCC 15.2 and C-SKY GCC 15.2. Every build passed with no warnings.

| Board | Image | Flash used | Flash free | RAM used | RAM free |
|---|---|---|---|---|---|
| DM-1701 | default | 733,376 | 3,904 | 106,232 | 24,836 |
| | hotspot | 559,872 | 177,408 | 93,160 | 37,908 |
| | maximal | 737,176 | **104** | 106,280 | 24,788 |
| | extra: DMR IP debug link | 736,616 | **664** | 106,552 | 24,516 |
| | extra: bench diagnostics | 733,660 | 3,620 | 106,680 | 24,388 |
| | Chinese | 722,280 | 15,000 | 103,616 | 27,452 |
| MD-UV380 | default | 735,044 | **2,236** | 106,904 | 24,164 |
| | hotspot | 561,212 | 176,068 | 93,840 | 37,228 |
| | maximal | 735,048 | **2,232** | 106,904 | 24,164 |
| | Chinese | 723,924 | 13,356 | 104,296 | 26,772 |
| MD-9600 | default | 717,828 | 19,452 | 99,104 | 31,964 |
| | hotspot | 537,200 | 200,080 | 81,432 | 49,636 |
| | maximal | 711,944 | 25,336 | 100,336 | 30,732 |
| DM-32UV | default | 834,216 | 66,904 | 184,816 | 26,640 |
| | hotspot | 597,216 | 303,904 | 163,040 | 48,416 |
| | maximal | 854,336 | 46,784 | 181,992 | 29,464 |
| DM-36 | default | 822,640 | 78,480 | 186,584 | 24,872 |
| | hotspot | 588,268 | 312,852 | 164,808 | 46,648 |
| | maximal | 842,200 | 58,920 | 183,752 | 27,704 |
| DB25-D PRO | default | 791,668 | 105,356 | 175,816 | 40,760 |
| | hotspot | 543,944 | 353,080 | 147,184 | 69,392 |
| | maximal | 820,112 | 76,912 | 175,808 | 40,768 |

Not measured: the MD-UV380 10 W image, the MD-9600 extras, and the AnyTone boards. Stage 1 measures them.

### What the feature costs

| Item | Bytes | Basis |
|---|---|---|
| RAM, 20 entries | 1,200 at most | Estimate, 60 bytes each. The same on every board |
| RAM, lists replaced | -380 | 200 (scan) and 180 (Home, from the map file) |
| RAM, net | About +820, plus about 60 for the override | Estimate. It fits every board |
| Flash, code replaced | About -2,000 | Estimate, from the sizes of the functions listed in section 1 |
| Flash, Stage 1 net | +500 to +2,000 | Estimate |
| Flash, Stage 2 net | +2,000 to +3,500 | Estimate |
| Flash, Stage 3 net | +300 to +1,000 | Estimate |

By these estimates the total is +2,800 to +6,500 bytes. **The MD-UV380 images and the DM-1701 maximal and DMR IP
debug link images are likely not to fit without a drop. The DM-1701 default may not fit.** The other radios have room.

### Drops

Dave approved two drops, for use only if a stage needs the flash: the crash log screen and the task stacks view. The
crash log itself stays. The rules:

- A drop is made only in an image that does not fit without it, and one drop is made if one is enough.
- Each drop is reported with its image, its bytes and what the user loses.
- Any other drop needs Dave's decision. The stage stops and reports.

| Approved drop | What goes | What stays |
|---|---|---|
| `CRASH_SCREEN` | Settings > Advanced > Crash log, with its Clear. `CRASH_REPORT` follows it, so the radio can no longer send a crash report over DMR data | The crash log. The debug link still shows and clears the record |
| `TASK_STACKS` | The debug link's `tasks` section, each task's least free stack. This is not a screen on the radio. `tests/hil/test_task_stacks.py` cannot run on that image | The stack check at build time, and the crash log's record of a stack overflow |

Both are already off in the MD-9600 default image. Voice prompts, approved before, are off in these images and give
nothing more here. The table lists every measured candidate. Each row is the
default image built with only that switch off.

| Feature | Switch | DM-1701 | MD-UV380 | MD-9600 default today |
|---|---|---|---|---|
| GPS sky plot | `GPS_SKY` | 6,776 | 6,792 | Off |
| Signaling tones | `SIG_TONES` | 4,656 | 4,668 | Off |
| Crash log screen, **approved** | `CRASH_SCREEN` | 3,700 | 3,712 | Off |
| Battery graph | `BATTERY_GRAPH` | 3,084 | 3,112 | Not available |
| Mode search | `MODE_SEARCH` | 2,820 | 2,800 | On |
| RSSI graph | `RSSI_GRAPH` | 1,756 | 1,772 | Off |
| Tone search | `TONE_SEARCH` | 1,376 | 1,360 | Off |
| Zone priority | `ZONE_PRIORITY` | 968 | 948 | Off |
| Task stacks view, **approved** | `TASK_STACKS` | 900 | 880 | Off |

- Any switch that follows another goes off with it, so a row is the whole effect of that drop. Two drops together can
  save slightly more or less than their sum.
- The two approved drops add up to 4,600 bytes on the DM-1701 and 4,592 on the MD-UV380. The sum is not measured.
- With both, the default images have about 8,500 (DM-1701) and 6,800 bytes (MD-UV380) for the feature, enough for the
  highest estimate of 6,500. The MD-UV380 maximal is about the same as its default.
- The DM-1701 maximal would have about 4,700 and its DMR IP debug link extra about 5,260. **These two may still not
  fit** at the highest estimate. The maximal is a CI build that users do not get, and it uses a different optimization,
  so its savings can differ.
- The DMR IP debug link extra already leaves out the RSSI and battery graphs.
- Every shipped digital mode stays on.

## 11. Stages

Each stage is one pull request to `releases/0.16`. The next stage starts when the one before it is accepted. A
stage that does not fit an image uses the two approved drops in that image (section 10). If it still does not fit, the
stage stops and reports the bytes.

### Stage 1: the store and the list

Contents: the store, the switch, the full page, the menu row and key function, Home, scan and Quick Watch drawing the
store, Pin on an entry, and ADR 015 Amendment 2. OK on a highlighted entry has no jump yet, and highlighting has no
effect on PTT yet. Until Stage 2, PTT on the page is refused, and Talk here stays in Quick Watch as it is today, so
that no build shows a highlight that PTT ignores. No release is made between Stage 1 and Stage 2, because this interim
state does not meet H1.

| Host test | Checks |
|---|---|
| Global list | Entries heard on several channels and zones stay, in the same order, after channel, zone, VFO, scan and Quick Watch changes |
| Dedupe | Same caller and TG; other TG; TS1 and TS2; group and private with the same number; another channel; each mode's key; FM by channel |
| Capacity | 20 entries, and the 21st drops the oldest. A refresh when full drops nothing |
| Highlight | Stays on its entry on insert, refresh and reorder. Ends when its entry is dropped |
| Opening | Opening, viewing and closing the page changes no radio state |
| Recording | Played calls, scan stops, late caller ID, own ID, FM noise shorter than one second |
| Screens | A `uiFlowTest` flow for the page on each screen size; the longest lines of section 2; an empty list |
| AnyTone | Home's list is unchanged, compared with the gallery images |

### Stage 2: the jump and the override

Contents: the override record, all modes, the highlight's PTT target, the 30-second revert, the jump, the on-screen
marks and Reply privately.

Host tests: every row of section 6, for DMR in full, and for P25, NXDN, YSF and M17 at least S1, S3, S7, S9, S10, S11
and S17. Also: opening the page and pressing PTT uses the base view's target (H1), the first Up or Down starts the
override (H2), PTT on an entry from another channel transmits nothing and tunes nothing (H11), OK and then PTT
transmits there, and no flow without a PTT press ever keys the transmitter (H6).

### Stage 3: the Quick Watch slot

Contents: section 8. Host tests: the operator's move starts the override and the Auto marker does not; the newest group
entry is used; a private entry is not; a slot with no entry uses its stored values; the revert keeps the marker; PTT stays
in `SCAN_QUICK`; an emptied or missing slot.

### Every stage

- Build every board and image of section 10, and with `CONFIG_LAST_HEARD=n`. Report the change in flash and RAM.
- Run the affected host tests. Full `ci.sh` runs only when the coordinator says so.
- Update the specifications (`radio-features.md`, `ui.md`, `debuglink.md`), ADR 015, the user documentation, the feature
  matrix, the translations, the gallery and `tests/hil/features.toml`.
- Add debug link view keys for the entries, the highlight and the override, so that a HIL test can read them.
- Attach screenshots and an interface critique to the pull request.

### Shortest bench test for Dave, after Stage 2

1. Receive calls on two talkgroups of one channel, and one call on another channel. Open Last heard and press PTT
   without touching Up or Down. The call goes to the channel's own talkgroup.
2. Highlight the entry with the other talkgroup on this channel and press PTT. The call goes to that talkgroup.
3. Wait 30 seconds. The highlight goes away, and PTT uses the channel's own talkgroup.
4. Highlight the entry from the other channel and press PTT. The radio does not transmit and says to press OK.
5. Press OK, then PTT. The call goes to the heard talkgroup on that channel.
6. Change channel and come back. The stored talkgroup is there.

## 12. RadioFoundry and work in progress

RadioFoundry (`upstream/main` at `4f755642d`) has no such list. It has the last caller on Home, the `Recent` screen and
a one-time target for the row focused in its talk target picker: PTT talks to it once, and it reverts after the reply
time. That is the closest behavior to this plan, for DMR talkgroups only. The Home and scan lists are Crucible's own.

| Work | Effect |
|---|---|
| Quick Watch layout fix for the MD-UV380 | Touches `ui_quickwatch.c`. Merge it before Stage 1 |
| PR #603, DMR data | Defines what a target change does to a waiting request (S16). Merge it before Stage 2 |
| PR #591, dual watch, and PR #590, FM Quick Monitor | Both touch channel changes. Stage 2 is based on them if they are merged |
| PR #599, PR #602 and the DM-32UV test build | Come first |

## 13. Decisions and questions for Dave

Decided on 2026-12-23:

| No. | Question | Decision |
|---|---|---|
| Q1 | May PTT on a highlighted entry from another channel tune there and talk? | No. The operator must press OK to jump first (H11) |
| Q5 | Which features may the DM-1701 and MD-UV380 images drop, if a stage does not fit? | The crash log screen and the task stacks view, only where needed. The crash log stays, and each drop is reported (section 10) |

Open:

| No. | Question | The plan until answered |
|---|---|---|
| Q2 | Should Quick Watch in Auto also use the heard talkgroup when a call moves the marker? | No, only when the operator moves it |
| Q3 | Should the list have a key by default? | No. It has a menu row, and a key can be assigned |
| Q4 | Are the five defaults right: TS1 and TS2 separate (L8), one FM entry per channel (L9), a deliberate reply for private calls (section 5), not saved at power-off (L10), the zone name on the highlighted row (L11)? | As listed |
| Q6 | Should `Recent` stay beside Last heard? | Yes. It also lists outgoing calls and distances |
| Q7 | Is refusing PTT right on a highlighted entry from another channel (H11a)? The alternative is to talk on the current channel with its own talkgroup | Refuse, so that PTT never goes somewhere other than the highlighted row |
