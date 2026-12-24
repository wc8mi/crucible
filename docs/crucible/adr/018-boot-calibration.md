<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 018. Power calibration as a boot mode: the menu restarts the radio into it, and leaving restarts it normally

| | |
|---|---|
| Status | Proposed; targets 0.18. Draft: no code written, nothing built or tested for this record |
| Date | 2026-12-24 |
| Decides | How the radio enters, runs and leaves power calibration. Item 134 |
| Amends | ADR 017 (power calibration on the radio): how its menu opens, and its radio phases. Its steps, slots, bounds and JSON file backup stay |

"Owner" marks a decision by the owner. Everything else is this record's proposal.

Code references are to PR 599's head, `e4ce11bcd` (base `releases/0.16`). That code is not on `releases/0.16` or
`releases/0.17`, so 0.18 has to bring it in. Line numbers will move. [Not checked](#not-checked) lists what this record
takes from a report or has not verified.

## Summary

- **Settings > Advanced > Power calibration** checks that the radio is free, then restarts it.
- The restart carries a one-shot mark in memory that survives a reset. The next start reads it, clears it and comes up
  in calibration mode.
- Calibration mode never starts the host task and never puts the radio core in normal operation. There is nothing to
  pause, refuse or hand over.
- Leaving always restarts the radio normally.

**Two things need the owner before code starts:**

1. **Flash.** The owner's scope is the DM-32UV and the other non-AnyTone radios. The menu costs about 13 KB. The
   DM-1701, MD-9600 and MD-UV380 have 3 to 12 KB free, so it does not fit in their normal images
   ([section 7](#7-flash)).
2. **An idle cable.** The radio can refuse while a computer *session* is open. On the serial-cable radios it cannot
   detect a cable with nothing talking on it ([section 6](#6-checks-before-the-restart)).

## Context

PR 599 opens calibration inside the running radio. Every service that can write, transmit or restart then needs its own
check. Its last review still found three blockers (`review-599-e4ce11bcd-codex.md`): an SNMP write, a debug link reboot
that loses a Save, and a TFTP upload left open after PPP ends. A plan to park the host task instead drew eight more
findings (`plan-599-quiesce-review.md`). The owner then moved calibration out of 0.16 and chose a boot mode.

## Owner's decisions

| Topic | Decision | Source |
|---|---|---|
| Release | 0.18 | item 134 e6396 |
| Entry | An option under Advanced restarts the radio into calibration mode | e6402 |
| Exit | Restarts normally, with all frequency blocks and settings obeyed | e6402 |
| Computer connected | The entry is refused. The computer must be disconnected first | e6409 |
| Clear and Undo | Both stay in calibration mode, with Save | e6415 |
| Debug link and host tasks | Do not run in calibration mode. The menu's hardware test is attended | e6415 |
| Radios | The DM-32UV and the other non-AnyTone radios. AnyTone is not in | e6415 |
| DMR ARS deregistration | Skipped at the restart | e6415 |
| Leaving | Always restarts. No option to leave without a restart | e6415 |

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

The start already does the rest. `app_start` calls `crash_init` before it creates the first task
(`core/app/app.c:178-184`). `crash_init` reads the reason and then sets the word to 0 (`core/crash/crash.c:110`,
`118-123`). The mark therefore works for one start only.

| Existing mechanism | Survives | Verdict |
|---|---|---|
| Restart reason | A reset, not a power loss | **Use it.** Shared by all platforms, already cleared at each start |
| ROM DFU flag in an RTC backup register (`platform/stm32f4/sysboot.c:109-136`) | A reset | No. STM32F4 only |
| Settings store | A power loss | No. A radio switched off in calibration would come back in it |

**The start enters calibration mode only when all of these hold.** Otherwise it starts normally.

| Check | Why |
|---|---|
| The restart cause is `software` and the reason is `B` | A watchdog, power-on or crash never enters. `crash_init` already drops the reason when the chip reports another cause (`core/crash/crash.c:110`) |
| The word reads 0 after it is cleared | New check, as the DFU flag does. Memory that cannot be cleared must not loop into calibration |
| The image has the menu, and the board can set its drive | Same condition as the menu row (`core/ui/ui_svc_radio.c:333-335`) |
| Settings and codeplug loaded, and the radio core started | "Valid state". The slots and the band limits come from them. The code needs a clear pass/fail for this; none was identified |

A crash in calibration mode sets reason `C` (`core/crash/crash_capture.c:99`), so the next start is normal. An unread
crash record does not block entry, because calibration never loads the saved channel. The normal start after it still
applies the crash log's safe start.

With `CONFIG_CRASH_LOG` off there is no reason byte (`core/crash/crash.h:62-77`). The menu then depends on that switch
and is not built without it.

### 2. What runs in calibration mode

The start stays on one path (`core/app/app.c:101-163`) and branches in two places: a flag given to the radio core
before it starts, and the host link.

| Part | Calibration mode | How |
|---|---|---|
| Board, display, keys, storage, settings, codeplug | Runs | Unchanged, including the resume of an interrupted codeplug write (`app.c:109-129`) |
| UI | Runs, opens on the calibration screen | No home screen, no other menu |
| Radio task | Runs, held for calibration from its first pass | Boot flag set before `radio_core_start`, as `radio_core_safe_start` is (`app.c:141-143`) |
| Housekeeping loop | Runs | Saves settings, runs storage jobs, watches the power switch (`app.c:165-175`) |
| Watchdog, crash log, battery | Run | The stall check needs a first pass of the host loop, which never comes (`docs/spec/crash-log.md` 1.1.1) |
| Host UART receiver | Runs on the shared-line radios | [Section 4](#4-the-cable) |

**Save, Clear and Undo** use PR 599's storage job as it is (`core/ui/ui_svc_storage.c:2508-2583`): one write at a time
on the housekeeping task, and the screen waits for the result. File backup and restore need a computer, so they stay in
normal mode (ADR 017).

**What does not start:**

| Part | How it is kept off |
|---|---|
| Debug link, CPS, CPS Fast, update loader, hotspot, TNC, PPP, network, SNMP, TFTP, DMR IP gateway, network APRS | `hostlink_start` is not called. It creates the one task they all run in (`core/hostlink/hostlink.c:754-946`). `cps_openfw_start` is not called either |
| DMR data, ARS, texts, emergency, trunking, scan, roaming, CW ID | The radio core returns early while the menu holds it (`core/radio/radio_sm.c:15713-15725`, `16281-16283`) |
| APRS over RF, position | **New gate.** `position_tick` and `aprs_rf_retry_tick` run before that return (`radio_sm.c:16269-16274`) |
| Satellite tracking | **New gate.** `radio_task.c:409-414` and `477` handle it outside the menu's request filter |
| Saved channel or mode at start | **New gate.** The hold must be in place before the core tunes or starts DMR |

DMR data, scan, APRS and satellite share the radio task. "Does not start" means one flag fixed for the whole boot, not
a missing task. The voice modem's own task may exist, but no digital mode is started.

### 3. PTT and the guards that stay

**Rule:** the radio's own PTT key sends a test only on the Adjust page, on that slot's frequency, at the level and
drive shown. Anywhere else in calibration mode it does nothing.

| Guard | Code today | In calibration mode |
|---|---|---|
| Only the menu's test can key the transmitter | `radio_sm.c:2819-2841` | Stays. The last line of defense |
| Frequency and transmit limits: TX inhibit, test TX limit, bands, broadcast, AM receive, hardware option, critical battery | `radio_sm.c:2785-2805` | Stays. Calibration is not a way around them |
| Busy channel: the test waits for a settled, clear receiver | `radio_sm.c:12777-12812` | Stays |
| Drive limits per level | `radio_sm.c:2812-2817` | Stays |
| Test ends on release, after 30 s, or at the TX time-out if shorter | `radio_sm.c:12836-12839` | Stays |
| A press counts only for the level on screen when it was read | `radio_sm.c:12817-12822` | Stays. Paging still happens in this mode |
| A PTT held through the restart does nothing until released | Shared-line radios only (`drivers/input/sharedptt/shared_ptt.c`) | Extended to every radio |

The owner's "frequency blocks and settings obeyed" is about the normal start after leaving. This record applies the
same limits to the test itself.

### 4. The cable

On the DM-32UV, DM-36 and DB25-D PRO the programming cable's data line can also read as PTT. The gate that separates
them uses the UART's receive counters (`boards/dm32/input_dm32.c:124-127`, `boards/db25d/input_db25d.c:194-197`). Those
counters run only after the port's `start()` (`platform/hrc7000/uart.c:188-211`, `271-286`). Today only the host task
calls it (`core/hostlink/hostlink.c:812`).

**Without the host task, cable data could read as a PTT press and key the test carrier.** So on these radios:

- The calibration start calls the port's `start()` itself, before the input task starts. If that fails, the radio
  starts normally.
- Nothing reads or answers the bytes. The counters still run when the receive buffer is full
  (`platform/hrc7000/uart.c:199-209`).
- The DB25-D PRO's hand mic keys arrive on the same line and are decoded in the receive interrupt
  (`boards/db25d/mic_db25d.c:14-21`). They also need the port started, and nothing else.

The other radios in scope use USB as the host port (`boards/dm1701/board.c:190`, `boards/mduv380/board.c:226`,
`boards/md9600/board.c:188`), and PTT is a separate input. Their port is not started, so a computer sees no device.

| Cable case in calibration mode | Result |
|---|---|
| Data arriving | Filtered, no PTT |
| Line already low at the start | No PTT until it has gone high |
| Line pulled low later, with no data | **Reads as PTT.** On the Adjust page it sends a test, until 30 s or the TX time-out |

The last case exists today. Software cannot tell it from a finger, so the first page still says to unplug the cable.

### 5. Power off, and DMR before the restart

| Case | Behavior |
|---|---|
| Switched off in calibration mode | The test stops, settings are saved, the supply drops (`core/app/app.c:60-86`). The next start is normal |
| Switched off during a Save | A write already running finishes first, because both run on the housekeeping task. One confirmed after the switch-off began can be lost. The screen never says it was saved |
| Automatic power off | The same. If the knob keeps the radio on, it stays in calibration mode |
| Supply lost | The next start is normal |

**One fix is needed.** `power_off` waits up to 3 s for DMR to deregister, and the DMR data tick is what ends that wait
(`radio_sm.c:13896-13897`). That tick does not run in calibration mode. The radio core must report "nothing to wait
for", or every switch-off takes 3 s longer.

**The radio was in use before the menu:**

| State | At the menu |
|---|---|
| Transmitting, or sending a text, call alert, radio check, ARS or other DMR data | Refused: "Not now: the radio is busy" |
| Registered by ARS and idle | Restarts with no deregistration (Owner) |

The radio drops its own registration state at the restart. The network may show the radio as present until its entry
expires or the radio registers again.

### 6. Checks before the restart

The menu row stays where PR 599 put it (`core/ui/ui_menus.c:9637-9640`). OK opens a page that says the radio will
restart and that a computer must be unplugged. OK there runs the checks:

| Order | Check | Asked of | If not |
|---|---|---|---|
| 1 | No computer session (Owner) | `hostlink_computer_session` (`core/hostlink/hostlink.c:203-226`) | "Not now: a computer is connected" |
| 2 | No write waiting or running | The storage job queue, plus an open TFTP write (new) | "Not now: the radio is busy" |
| 3 | Nothing on the air or in progress, battery not critical, not switching off | The radio core, with the existing list (`radio_sm.c:12635-12686`) | "Not now: the radio is busy" |
| 4 | Checks 1 to 3 again, then settings saved | The storage job, just before the restart | The same message; a failed save says so |
| 5 | Restart with reason `B` | `crash_reboot` | It returned: the reason is taken back, the radio carries on, a message says so |

**The restart is the only transition.** The checks change nothing in the radio. No hold is taken and nothing is
canceled, so a refusal has nothing to undo. Something can still begin between check 4 and the reset. The reset then
ends it, as any restart does.

**Limits of the computer check:**

- It sees *sessions*: programming, hotspot, TNC, PPP, active USB network, a held debug link and CPS Fast.
- Single debug link commands and an idle Codeplug page do not count (`docs/spec/ui.md` 2.8).
- The serial cable gives no plugged or unplugged signal (`platform/hrc7000/uart.c:288-293`).
- An unnoticed computer cannot do anything in calibration mode, because nothing answers it. What remains is the
  low-line case in section 4.

**Leaving.** Back, long Back and the end of the steps all restart, after any write has finished
(`core/ui/ui_pacal.c:1202-1211`). A failed write keeps the screen open. If the restart itself fails, the radio stays in
calibration mode and asks the user to turn it off and on. It never returns to the channel in the same run. There is no
idle time-out: calibration mode stays on screen until the user leaves.

### 7. Flash

**The menu.** PR 599 reports 13,276 bytes on the DM-32UV's normal image and 15,472 on its maximal image. The AT32 build
of the AT-D578UV, an Arm radio, showed 13,096. The table uses 13.3 KB (13,276 bytes) as the estimate for every radio.

| Radio | Region | v0.16.1 image | Free | Menu fits |
|---|---|---|---|---|
| DM-32UV | 901,120 | 811,432 | 89,688 | Yes |
| DM-36 | 901,120 | 800,844 | 100,276 | Yes |
| DB25-D PRO | 897,024 | 775,756 | 121,268 | Yes |
| DM-1701 | 737,280 | 725,760 | 11,520 | **No**, about 1.8 KB short |
| MD-UV380 (10 W option) | 737,280 | 727,124 | 10,156 | **No**, about 3.1 KB short |
| MD-9600 | 737,280 | 734,456 | 2,824 | **No**, about 10.5 KB short |

Free is the linker region less the released image's size. Newer code is larger: the last PR 599 review measured the
DM-1701 at 730,336 bytes, 6,944 free, **without the menu**. There it is about 6.3 KB short.

**The boot mode itself** is not measured. It adds the reason, the start branch and a few gates, probably some hundreds
of bytes. It removes the checks in section 9. It will not turn a 13 KB menu into one that fits in 7 KB.

**Cost with the menu off must be zero.** All of it builds only under `CONFIG_PA_LEVEL_MENU`.

**Choices for the three STM32F4 radios (open, owner's call):**

| Option | For | Against |
|---|---|---|
| **A. In their hotspot image only (recommended)** | About 180 KB free there. No feature lost | The user installs the hotspot image, calibrates, and goes back. The slots must survive both installs |
| B. Turn a feature off in the normal image | One image | Costs a feature people use, most of all on the MD-9600 |
| C. Make the menu smaller | Helps every radio | Unlikely to be enough for the MD-9600 |
| D. Leave them on the Codeplug page | No work. ADR 017 says their page flow works | Not the owner's scope |

Proposed order: DM-32UV, then DM-36 and DB25-D PRO, then the STM32F4 radios once this is chosen. Each radio also needs
its drive limits and its own bench check first (ADR 017).

### 8. Tests

| Where | What it proves |
|---|---|
| Host, `crashTest.c` | Reason `B` is read once and cleared. Power-on, watchdog, crash, reasons `A` and `S`, a wrong tag and a word that will not clear all start normally |
| Host, new start-up test | With the flag: the host link is never started, and the UART is started before input. Settings, codeplug or port failure starts normally. Needs the choice of mode split out of `app.c` so it can be tested |
| Host, `radioCoreTest.c` | From the first pass, no key-up except the test. DMR data, ARS, APRS, position, satellite, scan and roaming never run over a long simulated time. The saved DMR channel is not started. Power off does not wait |
| Host, `radioCoreTest.c` | Every limit in section 3 refuses the test. PTT held at the start does nothing until released |
| Host, `sharedPttTest.c` | With only the port started and nothing reading it, cable data never reads as PTT, also after the buffer is full |
| Host, `uiFlowTest.c` | Each refusal in section 6 leaves the radio as it was. Save, Clear, Undo. Leaving waits for the write and always restarts. A failed restart |
| Builds | Each radio in scope with the menu on and off, zero warnings, stack check, and the size recorded here |
| Attended bench, no RF | Mark survives the restart on each radio. Power cycle returns to normal. Cable traffic during calibration. Switch-off time |
| Attended bench, RF | PTT test per level into a dummy load, by the owner. Automated tests transmit only with `--allow-rf` |

The debug link is silent, so automated hardware tests can check only before the entry and after the exit. The slot
values and the restart reason can be read then.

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
| The planned host task park, never built | `plan-599-quiesce.md` |

**The last review's blockers:**

| Blocker | With the boot mode |
|---|---|
| SNMP writes a setting during calibration | Gone. SNMP does not run |
| Debug link reboot loses a pending Save | Gone. The debug link does not run |
| Calibration opens over a TFTP upload left by PPP | **Reduced, not gone.** The entry restart could cut that upload, so check 2 must also ask TFTP. A codeplug write resumes at the next start; a contact database upload has to be repeated |

**Not solved:**

- A line held low with no data reads as PTT (section 4).
- A cable with nothing talking on it is not detected (section 6).
- Other restarts, such as the debug link's own reboot, can still cut a TFTP upload. That is a separate bug.
- Accuracy still depends on the user's wattmeter and load.
- The radio receives nothing in calibration mode, and entry and exit each take a full start.
- The AnyTone radios: out of scope (Owner). On the AT32 build the menu also fails the stack check
  (`config/crucible.mk:146-155`).

## Alternatives

| Alternative | Why not |
|---|---|
| Keep PR 599 and add each missing check | Every review found another path |
| Park the host task while the menu is open | Eight findings, each needing more handover code |
| Key held at power-on | Hard to discover, needs a free key on each radio. The reason byte could support it later |
| Separate calibration firmware | An extra install, though option A in section 7 is close to it for three radios |

## Open questions

| # | Question | Recommended |
|---|---|---|
| 1 | How do the DM-1701, MD-UV380 and MD-9600 get the menu? | Option A, the hotspot image, once the slots are shown to survive both installs |
| 2 | Is a refusal based on *sessions* enough, given that an idle cable cannot be seen? | Yes, with the unplug notice on the page before the restart |
| 3 | Should calibration mode leave by itself after a long idle time? | No |

## Not checked

| Claim | State |
|---|---|
| The reason byte survives the restart | `docs/spec/crash-log.md` section 6 records it for STM32F4 and HR_C7000 bench radios, a reboot reading `software`. A comment in `platform/hrc7000/crash_hrc.c:6-8` still says unverified. Not confirmed for each radio in scope |
| Menu size on radios other than the DM-32UV and the AT32 AT-D578UV | Estimate |
| Menu sizes and the 6,944 bytes free | From PR 599's description and review, not measured here. The table's image sizes were read from the v0.16.1 package |
| Size of the boot mode | Not measured |
| Calibration slots survive a change between the normal and hotspot images | Not checked |
| SNMP, debug link reboot and TFTP blockers | From the review. The TFTP retry code and the host link's PPP end were read only in part |
| A test transmission stops at once on a restart | A comment in `platform/hrc7000/platform.h:326` says the transmitter goes off first. Not checked on the STM32F4 |
| Radio start with the hold already set | `radio_sm_init` was not traced far enough to list every place that tunes or starts a mode |
| Whether a GPS module or an audio path needs its own gate | Not checked |
| DM-36 input | It builds on the DM-32UV's board files (`boards/dm36/board.mk:5-6`). Its PTT was not traced separately |
| Drive limits and calibration on the DM-36, DB25-D PRO and STM32F4 radios | Not checked |
| Nothing above has run on a radio | True for the whole record |
