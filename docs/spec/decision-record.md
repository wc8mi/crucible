<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Decision record

Two 4,096-byte flash sectors that hold one small answer, for example which of two banks the radio uses. A change of any
size can then take effect all at once: fill the bank that is not in use, check it, and write the new answer last. After a
power cut the radio has the previous answer or the new one, never a mixture.

**Nothing uses this yet.** `core/storage/decision_record.c` has no caller, so the linker leaves it out of every image. It
is the first part of a codeplug sync that is all or nothing. No radio stores a decision record today, and nothing here
has been tried on a radio.

## 1. What can go wrong

| Fault | What the record must stand |
|---|---|
| A write is cut | Only the bytes of that write are in doubt. Each bit may read old or new, and differently at each start, until the byte is written again or its sector is erased |
| An erase is cut | Every bit of that sector is in doubt in the same way. Other sectors are not |
| A read, write or erase reports an error | The same as a cut at that place |
| A sector cannot be read | The answer is "cannot tell", never a guess |

A body with a checksum is taken never to become valid by chance. A body whose own write was cut may read as valid once and
as damaged later. A single mark may read either way.

**On NAND** the record sits on the sector layer ([nand-sectors.md](nand-sectors.md)) and needs three things from it:

1. A sector whose write or erase has finished stays finished.
2. A cut write or erase never harms another sector.
3. A cut one shows its old or its new content afterwards, never nothing.

The layer gives all three when a cut page reads the same from then on. It has a gap when a cut page reads differently at
each start, and a fix for that belongs in the layer, not here. Until it is fixed, this page
promises nothing for such pages on a radio with NAND, although the runs found no fault ([section 6](#6-tests)).

## 2. Layout

Each sector holds one entry and room for one note. All numbers are little-endian. A byte not listed is never written.

| Offset | Size | What |
|---|---|---|
| 0 | 32 | Entry body: magic `CFDC`, format (1), answer, two zero bytes, entry number (4), identity (16), CRC-32 of bytes 0-27 |
| 64 | 64 | Entry steps, one byte each, written to 0 in order |
| 128 | 4 | Seal: zeros once the steps are certain |
| 256 | 8 | Note body: magic `CFDN`, CRC-32 of the magic |
| 320 | 64 | Note steps, one byte each |

The answer (one byte) and the identity (16 bytes) belong to the caller. The highest step that is 0 decides:

- **Entry:** odd means that the entry counts, even or none means that it does not.
- **Note:** odd means "cannot be trusted" (raised), even or none means canceled.

| State | When |
|---|---|
| `DECISION_MADE` | At least one entry counts. The higher number answers |
| `DECISION_NONE` | Both sectors can be read, neither holds an entry that counts, and no note is raised |
| `DECISION_UNKNOWN` | A sector cannot be read or settled, both entries count with the same number, or a note is raised |
| `DECISION_NEWER` | An entry has a higher format number. Nothing is written, not even by a start |

## 3. Order of the writes

Each write below is read back, and the next one starts only when it matches.

**Start** (`decision_start`), before the answer is used. An entry with a valid body and no seal was perhaps cut, so what
was read is made certain: the step that was read is written again, then the step two above it, which means the same, then
the seal. A body that is not valid was cut before its first step and is nothing for certain. An entry that cannot be
settled makes the answer "cannot tell".

**Prepare** (`decision_prepare`), before the caller touches the place that the next answer names. It wipes the sector that
does not answer:

1. When the sector holds a canceled note, write its step again and the step two above it.
2. Write zeros over the entry body, then over the note body.
3. Erase the sector and check it.

The zeros are finished before the erase begins, so a half-erased sector cannot show an old body again. The first decision
ever wipes both sectors. If the sector that answers holds a note, that note's step is made certain first (see "Recovery").

**Write** (`decision_write`), once the caller has filled that place and compared it: the body with the next number, then
step 1, then the seal. The caller may say "done" only after it returns true.

| Cut in | The next start finds | Answer |
|---|---|---|
| Prepare: zeros | An entry with a lower number, or none | Old |
| Prepare: erase | No body, whatever the steps read | Old |
| The caller's own writes | The record as it was | Old |
| Write: body | No step yet | Old |
| Write: step 1 | Settled one way or the other before anything uses it | Old or new |
| Write: seal | Step 1 was finished, and settling keeps its meaning | New |

After a flash error, `decision_prepare` and `decision_write` refuse until the next `decision_start`. `decision_write`
also refuses without a successful `decision_prepare` before it.

**Recovery** from "cannot tell" is a complete new decision. It is refused when neither sector can be read. Otherwise O is
the sector that can be read (or the one with a raised note; sector 1 when both can be read and none is raised), and T the
other:

1. If O has neither a valid entry nor a raised note, wipe O. If it has a raised note and no valid entry, write zeros over
   its entry body.
2. Raise the note on O: its body, then the step that was read again, then the steps above it until an odd one is certain.
   An entry on O that still has no seal then gets zeros over its body, because its steps are used up.
3. Wipe T, even when it cannot be read.
4. The caller fills its place. Write the new entry to T, with a number above every number seen.
5. Cancel the note on O with the next step. This is the last write.

A cut before step 5 is finished leaves "cannot tell", and the caller does the recovery again. A cut in step 5 may give
the new answer or "cannot tell".

**Room.** Every decision starts with an erased sector, so nothing fills up over the years. Two places can use up steps:

- **Settling.** Each cut inside the same few writes uses two of the 64 steps. After about 30 such cuts in a row, with no
  finished start between them, the record says "cannot tell". It never picks the wrong answer, and a recovery clears it.
- **The note.** A recovery that is cut again and again uses its steps. Once the note is above step 56 and T is wiped, the
  note is raised on T, O is wiped, and the two change places. Steps above 56 only ever mean "raised", so the note never
  runs out.

**A recovery that was cut while it raised its note** can leave a step that reads either way. If it reads as canceled, the
old answer is back and a normal decision follows. That decision makes the canceled step certain first. Otherwise a later
start could say "cannot tell" after a decision that succeeded.

## 4. What the caller must do

- Call `decision_start` once at each start, and use no answer before it returns.
- Give the record two sectors of its own, next to each other. Nothing else may write there.
- Call `decision_prepare` before the first erase of the place that the next answer names.
- Compare what it stored with what was sent before it calls `decision_write`.
- On "cannot tell" and "newer format", stop using what the answer names, and say so to the user.

The functions take the storage lock themselves and wait for the flash.

## 5. Writing zeros again

On NOR, sections 2 and 3 write zeros over bytes that were programmed before: a step again when a start is not sure of it,
and both bodies before an erase. A byte gets no bit back from 0 to 1. The question is whether the chip allows a second
program of the same byte without an erase between. The data sheets were read for every data flash part that the tree names
(2026-12-24):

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
writes: a body gets one, and a step gets one for each start that is cut at that place.

Before the first caller ships, this needs an answer from the makers or a bench test on each part. Every write is read
back, so a chip that ignores the second program and still reads a wrong bit gives an error, not a wrong answer. A byte that
reads right and stays weak would not be seen.

**Flash with its own error correction** is a separate limit. Winbond's technical FAQ (read 2026-12-24) says that the W25Q12PW
must be programmed in aligned 16-byte regions and that no region may be programmed twice. The steps, one byte at a time,
cannot work on such a part. None of the parts in the table is described that way.

On NAND the question does not arise: the sector layer programs each page once.

## 6. Tests

| Command, in `tests/host` | What | In `make test` |
|---|---|---|
| `make run-decision-record` | `decisionRecordTest`, then `decisionRecordRuns.py`: 16 plans up to a small number of cuts, then 36 runs that break one rule each | Yes |
| `make decision-record-full` | The same plans to their full depth, and longer walks | No |
| `make decision-record-nand-weak` | `decisionRecordTest weak`: a cut NAND page reads differently at each start | No |

- **`decisionRecordTest`** runs the code on a simulated NOR chip and on the NAND sector layer over a simulated NAND chip.
  It puts a cut or an error at every flash call of a start, a decision and a recovery, then a second fault in the start
  after it. A decision that then runs without a fault must succeed. It also puts more than a hundred faults in a row at
  one place, and has foreign bytes, a newer format, sectors that cannot be read, equal numbers and random walks from a
  fixed seed (20261224).
- **`decisionModelTest`** runs the same code through every order of cuts. A sector there is the set of everything it may
  show, and each start draws again.
- **`decisionRecordRuns.py`** breaks one rule at a time in a copy of the code or in the test's caller. Each of these runs
  must end in a fault. Otherwise nothing checks that rule.

### Results, 2026-12-24

A **state** is one content of the flash, with everything it may show. A **start** is one start of the radio from it.

| Run | Count | Faults |
|---|---|---|
| `make run-decision-record`, walks and cuts on the NOR chip | 125,570 runs | 0 |
| `make run-decision-record`, walks and cuts on the NAND layer | 15,302 runs | 0 |
| `make decision-record-full`, walks and cuts on the NAND layer | 144,070 runs | 0 |
| Full plan: decisions, NOR | 902 states, 135,249 starts | 0 |
| Full plan: decisions with sectors that cannot be read, NOR | 77,150 states, 23,770,987 starts | 0 |
| Full plan: decisions and the caller ID list, NOR | 58,546 states, 35,706,213 starts | 0 |
| Full plan: the list after older firmware worked on it, NOR | 53,347 states, 33,881,151 starts | 0 |
| Full plan: the list with sectors that cannot be read, NOR | 253,599 states, 91,026,247 starts | 0 |
| Full plan: decisions, NAND | 2,183 states, 372,843 starts | 0 |
| Full plan: decisions with sectors that cannot be read, NAND | 45,005 states, 7,992,204 starts | 0 |
| Full plan: decisions and the list, NAND | 82,955 states, 31,039,372 starts | 0 |
| Full plan: the list after older firmware worked on it, NAND | 77,189 states, 29,027,409 starts | 0 |
| Full plan: the list with sectors that cannot be read, NAND | 186,955 states, 48,870,722 starts | 0 |
| `make decision-record-nand-weak` | 122,879 runs | 0 |
| One rule of the record broken | 26 runs | 26, as expected |
| One rule of the caller broken | 10 runs | 10, as expected |

With foreign bytes in the sectors, the decision plans gave the same counts and no fault. With a record in a newer format,
nothing was written.

**The NAND sector layer today.** It does not hide a cut page that reads differently at each start. In the weak page runs a
sector of the record read differently at the next start 4,579 times, and 1,098 of those reads were blank or an error. The
record's answer stayed right each time, because it settles what it reads and has two sectors. The weak page runs stay
out of `make test`: they take several minutes and they test behavior the layer should not have. The rest of the codeplug
has no such protection. A caller needs the layer fixed first.

