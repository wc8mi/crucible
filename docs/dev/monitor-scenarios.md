<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
# Digital monitor scenario simulation

Two host tests check that digital monitor (Settings > Talk > Monitor by default, the Monitor key) never hears less
than monitor off, for a DMR call already in progress (late entry). They came from a report that, with Monitor by
default On, a call in progress was not received and Monitor Off worked.

| Test | Layer | Run |
|---|---|---|
| `radioMonitorScenarioTest` | The radio core (`radio_sm`, scan, `dmr_call`) on `radioCoreTest`'s fake board, with P25 and NXDN built | `make -C tests/host radioMonitorScenarioTest && tests/host/radioMonitorScenarioTest` |
| `hrc6000MonitorLateEntryTest` | The real HR_C6000 slot engine (`drivers/modem/hrc_common/hrc6000_dmr.c`) fed chip reports | `make -C tests/host hrc6000MonitorLateEntryTest && tests/host/hrc6000MonitorLateEntryTest` |

`MON_DUMP=1` prints every scenario's result. A failure prints a `REPRO` line that names the scenario.

## What `radioMonitorScenarioTest` runs

| Axis | Values |
|---|---|
| Modem family | full filter (honors `set_cc_filter` and `rx_lock_slot`: HR_C6000, HR_C7000, STM32F4 radios' modem); cc-follow (an HR_C5000 kind that deframes one code and follows another after two bursts) |
| Topology | simplex (MS sync); repeater (BS sync, TX offset, slot lock) |
| Call | color code 2 or 5, timeslot 1 or 2, talkgroup 201 (target), 9 (listen list), 3100 (neither) |
| Entry | header heard; header missed with the embedded LC; header missed and no LC |
| Monitor | off; the key's latch set before the channel; by default (the UI latches 100 ms after the channel select, as `hear_all_tick` does) |
| Context | parked on the channel; zone scan over FM, P25, DMR and NXDN channels on one frequency |

It also runs a false call at noise (BS idle, color code 0, a header to a nonsense talkgroup) before the real call, and a
repeater busy on both slots (TS1 and TS2 in progress, either one older).

Checks: what plays with monitor off plays with monitor on; the plain cases play or not as the monitor rules say
(`docs/spec/dmr-voice.md`).

## What `hrc6000MonitorLateEntryTest` runs

| Check | Meaning |
|---|---|
| Monitor from the start | A late entry (A,B numbered; A with stale numbers; A with B missed), on the HR_C6000 and the HR_C5000 chip kinds, heard code equal to or different from the channel's. With the filter at any code the engine delivers at least the voice bursts it delivers with the channel's code |
| Latch mid-call | The saved Monitor setting is latched by the UI about 100 ms after the channel is selected, so the call layer reconfigures the modem (`configure`, `set_cc_filter(-1)`, `rx_lock_slot(0)`) with a call running. The latch is placed before each of the first 14 reports of a three-superframe call. The engine must deliver at least as many voice bursts from there as a fresh engine given the rest of the reports with Monitor already on, and the filter must end at any code |

Result on releases/0.16: both pass for every case. The driver does not lose a call to a latch applied mid-call, so the
report is not reproduced at this layer.

## Bench steps (not run: needs the radio)

For the report (on an HR_C6000 radio, saved Monitor On misses a call in progress, Off works). Record the build and the radio's debug link
view (`dmr.hear_all`, `dmr.hear_all_latch`, `dmr.cc`, `dmr.ts`) at each step.

1. Settings > Talk > Monitor by default Off. Select a DMR channel while another radio holds a call (4 s or longer). Note
   whether the call plays within one superframe (about 360 ms).
2. Monitor by default On. Repeat on the same channel and call. Note the delay to audio, or whether none comes.
3. Same as 2, but press the Monitor key before selecting the channel, so the latch is not the 100 ms one.
4. Same as 2 on the reporting radio and on a second HR_C6000 radio, both on 0.16, with the same call source.
5. Repeat 2 with the transmitter on a color code other than the channel's.

If 2 fails and 3 passes, the 100 ms latch timing is the cause: the code applying it is `hear_all_tick` in
`core/ui/ui_app.c`. If both fail, the modem or call layer on that radio is: capture the debug link around the channel
select. If neither fails on 0.16, the report is closed as not reproduced.

## What it does not model

- Radio RF and the receiver's real sync search: a burst reaches the stack when the script sends it. A call the chip
  never syncs to cannot be tested.
- Voice and audio: AMBE frames are silence; whether the speaker plays is the call state `RDMR_RX`.
- Other modem drivers' internals (HR_C7000, the STM32F4 modem): they appear only as the full filter family.
- YSF, M17 and D-STAR channels in the scan list. P25 and NXDN are there; the scan passes through them without a signal.
- The UI (`ui_app.c`): the latch timing is a scripted request, not the UI task.
- A call with no LC at all (voice sync only) never plays, with monitor off or on: nothing names its talkgroup.
