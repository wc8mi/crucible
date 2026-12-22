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
| Latch mid-call | The saved Monitor setting reaches the radio about 100 ms after the channel is selected (the UI latches it in `hear_all_tick`; the time is approximate), with a call already running. The channel is the same, so `dmr_call_configure` takes its filter-change path and `modem_apply` skips `configure`: the modem gets `set_cc_filter(-1)` and `rx_lock_slot(0)` only, with no receiver restart. The test does the same. The latch is placed before each of the first 14 reports of a three-superframe call, for a simplex channel (no slot lock) and a repeater channel (locked to the channel's slot until the latch). The engine must deliver at least as many voice bursts from there as a fresh engine given the rest of the reports with Monitor already on, and the filter must end at any code |

Both tests drain the engine's event queue at every report and fail on any dropped event (`ev_overflow`), so a late run
and a fresh run are counted the same way.

Result on releases/0.16: both pass for every case. The driver does not lose a call to a latch applied mid-call, so the
report is not reproduced at this layer. This does not name a cause for the report.

## Bench steps (not run: needs the radio)

For the report: on one HR_C6000 radio, a saved Monitor On misses a call in progress and Off works. The reported build is
0.15.9; the candidate is 0.16. Run every step on the same radio with the same call source, once on each build, so the
two builds are compared and no other change enters. Record the build and the debug link view (`dmr.hear_all`,
`dmr.hear_all_latch`, `dmr.cc`, `dmr.ts`) at each step.

1. Settings > Talk > Monitor by default Off. Select a DMR channel while another radio holds a call (4 s or longer). Note
   whether the call plays within one superframe (about 360 ms).
2. Monitor by default On. Repeat on the same channel and call. Note the delay to audio, or whether none comes.
3. Monitor by default Off. Select the channel, then press the Monitor key on that channel (changing channel clears the
   latch) and check `dmr.hear_all_latch=1`. Only then start a fresh transmission from the other radio. This tests the
   key latch with no call in progress at the latch.
4. Same as 3, but start the call first and press the Monitor key during it. This is a key latch mid-call, without the
   channel select.
5. Repeat 2 with the transmitter on a color code other than the channel's.
6. Repeat 2 on a second HR_C6000 radio.

Reading the results: if 2 fails and 4 passes, the failure follows the saved latch at the channel select; the code
applying it is `hear_all_tick` in `core/ui/ui_app.c`. If 2 and 4 both fail, look at the modem and call layers on that
radio, with a debug link capture around the select. If 2 passes on 0.16 and fails on 0.15.9, the difference is between
the two builds and is for a diff of them to explain. If nothing fails on 0.16, close the report as not reproduced. None
of these readings names a cause until the bench shows one.

## What it does not model

- Radio RF and the receiver's real sync search: a burst reaches the stack when the script sends it. A call the chip
  never syncs to cannot be tested.
- Voice and audio: AMBE frames are silence; whether the speaker plays is the call state `RDMR_RX`.
- Other modem drivers' internals (HR_C7000, the STM32F4 modem): they appear only as the full filter family.
- YSF, M17 and D-STAR channels in the scan list. P25 and NXDN are there; the scan passes through them without a signal.
- The UI (`ui_app.c`): the latch timing is a scripted request, not the UI task. The 100 ms is approximate.
- The HR_C6000 interrupts: the timeslot and system interrupts are called in order at fixed offsets. Real interrupt
  latency, a report that arrives late or twice, and the task falling behind are not modelled.
- RF acquisition: when the receiver gains sync, and the chip's own filtering, are the script's reports.
- HR_C5000 timing: the chip kind is modelled by its flags (`cc_any_rx` off), not by its register timing.
- End to end audio: a voice burst delivered by the driver is counted; whether it reaches the vocoder and the speaker is
  not tested here.
- A call with no LC at all (voice sync only) never plays, with monitor off or on: nothing names its talkgroup.
