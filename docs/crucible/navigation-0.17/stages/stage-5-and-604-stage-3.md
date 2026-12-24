<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 5 with PR #604's Stage 3

**This is a starting draft for the pull request that comes last of stage 5 and #604's Stage 3.** It is reviewed there,
with the code and the tests. If it disagrees with [the design](../../navigation-0.17.md), the design wins. Section
numbers and appendices are those of the design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the
rules for all of these files.

These rows need stage 5 of this design and #604's Stage 3. With no #604 Stage 3, Reply says `Not in Quick Watch`.

## Changes of owner (appendix A)

**Scan and Quick Watch**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A45 | 5 and #604 Stage 3 | Quick Watch | Reply (after #604's Stage 3) | Reply, with a call heard on the channel in use and on that channel: the chosen one if there is one, else the marked slot's. No such call: no change (section 5.5). Quick Watch is on Hold, so Auto does not move the marker | Dots, `Hold` |
| A46 | 5 and #604 Stage 3 | Quick Watch, Reply, with no chosen channel | The marker is moved by hand | As A40 or A41 | |
| A46a, for Reply | 5 and #604 Stage 3 | Quick Watch, Reply | *Release hold*, with no chosen channel | Own of the marked slot | The marked slot's PTT row |

## What PTT does in every state (appendix B)

| State | From | PTT sends to |
|---|---|---|
| Quick Watch, with a chosen channel, Reply set | 5 and #604 Stage 3 | The chosen channel, with the values of a call heard on it. With no such call: as before the key. Never a call of the marked slot, and never on its frequency |
| Quick Watch with no chosen channel, Reply set | 5 and #604 Stage 3 | The marked slot's channel, with the reply's values |

## Host tests (appendix C)

**Heard DMR calls.** The sets of values of [stage 1](stage-1.md) also go through this place:

| Place | Stage |
|---|---|
| Reply in Quick Watch, on the marked slot and on a chosen channel | 5 and #604 Stage 3 |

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

| Stage | Tests (in `tests/host`) |
|---|---|
| 5 and #604 Stage 3 | The rows of appendices A and B in this file. The table above for Reply with a chosen channel. Quick Watch with no chosen channel, TG 3100 TS1 stored and TG 91 TS2 heard: after Reply, and after *Release hold*. The marked slot shows a newer all call: Reply gives that reason, and after it has gone from the screen the older group call with its age |

## Notes from review

- Keep the cases of Slot, Reply and the chosen channel apart.
- The part of A46a for Reply is in this file. The rest is in [#604's Stage 3](604-stage-3.md).
- *Release hold* is tested here and in that file on purpose, with and without a reply.
- Check H11 and S14 of #604 with and without a chosen channel that is in no slot, in both orders of merging.
- T23 of stage 1 again with a reply in Quick Watch, with and without a chosen channel: a DMR message uses the resolved
  timeslot and code of the reply. With a chosen channel, #603 sends it on the marked slot. That is one of the known
  differences in the starting point of [stage 1](stage-1.md#starting-point-for-the-code), and needs an answer first.
