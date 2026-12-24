<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 018. Power calibration as a boot mode: the menu restarts the radio into it, and leaving restarts it normally

| | |
|---|---|
| Status | Proposed; targets 0.18. No code written, nothing built or tested for this record |
| Date | 2026-12-24, revision 2: the owner's choices after the size study, and the 16 findings of the review |
| Decides | How the radio enters, runs and leaves power calibration. Item 134 |
| Amends | ADR 017 (power calibration on the radio): how its menu opens, and its radio phases. Its steps, slots, bounds and JSON file backup stay, except the parts cut on the MD-UV380 |

"Owner" marks a decision by the owner. Everything else is this record's proposal. Questions Q1 to Q8 are
[open for the owner](#open-questions-for-the-owner); a recommendation there is not a decision.

Code references are to PR 599's head, `e4ce11bcd`, which this branch contains. Line numbers will move.
[Not checked](#not-checked) lists what this record takes from a report or has not verified.

## Summary

- **Settings > Advanced > Power calibration** checks that the radio is free, then restarts it.
- The restart carries a one-shot mark in memory that survives a reset. The next start reads it, clears it and comes up
  in calibration mode.
- Calibration mode never starts the host task and never puts the radio core in normal operation. No running service has
  to be paused or handed over.
- Leaving always restarts the radio normally.
- All six non-AnyTone radios can hold the menu. The three STM32F4 radios need shorter code, and two of them also need
  compiler size flags. The MD-UV380 loses six parts of the menu, Undo among them ([section 7](#7-flash)).

**Eight questions need the owner.** Q1 to Q5 change the design of the start, the restart, Save and the cable check, so
they come before code. Q6 comes before any image without the menu can follow one with it.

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
| MD-UV380 | Keeps calibration, with all six menu parts cut: 3,564 bytes spare | revision brief |
| DM-1701 | No cuts: 1,976 bytes spare | revision brief |
| MD-9600 | No change. It fits | revision brief |

**One conflict, settled by the exception above.** The study's six parts include Undo. Cutting all six means the
MD-UV380 has Save and Clear but no Undo, so on that radio a Save or a Clear can't be taken back.

An earlier idea, a key held at power-on (e6390), is not in the later direction (e6402). This record leaves it out.

## Decision

### 1. The trigger

**Use the restart reason that the crash log already keeps.** `crash_boot_t.soft` holds a tag and one reason byte in
memory that survives a reset (`hal/hal_crash.h:77-90`). `crash_reboot` sets the reason, restarts, and takes the reason
back if the restart returns (`core/crash/crash.c:185-193`). Add one reason:

| Reason | Letter | Meaning |
|---|---|---|
| `CRASH_WHY_CALIBRATION` (exists, `hal/hal_crash.h:136`) | `A` | Leaving calibration. The next start is normal |
| `CRASH_WHY_CALIBRATION_ENTER` (new) | `B` (unused today) | The next start is calibration mode |

The start already does most of the rest. `app_start` calls `crash_init` before it creates the first task
(`core/app/app.c:178-184`). `crash_init` reads the reason and then sets the word to 0 (`core/crash/crash.c:110`,
`118-123`). If the clear works, the mark works for one start only.

| Existing mechanism | Survives | Verdict |
|---|---|---|
| Restart reason | A reset | **Use it.** Shared by all platforms, already cleared at each start. [Q1](#q1-the-handoff-what-may-start-calibration) decides whether it needs a second proof |
| ROM DFU flag in an RTC backup register (`platform/stm32f4/sysboot.c:109-136`) | A reset | No. STM32F4 only |
| Settings store | A power loss | No. A radio switched off in calibration would come back in it |

**The start enters calibration mode only when all of these hold.** Otherwise it starts normally.

| Check | Why |
|---|---|
| The restart cause is `software` and the reason is `B` | The user asked for it. This does **not** exclude every watchdog or pin reset ([finding 2](#finding-2-a-watchdog-power-on-or-crash-never-enters)) |
| The word reads 0 after it is cleared, by a volatile read | New check, as the DFU flag does. Memory that can't be cleared must not loop into calibration |
| The image has the menu, and the board has a level lookup, a drive setter and a valid number of power levels | The same test as the menu row (`core/ui/ui_svc_radio.c:333-335`) |
| Storage, settings and codeplug pass the tests in [finding 12](#finding-12-a-failed-calibration-boot) | The slots and the limits come from them |

What happens to the mark in each case:

| Case | Result |
|---|---|
| No retained memory, or `CONFIG_CRASH_LOG` off (`core/crash/crash.h:62-77`) | No reason can be kept. The menu depends on that switch and is not built without it. With no memory at run time, the entry is refused |
| Arming fails: `B` does not read back | The radio does not restart. A message says calibration can't start |
| The restart returns | The reason is taken back. [Q3](#q3-a-restart-that-returns) decides the rest |
| A reset before the start reads `B` | `B` stays, so the next start that gets that far may be calibration. [Q1](#q1-the-handoff-what-may-start-calibration) |
| Clearing fails | Normal start, no retry |
| Any reset after the clear | Normal start |
| A crash in calibration mode | Reason `C` (`core/crash/crash_capture.c:99`), so a normal start |

### 2. What runs in calibration mode

The start stays on one path (`core/app/app.c:101-163`) and branches in two places: the radio core's initialization, and
the host link.

| Part | Calibration mode | How |
|---|---|---|
| Board, display, keys, storage, settings, codeplug | Runs | Unchanged, including the resume of an interrupted codeplug write (`app.c:109-129`) |
| UI | Runs, opens on the calibration screen | No home screen, no other menu |
| Radio core | Its own initialization path, then held for calibration | [Below](#the-radio-cores-calibration-path) |
| Housekeeping loop | Runs | Saves settings, runs storage jobs, watches the power switch (`app.c:165-175`) |
| Watchdog, crash log, battery | Run | The stall check needs a first pass of the host loop, which never comes (`docs/spec/crash-log.md` 1.1.1) |
| Host UART receiver | Runs on the shared-line radios | [Section 4](#4-the-cable) |

**Save, Clear and Undo** use PR 599's storage job (`core/ui/ui_svc_storage.c:2508-2583`): one write at a time on the
housekeeping task, and the screen waits for the result. File backup and restore need a computer, so they stay in normal
mode (ADR 017).

**What does not start:**

| Part | How it is kept off |
|---|---|
| Debug link, CPS, CPS Fast, update loader, hotspot, TNC, PPP, network, SNMP, TFTP, DMR IP gateway, network APRS | `hostlink_start` is not called. It creates the one task they all run in (`core/hostlink/hostlink.c:754-946`). `cps_openfw_start` is not called either |
| USB | Its task is created by the host port's `start()` (`drivers/usb/usb_device.c:350-362`), which is not called |
| DMR data, ARS, texts, emergency, trunking, scan, roaming, CW ID | The radio core returns early while the menu holds it (`core/radio/radio_sm.c:15713-15725`, `16281-16283`), and the calibration path does not initialize them |
| APRS over RF, position | **New gate.** `position_tick` and `aprs_rf_retry_tick` run before that return (`radio_sm.c:16269-16274`) |
| Satellite tracking | **New gate.** `radio_task.c:409-414` and `477` handle it outside the menu's request filter |
| Saved channel, VFO or mode | **New path.** `radio_sm_init` tunes it before the radio task exists |

DMR data, scan, APRS and satellite share the radio task. "Does not start" means one flag fixed for the whole boot, not
a missing task. The voice modem's own task may exist, but no digital mode is started.

#### The radio core's calibration path

A hold set when the radio task starts comes too late. `radio_core_start` calls `radio_sm_init`, which clears the state
object, restores the VFOs, initializes DMR and the other modes, selects the saved channel and tunes it, all before the
task is created. So:

1. The start stores the calibration choice outside the state object, as `radio_core_safe_start` does
   (`app.c:141-143`). The `memset` in `radio_sm_init` then can't erase it.
2. `radio_sm_init` reads it right after its `memset` and takes the calibration path before the first tune.
3. That path runs only this list, and anything added to it needs a reason:

| Initialized | Skipped |
|---|---|
| State defaults, settings preferences the test uses (busy channel lockout, TX time-out, limits) | VFO restore, channel, zone and scan selection |
| The FM receiver and transmitter, held and muted on the first slot's frequency, or on the board's default calibration frequency when no slot is set | DMR calls and data, NXDN, YSF, M17, D-STAR, P25 |
| Battery reading, PTT state, the menu hold | Position, APRS, satellite, trunking, roaming |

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
| Synthesizer lock, on a radio with that check | The same function | Stays, whatever the lockout setting is |
| Drive limits per level | `radio_sm.c:2812-2817` | Stays |
| Test ends on release, after 30 s, or at the TX time-out if shorter | `radio_sm.c:12836-12839` | Stays |
| A press counts only for the level on screen when it was read | `radio_sm.c:12817-12822` | Stays. Paging still happens in this mode |
| A key held at the first key scan does nothing until released | Every radio (`core/input/input_engine.c:40-59`) | Stays |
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
- No part of the application reads or answers the bytes. The counters still run when the receive buffer is full
  (`platform/hrc7000/uart.c:199-209`).
- The DB25-D PRO's hand mic keys arrive on the same line and are decoded in the receive interrupt
  (`boards/db25d/mic_db25d.c:14-21`). They also need the port started, and nothing else. A second, separate mic PTT pin
  has its own settled-high guard.
- `start()` always reports success, so its result proves nothing. [Q5](#q5-the-cable-and-uart-readiness) decides what
  does.

The other radios in scope use USB as the host port (`boards/dm1701/board.c:190`, `boards/mduv380/board.c:226`,
`boards/md9600/board.c:188`), and PTT is a separate input. Their port is not started, so a computer sees no device.

| Cable case in calibration mode, shared line | Result |
|---|---|
| Good bytes arriving at the normal rate | Filtered, no PTT |
| Malformed bytes, or bytes that arrive late | The gate acts on timing and framing errors, not on "data" as such. It is built to filter them, and the attended test has to show it |
| Line already low at the start | No PTT until it has gone high |
| Line pulled low after that, with no data | **Reads as PTT.** On the Adjust page it sends a test, until 30 s or the TX time-out |

The last case exists today, and software can't tell it from a finger. **The page before the restart and the first
calibration page both say to unplug the cable.** The second notice needs an OK before any page that can transmit.

### 5. Power off, and DMR before the restart

| Case | Behavior |
|---|---|
| Switched off in calibration mode | The test stops, settings are saved, the supply drops (`core/app/app.c:60-86`). The next start is normal |
| Switched off during a Save, Clear or Undo | A write already running finishes first, because both run on the housekeeping task. A write queued just before the switch-off can also still run and show its result, because the loop runs jobs before it checks the switch (`app.c:165-174`) |
| Automatic power off | The same. If the knob keeps the radio on, the switch-off is canceled and the radio stays in calibration mode, not transmitting |
| Supply lost | The next start is normal. [Finding 13](#finding-13-power-loss-during-save-clear-or-undo) covers a write that was running |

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
| 1 | No computer session (Owner) | `hostlink_computer_session` (`core/hostlink/hostlink.c:203-226`) | "Not now: a computer is connected" |
| 2 | No write waiting or running, and no TFTP write open or being committed | The storage job queue, and a new TFTP test ([finding 14](#finding-14-tftp-and-restart-admission)) | "Not now: the radio is busy" |
| 3 | Not transmitting, nothing in progress, not switching off | The radio core, with the existing list (`radio_sm.c:12635-12686`) | "Not now: the radio is busy" |
| 4 | Battery not critical | **New here.** Today only the transmit guard asks (`radio_sm.c:2785-2805`) | "Not now: the battery is low" |
| 5 | Settings saved, then checks 1 to 4 again | The storage job, just before the restart | The same message; a failed save says so |
| 6 | Restart with reason `B` | `crash_reboot` | It returned: [Q3](#q3-a-restart-that-returns) |

The save comes before the last checks because it can be slow. [Q2](#q2-the-gap-between-the-last-check-and-the-reset)
decides how to treat what starts between check 5 and the reset.

**Receiving does not refuse the entry.** Hearing a call or a busy channel is not work that a restart damages, and on a
busy channel the user could never enter.

**Limits of the computer check:**

- It sees *sessions*: programming, hotspot, TNC, PPP, active or selected USB network, a held debug link, an open
  satellite transfer and CPS Fast.
- Single debug link commands and an idle Codeplug page do not count (`docs/spec/ui.md` 2.8).
- The serial cable gives no plugged or unplugged signal (`platform/hrc7000/uart.c:288-293`).
- A USB port has a connected signal (`drivers/usb/usb_device.c:364-372`), but the helper does not use it.
  [Q7](#q7-an-idle-usb-connection) asks whether it should.
- An unnoticed computer can't do anything in calibration mode, because nothing answers it. What remains is the low line
  in section 4.

**Leaving.** Back, long Back and the end of the steps all restart, after any write has finished
(`core/ui/ui_pacal.c:1202-1211`). A failed write keeps the screen open. The settings are saved first, and a failed save
is shown, not ignored. The radio never returns to the channel in the same run.

### 7. Flash

The figures are from the [size study](#not-checked): PR 599 at `e4ce11bcd` over `releases/0.16` at `09715f262`, normal
image, no codec. Free is the 737,280-byte region less the image.

| Radio | Menu off | Menu on, no change | With shrinks | Shrinks and flags | Shrinks, flags, six cuts | **Chosen (Owner)** |
|---|---|---|---|---|---|---|
| DM-1701 | 6,868 | -7,548 | -1,624 | **1,976** | 5,260 | No cuts: **1,976 free** |
| MD-UV380, 10 W | 5,140 | -9,248 | -3,304 | 280 | **3,564** | Six cuts: **3,564 free** |
| MD-9600 | 21,928 | **6,988** | 12,256 | 15,924 | 19,344 | No change: **6,988 free** |

The menu costs 14,416 bytes on the DM-1701, 14,388 on the MD-UV380 (10 W) and 14,940 on the MD-9600. On the DM-32UV the
earlier reviews give 15,724 and 16,104 for two different build pairs. The first draft's single estimate of 13,276 bytes
for every radio was wrong.

**What the choices include:**

- **Shrinks.** The DM-1701 and MD-UV380 figures need the study's code shrinks as well as the flags. "No cuts" still
  means shorter text: the hints to watch the wattmeter during a test go, and "10 MHz block" becomes "block". The
  shrinks change shared code, so all radios get them; the MD-9600 then has 12,256 bytes free, not 6,988.
- **Flags.** `-fno-move-loop-invariants -fno-jump-tables -fipa-pta`, for all code except the three hot DSP files. They
  change nearly all machine code, so each radio that gets them needs a timing, stack and listening check. The DM-1701
  and MD-UV380 need them. The MD-9600 fits without them, so it keeps today's flags. The owner's
  acceptance names it too, so it can have them later if new code uses its room.
- **The six cuts, MD-UV380 only:**

| Cut | What the MD-UV380 user loses |
|---|---|
| Save review page | OK saves at once. The page that names the block is gone |
| Undo and settings page 4 | No way back to the previous values except Clear |
| Labels beside each level | "Changed", "Saved" and "Factory" |
| Adjust bar and second line | The position between the lower and upper limit |
| Debug link `pacal.*` keys | Nothing in this mode, because the debug link does not run |
| Typed frequency | Calibration uses the channel's own transmit frequency |

The last cut needs work in this design: calibration mode has no channel. The entry has to pass the selected channel's
transmit frequency across the restart, or the menu has to offer a list of channels from the codeplug.
[Q8](#q8-the-frequency-on-the-md-uv380) asks which.

**The room is not all spare.** None of these figures include the boot mode or code that 0.18 has added since that base.
The DM-1701 has 1,976 bytes for both. If they do not fit, the choice goes back to the owner; the size alone does not
permit a cut.

**The HR_C7000 radios have room.** v0.16.1 images, before the menu:

| Radio | Region | Application | Free |
|---|---|---|---|
| DM-32UV | 901,120 | 811,432 | 89,688 |
| DM-36 | 901,120 | 800,844 | 100,276 |
| DB25-D PRO | 897,024 | 771,660 | 125,364 |

The DB25-D PRO's install image is 775,756 bytes, of which 4,096 are the first stage outside the application region.

**Cost with the menu off must be zero,** apart from the slot compatibility of [Q6](#q6-the-fourth-slot). All of it
builds only under `CONFIG_PA_LEVEL_MENU`. Today `config/crucible.mk:146-155` turns that on for the DM-32UV only; 0.18
extends it radio by radio.

Proposed order: DM-32UV, then DM-36 and DB25-D PRO, then MD-9600, DM-1701 and MD-UV380. Each radio needs its drive
limits and its own bench check first (ADR 017).

### 8. Tests

| Where | What it proves |
|---|---|
| Host, `crashTest.c` | Reason `B` is read once and cleared. Power-on, crash, reasons `A` and `S`, a wrong tag, an arm that does not read back and a word that will not clear all lead to a normal start or no restart. A reset before `B` is read, and one after, each give the result Q1 chooses, with and without a chip reset cause |
| Host, new start-up test | With the flag: the host link is never started, and the UART is started before input. Each failure in finding 12 gives its stated result. The unread crash record and the safe start survive. Needs the choice of mode split out of `app.c` so it can be tested |
| Host, `radioCoreTest.c` | The calibration path never tunes the saved channel, not even once. From the first pass, no key-up except the test. DMR data, ARS, APRS, position, satellite, scan and roaming never run over a long simulated time. Power off does not wait, and a canceled one leaves the radio unkeyed |
| Host, `radioCoreTest.c` | Every limit in section 3 refuses the test, also with AM receive and broadcast FM not built. Lockout on and off. PTT held at the start does nothing until released |
| Host, `sharedPttTest.c` | With only the port started and nothing reading it, good, malformed and late bytes never read as PTT, also after the buffer is full |
| Host, `settingsTest.c` | A supply cut at each flash write of Save, Clear and Undo, and of a Clear of the last slot, loads either the whole old set or the whole new set. The round trip of Q6: four slots and Undo, another image, a settings save there, and back |
| Host, network tests | A TFTP write whose link is gone ends by itself. The entry is refused while either TFTP file is open or being committed |
| Host, `uiFlowTest.c` | Each refusal in section 6 leaves the radio as it was. Save, Clear, Undo, and the MD-UV380's menu without its six parts. Leaving waits for the write and its result, and always restarts. A failed settings save. A restart that returns |
| Builds | Each radio in scope, default, maximal and hotspot image, menu on and off: zero warnings, stack check, and the exact sizes with commit and toolchain, recorded here |
| Attended bench, no RF | The mark survives the restart on each radio, also through the DB25-D PRO's first stage. A power cycle returns to normal. Switch-off time |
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

If the owner chooses option B of Q2, a short form of the session refusal stays for the moment of the restart.

**The last review's blockers:**

| Blocker | With the boot mode |
|---|---|
| SNMP writes a setting during calibration | Gone. SNMP does not run |
| Debug link reboot loses a pending Save | Gone. The debug link does not run |
| Calibration opens over a TFTP upload left by PPP | **Needs new work.** The entry restart could cut that upload, so check 2 must ask TFTP, and an upload without a link must end ([finding 14](#finding-14-tftp-and-restart-admission)) |

**Not solved:**

- A line held low with no data reads as PTT (section 4).
- A serial cable with nothing talking on it is not detected (section 6).
- Other restarts, such as the debug link's own reboot, can still cut a TFTP upload. That is a separate bug.
- Accuracy still depends on the user's wattmeter and load.
- No calls or messages are received in calibration mode, and entry and exit each take a full start.
- The AnyTone radios: out of scope (Owner).

## Review findings

The numbers are those of the review of the first draft. **State** says how this record answers the finding.
"Re-checked" means read again in the source of this branch for this revision. "Not re-verified" means taken from the
review or the size study.

| # | Subject | Review | State |
|---|---|---|---|
| 1 | Restart reason | Verified | Kept |
| 2 | "Never enters" | Wrong | Corrected; Q1 |
| 3 | Normal start, host ownership | Verified | Kept |
| 4 | Radio core hold | Wrong | Resolved: own initialization path |
| 5 | UART counters; `start()` | Verified; wrong | Counters kept; Q5 |
| 6 | PTT path; clear receiver | Verified; wrong | Resolved: follows the lockout setting |
| 7 | Restart, ARS; exit failure | Verified; wrong | Restart kept; exit failure is new work; Q3 |
| 8 | Shutdown wait | Verified | Resolved |
| 9 | Refusal inputs | Verified, omissions | Resolved; Q7 for USB |
| 10 | Flash | Verified in part; wrong | Corrected |
| 11 | Boot loops, stale mark | Gap | Resolved, except Q1 |
| 12 | Failed calibration boot | Gap | Resolved |
| 13 | Power loss in a write | Gap | Stored data resolved; Q4 for the screen |
| 14 | TFTP, restart admission | Gap | TFTP resolved; Q2, Q3 |
| 15 | Cable and PTT | Gap | Notices and test resolved; Q5, Q7 |
| 16 | Radios over budget | Gap | Resolved by the owner's choices; Q6 for the fourth slot |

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
Nothing can transmit without the Adjust page and a new PTT press. A crash after `crash_init` writes `C`; a crash before
it writes a reason only once the retained pointer is set up.

The handoff is [Q1](#q1-the-handoff-what-may-start-calibration). Re-checked: both platforms' reset causes, the soft
mark, and `crash_init`. Not re-verified: whether the STM32F4's kept memory outlives a loss of supply on each radio.

### Finding 3: normal start and host ownership

**Verified by the review, kept.** The start order in section 2 is right. Debug link, update loader entry and the APRS
host registration are inside `hostlink_start`, and the host task serves hotspot, PPP, network, SNMP and CPS Fast. The
USB task is created by the port's `start()`. The recovery of an interrupted CPS Fast or TFTP codeplug write at start-up
does not depend on those services, so it also works in a calibration start.

Re-checked: `app.c`, `hostlink_start` and the USB task's creation. Not re-verified: `core/app/watchdog.c`, that the
stall check waits for a first host pass and that the idle watchdog is independent.

### Finding 4: the radio core hold came too late

**Resolved in [section 2](#the-radio-cores-calibration-path).** The choice is stored outside the state object, the
calibration path is taken before the first tune, and the list of what it initializes is closed. GPS module setup is
separate from position processing. "The radio receives nothing" is corrected: it measures the channel, muted.

Re-checked: `radio_sm_init`'s order, its `memset`, the tune before the task is created, and the position, APRS and
satellite ticks outside the hold. Not re-verified: what each board's GPS setup does to the hardware, and that the held
FM receiver needs nothing from the skipped initializers. The first implementation step has to show that by test.

### Finding 5: UART counters, and `start()` as proof

**The counters are verified, kept.** The DM-36 uses the DM-32UV's input code. The byte and error counters run when the
buffer is full, and the DB25-D PRO's mic tap runs before the buffer write.

**`start()` proves nothing.** It returns true always, and the UART setup drops its format result
(`platform/hrc7000/uart.c:233-255`, `271-293`). The first draft's "if that fails, the radio starts normally" could
never happen. [Q5](#q5-the-cable-and-uart-readiness) replaces it. "Nothing answers" means the application only: the
DB25-D PRO's first stage still offers its own UART handshake at every start (`boot/db25d/boot.c:21-35`).

Re-checked: `uart.c`, both input files, the mic tap and the first stage. Not re-verified: the separate PTT inputs of
the three STM32F4 boards (`boards/uv380_family/input_uvf.c:59-63`, `boards/md9600/input_md9600.c:119-124`).

### Finding 6: PTT path, and "a settled, clear receiver"

**The PTT path is verified, kept.** The test needs the physical key and the current arm token, checks frequency, level
and drive at key-up, and ends on release, inhibit, 30 s or the TX time-out.

**The clear receiver is conditional.** Section 3 now says so: with **busy channel lockout** off, a busy channel does not
refuse the test. The synthesizer lock check is separate and stays. Both start-up guards stay, because the shared-line
gate covers a case that the input engine can't see. The first draft's "extended to every radio" is dropped: the input
engine already does that everywhere.

Re-checked: `pa_menu_rx_deny`, `pa_menu_test_start`, `input_engine.c` and both line guards.

### Finding 7: restart, ARS and a failed exit

**The restart and the ARS bypass are verified, kept.** `crash_reboot` refuses without a restart hook and takes its
reason back if the hook returns. Both platforms switch the transmitter off before the reset. The restart does not call
`power_off`, so ARS is not deregistered (Owner).

**The failed exit is new work, not PR 599 behavior.** Today the restart job ignores the result of the settings save and
releases the radio if the restart returns (`core/ui/ui_svc_storage.c:2604-2615`). In 0.18:

- A failed settings save on leaving keeps calibration mode open and says so. The user can try again or turn the radio
  off.
- A restart that returns never gives the radio back to the channel. [Q3](#q3-a-restart-that-returns) decides what the
  user gets.

Re-checked: all of the above in the source. Not re-verified: how fast RF stops. That is a bench check.

### Finding 8: the shutdown wait

**Verified by the review; resolved in [section 5](#5-power-off-and-dmr-before-the-restart).** The radio core unkeys and
answers the shutdown itself, and a canceled automatic shutdown leaves calibration open and unkeyed.

Re-checked: `power_off` in `app.c`, the request, the busy flag and the cancel. Not re-verified: the ARS state inside
`dmrDataService.c`. A server's expiry time is outside the firmware.

### Finding 9: refusal inputs

**Verified by the review, with the omissions closed in [section 6](#6-checks-before-the-restart):**

| Omission | Answer |
|---|---|
| No critical battery check | Check 4, new |
| "Nothing on the air" was not defined | Receiving does not refuse. Transmitting and work in progress do |
| No idle USB check | [Q7](#q7-an-idle-usb-connection) |
| "Can set its drive" was too weak | The same test as the menu row: level lookup, drive setter, valid number of levels |

Re-checked: the session helper, the radio core's list, the transmit guard and the menu row's test.

### Finding 10: flash

**Corrected in [section 7](#7-flash).** The DB25-D PRO has 125,364 bytes free, not 121,268: the first draft counted the
first stage as application. The single menu estimate is replaced by a measurement for each STM32F4 radio.

Two gaps stay. The DM-32UV figures of 13,276, 15,724 and 16,104 bytes do not agree, and none is tied to a recorded
build pair. The DM-36 and DB25-D PRO menu cost is not measured. The implementation has to record on and off builds with
commit and toolchain for each radio.

Not re-verified: every figure. The v0.16.1 sizes, the hotspot images' free space (178,360 to 184,384 bytes on the
STM32F4 radios) and the DM-32UV pairs are the review's; the STM32F4 figures are the size study's.

### Finding 11: boot loops and a mark left set

**Resolved in [section 1](#1-the-trigger),** in the two tables: arming is read back, clearing is read back before
anything can arm the transmitter, and a failed clear starts normally with no retry. A mark that can't be cleared is
seen again at every start and gives a normal start each time, so there is no loop.

The DB25-D PRO's first stage runs before `B` is read. It delays the start, and a host that answers its handshake can
hold the radio there. `B` then stays until the application starts, which is the residual case of Q1.

The tests in section 8 put a fault before and after the clear. Re-checked: `crash_init` clears the word without a
readback today, so that check is new. Not re-verified: how long the first stage's window lasts on a radio.

### Finding 12: a failed calibration boot

**Resolved.** The normal start ignores most of these results today; the calibration start must not.

| Step | Accepted | Otherwise |
|---|---|---|
| Storage | `storage_ready()`: writable, and the area is ours | Normal start |
| Settings (`core/settings/settings.h:831-836`) | `SETTINGS_LOADED`, `SETTINGS_UPGRADED` | Normal start for defaults, RAM only and foreign data. A new radio may have no saved record yet, so the save before the restart has to write one even when no setting has changed |
| Interrupted write resumed at start-up | Finished | Normal start |
| Codeplug | Any that loads, also the built-in one or an empty one. Slots and limits do not come from channels | Normal start if the migration fails |
| UART readiness, shared-line radios | As Q5 decides | Normal start |
| Radio core start | Initialized, and its task created. The function has to return a result, which it does not today | **Restart with reason `A`** |
| Input or UI task | Created | Restart with reason `A` |

The line between the two results is the radio core's start. Before it, nothing of calibration has begun, so the start
continues as a normal one. After it, the radio is partly in calibration mode, and only a clean restart is safe. Reason
`A` can't lead back to calibration, so this can't loop.

**The user sees** "Calibration could not start" with a short reason on the normal screen. After a restart with `A`, the
reason itself is lost, so the message is the general one. Storing more would need another kept word.

**The crash record and the safe start stay.** Calibration mode does not mark an unread crash record as read. The safe
start after a crash is decided from the unread record, so the normal start after calibration decides it again. The safe
start after a watchdog reset lasts one start only; it can't be lost here, because a start with that cause does not
enter calibration on a chip that reports it.

Re-checked: `settings_init`'s results, `storage_ready`, and that `app.c` does not check the radio core or its task. Not
re-verified: the return values inside `storage.c` and `codeplug.c`.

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

What the user is told is [Q4](#q4-power-lost-during-save-clear-or-undo). A restart waits until the write *and* its
result are done. Re-checked: the save order, the readback, the last-slot case and the loop order. Not re-verified: a
real supply cut on a radio.

### Finding 14: TFTP and restart admission

**The TFTP part is resolved in the design.** Facts, re-checked in the source:

- PPP's end resets the host mode and leaves the transfer open.
- A packet that could not be sent is tried again ahead of the time-out, so a transfer whose link is gone never ends.
- `tftp_codeplug_writing()` knows only the codeplug file.
- A codeplug commit can resume at the next start once its staging record is written. A contact database write erases as
  data arrives and becomes valid only at its last step.

Requirements:

| Requirement | Why |
|---|---|
| One TFTP question, "is a write open or being committed", for both files and any link | Check 2 asks it |
| The end of a link, PPP or USB network, ends its transfer. The time-out also counts while a send is failing | Else a lost link refuses calibration until the radio is turned off |
| An ended contact database write leaves the database marked as not valid, and the upload has to be repeated | It has already erased the old data |
| The last check asks "is another job waiting", not `storage_job_busy()` | The restart runs as a storage job, so that function is always true there (`core/storage/storage.c:705-714`) |

**The admission race is open:** [Q2](#q2-the-gap-between-the-last-check-and-the-reset) for what may start between the
last check and the reset, and [Q3](#q3-a-restart-that-returns) for what is released. Not re-verified: every caller that
can start a flash write outside the storage job.

### Finding 15: cable and PTT

**What the checks can prove:**

| Transport | The entry check proves | It can't prove |
|---|---|---|
| Serial cable | No session is open | That the cable is unplugged. There is no signal for it |
| USB | No session is open; with Q7, no program has the port open | That the plug is out |

Resolved: the notice comes twice, before the restart and before any page that can transmit (section 4). The statement
about cable data is corrected: the gate acts on received timing and framing errors.

The attended test, on each shared-line radio, on the Adjust page with a dummy load or with the transmitter inhibited,
has to show:

| Case | Expected |
|---|---|
| A proper PTT press and release | One test, ends on release |
| PTT or the line low from power-on | Nothing until it has gone high |
| Quiet low after that | Reads as PTT, and ends at 30 s or the TX time-out. Recorded as the known limit |
| Good, malformed and late bytes | No test |
| More bytes than the buffer holds | No test |
| The DB25-D PRO's two mic inputs: the shared line and the separate PTT pin | Each keys on its own, neither keys on the other's data |
| UART not ready, forced in a test build | As Q5 decides |

The host port's readiness is [Q5](#q5-the-cable-and-uart-readiness). Re-checked: the shared-line gate, the plug guard,
the USB connected signal and `docs/spec/gotchas.md` 16.2, 16.3 and 16.5. Do not provoke the latched line of 16.5 on
purpose more than needed: it draws current.

### Finding 16: radios over the normal image budget

**The image path is resolved by the owner's choices** (section 7). All three STM32F4 radios keep the menu in the normal
image, so the first draft's hotspot image route is dropped. Each radio still needs exact on and off sizes and a stack
check for its default, maximal and hotspot images.

**The fourth slot is open:** [Q6](#q6-the-fourth-slot). The menu stores four slots and an image without it stores three.
An image without the menu loads the first three and drops the fourth, and its next settings save writes only three and
no Undo. Released firmware of the 0.16 line accepts only a three-slot page, so it does not use a four-slot one at all.
A user can meet this by installing the hotspot image or an older version.

**Transmit limits without AM receive and broadcast FM.** The normal images of the DM-1701, MD-UV380, MD-9600 and DB25-D
PRO leave those features out, and so does the hotspot image (`config/crucible-variants/hotspot.mk:25-40`). The transmit
guard then has no AM or broadcast check (`radio_sm.c:2785-2805`) and relies on the band table. Calibration must refuse
those frequencies in every image, so the implementation either builds the two frequency tests with the menu or proves
for each board, by a host test, that the band table refuses them.

Re-checked: the three and four slot layouts, the exact length test in `releases/0.16`, and the switches. Not
re-verified: each board's band table.

## Open questions for the owner

### Q1. The handoff: what may start calibration?

Findings 2 and 11. On the HR_C7000 the radio can't tell a watchdog or reset pin from its own restart while `B` is set.

| Option | For | Against |
|---|---|---|
| A. Reason `B` alone, with the leftover case documented | Smallest. The user asked for calibration a moment before | A radio that reset for another cause can show the calibration screen once |
| **B. Reason `B`, and the first page needs an OK before anything else (recommended)** | The same page carries the second unplug notice. A wrong entry costs one Back key | One more key press. A wrong entry still shows the page |
| C. A second kept word with a check value, written last and cleared first, plus option A or B | Rejects a damaged or half-written mark | More kept memory and platform code. It still can't tell a watchdog reset after both words are written |

No option excludes a watchdog reset completely on the HR_C7000, because the chip does not report it.

### Q2. The gap between the last check and the reset

Finding 14. A key press, a radio request, a host session or a flash write can begin after the last check.

| Option | For | Against |
|---|---|---|
| A. Check again just before the reset and accept the rest | Smallest. The gap is short once the settings save comes first | A write that starts in the gap is cut, as with any restart today |
| **B. A short "restarting" gate: new transmissions, host sessions and flash writes are refused from the last check to the reset (recommended)** | Nothing can start in the gap | One shared flag that each of those entry points must ask, and it must be released on every refusal and on Q3's failure |
| C. Stop the scheduler or the host task before the last check | No entry point has to ask | A stopped task may hold a lock the check or the save needs. PR 599's plan to park the host task drew eight findings |

### Q3. A restart that returns

Findings 7 and 14. `crash_reboot` can return when the platform refuses the restart. It should not happen; the radio
needs a defined state if it does.

| Option | On entry | On leaving |
|---|---|---|
| **A. Carry on where it was (recommended)** | The gate is released, the radio works on, and a message says calibration can't start | Calibration stays open, unable to transmit, and asks the user to turn the radio off and on |
| B. Always hold | The radio stops at "Turn the radio off and on" | The same |
| C. Fall back to a watchdog reset | The radio stops feeding the watchdog, so it resets | The same |

B is simplest to prove but takes a working radio away on entry. C needs platform work, and on the HR_C7000 the normal
restart is already a watchdog reset.

### Q4. Power lost during Save, Clear or Undo

Finding 13. The stored set is always whole, old or new. The user may not know which.

| Option | For | Against |
|---|---|---|
| **A. The screen says "Saving: keep the radio on" and reports the result only after the readback. After a power loss, the user opens the slot to see (recommended)** | No new stored data. The slot list shows what is in effect | The user has to look |
| B. A notice at the next start: "The last calibration change was not saved" | The user is told | Needs a stored "write started" mark, so one more flash write for each Save, and a start-up message |
| C. No Save, Clear or Undo at low battery, plus option A | Avoids the most likely cause on a handheld | Refuses work at a level where the radio still runs. Does not help a pulled battery |

### Q5. The cable and UART readiness

Findings 5 and 15. On the shared-line radios the UART must be receiving before PTT can be trusted. The port's `start()`
can't say so.

| Option | For | Against |
|---|---|---|
| A. The unplug notice only; `start()` is best effort | No platform code | A dead receiver is not noticed. A cable left in could then key a test |
| **B. Read the UART's setup back: format, receive interrupt and its handler. If wrong, start normally (recommended)** | Catches a failed setup, with the normal start as the answer | New platform interface. Proves the setup, not that a byte would arrive |
| C. Option B, and the Adjust page arms only after the line has read high for a set time on that page | Also covers a cable that holds the line low when the page opens | A short wait on each page. A line pulled low later still reads as PTT |

No option finds an idle cable.

### Q6. The fourth slot

Finding 16. A menu image stores four slots and Undo; an image without the menu keeps three.

| Option | For | Against |
|---|---|---|
| **A. Every 0.18 image stores and uses four slots, and keeps the Undo page unchanged when it can't use it (recommended)** | Nothing is lost between 0.18 images | Costs some flash and RAM in images without the menu, not measured |
| B. An image without the menu uses three slots but writes the longer pages back unchanged | Nothing is lost on the way back | The fourth slot has no effect while that image runs, and the user has to be told. Needs room to hold the page during a save |
| C. The menu offers three slots | One layout for all images, also for the released 0.16 line | One slot fewer than PR 599. Undo is still lost. Slots saved by the 0.15.10 menu build need a rule for the fourth |

None helps when a user goes back to a released version, except C for the slots. The usage guide should say to save the
JSON file first (ADR 017). On the MD-UV380 the Undo page is never written, so only the slots matter there.

### Q7. An idle USB connection

Findings 9 and 15. The owner's rule is that a connected computer refuses the entry. On the DM-1701, MD-UV380 and
MD-9600 the USB port can say that a program has it open.

| Option | For | Against |
|---|---|---|
| A. Sessions only, on every radio | The same rule everywhere | A computer with the port open but silent is not refused |
| **B. Sessions, plus the USB connected signal where there is one (recommended)** | Closer to the owner's rule on three radios | The signal follows the program, not the plug. The rule differs by radio |

### Q8. The frequency on the MD-UV380

Section 7. The cut of the typed frequency assumes a current channel, and calibration mode has none.

| Option | For | Against |
|---|---|---|
| **A. The entry stores the selected channel's transmit frequency and passes it across the restart (recommended)** | The user picks the channel before the menu, as the study assumed | Another kept word, or a settings field. One restart for each new frequency |
| B. Keep the typed frequency and take its flash from the spare | The menu works as on the other radios | Less spare: the cut saves 336 bytes in the study's order without the flags. Changes the owner's choice of six cuts |
| C. A list of the codeplug's channels in calibration mode | Several frequencies in one visit | New code, likely more than the cut saves |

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
| The menu only in the STM32F4 radios' hotspot image (first draft) | The menu now fits their normal images. Changing images also risks the fourth slot |

## Not checked

| Claim | State |
|---|---|
| Nothing above has run on a radio | True for the whole record |
| The reason byte survives the restart | `docs/spec/crash-log.md` section 6 records it for bench radios of both families. A comment in `platform/hrc7000/crash_hrc.c:6-8` still says unverified. Not confirmed for each radio in scope |
| STM32F4 sizes, shrinks, flags and cuts | From the size study of 2026-12-24 (item 134). Every build passed the stack check. The prototypes with the flags or the cuts were not host tested, the full CI did not run, and the setting for boards without a free drive range was not host tested |
| Menu size on the DM-32UV, DM-36 and DB25-D PRO | Three reports disagree for the DM-32UV; the other two are not measured |
| Size of the boot mode, of Q6's options, and of 0.18's code since the study's base | Not measured |
| v0.16.1 image sizes and hotspot free space | From the review, not read again |
| Timing, stack use and audio with the compiler flags | Needs a check on each radio that gets them |
| A transmission stops at once on a restart | Both platforms' code switches the transmitter off first. The time is a bench check |
| `core/app/watchdog.c`, `dmrDataService.c`, `storage.c` and `codeplug.c` return values, and the STM32F4 boards' PTT inputs | From the review, not read again |
| Audio path or GPS module that needs its own gate | Not checked |
| Drive limits and calibration on the DM-36, DB25-D PRO and STM32F4 radios | Not checked |
