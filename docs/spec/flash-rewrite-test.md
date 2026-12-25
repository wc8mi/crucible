<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->
# Flash rewrite test

A bench test of a radio's NOR data flash (`CONFIG_FLASH_REWRITE_TEST`, `core/storage/flash_rewrite_test.c`). It answers
one question: does the chip take zeros over bytes that are already programmed, and the same bytes a second time, with
no erase between? The data sheets don't say. The answer counts for one JEDEC ID, not for a radio model.

The switch is off by default and is not part of `CONFIG_BENCH_DIAG`. The build stops when a release name is set, and
on a board without `BOARD_FLASH_REWRITE_TEST := y`. The maximal build leaves it out. An image without the
switch is byte for byte the image from before it, so the switch is not in its `off=` list. The host drives it with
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
| cut run | the marker, no record of a finished run | yes | | yes | yes |
| waiting | the marker and the record | | yes | | yes |
| passed | also the pass mark | | | yes | yes |
| failed | the marker and any byte of the fail mark | | | yes | yes |
| other | not blank and no marker | | | | yes |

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

START does ten such rounds and an eleventh whose pattern stays, with a record: the JEDEC ID, the two checksums and the
host's time. CHECK does step 8 on it after a day without power and writes the pass mark.

Any difference ends the job and leaves a fail mark, so that a new START is refused. CLEAN and DISCARD write zeros over the
record first, so that a cut erase can't leave a pattern that looks as if it waits for its check.

## 4. Tasks and locks

The housekeeping task runs the job in slices of about 100 ms (`flash_rewrite_poll`). It takes the storage lock for one
slice at a time, so other tasks can use the flash between slices. Each slice looks for the marker first.

## 5. What a pass does not show

- A bit that reads right but is weak. The day without power makes that less likely, no more.
- A second write over a byte whose first write was cut.
- Anything about a chip with another ID.

`tests/host/flashRewriteTest.c` runs the test against the simulated flash: good and bad chips, every refusal, and a power
cut at every single unit of a short run.
