<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 8: Menus

**This is a starting draft for stage 8's pull request.** It is reviewed there, with the code and the tests. If it
disagrees with [the design](../../navigation-0.17.md), the design wins. Section numbers and appendices are those of the
design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the rules for all of these files.

No row of appendix A or B starts here: this stage only moves menu entries.

## Host tests (appendix C)

| Stage | Tests (in `tests/host`) |
|---|---|
| 8 | Each number on each screen opens the entry the table says. Every row of today's Talk & Listen is found once in the new pages. Settings search still finds each |

## Notes from review

- When entries move, PTT in a menu works as before. Run *PTT in a menu* of [stage 1](stage-1.md) again.
- The Settings search still finds every entry.
- The second Quick Menu page came in stage 5. This stage moves nothing on it. Test that each of its tiles still opens
  the same action as the entry in the new menus.
- *VFO/MEM* stays the last entry of Tools, also when other entries move, and Settings and the main menu can still be
  reached with the knob alone. Test that the knob gets to the VFO and back.
