<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 2: Names and marks

**This is a starting draft for stage 2's pull request.** It is reviewed there, with the code and the tests. If it
disagrees with [the design](../../navigation-0.17.md), the design wins. Section numbers and appendices are those of the
design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the rules for all of these files.

No row of appendix A starts here. The dots in the last column of appendix A's rows are tested from this stage, in the
rows of [stage 1](stage-1.md) too.

## What PTT does in every state (appendix B)

| State | From | PTT sends to |
|---|---|---|
| A question about saving is open | 2 | Refused: `OK or Back first` |

## Host tests (appendix C)

**Work for a place that is gone.** Tests T2 to T5 and T7 of
[stage 1](stage-1.md#work-for-a-place-that-is-gone-the-set-of-cases) run again, now with a talkgroup in the save,
because from this stage holding OK saves a talkgroup too. The question about saving is one more point where a change is
let in: after it, OK on that question writes nothing.

| Stage | Tests (in `tests/host`) |
|---|---|
| 2 | The dots in appendix A, in the rows tested since stage 1. The codeplug image is the same before and after, until OK is held. Each row of the save table in section 5.2, then a restart, asserts the plan. Two contacts with one number and different timeslots. A save, then a channel change or PTT before it is written. The channel edited by a computer between the check and the write: nothing is written. A save that would give another timeslot than the one shown: nothing is written. Squelch is saved in the channel, and the radio's default does not change. Section 5.3's table. Editor tests: old codeplug, CSV with old and new headers in both tables, qdmr file, each byte for byte |

## Notes from review

- Keep the test with two contacts that have the same number, and the check just before the write.
- After a save and a restart, read back exactly the target and timeslot that were on the screen.
- While a question about saving is open, PTT does what rule 6 says. Test that here too.
- Run T2 to T5 and T7 in both orders at the real write to the codeplug. An answer to the question that comes too late
  never writes over a record that has been replaced.
- T22 of stage 1 again, with a talkgroup in the save: the contact is changed between holding OK and the write.
- T22k and T22r of stage 1 again with this save, because it writes a contact and a channel: a save that fails after the
  first of the two leaves the channel refused until its stored data is read again and is complete.
