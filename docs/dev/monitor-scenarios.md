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
a real call plays: see [What it does not model](#what-it-does-not-model). Its "cc-follow variant" is the HR_C6000
profile with `cc_any_rx` off: it varies the color code handling only, not the HR_C5000's register timing.

| Check | Meaning |
|---|---|
| Monitor from the start | A late entry (A,B numbered; A with stale numbers; A with B missed), MS sync and a constant TC (simplex). With the filter at any code the engine delivers at least the voice bursts it delivers with the channel's code, and the reference must deliver at least 12 of the 18 (not zero against zero). For a call on another color code the reference is Monitor On for the channel's own code: while the filter is a code the engine relabels every voice burst with it, so Monitor Off is no reference there |
| Latch mid-call | The saved Monitor setting is latched on the next view the UI observes after the channel select, at most about 100 ms later (`hear_all_tick`). The channel is the same, so `dmr_call_configure` takes its filter-change path and `modem_apply` skips `configure`: the modem gets `set_cc_filter(-1)` and `rx_lock_slot(0)` only. The test does the same, with the latch before each of the first 14 reports of a three-superframe call |
| Bounds | From the latch on, the engine delivers at least what the same call heard all along with Monitor On delivers from there (the continuous control, which must itself deliver at least 12 of 18), and at least what a fresh engine delivers (Monitor On and unlocked from the start, fed the rest of the reports) |
| Latch effects | The filter is at any code, the slot lock is released (`lock_ts` 0, was the channel's slot), no receiver restart for the command reason (`rs_why[HRC6000_RS_CMD]`) came from the latch, and every voice burst keeps the color code it was heard with |
| Slot identity (repeater) | BS sync and a stable alternating CACH. The test takes the engine's clock from its own code: the interrupt at tick T reads the TC of the slot that started at T-1, TS2 starts at an even tick, so a report after interrupt T is TS1 when T is even and TS2 when T is odd. The engine must know both slots as the CACH names them before the first report (acquisition: 16 CACH ticks, fewer than the idle restart that would forget them), and every delivered burst carries the call's slot. A burst under the opposite slot fails. A burst under no slot is allowed only in the first bursts of a fresh engine on the cc-follow variant, and after a latch on that variant when the call's code is not the channel's, at most 3, measured |
| Slot gate (repeater) | The interrupt at tick T writes 0x41 for the slot that starts at T+1. The test computes the expected write from the script alone, never from the engine's state: the lock the script requested (the channel's slot until the latch, 0 after it, 0 from the start in the fresh run), the slot that starts at T+1 from the tick count, whether the script set the filter to any code, and the chip's `cc_any_rx`. On every judged tick (the first 8 ticks are acquisition) the last 0x41 write must be 0x00 when that slot is not the requested lock, else the receive control (0x50, plus 0x08 for any code on a chip that deframes it). A missing write is neither: the test fails it. After the latch every tick, including later ones, must be open, so a driver that keeps or restores the old lock fails. The driver must have closed a slot at least once while locked and written the open control at least once, in the late run and the fresh one. The fake chip reports every burst it is given, so delivery counts do not test the gate: the 0x41 writes do |
| Burst identity | Every delivered voice burst is one the script sent: its payload says which report (the fixture fills the voice area with 0x40 plus the report's index) and its voice index is that report's class 0 number (A to F). A burst that is not one of the script's, or that arrives twice, fails |

Both tests drain the engine's event queue at every report and fail on any dropped event (`ev_overflow`).

Fresh replays that deliver nothing (28 of 280): 20 start at zero-based report 13 (B through F, no voice sync A) and
deliver nothing in every case. 8 are on the cc-follow variant of a repeater, starting at report 7 (11 reports). Measured:
that engine restarts for a color code change once during the CACH warm-up and three times during the replay, because
the fixture alternates the receive-code register between a forced zero (the slot with no report) and the heard code
(the report's slot), and the variant follows each change. It delivers none of the 11 reports, the remaining A included.
That is an effect of the fixture; it says nothing about a radio. Both sets are listed in the test, and any other zero
fails, so a silent failure cannot pass. The continuous control carries the bound in those cases.

The test also proves its checks can fail: a CACH that names the slots the wrong way round, a chip that reports nothing,
a burst under the opposite slot, a slot closed on the wrong tick, no open write on the ticks that need it and a fresh
replay that silently delivers nothing, a foreign burst, and the old lock coming back at the latch or three reports later
are each flagged, while the clean case is not.

Mutations checked (each fails the test, the unmodified tree passes): a driver that restarts the receiver in
`set_cc_filter`; a test that forces `configure` at the latch (the old behavior); a test that leaves out
`rx_lock_slot(0)`; a driver whose gate closes the call's slot instead of the other one; a driver that writes no 0x41
while unlocked on a repeater; a driver that files bursts under the opposite slot.

Result on releases/0.16: all cases pass, in this synthetic model. This does not name a cause for the report.

Scope of the fixture: the page-2 caller LC is zero, so no talkgroup is named. Nothing here checks that a call is eligible
for the monitor or for the channel's target.

## Bench steps (not run: needs the radio)

For the report: on one HR_C6000 radio, saved Monitor On misses a call in progress and Off works. Use the same radio and
the same call source for every step, except step 5, which uses a second HR_C6000 radio (and the same call source). Run
the steps once on each exact image: the published 0.15.9 build
(`7e1779ce61bbf50921796b9b192ac4b0b5a388ae`) and the candidate 0.16 build (the commit under test). Record each image's
SHA-256 and the debug link view (`dmr.hear_all`, `dmr.hear_all_latch`, `dmr.cc`, `dmr.ts`) at each step. Use a talkgroup
the radio is set to hear (eligible), on the channel's color code and slot.

1. Monitor by default Off. Select a DMR channel. The phase is when the other radio starts its transmission, counted from
   the select (the moment the radio shows the new channel): already running before the select, and about 0.2 s, 0.5 s
   and 1 s after it. Note whether the call plays, and how long after the transmission began.
2. Monitor by default On (the saved latch). Repeat the same phases.
3. Saved On, fresh call: Monitor by default On. Select the channel, wait 2 s so the latch is applied
   (`dmr.hear_all_latch=1`), then start a fresh transmission.
4. Key latch, fresh call: Monitor by default Off. Select the channel, then press the Monitor key on that channel
   (changing channel clears the latch) and check `dmr.hear_all_latch=1`. Only then start a fresh transmission.
5. Repeat 2, at each phase, on a second HR_C6000 radio, on both images.

Run steps 3 and 4 on both images, so the saved latch and the key latch of a fresh call are compared between the two
builds. Compare the same step between the images, and between steps on one image. The results are observations. They do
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
