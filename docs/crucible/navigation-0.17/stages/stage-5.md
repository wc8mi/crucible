<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 5: Reply to last, VFO A and B, and the Quick Menu pages

**This is a starting draft for stage 5's pull request.** It is reviewed there, with the code and the tests. If it
disagrees with [the design](../../navigation-0.17.md), the design wins. Section numbers and appendices are those of the
design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the rules for all of these files.

## Changes of owner (appendix A)

**By the operator, on a channel**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A11, for Reply | 5 | Reply | Timeslot or code set by hand | Picked, by section 5.3: Own with only the new value | Dot on that value only |

**Reply, Last heard and dual watch**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A19 | 5 | Any | Reply to a group call | Reply | Dots on all values taken |
| A20 | 5 | Any | Reply to a private call | No change until OK, then Reply | The question. PTT is refused |
| A21 | 5 | Automatic | Reply on the same call | Reply. The seconds go away | Dots |

**Scan and Quick Watch**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A34 | 5 | Scan held on a group call | Reply | The scan ends. Reply on the held channel | Dots |
| A35 | 5 | Scan held on a private call | Reply, then OK | The scan is held during the question, then as A34 | The question |

## What PTT does in every state (appendix B)

| State | From | PTT sends to |
|---|---|---|
| A timeslot or code was set by hand, after Reply | 5 | The plan of section 5.3, as the PTT row shows |
| After a group call, automatic reply off, Reply not pressed | 5 | The target in use. **Changed from today**, where it is the caller's talkgroup for about 10 s |
| Reply set | 5 | The values that section 5.6 makes from the call in that mode, until the channel changes |
| *OK to reply privately* is open | 5 | Refused: `OK or Back first`. After OK and a new press: the caller |

## Host tests (appendix C)

**Heard DMR calls.** The sets of values of [stage 1](stage-1.md) also go through this place:

| Place | Stage |
|---|---|
| Reply, Quick Menu 5, and a private reply after OK | 5 |

**A value set by hand.** The set of values of [stage 1](stage-1.md), with the old plan also from Reply.

**Copy to VFO.** The set of cases for each mode of [stage 1](stage-1.md), with the reply set by the Reply key, and the
private one after OK. After a restart the VFO has the channel's own values.

**The channel in use.** The set of cases of [stage 1](stage-1.md), with one more:

| Then | Shown and sent |
|---|---|
| From stage 5: the call screen on 240×320 | No `SK2 replies to this call` |

**Work for a place that is gone.** The set of [stage 1](stage-1.md#work-for-a-place-that-is-gone-the-set-of-cases),
with the lines that need the question of a private reply, in both orders where two things race:

| | Start, and the two things | The change takes effect first | The work takes effect first | Next valid action |
|---|---|---|---|---|
| T4 | A to B to A, with the question of a private reply opened on the first A | No reply | The reply for that call. Then the change ends it | Reply again, where a call allows it |
| T12 | As in stage 1, with Quick Watch and the scan started from page 2 of the Quick Menu | Neither target is ever in a plan. The pair that waits ends | | End it: the stored place |
| T17 | The question of a private reply is open. A computer changes the place, and OK is already in the queue. In a second run PTT is held | The question closes. OK does nothing, and no reply starts. PTT follows rules 3 and 5 | The reply for that call. Then the change ends it | Reply again on the new place, where a call allows it |
| T18 | The same, and the request of the computer is refused | The question stays open | | OK answers it, Back closes it |

| Stage | Tests (in `tests/host`) |
|---|---|
| 5 | The rows of appendices A and B that start with 5. One call from Contacts with automatic reply Off: 10 s, then the channel's own. Section 5.5's table in every shipped digital mode, asserts the plan. Section 5.6's table: each edge value (0, 1, 65519, 65520, 65535, DG-ID 0, 99 and 127, reserved M17 addresses, a P25 unit above 65535) and each separate-code row. The same caller and talkgroup played on A, then decoded silently on B or on another code: Reply on A is unchanged. More calls than #604's store holds. A code that becomes known late. A call decoded with the speaker closed is not kept. The newest call cannot be answered and an older one can: refused while it is on the screen, then the older one with its age. SFR user and extended range: both copies, all three settings of *SFR receive*, equal and different color codes. YSF: every row of the DG-ID table, with 12 and 34. A private call while the scan is held: a new call, the end of the hold time, a skip key, an edited channel, 10 s and Back, and PTT held all the time. All call as the newest, with an older group call. Every way to a private reply asks: the key, Quick Menu 5, the list. PTT held while OK is pressed. The setting's old values: group and private hang time, and 0, 10 and 30 s set by the user. No codeplug write |
| 5, DB25-D PRO | P4 to P7, press and hold, on Home, in a menu, in a question, in number and text entry, while scanning (searching and stopped), in dual watch and on the hotspot screen. P5 with nothing assigned, with press only, with hold only. P6 and P7 as Reverse and Talkaround: a way out of every screen. A codeplug that takes Back from every key. Hold P7: on a scan stopped on a call, while it searches, with no scan in a menu, in Quick Watch, when the scan moves on before the skip arrives, and when the skip cannot tune; then PTT within 1 s. Hold P4 released early, then a digit, then PTT: only a tile is selected. Hold `#` on each screen in section 3.4 reaches Context. DTMF A to D from the physical keys with every assignment |

## Notes from review

- Keep Reply and *Call back* apart in the tests. Reply asks before a private call, and *Call back* does not.
- Test a held key that overlaps PTT, and keys that the user assigned on the DB25-D PRO.
- Until stage 7, holding P4 opens the Quick Menu. Stage 7 changes that, so its regression tests need this case.
- The question of a private reply has an identity of its own beside that of its place. An old OK must not answer a newer
  question on the same channel (T4, T17, T18).
- Test the number of each entry of Tools and its key in the same case as the label on the screen: *VFO/MEM* on 9, page
  2's number 1 as today, 8 empty without Quick Watch, and the last row of the list variant with no number.
- T22b, T22c and T22f of stage 1 again with a real Reply set: a codeplug write to the contact of the channel cancels the
  press, and an unrelated write does not.
- T23 of stage 1 again with a real Reply, not a fixture: a DMR message uses the resolved timeslot and code of the reply
  while it is in use, and the channel's own afterwards.

## VFO A and B, and the Quick Menu pages

Draft for decisions 15 and 16. The behavior is in sections 2.2 and 3.5 of the design.

**What is built**

- One switch (`CONFIG_`) for all of it, on in every normal image, and off on the AT-D578UV, which stays as today
  (decision 17). It needs the switch of stage 1: a build with this switch on and that one off stops with a message. The
  zone stop goes and the new ways to the VFO come together. A build with the switch off is as today: the VFO is a stop
  among the zones.
- The names VFO A and VFO B wherever the screen says `VFO` today. The sides of dual watch are 1 and 2.
- Holding Back on Home, and the A/B function, now VFO A/B: channel, VFO A, VFO B, channel. A board with an A/B key on
  its front keeps holding Back as today. Core code asks what the board's keys do, and names no radio.
- The VFO/Channel function is named VFO/MEM. The stored numbers 16 and 17 do not change.
- *VFO/MEM* as the last entry of Tools: number 9 of its second page, the only free place there. Tools has 16 places and
  16 entries today, and the check at `core/ui/ui_menus.c:8127` stops the build at one more. The new entry has the fixed
  place 16, counted from 0. Quick Watch has place 15 and number 8, and that place stays empty in a build without it. The
  number function (`menu_num()`, `core/ui/ui_menus.c:149`) gives place 16 the number 1 today. So the number function,
  the check and the drawing of the page have to know the ninth tile. The number is 9 in every build, and no other number
  changes. The entry shows where it goes, and then Home shows. This is the way to the VFO that no key assignment can
  take away.
- The Quick Menu has two pages. Each tile runs the action that its key function or Tools entry runs. One is different:
  7 on page 2 does not close Quick Watch when it is open. The key still does.
- Every new way calls the one function of stage 1 that changes the place (section 5.2). This stage adds no other way out
  of a scan, Quick Watch or Satellite.
- A revision of ADR 009 for the names, the key and the zone stop.

These changes start no new row in appendix A or B. They are changes of place by section 5.2, and the rows of
[stage 1](stage-1.md) for the new place count: A1, A18, A28 and A30.

**Tests for the VFOs.** Each case checks what is shown, then a PTT: what is sent, or the reason for the refusal. Then
the next step in the last column must work.

| Start | Do | Expect | Then |
|---|---|---|---|
| A channel, for each way: holding Back, VFO A/B, the MD-9600 microphone's A/B | Three times | VFO A, VFO B, the same channel. The same order when VFO B was used last | PTT sends the channel's own |
| A channel, VFO B used last | VFO/MEM, twice, from the key and from Quick Menu 4 | VFO B, then the same channel. The tile said `VFO B`, then `MEM` | |
| Home with two digits typed | Hold Back | Only the digits go. The channel stays | Hold Back again: VFO A |
| A menu, or the Quick Watch list | Hold Back | Home, or the list. No VFO change | |
| No channels in the radio | VFO/MEM in the VFO | `No channels`. Nothing changes | Hold Back: the other VFO |
| The VFO, and the channel from before was deleted. Then also its zone. Then every zone, with channels left in *All channels* | VFO/MEM, holding Back, a zone key | The nearest channel in that zone. The first zone with a channel. *All channels* (section 5.2) | VFO/MEM: the VFO again |
| A channel with a talkgroup and low power for now, and again with Reply | Into the VFO and back | The channel's own values, in the VFO and after it | A new Reply works |
| A call is received | Hold Back during it, and again in the second after it | VFO A. PTT follows rules 1 to 3, with the VFO's target. Never the caller's | |
| A zone scan that listens, one that is held on a call | Hold Back | VFO A, with its own frequency | VFO/MEM: the channel where the scan started. The scan key scans that zone |
| VFO A with a split. A VFO scan listens, or is held | Hold Back, VFO A/B | VFO B | To VFO A: both frequencies from before the scan. PTT sends there |
| The same | VFO/MEM, Quick Menu 4, the entry in Tools | The channel from before | The same |
| The same | The scan key, and then VFO/MEM twice | A37: VFO A has the frequency where the scan stopped, and still has it afterwards | |
| Transmitting | Hold Back, VFO/MEM, Quick Menu 4 | Nothing changes, on the screen or in the plan | After PTT is released, each works |
| *OK to reply privately* is open | Hold Back | The question closes. No VFO change, no reply | Hold Back: VFO A |
| The same | VFO/MEM, VFO A/B, a zone key, the knob on Channel or Zone, the Quick key, Scan, Quick Watch | `OK or Back first`. The question stays, and nothing changes | OK, and a new PTT press: the caller |
| The same | The computer selects a channel | The question closes with no reply. That channel | |
| Satellite tracks, started from a channel and from VFO A | VFO/MEM, VFO A/B | Tracking ends. The VFO, or the channel, has its own frequency, not the satellite's | Back: the place from before |
| Satellite tracks, and dual watch waits | VFO/MEM. VFO A/B | The selected side changes between VFO and channel. The other side is selected. Dual watch goes on, with both records | |
| Quick Watch from a channel, also with a chosen channel | VFO/MEM, VFO A/B | Quick Watch ends. Home shows the VFO | VFO/MEM: the channel from before, and not that of a slot |
| Dual watch, side 1 on a channel, side 2 on VFO A | Hold Back | Side 2 is selected. Nothing on side 1 changes, also a value for now | Hold Back: side 1 with its value |
| The same | VFO/MEM on side 1 | Side 1 is on VFO B, although VFO A was used last. The watch goes on | VFO/MEM: the channel of before |
| Dual watch, the channel of side 1 is now on side 2, and there is no other | VFO/MEM on side 1 in the VFO | `No other channel`. Side 1 stays | Hold Back still changes the side |
| Dual watch, choose for side 2 | The VFO of side 1 | Dimmed with `1`. OK: `That is 1: pick another` | The other VFO can be chosen |
| Zones in a row, one zone, no zones | Zone keys in both directions, from a channel, from each VFO and on each side of dual watch | The VFO is never a stop. From the VFO: the zone next to the one of before | |
| Zones list, main menu, Find *VFO* | Open them in the VFO | No VFO row. The zone of before. Find goes to the VFO used last | |
| Each VFO, and each side of dual watch | Restart | The same VFO, frequency, mode and side | |
| Settings saved by the firmware of today, in each VFO | Start this build, change nothing, save, read with the reader of today | The same bytes for the VFOs and the key functions | |
| Every build, also without Quick Watch, Satellite or scan | Each number on both pages of Tools | Each entry has its number of today, on its tile and by its key. On the second page 9 is *VFO/MEM*, and 1 opens what it opens today. Without Quick Watch, 8 is empty | |
| A build without `CONFIG_MENU_GRID` | Tools as a list, down to its last row | *VFO/MEM* is there, without a digit, and OK opens it | |
| A key that is set to 16 or 17 today | Press it | VFO A/B, or VFO/MEM | |
| Every normal image's board, with every assignable key set to *Nothing* | Tools, *More*, *VFO/MEM*, and the same again | To the VFO, and back to the channel | |
| DB25-D PRO, microphone absent, the knob on Channel, on Volume and on Zone. TONE and P1 have other jobs, and P4 has its default | The same, with the knob alone | The same | |
| A build without dual watch (hotspot images) | Hold Back twice. VFO/MEM twice | `VFO`, with no letter, then the channel | |
| Every screen size and every split of `VFO A  TX 433.5375`, in English, Spanish and Chinese | Draw it | Not cut and not over another text. In large text at least the letter | |

**Tests for the Quick Menu.** At a grid size and at the 128×64 list, on DMR, FM, YSF, P25, NXDN and M17 channels and in
the VFO:

| Start | Do | Expect | Then |
|---|---|---|---|
| Home on an FM repeater channel | `* * 5` | Repeater reverse | `* * 5` again: off |
| The same | `* 5` (one `*` too few) | Talkaround, which says so | `* 5` again: off. `* * 5` gives reverse |
| The same | `* * * 5` (one too many) | Page 1 again: Talkaround | |
| Home on a DMR channel | `* * 5` | Dimmed: `Repeater operation unavailable`. Nothing changes and page 2 stays | `*`, then 5: Reply |
| Page 2 was open, Back | `*` | Page 1 | |
| Each page | Back | Home. No press is left over | |
| Each page | 0 | All settings | |
| Tile 9 of page 1, tile 1 of page 2, and the other two ends | One step on | The other page, its first or last tile | |
| Home | `* *` with no time between, and `* * 5` the same way | No press is lost | |
| Home, digits typed | `*` | The digits go. Page 1 | |
| Home, and each page | Hold `*` | The key lock on Home. In the menu nothing. On a board without key lock, the other page | |
| Each editor, on each page | `*`, OK, Back, a number, holding OK | As the editor table of section 2.2. `*` never changes the page while an editor is open | |
| TX freq with three digits | `*` | The editor stays open and says why | Back takes the digits back, then closes. The page is 2 |
| `* 9` and `* * 9` | 4 in the editor, then the other way in | The same editor and the same value, 40 % | Back returns to the page it was opened from |
| Brightness open from page 1, and from page 2 | Each digit, and `*` | 10 to 100 % and closed, and `*` closes with the value. The same on both pages | |
| Each page, the editor of a channel setting open | The channel changes by the knob, by a scan, or by the computer, also to one with the same tile | The page stays. The editor closes with `Not saved`, and neither channel has changed | The tile opens the editor for the new channel |
| Each page, Brightness open | The same | It stays open | OK keeps the value |
| Every tile of page 2 that is dimmed | OK, and its number | The reason of section 2.2. No setting, channel or plan changes | A usable tile works |
| A channel, a VFO, a zone scan, a VFO scan, dual watch, Quick Watch with and without a chosen channel, tracking with and without a dual watch that waits | Page 2, then 6, 7 and 8 | As section 2.2 says. The Quick Menu is closed | Back does not open the Quick Menu. The place from before comes back by section 5.2 |
| The same starts, and a scan that cannot start | Page 2, 6 | The reason. Everything is as before, also tracking and a dual watch that waits | |
| Hotspot mode | The Quick key | The menu does not open, as today | |
| 128×64, each page | Go through all rows | Nine rows with their numbers, also the dimmed ones | |
| A board without key lock | Hold the Quick key for 3 s in the menu | The page changes once | |
| A build without scan, Quick Watch, Satellite or Reply | Its number | Dimmed: `… not in this build` | |
| Each radio's Quick keys: `*`, P1, P4, a side key set to Quick menu | Twice | Page 1, page 2 | |
| DB25-D PRO | P4, 5. P4, P4, 5. Hold `*`, 5 | After one P4 the number only selects. After two P4, or after holding `*`, it acts at once | OK uses the selected tile |
| A board that opens the menu with a long OK | Go down past tile 9 | Page 2 | |
| Home, Number keys set to Shortcuts | 9, and hold 9 | The screen goes off or on. Satellite. As before this stage | |
| Home, Number keys set to Search | 9 | Find starts with 9. As before this stage | |
| Voice prompts on | Change the page | The first tile of the new page is spoken | |
| Any tile of both pages | Every number and OK | Nothing is transmitted or armed | |

**Tests of earlier stages, again**

- **Changing the place**, the whole group of [stage 1](stage-1.md), with the ways that are new here: holding Back,
  VFO/MEM, Quick Menu 4, VFO A/B, the MD-9600 microphone's A/B key, the entry in Tools, and 2, 6, 7 and 8 of page 2.
  Also its refused cases, its editors and PTT in the same reading of the keys. The build test with the switch off runs
  with the switch of this stage off too.
- *Copy to VFO* of [stage 1](stage-1.md), also the listen-only satellite: from number 2 of page 2, and from the key.
- *PTT in a menu* of [stage 1](stage-1.md), on both pages.
- The sets of cases that use side A and side B, with 1 and 2 on the screen. The debug link still says A and B.
- The Listen tile of stage 3 and the Talkgroup tile, on page 1.
- HIL: `tests/hil/test_ui.py` opens *Copy to VFO* and Mode by number. It gets the new numbers.
