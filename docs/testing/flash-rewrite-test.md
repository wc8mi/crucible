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

## 1. Build and install the bench image

```
tools/docker/csky-toolchain/run.sh make BOARD=dm32 CONFIG_FLASH_REWRITE_TEST=y BUILD=build/flash-rewrite
```

The image is `build/flash-rewrite/rfoundry_dm32.bin`. Install it as you install any image you build
([building.md](../dev/building.md)). On a release commit, add `RELEASE=` to the build command.

## 2. Run the test

```
python3 tools/rfoundry_debug.py flash-rewrite status
python3 tools/rfoundry_debug.py flash-rewrite start --out ~/flash-test
```

`status` must say `holds       blank`. If it says anything else, stop and send the output. `start` first saves the sector's
4,096 bytes to a file (all FF, which shows that nothing was lost), then shows rounds 1 to 11. If the cable comes off, the
test goes on: connect again and use `status`.

It ends with: *all rounds passed. Turn the radio off for a day, then run check*. That is **not a pass yet**.

## 3. Wait a day, then check

Turn the radio off with its power knob for at least 24 hours. Then:

```
python3 tools/rfoundry_debug.py flash-rewrite check --out ~/flash-test
```

| Output | Meaning |
|---|---|
| `result      PASS` | The chip passed. The result counts only for the chip type in the line `flash chip` |
| `result      FAIL: ...` | **Stop.** Any difference is a failure. Keep all output and files. Do not repeat the test to get a pass |
| `refused     ...` | Nothing was written. The line says why |

Send the `.txt` and `.bin` files from the folder, also after a pass.

## 4. Clean up

```
python3 tools/rfoundry_debug.py flash-rewrite clean --out ~/flash-test
python3 tools/rfoundry_debug.py flash-rewrite status
```

`status` must say `blank` again. Then install the normal image the same way as the bench image. The normal image has no
such command. Settings and the codeplug stay as they are.

## If the power fails during the test

Run `status`:

- **a run of this test that was cut**: run `start` again. It begins from round 1.
- **data this test does not know**: the power failed during an erase or the first write. `status` shows how many bytes are
  not FF, and the first ones. `start`, `check` and `clean` refuse. If this test was the last thing that ran, use
  `flash-rewrite clean --discard --out ~/flash-test`. It saves the 4,096 bytes to a file, then erases that one sector. If
  you see this before the first `start`, the data is not from this test: stop and send the output.

To give up a pattern that waits for its check, use `clean --discard` too.
