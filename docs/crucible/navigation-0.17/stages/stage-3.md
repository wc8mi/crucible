<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 3: Listen

**This is a starting draft for stage 3's pull request.** It is reviewed there, with the code and the tests. If it
disagrees with [the design](../../navigation-0.17.md), the design wins. Section numbers and appendices are those of the
design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the rules for all of these files.

No row of appendix A or B starts here: the *Listen* rows change no target and no owner.

## Host tests (appendix C)

| Stage | Tests (in `tests/host`) |
|---|---|
| 3 | `dmrCallTest`: the 8 combinations of the three rows against calls that differ in each value, to your own ID and all call. `radioMonitorScenarioTest`: the Monitor key restores a mixed set. Monitor is on, by a press and by *Monitor (hold)*, and then the place changes: by the knob, by a scan that moves on, and by Auto. The new channel has its own rows, the release puts nothing back there, a press opens everything there, and the old channel has its own rows when you come back. `settingsTest`: the old byte, and up, down and up again for all 8 combinations, with the settings code of v0.16 in between. Each column of the table in section 10.5 is one case with its own expected result: nothing saved there, another setting saved, *Monitor by default* turned On, and turned Off. The byte of an older save that is still in flash is not used. P25, NXDN, M17 and YSF: each row alone. P25 with receive NAC 123 and transmit NAC 456: the repeater is heard. **In each case the plan is unchanged** |

## Notes from review

- Test all eight combinations of the three rows with the old firmware's settings code writing in between.
- The release notes say what a downgrade with a save does to a mix (section 10.5).
- Letting go of *Monitor (hold)* belongs to the press that started it, also when it is handled late. A new press on B
  works, and it changes nothing on A when you come back.
