<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Decision record

Two 4,096-byte flash sectors that hold one small answer, for example which of two banks the radio uses. A change of any
size can then take effect all at once: fill the bank that is not in use, check it, and write the new answer last. After a
power cut the radio has the previous answer or the new one, never a mixture.

**Nothing uses this yet.** `core/storage/decision_record.c` has no caller, so the linker leaves it out of every image. It
is the first part of a codeplug sync that is all or nothing. No radio stores a decision record today, and nothing here
has been tried on a radio. Two things must be settled before one does: the NAND layer's promises ([section
4](#4-what-the-nand-layer-must-promise)) and the bench test of the NOR chips ([section 8](#8-writing-bytes-again)).

## 1. What can go wrong

| Fault | What the record must stand |
|---|---|
| A write is cut | Only the bytes of that write are in doubt. Each may read old or new, and differently at each start, until it is written again to the end or its sector is erased |
| An erase is cut | Every bit of that sector is in doubt in the same way. Other sectors are not |
| A read, write or erase reports an error | The same as a cut at that place, but the power stays on and the calls go on |
| A sector cannot be read | The answer is "cannot tell", never a guess |

A body with a checksum is taken never to become valid by chance. One whose own write or erase was cut may read as valid at
one start and as damaged at the next.

Two rules follow from this, and the whole design rests on them:

1. **Nothing is used before it is certain.** Certain means that the write or erase that made it has finished. What a
   start only reads may be gone at the next one.
2. **"Cannot tell" is an entry like the others.** It is written, settled and ended in the same way as an answer.

## 2. Layout

Each sector is a list of 32 entries of 128 bytes, filled from the first place. All numbers are little-endian. A byte not
listed is never written.

| Offset in the entry | Size | What |
|---|---|---|
| 0 | 32 | Body: magic `CFDC`, format (1), answer, kind (0: answer, 1: "cannot tell"), a zero byte, number (4), identity (16), CRC-32 of bytes 0-27 |
| 32 | 4 | Seal: zeros once the steps are certain |
| 64 | 64 | Steps, one byte each. The highest one that is 0 decides: odd (counted from 1) means that the entry counts, even or none that it does not |

The answer (one byte) and the identity (16 bytes) belong to the caller. A "cannot tell" has no number and no identity.

**The last entry that counts speaks for its sector.** Between two answers the higher number wins. A "cannot tell" beats
whatever the other sector holds, and only a later entry in its own sector ends it.

| State | When |
|---|---|
| `DECISION_MADE` | At least one sector has an answer, and nothing below applies |
| `DECISION_NONE` | Both sectors can be read and neither has an entry that counts |
| `DECISION_UNKNOWN` ("cannot tell") | A sector cannot be read or settled; a sector says so; both answers have the same number, or one has the highest number there is; or an entry has a kind, a zero byte or a format 0 that nobody writes |
| `DECISION_NEWER` | An entry that can be read has a higher format number |

The highest number, 4,294,967,295, is never written: after 4,294,967,294 `decision_prepare` refuses, and the answer stays. An
entry with the highest number reads as "cannot tell", and the recovery starts again at 1.

**Newer firmware.** A newer format must keep the first five bytes and the checksum of a body in their places. The start
looks for it in all 64 places before it writes anything, and a read error elsewhere does not hide it. The two later calls
look again. Where it is found, nothing is written. (A NAND layer that is not settled comes first: then the record says
"cannot tell", and also writes nothing.) An entry of a newer format whose own body cannot be read is not
noticed.

## 3. Order of the writes

Each write below is read back, and the next one begins only when it matches.

**Start** (`decision_start`), before the answer is used. Both sectors are read first. Then an entry with a valid body and
no seal was perhaps cut, so what was read is made certain: the step that was read is written again, then the step two
above it, which means the same and lies above anything a cut may have left, then the seal. A sector that can be read is
settled even if the other one cannot. Otherwise a radio with one damaged sector would have none to rely on for a recovery.

**Prepare** (`decision_prepare`), before the caller touches the bank that the next answer names. It wipes the sector that
does not answer, and refuses when the one that answers cannot be read any more. The first decision ever wipes both.

**A wipe:**

1. On NOR, write zeros over all 32 bodies. A sector that cannot be read is not erased. On NAND neither applies: an erase
   there leaves the old sector or a blank one, and it works on a sector that cannot be read.
2. Erase the sector.
3. Read it: all bodies, steps and seals must be blank.

The zeros are finished before the erase begins, so a half-erased sector cannot show an old entry again. All bodies need
them, not only the one that counts: an erase that is cut could take away the step that ended an entry and leave the rest.

**Write** (`decision_write`), once the caller has filled the bank and compared it: the body with the next number, then
step 1, then the seal. The caller may say "done" only after it returns true.

| Cut in | The next start finds | Answer |
|---|---|---|
| Prepare | An entry with a lower number, or none | Old |
| The caller's own writes | The record as it was | Old |
| Write: body | No step yet | Old |
| Write: step 1 | Settled one way or the other before anything uses it | Old or new |
| Write: seal | Step 1 was finished, and settling keeps its meaning | New |

**After a failed write, erase or check** `decision_prepare` and `decision_write` refuse until the next `decision_start`.
`decision_write` also refuses without a successful `decision_prepare` before it. `decision_prepare` may be called again
before `decision_write`; it starts over.

**What the caller can say after `decision_write`,** without a restart:

| It returned | `ready` | What it means |
|---|---|---|
| True | False | Written. Every later start gives the new answer |
| False | False | This call wrote nothing. The next good start gives the result before |
| False | True | The write began and did not finish. Only the next `decision_start` tells whether the new answer counts |

`ready` keeps saying so until the next `decision_start`, whatever is called in between. `state` stays the result before, or
is "cannot tell" when the NAND layer stopped being settled.

**On NAND** the record asks the layer's `settled()` at the beginning of each call and after every change
it makes ([section 4](#4-what-the-nand-layer-must-promise)). It keeps no earlier "true". Once the layer says false, the result is "cannot tell"
and everything is refused until the next `decision_start` that finds it true.

**Recovery** from "cannot tell" is a complete new decision. K is a sector that this start could read and settle: the one
that says "cannot tell", else the one with fewer entries. X is the other one.

1. Write a new "cannot tell" on K, also when K has one: that one may be half wiped and look whole at this start only.
2. Wipe X, and write "cannot tell" in its first place.
3. Wipe K.
4. The caller fills the bank. Write the new answer in the second place of X.

From step 1 on, one sector always holds a "cannot tell" that is certain. The new answer ends it with one write, in the
same sector. A cut before that leaves "cannot tell", and the caller does the recovery again.

**When the list on K is full** (32 entries), after some 30 cut recoveries in a row: on NAND the sector is replaced in one
step by one that holds only "cannot tell", and read back before X is wiped. On NOR there is no such step. If the last entry on K says "cannot tell" and X can
be read and does not, the entry on K is certain, because K is wiped only once X has one. The recovery then goes on without a
new entry. If the last entry on K is an answer, or X says "cannot tell" too, the recovery is refused ([limit
2](#5-known-limits)).

### Why each cut is safe on NAND

There each small write makes a new copy of the whole sector, so a cut leaves the sector before it or the one after it. The
table lists every operation, its two readings, and what makes the answer certain. A new write, erase or replace needs a
row here before it goes into the code.

| Operation | Old reading, new reading | Why the answer is certain |
|---|---|---|
| New entry: body | Empty place, entry without a step | Neither counts |
| New entry: step 1 | No step, step 1 | No seal in either, so the start settles what it reads |
| New entry: seal | No seal, seal | Both mean the same |
| Settling: a step, the one two above it, the seal | A lower step, a higher one | Both odd or both even, so both mean the same |
| Erase in a sync | Older answer, blank | The other sector has the higher number |
| Erase in the first sync | Nothing that counts, blank | Both mean "never decided" |
| Erase in a recovery | Anything, blank | The other sector has a finished "cannot tell". Before that one is written, only a sector without an entry that counts is erased, so nothing is lost |
| Replace of a full list whose last entry is "cannot tell" | "Cannot tell" twice | Both mean the same |
| **Replace of a full list whose last entry is an answer** | **The answer, "cannot tell"** | **Only the layer: its start step fixes one of the two before the record reads** |

The last row is the only one whose two readings give different results and that the record cannot settle itself. This is
why it needs `settled()`.

## 4. What the NAND layer must promise

On NAND the record sits on the sector layer ([nand-sectors.md](nand-sectors.md)). It needs five promises:

1. A write, erase or replace that has finished stays finished.
2. One that is cut never harms another sector.
3. Once a start step has finished and `settled()` is true, each sector reads the same at every later start until it is
   written again. Which of the two contents a cut left is fixed by then.
4. An erase and a replace also work on a sector that cannot be read.
5. A save, or a copy that the layer makes itself, that fails in all its attempts without a power cut must not show up
   later as if it had worked. `settled()` turns false then, and every further write fails until the next start step has
   finished. The record cannot see such a failure in another sector, so this is the layer's to keep.

**`settled()`** is an optional function of `hal_flash_t` (`hal/hal_flash.h`), for flash with `replace` only. Where it is
missing or false, the record says "cannot tell" and writes nothing. **No flash driver sets it today**, so the record refuses to
work on every NAND radio.

**The layer in this tree does not keep the third promise.** Its own page promises old or new content after the mount
([section 7](nand-sectors.md#7-power-cuts)), and a torn page that reads differently at each start breaks even that. The
record gives wrong answers on it in the run for such pages ([section 7](#7-tests)). A repair of the layer is being written on
its own. **That run must pass before any NAND radio uses the record.**

## 5. Known limits

Nothing shows these to an operator today, because nothing uses the record. The first caller must.

| # | Limit | What the operator would see |
|---|---|---|
| 1 | **About 30 starts in a row, each cut in the same few writes that settle an entry.** Each one uses two of the 64 steps. After that the start can say "cannot tell", or change between that and the right answer. It never gives a wrong one | "Cannot tell which codeplug is complete". The radio does not transmit. One sync repairs it |
| 2 | **NOR: more than 60 recoveries in a row, each cut or failed,** fill both lists. Then a sync is refused for good, and the record has no way out | The same message, and each sync stops before it changes anything. Repair needs a tool that erases the two sectors |
| 3 | **NOR: a sector that can never be read again.** The record never erases what it cannot read: the zeros before the erase cannot be checked, and a cut erase could bring an old entry back | The same as for limit 2. If the sector can be read again at a later start, that start and the next sync work |
| 4 | **4,294,967,294 answers.** The next sync is refused | The answer stays. Each sync stops before it changes anything |

Limit 2 cannot come as a surprise: the operator has seen more than 60 syncs fail in a row by then. Limits 2 and 3 do not
exist on NAND, where a sector is replaced or erased as a whole.

## 6. What the caller must do

- Call `decision_start` once at each start, before the other two calls, and use no answer before it returns.
- Give the record two sectors of its own, next to each other. Nothing else may write there. A place that is not aligned,
  does not fit or has another erase size gives "cannot tell", and nothing is written.
- Call `decision_prepare` before the first erase of the bank that the next answer names.
- Not hold the shared storage buffer (`storage_buffer_acquire`) during `decision_prepare`: a recovery on NAND may need it.
- Compare what it stored with what was sent before it calls `decision_write`.
- After a `decision_write` that returned false, say "not taken" only when `ready` is false. When `ready` is true, say that a
  restart must show which codeplug counts ([section 3](#3-order-of-the-writes)).
- Look at the state again after each call: `decision_prepare` and `decision_write` set "cannot tell" when a NAND layer stops
  being settled.
- On "cannot tell" and "newer format", stop using what the answer names, do not transmit on it, and say so to the user.
- Say when a sync is refused or fails, and ask for a restart before the next try: nothing goes on without one. When a sync
  is refused before any write at several starts in a row, say that the radio needs repair (limits 2 and 3).

The functions take the storage lock themselves and wait for the flash.

## 7. Tests

| Command, in `tests/host` | What | In `make test` |
|---|---|---|
| `make run-decision-record` | The four parts below. About 18 seconds | Yes. With `SANITIZE=1` the same programs under the sanitizers, with fewer lives and no broken rules |
| `make decision-record-full` | Many more lives, and every place for one and for two faults. About two hours of processor time | No |
| `make decision-record-nand-open` | `decisionNandTest` with torn pages that read differently at each start. **It fails today**, so it is not in the normal set. `DRLAYER=<dir>` with `make -B` runs it on another copy of the layer | No |

- **`decisionRecordTest`**: 18 named tests, each on NOR and on NAND (a test for one kind of flash does nothing on the
  other). Each makes one fault that a review of this code found, or reaches one limit. It looks at the starts after that
  and then does the next valid thing: a sync that works and stays, or a refusal that changes nothing. `settled_ends` makes
  `settled()` turn false at each change of a start, a sync and a recovery. `failed_writes` makes the write of the answer fail
  in every way, and compares what the caller is told with what the next good start says. `decisionRecordTest <name>` runs
  one.
- **`decisionModelTest`**: the record against a model of the flash that keeps everything it may show. A **life** is a chain
  of starts and syncs with cuts, errors, sectors that cannot be read, writes that only claim to have worked and foreign
  content, up to 35 times the same fault. It ends with syncs that must work. A result that one start gave without an error
  must stay until something is written. On NAND a finished start step fixes what a cut left; a layer that could not finish,
  or that stops being settled at some change, is one of the faults. `faults` tries every place instead of drawing it.
- **`decisionNandTest`**: the record on the real sector layer over a simulated chip, with cuts at page programs and block
  erases, and with other sectors in use.
- **`decisionRecordRuns.py`**: the random lives, and 37 copies of the code with one rule broken in each (two of them break the layer's promise instead). Each copy names the
  test that must fail and the words it must fail with.

### Results

Runs of 2026-12-25, with fixed seeds. The runs that are not part of `make test` were made on commit a57ad4d69. The
order of the writes has not changed since. A round is one start or one sync with everything that is checked after it. No run
that must pass failed.

| Run | Rounds or lives | Faults |
|---|---|---|
| Named tests | 36 runs, 826,995 starts | |
| Random lives, NOR (8 seeds of 20,000) | 5,762,111 rounds | 2,208,381 |
| Random lives, NAND (8 seeds of 20,000) | 5,773,523 rounds | 1,507,625 |
| Every place for one and for two faults, NOR | 154,435,746 rounds | 129,041,462 |
| Every place for one and for two faults, NAND | 45,117,460 rounds | 39,989,148 |
| On the real NAND layer, torn pages that read the same at each start | 10,000 lives, 416,494 starts | 201,940 cuts |
| Rules broken on purpose | 37 of 37 found by the named test | |

The runs with one and two faults begin with two blank sectors, with foreign content, with zeros, and with a full list
whose last entry that counts is an answer or a "cannot tell".

`make decision-record-nand-open` fails: a wrong answer in 123 of 10,000 lives (seed 1). That is the layer's open promise
([section 4](#4-what-the-nand-layer-must-promise)).

**What the runs do not cover.** The model shows five readings for each torn place, not every combination of bits. A cut at
one place is repeated at most twice in the runs that try every place. The random lives repeat it up to 35 times. On the real
NAND layer, places are only drawn at random. Nothing ran on a chip.

If something called it, the code of commit cacdf1225 would take 1,838 bytes (Thumb-2). The code has grown since, and was
not measured again.

## 8. Writing bytes again

On NOR, the record programs bytes again that were programmed before, without an erase between:

- a step and a seal, when a start is not sure of them (zeros over zeros)
- every body before an erase (zeros over anything)
- the body of a "cannot tell" in a place where a cut write left nothing that can be seen. The bytes can differ from those of the cut write. That does no harm: each write is read back,
  and "cannot tell" still stands somewhere else. After a cut write of the answer that ends a recovery, that is the first
  place of the same sector. Else it is the first place of the other sector, or the other sector cannot be read

A byte gets no bit back from 0 to 1. The question is whether the chip allows it. The data sheets were read for
every data flash part that the tree names (2026-12-24):

| Part (JEDEC ID) | Data sheet read | What it says about the bytes to program | Written again over the same byte |
|---|---|---|---|
| Winbond W25Q128 (EF4018) | W25Q128FV; W25Q128JV revision M | "at previously erased (FFh) memory locations" | **Unknown**, and outside the use it describes |
| Winbond W25Q80 (EF4014) | W25Q80BV revision I | The same words | **Unknown**, and outside the use it describes |
| Winbond W25Q, other sizes (EF40xx) | None, no part is named | | **Unknown** |
| GigaDevice GD25Q128 (C84018) | GD25Q128E revision 1.4 | "for programming the memory", no condition | **Unknown** |
| GigaDevice GD25Q16C (C84015) | GD25Q16C | The same words | **Unknown** |
| Puya PY25Q128HA (852018) | Version 1.2 | "for programming the memory to be 0". For the best performance, "each Page being programmed only once". It leaves several programs in one page to an application note that was not found | **Unknown** |
| Boya 128 Mbit (684018) | BY25Q128AS revision 2.1, which has this ID. The tree names the ID, not the part | "for programming the memory", no condition | **Unknown** |

So no data sheet forbids it in words, none allows it in words, and none gives a limit for it. Each byte sees few such
writes: a body gets one or two, and a step gets one for each start that is cut at that place.

**No radio may use the record until its flash chip has passed the bench test below.** Every write is read back, so a chip
that ignores the second program and still reads a wrong bit gives an error, not a wrong answer. A byte that reads right
and stays weak would not be seen.

**Flash with its own error correction** is a separate limit. Winbond's technical FAQ (read 2026-12-24) says that the W25Q12PW
must be programmed in aligned 16-byte regions and that no region may be programmed twice. The steps, one byte at a time,
cannot work on such a part. None of the parts in the table is described that way.

On NAND the question does not arise: the sector layer programs each page once.

### What released firmware does already

It writes over programmed bytes without an erase in two places:

| Where | What it writes | When |
|---|---|---|
| Satellite store, `core/satellite/store.c` (`commit_transaction`) | Four bytes of a bank's header: first the "pending" mark `43 4D 49 D4`, later the "committed" mark `43 4D 49 54` over them. Three bytes get the same value again; in the fourth, one more bit goes from 1 to 0 | Each time satellite data or frequencies are saved, in every release from v0.9.0 to v0.15.0 |
| Sector journal, `core/storage/storage.c` | A zero over a mark byte | Only if an earlier write of the same mark was cut and still reads as not zero |

The other writers erase first or write only to blank bytes. They do program one page several times, at different bytes.

A satellite bank counts only when the second write reads back as "committed". So on a chip where a satellite update has
worked, one second write of the same bytes has worked too. That is weaker than what the record needs: the store writes
over a byte once for each erase and changes one bit, but the record writes zeros over a whole body and may write one step
byte many times. No record says on which chips the satellite updates ran.

### The bench test

The command is written on its own branch (`dbehnke/flash-rewrite-bench-017`), behind a build option that no shipped image
has. It takes the storage lock for each step, not from start to end, so that the radio goes on.

**The sector** is the last but one of the native codeplug area. The command takes it from the board's flash map
(`native_addr + native_size - 8192`), never from a typed address: 0xFFE000 where the area ends at 0x1000000. The last sector
of the chip is left alone. Released firmware writes nothing to this area; a factory reset of
releases before 0.17 erases it when its first word is 0x4E52444F. The test never touches 0x71E000 or 0x71F000 on any radio.
On a radio whose manufacturer's firmware may have used the area, the blank check in step 1 decides, not the map. A radio that has a converted codeplug is not used for the test.

1. Read the JEDEC ID and write it down. Read the sector twice: all 4,096 bytes must be FF, and the first word of the
   native area must not be 0x4E52444F. If the sector starts with the test's own marker, an earlier run was cut: erase the
   sector and start again. If it holds anything else, stop, and do not pick
   another sector. The command erases other content only on a separate order, after it was saved to a file.
2. Take a checksum of the sector below it and of the one above it.
3. Program the marker in page 0, and a fixed pattern of mixed bits in pages 1 to 5. Read back.
4. Write again, and read back after each write:
   - page 1: zeros over the first half, once, as a wipe does to a body
   - page 2: 64 bytes of the first half, one at a time, each written to zero 100 times
   - page 3: the satellite store's two writes
   - page 4: the same pattern once more over the first half, as for a "cannot tell" that is written again
   - page 5 and the second halves of pages 1 to 4 are not touched again
5. Read the whole sector 100 times. Each read must give zeros where zeros were written and the pattern everywhere else.
6. Erase the sector and read it blank. Do steps 3 to 6 ten times. Both neighbors must still have their checksums.
7. Do steps 3 to 5 once more, switch the radio off, wait at least a day, and read the sector again. Then erase it.

**Pass:** no read differs. A result counts for one JEDEC ID, not for a radio model, because one model can have different
chips. An ID that nobody has tested stays "unknown".

**If the power fails during the test,** no stored data is touched. The sector keeps the marker, and the next run cleans it
up. Until then a factory reset would find foreign data in the area, so finish the test first.

**What it cannot show.** A bit that reads right but is weak stays unseen; the day of waiting makes that less likely, no
more. The test does not write over a byte whose first write was cut, which is the case the record needs most. Switching
off by hand cannot hit a write that takes under a millisecond. The chip's software reset command in the middle of a write
could do it, as a second test, once each data sheet has been read for that.
