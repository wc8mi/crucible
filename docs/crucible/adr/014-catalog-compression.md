<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 014. Translation catalogs: byte-pair encoded in flash, decoded by tr() into a frame arena

| | |
|---|---|
| Status | Proposed |
| Date | 2026-12-04 |
| Target | 0.12.0 (Regula u138) |
| Decides | How the language tables are packed in flash, how `tr()` gives back text it must first decode, how long that text stays valid and how the tests enforce it, what runs off the UI task, the switch, and its flash, RAM and time costs |

## Context

### 1. The problem

Two STM32 radios are nearly full. The release/0.10.0 CI (5cc3f3f3, 2026-12-04):

| Radio | Image | Free in the app region |
|---|---|---|
| DM-1701 | 724,916 B | 12,364 B |
| MD-UV380 | 726,136 B | 11,144 B |
| MD-9600 | 703,784 B | 33,496 B |
| DM-32 | 849,800 B | 51,320 B |
| DM-36 | 833,988 B | 67,132 B |
| DB25-D PRO | 787,396 B | 109,628 B |

The STM32 builds already use link time optimization, so that cannot help them again. Their largest block of read-only
data is the language tables.

### 2. The tables today

`tools/i18n.py` writes `gen/lang_tables.h`. Each built language has one table: its strings, NUL-separated
(`lang_<l>_text`), and a 16-bit offset for every eighth string (`lang_<l>_off`, `LANG_STRIDE` 8). With
`CONFIG_LANG_ANY`, a `tr_id_t` is a key number. `tr()` goes to the offset, steps over up to seven strings with
`strlen`, and returns a pointer into flash ([i18n.c](../../../core/ui/i18n.c)). An empty translation, or a key
at or past `TR_TRANSLATED` (a `TRX` key), returns the English (`tr_en()`).

Five radios build English and Spanish. The MD-9600 builds English only: there `tr_id_t` is the English literal and the
text sits in the code, not in a table. No radio builds Italian, French or Chinese.

| Table (DM-1701 keys) | Strings | Text | Index | Total |
|---|---|---|---|---|
| English | 1,565 | 22,212 B | 392 B | 22,604 B |
| Spanish | 1,450 | 22,572 B | 364 B | 22,936 B |

The strings are short: median 11 B, 90th percentile 26 B, 99th 57 B (English), longest 113 B (English) and 123 B
(Spanish).

### 3. Measurements

The prototypes and how to run them are in [014/](014/README.md). Each codec was checked by decoding every string of
every language back and comparing it with the original.

**Bytes.** Two codecs, laid out as the firmware would hold them, each with its own index:

- Order-0 Huffman: one canonical code per language, each block of eight strings on a byte.
- Byte-pair encoding (BPE): the most frequent byte pair becomes a byte value no string uses, repeated while a pair
  occurs at least three times. Pairs can contain pairs. NUL is never part of a pair, so stepping to a string is still
  `strlen`.

| Table | Today | Huffman | BPE (text + pair table + index) | BPE saves |
|---|---|---|---|---|
| English | 22,604 | 14,585 | 12,852 + 336 + 392 = 13,580 | 9,024 B (40 %) |
| Spanish | 22,936 | 14,437 | 12,947 + 322 + 364 = 13,633 | 9,303 B (41 %) |
| French (if built) | 20,692 | 13,413 | 12,961 | 7,731 B |
| Italian (if built) | 23,663 | 14,682 | 13,791 | 9,872 B |
| Chinese (if built) | 22,095 | 16,987 | 14,419 | 7,676 B |

Per radio, English and Spanish together, with each radio's own keys:

| Radio | BPE saves | Free today | Free after (before the code below) |
|---|---|---|---|
| DM-1701 | 18,327 B | 12,364 B | about 30.7 KB |
| MD-UV380 | 18,327 B | 11,144 B | about 29.5 KB |
| DM-32 | 18,778 B | 51,320 B | about 70.1 KB |
| DM-36 | 18,527 B | 67,132 B | about 85.7 KB |
| DB25-D PRO | 18,626 B | 109,628 B | about 128.3 KB |
| MD-9600 | 0 | 33,496 B | no change: it has no table |

Huffman saves about 16.5 KB on the same radios, 1.8 KB less than BPE.

**Code.** The BPE decoder is 112 B on the M4 and 124 B on C-SKY (`-Os`). The Huffman decoder is 154 B and 162 B.

**Time.** Instructions per `tr()`, counted in emulators: QEMU `mps2-an386` (Cortex-M4) with `-icount`, and XuanTie
QEMU `smartl` (CK803), whose timer counts one tick per instruction. These are instructions, not cycles. Both chips run
at 168 MHz. On the F4 a read from the flash tables can take wait states, so the cycles can be up to about twice the
instructions.

| Per `tr()`, average / worst key | M4, English | M4, Spanish | C-SKY, English | C-SKY, Spanish |
|---|---|---|---|---|
| Today: find the string, return the pointer | 201 / 1,120 | 217 / 1,200 | 213 / 980 | 222 / 1,020 |
| BPE: find the string, decode it into RAM | 404 / 2,320 | 438 / 2,360 | 426 / 2,309 | 457 / 2,383 |
| Huffman: the same | 7,212 / 46,200 | 7,772 / 49,480 | 7,860 / 50,334 | 8,468 / 53,918 |

BPE adds about 200 instructions to an average call and about 1,200 to the worst key.

**Calls and bytes per frame.** A local counter in the host build, never committed, counted every `tr()` and
`tr_en()` during each draw. It ran on every gallery screen (`uiSim`, `uiSimAir`) and through every UI flow test
(`uiFlowTest`):

| | Calls in one draw | Bytes in one draw |
|---|---|---|
| Busiest draw, UI flow tests (a 240x320 settings page) | 53 | 677 B |
| Busiest gallery screen (`uiSimAir`) | 41 | 516 B |
| Busiest gallery screen, 160 px class | 21 | n/m |
| Busiest gallery screen, 128x64 | 19 | n/m |
| Median gallery screen | 7 | n/m |

So BPE adds about 53 x 200 = 11,000 instructions to the busiest frame: about 65 µs at 168 MHz, or 130 µs at two cycles
an instruction. The UI draws at most every 50 ms (`FRAME_MIN_MS`), so that is under 0.3 % of a frame. Huffman would add
about 2.2 ms to the same frame.

**RAM headroom.** From the link of each image (release/0.10.0). CCM on the STM32 radios is full (99.6 %), so new RAM
goes in main RAM. The figure is main RAM above the statics and the link's minimums (4 KB heap region, 4 KB main stack).
The RTOS heap takes that space, so new statics come out of the heap's main region.

| Radio | Main RAM | Used at link | Above the link's minimums |
|---|---|---|---|
| DM-1701 | 131,068 B | 110,336 B | 20,732 B |
| MD-UV380 | 131,068 B | 111,008 B | 20,060 B |
| MD-9600 | 131,068 B | 104,240 B | 26,828 B (no change: no table) |
| DM-32 | 211,456 B | 199,808 B | 11,648 B |

### 4. Who holds a `tr()` pointer

Today a `tr()` pointer points into flash, and it is valid forever. Code may keep it, and some code does. A decoder
must write the text somewhere, so this changes.

An experiment found the holders. Every `tr()` and `tr_en()` result was copied into a 512 B arena that is filled with
`~` at each UI pass and at each wrap ([arena-experiment.diff](014/arena-experiment.diff)). Then the host suite and
the gallery ran:

| Holder | Found by | Result |
|---|---|---|
| `ui_toast()` keeps the pointer and draws it for `TOAST_MS` | 535 UI flow test failures: the toast shows `~~~~` | With `ui_toast()` copying its text, all of them pass |
| `i18nTest.c:89` compares `tr()` with `tr_en()` by pointer | 1 host test | A test fix (`strcmp`) |
| Anything else | The rest of the host suite and every gallery screen, compared with `docs/ux/screens` | 1,075 screens identical, pixel for pixel |

Code that runs off the UI task. A shared arena is not task-safe:

| File | Task | Today |
|---|---|---|
| `core/support/support_info.c` (`support_hw_line`) | the debug link (`debuglink_support.c`) and the UI (About) | `sb_str(b, tr(...))` |
| `core/satellite/ui.c` (`satellite_replace_job`) | a worker job | `str_copy(ev.text, ..., TR(...))` |
| `core/stubentry/stub_entry.c` | the stub hand-over, on the splash | `tr()` twice for `ui_draw_splash` |

## Decision

### 1. Byte-pair encoding, written by `tools/i18n.py`

With `CONFIG_LANG_COMPRESS`, `tools/i18n.py` writes each language's table as BPE: the encoded text, NUL after each
string, the offset every eighth string as today, and a 256-entry pair table (left and right byte; a left of 0 marks a
plain byte). The build packs one pair table per language, from that language's own text. With the switch off, it
writes today's tables.

Huffman is not used: it saves 1.8 KB less and takes about 20 times as long.

### 2. `tr()` and `tr_en()` decode into a frame arena

- They keep their signatures: `const char *tr(tr_id_t)`. The about 1,300 call sites (1,239 `TR(` and 67 `tr(` in
  `core/` on release/0.10.0) do not change.
- They decode into a 1 KB arena in main RAM and return a pointer into it. The busiest draw measured uses 677 B, so
  1 KB leaves about 50 % margin.
- The UI task resets the arena at the start of each pass of its loop, before it handles a key
  ([ui.c](../../../core/ui/ui.c) `ui_task`). One pass handles a key, ticks and draws.
- The arena always ends in NUL, and every decoded string ends in NUL. A pointer kept too long reads other text.
  It cannot read past the arena.
- If a pass fills the arena, the arena starts again from 0 and counts the wrap.

### 3. The rule

**A `tr()` or `tr_en()` pointer is valid until the end of the current pass of the UI task. Code that keeps text
longer copies it, or uses `tr_sb()`. Code on another task uses `tr_sb()` only.**

The rule goes in [i18n.h](../../../core/ui/i18n.h) beside the existing `tr_id_t` rule, in
[translating.md](../../dev/translating.md), and in [gotchas.md](../../spec/gotchas.md).

`tr_sb(sbuf_t *b, tr_id_t id)` decodes straight into the caller's `sbuf_t`, with the same fallback, using only the
stack. It is safe on any task, and it is the one form for text that crosses tasks, as AGENTS.md asks of `sbuf_t`.

### 4. Opacity and fallback

- `tr_id_t` stays opaque. The decoder takes the key number. Nothing outside `i18n.c` sees the encoding.
- An empty translation is encoded as its NUL alone. `tr()` tests the first byte before it decodes and falls back to
  `tr_en()`, as today. A `TRX` key falls back as today.
- Without a language (`CONFIG_LANG_ANY` off, the MD-9600), `tr()` stays the identity on the literal. That build has
  no arena and no decoder.

### 5. Enforcement

| Check | Where | What it catches |
|---|---|---|
| The poisoned arena | Every host build with the switch on: each reset and each wrap fill the arena with `~` | A pointer kept past its pass shows `~~~~` in the UI flow tests' toast, title and row checks, and in the gallery |
| Overflow fails | Host builds: a wrap inside one pass fails the test and names the screen | A screen whose text no longer fits the arena in one pass |
| Gallery compare | `make -C tests/host ui-gallery` with the switch on, before the change merges | A screen that draws other text. Every committed screen must stay identical |
| Task check | Firmware with `CONFIG_DIAG` (on by default): `tr()` compares the running task with the UI task's handle, once that task runs, and counts each mismatch | A new caller on another task |
| Debug link keys | `i18n.arena_max` (most bytes in one pass), `i18n.arena_wraps`, `i18n.off_task` in a debug link view | A HIL test crawls the menus on the radio, then reads `arena_wraps` 0 and `off_task` 0 |

Before the UI task starts, all code runs on one thread, and `tr()` may run there.

### 6. Call-site audit

| Class | How it is found | First pass (release/0.10.0) | Action |
|---|---|---|---|
| Used at once: passed to a draw, `sb_str`, `str_copy` or `fmt` call | Most sites | Safe under the rule | None |
| Kept in a local for the rest of the function | grep `= tr(` and `= TR(` | Safe under the rule | None |
| Kept past the pass: a function that stores a `const char *` argument in a static or in `ui_st` | grep in `core/ui` for stores of a `const char *` parameter. The poisoned host run | `ui_toast()` only. The banner title, the voice prompt text (`say_put`) and the Home hint copy or build their own text | `ui_toast()` copies into a 128 B buffer. The longest string is 123 B |
| Static tables and struct fields | grep `static const char *` set from `tr()`, and `TRN` in tables | Tables hold `tr_id_t` (`TRN`) and translate when they draw. No static holds a `tr()` result | None. A new one fails the poisoned run |
| Off the UI task | grep `tr(` and `TR(` outside `core/ui`, then follow each caller to its task | `support_info.c` (debug link), `satellite/ui.c` (worker job), `stub_entry.c` (stub hand-over) | `support_info.c` and `satellite/ui.c` use `tr_sb()`. Confirm that `stub_entry.c` runs before the UI task, else `tr_sb()` |
| Two or more at once | Read the sites | `ui_find.c:261` (a name and its English), `stub_entry.c:56` (two lines) | Safe: one pass, under 1 KB |
| Compared by pointer | grep `tr(...) ==` | `i18nTest.c:89` only | `strcmp` |

The poisoned host run proves only what the tests reach. A screen that no flow or gallery shot opens is covered by
the rule, the review, and the HIL crawl's `i18n.arena_wraps` and `i18n.off_task`.

### 7. The switch and its cost

`CONFIG_LANG_COMPRESS`, in `config/features.mk` and `core/config.h`, default y. It needs `CONFIG_LANG_ANY`, so the
MD-9600 build is unchanged. It gets the build docs line and the feature matrix row in the same pull request. CI builds
each radio with it off, as `[ci] matrix`.

| Cost | Value |
|---|---|
| Flash saved, net | About 17.8 KB on the DM-1701 and MD-UV380. The tables save 18.3 KB. The decoder (112-124 B), `tr_sb()`, the arena handling, the toast copy and the debug link keys cost an estimated 0.5 KB, to be measured in the pull request |
| RAM | About 1.2 KB of main RAM: the 1 KB arena, the 128 B toast copy and counters. On the STM32 radios that is 6 % of the 20 KB above the link's minimums, taken from the RTOS heap's main region |
| Time | About 200 instructions more per average `tr()`. The busiest frame measured: about 65 µs more at 168 MHz |

### 8. Tests

- `i18nTest`: every key of every built language decodes to the same text as the plain table. The empty-translation
  and `TRX` fallbacks. `tr_sb()` into a short buffer cuts the text and keeps the NUL.
- `tools/i18n.py --self-test`: the encoder round-trips every catalog, including Italian, French and Chinese.
- The poisoned arena and the overflow check run in every host test with the switch on, so every future UI test
  checks the rule.
- A HIL test, opt-in (`tests/hil/features.toml` entry `lang_compress`): crawl the menus in Spanish, then read
  `i18n.arena_wraps` 0, `i18n.off_task` 0 and `i18n.arena_max`.
- On the radio: `tasks.heap_min_free` stays at 2048 or more with the arena in place.

## Options considered

| Option | Flash | Why not |
|---|---|---|
| Order-0 Huffman per string, decoded in `tr()` | Saves about 16.5 KB | 1.8 KB less, and about 20 times as slow: about 7,200 instructions an average call, 2.2 ms in the busiest frame |
| Decode into the caller's `sbuf_t` at every call site, no arena | The same saving, no arena RAM | About 1,300 call sites and every drawing call that takes `const char *` change. A large diff in RadioFoundry's files makes every upstream merge expensive (CRUCIBLE.md rule 1) |
| A ring of fixed slots (for example 8 of 128 B) | The same | "Valid for N calls" fails on a settings page with 53 calls in one draw. The rule would depend on the screen |
| Compress Spanish only | Saves about 9.3 KB | Half the gain. The same code and rule |
| Leave Spanish out on the STM32 radios | Saves 22.9 KB | Users lose a language they have now |
| Word dictionary or LZ | Not measured | More code than BPE. For strings with a median of 11 B, BPE already removes 40 % |

## Consequences

- The DM-1701 and MD-UV380 get about 18 KB of flash back, more than they have free now. The other radios with
  Spanish get about 18.5 KB.
- `tr()` text has a lifetime. A pointer kept too long shows other text on the screen. It never crashes, and the
  host tests catch it where they reach.
- `tr()` is for the UI task only. The other tasks use `tr_sb()`.
- About 1.2 KB of main RAM, and a few tens of microseconds a frame.
- Changes in RadioFoundry's files stay small: `i18n.c`, `i18n.h`, `tools/i18n.py`, one call in `ui.c`, `ui_toast()`
  in `ui_app.c`, two callers, and the tests. An upstream change to those files can conflict.
- The MD-9600 gains nothing and pays nothing.

## Questions for the owner

| No. | Question | Recommended |
|---|---|---|
| Q1 | Accept BPE with the frame arena and the rule above? | Yes |
| Q2 | Turn the switch on for every radio that builds a language, or only the two full STM32 radios? | Every radio: one code path to test. The C-SKY radios get about 18.5 KB too |
| Q3 | Arena size: 1 KB (busiest draw 677 B), or 768 B with less margin? | 1 KB |

## Plan

After acceptance, in the 0.12.0 release branch:

1. The host-side pieces: `tools/i18n.py` BPE tables and their self-test, the decoder, `tr_sb()`, the arena, the
   poisoned host arena, the overflow check, `ui_toast()` copying, `i18nTest`. Switch off by default in this step.
2. The callers: `support_info.c` and `satellite/ui.c` to `tr_sb()`, `stub_entry.c` checked, `i18nTest.c:89`.
3. The switch on, the debug link keys and the task check, the build docs, the feature matrix row, the rule in
   `i18n.h`, `translating.md` and `gotchas.md`. Measured flash and RAM per radio in the pull request. Gallery
   identical.
4. The HIL test, and a row in the 0.12.0 test sheet: a menu crawl in Spanish on the DM-1701 and the MD-UV380, then
   read the `i18n.` keys and `tasks.heap_min_free`.
