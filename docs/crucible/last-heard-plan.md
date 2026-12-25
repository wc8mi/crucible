<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Last heard: the plan for 0.16

| | |
|---|---|
| Status | Accepted by independent review on 2026-12-23. Stage 1 and Stage 2 are built; their measured sizes and the points that differ from this plan are in [section 10](#stage-1-measured). Talk here is left out of 0.16 and comes back later ([after the second review](#stage-2-after-its-second-review)). **On 2026-12-25 Dave decided that a highlight changes nothing about PTT.** That replaces parts of sections 3 and 6 to 8: [the behavior now](#stage-2-a-highlight-changes-nothing-about-ptt) |
| Date | 2026-12-23 |
| Baseline | `releases/0.16` at `f0346ba1a` |
| Decides | One Last heard list for the whole radio, where PTT goes from it, the screens, the stages and their tests |
| Changes | [ADR 015](adr/015-views-and-quick-watch-slots.md), A5 (Talk here, now left out of 0.16) and A6 (the Last heard page row), by its Amendment 2 |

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

### What is recorded

A voice call is recorded when the radio decodes it and knows the caller, **played or not**. ADR 015 D7 already counts
such a call as activity and as Last heard in Quick Watch, and this plan uses the same rule in every view (question Q8).

| Kind | Key | Recorded when |
|---|---|---|
| DMR | Caller ID, destination, group or private, timeslot | The caller and the destination are decoded |
| P25, NXDN | Caller ID, destination, group or private | The same |
| YSF | Callsign, DG-ID | The callsign is decoded |
| M17 | Callsign, destination | The caller and the destination are decoded |
| FM, memory channel | Channel number | The channel's tone matches, or, with no tone set, the squelch is open for one second (ADR 015 D7) |
| FM, VFO | VFO A or B, and the receive frequency | The same |

- The color code, NAC, RAN and CAN are not in the key. A change updates the entry.
- A call with no caller ID yet is not recorded. If the ID arrives late in the call, the entry is made then.
- One call updates its entry once per change, not once per frame. The age counts from the end of the call.
- An encrypted call is decoded but not played, so the rule above covers it. It carries a mark. The key and cipher are
  never stored.
- A call heard on a VFO is recorded with its frequency, and shows `VFO` in place of the channel number.

| Not recorded | Why |
|---|---|
| AM reception and FM broadcast (`view.am`, `view.bcast`) | Both use the FM mode in the code, but are not calls |
| YSF data frames, WIRES-X lists and status (`RADIO_YSF_DATA`) | No voice call |
| M17 data and voice-with-data streams (`M17_DENY_DATA`, `M17_DENY_1600`) | The radio cannot play them, and data is not a call |
| DMR data, APRS, and calls passed by the hotspot or repeater modes | Not calls to this operator |
| A call with a damaged header, or a reserved caller ID | The caller is not known |

### Names

The radio core holds the caller's ID, and a callsign only when it came over the air (YSF, M17, DMR talker alias). A
database name never enters the store.

DMR, P25 and NXDN names from the ID database are read by a UI job today (`ui_svc_caller.c`), so that a flash read never
stops the radio task. Its cache holds four names. The list uses the same job for the rows on screen: a row shows its
ID first, and the name when the job has read it. The cache grows to the rows that fit on the page (eight at most). A
P25 name still needs the P25 ID lookup setting.

### The entry

One entry holds: a serial number that is never reused, the receive frequency, the time, the caller ID and callsign,
the destination (an ID or an M17 address), the channel number, zone and position, the mode, the timeslot, the code
(CC, NAC, RAN, CAN or DG-ID) and flags. The aim is 60 bytes at most, checked at build time.

The store is one array in the radio core (`core/radio`), written by the radio task. The UI and the debug link copy one
entry at a time under the sequence lock that the scan list uses now. The array is not in `radio_view_t`, because the
firmware holds five or six copies of that structure. The UI never holds a second list.

### What it replaces

| Today | Holds | In this plan |
|---|---|---|
| Home, "stations heard" (`CONFIG_HEARD_LIST`, `ui_screens.c`) | 5 stations, played digital calls | Draws the store |
| Scan "Last caller" (`scan_heard()`, `radio_sm.c`) | 5 channels, cleared at scan start | Draws the store |
| Quick Watch Last heard, page and Talk here (`ui_quickwatch.c`) | The scan's 5 entries | Draws the store. Pin to a slot stays, as an action on an entry. Talk here is left out of 0.16 |
| `Recent` screen (`ui_app.c`) | 12 DMR and YSF calls, in and out, with GPS distance | Stays as it is. It also lists outgoing calls, so it is a call log (question Q6) |

This is with the switch on. With it off, all of these stay as they are today (section 9).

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
- A private call shows `Private` in place of the talkgroup.
- `ENC` marks an encrypted call. It is on line 1, before the age, because line 2 has no room for it.
- If line 1 is too long, the callsign or channel name is cut. The number, `ENC` and the age are never cut.
- FM shows the tone that PTT sends, which is the channel's transmit tone. The receive tone can differ or be absent.
- An NXDN call to group 0 has no talkgroup and shows `NXDN RAN 63`. Group 65535 shows `All`. The special
  destinations 65520 to 65534 show their number.

### What each mode gives the firmware today

| Mode | Caller | Destination | Code heard | Not available |
|---|---|---|---|---|
| DMR | ID, alias or database name | Group or private ID | TS and CC (`view.dmr.rx_ts`, `rx_cc`) | `rx_ts` 0 means unknown. The channel's timeslot is then used |
| P25 | ID | Group or unit ID | NAC | A callsign over the air. The name comes from the database, when the ID is in it |
| NXDN | ID | Group or unit ID | RAN | The same |
| YSF | Callsign, sometimes a radio ID | **None** | DG-ID | YSF has no talkgroup. The DG-ID takes its place in the key and for PTT |
| M17 | Callsign | Callsign, `#` group or `@ALL` | CAN | Whether a callsign is a station or a reflector |
| FM | **None** (MDC-1200 only where its receive is built) | None | **The channel's stored tone** | The tone heard is not decoded into a value, so line 2 shows the stored tone |

DMR Tier III, P25 trunking and D-STAR are off in Crucible and are not part of this plan.

## 3. Opening, highlighting and PTT

**Replaced in part on 2026-12-25.** A highlight no longer has anything to do with PTT, so H3, H5, H8 to H10, H12 and
H14 are withdrawn, and so is every refusal of PTT because of a highlighted row. H1, H4, H6, H7 and H13 stay. H2 and H11
stay in one respect: only OK or Reply privately changes whom PTT calls. The rules below are the plan as it was built
first. [The behavior now](#stage-2-a-highlight-changes-nothing-about-ptt) is in section 10. Where sections 6 to 8 give
a highlight or a slot a target, a deadline or a line that starts with `PTT: `, the same applies.

| No. | Rule | From |
|---|---|---|
| H1 | Opening or viewing the list changes nothing. No row is highlighted and PTT works as it did before. | Dave |
| H2 | The first press of Up or Down highlights an entry. Only then does the override start. | Dave |
| H3 | While an entry heard on the current channel is highlighted, PTT uses its TG, CC and TS, or the equivalent in its mode. The screen shows the target. | Dave |
| H4 | The highlight stays on the same entry when a new call reorders the list. Another entry never moves under it. | Dave |
| H5 | The override ends 30 seconds after the last activity. | Dave |
| H6 | Highlighting or selecting never keys the radio. Nothing is written to the codeplug. | Dave |
| H7 | The first Up or Down highlights the newest entry. OK does nothing until an entry is highlighted. | Plan |
| H8 | While a row is highlighted, PTT either goes to the target shown or is refused with a message. It never goes to the channel's own target instead. There is no exception. | Plan |
| H9 | Activity is a key press in the list, the end of the operator's own transmission, or a call from the highlighted caller or to the highlighted target. Other calls do not extend it. | Plan |
| H10 | Leaving the list ends the highlight and the override at once, unless PTT is held or the radio transmits: a screen opened over the list then leaves them (Dave, 2026-12-25). When the 30 seconds end, the highlight goes away too. | Plan |
| H11 | While an entry heard on another channel is highlighted, PTT never tunes or transmits on that channel. The operator must press OK first, which jumps there (section 4). | Dave |
| H12 | A new call from the highlighted caller can change the entry's channel or code. The override and the highlighted row keep the values shown when the operator highlighted it, until the highlight moves. | Plan |
| H13 | If the highlighted entry is dropped as the 21st, the highlight and the override end. During a transmission they end after PTT is released. | Plan |
| H14 | If a highlight ends by itself (H5, H13), a PTT press in the next second is refused with `Row timed out`. The operator can be pressing PTT for the row that has just gone. | Plan |

Moving the highlight never changes the channel, and the radio goes on receiving as before until PTT. From PTT until the
highlight moves or ends, the receive settings of the **current channel** (timeslot, color code, NAC, RAN, CAN or
DG-ID) follow the target, so that the reply is heard. The frequency never changes.

### What PTT and OK do on each kind of row

The line for the target (section 7) shows the text before PTT is pressed, and the refusal repeats it.

| Highlighted row | PTT | Text | OK |
|---|---|---|---|
| Group call or FM, current channel | Transmits to the heard target | The target | Jumps with the heard values |
| Group call or FM, another channel | **Refused** | `Press OK to tune` | Jumps with the heard values |
| Private call, any channel | **Refused** | `Use Reply privately` | Jumps, stored target, no override |
| All call (DMR 16777215, P25 and NXDN 65535) | **Refused** | `All call: no reply` | Jumps, stored target, no override |
| No target to answer (NXDN 65520 to 65534, P25 group 0) | **Refused** | `No target to reply to` | Jumps, stored target, no override |
| Code that this channel cannot answer (section 6, split codes) | **Refused** | `Code differs` | Jumps, stored target, no override |
| DMR call with no color code heard, or through a repeater with no timeslot heard (section 6) | **Refused** | `Code not heard` | Jumps, stored target, no override |
| Channel deleted, moved or edited, or the VFO changed | **Refused** | `Channel changed` | Does nothing but show the text |

- The check is the first step of `ptt_down()` in the radio core, before APRS, roaming, scan, dual watch or Quick Watch
  is stopped and before anything is tuned. A refused PTT therefore changes nothing. Every PTT source passes through it.
- The check does not use the Quick Watch PTT block, which has no message and is not built without Quick Watch.
- VOX does not start on a row that PTT would refuse, so speech does not repeat the refusal.
- An emergency is not refused. It ends the highlight and uses its own channel and target (S12).

### The current channel

An entry is on the current channel only when all of these are true at the moment PTT is pressed:

| Entry from | Conditions |
|---|---|
| A memory channel | The radio is not in VFO mode. The channel number, receive frequency and mode are the same. The zone may differ, because one channel can be in several zones |
| A VFO | The radio is in VFO mode on the same VFO (A or B), with the same receive frequency and mode |
| Any | No split operation, satellite session, hotspot, repeater mode or codeplug change is active |

| View | The channel compared |
|---|---|
| Channel view | The channel or VFO on screen |
| Scan holding on a call, or in the wait after it | The held channel |
| Scan searching | None. Every row needs OK, because the receiver moves about five times a second |
| Dual watch | The selected channel, not the one that the receiver is on |
| Quick Watch | The marked slot, where PTT talks (ADR 015 D5). If Auto moves the marker, the rows are compared again |

This rule is for the Last heard list. **A highlighted Quick Watch slot is different**: ADR 015 A1 says that PTT tunes
the marked slot, and that stays (section 8).

### Keys pressed just before PTT

Today PTT can overtake other keys. The input task (priority 3) sends PTT straight to the radio task (priority 4). Up,
Down, OK and Back wait in a queue for the UI task (priority 1), which can be drawing. Down and then a quick PTT would
transmit to the row before. The fix is an order that the radio core enforces:

1. The input task numbers each key event that it puts in the UI queue.
2. Each PTT press carries the number of the last key event before it.
3. The UI handles an event, sends the radio requests that it causes, and then reports that number as done. The report
   uses the same first-in, first-out radio queue, so it can never pass those requests. If a request does not fit in the
   queue, the UI sends it again and does not report the number yet.
4. The radio core holds a PTT press until the number that it carries is done, then decides what PTT does. With no key
   waiting, which is the usual case, there is no delay.
5. PTT released while held cancels it. Nothing is transmitted.
6. If the number is not done in 500 ms, PTT is refused with `Press PTT again`. Stage 1 measures the longest usual wait
   and sets the final limit.
7. If the full UI queue lost a key or still owes a knob step, the next PTT press is refused in the same way, because
   the screen does not show what the operator asked for.

The rule covers every key, not only keys in the list, because the key before PTT can also be the one that opens or
leaves the list. It therefore also corrects channel Up and then PTT. Host PTT, the 1750 Hz key and Bluetooth PTT carry
the last number too. VOX starts inside the radio core, so it reads the number there. An emergency does not wait.

The highlight does not move while the radio transmits: the UI ignores Up, Down, OK, digits and the knob in the list
until the transmission and its tail end. The radio core refuses such a request too.

## 4. Selecting an entry: the jump

| No. | Rule | From |
|---|---|---|
| J1 | OK on a highlighted entry opens the channel view on that entry's channel with the heard values set. | Dave |
| J2 | The values stay until the operator leaves the channel. The stored channel settings then return. | Dave |
| J3 | The values are marked on screen as temporary. | Dave |
| J4 | There is no 30-second revert after a jump. | Dave |
| J5 | Clear temporary ends the override in every mode and stays on the channel. It covers only some modes today (section 6). | Plan |
| J6 | A target, timeslot, color code or mode that the operator picks after the jump ends the whole override and then applies. The screen shows the full target that results. | Plan |
| J7 | A jump to an FM entry tunes the channel. There is nothing to override. | Plan |
| J8 | A jump is one request to the radio core, with the entry's serial number. The core checks the entry, leaves a scan, dual watch or Quick Watch, tunes, and sets the override in one step. If a check fails, nothing changes. | Plan |
| J9 | A jump to a VFO entry selects that VFO only if it still has the entry's frequency and mode. It never retunes a VFO, because that would change the stored VFO. | Plan |

## 5. Private calls

A private call needs a deliberate reply action (Default).

- PTT on a highlighted private entry is refused, on the current channel too (section 3).
- OK jumps to the channel with its stored target.
- **Reply privately** is a separate action in the entry's menu. It jumps to the channel and sets the caller's ID as a
  temporary private target. The operator must still press PTT.
- The action is offered for DMR, P25, NXDN and M17. YSF has no private call.

M17 has only addresses, so its destinations are sorted by these rules:

| M17 destination | Treated as |
|---|---|
| `@ALL` | A group call. It is M17's ordinary general call |
| `#` and a name (a group address) | A group call |
| The destination stored on the channel, for example a reflector | A group call |
| Any other callsign | A private call, because a station and a reflector look the same |
| A reserved address | No target to answer |

## 6. The override

### One record, applied when the transmitter is set up

The radio core holds one record: its owner (none, highlight, slot or jump), a copy of the target values, the identity of
the channel (memory or which VFO, number, receive and transmit frequency, mode) and the deadline. A highlight never
changes the channel, so there is no origin to save. The mode code reads the record where the channel's settings become
the air interface's settings, after it has compared the identity:

| Mode | Where | Work needed |
|---|---|---|
| DMR | `dmr_configure` | Target, TS and CC come from the record. The channel's own talkgroup is still heard, as for the target picker's one-time target |
| P25 | `params` in `radio_p25.c` | Group and NAC. Stored channels and VFOs both read the record |
| NXDN | `params` in `radio_nxdn.c` | Group and RAN. Group 0 is a RAN-only call, as on a stored channel. The channel's bit rate and cipher stay |
| M17 | `params` in `radio_m17.c` | Destination and CAN |
| YSF | `params` in `radio_ysf.c` | DG-ID. The temporary DG-ID of today (`temp_chan`) is not used: it does not work on a VFO, ignores separate receive and transmit DG-IDs, and stays when the same channel is selected again |

The record is never written to `view.ch`, the codeplug, the VFO memory or the settings store, nor to the fields for a
dialed target. Copying a channel to the VFO copies those fields, so the override cannot get into the VFO.

### Which target wins

In order: an emergency, the override, a reply window, a target that the operator dialed or picked, the channel's own.

- The DMR reply window wins over everything today (`effective_target` in `dmr_call.c`). A call on another talkgroup
  could take PTT away from the highlighted row. Starting an override therefore cancels a running reply window, and no
  new window opens while an override is active (question Q9 for the jump).
- Starting an override ends the target picker's one-time target, and the reverse. Only one exists at a time.

### Other transmissions while an override is active

| Transmission | Target |
|---|---|
| PTT from any source | The override, or refused (section 3) |
| WIRES-X room command (it keys without passing `ptt_down`) | The channel's own DG-ID, never the override's. Refused while a row is highlighted |
| 1750 Hz key, DTMF | FM only. They key through `ptt_down`, so section 3 applies |
| DMR data: messages, position, registration, IP, crash report | The channel's own settings. If the override changed the TS or CC, data waits or is refused with a message, by the path of PR #603 |
| APRS | Its own channel, then back. The identity check protects the return |

### DMR color code and timeslot

Corrected in Stage 2. The timeslot and color code heard are the ones to transmit on only through a repeater. PTT and OK
use one function for this (`lh_resolve` in `core/radio/radio_sm.c`), and the PTT line on the screen comes from it too.

| Channel | Target | Timeslot | Color code |
|---|---|---|---|
| Through a repeater | Heard | Heard. Unknown: refused | Heard. Unknown: refused |
| Direct | Heard | The channel's | Heard. Unknown: refused |
| Single frequency repeater user, extended range | Heard | The channel's inbound timeslot | The channel's |

A change of CC or TS resets the DMR stack: it clears "repeater heard", ends data in progress and sets up the modem
again. So a highlight changes them only at PTT, and a jump changes them once, when it tunes. The first press after that
starts as on a channel just selected: the repeater wake-up and the polite-access check run again before any voice is
sent. They are never skipped because the previous settings had passed them.

### Receive and transmit codes that differ

P25, NXDN and YSF channels can have one code for receive and another for transmit. The code heard is the repeater's
output, and sending it to the repeater's input could fail to open the repeater.

| Channel's receive code | Code heard | PTT sends |
|---|---|---|
| A specific code | The same code | The channel's own transmit code |
| Any code | Any | The code heard |
| A specific code, the same as its transmit code | Another code, in digital monitor | The code heard |
| A specific code, not the same as its transmit code | Another code, in digital monitor | Refused, `Code differs`. The transmit code for that system is not known |

- DMR and M17 have one code per channel: use the color code and timeslot, or the CAN, that was heard.
- P25 never transmits NAC F7E or F7F, which are receive wildcards. If one was heard, the channel's own transmit NAC is
  used.
- YSF DG-ID 0 is a real transmit value as well as "any" on receive.

### How the override ends

There is no single function that every channel change passes through. `set_channel()` and `enter_vfo()` miss, among
others, VFO tuning, mode changes, mode search, satellite and hotspot. They are also called by every hop of a
scan, Quick Watch and dual watch, where a highlight must survive. So the plan uses three parts:

1. **An explicit end.** One function, `override_end(reason)`, restores the stored values and publishes the change. It is
   called for operator requests and session changes, never from a background hop.
2. **A complete table.** The radio core already has one table with flags for each request type. Each type is marked as
   one that keeps the override. **A type without the mark ends it**, so a forgotten or new type is safe. A host test
   lists every type with its expected result, and fails to build when a type is added without a line.
3. **An identity check.** Before PTT and each time a mode reads the record, the channel must still be the one in the
   record. If not, the record is not used, and PTT is refused. This catches a path that parts 1 and 2 miss.

| Ends the override | Keeps it |
|---|---|
| Channel, zone, position, number entry and channel picker | PTT, monitor, volume, microphone, beep, vibration, voice prompts |
| VFO on, off, swap, step, set, transmit frequency and copy | Power and squelch |
| Mode, timeslot, color code, bandwidth, tone, split, SFR role | Settings that do not touch the channel |
| Target, contact, call back, target clear, Clear temporary | The end-of-key report and the list's own requests |
| P25, NXDN, YSF or M17 channel settings | Background hops, for a highlight and a slot |
| Scan start, step and stop, dual watch, Quick Watch, each asked by the operator | |
| Mode search, tone search, roaming to another site, satellite, hotspot, repeater mode, benches, the debug link's detour, both ways | |
| Codeplug reload, emergency, power-off | |

- Scan and Quick Watch commands end a jump. For a highlight, the scan that was already running goes on.
- Asking for the channel or VFO that is already selected also ends the override. Several functions return early
  today when nothing changes, so the end comes before that check.
- A mode's temporary setting is cleared by today's code only in part: the Clear request returns early without the
  temporary mark, and Home sends it only for that mark or a dialed DMR target. A jump sets the mark in all five digital
  modes, and the request ends the override first. Back on Home then works in every mode, in today's order.

### Safety cases

The aim of every case is that the radio transmits to what the screen shows, or does not transmit.

| No. | Case | Behavior | Test |
|---|---|---|---|
| S1 | The channel is left by any path | The three parts above | One row for each request type and each session change in the table. Each checks the target, TS, code and mark, and that the stored values are back. The same rows run with part 1 disabled in the test, to prove that part 3 alone refuses PTT |
| S2 | The same channel is selected again | Counts as leaving. The stored values return | Yes, in each mode, for a memory channel, a VFO and a zone with one channel |
| S3 | The 30 seconds end around PTT | The target is fixed for the whole transmission. The revert waits for release, and the 30 seconds then start again. Just after the revert, PTT is refused (H14) | Yes, with the time running out before, at and after the PTT press |
| S4 | The highlight moves during PTT | The UI and the core both ignore it until the transmission and its tail end | Yes, also for PTT pressed again in the tail |
| S5 | PTT is pressed right after Up, Down, OK, Back, a digit or the knob | The key order in section 3 | Yes. The test sends keys and PTT through the input code and delays the UI: PTT waits, then uses the new row; Back then PTT uses the channel; PTT released early sends nothing; the limit runs out; a lost key refuses |
| S6 | A new call arrives as PTT is pressed | The record is a copy, so a reordered list cannot change it | Yes |
| S7 | The entry's channel was deleted, moved or edited | The number, receive frequency and mode must match the codeplug. A jump looks for the channel in the entry's zone again, also when the zone is All Channels. If it is not there: `Channel changed`. The existing zone selection falls back to a nearby channel, so it is not used | Yes, one for each field |
| S8 | A VFO entry | Usable only while that VFO has the same frequency and mode. Otherwise as S7 | Yes, for VFO A and B, with the same and with different frequencies |
| S9 | The codeplug is reloaded or written | The override ends and every entry is checked again. A reload during PTT waits, as it does today | Yes |
| S10 | The channel is receive-only, transmit is inhibited, or the busy lockout applies | All transmit checks still run, against the current channel, after a jump too. The override never skips one | Yes, one for each check, and repeater wake-up and polite access after a CC or TS change |
| S11 | The channel uses encryption, or the heard call was encrypted | The channel's own privacy setting is kept. Nothing about encryption comes from the entry, so a call never becomes clear or encrypted because of the list | Yes |
| S12 | An emergency starts | The emergency's own channel and target win. The override ends | Yes |
| S13 | Power-off or restart with an override active | A highlight leaves the saved channel as it was. After a jump, the new channel is saved without the values | Yes |
| S14 | PTT with a highlighted entry during a scan, Quick Watch or dual watch | On the current channel, PTT acts as it does today, with the override's values: Quick Watch stays in Quick Watch (ADR 015 A1), a scan stops. On another channel, PTT is refused before anything stops or tunes | Yes, each one with a current and another channel, and with the scan moving on while the entry is highlighted |
| S15 | PTT from VOX, Bluetooth, USB, a host, the 1750 Hz key or DTMF | The same check, the same order rule and the same target as the PTT key | Yes, each source, accepted and refused |
| S16 | A DMR data request is waiting when the target changes | PR #603 defines this: the request ends or is cut. The override uses that path. Stage 2 was built before #603 merged: a request is refused as busy while an override changes the timeslot or color code | Yes, after #603 merges |
| S17 | No write to the codeplug or the settings | The test compares the codeplug image, the VFO memory and the settings record before and after every flow, including a copy to the VFO | Yes |
| S18 | PTT on any row that section 3 refuses | Nothing is transmitted, no channel is tuned, no scan stops, and the text shows. PTT held while OK is pressed does not transmit after the jump: PTT must be released and pressed again | Yes, each kind of row. The test asserts no transmission and no retune |
| S19 | The clock wraps, or the list is a day old | Ages and deadlines use the wrap-safe difference, and the age stops counting at a fixed maximum | Yes |
| S20 | A DMR reply window for another talkgroup is running, or a call ends while an override is active | PTT goes to the override's target | Yes, both, also when the override's target is the channel's own talkgroup |
| S21 | A WIRES-X command, DMR data or APRS goes out with an override active | It never uses the override's values | Yes, each one |

A transmit test hook in the host simulation records the destination, code, timeslot and frequency of every
transmission. Each test asserts these values, not only the view.

## 7. Screens and keys

The strip at the top shows `Last heard` and the position, and the zone name when a row is highlighted. **While a row is
highlighted, the target line takes the place of the key hint at the bottom**, so that it costs no row. It shows what PTT
does in the warning color, or inverse on a mono screen: `PTT: ` and the target, or the text of section 3. It uses the
smallest font. Where the longest target does not fit, `PTT: ` goes first and the target is never cut.

| Screen | Boards | Usable area | Row font | Characters | Entries on the page | Target line |
|---|---|---|---|---|---|---|
| 128×64, mono | MD-9600 | 128×64 | 5×8 | 25 | 2 | 25 |
| 160×128 | MD-UV380, DB25-D PRO | 160×128 | 6×12 | 26 | 4 | 32 |
| 160×120 visible | DM-1701 | 160×120 | 6×12 | 26 | 3 | 32 |
| 240×320 | DM-32UV, DM-36 | 220×310 | 9×18 (8×16 with the smaller text) | 24 (27) | 7 (8) | 27 |
| 160×128 | AnyTone AT-D578UV | | | | No page (section 9) | |

- The counts are the height between the strip and the hint row, divided by two lines: 103 / 24 on 128 rows, 95 / 24 on
  120, 253 / 36 on the tall screens, 47 / 16 on the MD-9600. Stage 1 confirms them with the layout check and the
  gallery. Space between rows on the tall screens can cost one entry.
- The longest line has 24 characters, so it fits on every screen, with only 4 pixels left on the tall ones and 8 on the
  MD-9600. The highlight is therefore a filled bar and not a marker character, and the scroll bar is 2 pixels wide.

### The short list on the main view

Home draws a passive list today: one line per station, no focus, only in a digital mode, and nothing at 128×64.

| Screen | Room | In this plan |
|---|---|---|
| 240×320 class | About 180 pixels | 4 or 5 entries, two lines each |
| 160×128 | 37 pixels | 3 entries, one line each: number, caller, talkgroup, age |
| 160×120 | 29 pixels | 2 entries, one line each |
| 128×64 | One line | None, as today. The page is the way to the list |

- It shows the newest entries of the whole list, so it also shows on an FM channel. AM and FM broadcast keep their
  own screens.
- It stays passive. Up, Down and OK on the main view already change the channel and open the main menu, and none of the
  keys there is free on every radio. How the main view opens the page is therefore question Q3.

### Ways to the page

| Reach | How |
|---|---|
| Main menu | A new `Last heard` row, added **after** the rows of today, so that no digit shortcut moves. Where the grid of nine is full, it is on the second page. It needs an icon |
| Any screen | A new key function that the user can assign to a key. It has no key by default |
| Hold Up/Down on the main view | One more choice in the setting that exists (Fast, Scan, Quick Watch, Nothing). The default does not change |
| Quick Watch | Down past the last slot, or past Add channel. This exists today only on the 128×64 and the tall screens. Stage 1 adds it to the 160×120 and 160×128 screens, and it opens the one shared page everywhere |
| Scan | From the scan's own list, by OK |

In the list: Up, Down and the knob highlight, OK jumps, and Back leaves. The actions of an entry (Reply privately, Talk
here in Quick Watch, Pin to Quick Watch) open with the context key (`ACT_CONTEXT`: `#` on the handhelds, P2 or the
microphone's `#` on the mobiles). On a radio with no context key, a long OK opens them, as in other lists.

ADR 015 A6 says that PTT does not key on the Last heard page. Amendment 2 replaces that row: PTT works as on the view
the list was opened from until an entry is highlighted, and then by section 3.

## 8. Quick Watch slots

| No. | Rule | From |
|---|---|---|
| Q-1 | Highlighting a slot makes PTT use the heard TG, CC and TS, or the equivalent. The screen shows it. It reverts 30 seconds after the last activity | Dave |
| Q-2 | The values are those of the newest group entry heard on that slot's channel. With no such entry, or one that section 3 would refuse, the slot's stored values are used, and the screen shows those | Plan |
| Q-3 | Only the operator's Up, Down or digit key starts it. In Auto, the marker follows calls and PTT uses the slot's stored values | Plan, question Q2 |
| Q-4 | After the revert, the marker stays on the slot. Only the values go back | Plan |

The marker still decides the channel (ADR 015 D5 and A1): PTT on a marked slot tunes it and talks. H11 is about rows of
the Last heard list, not about slots. This stage changes only the target on that channel. The record names the slot's
channel, so the hops of the scan do not end it, and it applies only when the receiver is on that channel. The order rule
of section 3 covers a digit or Down followed by PTT.

## 9. Boards and the switch

A new switch, `CONFIG_LAST_HEARD`, builds the store of 20, the page, the jump and the override.

| Image | Switch | Effect |
|---|---|---|
| Default and maximal, the six radios with a page in section 7 | On | Everything |
| Hotspot images of the same radios | On. They have more than 170,000 bytes free | The page, the jump and the override. They have no scan and no Quick Watch |
| AnyTone (`d578uv`, `d578uva`) | Off, and in `MAXIMAL_SKIP`, so that the maximal build does not turn it on | No new feature |

- **With the switch off, the code of today is built unchanged**: Home's five stations and the scan's five channels.
  They use other keys than the new store, so sharing it would change what the AnyTone radios show. The cost is that two
  versions stay in the tree while a board has the switch off.
- The switch needs no other switch. The store and the page build with only FM, without DMR, scan, Quick Watch or Home's
  list. Each part that draws the store is guarded by its own switch as well.
- The key order of section 3 is built with the switch, so the AnyTone radios do not change.
- Stage 1 adds the switch to `config/features.mk`, `core/config.h`, `config/crucible.mk`, both AnyTone `config.mk`
  files, the feature matrix, `[ci] matrix` in `crucible.toml`, and `site/crucible/docs/docs.toml` or a documentation
  page.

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

The MD-UV380 10 W image, the MD-9600 extras and the AnyTone boards were measured in [Stage 1](#stage-1-measured).

### What the feature costs

| Item | Bytes | Basis |
|---|---|---|
| RAM, 20 entries | 1,200 at most | Estimate, 60 bytes each. The same on every board |
| RAM, the override record | 60 | Estimate |
| RAM, additions to `radio_view_t` | 48 | Estimate, 8 bytes (state, reason, serial number) in up to six copies |
| RAM, the UI's one-entry copy | 60 | Estimate. It is static, because the UI task's stack has about 8 bytes to spare |
| RAM, names for the rows on screen | 160 | Estimate, four more in the cache |
| RAM, the key order | 16 | Estimate |
| RAM, lists replaced | -380 | 200 (scan) and 180 (Home, from the map file) |
| RAM, net | **About +1,170** | Estimate. The least free today is 24,164, so it fits every board with the switch on |
| Flash, code replaced | About -2,000 | Estimate, from the sizes of the functions listed in section 1 |
| Flash, Stage 1 net | +1,000 to +3,000 | Estimate, with the key order and the PTT check |
| Flash, Stage 2 net | +2,000 to +3,500 | Estimate |
| Flash, Stage 3 net | +300 to +1,000 | Estimate |

By these estimates the total is +3,300 to +7,500 bytes. **The MD-UV380 images and the DM-1701 maximal and DMR IP
debug link images are likely not to fit without a drop. The DM-1701 default may not fit.** The other radios have room.

### Drops

Dave approved two drops, for use only if a stage needs the flash: the crash log screen and the task stacks view. The
crash log itself stays. The rules:

- A drop is made only in an image that does not fit without it, and one drop is made if one is enough.
- Each drop is reported with its image, its bytes and what the user loses.
- Any other drop needs Dave's decision. The stage stops and reports.
- A default image drops a feature in the board's `config.mk`. The maximal build turns such a switch on again, so a drop
  there also needs a line in that board's `MAXIMAL_SKIP`.

| Approved drop | What goes | What stays |
|---|---|---|
| `CRASH_SCREEN` | Settings > Advanced > Crash log, with its Clear. `CRASH_REPORT` follows it, so the radio can no longer send a crash report over DMR data | The crash log. The debug link still shows and clears the record |
| `TASK_STACKS` | The debug link's `tasks` section, each task's least free stack. This is not a screen on the radio. `tests/hil/test_task_stacks.py` cannot run on that image | The stack check at build time, and the crash log's record of a stack overflow |

Both are already off in the MD-9600 default image. Voice prompts, approved before, are off in these images and give
nothing more here. The table lists every measured candidate. Each row is the default image built with only that switch
off.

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
- The two approved drops add up to 4,600 bytes on the DM-1701 and 4,592 on the MD-UV380. Measured together in Stage 1: 4,600 on the DM-1701
  default, 4,540 on its maximal image and 4,612 on the MD-UV380.

| Image | Free with both drops | Against the estimate of 3,300 to 7,500 |
|---|---|---|
| DM-1701 default | About 8,500 | Fits |
| MD-UV380 default | About 6,800 | Fits, except near the highest estimate |
| MD-UV380 maximal | About 6,800 | The same |
| DM-1701 DMR IP debug link extra | About 5,260 | **May not fit** |
| DM-1701 maximal | About 4,700 | **May not fit** |

- Users do not get the last two images. If one does not fit after both drops, question Q10 applies.
- The maximal build uses a different optimization, so its savings can differ. The DMR IP extra already leaves out the
  RSSI and battery graphs.
- Every shipped digital mode stays on.

### Stage 1, measured

2026-12-23, Arm GCC 15.2 on a Mac and C-SKY GCC 15.2, no warnings. "Change" includes the drops. The sizes
are after the review of the first build, from a clean tree.

| Board | Image | Baseline | Stage 1 | Change | Free | Drop |
|---|---|---|---|---|---|---|
| DM-1701 | default | 733,376 | 736,832 | +3,456 | 448 | Task stacks view |
|  | hotspot | 559,872 | 565,748 | +5,876 | 171,532 | None |
|  | maximal | 737,176 | 737,212 | +36 | 68 | Both |
|  | extra: DMR IP debug link | 736,616 | 736,464 | -152 | 816 | Both |
|  | extra: bench diagnostics | 733,660 | 734,684 | +1,024 | 2,596 | Crash log screen |
|  | Chinese | 722,280 | 726,624 | +4,344 | 10,656 | Task stacks view, from the default image |
| MD-UV380 | default | 735,044 | 735,916 | +872 | 1,364 | Crash log screen |
|  | 10 W | 735,088 | 735,956 | +868 | 1,324 | Crash log screen |
|  | hotspot | 561,212 | 567,072 | +5,860 | 170,208 | None |
|  | maximal | 735,048 | 735,916 | +868 | 1,364 | Crash log screen |
|  | Chinese | 723,924 | 725,088 | +1,164 | 12,192 | Crash log screen, from the default image |
| MD-9600 | default | 717,828 | 721,136 | +3,308 | 16,144 | None |
|  | hotspot | 537,200 | 541,900 | +4,700 | 195,380 | None |
|  | maximal | 711,944 | 714,812 | +2,868 | 22,468 | None |
|  | extra: no transmit | 704,672 | 707,932 | +3,260 | 29,348 | None |
|  | extra: V5 only | 717,252 | 720,560 | +3,308 | 16,720 | None |
| DM-32UV | default | 834,216 | 838,084 | +3,868 | 63,036 | None |
|  | hotspot | 597,216 | 603,488 | +6,272 | 297,632 | None |
|  | maximal | 854,336 | 858,300 | +3,964 | 42,820 | None |
| DM-36 | default | 822,640 | 826,800 | +4,160 | 74,320 | None |
|  | hotspot | 588,268 | 593,724 | +5,456 | 307,396 | None |
|  | maximal | 842,200 | 846,068 | +3,868 | 55,052 | None |
| DB25-D PRO | default | 791,668 | 797,236 | +5,568 | 99,788 | None |
|  | hotspot | 543,944 | 549,368 | +5,424 | 347,656 | None |
|  | maximal | 820,112 | 826,296 | +6,184 | 70,728 | None |

After `releases/0.16` was merged in (PTT keys only the channel the screen names), with the same compiler, 2026-12-24. The
DM-1701 no longer fit with the two drops above: the default was over by 200 bytes, the maximal by 288 and the DMR IP
extra by 168. Dave approved one more drop for each. "Saves" is what that drop frees.

| Image | One more drop | Saves | Flash | Free |
|---|---|---|---|---|
| DM-1701 default | Crash log screen (the crash log stays) | 3,680 | 733,820 | 3,460 |
| DM-1701 maximal | Mic test | 3,768 | 733,824 | 3,456 |
| DM-1701 extra: DMR IP debug link | The Last heard list; the task stacks view is back | 3,932 | 733,540 | 3,740 |
| DM-1701 extra: bench diagnostics | None | | 735,304 | 1,976 |
| DM-1701 hotspot | None | | 565,756 | 171,524 |
| DM-1701 Chinese | Crash log screen, from the default image | | 723,872 | 13,408 |
| MD-UV380 default | None | | 736,352 | 928 |
| MD-UV380 10 W | None | | 736,392 | 888 |
| MD-UV380 maximal | None | | 736,356 | 924 |
| MD-UV380 hotspot | None | | 567,104 | 170,176 |
| MD-UV380 Chinese | None | | 726,428 | 10,852 |

- Measured on the first build: without a drop, the DM-1701 default is over by 364 bytes, the DM-1701 bench diagnostics
  image by 1,092, the MD-UV380 default by 1,956 and the 10 W image by 1,984. On the MD-UV380 the task stacks view
  alone is not enough. On the DM-1701 maximal image the crash log screen alone is not enough.
- The AnyTone boards have the switch off. Shared code added 84 to 216 bytes to them in the first
  build (default and maximal images).
- RAM grows by 144 bytes on the DM-1701 default image, 160 on the MD-9600 and about 1,120 on the DM-32UV and DM-36.
- Q10 does not arise: both DM-1701 images fit. Stage 2 starts from the free bytes after the
  merge (the table above) and needs more room on the MD-UV380. Its first step is to measure.

Stage 1 differs from this plan in these points: a satellite session records no calls, and an FM call with the squelch held
open counts only when its tone matches.

### Stage 2, measured

2026-12-23, the same compilers, no warnings. "Change" is against Stage 1 and includes the new drops.

| Board | Image | Stage 1 | Stage 2 | Change | Free | Drop |
|---|---|---|---|---|---|---|
| DM-1701 | default | 736,832 | 735,828 | -1,004 | 1,452 | Crash log screen, added |
|  | hotspot | 565,748 | 569,004 | +3,256 | 168,276 | None |
|  | maximal | 737,212 | 735,828 | -1,384 | 1,452 | Microphone test, added |
|  | extra: DMR IP debug link | 736,464 | 739,220 | +2,756 | **1,940 over** | None added |
|  | extra: bench diagnostics | 734,684 | 736,888 | +2,204 | 392 | None added |
| MD-UV380 | default | 735,916 | 738,400 | +2,484 | **1,120 over** | None added |
|  | 10 W | 735,956 | 738,440 | +2,484 | **1,160 over** | None added |
|  | hotspot | 567,072 | 570,356 | +3,284 | 166,924 | None |
|  | maximal | 735,916 | 738,400 | +2,484 | **1,120 over** | None added |
| MD-9600 | default | 721,136 | 723,812 | +2,676 | 13,468 | None |
|  | hotspot | 541,900 | 544,880 | +2,980 | 192,400 | None |
|  | maximal | 714,812 | 717,732 | +2,920 | 19,548 | None |
| DM-32UV | default | 838,084 | 840,876 | +2,792 | 60,244 | None |
|  | hotspot | 603,488 | 606,520 | +3,032 | 294,600 | None |
|  | maximal | 858,300 | 861,408 | +3,108 | 39,712 | None |
| DM-36 | default | 826,800 | 829,280 | +2,480 | 71,840 | None |
|  | hotspot | 593,724 | 597,316 | +3,592 | 303,804 | None |
|  | maximal | 846,068 | 848,892 | +2,824 | 52,228 | None |
| DB25-D PRO | default | 797,236 | 800,176 | +2,940 | 96,848 | None |
|  | hotspot | 549,368 | 552,760 | +3,392 | 344,264 | None |
|  | maximal | 826,296 | 828,968 | +2,672 | 68,056 | None |

Drops, approved by Dave on 2026-12-23: the crash log screen in the DM-1701 default image (the crash log stays) and the
microphone test in its maximal image. The default image has no microphone test already. With these drops both images
have the same size.

**Four images do not fit**, and nothing else was dropped: the MD-UV380 default, 10 W and maximal images, and the
DM-1701 DMR IP debug link extra, which users do not get. The table shows what was measured for a decision. None of it is in
the build.

| Image | Left out as well | Flash | Free |
|---|---|---|---|
| MD-UV380 default and maximal | Task stacks view | 737,436 | **156 over** |
| MD-UV380 10 W | Task stacks view | 737,464 | **184 over** |
|  | Tone search | 737,172 | 108 |
|  | RSSI graph | 736,876 | 404 |
|  | Task stacks view and zone priority | 736,528 | 752 |
| DM-1701 DMR IP extra | Tone search | 737,800 | **520 over** |
|  | Tone search and zone priority | 736,844 | 436 |

A size moves by up to about 230 bytes with the version name and the build machine, so an image with less than that to
spare is not certain to fit everywhere.

On the MD-9600 default image the whole feature is 5,732 bytes, measured with the switch on and off.

Stage 2 differs from this plan in these points:

- **Timeslot and color code**: the table in [section 6](#dmr-color-code-and-timeslot). The plan used the values heard on every
  channel, which is wrong on a direct channel and for a single frequency repeater.
- **One target for each press.** The target is fixed when PTT is pressed. In the modes that set up again after the permit
  tone, a press whose channel or target changed in between is refused. DMR sends to the target shown at the press.
- PTT pressed again while an ended target is still on the air is refused for that moment.
- A PTT on a highlighted row replaces the target of an earlier jump, because there is one record. When the highlight
  ends, the channel's own target is used.
- A request of the operator during a transmission ends the override after the transmission.
- A WIRES-X request ends a jump, and is refused on every highlighted row.
- A row heard on a trunked channel only tunes.
- An emergency that starts during a transmission to a temporary target begins when that transmission ends.
- Talk here is left out ([after the second review](#stage-2-after-its-second-review)).

### Stage 2, after its first review

The review found ways for PTT to call a target that the screen did not show. The rule is now in one place,
`lh_ptt_why()` in the radio core: with an entry highlighted, a press is taken only when the last frame on the display
showed the target as it is now ([radio-features.md](../spec/radio-features.md) 2.2b). A screen that does not draw the
target line is refused without any code of its own. J1, J2 and J4 stay: after a jump, Home keeps the heard values.

| # | What the operator sees | Where to change it |
|---|---|---|
| 1 | PTT in the actions of an entry is refused with `Press Back first` | `lh_ptt_why()`, the case of no line shown |
| 2 | The target line and Home after a jump show the timeslot and the code that are sent, `TG 91 TS2 CC1` | `ui_lh_target()` |
| 3 | The scan's list has the target line in place of its key hint while an entry is highlighted | `ui_lh_draw_list()` |
| 4 | A message on a list with an entry highlighted is drawn above the target line | `ui_lh_draw_list()` |
| 5 | OK and Reply privately clear a talkgroup that the operator dialed before. A highlight does not | `lh_tune()` |
| 6 | After a jump, Home's NAC, RAN, CAN or DG-ID is the one that PTT sends, not the channel's | `code_shown()` in `ui_screens.c` |
| 7 | After a jump, PTT inside an ordinary menu calls the target that Home showed, as it does for a stored channel | `lh_ptt_why()`: it checks the screen only while an entry is highlighted |
| 8 | With the backlight fully off and an entry highlighted, the first PTT is refused and lights the display. A dimmed display counts as shown | `ui_lh_report()`, its `dark` argument |

A newer call of the highlighted entry no longer changes the row (H12). Only the NACs F7E and F7F mean any code; they are
never sent. A P25 radio with the ID 65535 can be called with Reply privately.

#### Sizes after the first review

2026-12-24, the same compilers, no warnings, and every task's stack fits in the images that link. "Change" is against
the table of [Stage 2, measured](#stage-2-measured). No drop was added.

| Board | Image | Flash | Change | Free |
|---|---|---|---|---|
| DM-1701 | default | 736,904 | +1,076 | 376 |
|  | hotspot | 570,108 | +1,104 | 167,172 |
|  | maximal | 736,904 | +1,076 | 376 |
|  | extra: DMR IP debug link | 740,388 | +1,168 | **3,108 over** |
|  | extra: bench diagnostics | 738,076 | +1,188 | **796 over** |
| MD-UV380 | default | 739,436 | +1,036 | **2,156 over** |
|  | 10 W | 739,480 | +1,040 | **2,200 over** |
|  | hotspot | 571,432 | +1,076 | 165,848 |
|  | maximal | 739,436 | +1,036 | **2,156 over** |
| MD-9600 | default | 724,936 | +1,124 | 12,344 |
|  | hotspot | 545,884 | +1,004 | 191,396 |
|  | maximal | 718,832 | +1,100 | 18,448 |
| DM-32UV | default | 841,972 | +1,096 | 59,148 |
|  | hotspot | 607,584 | +1,064 | 293,536 |
|  | maximal | 862,576 | +1,168 | 38,544 |
| DM-36 | default | 830,280 | +1,000 | 70,840 |
|  | hotspot | 598,396 | +1,080 | 302,724 |
|  | maximal | 850,060 | +1,168 | 51,060 |
| DB25-D PRO | default | 801,272 | +1,096 | 95,752 |
|  | hotspot | 554,064 | +1,304 | 342,960 |
|  | maximal | 830,020 | +1,052 | 67,004 |

**Five images do not fit**: the MD-UV380 default, 10 W and maximal images, and both DM-1701 debug extras, which users do
not get. The bench diagnostics extra fitted before. The DM-1701 default and maximal images have 376 bytes free, close to
the 230 bytes that a size moves with the version name and the build machine.

No single drop is enough for the MD-UV380 now. Measured for a decision, none of it in the build:

| Image | Left out as well | Free |
|---|---|---|
| MD-UV380 default | Task stacks view | **1,216 over** |
|  | Tone search | **720 over** |
|  | RSSI graph | **628 over** |
|  | Task stacks view and zone priority | **296 over** |
|  | Task stacks view and tone search | 236 |
|  | Task stacks view and RSSI graph | 336 (10 W: 292) |
|  | RSSI graph and tone search | 824 |
|  | Last heard | 1,920 |
| DM-1701 bench diagnostics extra | Task stacks view | 84 |
|  | RSSI graph | 636 |
| DM-1701 DMR IP extra | Tone search and zone priority | **768 over** |
|  | Last heard | 4,324 |

### Stage 2, after its second review

The review found that Talk here in Quick Watch could transmit with less than the call had, or on a channel that the
screen did not name. Checking every path to PTT found the same fault in two older places. Dave decided on 2026-12-24:

| Decision | Where |
|---|---|
| Talk here is left out of 0.16 on every radio and comes back in a later release. A highlighted call with PTT, OK to tune its channel, Reply privately and Pin to a slot stay in Quick Watch | [ADR 015](adr/015-views-and-quick-watch-slots.md), Amendment 2, item 6 |
| The MD-UV380 default, 10 W and maximal images leave out the task stacks view and the battery graph. The crash log stays | `boards/mduv380/config.mk` |
| The two DM-1701 debug extras leave Last heard out, and get their crash log screen back (the DMR IP one lost it again, [below](#stage-2-with-the-channel-lock-of-612)) | `boards/dm1701/board.toml` |

The other changes:

| # | What the operator sees | Where to change it |
|---|---|---|
| 1 | Dual watch and Quick Watch: when the selected channel or the marked slot can't be tuned, PTT is refused. Before, it transmitted on the channel the receiver was on. A WIRES-X request follows the same rule | `ptt_untuned()` |
| 2 | The backlight goes off only after the radio core knows that the target line can't be read, so the first PTT in the dark never calls anyone | `ui.c`, `ui_lh_report()` |
| 3 | OK on an entry while a PA level is stored, or while the P25 parrot or the microphone test runs, is refused with a message and no tone. Before, the keys and PTT stayed blocked | The top of `key_filter()` |
| 4 | An entry heard on a VFO is answered with that VFO's own codes, not those of the channel in use | `lh_resolve()` |

#### Sizes after the second review

2026-12-24, the same compilers, no warnings, and every task's stack fits. "Change" is against
[the first review](#sizes-after-the-first-review), and includes the drops above. **Every image fits.**

| Board | Image | Flash | Change | Free |
|---|---|---|---|---|
| DM-1701 | default | 737,152 | +248 | 128 |
|  | hotspot | 570,356 | +248 | 166,924 |
|  | maximal | 737,112 | +208 | 168 |
|  | extra: DMR IP debug link, without Last heard | 736,820 | -3,568 | 460 |
|  | extra: bench diagnostics, without Last heard | 733,980 | -4,096 | 3,300 |
| MD-UV380 | default | 736,040 | -3,396 | 1,240 |
|  | 10 W | 736,084 | -3,396 | 1,196 |
|  | hotspot | 571,680 | +248 | 165,600 |
|  | maximal | 736,044 | -3,392 | 1,236 |
| MD-9600 | default | 725,144 | +208 | 12,136 |
|  | hotspot | 546,500 | +616 | 190,780 |
|  | maximal | 718,912 | +80 | 18,368 |
| DM-32UV | default | 842,016 | +44 | 59,104 |
|  | hotspot | 607,808 | +224 | 293,312 |
|  | maximal | 862,600 | +24 | 38,520 |
| DM-36 | default | 830,340 | +60 | 70,780 |
|  | hotspot | 598,616 | +220 | 302,504 |
|  | maximal | 850,080 | +20 | 51,040 |
| DB25-D PRO | default | 801,416 | +144 | 95,608 |
|  | hotspot | 554,300 | +236 | 342,724 |
|  | maximal | 830,152 | +132 | 66,872 |

The DM-1701 has almost nothing left. Built with a release version name and the packaging tool's settings, its default image
is 737,204 bytes: **76 bytes free**. Another machine can add more than that, and the next change to shared code probably
needs a drop first. The MD-UV380 10 W image has 1,120 bytes free with the same settings.

### Stage 2, with the channel lock of #612

Merged with `releases/0.16` at `deb4d404a` on 2026-12-25. [Radio features 2.2c](../spec/radio-features.md) now also
covers the highlighted entry:

| Case | Result |
|---|---|
| OK, the entry's menu or Reply privately while PTT is held or the radio transmits | Refused with "Release PTT first" or "Transmitting, try again". The channel, the highlight and the target stay |
| A request that the lock refuses | It ends neither the highlight nor a temporary target |
| A WIRES-X request while locked | Refused; the temporary target stays |
| A codeplug change that is still waiting at the PTT press, and that changes the entry's channel or ends a jump's target | The press is refused with "Channel changed". Before, the channel was read after the target was checked |

**What ends the temporary target (Dave, 2026-12-25).** The rule is turned around. What it said about the highlight was
replaced later the same day (the next section). In plain words:

- The highlighted entry, or the target after OK, ends when the operator chooses another channel, talkgroup or contact,
  or something that takes over the channel, such as a scan. Nothing the radio does by itself ends it, apart from the 30
  seconds, a dropped entry and an edited codeplug.
- While PTT is held or the radio transmits, no request ends it. The operator can open Contacts, Talkgroups, Recent or Find
  meanwhile; Back shows the entry again, and the next press calls it.
- PTT with a contact or talkgroup focused on one of those screens calls that one, since that is what the screen shows.
  The entry ends with that press.
- On any other screen over the list PTT is refused with "Press Back first".

The two lists, what ends it and what does not, are in [radio features 2.2b](../spec/radio-features.md). A request type
added later ends nothing until it is marked `RQ_ENDS_TARGET`. Before, it was the other way: a settings save, a codeplug
reload, a privacy change or Quick Watch's Hold during a transmission ended the entry, and so did opening Contacts.

`ptt_untuned()` is gone: `talk_here()` refuses such a press for every kind of scan.

No firmware was built for this merge, so **no size below the second review's table is current**. To settle at
test-release time:

| Image | Drops now | Question |
|---|---|---|
| DM-1701 default | Crash log screen, task stacks view, battery graph | Does it fit? It had 128 bytes free with the battery graph in and without #612 |
| DM-1701 maximal | Crash log screen, task stacks view, mic test | It had 168 bytes free without #612, so it may not fit. Leaving its battery graph out is not decided |
| DM-1701 debug extras | Last heard; the DMR IP one also the crash log screen | Do they fit? The DMR IP one was over by 44 bytes with that screen in |
| MD-UV380 default, 10 W, maximal | Crash log screen, task stacks view, battery graph | Do they fit? They had 1,196 to 1,240 bytes free without #612 |

### Stage 2: a highlight changes nothing about PTT

Dave, 2026-12-25: highlighting a row changes nothing about PTT. OK jumps to that channel or talkgroup, and then PTT
works as usual. The expected behavior:

| No. | The operator | PTT |
|---|---|---|
| B1 | Opens the list, moves the highlight, waits, opens the entry's menu, or leaves the list | As without the list: the channel and the target of the view the list was opened from |
| B2 | Presses OK on an entry that has a target | Calls that target on that channel, with the code and timeslot heard, once Home names them. No time limit |
| B3 | Presses OK on an entry without one (a private or all call, a code that is not known) | Calls the channel's own target, which Home names |
| B4 | Presses PTT before the screen has drawn a target that was set or has ended | Refused with "Channel changed". The next press, after the frame, calls what the screen names |
| B5 | Focuses a DMR contact or talkgroup and presses PTT | Calls that one, if PTT talks on a DMR channel. After its reply window the target of OK is back |
| B6 | Presses OK while PTT is held, the radio transmits, or the end of a timed-out call is still on air | OK is refused, and nothing changes |

Three failures of the design before, each with a host test for the failure and for the next valid action:

| Failure | Why it can't happen now | Test (`radioFeaturesTest.c`, `uiFlowTest.c`) |
|---|---|---|
| PTT on a focused DMR contact could transmit on the channel's talkgroup. The target of the highlight ended in that press, and the one-time target was compared with the view's old target | The target is asked from the DMR stack at the press (`dmr_call_tx_target()`), not from the view | `test_last_heard_focus_ended`: the press calls the contact, and so does the next one; then the channel's own target is back |
| Under dual watch, Quick Watch or a scan, the mode of the channel being received decided whether a focused contact counts, not the mode of the talk channel | `target_shown()` runs after `talk_here()` has loaded the talk channel | `test_last_heard_focus_watch`: both directions under each of the three |
| After the operator left the list during a transmission, the next PTT was refused with "Row timed out" | There is no time limit, no row in the radio core and no such refusal | The flows `LH Back while transmitting, and the next press transmits` and `LH Contacts opened while transmitting, Back after the call, and PTT` |

Deleted: the highlight's request and record in the radio core, its 30 seconds and the one-second refusal after it, the
check of the drawn line, the report of the dark display, the `PTT: ` line with its texts, and the four refusals that only
a highlight had (`HERE`, `TUNE`, `PRIVATE`, `TIMEOUT`). One check is left for whom PTT calls: the screen reports the
channel and the temporary target it drew, and the radio core compares both right before it keys
([radio features 2.2b and 2.2d](../spec/radio-features.md)).

No firmware was built, so the sizes to settle are those of the table above.

## 11. Stages

Each stage is one pull request to `releases/0.16`. The next stage starts when the one before it is accepted. A
stage that does not fit an image uses the two approved drops in that image (section 10). If it still does not fit, the
stage stops and reports the bytes.

### Stage 1: the store and the list

First, measure the images not measured yet: the MD-UV380 10 W image, which users get, the MD-9600 extras and both
AnyTone boards. Then measure the drops together on the DM-1701 and MD-UV380.

Contents: the store, the switch, the full page, the menu row and key function, Home, scan and Quick Watch drawing the
store, Pin on an entry, **the key order and the PTT check of section 3**, and ADR 015 Amendment 2.

There is no override and no jump yet. With no row highlighted, PTT already works as H1 says. With any row highlighted,
PTT is refused, so no build shows a highlight that PTT ignores. OK does nothing, and Talk here works as it did before.
No release is made between Stage 1 and Stage 2, because this state does not meet H3.

| Host test | Checks |
|---|---|
| Global list | Entries heard on several channels and zones stay, in the same order, after channel, zone, VFO, scan and Quick Watch changes |
| Dedupe | Same caller and TG; other TG; TS1 and TS2; group and private with the same number; another channel; each mode's key; FM by channel, and by frequency on VFO A and B |
| Capacity | 20 entries, and the 21st drops the oldest. A refresh when full drops nothing |
| Highlight | Stays on its entry on insert, refresh and reorder. Ends when its entry is dropped |
| Opening | Opening, viewing and closing the page changes no radio state |
| Recording | Played, not played and encrypted calls, scan stops, late caller ID, own ID, FM noise shorter than one second, and each line of "Not recorded" |
| Names | A slow or missing database shows the ID and never blocks the radio core. More rows than the cache holds |
| Key order | S5, S4 and S15, through the input code with a delayed UI. PTT with no key waiting has no delay |
| PTT check | S18 for each kind of row. No highlight: PTT as today |
| Screens | A `uiFlowTest` flow for the page on each screen size; the longest lines of section 2 and of the target line; an empty list; the digits of the main menu are unchanged |
| AnyTone | Home's list and the scan list are unchanged, compared with the gallery images, and the image size is unchanged |

### Stage 2: the jump and the override

Starts after PR #603 is merged. Contents: the override record, all modes, the highlight's PTT target, the 30-second
revert, the jump, the on-screen marks and Reply privately.

Host tests: every row of section 6 for DMR. For P25, NXDN, YSF and M17: S1, S2, S3, S7 to S11, S13, S17, S18, S21
where the mode has it, the split codes and Clear temporary. Also: opening the page and pressing PTT uses the base
view's target (H1), the first Up or Down starts the override (H2), OK and then PTT transmits on the new channel, and
no flow without a PTT press ever keys the transmitter (H6).

### Stage 3: the Quick Watch slot

Contents: section 8. Host tests: the operator's move starts the override and the Auto marker does not; the newest
group entry is used; a private entry is not; a slot with no entry uses its stored values; the revert keeps the marker;
PTT stays in `SCAN_QUICK`; the scan's hops do not end the override; a digit and then PTT with a delayed UI; an emptied
or missing slot.

### Every stage

- Build every board and image of section 10, and with `CONFIG_LAST_HEARD=n`. Build with the switch on and each of
  `CONFIG_DMR`, `CONFIG_SCAN`, `CONFIG_QUICK_WATCH` and `CONFIG_HEARD_LIST` off. Report the change in flash and RAM.
- Run the affected host tests. Full `ci.sh` runs only when the coordinator says so.
- Update the specifications (`radio-features.md`, `ui.md`, `debuglink.md`), ADR 015, the user documentation, the feature
  matrix, the translations and `tests/hil/features.toml`. Commit only the gallery images that the stage means to change.
- Add debug link view keys for the entries, the highlight and the override, so that a HIL test can read them.
- Attach screenshots and an interface critique to the pull request.

### Shortest bench test for Dave, after Stage 2

1. Receive calls on two talkgroups of one channel, and one call on another channel. Open Last heard and press PTT
   without touching Up or Down. The call goes to the channel's own talkgroup.
2. Highlight the entry with the other talkgroup on this channel and press PTT. The call still goes to the channel's own
   talkgroup.
3. Press OK on that entry. Home shows its talkgroup. Press PTT: the call goes there.
4. Press OK on the entry from the other channel, then PTT. The call goes to the heard talkgroup on that channel.
5. Press OK and PTT as fast as you can, several times. The call always goes to what Home shows, or is refused.
6. Leave the list while you transmit, then press PTT again. The radio transmits.
7. Change channel and come back. The stored talkgroup is there.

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

The answer to Q1 also settles Q7 (what PTT does on such an entry): it is refused with a message and never uses the
current channel instead. The independent review asked for the same on private and all-call entries (section 3).

Open. The plan is complete without an answer, and uses the last column until Dave decides:

| No. | Question | The plan until answered |
|---|---|---|
| Q2 | Should Quick Watch in Auto also use the heard talkgroup when a call moves the marker? | No, only when the operator moves it |
| Q3 | How should the main view open the full list? No key there is free on every radio. (a) The main menu, or a key that the user assigns. (b) Holding Up or Down by default, in place of fast channel stepping. (c) A row in the quick menu that a long OK opens | (a). The hold is offered as a setting |
| Q4 | Are the five defaults right: TS1 and TS2 separate (L8), one FM entry per channel (L9), a deliberate reply for private calls (section 5), not saved at power-off (L10), the zone name on the highlighted row (L11)? | As listed |
| Q6 | Should `Recent` stay beside Last heard? | Yes. It also lists outgoing calls and distances |
| Q8 | Should the list show calls that the radio decoded but did not play, such as another talkgroup or an encrypted call? | Yes, as ADR 015 decided for Quick Watch. On a busy repeater they can fill the 20 places sooner |
| Q9 | After a jump, should a call on another talkgroup or a private call open the usual reply window, so that PTT answers it? | No. PTT stays on the talkgroup that the operator selected until the operator changes it |
| Q10 | If the DM-1701 maximal or DMR IP image does not fit after both approved drops, may Last heard be left out of that image? Users do not get either one | The stage stops and asks. Leaving it out is recommended over dropping another feature |
