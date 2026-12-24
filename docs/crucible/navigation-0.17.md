<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Navigation, digital monitoring, reply to last and Talkgroup Lists: design for 0.17

| | |
|---|---|
| Status | **Approved by Dave on 2026-12-23** (section 12). Building starts with stage 1, when the first two stages of Last heard are in `releases/0.17`. Nothing is built yet, and no firmware, codeplug, web or test code is changed. |
| Date | 2026-12-24, twenty-fourth revision, with Dave's approval and decisions 1 to 19. Review round 13 accepted the thirteenth with no blockers. The later rounds are about the additions of decisions 15 and 16. Round 15 found three blockers in the seventeenth, and round 16 three more in the eighteenth with the same cause. Since then stage 1 starts with an inventory made from the code (decision 19). Rounds 17 and 18 were about one subject: what the radio may transmit while the codeplug changes under it. The twenty-first replaced the cases with one rule of six points (section 5.2), and made it a pull request of its own in stage 1. The last three change only DMR data (section 5.6). The twenty-second follows PR #603, which keeps the radio on the channel where PTT talks while a message waits. The twenty-third sends a message where PTT would go, in every state. This one says what happens to a waiting message when the marker of Quick Watch is moved, and lets a scan go on after a message that was refused |
| Baseline | `releases/0.17` = `releases/0.16` at `f0346ba1a`. RadioFoundry `main` at `c23c3b197`. [PR #604](https://github.com/wc8mi/crucible/pull/604) (Last heard) at `0a03ac216`, still open. Its first build stage is [PR #610](https://github.com/wc8mi/crucible/pull/610). [PR #603](https://github.com/wc8mi/crucible/pull/603) (DMR data) at `aff8cdbc5`, still in review |
| Guide | OpenGD77 User Guide, 114 pages. Page numbers here are PDF pages |

**How to read the claims.** *Verified* means read in the code, in the guide, or seen in the UI simulator. *Inferred*
means reasoned and not checked. *Estimate* means a size that no build has measured. Section 11 lists what is not
verified. The detailed tables of PTT are in one file for each build stage (appendices A to C list them). Dave can read
the summary alone.

## Summary for Dave

**You approved this design on 2026-12-23.** This summary has what you approved. The rest is for whoever builds and
reviews it. Nothing is built yet: stage 1 waits until the first two stages of Last heard are in `releases/0.17`. Each
stage below is still reviewed on its own, with its tests and its measured size.

**Most of the parts are there already, under other names.** Crucible can step through a channel's talkgroups, call back
the last talkgroup, open the digital monitor and show another talkgroup in inverse colors. But these are DMR only, or
have no key by default, or come as one switch that opens everything. The work in 0.17 is mainly to separate them, give
them good places and make one set of rules for all modes.

### The main rule: PTT sends what the screen shows, or nothing

- Every screen where you talk says where PTT goes, also during a call: `PTT TG 3100 TS1 CC1`. If the target changes by
  itself while a menu is open, and no screen has shown the new one yet, the first PTT press only shows it.
- PTT never goes to another channel or talkgroup than the one shown. If it cannot send there, it sends nothing and says
  why.
- The same counts when a computer changes the codeplug, from just before the first change until the radio has taken it
  over. Until then the radio sends only what it has proven to be unchanged. Otherwise PTT is refused with `Codeplug
  changed: wait`.
- If a write to the codeplug did not finish, PTT works on every channel that the radio finds complete and unchanged. On
  the others it says `Codeplug error: restart`. Turn the radio off and on, load the codeplug again or select another
  channel.
- If the target changes by itself, for example because the scan moved on, PTT is refused for one full second. So you
  cannot talk to a target that you had no time to read.
- This is stage 1, and it turns on as a whole. The reviews found cases in today's firmware where PTT can send on another
  channel than the one shown.
- It is about your own PTT. Hotspot, SFR repeater, APRS and other automatic transmissions stay as they are, with four
  small exceptions (appendix E). A DMR message uses the timeslot and color code that are in use, also a timeslot that
  you set by hand, and a waiting one ends when they change. A WIRES-X command is refused while a row of Last heard is
  highlighted. The SO-50 arm burst goes only to the satellite that you saw when you held OK. And nothing
  starts with values from the codeplug while a write to it is not taken over, unless the radio has proven that they are
  unchanged.

### Menus, before and after

| Main menu | Today | 0.17 |
|---|---|---|
| 1 | Contacts | **Zones** |
| 2 | Messages | **Channels** |
| 3 | Recent | **Last heard** |
| 4 | Zones | Contacts |
| 5 | Channels | Messages |
| 6, 7 | Tools, Settings | The same |
| 8 | APRS heard | **Talkgroups** (APRS heard stays in Tools > APRS) |
| 9 | View | The same |

On the MD-9600, Zones goes from 5 presses to 2. Contacts goes from 2 presses to 5.

The Quick Menu gets a second page. `*` opens it on page 1, `*` again changes the page, and Back leaves. So
`* * 5` is always the number of Repeater reverse. It works on FM channels with a repeater, and says why on others.

| Number | Page 1 today | Page 1 in 0.17 | Page 2 in 0.17 |
|---|---|---|---|
| 1 | Power | The same | Mode |
| 2 | Timeslot or squelch | The same | Copy to VFO |
| 3 | The code or tone | The same | TX freq |
| 4 | Copy to VFO. In the VFO: Mode | **VFO/MEM**: to the VFO, and back to the channel | Talkaround |
| 5 | TX freq, which does nothing on a channel | **Reply** to the last call. On FM: **Talkaround** | Repeater reverse |
| 6 | Digital monitor: opens everything | **Listen**: a page with one choice for each filter | Scan |
| 7 | Dual watch | The same | Quick Watch |
| 8 | Talk to | **Talkgroup**: the channel's list | Satellite |
| 9 | Brightness | The same | Brightness |
| 0 | All settings | The same | The same |

A number that cannot be used now stays in its place, dimmed, and says why.

**Settings > Talk & Listen** is one list of up to about 45 rows today. It becomes nine short pages: Listen to, Reply &
TX, Scan & dual, Mic, RX audio, TX audio, FM & VFO, Digital modes and Repeater. Mic gain is then 4 presses away.

![The main menu and Quick Menu, today and proposed, 160x128](navigation-0.17/sheets/menus-160x128.png)

![Both Quick Menu pages on DMR, on FM and in the VFO, 160x128](navigation-0.17/sheets/quick-160x128.png)

More: [the MD-9600's menus](navigation-0.17/sheets/menus-128x64.png),
[the Settings pages](navigation-0.17/sheets/settings-160x128.png).

### Keys

| Radio | Reply to last | Shortcuts | Next and previous talkgroup | Also |
|---|---|---|---|---|
| DM-1701, DM-32UV, DM-36 | Press SK2 | Hold SK2 | Press P1, P2. Hold them for zones | Hold Back for VFO A/B. Dual watch is Quick Menu 7 |
| MD-UV380 | Press SK2 | Hold SK2 | Up, Down on Home | The same |
| MD-9600 | Press D on the microphone | Hold D | Press A, B on the microphone. Hold them for zones | Orange stays Power, C stays Monitor, P4 stays Talk target. Hold Back for VFO A/B |
| DB25-D PRO | Hold 0 on the microphone | Hold P4 | None until you assign it, for example to P5 | P4 Quick Menu, P5 yours, P6 OK, P7 Back. Hold P7 to skip while a scan is stopped on a call. TONE for VFO A/B |
| AT-D578UV | | | | No change. It stays exactly as today |

A key that a user has assigned keeps its job. No job needs two keys at once.

**Shortcuts:** hold the key, let go, and a list stays open. Then press a number. You choose what each number does, for
example Satellite. A shortcut can never transmit.

![Shortcuts: the list, assigning, and Settings](navigation-0.17/sheets/shortcuts-160x128.png)

More: [the DB25-D PRO's screens](navigation-0.17/sheets/db25d-160x128-db25d.png).

### VFO A and VFO B

The radio keeps two VFOs already, but the screen only says `VFO`, and you reach it as if it were a zone. In 0.17:

- The screen says `VFO A` or `VFO B`. Each has its own frequency and settings.
- **Hold Back on Home** goes from the channel to VFO A, then VFO B, then back to the channel that you left.
- **VFO/MEM** goes to the VFO that you used last, and back. It is Quick Menu 4, and a key that you can assign.
- **Tools gets a last entry, VFO/MEM.** So the DB25-D PRO reaches the VFO with its knob alone, whatever the keys are set
  to.
- The VFO is no longer a zone. Zone keys and the Zones list have zones only.
- The two sides of dual watch are named **1 and 2**. Holding Back changes the side. VFO/MEM changes only the selected
  side, and the watch goes on.
- **Leaving a scan changes.** When you go from a running scan to a VFO, another channel, Quick Watch, dual watch or
  Satellite, the radio is on the channel or VFO where the scan started when you come back. Side 1 of dual watch is that
  place too. To stay on the channel where the scan has stopped, stop the scan with Scan or Back first. This starts with
  stage 1.

![VFO A and B, dual watch and Zones, 160x128](navigation-0.17/sheets/vfo-160x128.png)

More: [240x320](navigation-0.17/sheets/vfo-240x320i10x5.png), [128x64](navigation-0.17/sheets/vfo-128x64.png), and
section 3.5.

### Reply to last

1. One press takes the talkgroup, timeslot and color code of the last call that you heard on this channel. It works
   during the call and at any time after it.
2. It uses only values that are known and that this channel can use. In direct mode the timeslot comes from the channel,
   and for an SFR user or on extended range the timeslot and code are the repeater's inbound ones. The PTT line shows
   the result before you talk.
3. If the radio could not answer there, for example because the color code is not known, it says so and changes nothing.
4. It stays until you change the channel, choose another talkgroup or press Back on Home.
5. A private reply always asks for OK first, whether automatic reply is on or off. The *Call back* key still works as
   today, without asking.
6. It works in DMR, P25, NXDN, YSF and M17, with what each mode has. In Quick Watch it needs the third stage of Last
   heard (PR #604).

**Hearing a call changes nothing, unless automatic reply is on.**

- With automatic reply on, PTT goes to the talkgroup of the last DMR group call on the same channel for a short time,
  but only when you have not chosen a target yourself. The PTT line shows it.
- Today it is on by default, for about 10 seconds. That stays until stage 5, which turns it off by
  default on every radio with a Reply key.
- From stage 1 it starts only after a group call that has ended. It no longer answers during a call, or a private call.
- A time that you set yourself stays, and you can turn it on again for group calls.

![Reply ready after a call, and reply set](navigation-0.17/sheets/reply-160x120i5.png)

### Listening wider, and the inverse colors

- **The Listen page** has separate choices for talkgroup, timeslot and color code: match, or hear all. The Monitor key
  still opens all of them at once. The radio chips receive any color code directly, so there is no slow scan as on
  OpenGD77.
- **Inverse means one thing: "received, and not what your PTT uses".** The talkgroup, timeslot and color code each
  change on their own.

![A received call with the talkgroup, timeslot and color code inverted separately and
together](navigation-0.17/sheets/call-240x320i10x5.png)

More: [the Listen page](navigation-0.17/sheets/listen-160x128.png).

### Talkgroup Lists and changes for now

- **RX Groups are called Talkgroup Lists.** The codeplug does not change.
- **In CSV files, the new editor also reads new column names for the lists.** An older editor reads only the old names,
  so the export keeps those.
- The list opens from the Quick Menu, with typing a number at the end. PTT on a selected talkgroup keeps it until you
  leave the channel, the same as OK.
- **One rule for every change on a channel:** it is for now, it has a dot, and it goes away when you leave the channel.
- **Holding OK saves it, where saving is supported.** A talkgroup must be a contact first. Reverse, Talkaround and a
  jump from Last heard are never saved. If the radio cannot save what is on the screen, it says so.
- A talkgroup that has its own timeslot shows it with a small arrow. That works for the channel's own talkgroup today,
  but nothing on the screen says so.

![The Talkgroup List picker and manual entry](navigation-0.17/sheets/talkgroups-240x320i10x5.png)

More: [changes for now on Home](navigation-0.17/sheets/temporary-160x128.png).

### Quick wins

| Advice | What |
|---|---|
| Take | Releasing *Monitor (hold)*, a job that you can give to a key, puts the filters back as they were. The talkgroup keys change the squelch on FM. A hint with the skip key, such as `# skip`, during a zone or VFO scan. Talkaround on Quick Menu 5 on FM |
| Already in the design | A dot on every change for now, the talkgroup's own timeslot, and number shortcuts |
| Later | Repeater shift presets in the channel editor, a channel lock, details in Last heard, distance to the repeater |
| Skip | PTT latch, because it can leave a radio transmitting. Channel contact and last talker in turn, because Home shows both already |

Their stages are only proposed: *Monitor (hold)* in stage 3, the squelch keys in stage 6, and the other two in stage 5.
They need 250 to 400 bytes, which may not be in the sizes below. A short page *Coming from OpenGD77* in the
documentation costs no flash.

### Build stages

In this order, and each one is useful alone. All sizes are estimates in bytes.

| Stage | What you get | Flash |
|---|---|---|
| 1 | The PTT rules, the PTT line on every screen where you talk, and one checked step for every change of place | 2,075 to 4,600 |
| 2 | The new names, the dots and the arrow, and saving with OK | 800 to 1,500 |
| 3 | The Listen page | 900 to 1,800 |
| 4 | Inverse timeslot and color code, in every mode | 450 to 900 |
| 5 | Reply to last, the new keys, automatic reply off, VFO A and B, the two Quick Menu pages | 1,550 to 3,200 |
| 6 | Talkgroup Lists: the list, typing, next and previous | 900 to 1,700 |
| 7 | Shortcuts | 1,200 to 2,200 |
| 8 | The menus | 500 to 900 |
| All | | 8,375 to 16,800 |

- **Stage 1 starts with a list, not with a change.** Every place in the firmware that saves, restores, waits, transmits
  or ends something is listed from the code first, and that list is reviewed on its own. If it shows more work than the
  estimate here, building stops and you get the new size.
- **Stage 1 turns on as a whole.** After the list, its code is reviewed as six smaller pull requests. The first one is
  the rule for a changed codeplug. The first five change nothing on the radio, and the last one turns everything on
  together. It stays off until every line of the list has a test that passes.
- **Stage 1 is bigger than when you approved it.** The first estimate was about half of this one. The rest is what the
  reviews found: saving, satellites, dual watch, contacts and a changed codeplug all have to follow the same rule.
- Last heard (PR #604) comes before stage 1 with its first two stages. All of it needs 3,300 to 7,500 bytes more.

### Flash limits

- **The DM-32UV, DM-36, DB25-D PRO and all hotspot images have room.**
- **The DM-1701 and MD-UV380 have almost none, and the MD-9600 is close.** You allowed two drops on the DM-1701 and
  MD-UV380, each only in an image that a measured build shows to be too big: the GPS sky plot (`CONFIG_GPS_SKY`) first,
  then Signaling tones (`CONFIG_SIG_TONES`). The FM tones, CTCSS transmit and the Satellite tracking plot stay.
- **These estimates count on space that Last heard is to free first**, about 4,600 bytes in each DM-1701 and MD-UV380
  image. Without it, the maximal DM-1701 image can already be 5,220 bytes too big after stage 1 without the GPS sky
  plot, and still 564 bytes too big with both drops.
- **At the worst estimate, seven images do not fit after all eight stages**, with that space and both drops: the two
  MD-UV380 images, all four images of the DM-1701, and the normal MD-9600 image, by 4,848 bytes. These include images
  that users install.
- **After stage 5, five of them are over at the worst estimate:** the maximal and the DMR IP image of the DM-1701, which
  are for testing, both MD-UV380 images, by 1,212 and 1,216 bytes, and the normal MD-9600 image, by 48 bytes. **The
  normal MD-UV380 and MD-9600 images are ones that users install.** Before the last three reviews the MD-UV380 image
  still fitted, with 188 bytes left. For the MD-9600 no drop is left that you have allowed: both are already off there.
- At the best estimate all of them fit. All but one need only the GPS sky plot off for that. The maximal DM-1701 image
  is then 195 bytes over, so it needs the second drop too. After stage 1 alone, it needs the second drop only at the
  worst estimate. The DMR IP image of the DM-1701 does too, because it is 60 bytes over without that drop.
- **Memory (RAM) is measured too**, for every image, beside the flash. The estimate is 500 to 950 bytes for all stages.
- The MD-UV380 10 W, the extra MD-9600 and the AnyTone images are not measured yet.
- Every image is built and measured before stage 1 and before each later stage. If one does not fit, the work stops and
  you get the measured size. No limit is raised without you. No digital mode is dropped, and not Satellite.

### What is decided, and what is not

You decided all of this on 2026-12-23, and the last two points on 2026-12-24. Section 12 has the details.

- Automatic reply is off by default, from stage 5. Reply uses only calls that you heard.
- The keys are as in the table above, also on the DB25-D PRO for everyone.
- Zones and Channels move to 1 and 2.
- The two drops above, in that order, and only where a measured build does not fit.
- P25 and NXDN channels with a list play every group in it.
- PTT on a selected talkgroup keeps it, the same as OK.
- *Talk here* in Quick Watch makes that channel the one PTT uses, also when it is in none of the five slots. The PTT
  line names it all the time. It ends when you move the marker, select *Release hold* or *Clear slot*, use *Talk here*
  on another row, or leave Quick Watch. It also ends when the last slot is removed, for example by a computer.
- If you go back to an older firmware and save a setting there, a mix of the Listen defaults may be lost. All three are
  then on match, or all open if you turned the old monitor default on there. That is acceptable.
- The detailed PTT tables are in the build stages, as a starting draft for each one.
- *Copy to VFO* on a satellite that you can only listen to makes a VFO that can transmit today. This gets no fix of its
  own in 0.16. Stage 1 fixes it in 0.17: the copy is receive-only.
- *Copy to VFO* from Satellite, when dual watch waits and its other side is a VFO, uses the free VFO. The other side
  stays as it is.
- VFO A and VFO B as above, in stage 5. TONE does it on the DB25-D PRO, and the key's job is named *VFO A/B* in
  Settings.
- The Quick Menu has two pages as above. Mic gain is not on them. Brightness is number 9 of page 2, and it stays number
  9 of page 1 too.
- On the DB25-D PRO, a number on page 2 acts at once, as on page 1.
- Three small points, the name *VFO A/B*, Brightness on both pages and the numbers that act at once, are Crucci's
  choices, which you were told.
- **The AT-D578UV stays as it is today**, without VFO A and B and without the two Quick Menu pages.
- **A DMR message uses the timeslot that you set by hand**, the same as your voice, until you leave the channel. It uses
  the color code in use too. It still goes to the person or group that you wrote it to. Position reports, registration,
  IP data and APRS over DMR do the same.
- **The complete list of places where the rule of stage 1 counts comes from the code**, as the first work of stage 1.

**No question for you is open.** The quick wins' stages above are a proposal. Whether the images fit is known only when
they are built.

### Good to know

- **SK2 changes its job on the handhelds.** It is the A/B key today, and that moves to holding Back. A hint says so the
  first three times.
- **Leaving a scan brings you back to where it started.** If you want to stay where the scan is, stop it with Scan or
  Back. The radio then keeps the channel where the scan has stopped, or, while it is still searching, the channel that
  it is passing.
- **A scan that cannot go on also goes back to where it started**, for example when its other channels were deleted.
  Today the radio stays wherever it happened to be. If the start channel itself was deleted, PTT waits until you select
  a channel. *Scan resume: Stop* still stays on the channel that it finds.
- **Editing another channel or a contact that your channel does not use no longer disturbs the channel that you are on,
  once the radio has checked that the change is unrelated.** This is also true during a scan or a call. While the change
  is being written, a new press of PTT can be refused for a moment. If you change the contact that your channel does
  use, PTT is refused until the radio has taken over the change, the screen shows the new talkgroup, and one second has
  passed. Then a new press sends it. A transmission that is already on the air goes to its end as it started.
- **If the cable comes loose while a computer writes the codeplug, load the codeplug again.** Until then the radio does
  not transmit on a channel that it cannot check. After a restart it shows and sends what is stored, and that can be a
  mix of old and new channels.
- **A DMR message keeps the radio on the channel where you talk.** You send a text, a call alert or a radio check while
  dual watch, a scan or Quick Watch runs. The radio then goes to the channel that PTT uses, and stays there until the
  message is delivered or has failed. After that it goes on. Until then you can miss calls on the other channels. The
  message goes out on the side that is selected when it is sent, not on the one where you began to write. If PTT would
  be refused for the place, for example because the marked slot of Quick Watch is empty, the message is refused with the
  same reason. You decided that the radio stays there in [PR #603](https://github.com/wc8mi/crucible/pull/603), which is
  still in review (section 5.6).
- **Position reports, registration, IP data and APRS over DMR do not keep the radio there.** On a radio with one
  receiver, while dual watch, a scan or Quick Watch runs, they can get lost, and they can go out on a channel that the
  radio is only listening to. Today's firmware does this too, and nothing in this design causes it. It is an open point
  for PR #603, and it is not solved here. Section 5.6 has a table.
- **`*` no longer closes the Quick Menu.** It shows the other page, and Back closes. *Copy to VFO* moves from `* 4` to
  `* * 2`. In the VFO, Mode moves from `* 4` to `* * 1`, and TX freq from `* 5` to `* * 3`.
- **Your own DB25-D PRO keeps Repeater reverse on P6 and Talkaround on P7** until you clear those two assignments. Until
  then its microphone has no OK or Back press. The knob and B/E on the front do both.

**About the images.** `TODAY` images are the real output of the repository's UI simulator, the code that runs on the
radio. `PROPOSED` images are **drawn, not firmware output**. They use the firmware's own fonts, colors, list and grid
code, over the simulator's screens. New menu entries borrow existing icons. Each screen is also stored at its real pixel
size in the folder of its display class (section 8). The DB25-D PRO has a folder of its own, because its keys differ.

## The core of the design

These ten points must stay the same through every stage. The table says where each one is written in full. The section
is the rule, and this table is only the way to find it.

| No. | What must stay | Where |
|---|---|---|
| 1 | **One definition of the channel in use**, with its table of states, and one meaning of "the same channel" | Section 5.1 |
| 2 | **One send plan.** What the screen shows is what PTT sends, or PTT sends nothing. It is checked on the channel that will transmit | Section 5.1, rules 1 and 2 |
| 3 | **A change that was not seen is not sent.** After a key press, PTT waits for the picture. After a change by itself, it is refused for one full second. In a menu, a plan that was not drawn yet is drawn by the first press | Section 5.1, rule 3 |
| 4 | **A refused press is used up.** It never goes to another channel or another target, and the key must be pressed again | Section 5.1, rules 2 and 3, and *A refused PTT during a scan* |
| 5 | **One owner of the target at a time, and one checked step for every change of place.** What starts and ends it, what counts as leaving the channel, one record for each side of dual watch, and what a scan and Satellite give back. An owner that was replaced never returns | Sections 5.1 (rule 4 and *Satellite*) and 5.2 (*Changing the place* and *What PTT uses after a change*) |
| 6 | **One order of values, and one function for each mode** that works out what is sent. No stage writes its own | Sections 5.3 and 5.6 |
| 7 | **The chosen channel of Quick Watch** | Section 5.8, and [Amendment 3 of ADR 015](adr/015-views-and-quick-watch-slots.md#amendment-3-the-chosen-channel-of-quick-watch) |
| 8 | **Nothing that can be assigned to a key or a shortcut keys the transmitter** | Section 5.1, rule 7, and section 6 |
| 9 | **The order of the stages**, what each half-finished build does, and the table of where the screen shows the target | Section 10.2 |
| 10 | **The rule for the stage files**, below | Here |

**The rule for the stage files.** The detailed tables of PTT and the host tests are not in this document any more. They
are in one file for each stage, and appendices A to C list them. Each file is a starting draft for that stage's pull
request. It is reviewed there, with the code and the tests.

- If a stage file disagrees with this document, this document wins.
- A stage may add rows to its own file. **A new row cannot override an earlier one**, also not by giving another answer
  for the same state.
- A stage may not change a row of an earlier stage without changing this document first.
- Three changes are in this document already. VFO A and B and the Quick Menu's pages come in stage 5 (sections 2.2 and
  3.5). Automatic reply goes off by default in stage 5, and the new list replaces today's talkgroup picker in stage 6.
  The earlier rows for them end there, and that stage's file has the new ones.
- Each stage runs the tests of the earlier stages again.

| File | For |
|---|---|
| [stage-1.md](navigation-0.17/stages/stage-1.md) to [stage-8.md](navigation-0.17/stages/stage-8.md) | The stage with that number: [2](navigation-0.17/stages/stage-2.md), [3](navigation-0.17/stages/stage-3.md), [4](navigation-0.17/stages/stage-4.md), [5](navigation-0.17/stages/stage-5.md), [6](navigation-0.17/stages/stage-6.md), [7](navigation-0.17/stages/stage-7.md) |
| [604-stage-3.md](navigation-0.17/stages/604-stage-3.md) | What becomes true with Stage 3 of #604 |
| [stage-5-and-604-stage-3.md](navigation-0.17/stages/stage-5-and-604-stage-3.md) | What needs both stage 5 and Stage 3 of #604. The pull request that comes last builds and tests it |

## 1. Side by side: OpenGD77, Crucible, RadioFoundry

| Subject | OpenGD77 (guide page) | Crucible today | RadioFoundry |
|---|---|---|---|
| Main menu | Green key. Zone, RSSI, Radio Info, Contacts, Last Heard, Firmware Info, Options, Channel Details, Satellite, GPS (51-56) | OK. Contacts, Messages, Recent, Zones, Channels, Tools, Settings, APRS heard, View (`core/ui/ui_menus.c:229`) | Contacts, Messages, Recent, Zones, Channels, Tools, Settings. No APRS heard and no View |
| Quick Menu | Orange key. A list: copy, filters, CC scan, TS filter, talkaround (20-24) | `*`. Nine tiles with fixed numbers (`core/ui/ui_screens.c:6760`, [ADR 009](adr/009-quick-menu-and-identity.md)) | Tiles, without P25, NXDN and M17 monitor |
| VFO | The Red key switches between VFO and channel (16) | Two VFO memories, both shown as `VFO`. A stop among the zones, a VFO/Channel key, and an A/B key for dual watch | Two VFO memories. A row in the Zones list, but not a stop of the zone keys. The same VFO/Channel key |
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

### 2.2 Quick Menu: two pages

**Decided (Dave, 2026-12-23): `*` changes the page, and Back leaves.** The reason is that one user can tell another what
to press, for example `* * 5`. So a number means the same thing on every channel, wherever that is possible.

| No. | Page 1 today | Page 1 in stage 5, digital channel | On FM | Page 2 in stage 5, every mode |
|---|---|---|---|---|
| 1 | Power | The same | The same | **Mode** |
| 2 | Timeslot (DMR) or squelch | The same | Squelch | **Copy to VFO** |
| 3 | CC, NAC, rate, CAN or rooms | The same | Tone | **TX freq** |
| 4 | Copy to VFO on a channel, Mode in the VFO | **VFO/MEM**, both ways (section 3.5) | The same | **Talkaround** |
| 5 | TX freq: dimmed "Off", does nothing on a channel | **Reply**: the last call heard on this channel. OK sets it for now | **Talkaround**: repeater or direct | **Repeater reverse** |
| 6 | DMon: opens everything | **Listen**: opens the Listen page | Monitor, as today | **Scan** |
| 7 | Dual watch | The same | The same | **Quick Watch** |
| 8 | Talk to | **Talkgroup**: the channel's list | Width | **Satellite** |
| 9 | Brightness | The same | The same | **Brightness**, the same editor and value |
| 0 | All settings | The same | The same | All settings |

![Both pages on DMR, on FM and in the VFO, 160x128](navigation-0.17/sheets/quick-160x128.png)

Other sizes: [240×320](navigation-0.17/sheets/quick-240x320i10x5.png),
[160×120](navigation-0.17/sheets/quick-160x120i5.png), [128×64](navigation-0.17/sheets/quick-128x64.png).

![The end of each page, a press on a dimmed number, and Tools with VFO/MEM,
160x128](navigation-0.17/sheets/ends-160x128.png)

Other sizes: [240×320](navigation-0.17/sheets/ends-240x320i10x5.png),
[160×120](navigation-0.17/sheets/ends-160x120i5.png), [128×64](navigation-0.17/sheets/ends-128x64.png).

**Numbers that still change with the mode** are 2, 3, 5, 6 and 8 of page 1, as today and as approved before. No other
number changes, and page 2 has none. The VFO has the same numbers as a channel: tile 5 is Reply there too, because TX
freq has its own place on page 2. In a build without Reply, tile 5 is dimmed on a digital channel: `Reply: not in this
build`.

- YSF: tile 6 stays Voice mode. Tile 8 (DG-ID) gets a Listen row, because the DG-ID is its only filter.
- A value set with Reply or picked from a list shows in its tile with a dot.
- The tiles show and change the channel in use (section 5.1). In Quick Watch and dual watch that is not always the one
  you hear. Only Monitor opens what is heard now.
- On stored P25, NXDN and M17 channels some tiles are dimmed today. They become usable through #604's override record.
- *Copy to VFO* works as today, with four small differences: after *One call*, while a scan or Quick Watch listens on
  another channel, on a listen-only satellite, and while dual watch waits for Satellite. Section 5.2 has them, and what
  is copied.
- Holding OK saves to the channel, on every tile of both pages, as today.

**The keys in the menu**

| Key | What it does |
|---|---|
| `*` (the Quick key) on Home | Opens page 1, always, also when page 2 was open last. A frequency that was being typed is dropped, as today |
| `*` in the menu | Changes between page 1 and page 2. The first tile is selected. Today it closes the menu |
| Back in the menu | Leaves, from both pages |
| Down or Right on tile 9, Up or Left on tile 1 | Goes on to the other page. This is the way for a radio with few keys |
| 0 | All settings, from both pages |
| Hold `*` | On Home: the key lock, as today. In the menu: nothing, as today. A radio without a key lock takes a held Quick key as a press, as today, so there it changes the page. It does that once, and the repeats of a held key do nothing |

- The title says `Quick 1/2` or `Quick 2/2`. The hint line, where there is one, is `* page  Back exit`. It names the
  Quick key of that radio, for example `P1 page` on the front of the MD-9600.
- `* *` pressed quickly loses no press: 16 key events wait in order (`core/input/input_task.c:25`).
- Every Quick key works like this: `*` on a keypad, P1 on the MD-9600 and its microphone's `*`, P4 or hold `*` on the
  DB25-D PRO, P1 on its front, and a side key that is set to Quick menu.
- A radio that opens the menu with a long OK has no Quick key. There, page 2 comes after tile 9. Holding OK in the menu
  saves, as today. No Crucible radio is like this.
- On 128×64 the menu is a list. Each page has nine numbered rows. A dimmed row stays in the list with its number.
- If the channel or its mode changes while the menu is open with no editor, the page and the selected number stay, and
  the tiles are drawn again.
- Voice prompts, where they are built, speak the selected tile after a change of page. No new recorded word is needed.
- The key functions *Copy to VFO*, *Talkaround* and *Repeater reverse* stay, for users who want one press.

**With an editor open,** for example Brightness, the rules are the same on both pages:

| Key | What it does | Today |
|---|---|---|
| `*` or OK | Takes the value, closes the editor and stays on that page. The next `*` changes the page. A frequency that is not complete or not possible keeps the editor open | The same |
| Back | Closes the editor, as today, and **stays on the page where it was opened**. The next Back leaves the menu. In TX freq, Back first takes back the digits | It also leaves the menu |
| A number | What that editor does with it today: it types in a frequency or code. In Brightness, 1 to 9 are 10 to 90 %, 0 is 100 %, and the editor closes. Where the editor has no use for it, the editor closes and that number's tile on the same page is used | The same |
| Another channel comes into use, also one for which the tile looks the same, or the mode changes | The editor closes and says `Not saved`. Nothing is written, neither to the old channel nor to the new one (section 5.2, *An editor belongs to a place*). Only Brightness stays open, because it belongs to no channel | |

**When a number cannot be used,** its tile is dimmed and stays in its place, also when it is selected. A black and white
display has no gray, so the value there is `-`. The press changes nothing and says why:

| Page 2 | Works | Dimmed, with the reason |
|---|---|---|
| 1 Mode | In the VFO | On a channel: `Mode: set in the channel` |
| 2 Copy to VFO | On a channel | In the VFO: `Already in VFO`. For a channel that the VFO cannot hold, today's reasons |
| 3 TX freq | In the VFO | On a channel: `TX freq: set in the channel`, as today |
| 4 Talkaround | On an FM or DMR channel with a repeater, as the key does | `Repeater operation unavailable`, as today: in the VFO, on a simplex or receive-only channel, and in other modes |
| 5 Repeater reverse | On an FM channel with a repeater, as the key does | The same. On DMR too |
| 6 Scan | See below | In All channels: `No scan in All channels`. In Quick Watch: `Not in Quick Watch`. `Scan: not in this build` |
| 7 Quick Watch | See below | `Quick Watch: not in this build` |
| 8 Satellite | See below | `Satellite: not in this build` |
| 9 Brightness | Always | |

**Scan, Quick Watch and Satellite** run what the Tools entries and the key functions run. They are changes of place by
the rule of section 5.2, and each one is accepted or refused in one step. The menu closes, so Back never returns to it.
Only the Quick Menu closes: a satellite screen under it stays until the radio core has accepted the change.

- **6, Scan**, on a channel scans its zone, and in a VFO its band. In dual watch it scans from the selected side, and
  dual watch ends. **During a scan it stops the scan**, as the scan key does (row A37 of appendix A). While a satellite
  is tracked it scans from the stored place: its zone, or the band of its VFO. A dual watch that waits for Satellite
  ends then, with both records. If the scan cannot start, tracking goes on.
- **7, Quick Watch**, opens Quick Watch and keeps the stored place for its end. With no filled slot its Empty view
  opens, and PTT is refused there (A39a). A dual watch that waits for Satellite ends, with both records. When Quick
  Watch is open already, 7 only closes the menu. The Quick Watch **key** still ends Quick Watch then, as today.
- **8, Satellite**, opens the list of satellites. A scan, dual watch and PTT's target stay as they are until you start
  to track. While a satellite is tracked, 8 only closes the menu, and tracking goes on. **From Quick Watch**, 8 ends
  Quick Watch when the list opens, as today, and not when tracking starts. The chosen channel, its owner and the marked
  slot's owner end there, in one step. In the list, PTT is for the stored place, with its Own. When you leave the
  satellite screens, Quick Watch starts new, as today: the first filled slot is marked, with its Own, and no channel is
  chosen. The radio core keeps the note to start it, and not the satellite screen. If the place was changed in between,
  the note is gone and Quick Watch does not start.
- In hotspot mode the Quick Menu cannot be opened, as today.

No tile can transmit.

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
| Change the dual watch side | 1 (SK2) | 1 (hold Back) | No front key by default | **1** (hold Back) |
| From a channel to the VFO | 3 or more (Zones list), or zone steps | **1** (hold Back) | 6 or more, or zone steps | **1** (hold Back) |
| From a channel to VFO B | Not possible without dual watch | **2** (hold Back twice) | The same, except with mic A/B in the VFO | **2** (hold Back twice) |
| Copy the channel to the VFO | 2 | **3** (worse, `* * 2`) | 5 | 4 |
| Repeater reverse | No key by default | **3** (`* * 5`) | No key by default | 7 |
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
| Page 2 of the Quick Menu | None | 2 (P4 twice, or hold `*` twice) |
| Change between the channel and the VFO | 3 or more (Zones list), or zone steps | **1** (TONE on the front), or 2 on the microphone (hold `*`, 4) |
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
| DB25-D PRO | P1 to P3, VOL, knob, B/E, TONE | Quick, Context, Monitor, knob job, OK, Back, A/B (hold Dual watch) | The same keys. TONE is **VFO A/B** (section 3.5) | The same |
| | Mic P4 | OK | **Quick Menu** | **Shortcuts** |
| | Mic P5 | Back | **Yours to assign** | **Yours to assign** |
| | Mic P6 | Quick Menu | **OK** | **OK held**: saves on Home |
| | Mic P7 | Context | **Back** | **Scan skip**, else Home (section 3.4) |
| | Mic 0 | A digit; hold only says that speed dial is empty | The same | **Reply to last** |
| | Mic `*`, `#` | Down (hold Quick), Up (hold Context) | The same | The same |
| The handhelds and the MD-9600 | Back on Home | Undo one thing; hold does nothing | The same | **VFO A/B**: channel, VFO A, VFO B, and back. In dual watch: the other side (section 3.5) |
| AT-D578UV | All | P4 A/B (hold Dual watch), P6 VFO/Channel (hold Copy to VFO), A/B on its microphone | No change | No change |

Sources: `boards/dm1701/board.c:111`, `boards/mduv380/board.c:139`, `boards/dm32/board_keys.h:17`,
`boards/md9600/board.c:50`, `boards/db25d/board.c:46`.

- SK2 is OpenGD77's own key for this (27). Holding Back is like its Red key, which switches between VFO and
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
| SK2 is no longer A/B | Handheld users with VFO or dual watch habits | `VFO A/B: hold Back` shows the first three times after the update that SK2 is pressed with dual watch or the VFO on |
| The VFO is no longer a zone | Everyone who reaches it with the zone keys or the Zones list | Holding Back, Quick Menu 4, the VFO/MEM key, *VFO/MEM* at the end of Tools, and *VFO* in Find. Section 3.5 has each radio |
| When you leave a running scan for a VFO, another channel, Quick Watch, dual watch or Satellite, the radio later comes back to where the scan started, and not to what it was passing. Side 1 of dual watch is that place too | Everyone who scans. This starts with stage 1 | Scan or Back stops the scan and keeps the held channel, or the channel or frequency that the receiver is on while it searches, as today. The release notes say it |
| Dual watch sides are 1 and 2, not A and B | Users of dual watch | The sides keep their places on the screen |
| `*` no longer closes the Quick Menu, but shows the other page | Everyone who closes it with `*` | The title says `1/2`, and the hint names Back |
| Copy to VFO is `* * 2`, not `* 4`. In the VFO, Mode is `* * 1`, not `* 4`, and TX freq is `* * 3`, not `* 5` | Users who type these from memory | Both pages show the numbers. A wrong `* 4` changes to the VFO or back, and the same keys undo it. A key with *Copy to VFO* works as before |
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

**Text for the release notes of stage 1:**

> **Scan:** When you go from a running scan to a VFO, another channel, Quick Watch, dual watch or Satellite, the radio
> is on the channel or VFO where the scan started when you come back. Side 1 of dual watch is that place too. To stay on
> the channel where the scan has stopped, stop the scan with Scan or Back first. If the scan is still searching, the
> radio stays on the channel that it is passing at that moment.
>
> A scan that cannot go on, for example because its other channels were deleted, also goes back to where it started. If
> that channel was deleted too, select a channel before you press PTT. *Scan resume: Stop* works as before: the radio
> stays on the channel that the scan found.
>
> **Editing:** Changing another channel, or adding or changing a contact that your channel does not use, no longer
> disturbs the channel that you are on, once the radio has checked that the change is unrelated. If you change the
> contact that your channel uses, wait until the screen shows the new contact and one second more. Then press PTT again.
> If the screen shows `Codeplug changed: wait`, the radio has not taken over the change yet. A transmission that has
> already started is not interrupted.
>
> **Writing the codeplug:** If the screen shows `Codeplug error: restart`, the last write did not finish. Turn the radio
> off and on. If a computer was writing the codeplug, load the codeplug again. Channels that the radio finds complete
> and unchanged keep working until then.
>
> **DMR messages:** A message is sent in the timeslot and with the color code that the radio is using, also after you
> change the timeslot by hand. If the transmit frequency, mode, timeslot or color code changes while a message waits,
> the message is not sent and is shown as failed. Send it again. While dual watch, a scan or Quick Watch is
> running, the radio sends a text, a call alert or a radio check on the channel that PTT uses. The radio stays on that
> channel until the message is delivered or has failed, and then continues. If that channel cannot send DMR messages,
> the radio refuses the message and shows the reason.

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

The front panel does not change. TONE is its key for VFO A/B (section 3.5), and holding it is Dual watch, as today. So
holding Back is Home on this radio, as today.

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
| Letting go of P4 too early | The Quick Menu opens in place of the list. Someone who wanted shortcut 5 would then press tile 5, which is Talkaround on FM. So when P4 opened the Quick Menu, **the numbers 2, 3, 4, 5 and 7 only select their tile, and OK (P6) does the job**. These tiles can change the target, the frequency or the channel. The other numbers act at once, as today. After a second press of P4 (page 2), or when hold `*` opened the menu, the menu was clearly meant and every number acts at once. A beep marks the hold |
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

### 3.5 VFO A and VFO B

**Decided (Dave, 2026-12-23), for stage 5.** What you can expect:

- The radio has two VFOs. Each has its own frequency, mode and settings, and the screen always says which one you are
  on.
- One key goes through them: **hold Back on Home** for channel, VFO A, VFO B, and back to the channel that you left.
- **VFO/MEM** is the short way: to the VFO that you used last, and back to the channel.
- In dual watch, holding Back changes between side 1 and side 2. VFO/MEM changes what the selected side is on.
- A zone is a list of channels, and the VFO is not one of them.

![VFO A and B, dual watch and Zones, 160x128](navigation-0.17/sheets/vfo-160x128.png)

Other sizes: [240×320](navigation-0.17/sheets/vfo-240x320i10x5.png),
[160×120](navigation-0.17/sheets/vfo-160x120i5.png), [128×64](navigation-0.17/sheets/vfo-128x64.png).

**Every way into, out of and between the VFOs**

| Way | Today | In stage 5 |
|---|---|---|
| Hold Back on Home (handhelds, MD-9600) | Drops a typed number. Else nothing | A typed number: only drops it. Else channel, VFO A, VFO B, channel. Always this order |
| Hold Back in a menu, or in Quick Watch | Goes Home, or to the Quick Watch list | The same. The next hold, on Home, changes the VFO |
| A/B key function (SK2 today, DB25-D PRO TONE) | In dual watch: the other side. Else only `Turn on dual watch first` | Named **VFO A/B**. In dual watch: the other side. Else the same steps as holding Back |
| MD-9600 microphone A/B key, held on Home | In the VFO: the other VFO. On a channel: `A/B: use VFO or dual watch` | The same steps as holding Back |
| VFO/Channel key function, when it is assigned | To the VFO used last, and back | The same, named **VFO/MEM** |
| Quick Menu 4 | On a channel: copies it to the VFO | VFO/MEM. The tile shows where the press goes: `VFO A`, `VFO B` or `MEM` |
| Tools, last entry *VFO/MEM*: number 9 behind *More* | Not there | The same as the VFO/MEM key. The entry shows where it goes, and then Home shows |
| Zone keys, and Up and Down when they step zones | The VFO is a stop before All channels | All channels and the zones only. In the VFO, a step leaves it, for the zone next to the one you came from. If there is only one zone, it goes back to that one |
| Zones list | First row `VFO` | No VFO row |
| Main menu, value of Zones | `VFO` in the VFO | The zone that you left |
| Find, *VFO* | Opens the Zones list | Goes to the VFO used last |
| Find or typing a frequency | Tunes the VFO used last | The same. The message names it: `VFO A` |
| Copy to VFO | Into the VFO used last. In dual watch, into the one that the other side is not on | The same. `Copied to VFO A`. It is on page 2 of the Quick Menu, number 2 |
| Dual watch, list of zones for a side | First row `VFO`. It cannot say which one | Two rows, `VFO A` and `VFO B`, each with its frequency |
| Dual watch, zone step on a side | The VFO is the first stop | Zones only |
| Quick Watch, choosing a slot | Last row `VFO`: pins the frequency of the VFO in use | The row names it, `VFO A` or `VFO B` |
| VFO scan | Scans around the VFO in use | The same. When you stop it with Scan or Back, or *Scan resume: Stop* does, that VFO has the frequency. When you leave it in any other way, or it cannot go on, that VFO has the frequency from before the scan (section 5.2) |
| Satellite, when tracking ends | Back to the channel or VFO from before | The same, also the same VFO |
| Power-on | The channel or the VFO that was in use, and which VFO | The same |
| Computer and debug link | `vfo`, `vfo_index`, `dual.a`, `dual.b`. CPS writes the first VFO | No change. The first VFO is A |
| Voice prompts | Speak the frequency | The same. They do not say A or B, which would need new recorded words |

**What each radio has.** No user loses the only way to the VFO:

| Radio | To the VFO and back | To the other VFO without dual watch |
|---|---|---|
| DM-1701, MD-UV380, DM-32UV, DM-36 | Hold Back, Quick Menu 4, Tools > VFO/MEM, Find | Hold Back |
| MD-9600 | Hold Back, also without the keypad microphone. Quick Menu 4, Tools > VFO/MEM, Find | Hold Back, or hold A/B on the microphone |
| DB25-D PRO | TONE, Quick Menu 4, Find, and **Tools > VFO/MEM with the knob alone**. Holding Back stays Home | TONE |
| AT-D578UV | As today: P6, and the VFO among the zones | As today: only in dual watch (decision 17) |
| Hotspot images | Hold Back, Quick Menu 4, Tools > VFO/MEM | They have one VFO, because they are built without dual watch. It stays `VFO`, and holding Back goes there and back. With no channels, the radio stays on it |

**The way that is always there is the entry in Tools.** The knob reaches it alone: press for the main menu, then turn
and press for Tools, for *More* and for *VFO/MEM*. Turning and pressing the knob cannot be assigned
(`boards/db25d/board.c:46`), and no microphone is needed. With number keys it is OK, 6, 9, 9. Quick Menu 4 is not such a
way: with its microphone absent and P1 assigned to something else, the DB25-D PRO cannot open the Quick Menu.

No other number in Tools changes. Tools has two pages, and its 16 places are all taken (`core/ui/ui_menus.c:8121`), also
by the entries that a Crucible build leaves out. Number 9 of the second page is free, because only the first page needs
it, for *More*. *VFO/MEM* gets that number on every radio, also when the build has no Quick Watch and number 8 is empty.
Where the menus are a list and not a grid, *VFO/MEM* is the last row of Tools, without a digit. [The file of stage
5](navigation-0.17/stages/stage-5.md) has its slot and the checks.

The VFO's stop among the zones goes, and the entry in Tools and the other ways come, under one switch (`CONFIG_`), so no
build can have only the first half. The switch needs stage 1's. It is on in every normal image, and **off on the
AT-D578UV**, which stays exactly as today (decision 17). If a measured image does not fit with the switch, that image
keeps the VFO among the zones until Dave decides.

**VFO/MEM**

- It is the key function 17 of today, with a new name. An assigned key keeps working. It can be put on the press or the
  hold of every key that can be assigned, on every radio, and from stage 7 on a shortcut number.
- In dual watch it changes only the selected side, and the watch goes on. From a channel it goes to the VFO used last,
  or to the other one when side 1 or 2 is on that already. Back goes to the channel that this side had.
- If that channel is gone, or the other side is on it, section 5.2 has the order in which another one is taken (*When
  the stored channel is gone*).
- With no channel in the radio at all, it stays in the VFO: `No channels`. Holding Back then changes between VFO A and
  VFO B only. A hotspot image has one VFO, so there it changes nothing.
- From Quick Watch, a scan or Satellite it goes by the rule of section 5.2, and then Home shows.

**Both sides on the same VFO** is not possible, as today. In the list, the VFO of the other side is dimmed with that
side's number, and OK says `That is 1: pick another`. VFO/MEM takes the free VFO by itself.

**What PTT uses after a change** is in section 5.2. Going to a VFO, back to the channel and to the other side of dual
watch are changes of place by that rule, from every state: during a call, during a scan, in Quick Watch, while a
satellite is tracked and with an editor open. While you transmit, the press does nothing and is used up. While the
question of a private reply is open, these keys are refused with `OK or Back first`, and holding Back only closes the
question.

**The words on the screen**

| Where | Text |
|---|---|
| Home, in the row of the zone name | `VFO A`, and in DMR with another transmit frequency `VFO A  TX 433.5375`. That is 18 characters, and at least 26 fit. When the row is full, the step is left out first, as today |
| Home on 128×64, and in large text: no zone row | `VFO A` at the right of the frequency, and only `A` or `B` where five characters do not fit. Another transmit frequency shows in FM as today, and in DMR as the offset, `+5M`, as today. So the long text is never drawn there |
| Dual watch | The side's number `1` or `2` at the left, and `VFO A` or `VFO B` where it says `VFO` today. On 128×64 a DMR side does not say it is a VFO today. There `VFO B` goes after the frequency |
| Messages | `VFO A`, `Back to channels`, `Talking on 2`, `1: VFO A`, `Dual watch off: on 1`, `Call on 2: select 2 first` |
| Chinese | `VFO A`, `VFO B`, `VFO/MEM` and the numbers stay as they are. The words around them are translated, as today |

`A` and `B` mean only the VFOs from stage 5 on, and `1` and `2` mean only the sides of dual watch. The rest of this
document and stages 1 to 4 say side A and B for what they build, because the names change in stage 5. The values `A` and
`B` in the debug link stay. Side 1 is A there.

**RadioFoundry and OpenGD77.** RadioFoundry has the same two VFO memories and the same VFO/Channel function. Its zone
keys do not stop at the VFO, but its Zones list has a VFO row. On its MD-9600, the microphone's A/B key goes to the VFO
and back. The stop among the zone keys is Crucible's own. OpenGD77 changes between VFO and channel with its Red key
(16).

**What does not change:** the two stored VFOs, the settings that say which one is in use, the codeplug, and the codes of
the key functions. An older firmware reads all of it (section 10.5).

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
  the *Monitor (hold)* function (35), releasing the key does it. What it puts back belongs to the channel in use when
  the key was pressed. After a change of place the new channel has its own rows. The release then puts nothing back
  there, and a press opens everything on the new channel.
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

Other sizes: [DB25-D PRO](navigation-0.17/sheets/listen-160x128-db25d.png),
[240×320](navigation-0.17/sheets/listen-240x320i10x5.png), [160×120](navigation-0.17/sheets/listen-160x120i5.png),
[128×64](navigation-0.17/sheets/listen-128x64.png).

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

Other sizes: [160×128](navigation-0.17/sheets/call-160x128.png), [DB25-D
PRO](navigation-0.17/sheets/call-160x128-db25d.png), [160×120](navigation-0.17/sheets/call-160x120i5.png), Light theme:
[240×320](navigation-0.17/sheets/light-240x320i10x5.png), [160×128](navigation-0.17/sheets/light-160x128.png),
[160×120](navigation-0.17/sheets/light-160x120i5.png). On the mono screen the caller's name is one size smaller than
today, to make room for the PTT row, also in stage 1. The image marked `STAGE 1` is the call screen after stage 1. The
ones marked `PROPOSED` are the finished design.

## 5. PTT, changes for now, and reply to last

### 5.1 Seven rules for PTT

These rules are for **the operator's PTT**: the PTT key on the radio or a microphone, a Bluetooth button, VOX, the 1750
Hz tone key, and a computer that presses PTT (rigctl, host audio). They apply in every mode and on every screen.

**Everything else that can transmit keeps today's checks and its own destination:** hotspot traffic, the SFR repeater,
CW identification, DMR data and position, APRS, roaming probes, WIRES-X commands, the Satellite arm burst and the bench
tools. None of them ever goes to the operator's target, and the operator's target never blocks them, except where the
table in appendix E says so. DMR data uses the timeslot and color code in use (section 5.6), but its destination is
always its own. Appendix E has one row for every way this firmware can start a transmission.

**The channel in use.** Everywhere in this document, this is the channel that PTT would use **now**. It is not always
the one you hear:

| State | The channel in use |
|---|---|
| Home | The selected channel, or the selected VFO (A or B) |
| Dual watch | The selected side's, also while the other side is heard |
| A scan that searches | The start channel |
| A scan that stopped on a call, **also in the wait after the call and while it looks at the priority channel for a moment, until it moves on** | The channel where it stopped ("held" in this document). During such a look, PTT first tunes back to it, by rule 2. So does the key that stops the scan (section 5.2) |
| Quick Watch, with a chosen channel after *Talk here* | **The chosen channel** (section 5.8), never the marked slot |
| Quick Watch, with no chosen channel | The marked slot's, also while another slot is heard |
| Quick Watch with no filled slot (its Empty view) | None. PTT is refused: `No slot: add a channel` |
| Satellite, while it tracks | None. PTT uses the uplink and tone of the tracked satellite (below), and no target, timeslot, code or tone that you set for a channel changes them |
| Menus, lists and Settings | They change nothing: the row of this table for the state that the radio is in under them applies |

Dual watch does not take over a channel that a scan holds. It starts from the stored place, as every other change of
place does (section 5.2).

**The same channel** means the same number in the codeplug, with the same stored receive frequency and mode. That is the
check that #604 makes for a row (its S7). An edit of any other field, such as the transmit frequency, by anything other
than the channel's own save is A47.

**What a channel sends** is more than its record. A channel only names its contact, by number, and the contact holds the
talkgroup or private ID and perhaps a timeslot (`core/radio/radio_sm.c:3113`, `:3214`). So the radio core compares the
**resolved values**: the transmit frequency, target and its type, timeslot, transmit code and tone, mode, bandwidth and
power that this channel sends with nothing set for now, and whether it may transmit. When a codeplug is loaded, or a
channel, a contact or a list is written, "no change" means that the record **and** these values are the same. If only
the values are different, that is A47a: the same channel, with a new plan and a new identity.

In the VFO, the same channel means the same VFO (A or B) and the same tuning. For that, the radio core gives each VFO a
number that goes up when you change its receive or transmit frequency, mode or SFR role, also when only the transmit
frequency changes. So a target for now does not come back when the VFO returns to a frequency. A receiver that is only
tuned elsewhere, by a scan, dual watch, Quick Watch or Satellite, does not change that number. A VFO scan keeps the
start tuning and the held one apart. When Scan, Back, PTT, a setting by hand or *Scan resume: Stop* ends it on the held
one, that becomes this VFO's tuning and keeps its plan. In every other case the VFO has its start tuning again (section
5.2). A row of Last heard keeps #604's check for the VFO: the same VFO (A or B), frequency and mode (its S8).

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
takes other values. Just before the carrier comes on, the radio core only compares: if a codeplug write has
begun and the values of this start are not proven unchanged, the start is canceled (section 5.2). Letting go of PTT
while it waits cancels it too.

**2. Checked on the channel that will transmit.** First the plan's channel is found and its fixed limits are checked:
receive-only, no transmit frequency, band, mode, transmit inhibit. If a codeplug write has begun since the
radio core last loaded and checked the codeplug, the stored data of that channel is checked too (section 5.2). Then the
receiver is tuned to it if necessary. Then the busy checks run there. If a step fails, nothing is sent. **Another
channel is never used in its place, and the refused press is used up**, on every screen and for every reason: the key
must be released and pressed again.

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

**7. Nothing you can assign transmits.** A shortcut opens a page or does one of eleven named actions (section 6). None
of them keys the transmitter, or arms something that can.

**Satellite.** While Satellite tracks, PTT sends voice on the satellite's uplink with its tone, as today, and the PTT
row shows both, with the satellite's name, on every satellite screen. That is always the satellite that is **tracked**,
also while another one is highlighted. A Doppler step only corrects the frequency. It is not a new plan, so it never
delays or refuses PTT, and the correction in force is copied with the plan. A listen-only satellite refuses PTT, as
today.

**The SO-50 arm burst** is a separate action (hold OK on the satellite screen) with its own tone, 74.4 Hz. It is for the
satellite that was on the screen when the key went down, and for no other one. The request carries that tracking
session. Just before the radio keys the transmitter, the core checks that this session is still the one in use, and that
its satellite needs an arm. If not, nothing is sent, and the screen says `Satellite changed`. Going from A to B and back
to A is a new session, so an arm from the first A is not sent either. **An arm that is accepted starts at once**, as
today, and never waits for a picture. Its plan is copied while that tone is set, and the channel's own tone comes back
afterwards. The 2 s timer belongs to that arm and ends only that one. *Pass squelch* carries the session in the same
way. After a refusal, holding OK on the new screen works at once if that satellite needs an arm.

**What tracking gives back.** Starting to track is a change of place (section 5.2). A scan or Quick Watch ends by that
rule, so the stored place is kept, and no owner is kept. Only dual watch is different: it waits, and the record of each
side and the selected side are kept. After that there are three cases:

| How it ends | What PTT uses then |
|---|---|
| **Without dual watch**, tracking ends, by you or by itself | Own of the channel from before |
| **With dual watch that waits**, tracking ends, by you or by itself | Dual watch goes on. The side that was selected is in use again with its kept record, so a picked target stays. The other side keeps its own record |
| **Any other way**: another channel, a VFO, a copy to the VFO, a scan or Quick Watch, with or without dual watch | A change of place by section 5.2, with one plan. A copy: section 5.2, *Copy to VFO*. A channel: its Own. In dual watch it is the new channel of the selected side, and the other side keeps its record. A copy in dual watch: the selected side is the VFO with the copied values, as its Own. The other side keeps its channel or its VFO, and its record. A copy never goes to the VFO that the other side is on (section 5.2). Dual watch then goes on with these two. A scan: from the stored place, its zone or the band of its VFO, with the Own of its start channel. Quick Watch: Own of the marked slot. Both also end a dual watch that waits, with both records, and it does not come back afterwards. Dual watch turned on while none waits: side 1 is the stored place. Turned off while it waits: only the wait ends, with both records, and tracking goes on. Afterwards the selected side is the stored place |

In the third case there is no plan in between that PTT could send or that a screen could show. In all three, rule 3
applies to the final plan only: it is drawn before PTT is allowed, and if tracking ended by itself, the full second
counts too. When tracking cannot start, nothing changes: a scan, Quick Watch or dual watch goes on, the owner stays, and
a satellite that is already tracked is still tracked.

**Hotspot.** The operator's PTT is refused in hotspot mode and in the SFR repeater role, as today. Section 5.2 says what
PTT uses afterwards. Traffic from the host goes out on the hotspot's frequency with the host's own destination and
timeslot, as today, and these rules do not touch it.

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
(section 5.5). The stage files have PTT's result in every state (appendix B).

### 5.2 One owner for the target

**Changing the place.** The **stored place** is where you were before a scan, Quick Watch or Satellite: a channel in a
zone, or VFO A or B with its tuning. Without one of the three, it is where you are. The **channel in use** is the one
that the PTT line names (section 5.1). Going to a VFO, to another channel, to Quick Watch, to dual watch or to Satellite
is a **change of place**, and one rule holds for all of them:

> A change of place is one step in the radio core. It finds the new place, checks it, and only then leaves the old one.
> The old place keeps what it had before. If a check fails, nothing has changed.

| Step | What the core does |
|---|---|
| 1. Take down | It notes the stored place, the channel in use with its owner, both records and the selected side of dual watch (running, or waiting for Satellite), and the marker and chosen channel of Quick Watch. Nothing is changed yet |
| 2. Find the new place | "Next", "the other side", "back" and "the free VFO" are worked out here and not on the screen, so two quick presses are two steps. **Back** means the stored place. **Side 1 of a new dual watch** is the stored place too. **Here** (*Copy to VFO*, and a step of the knob or of a zone key) means the channel in use. For a VFO scan, "here" is that VFO with its tuning from before. Only a frequency step counts from the frequency that is shown |
| 3. Check | The new place exists, can be read, is in band, and its mode can run. The other side of dual watch is not on it. A scan or a satellite can start there. The radio is not transmitting and not in hotspot mode. For an edit or a copy, the place is still the one that the request names |
| 4. Refuse | When any check fails, the step stops here. The core sends the reason back to the screen, as it does for the repeater keys today |
| 5. End | The scan, Quick Watch, tracking or the waiting dual watch ends **by putting the stored place back in memory**. That place is not tuned, not drawn and not given to PTT |
| 6. Apply | The new place, its owner and the records of dual watch are set, all together |
| 7. Show | There is one new plan with one number, and one tuning. Rule 3 then holds PTT until that plan is on the screen |

So VFO A has its receive and transmit frequency from before when you leave a scan of its band for VFO B, and a zone scan
that you leave for a VFO brings you back to the channel where it started. **Only four things keep the channel or
frequency where the scan is: Scan, Back, the computer's command that stops a scan, and the setting *Scan resume: Stop***
(A37). PTT and a value set by hand on a held channel also stay on it (A38, A37b), and that is the channel in use. They
never take the channel that the receiver is passing.

**Work that was started for a place.** A save, an editor, a tracked satellite and the screens of dual watch and Quick
Watch run beside the radio core. They can finish after the place has changed. So five sentences hold for every part of
the firmware, and every stage follows them:

1. **The radio core alone decides** which place, scan, watch, side and tracking session is in use. Every other part of
   the firmware keeps a copy to show, changes it only after the core's answer, and never puts a place back by itself.
2. **Work belongs to what it was started for:** a place, a record or a tracking session. It carries that identity. Going
   away and coming back is a new one.
3. **The identity is checked at the moment when the work takes effect,** and nothing can come between the check and the
   effect. When it is no longer current, the work does nothing at all, and this includes its cleanup.
4. **A check has no effects.** Nothing is ended, stored, cleared, tuned or drawn before the whole change is accepted.
5. **After a refusal every owner is as before**, and the screen says why.

- **Which identity.** A change to the channel in use carries the place. It is a new one after each change of the channel
  in use, of a VFO's tuning, of what is stored in that channel, or of what that channel sends (section 5.1, A47a). A
  receiver that only listens elsewhere does not change it. A channel that you opened by name in the channel editor
  carries its number and its stored record, so moving the knob does not cancel that editor. An update or a stop of
  tracking, an SO-50 arm and *Pass squelch* carry the session.
- **Which picture.** A key belongs to the last picture that was completely drawn when the key went down, and not to what
  the radio shows when the key is handled. The key takes that identity with it through every queue. Steps from one
  channel to the next are different: two quick ones are two steps, as in step 2 above.
- **A save and a change at the same time.** The one that takes effect first counts, not the one that was sent first. If
  the write has begun, it is finished in its own channel, and the change does not wait for it. The cleanup then does
  nothing in the new place. If the change was first, nothing is written.
- **A cleanup ends only the values that were written.** If you change the power again after holding OK, the newer power
  stays.
- **A request that is lost** because too many are waiting counts as refused. The screen stays as it is.

**Who holds something of a place.** This table gives the rule and the cases that are known now. **It is not the complete
list.** The complete list is the [inventory](navigation-0.17/stages/stage-1.md#the-inventory-the-first-work) that is
made from the code before any behavior changes (decision 19). "Owner" in sentence 5 is everybody in it, and the
owner of the target:

| Who | What it belongs to | What it does |
|---|---|---|
| Holding OK, and the end of the values for now after it | The channel in use on the screen when the key went down, its stored record, and what it sends | Saves that channel or nothing, and ends only what it saved |
| The channel editor and the zone editor | The record that you opened | Save over that record only. When it was replaced: refused |
| Saving a talkgroup | The contact and the channel together | Both, or neither. When the contact was replaced in the meantime: neither |
| A save that waits for your answer, for example about a codeplug that other firmware wrote | The same as the save itself | It is checked when it writes, not when it was asked |
| An editor of a channel setting, and the question of a private reply | The place where it was opened | It closes when that place is no longer in use (below) |
| A key that sets something for now or ends it: a target from a list, a typed number, a step key, a value by hand, Back on Home, and the release of *Monitor (hold)* | The channel in use on the screen when the key went down | It changes that channel, or nothing. It never changes a channel that came into use afterwards |
| *Use* in Mode Search, and the SFR role of a VFO | That VFO with its frequency, and the result on the screen | Changes that VFO, or nothing |
| Satellite: tracking, its updates, its stop and its lists | The tracking session, and the satellite itself, not its position in the list | A late update or stop does nothing. Looking at a list never ends tracking |
| The SO-50 arm, its 2 s timer, and *Pass squelch* | The tracking session on the screen when the key went down | Another session, or a satellite that needs no arm: nothing is sent and nothing changes, `Satellite changed`. The timer ends only its own arm |
| A press of PTT, or any other start, that is accepted and not on the air yet | The plan of the press, with what the codeplug held for it | It sends that plan, or nothing. After a codeplug write has begun it is checked again just before the carrier (the six rules below) |
| A DMR message that waits | The effective transmit frequency, mode, timeslot and color code in use on the channel where it is sent. While dual watch, a scan or Quick Watch runs, a text, a call alert or a radio check first brings the radio to the channel where PTT talks. If PTT would be refused for the place, the message is refused (section 5.6) | It is not sent when one of them has changed, or when it may no longer be sent there. It is shown as failed (section 5.6) |
| The screens of dual watch and Quick Watch | Nothing of their own | They show the core's sides, marker and state. They never take a side from the receiver, and never start a watch again by themselves |
| A row of a list that names a channel, and a slot of Quick Watch | That row or slot, as it was on the screen, with what it would send | That channel, or `Channel changed`. The list is then drawn with the new values, and the next press works |
| What is stored for the next start | The stored place | A channel that a scan or a watch is passing is never stored. A flag is stored only after the core has accepted the change |
| Roaming, APRS, and a detour of the debug link | The place that they left for a moment | They put back only what is still theirs |

**What does not follow the rule word for word**, and why:

| | What | Why |
|---|---|---|
| E1 | You stop a scan with Scan or Back, or a computer stops it. Held: the radio stays on the held channel. Searching: it stays where the receiver is, and a VFO takes that frequency. With *Scan resume* on Stop, the scan ends by itself on what it found | You ask for it (A37) |
| E2 | When tracking starts, dual watch **waits**, with both records and the selected side | Section 5.1. When tracking is refused, dual watch goes on as it was |
| E3 | *Talk here* makes a chosen channel inside Quick Watch. The stored place stays | Section 5.8 |
| E4 | Tracking ends by itself, by *Stop* or when you leave its screens. That is **back**: to the stored place, or to the waiting dual watch with its records | Section 5.1 (A51a, A51b) |
| E5 | The question of a private reply is open. **OK answers it and Back closes it, as always.** Holding Back also only closes it. Every other key is refused with `OK or Back first`. OK belongs to this question and its place, so an OK that arrives after a change does nothing. A computer's request that is accepted closes the question without a reply. One that is refused leaves it open | Rule 6. Nobody is at the keys for a computer |
| E6 | The operator does not go anywhere: PTT and a setting by hand (A38, A37b), roaming (A52), APRS and other short uses of the radio (A55). To check that a channel is free, PTT tunes to it first, and after a refusal the receiver goes back (section 5.1) | Their own rows stay as they are |
| E7 | Hotspot mode, the bench mode and the repeater role have their own checks, and not those of a destination. The rest of the rule counts: nothing ends before they are accepted, and there is no plan in between | They are roles of the radio, not places (A53, A54) |

**What ends by itself, and a codeplug that is loaded.** In each case where the plan changes, there is one new plan, and
rule 3 counts with its full second:

| What | Then |
|---|---|
| *Scan resume* is **Stop**, and the scan finds a signal | It stays on the channel or frequency that it found, as after Scan or Back (A37). That is the channel in use. This is what the setting is for, as today |
| A scan cannot go on: nothing is left to scan, the next channel cannot be read, or it is at the edge of the band | The stored place, with its Own. **Changed from today**, where the radio stays wherever the receiver was |
| Quick Watch cannot go on | The stored place, with its Own. With *Scan resume* on Stop it ends on the slot that it found, as today |
| Dual watch ends because a side cannot be tuned | The selected side with its record (A31). If that is the side that cannot be tuned, PTT is refused: `Channel not available` |
| A codeplug is loaded, or a channel, a contact or a list is written, and the channel in use has the same number, the same stored record and **the same resolved values** (section 5.1) | No change, also for a scan whose list is the same. **This includes adding a contact, and editing another channel or a contact that this channel does not use** |
| The record of the channel in use is the same, but **what it sends is different**: its contact is now another talkgroup, another timeslot or a private ID, the first entry of its Talkgroup List has changed, or it may no longer transmit (A47a) | The channel stays in use, with its Own by the new values. What was set for now ends. A scan, Quick Watch or dual watch goes on. A save, an editor and a key that started before do nothing, with `Channel changed` or `Not saved`. Once the screen shows the new values, a new press sends them. If the channel may no longer transmit, PTT is refused with the reason |
| The channel in use was changed by its own save, also with a contact that this save added | It stays in use, and the saved values are now its own. You need not select it again |
| The record of the channel in use was changed by anything else, or is gone | PTT is refused until a channel is selected (A47). A scan and Quick Watch end, and an editor closes |
| The stored place, a side, a slot or a chosen channel that is not in use was moved, changed or deleted | The radio follows it to its new number. When it comes into use, its Own counts, or the order in *When the stored channel is gone* |
| The same places, and only what they send is different | When it comes into use, its Own by the new values. A record that dual watch kept for that side ends. For a marked slot, which is in use, the row for the channel in use counts |
| New satellite data is loaded while a satellite is tracked | Tracking goes on with the data that it started with, until you stop it or select a satellite |

**A codeplug write: what the radio may transmit.** A computer or a save on the radio changes stored data, and the radio
core takes it over later with a reload. Six rules count for that time:

1. **No new start from unproven data.** From just before the first stored byte can change until the radio core has
   loaded and checked the codeplug, no new transmission starts with values that come from the codeplug. The one
   exception: those values and the permission to transmit are proven unchanged against stored data that is complete and
   readable.
2. **It counts for every transmitter, by where its values come from.** Each value that is sent either comes from the
   codeplug, and rule 1 counts, or it belongs to a session that is independent of the write, and the rule of that
   session counts. The host's hotspot session and the data of a satellite that is being tracked are such sessions. No
   mode is exempt as a whole. A bench signal on a channel, an APRS position that waits on FM, emergency and trunking
   follow rule 1 for the values that they take from the codeplug. The own DMR ID and callsign are such values too, when
   they come from the codeplug. A grant that moves a call to another channel is not a codeplug change.
3. **The last check and the start of the carrier have one order with the write.** A write that began first counts, also
   when no message about it ever comes.
4. **A transmission that is on the air ends with the values that it started with.** The next press is a new start.
5. **A failure is never taken for "nothing changed".** A write that fails before anything changed clears itself. After a
   write that stops halfway, or a reload that fails or never comes, the radio refuses to transmit whatever it cannot
   check. There is always a way out: a later check that succeeds, selecting a channel whose stored data is read again
   and found complete, loading the codeplug again, or a restart that reads it. Selecting a channel from memory alone is
   not enough.
6. **The radio core never waits for the flash:** not for a write, not for an erase, and not for the lock of the storage.
   When it cannot read the data at that moment, the answer is "cannot be checked yet".

What the operator sees:

| What is happening | What PTT does | What to do next |
|---|---|---|
| Something is written that your channel does not use, for example another channel | It works as always once the radio has checked that. Until then it can be refused for a moment: `Codeplug changed: wait` | Press again |
| What your channel sends has changed or cannot be checked yet, and the reload is still to come | Refused: `Codeplug changed: wait`. The press is used up. The screen may still show the old values. A scan or a watch goes on | Wait until the screen shows the new values, and one second more. Then press again |
| The codeplug changes after you pressed PTT and before the carrier is on | The radio sends what it showed when you pressed, if that is proven unchanged. Otherwise it sends nothing, and the press is used up. It never takes the new values | As in the row above |
| The codeplug changes while you transmit | Your transmission goes on to its end. The next press is checked | Nothing |
| The reload is done, and your channel now sends something else, for example to another talkgroup | It sends the new values, one full second after the screen shows them (A47a) | Look at the screen, then press |
| The reload is done, and the record of your channel was changed by something other than its own save, or it is gone | Refused: `Channel changed` (A47) | Select a channel |
| The write failed before anything was changed | It works as before | Nothing |
| The write stopped halfway, or the reload failed or never came | It works on a channel whose stored data is complete and unchanged. On every other channel it is refused: `Codeplug error: restart` | Turn the radio off and on. Or load the codeplug again, or select another channel: the radio reads that one again and checks it |

When only the own ID or the callsign has changed, a start is refused until the reload is done. After it there is no new
plan and no full second, because the screen's target is the same. DMR data has no picture either, so it needs no full
second: it needs the check, before the reload and after it (section 5.6).

**The limit of a restart.** A write over the network, and a fast USB write that is stored first, finish at the next
start from their stored copy. A USB write that goes directly into the codeplug has no such copy when it is cut off.
After a restart the radio shows and sends what is stored, and that can be a mix of old and new channels. PTT still sends
what the screen shows. So load the codeplug again after a write that was cut off.

**How it is built.** The codeplug write is a pull request of its own in stage 1, straight after the inventory and before
everything that relies on it. The places in the code, the order of write and carrier, the failures and the way out of
them, the table of every source, and the tests T22a to T22w are in [the codeplug
write](navigation-0.17/stages/stage-1.md#the-codeplug-write-1w) of the stage 1 file.

**Refused means that everything goes on.** The checks read only the codeplug and the radio's state in memory. They never
tune, and they stop no timer. A scan that goes on therefore keeps the channel that it holds and its hold timer, which
runs on, its position in the list, its skipped channels, and the time of its next look at the priority channel. Nothing
of it restarts. In the same way, Quick Watch keeps its marker, its chosen channel and Auto, dual watch keeps both
records, the owner stays, and an open editor stays open. A satellite is checked before anything ends, so tracking goes
on after a refusal, also when the satellite data was just replaced. A roaming search, a waiting APRS position, a tone
search, and a Mode Search with its result go on too.

**An editor belongs to a place.** Opening an editor for a channel setting notes the channel, or the VFO and its tuning.
When another channel comes into use, also one for which the tile looks the same, or a computer changes this one, the
editor closes, writes nothing anywhere, and says `Not saved`. The save carries the same note. When the place has changed
in the meantime, nothing is saved, whichever part of the firmware has the request at that moment. This counts for OK,
holding OK, `*`, Back and every digit that closes an editor. When the receiver only listens elsewhere for a moment, the
editor stays open. Brightness belongs to no channel, so its editor stays open too. The channel editor and the zone
editor belong to the record that you opened, so they stay open when the place changes.

**The question of a private reply** belongs to its place in the same way. While it is open, the ways to a VFO, a zone or
a channel are refused with `OK or Back first`.

**When the stored channel is gone**, "back" takes the first of these that can be used, as today: the same channel in its
zone, the nearest one in that zone, the first zone with a channel, then *All channels*. In dual watch, the channel of
the other side is left out. When there is none, the radio stays in the same VFO and says `No channels`, or `No other
channel` when only the other side has one. The zone keys use the same order when there are no zones or only empty ones.

**Where it is enforced.** One function in the radio core does the seven steps, and every key, menu, list, shortcut and
computer command calls it. The places in today's code that this replaces, and the starting point for the new code, are
in [the file of stage 1](navigation-0.17/stages/stage-1.md#starting-point-for-the-code).

**One change is one request with the whole destination.** Today a zone and a channel, or in rigctl the VFO and a
frequency, are two or three requests in a row, and between them the radio really is on the first channel of the zone.
From stage 1 the radio's own screens, the web page and rigctl send one request. The old debug link commands stay, and
**an older computer program that sends them one after the other still works**:

| It sends this command | The radio goes to |
|---|---|
| VFO off | "Back": the stored channel. This is a complete change by the rule |
| Zone | The first channel of that zone, as today. This is a complete change by the rule |
| Channel | That channel in the zone. This is a complete change by the rule |
| VFO on, then a frequency | The VFO that was used last, then the new frequency in it. The first is a complete change by the rule. The second changes that VFO only |

The radio carries them out in the order in which they arrive. They name no identity and mean "now". Each one is checked
alone, is accepted or refused alone, and has its own plan and number, so none is merged with another without a word.
Between two of them the radio really is on the place in between, as today, and rules 3 and 5 hold for PTT there. When
the zone is refused, the channel that follows counts in the zone that is still in use, as today. The answer to an old
command is today's: it only says that the radio has taken the command. The result and its reason can be read separately.
A program that needs all or nothing uses the request with the whole destination.

**With the switch of stage 1 off, the old code is built unchanged.** That is the case for the AT-D578UV, which stays
exactly as today (decision 17). The switch covers everything above: the step in the radio core, Satellite, the requests
of the screens, the web page and rigctl, the screens of dual watch and Quick Watch, and the saves. The radio core tests
only the switch and never which radio it is. One build test builds the images with the switch off and runs today's tests
on them. It costs no flash on any radio. It does cost work: a fault that is corrected in one of the two ways has to be
looked for in the other too.

**The owners:**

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
  beside it, and a new target does not change them. Of these changes, only a change of mode ends the target, because the
  new mode has its own.
- **Leaving the channel** is any change of the channel in use, and selecting the same channel again. There are two
  exceptions: selecting the other side in dual watch, where each side keeps its record, and a change of zone that leaves
  the same channel in use. The table below has every case.
- **An owner that was replaced never returns.** For example, with a reply set, you pick TG 93 in the Talkgroup List.
  Back on Home then gives the channel's own talkgroup, not the reply.
- **Moving in the Talkgroup List replaces nothing yet.** The selected row is a candidate. OK, or a PTT that really
  transmits, makes it Picked. Back, or a PTT that was refused, leaves the owner as it was.
- **The other lists** are Contacts, Find, Recent, Messages and a caller's actions, and until stage 6 also today's
  talkgroup picker. PTT on a highlighted row is for one call there, as today. The radio core makes the plan by section
  5.6, as for a row that is picked, and the bottom line shows the whole PTT row before PTT is pressed. Two results are
  different from today. First, the list also gives the core the contact of the row, so section 5.6 can use its timeslot.
  Today it gives only the number and its type, so the contact's timeslot is ignored, and a row with the same number and
  type as the target in use changes nothing. Second, when the one call is over, the channel's own target is in use (rule
  4), with rule 3. It is over when the time after it has passed: the time that the user set for automatic reply, or 10 s
  when that is Off. In P25, NXDN, YSF, M17 and FM such a row does nothing for PTT, as today, and the bottom line shows
  the target in use.
- **From stage 6**, the Talkgroup List and the contact list opened from it set Picked (decision 9). The other lists stay
  as above.
- **In the VFO**, a picked talkgroup is the VFO's own, as today, and has no dot. A reply is for now there too: it
  belongs to that VFO, frequency and mode, has a dot, ends when one of them changes, and is never stored in the VFO.
- If the record of the channel in use is edited by anything other than its own save, or deleted, PTT is refused with
  `Channel changed` until you select a channel. If only its contact changes, you need not select it again (A47a).
  From the start of a codeplug write to the end of its reload, the six rules of section 5.2 count.
- Brightness, volume and dual watch are not channel settings.

**What PTT uses after a change.** "Own" is the channel's own talkgroup, timeslot and code, with no owner. In the VFO
that is what the VFO has stored, also a talkgroup that was picked there. Rule 3 applies to each new plan. A plan is
always the whole plan: when a row changes the channel, its stored frequency, tones, mode, bandwidth and power come with
it. Appendix A lists the rows where power, squelch and the other changes for now end too. The last column says where the
code does something else today.

| What happens | What PTT uses then | Different from today |
|---|---|---|
| You select another channel, or the same one again | Own of that channel | Selecting the same DMR channel again keeps a picked talkgroup today |
| The radio roams to another site | Own of that channel, when the radio settles on it. While it only tries a site, nothing changes. It does not search while something is set for now, as today | |
| The zone changes, and the same channel stays in use | No change | Today the radio loads the channel again, so a value set for now is lost |
| The mode is changed for now | Own, in the new mode, with the frequency and tone that then apply. The *Talkaround* and *Reverse* keys end, and so does Reverse on a channel that becomes DMR, as today | |
| Talkaround or Reverse starts or ends | The owner stays, and its plan is made again for the new frequency, tone, and direct or repeater use (below) | |
| The VFO gets another receive or transmit frequency, mode or SFR role, or you select the other VFO (A or B) without dual watch | Own of the VFO | |
| The channel is copied to the VFO | The VFO, with the values that were copied (below) | In four cases (below) |
| A scan starts | Own of the start channel | |
| The scan stops on a call, also on the priority channel | Own of the channel where it stopped. A new owner can start there | |
| The stopped scan looks at the priority channel for a moment and comes back | No change: the held channel stays in use, with its owner and its values for now | Today the held channel is loaded again, and both are lost |
| The scan moves on by itself, or you skip the channel where it stopped and the skip is done | Own of the start channel. Everything set for now on the held channel ends | |
| You stop the scan with Scan or Back, and it is stopped on a call | The radio stays on the held channel, with its owner. During a look at the priority channel it first tunes back to the held one | During such a look, the radio stays on the priority channel today |
| The same, and the scan searches | The radio stays on the channel that the receiver is on, as today: Own of that channel. In a VFO scan, that frequency becomes the VFO's, with the VFO's own target | |
| The scan ends by itself | *Scan resume* on Stop: Own of the channel that it found. When it cannot go on: Own of the stored place | When it cannot go on, the radio stays wherever the receiver was today |
| You set a timeslot, code, tone, bandwidth or mode, or turn Talkaround or Reverse on or off, during a scan | If the change is possible, the scan ends, and the change is made on the channel in use: the held one, or the start channel. If it is refused, nothing changes, and the scan goes on | Today the change is made on the channel that the receiver is on at that moment, and the scan ends also when it is refused. **The *Talkaround* and *Reverse* keys are different:** today they are refused during a scan. Only the *Talkaround/Rev* function ends it |
| PTT ends the scan | No change: the plan on the screen is sent (rule 1) | During a look at the priority channel, PTT goes to the start channel today |
| Quick Watch starts, or Auto moves the marker | Own of the marked slot. If that slot is empty, deleted or cannot be tuned, PTT is refused, and no other channel is used | Today PTT uses the first filled slot when the marked slot is empty. When it has a channel that cannot be tuned, PTT goes on with the channel that the receiver is on |
| You move the marker by hand | The heard values of a Slot, from #604's Stage 3 and when that slot's newest group call can be answered. Else as in the row above. A chosen channel ends (section 5.8) | |
| Quick Watch ends | By its key or Back, or because it cannot go on: Own of the stored place. With *Scan resume* on Stop: Own of the slot that it found. When you go somewhere else: the row of that change | |
| Dual watch starts | **No scan, Quick Watch or tracking:** the selected side does not change when it is the channel that was in use, and keeps its owner and its values for now. **From a scan, searching or held:** side 1 is the place where the scan started, with its Own, and it is selected. The held channel's owner ends. **From Quick Watch or tracking:** the same with the stored place. Any other side starts with its Own | From a scan, side 1 is the channel that the receiver is on today |
| Dual watch: you select the other side, or talk back does | That side's record | |
| Dual watch: one side gets another channel | Own on that side. The other side keeps its record | |
| Dual watch stops, by you or by itself | The selected side stays in use, with its record. The other side's record ends. If the selected side is the one that cannot be tuned, PTT is refused | |
| Dual watch, Quick Watch or a searching scan only listens elsewhere for a moment | No change | |
| Satellite starts or ends | The satellite, or the place that section 5.1 names in *What tracking gives back* | |
| The hotspot or the SFR repeater role starts, and the radio accepts it | PTT is refused, as today (section 5.1). A scan or Quick Watch ends | |
| The hotspot or the SFR repeater role ends | Own. If dual watch goes on afterwards, Own on both sides | After the hotspot, today, other values for now stay, and so can the target of the other side of dual watch. The end of the SFR repeater role does not touch these values today |
| The contact of the channel in use becomes another talkgroup, timeslot or private ID, by a computer or in Contacts | Own of the same channel, with the new values, after they are on the screen and after the full second of rule 3 (A47a). Contacts that this channel does not use: no change | Every write loads the channel again today, so a target for now is lost also when nothing of the channel has changed |
| APRS, a DMR data message, a WIRES-X command or the debug link uses the radio for a moment | No change. A command that really goes to another place follows the rule above. Nothing that has ended comes back. What each of them may send is in appendix E | Today a picked target is lost when APRS sends |
| The radio is turned off or restarts | Own. The VFO keeps what it has stored | |

**Talkaround and Reverse** change more than the transmit frequency. The core makes the plan again with the same owner,
and PTT waits until it is on the screen (rule 3). The frequencies and tones are those of today:

| | It sends on | FM transmit tone | DMR |
|---|---|---|---|
| Talkaround | The channel's receive frequency | The channel's own receive tone. If it has none, its own transmit tone | Direct. The owner's target gets the values of section 5.6 for a direct channel |
| Reverse | The channel's receive frequency. It receives on the transmit frequency, with the transmit tone | The channel's own receive tone. If it has none, no tone | Not available, as today |
| Back to normal | The channel's transmit frequency | As before. After the *Talkaround/Rev* function a tone that was set for now is gone, as today | Through the repeater again, by section 5.6 |

A tone that was set for now is not used while one of the two is on, as today. If the new plan cannot be sent, for
example because the timeslot of a heard call is not known through a repeater, PTT is refused with the reason. The
channels on which the two can be used are the same as today.

**Copy to VFO** makes the channel in use the VFO's own and goes to the VFO. Today's copy is the base:
the same channels can be copied, the same fields are stored, and the same things stop PTT afterwards.

**A copy never loses a transmit block.** What cannot transmit on the channel cannot transmit in the VFO either, also
after a restart. No owner and no value for now changes that. If you set another mode in the VFO afterwards, receive-only
still counts, and the marks of P25, NXDN and AES count again as soon as the VFO is back in their mode, as today:

| Block | How the VFO has it |
|---|---|
| Receive-only, in every mode | Stored |
| P25 channel that is marked encrypted | Stored as a mark of its own, beside receive-only. PTT is refused, so nothing is sent in clear |
| NXDN channel whose system is missing or does not allow transmitting | Stored as a mark of its own |
| DMR channel with AES | The number of the key and the system are stored, never the key. The key is checked again at each PTT |
| Listen-only satellite: no transmit frequency | Stored as receive-only. **Changed from today** (below) |
| Frequency, band, transmit limit, battery, a missing callsign, busy, and all other checks | Not stored. They are made again at each PTT, on the VFO |

**Which channels.** As today, nothing is copied, and the radio says why, when: the radio is in the VFO already (also
with the selected side of dual watch, running or waiting for Satellite), the channel follows a trunked system, a
frequency is outside the bands, or the firmware or the radio cannot run the mode or the NXDN rate there. It also does
nothing during a transmission and in hotspot mode.

**What is stored, by mode.** The last column has every value that is set by hand and that the copy stores. These are
the ones that it stores today:

| Mode | Stored from the channel | Set by hand, and stored too |
|---|---|---|
| All | Receive and transmit frequency. FM and DMR in direct mode: the receive frequency for both. Mode, bandwidth, power, receive-only, and the SFR role or none | Talkaround or Reverse, a mode, a bandwidth and a power for now |
| FM | Receive and transmit tone | A tone for now. In the other modes the VFO's own tones stay |
| DMR | Target, timeslot and color code. With AES: which key, and its system | A target that was picked, a timeslot and a color code for now |
| P25 | Receive and transmit NAC, the group it listens to, the group or unit it calls, its own unit number, talkaround, the encrypted mark | On a stored P25 channel: nothing. The unit number in the radio's P25 settings, when there is one, goes before the channel's |
| NXDN | Rate, receive and transmit RAN, the group it listens to, the group or unit it calls, its own unit number, the emergency mark, system, cipher, key number, the transmit block | On a stored NXDN channel: nothing |
| YSF | Receive and transmit DG-ID, voice mode, narrow deviation | The quick DG-ID, which sets both directions, and the quick voice mode |
| M17 | CAN, hear every CAN, destination | On a stored M17 channel: only that every CAN is heard, also when the monitor or the Listen page has it open at that moment |
| P25, NXDN, YSF and M17, on a channel without settings of its own for that mode, for example when the mode was changed for now | The radio's settings for that mode, in the fields above | What you changed there. P25: the NAC, and a group or unit that was picked. NXDN: the rate, the RANs, and a group or unit that was picked. YSF: the voice mode and deviation, and the two quick values. M17: the CAN, hear every CAN, and the destination |
| Never | The name, squelch, the Talkgroup List, keys, and the settings for data, roaming and emergency | Monitor and the Listen page, except in M17 as above |

On stored P25, NXDN and M17 channels, 0.17 makes some tiles usable for now that are dimmed today (section 2.2), and from
stage 6 also the Talkgroup List. **A value that is set there is not stored by a copy.** The VFO gets the channel's own
value, and the screen shows it before PTT is allowed.

**What a heard call gave is never stored, in any mode.** This rule goes before the table above:

| Owner | Target, timeslot and codes that the copy stores |
|---|---|
| None | The channel's own, by section 5.6. In DMR, a timeslot of its own contact is stored too |
| Picked | DMR, and P25 and NXDN without settings of their own: **the ones in use**, with a timeslot or code that was set by hand. This is a choice that you made, so it is also stored when you chose a person with *Call back* (DMR) or with *Talk to* in the actions of a caller, as today. YSF: the quick DG-ID. Otherwise: the channel's own |
| Reply, One call, Row, Slot, Jump or Automatic | **Nothing of theirs.** All values come from what is underneath: the channel's own, as with None. An owner that was replaced before does not come back (rule 4) |

So the VFO never keeps a heard talkgroup, the caller of a private reply in P25 or NXDN, the caller's callsign in M17, a
heard NAC, RAN or CAN, or the DG-ID of a YSF reply, also not after a restart.

Bandwidth, power, tones and mode have no owner, so they are copied in each case.

**This is different from today in four cases:**

- **During *One call*.** Today the copy does not store the call's target either. But it stores a talkgroup that was
  picked before the call. It also stores the channel's timeslot when the channel's own contact has another one, unless a
  timeslot was set by hand: that one is stored, and a color code that was set by hand too. From 0.17 the target, the
  timeslot and the color code are the channel's own. An automatic reply adds nothing of its own to the copy, as today. A
  timeslot or a code that is set by hand is stored, and no automatic reply starts while it is set. If that change had
  ended before the automatic reply, nothing of it is stored.
- **While a scan or Quick Watch listens on another channel.** The copy is a change of place by the rule above. It takes
  the channel in use (section 5.1), and the scan or Quick Watch ends. Today it takes the channel that the receiver is on
  at that moment. In dual watch nothing changes: the copy takes the selected side, as today.
- **On a listen-only satellite.** Today the copy makes the receive frequency the transmit frequency too, so the VFO
  could transmit on the satellite's downlink. From 0.17 the copy is receive-only, whether the channel from before could
  transmit or not (decision 13). On other satellites the copy takes the frequencies and the tone in use, as today.
  Tracking ends.
- **While dual watch waits for Satellite and its other side is a VFO** (decision 14). From 0.17 the rule is the same as
  in running dual watch. The side that was selected when tracking started decides whether a copy is possible: when that
  side is a VFO, the copy is refused. Otherwise it goes to the VFO that the other side is not on, and that VFO becomes
  the selected side. The other side keeps its VFO, its frequency and its record. Today the copy goes to the VFO that was
  used last. When that is the other side's, the copy replaces its frequency and selects that side.

**The dot** is a middle dot before the value, on Home, in the Quick Menu and in lists. It and the value are in the
theme's warning color. The channel's name also gets a dot when anything has changed. The dot is a shape, so it works in
mono. It is never inverse. The hint line reads `Hold OK save  Back undo`.

**What Back does on Home**, one step per press, in today's order: ends an entry, closes the banner, stops a scan, ends
the automatic reply, closes the monitor, undoes all changes for now, then leaves dual watch.
A message names the target after the undo: `Changes undone: TG 3100`.

**Where today is different** (all verified). The table above has the differences after a change of channel:

| Today | Proposed |
|---|---|
| A talkgroup for now has an inverted arrow, no dot, and the name has no dot | A dot on both |
| With only a talkgroup changed, holding OK says "Nothing to save" | It is saved, by the rules below |
| The picker's own hold saves a talkgroup, a second way | Kept. It does the same thing |
| Saving squelch on a channel with no squelch of its own changes the **whole radio's** default | Saved in the channel. This needs the "own squelch" value written, which the codeplug has |
| Quick Menu dots are gold, Home's are amber | One color |
| P25, NXDN and M17 tiles on a channel that uses the radio default change that default at once | For now first, then hold OK |
| A timeslot chosen by hand stays when another talkgroup is picked | The last deliberate choice wins (section 5.3) |

**Saving with hold OK.** The save writes the values that were on the screen when the key went down, or it writes
nothing. **It checks before it writes:**

1. It takes the storage lock, so that no other write to the codeplug can come between the steps.
2. It checks that the channel is still the one on the screen when the key went down, that its record is as it was read,
   and that its contact still gives the same values. This check and the write cannot be separated. If one of them is not
   the same: `Channel changed`.
3. It works out what the channel would send after the save, with the same function that makes the PTT row. If that is
   not exactly what was on the screen, it writes nothing and says why.
4. It writes, reads the channel back and compares. If that fails: `Not saved: check the channel`.
5. It ends the changes for now that it wrote, if the channel is still in use since the key went down. A newer value
   stays.

| Case | Result |
|---|---|
| The talkgroup is a contact, and the channel would then send exactly what is shown | Saved. The change for now ends, and the dot goes away |
| The talkgroup is not a contact | `Save TG 3126 as a contact first` |
| After the save, section 5.6 would give the contact's own timeslot, and that is not the one shown | `Contact has TS1: cannot save TS2` |
| Several contacts have this number | The contact that was picked, not the first one with the number |
| A highlighted row, the heard values of a marked slot, or a jump, also one from *Talk here* | `TG 91 is for now only`. Power, squelch and the rest are saved |
| Talkaround and Reverse | Left out, as today, and the message says so |
| The channel changed between the key and the write | Nothing is written: `Channel changed` |
| The channel changes when the write has begun | The channel from the screen has the new values. On the new channel nothing is written, and its changes for now stay |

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

The stage files have every change of owner, with the channel, dual watch, scan and Quick Watch cases (appendix A).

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
| Dual watch, and the call is on the other side | `Call on 2: select 2 first` | No change |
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

Other sizes: [240×320](navigation-0.17/sheets/reply-240x320i10x5.png),
[160×128](navigation-0.17/sheets/reply-160x128.png), [DB25-D PRO](navigation-0.17/sheets/reply-160x128-db25d.png),
[128×64](navigation-0.17/sheets/reply-128x64.png).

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
- DMR data has its own rule, below.

**DMR data: which timeslot, code and destination.** Decided (Dave, 2026-12-24, decision 18): a DMR message uses the
timeslot that you set by hand, the same as your voice, until you leave the channel. The color code comes from the same
place. That is the setting that the radio's DMR part has in use, and it is what [PR
#603](https://github.com/wc8mi/crucible/pull/603) does (`tx_target_edit()` and `dmr_configure()` in
`core/radio/radio_sm.c`, `tx_start_data()` in `core/dmr/call/dmr_call.c`). So for data nothing is worked out a second
time.

| In use for the channel | Timeslot and color code of a new message |
|---|---|
| Nothing set for now | The channel's own: the timeslot of its contact when that has one, else the channel's, and the channel's color code |
| A timeslot or a color code set by hand | That one, until you leave the channel, save, or undo with Back |
| A target picked from a list, a typed number, or *Call back* | The timeslot and code that the PTT row shows. A contact with its own timeslot moves messages to that timeslot too |
| Reply to last, a jump from Last heard, or a slot of Quick Watch with a heard call | The **resolved** timeslot and code of that call: what the function of this section makes of the heard ones on this channel, as the PTT row shows. When the reply ends: the channel's own again |
| Automatic reply | The channel's. It changes only the talkgroup (section 5.5) |
| SFR user, extended range | The repeater's inbound timeslot and code, as for voice (above) |
| A channel in another mode (M17, YSF, P25, NXDN, FM) | No DMR message is sent: refused before it starts. Changing to such a channel ends a waiting one |

- **The destination is always the message's own:** the person or group that it was written to, or the server that is
  set. It is never the target that you picked for voice, and sending a message never changes that target.
- **A waiting message ends when the effective transmit frequency, mode, timeslot or color code in use changes.**
  Effective means the values that the radio's transmitter is set to at that moment, which are not always those of the
  channel in use. The message is not sent later and not sent again, and it is shown as failed. The receive frequency
  alone does not count. If the same values are written again, nothing changes. Going to other values and back counts as
  two changes, so the message has ended.
- **A codeplug write counts too, also before its reload** (section 5.2). While these values and the permission to
  transmit cannot be checked, nothing is sent. After the reload the permission is still needed: a finished reload alone
  never allows a waiting message to go. If the channel may no longer transmit, the message ends, also when the four
  values are the same. The same counts for the other DMR data.
- **A text, a call alert or a radio check goes out where PTT would go at the moment of sending, and if PTT would be
  refused for that place, the message is refused with the same reason.** This is the rule that Dave approved for PTT,
  applied to what the operator sends by hand. The place is the channel in use (section 5.1): the selected side of dual
  watch, the chosen channel of Quick Watch or else its marked slot, the channel on which a scan has stopped, also while
  it looks at the priority channel, or the start channel of a scan that searches. When the marked slot is empty or
  deleted and there is no chosen channel, nothing is sent, and no other channel is used.
- **The message keeps the radio on that channel.** Decided (Dave, 2026-12-24, in #603). While dual watch, a scan or
  Quick Watch runs, the radio first tunes to the channel, and only then takes the message. The message waits there, all
  its tries go out there, and the radio waits there for the answer. When the message is delivered or has failed, dual
  watch, the scan or Quick Watch goes on. Until then, calls on the other channels can be missed. A second receiver goes
  on listening.
- **A message goes out on the side that is selected when it is sent**, not on the channel where writing it began. If you
  select the other side of dual watch while a message waits, or move the marker of Quick Watch to another slot, the
  radio follows. When the effective values there are different, the message ends by the rule above, and is shown as
  failed. When they are the same, it is sent there. It is never sent on the side or the slot that you left. If PTT would
  be refused for the new slot, the message fails with that reason.
- **A message that is refused changes nothing, exactly as a refused PTT** (sections 5.1 and 5.2). If the radio cannot
  tune to that channel, the message fails with `Channel not available`, and is shown as failed. The receiver goes back
  to where it was, and the scan, dual watch or Quick Watch goes on.
- **The tuning can also fail later**, when the radio already stays on the channel for the message, for example when it
  follows you to the other side. The message then fails in the same way, and the scan or the watch goes on as it does
  after a message that was delivered. It returns to where it started only if it cannot go on, and dual watch then ends
  on its selected side, by the rule that section 5.2 already has.
- **Other ends.** If the channel refuses data for ten seconds without a break, for example because transmitting is
  turned off, the scan or the watch goes on. The message then ends with the first change to other effective values, so
  it never goes out with the values of another channel. Stopping the scan and changing the channel work as usual. A scan
  that you start while a message waits begins after the message.
- **The menu checks the channel in use**, and not the channel that the receiver is on. So you can send while the radio
  listens to an analog or receive-only channel. If the channel in use cannot send DMR data, the menu refuses and shows
  the reason. If that becomes true only after the menu has accepted the message, the message fails and is shown as
  failed.
- **What comes from #603 and what from stage 1.** #603 keeps the radio on the channel, as read at `aff8cdbc5`. Pull
  request 1c of stage 1 adds what #603 does differently: the chosen channel, the refusal for an empty slot, the held
  channel during a look at the priority channel, a waiting message that follows the marker of Quick Watch, the scan or
  watch that goes on when the channel cannot be tuned, and the check in the menu. #603 is still in review: its
  independent review and its gate are to come, and it was not tried on a radio. If #603 changes, this section follows
  it.
- **A message that has already been on the air when these values change** goes to its end, is not tried again, and still
  accepts its answer for one more waiting time.
- **On a Tier III system** (off in Crucible releases) a change of channel by the system is exempt: the system moves the
  message to the channel that it grants.
- **Position, registration, IP and APRS over DMR** use the same timeslot and code as messages (Dave, 2026-12-24,
  decision 18: "Yes, same as messages"). APRS on FM keeps its own frequency. When a registration server is set, a new
  timeslot or code can also start a new registration, because it can be another network. Registration also looks at the
  receive frequency, and starts only when all these values have stayed the same for about five seconds. So it may not
  start while dual watch or a scan keeps changing them.

**This other data does not keep the radio on a channel.** While a text, a call alert or a radio check does, everything
goes out on that channel. At any other time, on a radio with one receiver, dual watch, a scan or Quick Watch goes on.
The data then uses the channel that the receiver is on at that moment, also one that is only listened to, and a change
to other effective values ends what waits. Radios with two receivers have this only in a scan and in Quick Watch, and in
dual watch while the second receiver does not work. **This is open, and it belongs to #603.** Today's firmware does it
too, and nothing in this design causes it. The table only describes it, and no solution is designed here:

| Data | Can it get lost? | Can it go out on a channel that is only listened to? |
|---|---|---|
| A position by APRS over DMR | Yes: when that channel is not DMR, when other data is being sent, or when the radio goes on before it is on the air. It is not sent again. The next one is the next beacon | Yes |
| A location report that a server or a radio has asked for at intervals | Yes, that one report. The next one comes after the interval | Yes |
| The answer to a request for the location | Yes, when it waits to be sent and the radio goes on | Yes, when the radio has gone on before it prepares the answer |
| A registration | One that waits ends, and has used one of its six tries. The next try follows its schedule. After the last one there is none until something changes or the server asks | Yes, when the receiver stays there for about five seconds, for example during a call. The radio then registers with the values of that channel. Signing off goes out on the channel that the receiver is on |
| IP packets | Yes: one that the data service has already taken. One that waits in the outer ring stays, until it is too old | Yes, one from the outer ring |
| Acknowledgments and other answers of the radio | Yes, when the radio goes on before they are sent | No. They go out where the request was heard, or not at all |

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
| 19 | *Talk here* in Quick Watch | Works as today in its Stage 1 (Dave left it out of Last heard for 0.16 on 2026-12-24, see section 5.8). Later stages do not name it, and its section 8 (lines 440 to 448) says that the marker decides the channel | Section 5.8 | **#604 is amended**: *Talk here* uses the same function as OK, and the chosen channel is the one that H11 and S14 compare with (number 12). A channel in no slot can also be the one PTT uses (decision 10) |

### 5.8 *Talk here* in Quick Watch: the chosen channel

**Decided (Dave, 2026-12-23).** It is the only place with this rule. It is part of stage 1 and does not need #604's
Stage 3.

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
| It ends when | You move the marker, also with the number of the slot that it is on. You select *Release hold*. While there is a chosen channel, it is in the menu that OK opens, from stage 1, also when the marked slot is empty. You select *Clear slot* on any slot, which ends Hold today too (`core/ui/ui_quickwatch.c:1356`). *Talk here* chooses another row. No slot is filled any more, by *Clear slot* or by a computer: Quick Watch then shows its Empty view, as today. Quick Watch ends, also when the list of satellites opens (section 2.2) |

**One step ends it.** The chosen channel, its owner and the values set by hand on it go together. PTT then uses the
marked slot. After you moved the marker, that is the heard group call of that slot if it can be answered (from #604's
Stage 3), else the slot's Own. After *Release hold* or *Clear slot* it is always the slot's Own. *Clear slot* on the
marked slot first moves the marker to the next filled slot, as today. If the marked slot is empty, deleted or not
tunable, PTT is refused. In the Empty view there is no channel in use, and PTT is refused until you add a slot or leave
Quick Watch (A39a). When Quick Watch has ended, PTT uses the stored place (A39, section 5.2). The new plan is subject to
rule 3, so PTT sends nothing until the screen shows it.

**What it needs from Last heard: nothing.** *Talk here* is in Quick Watch today (`core/ui/ui_quickwatch.c:1540`). On
2026-12-24 Dave left it out of Last heard for 0.16, and it comes back there later. In Quick Watch, as approved here, it
stays. If the pull requests of Last heard also take away the entry in the menu that Quick Watch opens, stage 1e brings
that entry itself.

**Why not leave it as today.** Today *Talk here* tunes to the channel, but PTT goes there only while Quick Watch still
counts the marked slot as the one it listens to. Else PTT goes to the marked slot (`core/radio/radio_sm.c:7410`,
`:10314`). And the talkgroup is set also when the tuning failed (`core/ui/ui_quickwatch.c:1568`). So something must
change.

**ADR 015.** Its [Amendment 3](adr/015-views-and-quick-watch-slots.md#amendment-3-the-chosen-channel-of-quick-watch) has
the lines that this changes there. It applies when all of stage 1 is on (section 10.2). What the record says about 0.16
does not change.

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
| Eleven actions | Scan, Power, Talkgroups, Zones, Channels, Contacts, Dual watch, Monitor, Display toggle, Listen, VFO/MEM (section 3.5). VFO/MEM is on no number until the user assigns it |
| Pages | Any main menu, Tools or Settings page that only opens |
| Never | Anything that transmits or arms a transmission: VOX, tone burst, Emergency, APRS send and beacon, messages, WIRES-X, hotspot, repeater mode, Bluetooth PTT |

The second revision also allowed Quick Menu tiles and any setting that steps. Those are removed: a fixed list is easier
to check, it uses less flash, and a page is one press away from the setting.

**Which channel.** Power, Talkgroups, Listen and VFO/MEM act on the channel in use (section 5.1), also when you hear
another one. Monitor opens what is heard now.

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

**CSV:** the export keeps the old column names, so that older editors and other tools can still read the files. The
import accepts the new names `Talkgroup List` and `TG List` as well. An older editor does not know the new names. They
are in two places: the channel's list column (`site/static/js/codeplug/csv.js:466`) and the name column of the lists'
own table (line 394).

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

Other sizes: [240×320](navigation-0.17/sheets/longest-240x320i10x5.png),
[160×128](navigation-0.17/sheets/longest-160x128.png), [128×64](navigation-0.17/sheets/longest-128x64.png). Three rules
come from them:

- A name is cut at its end. Today a long text is cut in the middle (`gfx_text_fit`), which would hide digits of a long
  talkgroup number.
- When the PTT row is too long, an arrow replaces the word `PTT`: `→TG 16776414 CC14 Direct`.
- In a Quick Menu tile, a long number is shown without `TG`, and its dot moves to the tile's name.

**VFO A and B, and the Quick Menu's pages.** All sizes are in [`sheets`](navigation-0.17/sheets). The last column has
the end of each page, a press on a dimmed number, and Tools with its new last entry *VFO/MEM*:

| Display | VFO A and B | Quick Menu pages | Ends, dimmed numbers, Tools |
|---|---|---|---|
| 240×320 | [vfo](navigation-0.17/sheets/vfo-240x320i10x5.png) | [quick](navigation-0.17/sheets/quick-240x320i10x5.png) | [ends](navigation-0.17/sheets/ends-240x320i10x5.png) |
| 160×128 | [vfo](navigation-0.17/sheets/vfo-160x128.png) | [quick](navigation-0.17/sheets/quick-160x128.png) | [ends](navigation-0.17/sheets/ends-160x128.png) |
| 160×120 | [vfo](navigation-0.17/sheets/vfo-160x120i5.png) | [quick](navigation-0.17/sheets/quick-160x120i5.png) | [ends](navigation-0.17/sheets/ends-160x120i5.png) |
| 128×64 | [vfo](navigation-0.17/sheets/vfo-128x64.png) | [quick](navigation-0.17/sheets/quick-128x64.png) | [ends](navigation-0.17/sheets/ends-128x64.png) |

A VFO with another transmit frequency on every page and overlay is not drawn here. It belongs to the gallery of stage 5,
which draws the real screens and fails on text that is cut.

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

**Where the four to take would go (proposed).** Number 1 belongs to stage 3, and number 2 to stage 6. Numbers 3 and 4
fit stage 5. They are not in the contents of these stages in section 10.2 by name, except number 1. It is not certain
that the estimates there include their 250 to 400 bytes, so the first measured build of each stage counts them.

For the ones marked "Have it", the only work is a short page in the documentation: *Coming from OpenGD77*. It is the
cheapest item here, and it costs no flash.

## 10. Build stages

### 10.1 What fits

Free flash is from #604's measured table. All sizes of this work are **estimates**, based on the size of the present
functions in a default MD-UV380 build of the baseline: `call_back_key` 288 bytes, `ui_talk_step` 412, `ui_quick_tile`
1,260, `draw_dmr_call` 1,916, `save_channel_job` 280, the Talk & Listen table 864, the Keys table 1,224.

- This work: 8,375 to 16,800 bytes of flash. Last heard: 3,300 to 7,500 bytes.
- RAM: 500 to 950 bytes, of which 200 to 550 are in stage 1: the identities, the waiting save, the satellite check, the
  picture that each waiting key belongs to, and the state of a codeplug write. The least free today is 24,164. It is an
  estimate too, so it is measured with the flash, for every image.
- **The DM-32UV, DM-36, DB25-D PRO and all hotspot images have room**, about 22,400 bytes or more at the worst estimate.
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
image with both drops must pass the Satellite tests of [stage 1](navigation-0.17/stages/stage-1.md): the tracking screen
draws its plot, an uplink with CTCSS sends the tone, and the SO-50 arm burst sends 74.4 Hz.

**For information only, not approved:** Battery graph (3,084 and 3,112 bytes), Mode search (2,820 and 2,800), RSSI graph
(1,756 and 1,772), Tone search (1,376 and 1,360), Zone priority (968 and 948). No digital mode and not Satellite is ever
on such a list.

**If a stage does not fit** after the two approved drops, it stops, reports the measured bytes for that image, and Dave
decides. Nothing else is dropped without an answer.

### 10.2 The stages

Each stage is one pull request to `releases/0.17`, complete and useful alone. Only stage 1 comes in several, see below.
Each new feature has a switch (`CONFIG_`), off on the AnyTone boards, also the one of stage 1 and the one for VFO A and
B and the Quick Menu's pages. So the AT-D578UV stays exactly as today (decision 17). Only the new name *Talkgroup List*
appears there. This is the only table of what must come first.

| Stage | Contents | Flash (estimate) | Needs before it |
|---|---|---|---|
| 1. PTT rules | The send plan, checks on the right channel, owners, canceled keys, the chosen channel of Quick Watch (section 5.8), the PTT row, **also as a plain line on today's call screen in every mode, in place of `PTT replies`**, the function of section 5.6. **The one step for every change of place** (section 5.2), with its five sentences, its reasons for a refusal, the editors, saves and other work that belong to a place, what ends by itself, and all ways that exist today. **The rule for a codeplug write** (section 5.2). **It starts with the inventory from the code** (below). Of today's reply window, only the part after a group call stays | 2,075 to 4,600 (below) | #604 Stages 1 and 2, #602, #603 |
| 2. Names and marks | Talkgroup List rename, dots, the `→TS2` arrow, saving a talkgroup and squelch | 800 to 1,500 | Stage 1, #588, #591 |
| 3. Listen | Three rows, defaults, migration, Monitor key restores | 900 to 1,800 | Stage 1, #590 |
| 4. Mismatch | TS and CC inverse, and the rest of the call screen in section 4.4, the same for NXDN, P25, M17 and YSF | 450 to 900 | Stages 1 and 2 |
| 5. Reply to last | The heard call, the keys, Quick Menu 5, automatic reply off, private question. The DB25-D PRO's new presses, hold 0, hold P4 (Quick Menu until stage 7), hold P7 and the hold `#` rule. VFO A and B, VFO/MEM and dual watch sides 1 and 2 (section 3.5). *VFO/MEM* as the last entry of Tools. The two Quick Menu pages (section 2.2), with a revision of [ADR 009](adr/009-quick-menu-and-identity.md). The new ways use the one step of stage 1 | 1,550 to 3,200 (below) | Stages 1 and 4. In Quick Watch: #604 Stage 3 |
| 6. Talkgroup Lists | Picker, manual entry, next and previous keys, P25 and NXDN lists | 900 to 1,700 | Stages 1 and 2 |
| 7. Shortcuts | The list on a held key, assigning, editor rows | 1,200 to 2,200 | Stage 5 |
| 8. Menus | Main menu order, Talk & Listen pages, Recent moves | 500 to 900 | Stage 6, #604 Stage 1 |

**Stage 5's estimate** has two parts that were added on 2026-12-23:

| Part | Flash (estimate) |
|---|---|
| Reply to last, the keys, automatic reply off, as before | 600 to 1,300 |
| VFO A and B: hold Back, names, zone step and Zones list, Find, dual watch sides 1 and 2 | 300 to 600 |
| VFO/MEM: tile 4, its icon, the new names | 100 to 200 |
| *VFO/MEM* as the last entry of Tools | 50 to 100 |
| Two pages: the page, `*`, Back, title, hint | 150 to 300 |
| The tiles of page 2, and why each one is dimmed | 350 to 700 |
| All of stage 5 | 1,550 to 3,200 |

They need no codeplug bytes and one or two bytes of RAM. Both parts come together in stage 5: tile 4 can only become
VFO/MEM when page 2 has a place for *Copy to VFO*, Mode and TX freq. Stage 7 adds VFO/MEM to the list of shortcuts.
Stage 8 gives up nothing, because it changes the main menu and Settings only.

**Stage 1 grows by 1,150 to 2,650** for the one step and the codeplug write of section 5.2:

| Part | Flash (estimate) |
|---|---|
| The PTT rules, as before | 850 to 1,700 |
| The function that changes the place | 250 to 450 |
| Its reasons, and the answer to the screen | 50 to 100 |
| Editors that belong to a place | 50 to 100 |
| What follows Satellite and Quick Watch | 50 to 150 |
| Saves and their cleanup, with their identity | 100 to 200 |
| Satellite: checked before the start, with a session and data of its own | 100 to 250 |
| The screens of dual watch and Quick Watch follow the radio core | 50 to 150 |
| What ends by itself, a codeplug that is loaded, *Use* in Mode Search and the SFR role | 50 to 100 |
| From review round 16: the SO-50 arm with its session, the comparison of what a channel sends, the picture that a key belongs to, and satellite channels written by a computer | 100 to 350 |
| The codeplug write (review rounds 17 and 18): the mark before the first byte, the gate between write and carrier, the check against stored data for every source, the unfinished write with its way out, and two messages | 350 to 800 |
| A text, a call alert or a radio check goes where PTT would go, or is refused as PTT is (section 5.6) | 75 to 250 |
| All of stage 1 | 2,075 to 4,600 |

It is in stage 1 and not in stage 5, because stage 1 gives each place its one plan with one number. Without this step,
stage 1 would build the wrong way out of a scan, Quick Watch and Satellite, and stage 5 would have to replace it. The
code that it makes unnecessary is not counted as a saving.

**Stage 1 turns on as a whole.** The new PTT rules, the one step for a change of place and Amendment 3 of ADR 015 take
effect together, or not at all. There is one switch. Because this is the largest stage, it comes as the inventory and
then six pull requests with code. They are reviewed one by one, each with its own tests:

| Pull request | Contents | Needs | Flash (estimate) |
|---|---|---|---|
| Inventory | The list from the code, and the search that repeats it. No firmware code | | None |
| 1w | **The codeplug write:** what the radio may transmit from just before the first changed byte to the end of the reload, for every transmitter. With the comparison of what a channel sends | The reviewed inventory | 400 to 900 |
| 1a | The one step and its contract, with every request of today, what ends by itself, and what the channel in use does after a reload | 1w | 325 to 625 |
| 1b | Saves and editors | 1w, 1a | 200 to 425 |
| 1c | Satellite with its arm, dual watch and Quick Watch follow the radio core. A message sent by hand goes where PTT would go (section 5.6) | 1w, 1a | 300 to 950 |
| 1d | PTT on the right channel or not at all, and canceled keys | 1w, 1a | With 1e |
| 1e | The target on the screen: the send plan, the owners, the PTT row, the wait for the picture and the chosen channel. **It turns the switch on** | All | 850 to 1,700 with 1d |

**Why 1w is on its own.** Three review rounds in a row found gaps in this one subject. The rule is short, but whether
it holds depends on storage and keying code. So it is built and reviewed against the code first, and everything after it
relies on one tested check. 1a, 1b, 1c, 1d and 1e run its tests again, each the part that it can change.

**The inventory comes first** (decided by Dave, 2026-12-24, decision 19). The rule of section 5.2 stays as it is, but
this document no longer claims to know every place where it counts. The first work of stage 1 is a list made from the
code, before any behavior changes: every place that queues work, saves, restores, times out, transmits or ends a
session. The inventory gets its own independent review against the code before 1w starts. **That review traces the call
paths**, because a search alone cannot prove that the list is complete. A search that anyone can run again, or a guard
in the build, then detects later changes. The switch stays off until every row has a test that passes. **If the
inventory finds more work than the estimate above, building stops and Dave gets the new size.** What each row has to say
is in [the file of stage 1](navigation-0.17/stages/stage-1.md#the-inventory-the-first-work).

**1w and 1a to 1d stay inactive.** The switch is off in every image, so the radio behaves as today, and only host tests
turn it on. 1e runs all their tests again. It cannot be cut further, because its parts depend on each other. So no build
checks the channel by the new rules while its screens do not show the target.

[The file of stage 1](navigation-0.17/stages/stage-1.md) says which rows and tests belong to which. The table above
counts all of them as stage 1, and what must come before stage 1 is the same for each.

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
| 1w and 1a to 1d of stage 1, without 1e | As today. Nothing of stage 1 is active |
| Stages 1 to 4, during a call | PTT goes to the target in use, and the call screen shows it as a plain line from stage 1. **Changed from today**, where it answers the caller |
| Stages 1 to 4, after a group call | The reply window is still on by default, as today. The PTT row shows the call's talkgroup while it lasts, with rule 3 at its start and end |
| Stages 1 to 4, after a private call | PTT goes to the target in use. **Changed from today**, where it answers the caller. *Call back* still answers the caller, as a deliberate key. There is no Reply key and no question yet |
| Stages 1 to 5, the lists | PTT on a row of today's talkgroup picker is for one call, as today. New: the bottom line shows the whole PTT row, with the timeslot by section 5.6 |
| Stages 1 to 4 | The VFO is still a stop among the zones, dual watch sides are A and B, and the Quick Menu has one page with *Copy to VFO* on tile 4 |
| Stage 5 | VFO A/B comes to hold Back in this stage. The zone stop goes, and tile 4 and page 2 come, in the same build, so that no build is without a way to the VFO. Holding SK2 stays Dual watch, and holding mic D stays Talk target. Hold P4 opens the Quick Menu |
| Before stage 6 | P1 and P2 keep their zone jobs |
| Stage 6 without stage 5 | The picker has no *Reply* row |
| Stage 7 | The holds change to Shortcuts. Without stage 6 or stage 3, *Talkgroups* and *Listen* do what section 6 says |
| Before stage 8 | Main menu 8 stays APRS heard |
| Quick Watch without #604's Stage 3 | A **marked slot** starts with its stored values, also when a call was heard there, and Reply says `Not in Quick Watch`, also with a chosen channel. *Talk here* is complete, with the heard values of its row and *Release hold* (section 5.8) |

**The names can ship alone at any time:** the words on the radio, in the editor and in the docs, and the new CSV
column names that the import accepts. They change no behavior and need no other stage.

**A check of the space comes before the first code.** It covers flash and RAM. When the first two stages of #604 are in
`releases/0.17`, build every image of appendix D, also the MD-UV380 10 W and MD-9600 images that are not measured yet.
Write the free flash into that table, and the free RAM and the stack check's result beside it. An image that is over its
flash limit at that point gets the first approved drop, then the second, and is measured again. Stage 1 starts only when
every image fits in both.

Each pull request of stage 1 is measured the same way, in a test build with the switch on, because the normal images do
not show its size until 1e. The same check comes before each later stage, and a stage is merged only when every image
still fits. A drop is made only when a measured build does not fit, never on an estimate. The two drops free flash and
are not meant for RAM. **No limit of flash, RAM or stack is raised without Dave.** #605 (Quick Watch rows) also changes
the space on the MD-UV380.

### 10.3 Host tests

The stage files have the cases (appendix C). The usual checks apply to each one: the new switch off alone and together
with the other new switches, the gallery, `uiFlowTest` flows for each new screen on each display size, and the AnyTone
gallery and image size unchanged except for the renamed text.

Stage 1 adds three things for the change of place (section 5.2):

- **One group of tests for work that was started for a place that is gone:** T1 to T23. They are in
  [stage-1.md](navigation-0.17/stages/stage-1.md#work-for-a-place-that-is-gone-the-set-of-cases), except T17 and T18,
  which need the question of a private reply and are in [stage-5.md](navigation-0.17/stages/stage-5.md). T21 is the
  SO-50 arm, T22 a contact that changes, T22a to T22w a codeplug write, from before its first byte to a reload that
  fails or never comes, and T23 a DMR message. Each one runs in both orders, the change first and the other work first.
  The tests need hooks that hold a writer after its check, just before its first byte and between two parts of a write,
  one that holds the reload, and one just before the carrier comes on. These tests find a wrong order of steps. They
  cannot find a fault between two instructions of two tasks, so the review reads that code for it.
- **A test reads the source** and fails when code outside the one function moves the radio to another place, or when a
  scan is told to stay on its channel by a caller that is not allowed. The old calls are allowed only inside the part
  for the switch off.
- **A build test has the switch off:** it builds the AnyTone images and one other board like that, and runs today's
  tests. They must pass without a change, also the one in which a refused request ends the scan. It also runs some of
  today's commands and screens: dual watch from a scan, tracking from a scan, holding OK and then turning the knob, and
  the debug link commands in a row.

### 10.4 Shortest bench check

Into a dummy load, with a second radio. About five minutes for each stage.

| Stage | Check |
|---|---|
| 1 | The channel is on TG 3100. Open the monitor. The second radio calls TG 91. During the call, first read `PTT TG 3100 TS1 CC1` on the call screen, then press PTT: it goes to 3100. After a call that ended by itself, wait a second and press PTT: it goes to 91, as the PTT row shows. In Last heard, press OK on a private call, then PTT on Home: it goes to the channel's talkgroup. Satellite: one tracked uplink with its tone, one SO-50 arm burst, and a listen-only pass, where PTT is refused. Hotspot, where built: one call from the host in each timeslot. Then dual watch with one side receive-only: press PTT on each side while the other is heard. Scan: press PTT at the moment the scan moves on, 10 times. While a VFO scan runs, press VFO/Channel and then go back to the VFO: it has the frequency from before the scan. Start the scan again and stop it with Scan: the frequency stays where it stopped. While a scan is held on a call, start dual watch: side 1 is the channel where the scan started. Change the power, hold OK and turn the knob at once. Two results are right. If the save was first, the old channel has the new power. If the knob was first, the screen says `Channel changed` and the old channel is as before. In both, the new channel keeps its own power. While a scan runs, add a contact: the scan goes on. Change the talkgroup of the contact that the channel uses: the screen shows the new talkgroup, and then PTT sends it. Set the other timeslot by hand and send a DMR message: the second radio gets it in that timeslot. Track SO-50, select another satellite and hold OK at once: no 74.4 Hz tone on the other satellite's uplink **The second radio never hears a transmission that the screen did not name** |
| 2 | Change power and talkgroup. See the dots. Change channel and come back: both are gone. Change again, hold OK, turn the radio off and on: both are there. Pick a talkgroup that has its own timeslot and see `→TS2` |
| 3 | Second radio on another talkgroup, then timeslot (through a repeater or hotspot), then color code. Open only the matching row each time: heard. Close it: not heard. **Do the color code check on one HR_C6000 and one HR_C7000 radio: five calls heard from the start, then five calls joined late, counted apart** |
| 4 | The same three calls. Only the item that differs is inverse. Look at the MD-9600 in daylight |
| 5 | Receive a call on another talkgroup. Press PTT: it goes to the channel's. Press SK2, then PTT: it goes to the heard one. Wait two minutes and try again. Change channel and back: the channel's. Repeat once each in P25, NXDN, YSF and M17. MD-9600: the same with mic D. DB25-D PRO: the same with hold 0, and then each of P4 to P7, press and hold, on Home and in a menu. Hold P7 on a scan stopped on a call, and press PTT at once: refused, then one second later it goes to the channel on the screen. A private call: PTT is refused until OK. Then hold PTT on a DMR channel and press the Reply key: nothing changes. **VFO:** set two frequencies. Hold Back three times: VFO A, VFO B, the channel. PTT in each: the second radio hears it only on the frequency on the screen. In dual watch, hold Back and press VFO/MEM on each side. Step through all zones: the VFO is not there. Go to the VFO and back with Tools > VFO/MEM. **Quick Menu:** ask someone else to press `* 5`, then `* * 5`, on an FM repeater: Talkaround, then Reverse. PTT after each |
| 6 | Step through a list and around. Type a number. Transmit on each |
| 7 | Hold the Shortcuts key, release, press 1, 20 times. The scan starts each time, and never a reply. **Watch the second radio: nothing is transmitted.** MD-9600: with one hand. Then press a number with D still held, and write down what the radio reads. DB25-D PRO: pull the programming cable in and out while P4 is held |
| 8 | Find Zones, Mic gain and Satellite without help |

### 10.5 Upgrade, downgrade and files

| Item | Upgrade | Older firmware afterwards | Old editor, CSV, qdmr |
|---|---|---|---|
| Automatic reply | "From the codeplug" is also the value of a radio that was never changed (`core/settings/settings.c:123`), and the two cannot be told apart. Both become **Off**, on radios with a Reply key. A time of 0 to 30 s that the user set stays, but a private call still asks. The release notes say so | Reads its own value, which was not rewritten. It behaves as before | Not in files |
| Listen defaults | A new byte has the three rows, and the number of the save that it belongs to. When that is not the newest save, the byte is not used, and *Monitor by default* decides: On is all open, Off is all Match | Sees only *Monitor by default*: On when all three rows are open, else Off. **Any setting that is saved there makes the new byte invalid.** See below | Not in files |
| Shortcuts | No record: the defaults | Keeps the record and does not use it (`core/codeplug/codeplug_kv.c:265`) | An old editor that reads, edits and writes the radio keeps the record (`site/static/js/codeplug/channelmodes.js:319`). Writing an **older backup file** is something else: it replaces the whole codeplug, with the shortcuts it had then. CSV and qdmr have no shortcuts. An import leaves those of the open codeplug and creates none |
| Talkgroup Lists | Names only | No change | The export keeps the old CSV column names. A file with the new ones is read by the new editor only |
| Default keys | New defaults for keys that were never assigned | The old defaults come back | No change |
| VFO A and B, VFO/MEM, Quick Menu pages | Nothing that is stored changes. The first VFO is A and the second is B. After power-on the radio is in the one it was in | Reads both VFOs and the one in use, and shows both as `VFO`. The codes of the two key functions are the same (16 and 17), so an assigned key still works, under its old name | No change. CPS writes VFO A only, as today |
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
the same setting, for a rare case. **Dave accepted this on 2026-12-23** (decision 11). The release notes state the
limit.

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
| DMR messages with dual watch, a scan and Quick Watch, and the table of the other DMR data (section 5.6) | Read in the code of #603 at `aff8cdbc5`. Not tried on a radio, and #603 is still in review |
| Texts at the longest translation | Not checked. English is the only language in Crucible's releases |

Open pull requests that touch the same places: #604, #591 (dual watch saves), #590 (FM Quick Monitor), #588 (Quick Menu
Tone), #602 (PTT), #603 (DMR data when the target changes, and while dual watch, a scan or Quick Watch runs), #605
(Quick Watch rows). Section 10.2 says which stage needs which.

## 12. Decisions

**Dave approved the design on 2026-12-23**, with the words "Approve and build". Building starts with stage 1, when the
first two stages of Last heard are in `releases/0.17`. Numbers 1 to 17 are of the same day, 18 and 19 of 2026-12-24:

| No. | Subject | Decision |
|---|---|---|
| 1 | Automatic reply | Off by default, from stage 5, on every radio with a Reply key. The AnyTone radios have none and keep today's default. A time that a user set stays. With it off, PTT does not answer the last call by itself. Users can turn it on in Settings, for group calls. This setting does not change Reply: a reply to a private call always asks for OK first. *Call back* is not part of this: it still takes a private caller without a question, as today |
| 2 | Keys, handhelds | SK2: press for Reply to last, hold for Shortcuts. A/B moves to holding Back on Home |
| 2 | Keys, MD-9600 | Mic D: press for Reply to last, hold for the shortcut list, which stays open after release, then a number on the microphone. Orange stays Power, mic C stays Monitor, and Talk target stays on P4 |
| 3 | Main menu | Zones and Channels move to 1 and 2. Contacts and Messages become 4 and 5. A line in the release notes says so |
| 4 | P1 and P2 | They step talkgroups. Holding them steps zones |
| 5 | Which calls Reply uses | Only calls that were heard, not calls that the radio decoded silently. Section 5.6 says which of their values can be used on the channel |
| 6 | Space on the DM-1701 and MD-UV380 | The GPS sky plot goes first, then Signaling tones if needed, only in an image that does not fit. The switches are `CONFIG_GPS_SKY` and `CONFIG_SIG_TONES`. The FM tones, CTCSS transmit and the Satellite tracking plot stay |
| 7 | P25 and NXDN channels with a list | They play every group in the list. The release notes say so |
| 8 | DB25-D PRO microphone, for everyone | P4 press Quick Menu. P5 press and hold for the user to assign. P6 OK, press and hold. P7 press Back. Accepted with the holds: P4 opens the shortcut list, P7 skips when a zone or VFO scan is stopped on a call, says `Nothing to skip` while it searches, and goes Home when no scan runs and in Quick Watch |
| 9 | PTT on a selected Talkgroup List row | It keeps that talkgroup until you leave the channel, the same as OK |
| 10 | *Talk here* in Quick Watch | PTT uses the chosen channel, also when it is in no slot. This ends when you move the marker, select *Release hold* or *Clear slot*, use *Talk here* on another row or leave Quick Watch, and when no slot is filled any more. Section 5.8 has the whole rule |
| 11 | Going back to an older firmware | A mix of the three Listen defaults may be lost, but only when a setting is saved there. After that all three are on Match, or all open if the old monitor setting was turned on there. PTT is not affected (section 10.5) |
| 12 | The detailed PTT tables | They move to the build stages, one file for each. The core of the design stays here |
| 13 | *Copy to VFO* on a listen-only satellite | The error of today, a VFO that can transmit on the downlink, gets no separate fix in 0.16. Stage 1 fixes it in 0.17 with the receive-only copy (section 5.2), and has a test for it |
| 14 | *Copy to VFO* while dual watch waits for Satellite, and its other side is a VFO | "Yes, use the free VFO". The same rule as in running dual watch: the selected side gets the VFO that the other side is not on. The other side keeps its VFO, its frequency and its record (sections 5.1 and 5.2) |
| 15 | VFO A and VFO B | "i wonder if we should have a VFO A and VFO B like most radios ? right now its a pseudo zone", then "Yes, as suggested". Named VFO A and VFO B, and out of the zones. Hold Back on Home: channel, VFO A, VFO B, and back to the channel. A separate key can still be assigned. Dual watch keeps hold Back for its other side, and its sides are 1 and 2. The AT-D578UV keeps its keys and stays exactly as today (decision 17). TONE does this on the DB25-D PRO. In stage 5. The key's job is named *VFO A/B* in Settings and in the editor, because "A/B" alone no longer means the sides of dual watch. That name is Crucci's choice, told to Dave. Then: "we'll need a way to switch between VFO mode and MEM mode", as a key that can be assigned, in dual watch, and on the Quick Menu. That is VFO/MEM, and tile 4 goes both ways (section 3.5) |
| 16 | Quick Menu pages | "i think i like that * to toggle page and back to exit out.. allows people to use numbers to access things * * 5 easy to tell someone (random example)". Two pages with fixed numbers (section 2.2). Page 2: 1 Mode, 2 Copy to VFO, 3 TX freq, 4 Talkaround, 5 Repeater reverse, 6 Scan, 7 Quick Watch, 8 Satellite, 9 Brightness (item 187). Mic gain is left out: "not sure i want mic gain as AGC is usually default and doesn't need manual adjustment". On the DB25-D PRO, the numbers of page 2 act at once, because nobody reaches page 2 by letting go of P4 too early. This, and that Brightness also stays on page 1, are Crucci's choices, told to Dave |
| 17 | The AT-D578UV | It stays as it is today: no VFO A and B, no two Quick Menu pages, and all new switches of 0.17 off, also the one of stage 1. Its P4 and the A/B key of its microphone keep what they do today. Only the new name *Talkgroup List* appears there |
| 18 | DMR messages and other DMR data | A DMR message uses the timeslot that was set by hand, the same as voice, until the channel is left. The color code comes from the same place, as PR #603 does. The destination of a message is always its own. Then, for position, registration, IP and APRS over DMR: "Yes, same as messages". Then, in PR #603: a text, a call alert or a radio check keeps the radio on the channel that is selected for PTT until it is delivered or times out, and after that dual watch or the scan goes on. The rule for PTT also says where a message that is sent by hand goes in every other state, and when it is refused. Section 5.6 has the rule |
| 19 | Where the rule of section 5.2 counts | The rule stays. The three cases of review round 16 are fixed in the design. The complete list of places is no longer the job of this document: it is made from the code, as the first work of stage 1, with its own review. If it finds more work than the estimate, building stops and Dave gets the new size (section 10.2) |

Repeater reverse on P6 and Talkaround on P7 are the assignments on Dave's own DB25-D PRO, not a decision for everyone.
The second revision had this wrong.

Stage 1 turns on as a whole. After the inventory, its code is reviewed as six pull requests, and the last one turns the
switch on (section 10.2). **No question for Dave is open** in this design. Section 5.6 builds on PR #603, which is still
in review. One point about DMR data is open in #603 and not solved here: the DMR data that the radio sends by itself can
go out on a channel that is only listened to.

**The plan for the flash.** By the worst estimate, and with both approved drops, seven images do not fit after all eight
stages. With VFO A and B, the Quick Menu's pages and the one step of section 5.2, they include the default and the bench
diagnostics image of the DM-1701. After stage 5, five are over: the maximal and the DMR IP image of the DM-1701, the two
MD-UV380 images, by 1,212 and 1,216 bytes, and the default MD-9600 image, by 48 bytes. The default MD-UV380 and MD-9600
images are ones that users install. Before review rounds 16 to 18 the MD-UV380 one still fitted after stage 5, with 188
bytes left. The MD-9600 already has both approved drops off. Appendix D has each number. A measured build decides before
each stage, for flash and for RAM. Any further drop is Dave's decision, and none is proposed. No limit is raised without
Dave. Dave is being told these numbers.

## Appendix A. Changes of owner

"Own" is the channel's own talkgroup, timeslot and code. Where a row names no channel, it is about the channel in use
(section 5.1), so in Quick Watch about the chosen channel if there is one. Power, squelch and the *Listen* rows go back
to the channel's values in the rows that change the channel in use or select it again (A1, A2, A18, A27a to A27c, A30,
A32, A33, A33a, A36, A37 on another channel, A39 to A42, A46 to A46c, A47, A47a, A49 and A51a without dual watch, A52,
A54 and A58, in dual watch only on the side that changes, but in A54 on both) and with Back on Home (A3). A row that
only replaces the target does not change them.

"From" is the first stage in which the row is true, and the stage that tests it first. #604's Stages 1 and 2 are there
before stage 1. Its Stage 3 can come before or after, so a row that needs two stages starts with the later one. **Until
stage 2, Home has no dots.** Where the last column says "dot", the tests of stage 1 check the PTT row, and from stage 2
they check the dot too. The list of rows was made from the requests that the radio core accepts (`radio_req_type_t`,
`core/radio/radio_sm.h:213`) and from what it changes by itself.

The 77 rows are in the stage files. Each row is in one file, with its number from here:

| File | Rows | Which |
|---|---|---|
| [Stage 1](navigation-0.17/stages/stage-1.md) | 66 | A1 to A7, A8b to A18, A22 to A33b, A36 to A39a, A41, A42, A44, A46b to A58 |
| [Stage 5](navigation-0.17/stages/stage-5.md) | 5 | A19 to A21, A34, A35. Also its part of A11 |
| [Stage 6](navigation-0.17/stages/stage-6.md) | 1 | A8a |
| [#604's Stage 3](navigation-0.17/stages/604-stage-3.md) | 3 | A40, A43, A46a. Also its part of A11 |
| [Stage 5 with #604's Stage 3](navigation-0.17/stages/stage-5-and-604-stage-3.md) | 2 | A45, A46. Also its part of A46a |

Monitor, squelch, volume, power, beeps, the microphone test and the *Listen* rows change no target and no owner.

## Appendix B. What the operator's PTT does in every state

Rules 1 to 7 apply to each row, and every heard value goes through the function of section 5.6. "The channel" is the
channel in use, and which one that is stands only in the table of section 5.1. "The target in use" is the plan on the
screen: Own when nothing was changed. A refusal always has a message (`tx_check()`, `core/radio/radio_sm.c:2741`).
"From" is the first stage in which the row is true. Before it, the state does not exist or is as today, with rule 1.

The stage files have 66 rows. One state, a timeslot or code that was set by hand, has a row in three of them: in stage
1, and for the owners Reply and Slot in the files where these start.

| File | Rows | What they are about |
|---|---|---|
| [Stage 1](navigation-0.17/stages/stage-1.md) | 53 | Home, calls, lists, Last heard, menus, Quick Watch, dual watch, scan, SFR, Satellite, refusals, and the states that stay as today |
| [Stage 2](navigation-0.17/stages/stage-2.md) | 1 | An open question about saving |
| [Stage 5](navigation-0.17/stages/stage-5.md) | 4 | Automatic reply off, a reply that is set, its question, and a value set by hand after Reply |
| [Stage 6](navigation-0.17/stages/stage-6.md) | 3 | The Talkgroup List |
| [Stage 7](navigation-0.17/stages/stage-7.md) | 1 | The shortcut list |
| [#604's Stage 3](navigation-0.17/stages/604-stage-3.md) | 2 | A marker that was moved by hand, and a value set by hand after Slot |
| [Stage 5 with #604's Stage 3](navigation-0.17/stages/stage-5-and-604-stage-3.md) | 2 | A reply in Quick Watch, with and without a chosen channel |

## Appendix C. Host tests for each stage

"Asserts the plan" means: the transmit hook of #604 checks channel, frequency, target, type, timeslot and code, or that
nothing was sent. Each row of appendices A, B and E has at least one test.

**When a row is tested.** For the first time in the stage of its "From" column, and in every stage after that. A row
that ends with a later stage ("1 to 5") is tested until then. A row that needs #604's Stage 3 is tested by the pull
request that comes last. In appendix E, the operator's sources are tested with appendix B, one press that is sent and
one that is refused for each source, and all others in "1, not the operator". Both are stage 1.

The twelve sets of cases and the tests of each stage are in the stage files. A later stage adds its part to a set of
stage 1 and names that set:

| File | Sets of cases | Test rows |
|---|---|---|
| [Stage 1](navigation-0.17/stages/stage-1.md) | Changing the place. Work for a place that is gone (T1 to T16, T19 to T23, with T22a to T22w). *Copy to VFO*. Heard DMR calls. Chosen DMR targets. Automatic keeps the channel's own timeslot. A value set by hand. *Talk here*. The channel in use. A scan that is held. Satellite and the VFO. PTT in a menu | 1. 1, not the operator. 1, keys. 1, owners |
| [Stage 2](navigation-0.17/stages/stage-2.md) | *Work for a place that is gone*: T2 to T5 and T7 again, with a target in the save | 2 |
| [Stage 3](navigation-0.17/stages/stage-3.md) | None | 3 |
| [Stage 4](navigation-0.17/stages/stage-4.md) | One more case of *the channel in use* | 4 |
| [Stage 5](navigation-0.17/stages/stage-5.md) | One more place, case or old plan for *heard DMR calls*, *the channel in use* and *a value set by hand*. *Copy to VFO* again, from its new tile. The new ways for *changing the place*. *Work for a place that is gone*: T4 with the private question, T17 and T18 | 5. 5, DB25-D PRO. 5, VFO A and B. 5, Quick Menu |
| [Stage 6](navigation-0.17/stages/stage-6.md) | One more place for *heard DMR calls*, and one more way for *chosen DMR targets* | 6 |
| [Stage 7](navigation-0.17/stages/stage-7.md) | *PTT in a menu*, with the shortcut list | 7 |
| [Stage 8](navigation-0.17/stages/stage-8.md) | None | 8 |
| [#604's Stage 3](navigation-0.17/stages/604-stage-3.md) | One more place for *heard DMR calls*, and one more old plan for *a value set by hand* | The Quick Watch part of 5, for the marked slot |
| [Stage 5 with #604's Stage 3](navigation-0.17/stages/stage-5-and-604-stage-3.md) | Reply in Quick Watch with a chosen channel. One more place for *heard DMR calls* | The Quick Watch part of 5, for a reply |

## Appendix D. Flash for each image

Bytes. "Free today" is measured in #604. **All other figures are estimates**: 3,300 to 7,500 for Last heard and 8,375 to
16,800 for this work. A negative number does not fit. The columns are sums, and dropping several features together can
save less than the sum.

| Image | Free today | #604's own drops (crash log screen, task stacks) | Left at the best, with no 0.17 drop | Left at the best, with `CONFIG_GPS_SKY` off | Left at the worst, with `CONFIG_GPS_SKY` and `CONFIG_SIG_TONES` off |
|---|---|---|---|---|---|
| DM-1701 default | 3,904 | 4,600 | **-3,171** | 3,605 | **-4,364** |
| DM-1701 maximal | 104 | 4,600 | **-6,971** | **-195** | **-8,164** |
| DM-1701 DMR IP extra | 664 | 4,600 | **-6,411** | 365 | **-7,604** |
| DM-1701 bench diagnostics | 3,620 | 4,600 | **-3,455** | 3,321 | **-4,648** |
| MD-UV380 default | 2,236 | 4,592 | **-4,847** | 1,945 | **-6,012** |
| MD-UV380 maximal | 2,232 | 4,592 | **-4,851** | 1,941 | **-6,016** |
| MD-UV380 10 W | Not measured | | | | |
| MD-9600 default | 19,452 | None needed | 7,777 | Off already | **-4,848** |
| MD-9600 maximal | 25,336 | None needed | 13,661 | Off already | 1,036 |
| MD-9600 extras | Not measured | | | | |
| DM-32UV default, maximal | 66,904, 46,784 | None | 55,229, 35,109 | None needed | 42,604, 22,484 |
| DM-36 default, maximal | 78,480, 58,920 | None | 66,805, 47,245 | None needed | 54,180, 34,620 |
| DB25-D PRO default, maximal | 105,356, 76,912 | None | 93,681, 65,237 | None needed | 81,056, 52,612 |
| All hotspot images | 176,068 or more | None | 164,393 or more | None needed | 151,768 or more |
| AnyTone | Not measured | | Only the renamed text | | |

**After stage 1 alone.** Stage 1 is now 2,075 to 4,600. The PTT line on the call screen moved there from stage 4, which
is now 450 to 900. The one step for every change of place is new there, with the saves, the satellite check and
everything else that follows it. What was added to stage 5 later does not change this table. Free after Last heard,
#604's own drops and stage 1:

| Image | At the best | At the worst | At the worst, with `CONFIG_GPS_SKY` off |
|---|---|---|---|
| DM-1701 default | 3,129 | **-3,596** | 3,180 |
| DM-1701 maximal | **-671** | **-7,396** | **-620** |
| DM-1701 DMR IP extra | **-111** | **-6,836** | **-60** |
| DM-1701 bench diagnostics | 2,845 | **-3,880** | 2,896 |
| MD-UV380 default | 1,453 | **-5,272** | 1,520 |
| MD-UV380 maximal | 1,449 | **-5,276** | 1,516 |
| MD-9600 default, maximal | 14,077, 19,961 | 7,352, 13,236 | Off already |

**This is an estimate, not a result.** By it, stage 1 fits in every image whose free space was measured, with the first
drop at most, except two images of the DM-1701. The maximal one needs the first drop also at the best estimate, by 671
bytes. At the worst it is 620 bytes over with the first drop, so it needs the second too, and then has 4,036 left. The
DMR IP image needs the first drop also at the best estimate, by 111 bytes. **At the worst it is now 60 bytes over with
the first drop**, so it needs the second too, and then has 4,596 left. Before the rule for a message sent by hand
(section 5.6) was in the estimate, it had 190 left with the first drop alone. All of this counts only if #604 really
saves what the first table lists for its own drops, in each image. Without those 4,600 bytes the DM-1701 maximal would
be 5,220 bytes over at the worst with `CONFIG_GPS_SKY` off, and 564 bytes over with both drops. The two checks of
section 10.2 decide with measured builds, before stage 1 and before each stage is merged. This table allows no drop.

**After stage 5**, at the worst estimate and with both approved drops:

| Image | Left |
|---|---|
| DM-1701 default | 436 |
| DM-1701 maximal | **-3,364** |
| DM-1701 DMR IP extra | **-2,804** |
| DM-1701 bench diagnostics | 152 |
| MD-UV380 default, maximal | **-1,212**, **-1,216** |
| MD-9600 default | **-48** |

- #604's drops were approved for #604, only in images where it needs them. If #604 fits without them, they are **not** a
  saving that this work can take. Using them here would be a new question for Dave.
- `CONFIG_FM_TX_TONES`, CTCSS transmit and the Satellite tracking plot are in every image, and are not in these sums as
  a saving.
- **Both MD-UV380 images are over after stage 5** at the worst estimate, by 1,212 and 1,216 bytes, the default one
  included. Before review rounds 16 to 18 they had 188 and 184 bytes left. Stage 1's parts for these rounds, 450 to
  1,150 bytes together, and the 75 to 250 bytes for a message sent by hand are the reason.
- **The default MD-9600 image is 48 bytes over after stage 5** at the worst estimate. Before the rule for a message sent
  by hand it had 202 bytes left. Both approved drops are already off there, so a measured build that shows the same
  needs a decision by Dave.
- RAM is not in these tables. Its estimate is 500 to 950 bytes for all stages (section 10.1), and the first measured
  build writes the free RAM of each image beside the flash.
- "Not measured" is measured before stage 1 (section 10.2). No drop is planned for these images until then.
- A drop in a maximal image also needs a line in that board's `MAXIMAL_SKIP` (`boards/dm1701/config.mk:35`,
  `boards/mduv380/config.mk:36`).
- In the worst case, seven images do not fit: all four of the DM-1701, MD-UV380 default and maximal, and the MD-9600
  default. Before VFO A and B and the second Quick Menu page it was five, without the DM-1701 default and bench
  diagnostics. The three default images are for users. The others are for the bench and CI. In the best case, all fit
  with `CONFIG_GPS_SKY` off, except the DM-1701 maximal: it is 195 bytes over, and with the second drop it has 4,461
  left.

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
| 4282 | DMR data | Its own, in the timeslot and with the color code in use |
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

All of these also follow the six rules of section 5.2 from the start of a codeplug write to the end of its reload. The
check is made at the press and again just before the carrier comes on, inside `key_tx()`.

| Source | Where |
|---|---|
| The PTT key on the radio or a microphone, Bluetooth | `core/input/input_forward.c:12`, `ptt_request()` at `core/radio/radio_sm.c:12739` |
| The PTT key while a calibration or bench screen asks for it | `core/input/input_task.c:200`. The PA level guide's carrier needs PTT on exactly its own frequency (`radio_sm.c:2690`), as today. Section 10.2 says what shows it |
| A computer: rigctl | `core/net/rigctld.c:178` |
| A computer: host audio | `core/usbaudio/usrp_net.c:77` |
| A computer: PTT on the debug link | `core/debuglink/debuglink.c:863` |
| VOX (FM) | `vox_poll()`, `radio_sm.c:15247`. Today it does not pass the checks of `ptt_request()` |
| The 1750 Hz key and the channel's own burst (FM) | `tone_burst()`, `channel_burst()`, `radio_sm.c:12488`, `:12541` |
| Tones before the voice (FM) | `fm_prekey_poll()`, `radio_sm.c:9386`. It starts later, with the plan of its PTT press, or it is canceled |
| A digital start that waits for the permit tone (P25, NXDN, YSF, M17) | `air_hold()`, `radio_sm.c:9740`, then `air_tick()`, `:10204`. Today it reads the channel's frequency again at that time. It starts with the plan of its PTT press, or it is canceled |
| A DMR start that waits for the permit tone | `dmr_call.c:1982`, `:2208`. The same |
| PTT again during the tones or the tail at the end, and PTT during VOX or a burst | The start of `ptt_down()`, `radio_sm.c:10258`, and `ptt_request()`. The same transmission goes on, with its plan |
| PTT again while a digital transmission ends | `air_tick()`, `radio_sm.c:10158`. A new transmission, with a new plan and all checks |

**All others: their own destination, as today**

From the start of a codeplug write to the end of its reload, all of these follow the six rules of section 5.2 too, each
one for the values that it takes from the codeplug. "The write check" below is the check against stored data that is
complete and readable, just before the carrier comes on. If it fails, this start is canceled, and what is on the air
goes to its end. No line is exempt as a whole: the last column names the values that count. The table of every source is
in [stage 1](navigation-0.17/stages/stage-1.md#the-codeplug-write-1w).

| Source | Destination | Where | What this design changes |
|---|---|---|---|
| Hotspot, a burst from the host | The hotspot's transmit frequency, the host's destination and timeslot | `hotspot_arm()`, `radio_sm.c:10675` | Nothing. Frequency and destination belong to the host's session, not to the codeplug. The write check counts for any value that a host leaves to the codeplug |
| SFR repeater, the repeat and the idle beacon | The channel's frequency, the outbound slot and code | `sfr_rpt_begin()`, `radio_sm.c:3523` | The write check, on the repeater's channel |
| CW identification of the hotspot and the repeater | Their frequency | `cw_begin()`, `radio_sm.c:10760` | The repeater's: the write check. The hotspot's belongs to the host's session, as in the first row |
| Satellite, the SO-50 arm burst | The uplink of the satellite that was on the screen when OK was held, 74.4 Hz, 2 s | `satellite_arm()`, `radio_sm.c:10480` | It carries its tracking session, which is checked again just before keying, with the need for an arm. Its timer ends only that arm (section 5.1). Once accepted it starts at once, as today. It cannot be a shortcut |
| DMR data: messages, acknowledgments, position, registration, IP, APRS over DMR | **Its own destination**, never the operator's target. The effective DMR transmit frequency that the radio is tuned to, and **the timeslot and color code in use**, also when set by hand (section 5.6, decision 18) | `data_send()`, `radio_sm.c:4276` | Beyond #603 the write check, on the four values below, the own ID and the permission to transmit. A text, a call alert or a radio check also goes where PTT would go, or is refused as PTT is. With #603: a change of the effective transmit frequency, mode, timeslot or color code in use ends a waiting one. The same values again change nothing. A text, a call alert or a radio check keeps a scan, dual watch and Quick Watch on the channel where PTT talks until it is delivered or has failed. The other data does not, so it can go out on a channel that is only listened to (the table in section 5.6, open in #603). A Tier III grant is exempt |
| Roaming probe | The site that is tested | `roam_probe()`, `radio_sm.c:8359` | The write check, on the channel of the site that is tested |
| APRS on FM | Its own frequency, then back | `aprs_rf_service()`, `radio_sm.c:8677` | The write check, on the APRS values that the waiting job has copied: frequency, tone, path, own callsign and the permission. A change of the voice channel alone does not stop it |
| WIRES-X command | The channel's own DG-ID | `ysf_wx_request()`, `radio_sm.c:13887` | Refused while a row is highlighted (#604). The write check |
| Bench signals (a build option) | The channel's frequency at the lowest power | `bench_key()`, `radio_sm.c:11031` | The write check at each new burst, on the channel's frequency and its permission to transmit |
| Emergency and trunking (off in Crucible releases) | Their own | `radio_sm.c:4676`, `:4993`, `:5866`, `:6027`, `:10105`, and trunked voice through `air_key()` from `:10130` | The write check, on what allows the new start: the emergency settings, or the control channel and the system. The channel that a grant names comes from the system, and moving there is not a codeplug change |

**These never transmit:** the microphone test, the P25 test loop, Tone search, Mode search, a DTMF key without PTT, a
voice prompt, a satellite pass scan, Reply to last, the Talkgroup List and every shortcut.
