<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 018. Power calibration as a boot mode: the menu restarts the radio into it, and leaving restarts it normally

| | |
|---|---|
| Status | Proposed; targets 0.18. No code written, nothing built or tested for this record |
| Date | 2026-12-24, revision 6: every codeplug write, staged or direct, goes to a second area and one small flash write switches to it (owner, e6623). Revision 5: an incomplete codeplug or database write is discarded (owner, e6614). Revision 4 made the corrections of the third and later reviews. Revision 3 added the owner's answers to Q1 to Q8 |
| Decides | How the radio enters, runs and leaves power calibration. Item 134 |
| Amends | ADR 017 (power calibration on the radio): how its menu opens, its radio phases, and D8's rule that only the DM-32UV has four slots and block matching ([Q6](#q6-the-fourth-slot)). Its steps, bounds and JSON file backup stay, except the parts cut on the MD-UV380 |

"Owner" marks a decision by the owner. Everything else is this record's proposal. The owner has answered questions Q1
to Q8 ([The owner's answers](#the-owners-answers)) and decided how a codeplug is written.
[Finding 14](#finding-14-tftp-and-restart-admission) has that decision, and lists what is still to be designed and
measured for it.

Code references are to PR 599's head, `e4ce11bcd`, which this branch contains. Line numbers will move.
[Not checked](#not-checked) lists what this record takes from a report or has not verified.

## Summary

- **Settings > Advanced > Power calibration** checks that the radio is free, then restarts it.
- The restart carries a one-shot mark in memory that survives a reset. The next start reads it, clears it and comes up
  in calibration mode. The first page needs an OK before anything else.
- Calibration mode never starts the host task and never puts the radio core in normal operation. No running service has
  to be paused or handed over.
- Leaving always restarts the radio normally.
- The target is the menu on all six non-AnyTone radios. The three STM32F4 radios need shorter code, and two of them also
  need compiler size flags. The MD-UV380 loses six parts of the menu, Undo among them ([section 7](#7-flash)). The
  builds with the boot mode still have to prove that it fits.

## Context

PR 599 opens calibration inside the running radio. Every service that can write, transmit or restart then needs its own
check. Its last review still found three blockers: an SNMP write, a debug link reboot that loses a Save, and a TFTP
upload left open after PPP ends. A plan to park the host task instead drew eight more findings. The owner then moved
calibration out of 0.16 and chose a boot mode.

The review of this record's first draft found the direction sound but asked for changes: ten claim checks and six gaps.
[Review findings](#review-findings) answers each one by its number.

## Owner's decisions

| Topic | Decision | Source |
|---|---|---|
| Release | 0.18 | item 134 e6396 |
| Entry | An option under Advanced restarts the radio into calibration mode | e6402 |
| Exit | Always restarts normally, with all frequency blocks and settings in effect. No option to leave without a restart | e6402, e6415 |
| Computer connected | The entry is refused. The computer must be disconnected first | e6409 |
| Debug link and host tasks | Do not run in calibration mode. The menu's hardware test is attended | e6415 |
| Radios | The DM-32UV and the other non-AnyTone radios. AnyTone is not in the 0.18 scope | e6415 |
| DMR ARS deregistration | Skipped at the restart, because the restart drops the registration | e6415 |
| Clear and Undo | Both stay in calibration mode, with Save, except where a radio's cut removes Undo (the MD-UV380) | e6415, revision brief |
| Compiler size flags | Accepted for every radio that needs them, of the DM-1701, MD-UV380 and MD-9600 that the size study measured | revision brief, 2026-12-24 |
| MD-UV380 | Keeps calibration, with all six menu parts cut: 3,564 bytes spare in the menu prototype, before the boot mode. The entry stores the channel's transmit frequency across the restart ([Q8](#q8-the-frequency-on-the-md-uv380)) | revision brief, e6567 |
| DM-1701 | No cuts: 1,976 bytes spare in the menu prototype, before the boot mode | revision brief |
| MD-9600 | No change. The menu prototype fits, before the boot mode | revision brief |
| Handoff | Reason `B`, and an OK on the first page ([Q1](#q1-the-handoff-what-may-start-calibration)) | e6567 |
| Between the last check and the reset | A short restarting gate refuses transmit, host and flash entry ([Q2](#q2-the-gap-between-the-last-check-and-the-reset)) | e6567 |
| A restart that returns | Carry on where it was, with a message ([Q3](#q3-a-restart-that-returns)) | e6567 |
| Power lost during Save, Clear or Undo | The screen says to keep the radio on. The result shows only after the readback ([Q4](#q4-power-lost-during-save-clear-or-undo)) | e6572 |
| UART readiness | Read the UART setup back. If it is wrong, start normally ([Q5](#q5-the-cable-and-uart-readiness)) | e6567 |
| Slots | Every 0.18 image stores and uses four slots ([Q6](#q6-the-fourth-slot)) | e6572 |
| What a saved slot covers | Its whole 10 MHz block, on every 0.18 radio, as on the DM-32UV ([Q6](#q6-the-fourth-slot)) | e6580 |
| Idle USB | The check uses sessions, plus the USB connected signal where there is one ([Q7](#q7-an-idle-usb-connection)) | e6572 |
| Incomplete codeplug or database write | Discarded on any reset, and the active codeplug stays. No resume, no unresolved state, no recovery record ([finding 14](#finding-14-tftp-and-restart-admission)) | e6614 |
| How a codeplug is written | Every write, staged or direct, goes to a second area and is checked there. One small flash write then switches to it ([finding 14](#finding-14-tftp-and-restart-admission)) | e6623 |

**One conflict, settled by the exception above.** The study's six parts include Undo. Cutting all six means the
MD-UV380 has Save and Clear but no Undo, so on that radio a Save or a Clear can't be taken back.

An earlier idea, a key held at power-on (e6390), is not in the later direction (e6402). This record leaves it out.

## Decision

### 1. The trigger

**Use the restart reason that the crash log already keeps.** `crash_boot_t.soft` holds a tag and one reason byte in
memory that survives a reset (`hal/hal_crash.h:77-90`). `crash_reboot` sets the reason, restarts, and takes the reason
back if the restart returns (`core/crash/crash.c:185-193`). Add two reasons:

| Reason | Letter | Meaning |
|---|---|---|
| `CRASH_WHY_CALIBRATION` (exists, `hal/hal_crash.h:136`) | `A` | Leaving calibration. The next start is normal |
| `CRASH_WHY_CALIBRATION_ENTER` (new) | `B` (unused today) | The next start is calibration mode |
| `CRASH_WHY_CALIBRATION_FAILED` (new) | `F` (unused today) | Calibration mode failed part way through its start. The next start is normal and says so |

The start already does most of the rest. `app_start` calls `crash_init` before it creates the first task
(`core/app/app.c:178-184`). `crash_init` reads the reason and then sets the word to 0 (`core/crash/crash.c:110`,
`118-123`). If the clear works, the mark works for one start only.

| Existing mechanism | Survives | Verdict |
|---|---|---|
| Restart reason | A reset | **Use it.** Shared by all platforms, already cleared at each start. The first page's OK limits what a wrong entry can do ([Q1](#q1-the-handoff-what-may-start-calibration), Owner) |
| ROM DFU flag in an RTC backup register (`platform/stm32f4/sysboot.c:109-136`) | A reset | No. STM32F4 only |
| Settings store | A power loss | No. A radio switched off in calibration would come back in it |

**The start enters calibration mode only when all of these hold.** Otherwise it starts normally.

| Check | Why |
|---|---|
| The restart cause is `software` and the reason is `B` | The user asked for it. This does **not** exclude every watchdog or pin reset ([finding 2](#finding-2-a-watchdog-power-on-or-crash-never-enters)) |
| The word reads 0 after it is cleared, by a volatile read | New check, as the DFU flag does (`platform/stm32f4/sysboot.c:178-189`). Memory that can't be cleared must not loop into calibration |
| The image has the menu, and the board has a level lookup, a drive setter and a valid number of power levels | The same test as the menu row (`core/ui/ui_svc_radio.c:333-335`) |
| Storage, settings and codeplug pass the tests in [finding 12](#finding-12-a-failed-calibration-boot) | The slots and the limits come from them |
| On the MD-UV380, the stored frequency is valid | There is no other way to give one ([Q8](#q8-the-frequency-on-the-md-uv380)) |

What happens to the mark in each case:

| Case | Result |
|---|---|
| No retained memory, or `CONFIG_CRASH_LOG` off (`core/crash/crash.h:62-77`) | No reason can be kept. The menu depends on that switch and is not built without it. With no memory at run time, the entry is refused |
| Arming fails: `B` does not read back | The radio does not restart. The mark is taken back as below. A message says calibration can't start |
| The restart returns | The mark is taken back as below. [Q3](#q3-a-restart-that-returns) gives the rest |
| A reset before the start reads `B` | `B` stays, so the next start that gets that far may be calibration. It stops at the first page |
| Clearing fails | Normal start, no retry |
| Any reset after the clear | Normal start |
| A crash in calibration mode | Reason `C` (`core/crash/crash_capture.c:99`), or `N` for a fault inside the capture. Both give a normal start |

**Taking the mark back** is new work. Today `crash_why_undo` writes 0 only if it finds the expected word, and does not
read the result (`core/crash/crash.c:179-183`). The entry must write 0 to the word, whatever it holds, and read it back
by a volatile read. If it does not read 0, the mark may still be valid. The radio then works on, and the message adds
that the next start may open calibration. That start stops at the first page, where nothing can transmit, and Back
restarts the radio normally. Any later restart with a reason of its own also replaces the mark.

### 2. What runs in calibration mode

The start stays on one path (`core/app/app.c:101-163`) and branches in two places: the radio core's initialization, and
the host link.

| Part | Calibration mode | How |
|---|---|---|
| Board, display, keys, storage, settings, codeplug | Runs | The same steps in the same order (`app.c:109-129`), without the resume of an interrupted codeplug write, which goes away on every start (Owner, e6614). **Their results are new:** each step has to report what it did, because today's interfaces can't tell "nothing to do" from "failed". [Finding 12](#finding-12-a-failed-calibration-boot) lists what is needed and what each result leads to |
| UI | Runs, opens on the calibration screen | No home screen, no other menu |
| Radio core | Its own initialization path, then held for calibration | [Below](#the-radio-cores-calibration-path) |
| Housekeeping loop | Runs | Saves settings, runs storage jobs, watches the power switch (`app.c:165-175`) |
| Watchdog, crash log, battery | Run | The stall check needs a first pass of the host loop, which never comes (`docs/spec/crash-log.md` 1.1.1) |
| Host UART receiver | Runs on the shared-line radios | [Section 4](#4-the-cable) |

**Save, Clear and Undo** use PR 599's storage job (`core/ui/ui_svc_storage.c:2508-2583`): one write at a time on the
housekeeping task, and the screen waits for the result. How the screen gets that result changes
([section 6](#6-checks-before-the-restart)). File backup and restore need a computer, so they stay in normal mode
(ADR 017).

**What does not start:**

| Part | How it is kept off |
|---|---|
| Debug link, CPS, CPS Fast, update loader, hotspot, TNC, PPP, network, SNMP, TFTP, DMR IP gateway, network APRS | `hostlink_start` is not called. It creates the one task they all run in (`core/hostlink/hostlink.c:754-946`). `cps_openfw_start` is not called either |
| USB | Its task is created by the host port's `start()` (`drivers/usb/usb_device.c:350-362`), which is not called |
| DMR data, ARS, texts, emergency, trunking, scan, roaming, CW ID | The radio core returns early while the menu holds it (`core/radio/radio_sm.c:15713-15725`, `16281-16283`), and the calibration path does not initialize them |
| APRS over RF, position | **New gate.** `position_init` and `position_load` run at the top of `radio_sm_init`, and `position_tick` and `aprs_rf_retry_tick` run before that return (`radio_sm.c:12328-12342`, `16269-16274`) |
| Satellite tracking | **New gate.** `radio_task.c:409-414` and `477` handle it outside the menu's request filter |
| Saved channel, VFO or mode | **New path.** `radio_sm_init` tunes it before the radio task exists |
| Radio core start-up work outside `radio_sm_init` | **New gate.** `radio_core_start` settles an interrupted zone edit, loads the voice pack header and starts the hotspot's radio side (`radio_task.c:531-600`) |

DMR data, scan, APRS and satellite share the radio task. "Does not start" means one flag fixed for the whole boot, not
a missing task. The voice modem's own task may exist, but no digital mode is started.

#### The radio core's calibration path

A hold set when the radio task starts comes too late. `radio_core_start` calls `radio_sm_init`, which starts the
position service, clears the state object, restores the VFOs, initializes DMR and the other modes, selects the saved
channel and tunes it, all before the task is created. So:

1. The start stores the calibration choice outside the state object, as `radio_core_safe_start` does
   (`app.c:141-143`). The `memset` in `radio_sm_init` then can't erase it.
2. `radio_core_start` and `radio_sm_init` read it first. `position_init` and `position_load`, which today run **before**
   the `memset`, move behind the normal-start branch. A test placed right after the `memset` would be too late for them.
3. After the `memset`, the calibration path is taken before the first tune.
4. The radio task has the same choice. Its loop runs the calibration tick, the clock, the battery and the menu's
   requests, and none of the per-pass hooks of the services below (`radio_task.c:403-414`, `467-483`).
5. The path runs only this list, and anything added to it needs a reason:

| Initialized | Skipped |
|---|---|
| State defaults, settings preferences the test uses (busy channel lockout, TX time-out, limits) | VFO restore, channel, zone and scan selection |
| The FM receiver and transmitter, off and muted. **The receiver stays untuned until a validated frequency exists:** the slot the user opened, the frequency typed for a new slot, or on the MD-UV380 the stored one where [Q8](#q8-the-frequency-on-the-md-uv380) uses it for a new slot. There is no default frequency | DMR calls and data, NXDN, YSF, M17, D-STAR, P25, hotspot |
| Locks, the request queue, battery reading, PTT state, the menu hold | Position, APRS, satellite, trunking, roaming, voice prompts |

An interrupted zone edit is not settled in calibration mode, because no zone is used. It stays pending, and the normal
start after leaving settles it.

A board may still power or configure its GPS module in board setup (`boards/dm32/board.c:229`,
`boards/db25d/board.c:307`, `boards/md9600/board.c:352`). Nothing processes a position.

The radio does receive in calibration mode: the test measures the channel to see that it is quiet. The receiver stays
muted, and no call, message or data is decoded.

### 3. PTT and the guards that stay

**Rule:** the radio's own PTT key sends a test only on the Adjust page, on that slot's frequency, at the level and
drive shown. Anywhere else in calibration mode it does nothing.

| Guard | Code today | In calibration mode |
|---|---|---|
| Only the menu's test can key the transmitter | `radio_sm.c:2819-2841` | Stays. The last line of defense |
| TX inhibit, test TX limit, bands, broadcast, AM receive, hardware option, critical battery | `radio_sm.c:2785-2805` | Stays. The broadcast and AM checks need a change for images without those features ([finding 16](#finding-16-radios-over-the-normal-image-budget)) |
| Busy channel | `radio_sm.c:12777-12812` | Stays, and follows the user's **busy channel lockout**: on, the test waits for a settled, clear receiver; off, a busy channel does not refuse the test, as with ordinary PTT |
| Synthesizer lock | The same function | Stays, whatever the lockout setting is. It exists only with `CONFIG_SYNTH_LOCK`, and only where the radio can receive the test frequency |
| A frequency the radio can transmit on but not receive | The same function | As today. With the lockout on, the test is refused. With it off, the test is allowed, and no receiver reading or lock reading backs it. The transmit checks above still apply |
| Drive limits per level | `radio_sm.c:2812-2817` | Stays |
| Test ends on release, after 30 s, or at the TX time-out if shorter | `radio_sm.c:12836-12839` | Stays |
| A press counts only for the level on screen when it was read | `radio_sm.c:12817-12822` | Stays. Paging still happens in this mode |
| A key held at the first key scan does nothing until released | Every radio (`core/input/input_engine.c:40-59`), with the first PTT level read before the scan (`core/input/input_task.c:192-204`) | Both stay, also in this start-up order |
| A shared or plugged PTT line must first settle high | Radios with such a line (`drivers/input/plugptt`, `drivers/input/sharedptt`) | Stays. The first scan can hide a line that is already low, so the row above is not enough there |

The owner's "frequency blocks and settings in effect" is about the normal start after leaving. This record applies the
same limits to the test itself.

### 4. The cable

On the DM-32UV, DM-36 and DB25-D PRO the programming cable's data line can also read as PTT. The gate that separates
them uses the UART's receive counters (`boards/dm32/input_dm32.c:124-127`, `boards/db25d/input_db25d.c:194-197`). Those
counters run only after the port's `start()` (`platform/hrc7000/uart.c:188-211`, `271-286`). Today only the host task
calls it (`core/hostlink/hostlink.c:812`).

**Without the host task, cable data could read as a PTT press and key the test carrier.** So on these radios:

- The calibration start calls the port's `start()` itself, before the input task starts.
- Nobody drains the host port's receive buffer or acts on a host request. The counters still run when that buffer is
  full (`platform/hrc7000/uart.c:199-209`).
- The DB25-D PRO's hand mic keys arrive on the same line and are decoded in the receive interrupt
  (`boards/db25d/mic_db25d.c:14-21`). This is application code that reads each byte, and it stays. It also needs the
  port started, and nothing else. A second, separate mic PTT pin has its own settled-high guard.
- `start()` always reports success, so its result proves nothing. The start reads the UART's setup back: format, receive
  interrupt and its handler. If any is wrong, the radio starts normally and the test is never armed
  ([Q5](#q5-the-cable-and-uart-readiness), Owner).

The other radios in scope use USB as the host port (`boards/dm1701/board.c:190`, `boards/mduv380/board.c:226`,
`boards/md9600/board.c:188`), and PTT is a separate input. Their port is not started, so a computer sees no device.

| Cable case in calibration mode, shared line | Result |
|---|---|
| Good bytes arriving at the normal rate | Filtered, no PTT |
| Malformed bytes that keep coming | Filtered: each flagged byte restarts the time the line has to be low (`drivers/input/sharedptt/shared_ptt.c:26-81`) |
| Line already low at the start | No PTT until it has gone high |
| A break or a malformed byte, then the line stays low with no more bytes for the hold time | **Reads as PTT.** The gate can't tell it from a key press, which looks the same |
| Line pulled low after it was high, with no data | **Reads as PTT.** On the Adjust page it sends a test, until 30 s or the TX time-out |

The last two cases exist today, and software can't tell them from a finger. **The page before the restart and the first
calibration page both say to unplug the cable.** The first page's OK is both the confirmation of Q1 and the
acknowledgment of this notice. No page that can transmit opens without it.

### 5. Power off, and DMR before the restart

| Case | Behavior |
|---|---|
| Switched off in calibration mode | The test stops, settings are saved, the supply drops (`core/app/app.c:60-86`). The next start is normal |
| Switched off during a Save, Clear or Undo | A write already running finishes first, because both run on the housekeeping task. A write queued just before the switch-off can also still run and show its result, because the loop runs jobs before it checks the switch (`app.c:165-174`) |
| Automatic power off | The same. If the knob keeps the radio on, the switch-off is canceled and the radio stays in calibration mode, not transmitting |
| Supply lost | The next start is normal, because the mark was cleared before this mode began. The one exception is a supply lost between arming and the clear, on a radio whose memory outlives it ([finding 2](#finding-2-a-watchdog-power-on-or-crash-never-enters)). [Finding 13](#finding-13-power-loss-during-save-clear-or-undo) covers a write that was running |

**Shutdown needs its own answer in calibration mode.** `power_off` waits up to 3 s for DMR to deregister, and the DMR
data tick is what ends that wait (`radio_sm.c:13896-13897`). That tick does not run here. On a power-off request the
radio core unkeys and reports "nothing to wait for" at once. A canceled request clears the same state.

**The radio was in use before the menu:**

| State | At the menu |
|---|---|
| Transmitting, or sending a text, call alert, radio check, ARS or other DMR data | Refused: "Not now: the radio is busy" |
| Registered by ARS and idle | Restarts with no deregistration (Owner) |

The restart drops the radio's own registration state. The network may show the radio as present until its entry expires
or the radio registers again.

### 6. Checks before the restart

The menu row stays where PR 599 put it (`core/ui/ui_menus.c:9637-9640`). OK opens a page that says the radio will
restart and that a computer must be unplugged. OK there runs the checks:

| Order | Check | Asked of | If not |
|---|---|---|---|
| 1 | No computer session, and no program on the USB port (Owner) | `hostlink_computer_session` (`core/hostlink/hostlink.c:203-226`), and on a USB host port also its connected signal (`drivers/usb/usb_device.c:364-372`) | "Not now: a computer is connected" |
| 2 | No write waiting or running, and no TFTP, CPS Fast or CPS write open or being finished | The storage job queue, and a new TFTP question ([finding 14](#finding-14-tftp-and-restart-admission)) | "Not now: the radio is busy" |
| 3 | Not transmitting, not switching off, and none of the work on the radio core's list | The radio core, with the existing list (`radio_sm.c:12635-12686`) | "Not now: the radio is busy" |
| 4 | Battery not critical | **New in the entry check.** Transmit paths ask today; the calibration entry does not | "Not now: the battery is low" |
| 5 | MD-UV380: the channel or VFO has a valid transmit frequency | The checks ADR 017 makes for a typed one | "The radio can't transmit there" |
| 6 | Settings written and read back, also when nothing has changed | The storage job | The save's own message |
| 7 | **Close the restarting gate, then ask 1 to 5 again** | All of the above | The gate opens again, and the same message shows |
| 8 | Arm `B` and the MD-UV380's frequency, read both back, restart | `crash_reboot` | The restart returned: [Q3](#q3-a-restart-that-returns) |

The save comes before the last checks because it can be slow. A setting that changes after it is written by the restart
job itself, behind the gate.

The list in check 3 covers calls, messages, scans and tests that a restart would cut. It does not name every request
that may be on its way to the radio core. The gate has to catch those.

**The restarting gate** (Owner, [Q2](#q2-the-gap-between-the-last-check-and-the-reset)):

| Rule | Detail |
|---|---|
| It closes before the last checks | If the checks came first, work could start between them and the gate |
| What it refuses | Every new key-up, host session or host mode change, and flash write or storage job, except the restart job's own |
| Work taken before it closed | Still counts. The last checks see the storage queue, the radio core's queue and a host request being served. If one is waiting or running, the entry is refused |
| One lock | Each entry point asks the gate and takes its work in one step, under the lock that also closes the gate. A flag read without that lock leaves the same gap |
| The radio core answers for itself | It confirms from its own task that it is unkeyed and will not key |
| It always opens again | On each refusal, on an arm that does not read back, and on a restart that returns |

**Receiving does not refuse the entry.** Hearing a call or a busy channel is not work that a restart damages, and on a
busy channel the user could never enter.

**Limits of the computer check** (accepted by the owner, [Q7](#q7-an-idle-usb-connection)):

- It sees *sessions*: programming, hotspot, TNC, PPP, active or selected USB network, a held debug link, an open
  satellite transfer and CPS Fast.
- Single debug link commands and an idle Codeplug page do not count (`docs/spec/ui.md` 2.8).
- The USB connected signal means that a program has the port open. A computer that is plugged in with no program on the
  port is not refused.
- The serial cable gives no plugged or unplugged signal (`platform/hrc7000/uart.c:288-293`).
- An unnoticed computer can't do anything in calibration mode, because nothing answers it. What remains is the low line
  in section 4.

**Leaving.** These actions leave calibration, and each one restarts the radio:

| Action | Result |
|---|---|
| Back on the first page or on the slot list | Leaves |
| Long Back on any page | Leaves, after a question if changes would be lost |
| Back on an inner page | Goes one page up. It does not leave |
| Any Back while a test transmits | Nothing. The test ends first, when PTT is released |

**The exit waits for the result of a write, not only for its end.** The storage worker clears its busy bit before it
sends the result to the screen (`core/ui/ui_svc_storage.c:2514-2526`). An exit that waits for that bit alone can restart
before the user sees a failed Save. So the exit waits until the screen has taken the result, in all three states:
queued, running, and result ready. A failed write keeps the screen open.

**The result can't be lost.** Today the worker sends it only as a screen event and ignores a refusal. The event queue
refuses when it is full (`core/ui/ui_app.c:770-781`). The exit would then wait forever, with "Keep the radio on" still
on the screen. So the job itself keeps the result:

| Rule | Detail |
|---|---|
| One state | Idle, queued, running or result ready. The result is stored with the state, under one short lock |
| The worker's last step | It stores success or failure and sets "result ready". It never sets "idle" |
| The event | Only a wake-up. If the queue refuses it, nothing is lost |
| The screen | Asks for the result on every pass of its tick (`ui_pacal_tick`), whether or not an event came. It takes the result once, shows it, and only then sets "idle" |
| Until "idle" | No other Save, Clear or Undo starts, and no exit |
| A job that the storage queue refuses | Back to "idle" at once, with "Couldn't save: try again" |

The restart jobs for entering and leaving report a failed save or a returned restart in the same way.

The settings are saved first, and a failed save is shown, not ignored. The radio never returns to the channel in the
same run.

### 7. Flash

The figures are from the [size study](#not-checked): PR 599 at `e4ce11bcd` over `releases/0.16` at `09715f262`, normal
image, no codec. Free is the 737,280-byte region less the image.

| Radio | Menu off | Menu on, no change | With shrinks | Shrinks and flags | Shrinks, flags, six cuts | **Chosen (Owner)** |
|---|---|---|---|---|---|---|
| DM-1701 | 6,868 | -7,548 | -1,624 | **1,976** | 5,260 | No cuts: **1,976 free** |
| MD-UV380, 10 W | 5,140 | -9,248 | -3,304 | 280 | **3,564** | Six cuts: **3,564 free** |
| MD-9600 | 21,928 | **6,988** | 12,256 | 15,924 | 19,344 | No change: **6,988 free** |

The menu costs 14,416 bytes on the DM-1701, 14,388 on the MD-UV380 (10 W) and 14,940 on the MD-9600. The study did not
build the DM-32UV. Two recorded pairs give its normal image's cost:

| DM-32UV pair | Menu on | Menu off | Cost |
|---|---|---|---|
| Review of `e4ce11bcd` | 849,988 | 834,264 | 15,724 |
| Report on an earlier head of PR 599 | 846,728 | 830,624 | 16,104 |

The first draft's single estimate of 13,276 bytes for every radio was wrong.

**What the choices include:**

- **Shrinks.** The DM-1701 and MD-UV380 figures need the study's code shrinks as well as the flags. "No cuts" still
  means shorter text: the hints to watch the wattmeter during a test go, and "10 MHz block" becomes "block". The
  shrinks change shared code, so all radios get them; the MD-9600 then has 12,256 bytes free, not 6,988.
- **Flags.** `-fno-move-loop-invariants -fno-jump-tables -fipa-pta`, for all code except the three hot DSP files. They
  change nearly all machine code, so each radio that gets them needs a timing, stack and listening check. The DM-1701
  and MD-UV380 need them. The MD-9600 fits without them, so it keeps today's flags. The owner's
  acceptance names it too, so it can have them later if new code uses its room.
- **The study recommended something else:** the flags on all three radios, and only the Save review cut on the MD-UV380.
  The owner chose more room on the MD-UV380 instead.
- **The six cuts, MD-UV380 only:**

| Cut | What the MD-UV380 user loses |
|---|---|
| Save review page | OK saves at once. The page that names the block is gone |
| Undo and settings page 4 | No way back to the previous values. Clear is not one: it removes the slot and its values. The ordinary slot rules then decide the drive. That is the normal drive when no slot covers the frequency. When one old slot is left in the block, its values cover the whole block, the cleared frequency included ([Q6](#q6-the-fourth-slot)) |
| Labels beside each level | "Changed", "Saved" and "Factory" |
| Adjust bar and second line | The position between the lower and upper limit |
| Debug link `pacal.*` keys | Nothing in this mode, because the debug link does not run |
| Typed frequency | Calibration uses the channel's own transmit frequency |

The last cut needs work in this design, because calibration mode has no channel. The entry stores the channel's transmit
frequency across the restart ([Q8](#q8-the-frequency-on-the-md-uv380), Owner). The study saw 336 bytes saved by this cut
without the flags. That is not the saving in the chosen build, and it does not include the code that stores the
frequency.

**The room is not all spare.** None of these figures include the boot mode, the fourth slot in images without the
menu, the codeplug write change of [finding 14](#finding-14-tftp-and-restart-admission), or code that 0.18 has added
since that base. The DM-1701 has 1,976 bytes for all of it. If it does not fit, the choice goes back to the owner; the
size alone does not permit a cut.

The MD-UV380 figures are for the 10 W build. The study reports no figure for its other power option with all six cuts,
so that build has to be measured too.

**The HR_C7000 radios have room.** v0.16.1 images, before the menu:

| Radio | Region | Application | Free |
|---|---|---|---|
| DM-32UV | 901,120 | 811,432 | 89,688 |
| DM-36 | 901,120 | 800,844 | 100,276 |
| DB25-D PRO | 897,024 | 771,660 | 125,364 |

The DB25-D PRO's install image is 775,756 bytes, of which 4,096 are the first stage outside the application region.

**Cost with the menu off must be zero,** apart from the four slots of [Q6](#q6-the-fourth-slot) and the codeplug write
change of [finding 14](#finding-14-tftp-and-restart-admission), which every image gets. All of the menu and the
boot mode builds only under `CONFIG_PA_LEVEL_MENU`. Today `config/crucible.mk:146-155` turns that on for the DM-32UV
only; 0.18 extends it radio by radio.

Proposed order: DM-32UV, then DM-36 and DB25-D PRO, then MD-9600, DM-1701 and MD-UV380. Each radio needs its drive
limits and its own bench check first (ADR 017).

### 8. Tests

| Where | What it proves |
|---|---|
| Host, `crashTest.c` | Reason `B` is read once and cleared. Crash (`C` and `N`), reasons `A`, `F` and `S`, a wrong tag, an arm that does not read back and a word that will not clear all lead to a normal start or no restart. So does power-on, except with a kept `B` and a software cause, which gives the first page |
| Host, `crashTest.c` | A restart that returns, and an arm that fails, with a word that then clears and with one that does not. Each is followed by the next reset, with and without a chip reset cause. The result is a normal start, or the first page and nothing more |
| Host, new start-up test | With the flag: the host link is never started, and the UART is started before input. Each row of finding 12 gives its stated result, with the journal's "nothing to do", "recovered" and "failed" told apart. A failed read of a channel bank, a channel record, the zone tables or a zone record gives a normal start, both when other channels were found and when none were. A failure of the board radio's initializer, the radio core, or the input or UI task restarts with `F`. A restart that returns there never arms the transmitter, and the power switch still works. The unread crash record and the safe start survive. Needs the choice of mode split out of `app.c` so it can be tested |
| Host, `radioCoreTest.c` | The calibration path never tunes the saved channel, not even once, and does not tune at all before a frequency is validated. The position service, the zone settle, the voice pack and the hotspot are not started. From the first pass, no key-up except the test. DMR data, ARS, APRS, position, satellite, scan and roaming never run over a long simulated time. Power off does not wait, and a canceled one leaves the radio unkeyed |
| Host, `radioCoreTest.c` | Every limit in section 3 refuses the test, also with AM receive and broadcast FM not built. Lockout on and off, with and without `CONFIG_SYNTH_LOCK`, also on a frequency the radio can't receive. PTT held at the start does nothing until released |
| Host, `sharedPttTest.c` | With only the port started and nothing reading it, good bytes and bursts of malformed or late bytes never read as PTT, also after the buffer is full. A break followed by a quiet low line does read as PTT, which records the limit. A UART whose setup reads back wrong gives a normal start |
| Host, `settingsTest.c` | A supply cut at each flash write of Save, Clear and Undo, and of a Clear of the last slot, loads either the whole old set or the whole new set. The verified save writes a record on a new radio with no change to save |
| Host, `settingsTest.c`, slots | Four slots and Undo, then an image without the menu, a settings save there, and back: all four slots and Undo are still there, peer references included. In both images each slot gives the same drive at its own frequency, elsewhere in its block and outside the block. Old three-slot records load. The MD-UV380's layout, four slots and no Undo page, has its own run |
| Host, `settingsTest.c`, Undo references | Two old slots in one block, with an Undo of one that refers to the other. The image without the menu then changes the drive of the slot referred to, moves it, or clears it. After each, the next start loads the whole set, the changed slot's Undo and every reference to it are gone, and the other Undo entries keep their values. A failed save leaves all of it as it was |
| Host, `settingsTest.c`, shared blocks | One slot in the block: it serves the whole block. Two and three old slots in one block: each serves its exact frequency, and any other frequency there gets the normal drive. After one Clear of three, the two left still serve exact frequencies only. After the next, the last one serves the block |
| Host, gate test | For transmit, host and flash entry: work queued before the gate, work that arrives as it closes, and work after it. Nothing is running at the reset, and the gate is open again after each refusal and after a restart that returns |
| Host, network tests | For both TFTP files, over PPP and USB network: the link ends before, during and after the last step, with the results of finding 14. The entry is refused while a write is open or being finished, and free once it ends |
| Host, network and start-up tests, reset during a codeplug write | For TFTP, staged CPS Fast, direct CPS Fast and CPS, the last two also on the DM-32UV's and DM-36's flash maps: a reset at every flash write from the first data to the switch, the switch itself included. The next start uses the old codeplug, byte for byte, or the whole new one if the switch was complete. It is never a mix. The start copies nothing, shows no message and does not refuse calibration |
| Host, CPS and CPS Fast tests, end of a direct write | A completed session switches once, before any reboot. An abort, a time-out, a lost link or a failed check does not switch, and the active codeplug is unchanged, byte for byte. A session that only reads writes nothing. Reads in an open write session return the new data |
| Host, network tests, upload after a reset | After each of those resets, a new TFTP upload, a new CPS Fast session (staged and direct) and a new CPS session open at once and finish. The same with a commit record that older firmware left in the staging area: it is ignored, and it blocks nothing |
| Host, network and start-up tests, reset during a contact database write | The next start has no contact database, never part of one. The active codeplug is unchanged, and a new database upload opens at once |
| Host, `uiFlowTest.c` | Each refusal in section 6 leaves the radio as it was. The first page's OK. Save, Clear, Undo, and the MD-UV380's menu without its six parts. "Keep the radio on" shows until the readback. Leaving waits for the write and its result, in the queued, running and result-ready states, and always restarts. **With the event queue full,** a write that succeeds and one that fails each show their result once, "Keep the radio on" goes away, and leaving works after it; the failed one keeps the page open. A failed settings save. A restart that returns. MD-UV380 entry with no transmit frequency, and with each row of Q8's table of slots |
| Builds | Each radio in scope, default, maximal and hotspot image, menu on and off: zero warnings, stack check, and the exact sizes with commit and toolchain, recorded here |
| Attended bench, no RF | The mark survives the restart on each radio, also through the DB25-D PRO's first stage. Once the start has consumed the mark, a power cycle returns to normal. Switch-off time |
| Attended bench, cable, no RF | [Finding 15](#finding-15-cable-and-ptt) lists the cases |
| Attended bench, RF | PTT test per level into a dummy load, by the owner. The transmitter goes off at once on a restart. Automated tests transmit only with `--allow-rf` |

The debug link is silent in calibration mode, so automated hardware tests can check only before the entry and after the
exit. The slot values and the restart reason can be read then. The menu's own hardware test is attended (Owner), and
`test_pa_level_menu.py`, which reads the menu over the debug link, has to be replaced.

### 9. What this removes, and what it does not solve

**Removed from PR 599's design:**

| Removed | Where |
|---|---|
| The debug link's calibration allowlist | `core/debuglink/debuglink.c:827`, `888` |
| Checks in CPS Fast and the update loader | `core/cps/cps_fast.c:473`, `516`; `core/stubentry/stub_entry.c:145`, `190` |
| Session refusals in the host link | `core/hostlink/hostlink.c:539`, `668` |
| Dropping injected PTT while the menu is open | `core/input/input_task.c:111-130` |
| Taking the radio over at run time and giving it back | `radio_sm.c:12594-12608`, `12689-12738`, `12902-12919` |
| The shutdown exception for ARS | `pa_menu_off` and `pa_menu_dereg` in `radio_sm.c` |
| The planned host task park, never built | The quiesce plan for PR 599 |

A short form of the session refusal stays for the moment of the restart: the gate of Q2.

**The last review's blockers:**

| Blocker | With the boot mode |
|---|---|
| SNMP writes a setting during calibration | Gone. SNMP does not run |
| Debug link reboot loses a pending Save | Gone. The debug link does not run |
| Calibration opens over a TFTP upload left by PPP | **Needs new work.** The entry restart could cut that upload, so check 2 must ask TFTP, and an upload without a link must end ([finding 14](#finding-14-tftp-and-restart-admission)) |

**Not solved:**

- A line held low with no data reads as PTT, also after a break or a malformed byte (section 4).
- A serial cable with nothing talking on it is not detected, and neither is a USB cable with no program on the port
  (section 6).
- After a power loss in a Save, the radio does not say which set it kept. The user opens the slot to see (Q4).
- Other restarts, such as the debug link's own reboot, can still cut a TFTP upload. The upload is then
  discarded and has to be sent again.
- Accuracy still depends on the user's wattmeter and load.
- No calls or messages are received in calibration mode, and entry and exit each take a full start.
- The AnyTone radios: out of scope (Owner).

## Review findings

The numbers are those of the review of the first draft. **State** says how this record answers the finding.
"Re-checked" means read again in the source of this branch. "Second review" means that the review of revision 2 read
it. "Not re-verified" means taken from a review or the size study.

| # | Subject | Review | State |
|---|---|---|---|
| 1 | Restart reason | Verified | Kept |
| 2 | "Never enters" | Wrong | Corrected; Q1 answered |
| 3 | Normal start, host ownership | Verified | Kept |
| 4 | Radio core hold | Wrong | Resolved: own initialization path, before the position service |
| 5 | UART counters; `start()` | Verified; wrong | Counters kept; Q5 answered |
| 6 | PTT path; clear receiver | Verified; wrong | Resolved: follows the lockout setting |
| 7 | Restart, ARS; exit failure | Verified; wrong | Restart kept; exit failure is new work; Q3 answered |
| 8 | Shutdown wait | Verified | Resolved |
| 9 | Refusal inputs | Verified, omissions | Resolved; Q7 answered |
| 10 | Flash | Verified in part; wrong | Corrected |
| 11 | Boot loops, stale mark | Gap | Resolved, with a failed take-back |
| 12 | Failed calibration boot | Gap | Resolved in the design; needs new result interfaces |
| 13 | Power loss in a write | Gap | Resolved; Q4 answered |
| 14 | TFTP, restart admission | Gap | Entry resolved in the design; Q2 and Q3 answered. The discard rule (e6614) and the second area with one switch (e6623) are decided. The flash layout and the sizes are not measured |
| 15 | Cable and PTT | Gap | Resolved, with the quiet-low limit; Q5 and Q7 answered |
| 16 | Radios over budget | Gap | Resolved by the owner's choices; Q6 answered |

### Finding 1: the restart reason

**Verified by the review, kept.** The tag and reason byte, the order of `crash_init` before the first task, and the
clear are as section 1 says. With the crash log off, the restart wrapper keeps no reason. The STM32F4 DFU flag is a
separate register whose start-up path checks its clear.

Re-checked: all of the above in the source. Not re-verified: that the memory survives the restart.
`docs/spec/crash-log.md` section 6 records it for at least one radio of each family, not for each radio in scope.

### Finding 2: "a watchdog, power-on or crash never enters"

**The first draft was wrong; the claim is withdrawn.**

| Platform | What the chip reports | What can still enter |
|---|---|---|
| HR_C7000 | Nothing: power-on, reset pin and watchdog drive one global reset, so the kept words alone decide (`platform/hrc7000/crash_hrc.c:55-66`) | With `B` kept, a watchdog or pin reset between arming and reading `B` also reads as `software`. The firmware's own restart is a watchdog reset too |
| STM32F4 | Flags, in the order watchdog, software, power-on, brown-out, pin (`platform/stm32f4/crash_stm32.c:101-118`) | A watchdog reset is told apart. A power-on that finds the software flag still set is not |

The exposure is short: from arming `B` to the clear in `crash_init`. The user asked for calibration just before it.
Nothing can transmit without the first page's OK, the Adjust page and a new PTT press. A crash after `crash_init`
normally writes `C`, and a fault inside the capture writes `N`. A crash before it writes a reason only once the retained
pointer is set up.

A supply loss in that exposure is not always a normal start either. If the memory outlives it, the HR_C7000 sees `B`
and calls it `software`.

The handoff is [Q1](#q1-the-handoff-what-may-start-calibration). Re-checked: both platforms' reset causes, the soft
mark, and `crash_init`. Not re-verified: whether the kept memory outlives a loss of supply on each radio.

### Finding 3: normal start and host ownership

**Verified by the review, kept.** The start order in section 2 is right. Debug link, update loader entry and the APRS
host registration are inside `hostlink_start`, and the host task serves hotspot, PPP, network, SNMP and CPS Fast. The
USB task is created by the port's `start()`. No start resumes an interrupted CPS Fast or TFTP codeplug write any more
([finding 14](#finding-14-tftp-and-restart-admission)), so a calibration start needs nothing from those services.

Re-checked: `app.c`, `hostlink_start` and the USB task's creation. Second review: the stall check waits for a first host
pass, and the idle watchdog is independent (`core/app/watchdog.c`).

### Finding 4: the radio core hold came too late

**Resolved in [section 2](#the-radio-cores-calibration-path).** The choice is stored outside the state object, the
calibration path is taken before the first tune, and the list of what it initializes is closed. GPS module setup is
separate from position processing. "The radio receives nothing" is corrected: it measures the channel, muted.

Revision 2 still put the branch too late. `position_init` and `position_load` run before the `memset`
(`radio_sm.c:12328-12342`), and `radio_core_start` has start-up work of its own. Section 2 now covers both. The "board's
default calibration frequency" of revision 2 had no source and is gone.

Re-checked: `radio_sm_init`'s order, `radio_core_start`, the tune before the task is created, and the position, APRS and
satellite ticks outside the hold. Not re-verified: what each board's GPS setup does to the hardware, and that the held
FM receiver needs nothing from the skipped initializers. The first implementation step has to show that by test.

### Finding 5: UART counters, and `start()` as proof

**The counters are verified, kept.** The DM-36 uses the DM-32UV's input code. The byte and error counters run when the
buffer is full, and the DB25-D PRO's mic tap runs before the buffer write.

**`start()` proves nothing.** It returns true always, and the UART setup drops its format result
(`platform/hrc7000/uart.c:233-255`, `271-293`). The first draft's "if that fails, the radio starts normally" could
never happen. [Q5](#q5-the-cable-and-uart-readiness) replaces it. "Nothing answers" means the host port only: the
DB25-D PRO's mic keys are still decoded, and its first stage still offers its own UART handshake at every start
(`boot/db25d/boot.c:21-35`).

Re-checked: `uart.c`, both input files, the mic tap and the first stage. Second review: the separate PTT inputs of the
three STM32F4 boards (`boards/uv380_family/input_uvf.c:56-63`, `boards/md9600/input_md9600.c:119-124`).

### Finding 6: PTT path, and "a settled, clear receiver"

**The PTT path is verified, kept.** The test needs the physical key and the current arm token, checks frequency, level
and drive at key-up, and ends on release, inhibit, 30 s or the TX time-out.

**The clear receiver is conditional.** Section 3 now says so: with **busy channel lockout** off, a busy channel does not
refuse the test. The synthesizer lock check is separate. It needs `CONFIG_SYNTH_LOCK` and a frequency the radio can
receive, and section 3 gives the result without them. All three start-up guards stay: the PTT level read before the
first scan, the first scan itself, and the settled-high gate, which covers a case that the input engine can't see. The
first draft's "extended to every radio" is dropped: the input engine already does that everywhere.

Re-checked: `pa_menu_rx_deny`, `pa_menu_test_start`, `input_engine.c` and both line guards.

### Finding 7: restart, ARS and a failed exit

**The restart and the ARS bypass are verified, kept.** `crash_reboot` refuses without a restart hook and takes its
reason back if the hook returns. Both platforms switch the transmitter off before the reset. The restart does not call
`power_off`, so ARS is not deregistered (Owner).

**The failed exit is new work, not PR 599 behavior.** Today the restart job ignores the result of the settings save and
releases the radio if the restart returns (`core/ui/ui_svc_storage.c:2604-2615`). In 0.18:

- A failed settings save on leaving keeps calibration mode open and says so. The user can try again or turn the radio
  off.
- A restart that returns never gives the radio back to the channel. Calibration stays open and can't transmit
  ([Q3](#q3-a-restart-that-returns), Owner).

Re-checked: all of the above in the source. Not re-verified: how fast RF stops. That is a bench check.

### Finding 8: the shutdown wait

**Verified by the review; resolved in [section 5](#5-power-off-and-dmr-before-the-restart).** The radio core unkeys and
answers the shutdown itself, and a canceled automatic shutdown leaves calibration open and unkeyed.

Re-checked: `power_off` in `app.c`, the request, the busy flag and the cancel. Second review: the ARS state inside
`dmrDataService.c`. A reset drops the radio's own state only. The server's registration, and when it expires, is outside
the firmware.

### Finding 9: refusal inputs

**Verified by the review, with the omissions closed in [section 6](#6-checks-before-the-restart):**

| Omission | Answer |
|---|---|
| No critical battery check | Check 4, new in the calibration entry. Other transmit paths already ask (`radio_sm.c:2659-2665`, `2944-2952`) |
| "Nothing on the air" was not defined | Receiving does not refuse. Transmitting does, and so does the work on the radio core's list |
| The list does not cover every request on its way | The restarting gate of Q2 |
| No idle USB check | [Q7](#q7-an-idle-usb-connection): the USB connected signal is part of check 1 |
| "Can set its drive" was too weak | The same test as the menu row: level lookup, drive setter, valid number of levels |

Re-checked: the session helper, the radio core's list, the transmit guards and the menu row's test.

### Finding 10: flash

**Corrected in [section 7](#7-flash).** The DB25-D PRO has 125,364 bytes free, not 121,268: the first draft counted the
first stage as application. The single menu estimate is replaced by a measurement for each STM32F4 radio.

| Figure | Where it comes from |
|---|---|
| DM-32UV, 15,724 and 16,104 bytes | Two recorded pairs of different builds ([section 7](#7-flash)). They do not contradict each other |
| DM-32UV, 13,276 bytes | PR 599's own report. The size study repeats it and did not build it |
| 15,472 bytes (DM-32UV, maximal) and 13,096 bytes (an AnyTone build) | Withdrawn. No recorded pair, and AnyTone is out of scope |
| DM-1701, 6,944 and 6,868 bytes free | Two different measurements: an earlier review's, and the study's |

One gap stays: the DM-36 and DB25-D PRO menu cost is not measured. The implementation has to record on and off builds
with commit and toolchain for each radio.

Second review: the archived v0.16.1 images' lengths (811,432, 800,844 and 775,756 bytes), the first stage's 4,096 bytes,
the three STM32F4 images, and the hotspot images' free space (178,360 to 184,384 bytes on the STM32F4 radios). It also
compared section 7's table with the size study. No build was repeated for this record.

### Finding 11: boot loops and a mark left set

**Resolved in [section 1](#1-the-trigger):** arming is read back, clearing is read back before anything can arm the
transmitter, and a failed clear starts normally with no retry. A mark that can't be cleared is seen again at every start
and gives a normal start each time, so there is no loop.

**Taking the mark back can fail too,** after a restart that returns or an arm that does not read back. Revision 2 did
not cover it. Section 1 now writes 0, reads it back and tells the user when that fails. The worst result is one start
that stops at the first page.

The DB25-D PRO's first stage runs before `B` is read. It delays the start, and a host that answers its handshake can
hold the radio there. `B` then stays until the application starts, and the first page's OK covers that case too.

The tests in section 8 put a fault before and after the clear, and after a failed take-back. Re-checked: `crash_init`
clears the word and `crash_why_undo` takes it back, both without a readback today. Not re-verified: how long the first
stage's window lasts on a radio.

### Finding 12: a failed calibration boot

**Resolved in the design. It needs new result interfaces,** so "unchanged" in revision 2 was wrong. The normal start
ignores most of these results today, and several functions can't tell the cases apart:

| Function | What it says today | What the calibration start needs |
|---|---|---|
| `storage_ready()` (`core/storage/storage.c:437-440`) | The flash is configured and the area is ours | Also the journal replay's result. `replay()` returns nothing and can leave its work for the next start (`storage.c:253-285`) |
| `codeplug_init()` (`core/codeplug/codeplug.c:564-608`) | The built-in codeplug for a blank area and for another firmware's codeplug | Blank, foreign, loaded or read error, as below |
| The codeplug migration (`codeplug.c:1253-1315`) | "None" also when there was a codeplug it could not use | None needed, done or failed, and the result of the settings write after it |
| `settings_flush()` (`core/settings/settings.c:962-992`) | Success without a write when nothing has changed | A save that always writes a record and reads it back |
| The board radio's initializer (`hal/hal_radio.h:60`) | Nothing | Started or failed |
| The start of the radio core, input and UI | Nothing, or a result nobody checks | Started or not |

**"Read error" covers a partial index.** Today a failed read of a channel bank or record only leaves those channels out,
and a failed read of the zone tables or a zone record only leaves zones out (`codeplug.c:455-509`). `codeplug_init()`
can then return a codeplug that looks usable, or the built-in one as if the area were blank. So:

- If any flash read fails while the codeplug is indexed, the result is "read error". This includes the reads that look
  for another firmware's codeplug (`codeplug.c:515-546`).
- "Read error" comes before the other three results, whatever was found.

The normal start keeps its behavior. It may ignore the new results as it does now.

| Step | Accepted | Otherwise |
|---|---|---|
| Storage | Ours and writable, with the journal's result "nothing to do" or "recovered" | Normal start |
| Settings (`core/settings/settings.h:831-836`) | `SETTINGS_LOADED`, `SETTINGS_UPGRADED` | Normal start for defaults, RAM only and foreign data. A new radio may have no saved record yet, so check 6 of the entry writes one even when no setting has changed |
| Codeplug | One that loads, the built-in one over a blank area, or an empty one. Slots and limits do not come from channels | Normal start for a foreign codeplug, because the user has to deal with it first, and for any read error, a partial index included |
| Codeplug migration | None needed, or done and its settings written | Normal start if either fails |
| UART setup, shared-line radios | Reads back right (Q5) | Normal start |
| Stored frequency, MD-UV380 | Valid (Q8) | Normal start |
| Board radio's initializer | Reports "started" | **Restart with reason `F`**, before the radio core starts |
| Radio core start | Initialized, and its task created | Restart with reason `F` |
| Input or UI task | Created | Restart with reason `F` |

The line between the two results is the board radio's initializer. Every check above it in the table runs first. Until
then nothing of calibration has begun, so the start continues as a normal one. From the initializer on, the radio's
chips may be partly set up, or the radio may be partly in calibration mode, and only a clean restart is safe. Reason `F`
can't lead back to calibration, so this can't loop. The normal start that follows runs the initializer again, and treats
its result as today.

A board whose chips give no sign of a failed setup reports "started". The implementation has to say for each radio what
its initializer can detect.

**If that restart returns,** the radio stays where it is, unkeyed and with the test never armed. The radio core, input
and UI that have not started stay off. If the screen works, it says "Turn the radio off and on", drawn without the UI
task if that task is not running. The housekeeping loop still runs, so the power switch works, and switching off does
not wait for a radio core that never started. The mark was cleared at the start, so the next start is normal.

**The user sees** "Calibration could not start" on the normal screen. Reason `F` is separate from the ordinary exit's
`A`, so a normal exit never shows this message, and a report shows which one happened. If the start continued as a
normal one, the message can add the failed step. After a restart with `F`, the step itself is lost.

**The crash record and the safe start stay.** Calibration mode does not mark an unread crash record as read. The safe
start after a crash is decided from the unread record, so the normal start after calibration decides it again. The safe
start after a watchdog reset lasts one start only; it can't be lost here, because a start with that cause does not
enter calibration on a chip that reports it.

Re-checked: every function in the first table except the migration and the start functions, and that `app.c` does not
check the radio core or its task. Second review: those two.

### Finding 13: power loss during Save, Clear or Undo

**The stored data is resolved.** One save writes every page, the last first and page 0 last. Page 0's commit is the
boundary (`core/settings/settings.c:915-960`):

| Supply lost | The next start loads |
|---|---|
| Before page 0's commit is complete | The whole previous set: slots and Undo |
| After it | The whole new set, even if the screen never said so |

The slots and Undo are in the same set, so they can't come from two different saves. Each record is read back after its
commit word. A Clear of the last slot still writes the slot and Undo pages while there is something to undo. On the
MD-UV380 there is no Undo page, and the rule is the same.

**The first draft was wrong that the screen never reports a save after a switch-off begins.** The loop runs storage
jobs before it checks the switch.

What the user is told is [Q4](#q4-power-lost-during-save-clear-or-undo) (Owner): "Keep the radio on" during the write,
and the result only after the readback. A restart waits until the write is done *and* the screen has taken its result.
The job keeps that result until then, so a full event queue can't lose it
([section 6](#6-checks-before-the-restart)). Re-checked: the save order, the readback, the last-slot case, the loop
order, the busy bit that clears first, and the event queue's refusal. Not re-verified: a real supply cut on a radio.

### Finding 14: TFTP and restart admission

**The TFTP part of the entry is resolved in the design.** Facts, re-checked in the source:

- PPP's end resets the host mode and leaves the transfer open.
- A packet that could not be sent is tried again ahead of the time-out, so a transfer whose link is gone never ends.
- `tftp_codeplug_writing()` knows only the codeplug file.
- A codeplug commit writes a record, then copies the staged sectors over the active codeplug one at a time. The next
  start resumes that copy (`core/net/tftp_codeplug.c:412-474`, `508-537`, and for CPS Fast
  `core/cps/cps_fast.c:838-858`, `874-904`). The decision below ends this.
- A contact database write erases the old database as data arrives, and becomes valid only at its last step.

Requirements:

| Requirement | Why |
|---|---|
| One TFTP question, "is a write open or being finished", for both files and any link. CPS Fast has its own (`cps_fast_busy()`), and CPS needs one for its check and switch | Check 2 asks all three |
| The end of a link, PPP or USB network, ends its transfer, as the table below says. The time-out also counts while a send is failing | Else a lost link refuses calibration until the radio is turned off |
| The last check asks "is another job waiting", not `storage_job_busy()` | The restart runs as a storage job, so that function is always true there (`core/storage/storage.c:705-714`) |

**An incomplete write is discarded** (Owner, e6614). This replaces the resume, the commit record and all the rules that
earlier revisions built on them:

| Rule | Detail |
|---|---|
| A reset before a codeplug write is complete | The write is discarded, whatever caused the reset. The active codeplug stays as it was |
| A reset before a contact database write is complete | The write is discarded. The active codeplug stays. The old database is gone, because the write erases it first, so the radio has no database until it is sent again |
| The next start | A normal start or a calibration start, as if there had been no write. Nothing is resumed or repaired, and there is no message |
| A new upload | Always starts from the beginning. No record exists, so nothing left over can block it. A write that is running now still does |
| A commit record from older firmware | Ignored. The next codeplug write erases it |

**Every codeplug write goes to a second area, and one small flash write switches to it** (Owner, e6623). This holds
for staged and direct writes: TFTP, CPS Fast and CPS, on every radio, the DM-32UV and DM-36 included. No codeplug
write from a host changes the active codeplug. Today's code does: the staged copy, direct CPS Fast and CPS all write
over it, so a reset in the middle leaves a mix of old and new. The decision matches item 195. Voice packs, themes and
the contact database are not part of the codeplug and keep their own areas and rules.

| Step | What happens |
|---|---|
| 1. Receive | The data goes to the second area. A host that sends only part of the codeplug, as CPS Fast and CPS can, gets the rest copied there from the active codeplug |
| 2. Check | The whole new codeplug is read back and checked there. If the check fails, the write is discarded |
| 3. Switch | **One small flash write, with its own check value, makes the new area the active one.** Before it is complete, the old codeplug is active. After it, the new one is |

A direct write has no staging step, so its session has to say when the write is complete. Proposed:

| Path | Complete: check, then switch | Not complete: discarded |
|---|---|---|
| TFTP | The last block has arrived | The link ends, a time-out, an error |
| CPS Fast, staged and direct | COMMIT | ABORT, the session time-out, the link ends |
| CPS | The tool closes the session (`C 5`), or asks for the reboot (`C 6 0`, `C 6 1`). The switch comes before the reboot | The 10 s time-out without a close (`docs/spec/cps-protocol.md`), the link ends |

Until the switch, reads in the same session return the new data, so a tool can still verify what it wrote. The rest of
the radio uses the active codeplug. CPS has no message that says "this is everything": a tool that closes the session
after only part of its data is taken as complete, if the check passes.

The mark that step 3 writes says which area is active. It is not a recovery record: it never describes unfinished work,
and a torn mark counts as not written. If the marks can't be read, the codeplug's result is "read error"
([finding 12](#finding-12-a-failed-calibration-boot)).

A codeplug write that completes ends "Use anyway", as today. A reset right after the switch must not lose that, so the
choice has to belong to the codeplug it was made for.

**Still to be designed and measured.** None of these points changes the decision:

| Open point | State |
|---|---|
| Where the second area goes on the DM-32UV and DM-36 | Their flash maps have no staging area today (`boards/dm32/board.c:168-197`, `boards/dm36/board.c:28-46`). The room has to come from another range, such as the contact database's or the one reserved for the native codeplug. Not chosen |
| Room on the other radios | The staging area holds 244 or 256 KB, and a TFTP codeplug write stages about 127 KB. Whether both areas fit there for every kind of write is not checked |
| Code size | Not measured, on any radio. It is in every image, so it also takes from the DM-1701's 1,976 bytes, together with the boot mode ([Cost](#7-flash)) |
| Readers and editors of the codeplug | Each one has to follow the active area. An edit on the radio while a host write is open must be refused, or the switch would lose it |
| Older firmware | It knows only the first area. After a downgrade it would show an old codeplug if the second area was active. Not solved |

The sector journal stays (`core/storage/storage.c:253-285`). It protects the rewrite of a single sector, for settings
and codeplug edits, and it does not resume an upload. A setting or an edit made on the radio still uses it.

**What the end of a link does.** Today's abort callback leaves the write open once the commit record is written, and
nothing carries it on (`core/net/tftp_codeplug.c:476-481`). With no copy into the active codeplug, a transfer can end at
any point. The table holds for TFTP, CPS Fast and CPS, staged and direct:

| Transfer, when its link ends | Result | The calibration entry |
|---|---|---|
| Codeplug, before the switch | The transfer ends and is discarded. The active codeplug stays | Free again |
| Codeplug, after the switch, final acknowledgment not sent | The new codeplug is complete and active. Only the reply is lost | Free again |
| Contact database, not complete | The transfer ends and is discarded. The database is marked as not valid and has to be sent again | Free again |
| Contact database, complete, final acknowledgment not sent | The data is complete and stays valid. Only the reply is lost | Free again |

A flash error before the switch has the same result as a lost link, and a host that is still connected gets the error.

A write that is really still running always refuses the entry. The tests cover both files over both links, and the step
from queued work to the last check to the gate.

**The admission race is resolved by the gate of [Q2](#q2-the-gap-between-the-last-check-and-the-reset),** and
[Q3](#q3-a-restart-that-returns) says what is released. Re-checked: the codeplug commit, its abort, its resume and its
open, the same parts of CPS Fast, and the contact database's first and last steps. Not re-verified: every caller that
can start a flash write outside the storage job. The implementation has to list them, because each one needs the gate.

### Finding 15: cable and PTT

**What the checks can prove:**

| Transport | The entry check proves | It can't prove |
|---|---|---|
| Serial cable | No session is open | That the cable is unplugged. There is no signal for it |
| USB | No session is open, and no program has the port open | That the plug is out |

Resolved: the notice comes twice, before the restart and before any page that can transmit (section 4). The owner
accepts what the checks can't prove (Q7). The statement about cable data is corrected: the gate acts on received timing
and framing errors, and it does not filter every malformed byte.

The attended test, on each shared-line radio, on the Adjust page with a dummy load or with the transmitter inhibited,
has to show:

| Case | Expected |
|---|---|
| A proper PTT press and release | One test, ends on release |
| PTT or the line low from power-on | Nothing until it has gone high |
| Quiet low after that | Reads as PTT, and ends at 30 s or the TX time-out. Recorded as the known limit |
| Good bytes, and bursts of malformed or late bytes | No test |
| A break or a malformed byte, then a quiet low line | Reads as PTT, the same known limit |
| More bytes than the buffer holds | No test |
| The DB25-D PRO's two mic inputs: the shared line and the separate PTT pin | Each keys on its own, neither keys on the other's data |
| UART setup reads back wrong, forced in a test build | Normal start with a message. The test is never armed |

The host port's readiness is [Q5](#q5-the-cable-and-uart-readiness). Re-checked: the shared-line gate, the plug guard,
the USB connected signal and `docs/spec/gotchas.md` 16.2, 16.3 and 16.5. Do not provoke the latched line of 16.5 on
purpose more than needed: it draws current.

### Finding 16: radios over the normal image budget

**The image path is resolved by the owner's choices** (section 7), as far as the menu prototype shows: the boot mode's
size is not measured. All three STM32F4 radios keep the menu in the normal image, so the first draft's hotspot image
route is dropped. Each radio still needs exact on and off sizes and a stack check for its default, maximal and hotspot
images.

**The slots are resolved by [Q6](#q6-the-fourth-slot),** both their number and what they cover. Two things differ
between images today, not one:

| Image | Slots kept | A slot applies to | Undo |
|---|---|---|---|
| PR 599 with the menu | Four | Its 10 MHz block | Kept |
| PR 599 without the menu | The first three. Its next settings save writes only three | Its exact frequency only | Dropped at that save |
| Released 0.16 line | Three. It refuses a four-slot page and then uses no slot at all | Its exact frequency only | None |

A user can meet this by installing the hotspot image or an older version.

**Transmit limits without AM receive and broadcast FM.** The normal images of the DM-1701, MD-UV380, MD-9600 and DB25-D
PRO leave those features out, and so does the hotspot image (`config/crucible-variants/hotspot.mk:25-40`). The transmit
guard then has no AM or broadcast check (`radio_sm.c:2785-2805`) and relies on the band table. Calibration must refuse
those frequencies in every image, so the implementation either builds the two frequency tests with the menu or proves
for each board, by a host test, that the band table refuses them.

Re-checked: the slot layouts, both matching rules (`core/settings/settings.c:1083-1109`), the exact length test and the
exact match in `releases/0.16`, and the switches. Not re-verified: each board's band table.

## The owner's answers

The owner answered Q1 to Q8 on 2026-12-24 (item 134, e6567 for Q1, Q2, Q3, Q5 and Q8, e6572 for Q4, Q6 and Q7, and
e6580 for what a slot covers in Q6). Two later decisions, e6614 and e6623, are in finding 14. Each entry gives
the answer, what it does not cover, and the options not taken.

### Q1. The handoff: what may start calibration?

**Answer: reason `B`, and an OK on the first page before anything else.**

On the HR_C7000 the radio can't tell a watchdog or reset pin from its own restart while `B` is set. The OK does not
prove why the radio started. It limits what a wrong start can do: the user sees one page, nothing can transmit, and Back
restarts the radio normally. This also covers a mark that stayed after a failed take-back (section 1).

The same page carries the second notice to unplug the cable. One OK serves both.

| Not taken | Why |
|---|---|
| Reason `B` alone | A wrong start would open the menu itself |
| A second kept word with a check value | It finds a damaged mark, not the cause of the reset. More kept memory and platform code |

### Q2. The gap between the last check and the reset

**Answer: a short restarting gate that refuses transmit, host and flash entry.**
[Section 6](#6-checks-before-the-restart) has its rules. The gate closes before the last checks, covers work
taken earlier, and is asked under one lock.

It protects this restart only. Other restarts, such as the debug link's, stay as they are.

| Not taken | Why |
|---|---|
| Check again and accept the rest | A write that starts in the gap is cut |
| Stop the host task or the scheduler | Not a simple choice next to the gate. With only the host task stopped, the radio and the keys go on. A stopped task may hold a lock the save needs. Either way needs its own proof |

### Q3. A restart that returns

**Answer: carry on where it was, with a message.** `crash_reboot` can return when the platform refuses the restart. It
should not happen; the radio needs a defined state if it does.

| Restart | What the radio does | Message |
|---|---|---|
| Entry (`B`) | The mark and the stored frequency are taken back, the gate opens, and the radio works on | "Calibration can't start" |
| Leaving (`A`) | Calibration stays open and can't transmit. Back tries the restart again | "The radio can't restart. Turn the radio off and on" |
| Failed calibration start (`F`) | The radio stays unkeyed, and the test is never armed ([finding 12](#finding-12-a-failed-calibration-boot)) | "Turn the radio off and on" |

| Not taken | Why |
|---|---|
| Always hold | Takes a working radio away on entry |
| Let the watchdog reset the radio | A starved watchdog alone does not switch the transmitter off or protect a flash write first. It would need that work on each platform, and an answer for a watchdog that is not running |

### Q4. Power lost during Save, Clear or Undo

**Answer: the screen says "Keep the radio on", and the result shows only after the readback.**

The stored set is always whole, old or new ([finding 13](#finding-13-power-loss-during-save-clear-or-undo)). After a
power loss the radio does not say which one it kept. The user opens the slot to see it, and the usage guide has to say
so.

| Not taken | Why |
|---|---|
| A notice at the next start | A "write started" mark can't tell a power loss before page 0's commit from one after it. The notice would need a mark tied to the saved set, and a way to clear it |
| Refuse Save, Clear and Undo at low battery | A battery rule that could be added to any answer. It does not help when the battery is pulled |

### Q5. The cable and UART readiness

**Answer: read the UART's setup back. If it is wrong, start normally.** This applies to the shared-line radios (DM-32UV,
DM-36 and DB25-D PRO). The readback covers the format, the receive interrupt and its handler, and needs a new platform
interface.

It proves the setup. It does not prove that a byte would arrive, and it does not find an idle cable.

| Not taken | Why |
|---|---|
| The unplug notice only | A dead receiver would go unnoticed, and a cable left in could key a test |
| Also wait for a high line on each Adjust page | Not asked for. The start's settled-high guard stays |

### Q6. The fourth slot

**Answer: every 0.18 image stores and uses four slots, and a saved slot covers its whole 10 MHz block on every radio.**
This applies to images with and without the menu, the hotspot image among them, on each radio that has calibration slots. The AnyTone radios have slots but do not get the menu.

| Rule | Detail |
|---|---|
| Kept | Four slots, in the same page layout in every image of a radio |
| Used | A slot gives the same power in every image of a radio. It covers its whole 10 MHz block on every radio (Owner, e6580), by ADR 017's block rule: the slot on the exact frequency first, else the slot whose 10 MHz block holds it. Exact matching in the images without the menu would not be "using" the slot as the user set it |
| Undo | An image without the menu writes the Undo page back unchanged. If something in that image changes a slot, the same settings save also drops that slot's Undo and every other Undo's reference to that slot, as below |
| MD-UV380 | Four slots and no Undo page in every image. It has no references to clear |

**Why other Undo entries change too.** An Undo entry can name another slot as a *peer*: an old slot in the same block
that has not changed since. The peer reference lets that Undo put the pair back (`core/settings/settings.c:1149-1167`).

- After a change of the peer's drive, or a move inside the block, the reference would allow an Undo that it no longer
  describes.
- After the peer is cleared or moved out of the block, the reference no longer fits the slots. The loader then rejects
  the whole set, all slots with it (`settings.c:543-562`, `682-689`).

So a change of slot *n* in an image without the menu does this in one save: it writes the slot, clears slot *n*'s Undo
with that entry's own references, and clears the reference to slot *n* in every other entry. The other entries keep
their values. They can still be undone, unless another slot now holds the block. If the save fails, all of it goes
back. A save that changes no slot leaves the page as it is, references included. The menu's own store already clears
references this way (`settings.c:1214`).

**This amends ADR 017 D8,** which gives four slots and block matching to the DM-32UV only and leaves the other radios on
three slots and exact frequencies. The DM-32UV keeps its rule, and the other radios now get the same one. The effect on
slots users already have:

- **A slot saved for one frequency starts to apply to its whole 10 MHz block.** A slot on 146.000 MHz then also sets the
  power at 144.300 MHz. The release notes and the usage guide have to say so.
- **Exception: old slots that share a block.** The 0.16 line allows up to three slots in one block, on different
  frequencies. While more than one slot remains in a block, each covers its exact frequency only. Any other frequency
  there gets the normal drive. When one slot remains, it covers the block. With three, the user has to clear two. PR 599
  already matches this way (`core/settings/settings.c:1086-1101`). [Q8](#q8-the-frequency-on-the-md-uv380) says what the
  MD-UV380 opens.

**Going back to a released version still loses slots.** The 0.16 line refuses a four-slot page, so no slot applies, and
its next save drops slot 4 and Undo with the rest. The usage guide should say to save the JSON file first (ADR 017).

The cost in images without the menu, in flash and RAM, is not measured.

| Not taken | Why |
|---|---|
| Keep four, use three in images without the menu | The fourth slot would have no effect there, and the user would have to be told |
| Slots that cover only the exact saved frequency | Four slots would serve four frequencies. The owner chose the block rule (e6580) |
| Three slots everywhere | Matches the 0.16 line's page, but 0.16 would still apply them to exact frequencies only. One slot fewer, and slot 4 of the 0.15.10 menu build would need a rule |

### Q7. An idle USB connection

**Answer: sessions, plus the USB connected signal where there is one.** Check 1 uses that signal on the DM-1701,
MD-UV380 and MD-9600.

The owner's rule is that a connected computer refuses the entry. With this answer the owner accepts how far a check can
go:

| Radio's port | Refused | Not noticed |
|---|---|---|
| USB | A session, or a program that has the port open (`drivers/usb/usb_device.c:364-372`) | A computer plugged in with no program on the port |
| Serial cable | A session | A cable with nothing talking on it. There is no signal for it |

The two notices to unplug the cable stand in for the rest.

| Not taken | Why |
|---|---|
| Sessions only | Misses an open but silent program on three radios |
| The state of the USB bus itself, which the second review named: configured and not suspended, as the USB network's link check has it (`drivers/usb/usb_ncm.c:69-74`) | Would also find a computer with no program on the port. The configured state alone can stay true after the plug is pulled. With the suspend check the radio sees that the bus is down, but can't tell a pulled plug from a computer that sleeps. It can be added later if the signal proves too weak |

### Q8. The frequency on the MD-UV380

**Answer: the entry stores the channel's transmit frequency across the restart. The six cuts stay.**

| Rule | Detail |
|---|---|
| Source | The transmit frequency of the active channel or VFO, as ADR 017 has it for a new slot |
| No frequency, or one the radio can't transmit on | The entry is refused: "The radio can't transmit there" |
| Where it is kept | Next to the reason, in the same memory. It belongs to that one restart: armed with `B`, read back with it, and cleared with it on every path |
| Checked again at the start | With the same band and limit checks. If it fails, the radio starts normally. There is no default frequency |
| Use | It opens a slot or gives a new slot its frequency, as the next table says. For another frequency, the user leaves, picks another channel and enters again |

After the first page's OK, the slots in the stored frequency's 10 MHz block decide:

| Slots in that block | What opens |
|---|---|
| One slot is on the exact frequency, alone or with others | That slot |
| One slot, on another frequency | That slot. It covers the block |
| More than one, none on the exact frequency | **The slot list. No slot is opened and no new slot can be made,** because a block takes no new slot while it holds one. The message is "This 10 MHz block has more than one slot. Clear all but one" |
| None, and a slot is free | A new slot on the stored frequency |
| None, and all four slots are used | The slot list. The user has to clear a slot first |

From the slot list the user can open any saved slot. Its test uses that slot's own frequency, as in section 3, not the
stored one. When a Clear changes which row applies, the new row applies at once, with no restart. A Clear can't be
undone on this radio, so the page that asks before it stays.

It costs another kept word. The implementation has to check that both platforms have room for it next to the reason.

| Not taken | Why |
|---|---|
| Keep the typed frequency | Would reopen the choice of six cuts, and would need a measurement of the chosen build |
| A list of channels in calibration mode | New code that checks channels, likely more than the cut saves |

### Smaller points

| Point | Proposed |
|---|---|
| Should calibration mode leave by itself after a long idle time? | No. It stays until the user leaves or the radio switches off |
| What if the boot mode does not fit in the DM-1701's 1,976 bytes? | Back to the owner with measured sizes. The first candidate is the `pacal.*` debug link keys, which nothing can read in this mode |

## Alternatives

| Alternative | Why not |
|---|---|
| Keep PR 599 and add each missing check | Every review found another path |
| Park the host task while the menu is open | Eight findings, each needing more handover code |
| Key held at power-on | Hard to discover, needs a free key on each radio. The reason byte could support it later |
| Separate calibration firmware | An extra install |
| The menu only in the STM32F4 radios' hotspot image (first draft) | The menu prototype fits their normal images; the boot mode is not measured. Changing images would be one more step for the user |

## Not checked

| Claim | State |
|---|---|
| Nothing above has run on a radio | True for the whole record |
| The reason byte survives the restart | `docs/spec/crash-log.md` section 6 records it for bench radios of both families. A comment in `platform/hrc7000/crash_hrc.c:6-8` still says unverified. Not confirmed for each radio in scope |
| STM32F4 sizes, shrinks, flags and cuts | From the size study of 2026-12-24 (item 134). Every build passed the stack check. Cuts 4 to 6 gave one compiler warning, an unused function, which a real change has to remove. The shared store prototype left out the optional DMR IP entry, which a real change has to keep. The prototypes with the flags or the cuts were not host tested, the full CI did not run, and the setting for boards without a free drive range was not host tested |
| Menu size on the DM-32UV, DM-36 and DB25-D PRO | The DM-32UV has two recorded pairs of earlier builds. The other two are not measured |
| That all six radios can hold the menu | A target. No image with the boot mode has been built |
| Size of the boot mode, of four slots in images without the menu, of the stored frequency, and of 0.18's code since the study's base | Not measured |
| v0.16.1 image sizes and hotspot free space | The second review checked the archived files. Not read again here |
| Size and flash layout of the second area and the switch in finding 14 | Not measured or designed in detail. On the DM-32UV and DM-36, the place in the flash is not chosen |
| Timing, stack use and audio with the compiler flags | Needs a check on each radio that gets them |
| A transmission stops at once on a restart | Both platforms' code switches the transmitter off first. The time is a bench check |
| `core/app/watchdog.c`, `dmrDataService.c`, the codeplug migration, and the STM32F4 boards' PTT inputs | From the second review, not read again here |
| Audio path or GPS module that needs its own gate | Not checked |
| How far the power drifts across a 10 MHz block with one drive, on the radios other than the DM-32UV | Not measured |
| Drive limits and calibration on the DM-36, DB25-D PRO and STM32F4 radios | Not checked |
