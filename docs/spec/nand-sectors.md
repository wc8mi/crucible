<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 David Behnke -->

# NOR-like sectors over NAND

The core's storage (`core/settings`, `core/storage`, [settings-store.md](settings-store.md)) expects a NOR flash:
4 KB erase units, bytes programmed at any length and alignment, several programs into one erased unit (a settings
record, then its commit word). A NAND chip has none of that: 2 KB pages programmed once each and in order, 128 KB
erase blocks, bad blocks. `drivers/flash/nand_sectors` presents a region of NAND blocks as a device of 4 KB sectors
with NOR semantics. The board turns it into its `hal_flash_t`; [feature-matrix.md](../feature-matrix.md) says which boards have NAND. It is generic: the chip is reached through `nand_dev_t` (read, program with an optional internal data move,
erase, the bad-block mark), and there is no RTOS in it.

## 1. Records

A **record** is the content of one logical sector at one moment. A data record is two pages (half 0 holds sector
bytes 0-2047, half 1 bytes 2048-4095). An erase record is two pages too and says the sector reads 0xFF: half 0 is a
data page of 0xFF that names the sector, half 1 has the erased kind. Every write or erase
of a sector programs a new record somewhere else (copy on write). The old one stays as it was until its block is
erased, which happens only once nothing current is left in the block and what replaced it is finished (section 7).

Every page carries 16 bytes in its spare area at spare offset 8 (column 2056). Spare bytes 0-7 stay erased: byte 0
is the factory bad-block mark, and the vendor firmware may keep its own block marks at bytes 4-5 (they are left alone).

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | Sequence number, little-endian. One per record (both halves carry the same), always growing |
| 4 | 2 | Logical sector |
| 6 | 1 | Half: 0 or 1 |
| 7 | 1 | Kind: 0x5D data, 0xE5 erased |
| 8 | 4 | CRC-32 of the page's 2048 data bytes |
| 12 | 4 | CRC-32 of "NSL1" and bytes 0-11. A spare area that doesn't check isn't ours |

CRC-32 is IEEE 802.3, reflected, initial value and final XOR 0xFFFFFFFF.

A **mark** is one page of the erased kind for a sector number no region has. Only the start step (section 3) writes
marks. Firmware from before the start step skips them, as it skips every sector number past its device.

| Mark | Sector | Meaning |
|---|---|---|
| START | 0xFFFE | First page of a block the start step fills. The data CRC field holds the first sequence number of the oldest start block this one replaces, or its own number |
| SEAL | 0xFFFD | The start step's copies are complete. There are two, because one that reads right may itself be the page a cut stopped |

An earlier release wrote erase records of one page (the erased kind, half 0). They read as before and get their second
page when they are next moved.

## 2. The stream

Pages are written as one stream. One block is open at a time and fills in page order; every record takes the next
sequence number. So blocks ordered by their first sequence number, and pages in page order, list the records oldest
first. This is what lets the mount rebuild the map without storing a sequence number per sector in RAM.

A block takes no more pages after any failed program (the page may look blank, and the mount stops reading a block
at its first blank page), and after a mount (the last page programmed before a power cut may look blank while half
programmed, and a NAND page must not be programmed twice). The pages left over are reclaimed with the block. A block
whose first page fails is erased (or retired) at once: nothing else is in it, and left as it is it would look like
foreign data (section 4) to the next mount.

## 3. Mount

| Step | What |
|---|---|
| Bad blocks | The bad-block mark of each block (`block_bad`) |
| Foreign data | Each block is classified (section 4). If any holds foreign data the mount fails with status `NAND_SECTORS_FOREIGN`, the stats name the first such block and the count, and nothing is programmed or erased |
| Order | The first valid spare area of each block gives its first sequence number |
| Scan | Blocks oldest first, pages in order until the first blank one. A data record counts when both halves are there with the same sequence number and sector. A complete record replaces the sector's entry in the map, and so does an erase record. An erase record stays current until the sector is written again: an older record may still be in a block whose erase was cut |
| Verify | Every current data record is read whole and checked against its data CRCs. A page that fails (torn by a power cut after its spare area was programmed, or decayed) is set aside, up to 8, and the scan runs again: the record before it counts |
| Start step | Records that may be unfinished are written again (below). Nothing was erased before this |
| Torn records | For a torn record the start step didn't replace, the content the scan fell back to is written again (or an erase record), so the torn one is never the newest again. These writes collect garbage first like any write |
| Next | Sequence numbers go on after the highest seen. Writes go on after the start step's seals, or in a fresh block |

The mount erases no block because nothing current is in it. Such blocks, and those with nothing of ours, are erased when
they are next used.

**The start step** runs when something was written since the last one. It opens one free block and writes, in order: a
START mark, a new copy of each sector whose record may be unfinished (the new content if it reads whole now, else the
old), the current records of the emptiest blocks if 2 or fewer blocks would be free otherwise and they fit, and two
SEALs. A block that may hold the last finished record of a sector is not erased before the second seal. What may be
unfinished is:

| Region | Listed |
|---|---|
| With a start block | The last record of the newest block that isn't a start block, and every start block after it. If the newest block is a start block with both seals and no later record, nothing is listed and nothing is written |
| Without one (an earlier release wrote it, or its start blocks have been collected) | The last record of every block. The step then costs up to one copy per block, once |

A start block without a seal is ignored by the next mount, which does the step again from the same records. With one
seal it holds everything the start blocks it replaces do. When a cut in a row of starts has used up the free blocks, a
start block that a later one replaced is given up first, then the newest block if everything in it is still elsewhere.
If no block can be found the region is still readable and saves are refused until the next start.

## 4. Foreign data

The region may hold data the layer didn't write: a vendor firmware that used those blocks after all, or an older
layout. The layer never erases it. Every block it hasn't proved its own is classified from its first and last pages
(page 1's spare area too) before it is used. The rules apply in this order:

| Block | Rule | Treatment |
|---|---|---|
| Ours | A valid record on page 0 or page 1 (the layer erases a block itself before programming page 0, so the whole block is ours; page 0 may be one of ours that read back wrong) | Mounted |
| Foreign | Page 0 or the last page reads back without an ECC error, isn't erased throughout (data and spare area), and has no valid record | The mount fails; nothing touched |
| Ours | Otherwise, a valid record on the last page | Mounted |
| Torn | Page 0 or the last page is unreadable (ECC fails), the other unreadable or erased: what a power cut leaves of ours (a half-programmed page, a torn erase). Firmware that writes with the chip's ECC on leaves pages that read clean | Erased when it is next used |
| Blank | Both pages erased throughout | Erased when it is next used |

The check runs again just before any block not known to be ours is erased, so a read error at the mount can't lose
a block: one found foreign then is set aside (counted in the stats) and the layer goes on in the other blocks.

What it doesn't see: foreign data only in a block's middle pages, with its first and last pages erased. Reading
every page of every free block at each boot would cost about 2000 page reads on a 32-block region. Clearing a
region that holds foreign data is the owner's decision, made outside the layer.

## 5. Write and erase

| Operation | What happens |
|---|---|
| Read | From the current record's page; 0xFF for an unwritten or erased sector. Only the bytes asked for are read |
| Write | For each sector touched: the new content's CRCs are worked out from the old record and the new bytes, without a page buffer. A write that would set a 0 bit to 1 is refused whole, as NOR can't do it. A write that changes nothing programs nothing. Otherwise two pages: each half is the old page moved inside the chip (`program` with a source page, the NAND's internal data move) with the new bytes and the spare area loaded over it, or programmed from an all-0xFF buffer when there is no old page or the write covers the whole half. Each page is read back (spare area exactly, data by CRC) before the map moves to the new record |
| Replace | The whole sector takes new content of any bits (`nand_sectors_replace`): the same two pages as a write, without the NOR rule, and no erase record before it. One record, so a power cut leaves the old or the new sector. An old page that can't be read doesn't stop it. `hal_flash_t.replace` offers it to `core/storage`, which rewrites a codeplug sector with it instead of its journal (the journal, the erase and the program add up to 11 page programs) |
| Erase | An erase record (two page programs), unless the sector is unwritten or erased already |

A failed attempt goes again on the next pages, up to 3 times.

## 6. Space, wear and bad blocks

| Topic | Rule |
|---|---|
| Garbage collection | Before a new block is opened, while 2 or fewer blocks are free: the block with the fewest current pages is emptied (its current records moved to the stream under new sequence numbers, data moved inside the chip and read back), then erased |
| Wear | Blocks are opened in turn round the region. Every 16 blocks opened, the block holding the oldest data is emptied the same way, so blocks full of data that never changes take their turn too |
| Factory bad blocks | Never programmed or erased |
| A block the chip reports failing | Program failure: the block takes no more pages, its current records are moved out first, then it is retired. Erase failure: retired at once. Retiring erases it if it can and programs page 0 to 0x00 throughout (the factory bad-block form) |
| A page that reads back wrong | Written again elsewhere; the block is kept (only the chip's own failure status retires a block, so a bug can't retire the region) |

The region must hold the whole logical device plus 3 blocks: each logical sector takes two pages, erased ones
included, and a save leaves one block free for the start step. Blocks that go bad come off the spare ones. With fewer
than 3 good blocks beyond the data, saves can be refused (`nand_sectors_write`, `_replace` and `_erase` return false)
and what was saved stays readable. A block needs room for the start step's marks and copies: 8 pages at least, and
enough for one copy per block of the region to finish a first start after an earlier release in one step.

## 7. Power cuts

The rule holds for a chip that behaves like this: a cut write changes only the page being written. Until that page's
block is erased, the page may read as the old state, the new state, a mix or an error, and differently at each start. A
cut erase may leave any content in that block, also differently at each start. A page never passes its CRC by chance, but
one whose own write was cut may read whole once and fail later.

1. A record is **finished** only when something written after it shows so: a later page in its block, the first record
   of a later block, or a seal.
2. A block is erased only when every record that replaced something in it is finished.
3. At the mount, a current record that isn't shown to be finished is written again and sealed before any older copy is
   erased and before any save.

| Cut during | After the mount, and after every later one |
|---|---|
| A write or erase record | The old sector or the new one. Other sectors don't move |
| Garbage collection's or wear leveling's copy | The same content: the original is still in the block being emptied |
| A block erase | That block held nothing current, and everything that replaced its records is finished |
| The start step | The step runs again from the same records. A start block cut between its seals is copied whole into the next one |

Several cuts can follow each other. Each one inside the start step can hold back one more block until a start finishes.

Known limits:

- A block's first page that was cut, reads without an ECC error and has no valid spare area looks like foreign data
  (section 4): the mount refuses the region and touches nothing. The check is as it always was.
- Flash that goes from this layer to a release without the start step and back: that release leaves a record unfinished
  when it is cut, and after the return it can be taken for finished, because later writes follow it. At the first start
  after an earlier release, a one-page erase record that doesn't show can't be known of either.
- That release, after a cut, may refuse saves in a region with only 3 spare blocks. What was saved stays readable.
- When cuts in a row have used every free block, a start block is given up if its second seal reads right at one start and
  fails at the next. No test run has reached this.
- `nand_blocks`, the block-mapped device for large read-mostly data, is separate and doesn't follow this rule: a cut in
  the last page of a block's copy can bring the block's old content back later.

## 8. Cost

| Item | Size |
|---|---|
| RAM, per sector | 2 bytes (the map) |
| RAM, per block | 6 bytes (current pages, flags, first sequence number) |
| RAM, fixed | About 244 bytes, 128 of them the read buffer. No page buffer: rewrites move pages inside the chip, reads go straight to the caller |
| Mount | One spare-area read per programmed page, plus a 2 KB read for every page of current data, plus two full page reads for each block that isn't ours (the foreign-data check). After a session with writes, the spare areas a second time and the start step: START, two pages per listed record, two seals, and the erase of the block they go to unless it is erased. When few blocks are free the step collects garbage too, so it can fill that block |
| A write | Two page programs and reads, plus a read of the old pages to work out the CRCs |
| A replace | The same: two page programs (a CPS commit; a whole 1.06 MB codeplug takes 542 programs and 8 to 10 block erases) |

## 9. Testing

| Test | What |
|---|---|
| `tests/host/nandSectorsTest.c` | On a simulated NAND (one program per page, in order; programs only clear bits; internal data move; factory bad blocks; worn blocks; a page that reads back wrong): writes, erases, the NOR rules, remounts; thousands of rewrites with garbage collection and wear leveling (every block erased a similar number of times); a full device; foreign data (a block whose first page, last page or whole content someone else wrote, of three kinds, alone or among our blocks: the mount refuses and the chip is unchanged byte for byte; our blocks with a foreign-looking page; a torn first page; foreign data the mount missed found before the erase; a first page the chip fails to program, then a power cut); a power cut at every operation of a sector write, a small write, an erase, and the same with garbage collection, under two random histories, each in three ways (a half-programmed page ECC can't read, a page whose spare area made it but not all its data, a page left blank) and a torn erase. After each cut: every sector old or new, never mixed, others unchanged, a torn page dealt with once, and more writes and a remount still consistent. Then the open-firmware CPS on top (`core/cps`, `core/codeplug`) through `replace`: a whole codeplug written twice (the second time every byte changes, so every sector needs 0 to 1 bits), read back before and after a power cycle, the protected areas refused, the page programs per sector counted against the journaled path, a power cut at every operation of a CPS sector commit (six sectors, three tear kinds, with garbage collection running) with the sector old or new and everything else unchanged each time, and a channel written by the CPS showing up in `core/codeplug` after the session closes. Then `core/storage` and `core/settings` on top: saves loaded after reboots, the ring and garbage collection, a journaled sector rewrite, a cut at every operation of a save |
| `tests/host/nandPowerTest.c` | The fault model of section 7 on a simulated NAND: a cut at every point of a small edit, a sector replace, a two-sector edit, an erase record, garbage collection, wear leveling and the start after each, in regions with 5 and 3 spare blocks; random chains of 2 to 8 cuts, a full and a nearly full region of 32 blocks, long lives with many cuts, blocks that go bad until saves stop, flash passed between this layer and the release before the start step (built from git), and starts that write nothing. After each: several starts, every sector compared, more saves. The host tests do a quick run; `make -C tests/host -j6 nand-power` does the complete sets |
| `tests/host/spiNandTest.c` | The SPI NAND driver's write side at the bus |
