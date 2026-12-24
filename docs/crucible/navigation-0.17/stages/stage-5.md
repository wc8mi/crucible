<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 5: Reply to last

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

| Stage | Tests (in `tests/host`) |
|---|---|
| 5 | The rows of appendices A and B that start with 5. One call from Contacts with automatic reply Off: 10 s, then the channel's own. Section 5.5's table in every shipped digital mode, asserts the plan. Section 5.6's table: each edge value (0, 1, 65519, 65520, 65535, DG-ID 0, 99 and 127, reserved M17 addresses, a P25 unit above 65535) and each separate-code row. The same caller and talkgroup played on A, then decoded silently on B or on another code: Reply on A is unchanged. More calls than #604's store holds. A code that becomes known late. A call decoded with the speaker closed is not kept. The newest call cannot be answered and an older one can: refused while it is on the screen, then the older one with its age. SFR user and extended range: both copies, all three settings of *SFR receive*, equal and different color codes. YSF: every row of the DG-ID table, with 12 and 34. A private call while the scan is held: a new call, the end of the hold time, a skip key, an edited channel, 10 s and Back, and PTT held all the time. All call as the newest, with an older group call. Every way to a private reply asks: the key, Quick Menu 5, the list. PTT held while OK is pressed. The setting's old values: group and private hang time, and 0, 10 and 30 s set by the user. No codeplug write |
| 5, DB25-D PRO | P4 to P7, press and hold, on Home, in a menu, in a question, in number and text entry, while scanning (searching and stopped), in dual watch and on the hotspot screen. P5 with nothing assigned, with press only, with hold only. P6 and P7 as Reverse and Talkaround: a way out of every screen. A codeplug that takes Back from every key. Hold P7: on a scan stopped on a call, while it searches, with no scan in a menu, in Quick Watch, when the scan moves on before the skip arrives, and when the skip cannot tune; then PTT within 1 s. Hold P4 released early, then a digit, then PTT: only a tile is selected. Hold `#` on each screen in section 3.4 reaches Context. DTMF A to D from the physical keys with every assignment |

## Notes from review

- Keep Reply and *Call back* apart in the tests. Reply asks before a private call, and *Call back* does not.
- Test a held key that overlaps PTT, and keys that the user assigned on the DB25-D PRO.
- Until stage 7, holding P4 opens the Quick Menu. Stage 7 changes that, so its regression tests need this case.
