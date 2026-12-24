<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 7: Shortcuts

**This is a starting draft for stage 7's pull request.** It is reviewed there, with the code and the tests. If it
disagrees with [the design](../../navigation-0.17.md), the design wins. Section numbers and appendices are those of the
design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the rules for all of these files.

No row of appendix A starts here.

## What PTT does in every state (appendix B)

| State | From | PTT sends to |
|---|---|---|
| Shortcut list open | 7 | The list closes. Then the same as in a menu |

## Host tests (appendix C)

**PTT in a menu.** The set of cases of [stage 1](stage-1.md). The same cases with the shortcut list open, from stage 7.
There the first press also closes the list.

| Stage | Tests (in `tests/host`) |
|---|---|
| 7 | The row of appendix B that starts with 7. A short and a long number, two numbers, a number before the list opens, the key again closes it with no reply, the 5 s limit, PTT closes it, a microphone that reports one key, no keypad. `keyassignTest`: a user's own key is unchanged. **A test runs every assignable entry and asserts that nothing was transmitted or armed.** A missing record, an unknown code, and a write by an old editor. The editor keeps an unknown record byte for byte through read, edit and write, creates none from CSV or qdmr, and refuses a save when there is no room. *Talkgroups* and *Listen* in a build without stage 6 or 3 |

## Notes from review

- Use the cases of *PTT in a menu* from [stage 1](stage-1.md) for the shortcut list too, also with a number pressed
  early.
- When the list closes because of a press that is used up, the page under it only shows a plan that changed by itself.
  That press sends nothing.
- Holding P4 opened the Quick Menu since stage 5. Test that it now opens the shortcut list.
- VFO/MEM is one of the actions a shortcut number can have. Test it on a channel, in the VFO and in dual watch, with the
  results that [stage 5](stage-5.md) has for the key. It calls the same function as the key (section 5.2), so it needs
  no rule of its own. No number has it from the start.
