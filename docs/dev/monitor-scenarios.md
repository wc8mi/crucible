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

This test checks synthetic burst delivery by the HR_C6000 slot engine, fed scripted chip reports. It does not check that
a real call plays: see [What it does not model](#what-it-does-not-model).

| Check | Meaning |
|---|---|
| Monitor from the start | A late entry (A,B numbered; A with stale numbers; A with B missed), on the HR_C6000 and the HR_C5000 chip kinds, MS sync and a constant TC (simplex). With the filter at any code the engine delivers at least the voice bursts it delivers with the channel's code. For a call on another color code the reference is Monitor On for the channel's own code: while the filter is a code the engine relabels every voice burst with it, so Monitor Off is no reference there |
| Latch mid-call | The saved Monitor setting is latched on the next view the UI observes after the channel select, at most about 100 ms later (`hear_all_tick`). The channel is the same, so `dmr_call_configure` takes its filter-change path and `modem_apply` skips `configure`: the modem gets `set_cc_filter(-1)` and `rx_lock_slot(0)` only. The test does the same, with the latch before each of the first 14 reports of a three-superframe call. The engine must deliver at least as many voice bursts from there as a fresh engine given the rest of the reports with Monitor already on |
| Latch effects | After the latch the test asserts directly: the filter is at any code, the slot lock is released (`lock_ts` 0, was the channel's slot), no receiver restart for the command reason (`rs_why[HRC6000_RS_CMD]`) came from it, and every voice burst keeps the color code it was heard with |
| Repeater slot gate | A repeater call uses BS sync and a stable alternating CACH (the TC of each 30 ms slot), so the engine knows which slot carries the call. The channel's slot, or the other one, is locked before the latch. The driver closes the other slot's receive (0x41) while locked, and no slot stays closed after the latch. The fake chip reports every burst it is given, so delivery counts do not test this gate: the closed-slot writes do |

Both tests drain the engine's event queue at every report and fail on any dropped event (`ev_overflow`), so a late run
and a fresh run are counted the same way.

Mutations checked: a driver that restarts the receiver in `set_cc_filter`, and a test that forces `configure` at the
latch (the old behavior), each fail the latch effects check; a test that leaves out `rx_lock_slot(0)` fails the lock
check.

Result on releases/0.16: both pass for every case. The driver delivers the bursts it is given after a latch applied
mid-call, in this synthetic model. This does not name a cause for the report.

Scope of the fixture: the page-2 caller LC is zero, so no talkgroup is named. Nothing here checks that a call is eligible
for the monitor or for the channel's target.

## Bench steps (not run: needs the radio)

For the report: on one HR_C6000 radio, saved Monitor On misses a call in progress and Off works. Use the same radio and
the same call source for every step, and run the steps once on each exact image: the published 0.15.9 build
(`7e1779ce61bbf50921796b9b192ac4b0b5a388ae`) and the candidate 0.16 build (the commit under test). Record each image's
SHA-256 and the debug link view (`dmr.hear_all`, `dmr.hear_all_latch`, `dmr.cc`, `dmr.ts`) at each step. Use a talkgroup
the radio is set to hear (eligible), on the channel's color code and slot.

1. Settings > Talk > Monitor by default Off. Select a DMR channel while another radio holds a call. Start the call at
   different phases: before the select, and at about 0.2 s, 0.5 s and 1 s after it. Note whether the call plays, and how
   long after it began.
2. Monitor by default On. Repeat the same phases.
3. Control: Monitor by default On. Select the channel, wait 2 s so the latch is applied (`dmr.hear_all_latch=1`), then
   start a fresh transmission. This is a saved On with no call in progress at the latch.
4. Control for the key: Monitor by default Off. Select the channel, then press the Monitor key on that channel (changing
   channel clears the latch) and check `dmr.hear_all_latch=1`. Only then start a fresh transmission.
5. Repeat 2 on a second HR_C6000 radio.

Compare the same step between the two images, and between steps on one image. The results are observations. They do
not name a cause by themselves.

## What it does not model

- Radio RF and the receiver's real sync search: a burst reaches the stack when the script sends it. A call the chip
  never syncs to cannot be tested.
- Voice and audio: AMBE frames are silence; whether the speaker plays is the call state `RDMR_RX`. The tests above count
  voice bursts the engine delivers, nothing more.
- Other modem drivers' internals (HR_C7000, the STM32F4 modem): they appear only as the full filter family.
- YSF, M17 and D-STAR channels in the scan list. P25 and NXDN are there; the scan passes through them without a signal.
- The UI (`ui_app.c`): the latch timing is a scripted request, not the UI task. The latch lands on the next view the UI
  observes after the select, at most about 100 ms later.
- The HR_C6000 interrupts: the timeslot and system interrupts are called in order at fixed offsets. Real interrupt
  latency, a report that arrives late or twice, and the task falling behind are not modelled.
- RF acquisition: when the receiver gains sync, and the chip's own filtering, are the script's reports.
- HR_C5000 timing: the chip kind is modelled by its flags (`cc_any_rx` off), not by its register timing.
- End to end audio: a voice burst delivered by the driver is counted; whether it reaches the vocoder and the speaker is
  not tested here.
- A call with no LC at all (voice sync only) never plays, with monitor off or on: nothing names its talkgroup.
