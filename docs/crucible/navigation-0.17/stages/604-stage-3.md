<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# PR #604's Stage 3 with this design

**This is a starting draft for the pull request that comes last of stage 1 and #604's Stage 3.** It is reviewed there,
with the code and the tests. If it disagrees with [the design](../../navigation-0.17.md), the design wins. Section
numbers and appendices are those of the design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the
rules for all of these files.

These rows need stage 1 of this design and #604's Stage 3. #604's Stage 3 can come before or after stage 1, or after a
later stage.

## Changes of owner (appendix A)

**By the operator, on a channel**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A11, for Slot | #604 Stage 3 | Slot | Timeslot or code set by hand | Picked, by section 5.3: Own with only the new value | Dot on that value only |

**Scan and Quick Watch**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A40 | #604 Stage 3 | Quick Watch | The marker is moved by hand (#604 Stage 3), and the newest group call heard on that slot can be answered | Slot, with the values of section 5.6 | The marked slot's PTT row |
| A43 | #604 Stage 3 | Slot | 30 s without activity | Own of the marked slot. The marker stays | Rule 3 |
| A46a | #604 Stage 3. For Reply also 5 | Quick Watch, Slot or Reply | *Release hold*, with no chosen channel | Own of the marked slot | The marked slot's PTT row |

## What PTT does in every state (appendix B)

| State | From | PTT sends to |
|---|---|---|
| A timeslot or code was set by hand, after Slot | #604 Stage 3 | The plan of section 5.3, as the PTT row shows |
| Quick Watch with no chosen channel, marker moved by hand, and the newest group call heard on that slot can be answered | #604 Stage 3 | The marked slot's channel, with the values of section 5.6, for 30 s. Then, and after *Release hold*, its stored values. After another change on it: the target in use |

## Host tests (appendix C)

**Heard DMR calls.** The sets of values of [stage 1](stage-1.md) also go through this place:

| Place | Stage |
|---|---|
| Quick Watch, a slot marked by hand | #604 Stage 3 |

**A value set by hand.** The set of values of [stage 1](stage-1.md), with the old plan also from a marked slot.

| Stage | Tests (in `tests/host`) |
|---|---|
| #604 Stage 3 | The rows of appendices A and B in this file. Quick Watch with no chosen channel, TG 3100 TS1 stored and TG 91 TS2 heard: moved by hand, by Auto, after 30 s, and after *Release hold* |

## Notes from review

- Keep the cases of Slot, Reply and the chosen channel apart.
- A46a is in this file. Its part for Reply is in [the file for both](stage-5-and-604-stage-3.md).
- Check H11 and S14 of #604 with and without a chosen channel that is in no slot.
- Test both orders of merging with stage 1.
- T23 of stage 1 again with a marked slot that has a heard call: a DMR message uses the resolved timeslot and code of
  that call while the slot is in use, and the channel's own afterwards. The radio stays on that slot until the message
  is delivered or has failed.
