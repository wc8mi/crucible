<!-- SPDX-License-Identifier: MIT -->

# Testing

From a laptop with no radio to a radio on the SDR bench. The commands, flags and pass criteria are in
[docs/testing/README.md](../testing/README.md) and [tests/hil/README.md](../../tests/hil/README.md); this page says
what each level is for and where a new test goes.

| Level | Runs on | Command | Catches |
|---|---|---|---|
| Unit | the host | `make -C tests/host` | Wrong math, encoders, parsers, the settings format |
| Software in the loop | the host | `make -C tests/host` | Whole features against simulated chips: calls, data, hotspot, CPS, storage, the UI |
| Hardware in the loop | a radio on USB | `python3 -m pytest tests/hil -v -rs` | The real chips and timing; with flags, transmit and receive on air |
| Manual bench cases | the bench board and a person | `tools/bench/bench_line.py HOST run bench_tx ARGS` | What can't be scripted yet ([dmr-bench.md](../testing/dmr-bench.md)) |
| Release gate | the host | `JOBS=8 tools/ci.sh` | Everything above that needs no radio, plus every board's feature matrix with zero warnings, doc links and the license checks |

`tools/ci.sh` must pass before every merge ([Contributing](contributing.md)); what it runs step by step is in
[docs/testing/README.md](../testing/README.md) section 1. The CI workflows run its pieces per push and nightly
([CI](ci.md)).

| Also | Command | Details |
|---|---|---|
| Coverage | `tools/coverage.sh` (needs gcovr) | `build/coverage/index.html`; [CI, Coverage](ci.md#coverage) |
| Sanitizers | `make -C tests/host clean && make -C tests/host SANITIZE=1` | ASan and UBSan; any report fails the test. `RFOUNDRY_CI_SANITIZE=1 tools/ci.sh` adds it to the host step |
| Fuzzing | `RFOUNDRY_FUZZ_ITERS=1000000 make -C tests/host SANITIZE=1` | Seeded mutation loops over the parsers of untrusted input (`tests/host/fuzz.h`); `RFOUNDRY_FUZZ_SEED` varies the seed |

## Host tests

`tests/host/` holds one `*Test.c` per area and the simulators they share:

| File | Simulates |
|---|---|
| `sim/dmr_sim_modem.c` | A DMR modem: plays bursts into the call stack and records what it sends |
| `sim/sim_flash.c` | SPI flash, for the codeplug, the settings ring and the journal |
| `sim/ui_sim.c`, `sim/ui_png.c` | The UI's display and keys, with a script language and PNG output |
| `sim/split_sim_modem.c`, `sim/splitSim.c`, `sim/splitPairTest.py` | Two radios' cores in lockstep virtual time, for the split duplex repeater |
| `cpsSim.c` | The radio's side of the CPS protocol, for `tools/cps_client.py` and `cpsClientTest.py` |
| `snmpPeer.c` | An SNMP manager, for the agent's end-to-end test |
| `fuzz.h` | The seeded mutation fuzzer the parser tests use |
| `stubs/` | Stand-ins for services a test doesn't exercise |

The Makefile groups the tests into `run-*` targets (`run-core`, `run-ui`, `run-call`, `run-mmdvm`, `run-settings`,
`run-cps`, ...); `make -C tests/host` runs them all, [several at once](#running-the-suites-in-parallel). Each test compiles the firmware's own sources with the host
compiler, so a test exercises the code that ships. Test vectors come from the standards or are recorded from real
radios and the stock codec, never from other firmware.

To add a test: write `tests/host/<area>Test.c`, add its rule and a `run-<area>` target to `tests/host/Makefile`, and
hook it into `run` (`run: run-<area>`). Groups are named by the area or directory they test, never by a radio or
platform. `make -C tests/host check-run` (part of `run`) fails when a test in `TESTS` has no `./<test>` line in any
group; a program a test script drives (a simulated peer) goes in `HELPERS` instead. Build without warnings; ci.sh
fails on any. A parser of bytes from outside (USB, the air, the network) also gets a fuzz loop with `fuzz.h`.

A test of one board's own code (its calibration reader, its pin tables, its first stage) lives with the board, in
`boards/<b>/tests/`. Its `host.mk` adds the test to `TESTS` and to the `run-boards::` target. `tests/host` includes
every `boards/*/tests/host.mk`; a fragment names its own files through `HERE := $(dir $(lastword $(MAKEFILE_LIST)))`
in its prerequisites, and its recipes use `$<` and `$^`, since `HERE` changes with the next fragment. The binaries are built in `tests/host/` like the rest.
The firmware build only compiles the `*.c` directly in a board's directory, so these never reach an image. A driver
or platform test stays in `tests/host/`, named by what it tests, even when one radio needed it first.

### Running the suites in parallel

`make -C tests/host` builds the tests and runs their suites several at once (`tests/host/run_suites.py`).

| Command | Runs |
|---|---|
| `make -C tests/host` | Everything. As many compiles and suites at once as `JOBS`, else make's `-jN` (GNU make 4), else the CPU count |
| `make -C tests/host JOBS=1` | Everything, one at a time |
| `make -C tests/host run` | The plain recipes, one after another in the Makefile's order, stopping at the first failure |
| `make -C tests/host run-<area>` | One group |

The Makefile stays the only list of suites, and make gives the only verdict:

1. `make run` builds the tests with a shell that writes down each command of the `run`, `run-*` and `check-run`
   targets, with its environment, instead of running it.
2. The runner runs those commands, unchanged, several at once.
3. `make run` goes through the recipes again, one after another. Its shell answers each command with the status that
   command had in step 2, and runs a command that has none. The status of this make is the result.

So the same exit statuses give the same result as plain `make run`. What the runner reads from a command's text decides
when it starts, never whether it passed:

| Command in a `run-*` recipe | Starts |
|---|---|
| `./fooTest`, `./fooTest --flag`, `$(call summary,fooTest)` | As soon as a job is free |
| Any other (a file argument, a pipeline, a script) | After every command before it in its target |
| A program that is already running, or one of a `SHARED` set | When the other has ended |
| One that matches `ALONE` (it has real-time limits of its own) | By itself, after the others |

Targets don't wait for each other. So a suite that needs a file another one writes goes after it in the same target,
and names the file as an argument. Two suites that write the same file go in `SHARED` in `run_suites.py`.

Each suite's output is printed in one piece when the suite ends, with its result and time. A failure doesn't stop the
others. The end of the output names every failed suite.

As under plain make, the recipe judges its programs. `./fooTest; true` passes whatever `fooTest` does, and so does a
script that hides the failure of a program it starts. Write a recipe so that its status says whether the test passed.
`check-run` fails when a program in `TESTS` is in no recipe.

The runner differs from plain make in this:

| What | Here |
|---|---|
| A suite takes longer than `HOST_SUITE_MAX` seconds (default 1200) | Stopped with every process it started, and the run fails, even if the recipe ignores its status |
| A suite neither writes nor uses the CPU for `HOST_SUITE_IDLE` seconds (default 300) | The same |
| The build takes longer than `HOST_BUILD_MAX` seconds (default 3600) | The same |
| Suites run beside each other | Real-time limits and shared files matter: use `ALONE` and `SHARED` |
| A suite fails | The others still run |
| A suite leaves processes running | They run on, as under make, and are stopped at the end |

0 turns a time limit off, for example under a debugger.

### Sharing a computer between test runs

`tools/load_gate.py` starts a test run only when the computer has room for it, on Linux and macOS:

```
python3 tools/load_gate.py -- tools/ci.sh --steps host,python
python3 tools/load_gate.py --status
```

| Limit | Option (or `CRUCIBLE_LOAD_GATE_<OPTION>`) | Default |
|---|---|---|
| Runs at once | `--slots` | 2 |
| Seconds between two readings of the load and the free memory; at most one waiting run starts at each | `--interval` | 120 |
| The highest load average per core | `--max-load` | 0.75 |
| The least free memory, in GB | `--min-free` | 3 |
| The run's `JOBS`: its share of the cores | `--jobs` | cores / slots |
| Seconds a run may wait | `--max-wait` | 14400 |
| Seconds a run may take, 0 for no limit | `--max-time` | 10800 |
| Seconds without output, a new process or CPU use before a run counts as stuck, 0 for never | `--idle-time` | 1200 |

The life of a run, and the one place in the program that enforces each rule. Each rule has its own tests in
`tools/load_gate.py --self-test`:

| Step | Rule |
|---|---|
| Wait and admit | A run starts only when it is the first in the queue, a slot is free, and one reading is within both limits, all before `--max-wait` seconds have passed. The time is checked last, after each try, whatever the try found, and nothing comes between that check and the start. A run that is too late ends with status 75, and nothing was run |
| The clock | Intervals are measured on the clock that counts from the start of the computer and is the same for all processes. Setting the time has no effect. After a restart, the first run gets a reading at once |
| Run | The run lasts until the last of its processes is gone, not until the command ends. `--max-time` and `--idle-time` hold for all of it |
| Output | A thread of its own delivers the run's output and the gate's messages. When nobody reads them, the queue, the slots, the start and the time limits go on as usual |
| Release | One process, the run's keeper, waits in the queue and has the slot, and gives it up when all processes of the run are gone. When the gate is killed, the keeper stops the run. When the keeper is killed, the slot's record of the run's processes is left, and whoever takes the slot next stops those first. Only the process that has the slot does so |

The status is the command's only when every process of the run ended by itself. A process that the command leaves behind
and that never ends keeps the slot until a time limit stops it, and the run then fails.

Waiting runs start in the order they came. The gate prints why a run waits, again every minute.

The load average follows a new run with a delay, and the interval's default comes from that: 4 busy processes started on
an 8 core Linux computer showed 40 % of their load after 30 s, 65 % after 60 s and 84 % after 120 s. A shorter interval
can let a run in on a reading that misses much of the last one.

A stopped run ends with status 124, never as a success; the gate prints its limit and the processes that were still
running. The gate stops only processes the run started. Work done outside the run's processes, such as in a container,
shows neither CPU use nor output: name its log with `--progress-file`. All runs on a computer must use the same number
of slots. A gate inside a gated run starts its command at once.

**Limits.** On Linux the kernel reports every process of a run to the keeper, so none is missed. macOS has no such
record. The gate finds the run's processes there by their session, their parents and a variable in their environment. A
process that leaves the session, loses its parent and has cleared or hides its environment (Apple's own programs hide
theirs) can outlive its slot on macOS, and the time limits don't reach it. The same holds on Linux for a process that
does all of this when the keeper itself is killed with SIGKILL. The test suites start no such process.

## The UI simulator and the gallery

The UI runs unchanged on the host. Three tools use it:

| Command | Does |
|---|---|
| `make -C tests/host run-ui` | `gfxTest` (drawing) and `uiFlowTest`: replays every task flow of [task-flows.md](../ux/task-flows.md) against the press budgets of [usability-tests.md](../ux/usability-tests.md) on four display and key map pairs, and crawls every screen for the rules in [ui.md](../spec/ui.md) 7 |
| `tests/host/uiSim --geom 160x120i5 --script "ok 4" --out f.png` | Renders one screen after a key script. The options are in the header comment of `tests/host/uiSim.c`, the script tokens in `tests/host/sim/ui_sim.c` |
| `tools/beep_reel.py` | Makes `build/beep-reel/beep_reel.mp4`: every beep in the scene that sounds it, on the simulated screen, captioned. Needs ffmpeg built with libass (its `subtitles` filter draws the captions). `make -C tests/host run-ui` runs its checks without the video ([radio-features.md](../spec/radio-features.md) 4) |
| `make -C tests/host ui-gallery` | Renders every gallery screen at every display class into `docs/ux/screens/<class>/`, and one contact sheet per class into `docs/ux/screens/sheets/<class>.png` |
| `make -C tests/host ui-sheets [GEOM=128x64]` | The contact sheets only, into `tests/host/out/sheets/` (not committed): every gallery screen at 2x under its name on one page, to audit a layout change at a glance. `GEOM` takes any geometry `--geom` does |

The display classes are `160x120i5` (160x120 with 5 px hidden left and right), `160x128`,
`240x320i10x5` (16 colors, anti-aliased fonts one size up, 10 px hidden left and right and 5 px top and bottom),
`128x64`, `240x320` and `320x240` (landscape); [the wireframes README](../ux/wireframes/README.md) says which radio uses which.
The user manual uses the `160x120i5` images.

After a UI change, run `ui-gallery` and commit the PNGs with the change, so the review shows the difference. The
gallery target deletes and rewrites `docs/ux/screens/*/`; commit only what you meant to change. Commit the contact
sheet of each class whose screens changed. A new screen gets an
entry in the `gallery[]` table at the top of `tests/host/uiSim.c`.

## Hardware in the loop

The HIL tests drive a radio through the [debug link](debug-link.md): they press keys, read the radio's state and take
screenshots. Each test leaves the radio as it found it. Without a radio they all skip.

Opt-in flags allow what changes the radio or the air around it:

| Flag | Allows |
|---|---|
| none | Radio-only tests. Nothing transmits |
| `--allow-rf` | Transmitting, from the radio or the SDR bench |
| `--allow-service-stop` | Accepted and ignored: a bench board stops nothing |
| `--allow-usb-switch` | Switching the radio to USB network mode and back |
| `--allow-codeplug-write` | Writing the codeplug over CPS (backed up and restored) |
| `--allow-reboot` | Restarting the radio |

The full list, the options and the rig assumptions are in [tests/hil/README.md](../../tests/hil/README.md);
"Writing a test" there has the fixtures.

A skip is not a pass. Every skip names its kind, and a bring-up run (`tools/bringup.py run --radio <id>`) runs a
radio's feature checklist, fails a required test that skips for a reason its feature doesn't declare, and records the
result in `docs/testing/results/` ([tests/hil/README.md](../../tests/hil/README.md#bring-up-mode)).

## The SDR bench

A second station for on-air tests: one or two boards that serve the bench line protocol (`tools/bench/bench_line.py`).
They send calls, texts and data to the radio and check what the radio transmits (IDs, color code, slot timing, ramps, carrier
offset, FM tones and deviation). A board's address comes from `--bench-api` or `RFOUNDRY_BENCH_API`, never from files
in the repository. Setup and the manual cases: [docs/testing/dmr-bench.md](../testing/dmr-bench.md).

A bug found on the bench should end as a host test, so it stays fixed without the bench.
