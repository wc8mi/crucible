<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
# Flash rewrite test: instructions for the owner

This test checks whether a radio's data flash chip accepts a second write to the same bytes. How it works:
[flash-rewrite-test.md](../spec/flash-rewrite-test.md). It is built for the DM-32UV only and has **not yet run on a radio**.

It uses one unused 4 KB sector, 0xFFE000. It erases and writes nothing else.

**Time:** about 10 minutes (an estimate), then a day with the radio off, then about 2 minutes.

## Before you start

- The bench image is a complete firmware. Install it only if you decide to.
- Don't use a radio that has the codeplug sync prototype on it.
- Back up the codeplug, and keep the normal image you will go back to.
- Turn off **Settings > Power saving > Auto power off**. Charge the battery.
- Don't do a factory reset until the test is cleaned up. It would find the test's data in that area.
- Choose a folder outside the repository for the files, here `~/flash-test`.
- Open a terminal in the repository's folder. Every command below is typed there, and needs
  [uv](https://docs.astral.sh/uv/), which brings Python's serial port library along.

### Find the port of the programming cable, once

The radio talks to the computer through its programming cable, which has a port of its own. Plug the cable into the
computer and the radio, turn the radio on, and list the ports:

```
uv run --no-project --with pyserial python3 -m serial.tools.list_ports -v
```

The cable's port is the one that is missing when you unplug the cable and run the command again. On a Mac its name is like
`/dev/cu.usbserial-1420` or `/dev/cu.wchusbserial1420`, on Linux like `/dev/ttyUSB0`. Set it, with your name in place of
this one:

```
export RFOUNDRY_PORT=/dev/cu.usbserial-1420
```

That counts for this terminal window only. Set it again in a new window, as you will need to after the day off. The name
can also change when the cable goes into another socket.

## 1. Build and install the bench image

```
tools/docker/csky-toolchain/run.sh make BOARD=dm32 CONFIG_FLASH_REWRITE_TEST=y BUILD=build/flash-rewrite
```

The image is `build/flash-rewrite/rfoundry_dm32.bin`. Install it as you install any image you build
([building.md](../dev/building.md)). On a release commit, add `RELEASE=` to the build command.

## 2. Run the test

```
uv run --no-project --with pyserial python3 tools/rfoundry_debug.py flash-rewrite status
```

It must say `holds       blank`. If it says anything else, stop and send the output: the data is not from this test. Then:

```
uv run --no-project --with pyserial python3 tools/rfoundry_debug.py flash-rewrite start --out ~/flash-test
```

`start` first saves the sector's 4,096 bytes to a file (all FF, which shows that nothing was lost), then shows rounds 1 to
11. It ends with: *all rounds passed. Turn the radio off for a day, then run check*. That is **not a pass yet**.

If the cable comes off, the radio goes on with the test. Plug the cable in, wait 10 minutes, and get the result with:

```
uv run --no-project --with pyserial python3 tools/rfoundry_debug.py flash-rewrite status --out ~/flash-test
```

## 3. Wait a day, then check

Turn the radio off with its power knob for at least 24 hours. Then turn it on, set the port again if this is a new terminal
window, and run:

```
uv run --no-project --with pyserial python3 tools/rfoundry_debug.py flash-rewrite check --out ~/flash-test
```

| Output | Meaning |
|---|---|
| `result      PASS` | The chip passed. The result counts only for the chip type in the line `flash chip` |
| `result      FAIL: ...` | **Stop.** Any difference is a failure. Keep all output and files. Do not repeat the test to get a pass |
| `refused     ...`, or `check refused` with the hours to go | Nothing was written. The line says why |
| `check refused` because the sector does not hold what it works on | **Also a failure**, if `start` said that all rounds passed and you ran nothing but `status` since: the test's own marks changed while the radio was off |
| `result      not known` | The cable came off. Plug it in and run `check` again |

Only `check` says PASS, and only after it has read its own mark back. When the power fails during `check`, run it again.

Send the `.txt` and `.bin` files from the folder, also after a pass.

## 4. Clean up

After a pass, and also after a failure once you have kept the files:

```
uv run --no-project --with pyserial python3 tools/rfoundry_debug.py flash-rewrite clean --out ~/flash-test
uv run --no-project --with pyserial python3 tools/rfoundry_debug.py flash-rewrite status
```

`status` must say `blank` again. If `clean` refuses, see the next section.

Then install the normal image. Settings and the codeplug stay as they are. For DMR voice, use an image that has the voice
codec in it: the [Crucible flasher](https://tinker.wc8mi.net/crucible/) adds it, and in your own build it is the file whose
name ends in `_codec.bin`. An installation through the radio's update mode erases the codec that was there before. You can
delete `build/flash-rewrite` afterwards, so that nobody installs the bench image by mistake.

## If something goes wrong

There is a way on after every failure. The tool names it in its last line. It depends on what `status` says after `holds`:

| `holds` | What happened | What to do |
|---|---|---|
| `a run that failed, or whose marks changed` | A failure, or a `clean` that lost power | Keep the files, then `clean` |
| `a run of this test that was cut` | The power failed during `start` | Run `start` again. It begins from round 1. After a `start` that said that all rounds passed, this is a failure: keep the files, then `clean` |
| `a finished run's pattern` | It waits for its check | Run `check` after the day. To give the pattern up, or after a failure that could not be marked, use `clean --discard` |
| `data this test does not know` | The power failed during an erase or the first write | `clean --discard`, if this test was the last thing that ran |
| `no usable test sector, or it can't be read` | The radio cannot use the sector now | Turn the radio off and on, then run `status`. If it stays, stop and send the output |

```
uv run --no-project --with pyserial python3 tools/rfoundry_debug.py flash-rewrite clean --discard --out ~/flash-test
```

`clean --discard` saves the 4,096 bytes to a file like every other command, then erases that one sector, whatever it holds.

| Message | What to do |
|---|---|
| `can't open /dev/...` | The port is wrong, or another program has it. Close the other program, or find the port again |
| `no answer to command ...` | The radio is off, or not on this cable. Check both, then run the command again |
| `this firmware has no flash rewrite test` | The normal image is installed, not the bench image |
| `the radio did not get the request` | Nothing was written. Run the command again |
