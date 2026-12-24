<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 4: Mismatch

**This is a starting draft for stage 4's pull request.** It is reviewed there, with the code and the tests. If it
disagrees with [the design](../../navigation-0.17.md), the design wins. Section numbers and appendices are those of the
design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the rules for all of these files.

No row of appendix A or B starts here: this stage changes only how a call is drawn.

## Host tests (appendix C)

**The channel in use.** The set of cases of [stage 1](stage-1.md), with one more:

| Then | Shown and sent |
|---|---|
| From stage 4: the call screen | TG 91 is inverted, and the PTT line names A |

| Stage | Tests (in `tests/host`) |
|---|---|
| 4 | For each mode: match, each item alone, all of them. Unknown timeslot and code, direct mode, separate codes. The pixels of each theme and of mono: the item's colors are exchanged, and only badges, selected rows and notices are also filled |

## Notes from review

- Keep the shared case of *the channel in use*.
- The plain PTT line comes from the send plan of stage 1, also while details of the heard call are inverted. Test it
  with a receive code that is not the transmit code.
