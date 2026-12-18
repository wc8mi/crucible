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

## What it does not model

- Radio RF and the receiver's real sync search: a burst reaches the stack when the script sends it. A call the chip
  never syncs to cannot be tested.
- Voice and audio: AMBE frames are silence; whether the speaker plays is the call state `RDMR_RX`.
- Other modem drivers' internals (HR_C7000, the STM32F4 modem): they appear only as the full filter family.
- YSF, M17 and D-STAR channels in the scan list. P25 and NXDN are there; the scan passes through them without a signal.
- The UI (`ui_app.c`): the latch timing is a scripted request, not the UI task.
- A call with no LC at all (voice sync only) never plays, with monitor off or on: nothing names its talkgroup.
