<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 6: Talkgroup Lists

**This is a starting draft for stage 6's pull request.** It is reviewed there, with the code and the tests. If it
disagrees with [the design](../../navigation-0.17.md), the design wins. Section numbers and appendices are those of the
design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the rules for all of these files.

## Changes of owner (appendix A)

**By the operator, on a channel**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A8a | 6 | Any | PTT on a row of the Talkgroup List, or of the contact list opened from it, and the transmission starts | Picked, as A4 | The list closes. Dot |

## What PTT does in every state (appendix B)

| State | From | PTT sends to |
|---|---|---|
| Talkgroup List open, nothing moved | 6 | The target in use, also when it is not in the list. The bottom line shows it |
| Talkgroup List open, a talkgroup row selected | 6 | That row's talkgroup, timeslot and code, all three as the bottom line shows them. It then stays as after OK |
| Talkgroup List, on *Reply*, *Type a number...* or *Select contact...* | 6 | Refused: `OK first` |

## Host tests (appendix C)

**Heard DMR calls.** The sets of values of [stage 1](stage-1.md) also go through this place:

| Place | Stage |
|---|---|
| The picker's *Reply* row | 5 and 6 |

**Chosen DMR targets.** The set of values of [stage 1](stage-1.md), with one more way to choose them:

- **Stage 6:** the Talkgroup List, the step keys and a typed number.

| Stage | Tests (in `tests/host`) |
|---|---|
| 6 | The rows of appendices A and B that start with 6. The other lists still make one call. Section 7.4's table. Stepping both ways and around, with the same number twice. Typed limits per mode. PTT with digits typed and not confirmed, and on each row type. PTT on a selected row: a second PTT goes to the same talkgroup, another channel and back gives the channel's own. A refused PTT and then Back: the target from before, also a reply. A row with its own timeslot: the bottom line, the plan and the transmission are equal. A target that is not in the list. Another channel comes into use while the list or a typed number is open, and OK or a step key is already in the queue: nothing is set on the new channel (section 5.2). P25 and NXDN with 0, 1 and 32 groups, and with entries that cannot be sent |

## Notes from review

- Test two things apart: PTT on a row of an old list is for one call, and PTT on a row of the new list keeps the
  talkgroup.
- The timeslot of the contact is on the screen before PTT is pressed.
- A refused PTT does not replace the owner.
