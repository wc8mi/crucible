<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
# Flash rewrite test

A bench test of a radio's NOR data flash (`CONFIG_FLASH_REWRITE_TEST`, `core/storage/flash_rewrite_test.c`). It answers
one question: does the chip take zeros over bytes that are already programmed, and the same bytes a second time, with
no erase between? The data sheets don't say. The answer counts for one JEDEC ID, not for a radio model.

The switch is off by default and is not part of `CONFIG_BENCH_DIAG`. The build stops when a release name is set, and
on a board without `BOARD_FLASH_REWRITE_TEST := y`. A board that includes another board's `board.mk` does not get the test
with it. The maximal build leaves it out. An image without the switch is byte for byte the image from before it, so the
switch is not in its `off=` list: `BENCH_ONLY` in `config/features.mk` names it. The Makefile makes that list, and
`tools/release.py` reads the Makefile's (`make print-off`) for the manifest. The host drives it with
`rfoundry_debug.py flash-rewrite` over debug link command 0x2B ([debuglink.md](debuglink.md) 3.33). The steps for a
person are in [docs/testing/flash-rewrite-test.md](../testing/flash-rewrite-test.md).

## 1. The sector

One 4 KB sector: the last but one of the native codeplug area, `native_addr + native_size - 8192` in the board's flash
map. No request carries an address. `test_sector()` computes it before every read, write and erase, and rules it out when:

- the map has no native area, or the area is not whole sectors inside the chip
- another area of the map touches the sector
- the erase unit is not 4 KB, or the flash rewrites blocks elsewhere (`replace`: NAND behind a sector layer)
- the native area starts with the native codeplug's mark

The sectors below and above it are only read, for their checksums. The last sector of the area is not used, because a
manufacturer's firmware may point at it.

## 2. What the sector holds

| Holds | How it is told | START | CHECK | CLEAN | DISCARD |
|---|---|---|---|---|---|
| blank | two whole reads, all FF | yes | | yes | yes |
| cut run | the marker, and the record is not finished | yes | | yes | yes |
| waiting | the marker and a finished record | | yes | | yes |
| passed | also the whole pass mark | | yes | yes | yes |
| failed | the marker and any byte of the fail mark; or a finished record without the marker, or whose bytes are not right | | | yes | yes |
| other | not blank, and none of these | | | | yes |

Page 0 holds the marks:

| Offset | Bytes | Mark |
|---|---|---|
| 0 | 16 | The marker, the text `CRUCIBLE REWRITE` |
| 32 | 24 | The record: magic, JEDEC ID, the checksums of the sectors below and above, the host's time, CRC-32 |
| 56 | 1 | 0 once the record was read back right: the record is finished |
| 64 | 8 | The pass mark, `7F` then `PASSED` and 0, written one byte at a time in that order |
| 128 | 8 | The fail mark, zeros. Any byte that is not FF counts |

### 2.1 Which bytes may differ

**A byte may differ from its expected value only where a cut write of this test can have left it so.** Everything else is a
failure. Each byte of the sector has one expected value at each step, and CHECK reads all 4,096. The rule gives one
exception:

| Bytes | In CHECK |
|---|---|
| The pass mark, before CHECK writes it | May be as far as a cut CHECK got: whole bytes, then one byte in which zeros of the mark may be missing, then FF. A cleared bit that the mark has set, or a byte out of order, is a failure |
| The pass mark, after CHECK wrote it | Exactly the mark. The whole sector and the two sectors beside it are read again before PASS is said |
| The marker, the record and the byte at 56 | Exactly as written. The byte at 56 is written last, so a damaged record behind it was changed and not cut |
| The fail mark, the unused bytes and pages 6 to 15 | FF |

One bit is left that nobody can tell: bit 7 of the pass mark's first byte is the first one that a cut CHECK clears. That is why
this byte clears no other bit.

A state that is only told from the marks is never a pass:

- A single bit that comes back in the byte at 56 reads as a cut run. After a START that ended well, any state but "waiting" is
  a failure. The host tool and the instructions say so.
- "Passed" says that the mark is there. The result is PASS only when a CHECK has read all of it back. CHECK can run again on a
  passed sector, and then writes nothing.
- A fail mark that the chip did not take leaves "waiting". The radio refuses START, CHECK and CLEAN until it is turned off, and
  DISCARD works.

Every job also wants the whole sector read out over the debug link since it last changed, so the host has it on file.
CHECK wants a restart since the pattern was written, and the same JEDEC ID. START wants a known ID.

A power cut while the marker is written, or during an erase, can leave "other". Nothing but DISCARD erases that. DISCARD
has the same single sector as every job.

## 3. The steps

One round:

1. Erase, also when the sector reads blank: a cut erase can leave a sector that reads blank and is not firm. Read it
   twice, all FF.
2. Page 0: the marker.
3. Pages 1 to 5: a fixed pattern of mixed bits. Read the whole sector.
4. Page 1: zeros over the first half.
5. Page 2: 64 bytes, one at a time, each written to zero 100 times.
6. Page 3: the satellite store's four bytes, first `43 4D 49 D4`, then `43 4D 49 54` over them.
7. Page 4: the same pattern again over the first half.
8. Read the whole sector 100 times. Compare the checksums of the sectors beside it.

After each write the whole page is read back and compared. Pages 6 to 15 stay FF and are compared too.

START does ten such rounds and an eleventh whose pattern stays, with the record and the byte that finishes it, each read
back. CHECK does step 8 on it after a day without power, writes the pass mark and reads everything once more.

Any difference ends the job and leaves a fail mark, so that a new START is refused. CLEAN and DISCARD write zeros over the
record first, so that a cut erase can't leave a pattern that looks as if it waits for its check. What such a cut leaves
reads as "failed", or as "other" when the marker is gone.

## 4. Tasks and locks

The housekeeping task runs the job in slices of about 100 ms (`flash_rewrite_poll`). It takes the storage lock for one
slice at a time, so other tasks can use the flash between slices. Each slice looks for the marker first.

## 5. What a pass does not show

- A bit that reads right but is weak. The day without power makes that less likely, no more.
- A second write over a byte whose first write was cut.
- Anything about a chip with another ID.

- A change of the one bit that 2.1 names.

`tests/host/flashRewriteTest.c` runs the test against the simulated flash: good and bad chips, every refusal, each bit of page
0 and one bit of every other byte changed during the day off, marks that were not written, a power cut at each byte of the
pass mark, and one at every single unit of a short run.
