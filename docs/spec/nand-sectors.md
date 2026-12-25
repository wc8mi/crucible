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
| START | 0xFFFE | First page of a block the start step fills. The data CRC field holds a sequence number: this block replaces every earlier block from that number on |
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
foreign data (section 4) to the next mount. When the second page of its first record fails, the block stays as it is
until the save is done: that record may read whole at a later start, and an erase that is cut could hide it at one start
and show it at the next.

## 3. Mount

| Step | What |
|---|---|
| Bad blocks | The bad-block mark of each block (`block_bad`), asked up to 3 times. If a block still doesn't answer, it may hold the newest records: the region reads what it can, writes nothing and refuses saves until a start gets every answer |
| Foreign data | Each block is classified (section 4). If any holds foreign data the mount fails with status `NAND_SECTORS_FOREIGN`, the stats name the first such block and the count, and nothing is programmed or erased |
| Order | The first valid spare area of each block gives its first sequence number |
| Scan | Blocks oldest first, pages in order until the first blank one. A data record counts when both halves are there with the same sequence number and sector. A complete record replaces the sector's entry in the map, and so does an erase record. An erase record stays current until the sector is written again: an older record may still be in a block whose erase was cut |
| Verify | Every current data record is read whole and checked against its data CRCs. A page that fails (torn by a power cut after its spare area was programmed, or decayed) is set aside, up to 8, and the scan runs again: the record before it counts |
| Start step | Records that may be unfinished are written again (below). Nothing was erased before this |
| Torn records | For a torn record the start step didn't replace, the content the scan fell back to is written again (or an erase record), so the torn one is never the newest again. These writes collect garbage first like any write |
| Next | Sequence numbers go on after the highest seen. Writes go on after the start step's seals, or in a fresh block |

The mount erases no block only because nothing current is in it. Such a block is erased when it is next used. The
exception is a free block that shows no record of ours: its erase or its first page may have been cut, and at a later
start it may show an old record with a sequence number that was given out again since. So before the first sequence
number of a session, in the start step or else in the first save, every such block is erased. The start step erases the
free ones among the blocks it gives up as well. A start after a session without saves writes and erases nothing.

**The start step** runs when something was written since the last one. It opens one free block and writes, in order: a
START mark, the copies, the current records of the emptiest blocks if 2 or fewer blocks would be free otherwise and
they fit, and two SEALs. A block that may hold the last finished record of a sector is not erased before the second
seal. The step fails when a block that may show old numbers can't be erased, or when a record it has to copy no longer
reads. It is tried up to 3 times, the last time after a block gave way if none is free.

One decision covers both what the step gives up and what it copies. It takes the newest block that isn't an unsealed
start block, the **source**:

| Source | Given up | Copied |
|---|---|---|
| A start block with both seals, nothing saved after it, no block after it | Nothing | Nothing is written |
| A start block with one seal | It, all that its own mark replaces, and every later block | Every current record in those blocks |
| Any other block | Every later block | Its last record, and every current record in those blocks |
| No start block in the region (an earlier release wrote it, or its start blocks have been collected) | As above | The last record of every block as well. The step then costs up to one copy per block, once |

Each try of a save goes to a new block when the one before failed, so a save that was cut in a later try leaves more than
one unfinished record. While the newest block begins and ends with one record of one sector, and the block before it ends
with a record of the same sector, that block is given up too, and the source is the next one.

A current record is the one the map has at this start: the new content if it reads whole now, else the old. Because the
copies follow from the map and from the blocks given up, no block is given up with a record that wasn't copied.

A start block without a seal is ignored by the next mount, which does the step again from the same records. With one
seal it holds everything the blocks it replaces do. One seal counts only if every page before it reads whole: a cut
erase can leave the seal and take copies. A block whose first page doesn't read and that shows no later save is taken
for a start block whose mark was cut. A start block with both seals is finished: a later one neither copies nor
replaces it. The mark of a start block that was itself replaced no longer counts.

Before it opens a block, the step counts the copies. If they and the marks don't fit in one block, it writes no START
mark and no seal and erases nothing. The count can only fail in a region without a start block. The step then lists
the newest block's last record alone, as it also does when such a region has fewer than 2 free blocks and as in a
region with a start block. In all other cases the copies fit:

| Listed | Pages needed | Pages there |
|---|---|---|
| One last record | START, 2, two seals: 5 | 8 or more |
| A start block with k copies and a seal | 1 + 2k + 2 | It held 1 + 2k + 1 itself, and the step that wrote it made sure of 1 + 2k + 2 |
| Every block (no start block yet), 32 blocks of 64 pages, 2 of them free | At most 1 + 2 x 30 + 2 = 63 | 64 |

When cuts in a row of starts have used up the free blocks, a start block that a later one replaced is given up first.
Otherwise the newest block is, but only if the region holds the same content for each of its records without it. For a
start block cut before its seals it is enough that the region holds the sectors, because its own mark says where they
came from. A start block with a seal, or one that was saved to since, is compared like any other: an earlier start may
have read both seals, and what the block replaces may have been erased after that. This also holds when only the record
of a cut save seems to differ: a source block whose erase was cut can look the same, and then the start block has the only
copy of a finished save. Saves are refused in that case, and the cut save can read old again at a later start (section 7,
the first exception). Both choices rest on what a cut page
reads at this start, so a sector can be lost here (section 7, known limits). If no block can be found the region is
still readable and saves are refused until the next start.

A start makes up to 4 attempts. At most one block gives way in a start. It can be the one the same start has just
failed to finish: the blocks it was to replace are all still there.

## 4. Foreign data

The region may hold data the layer didn't write: a vendor firmware that used those blocks after all, or an older
layout. The layer never erases it. Every block it hasn't proved its own is classified from its first and last pages
(page 1's spare area too) before it is used. The rules apply in this order:

| Block | Rule | Treatment |
|---|---|---|
| Ours | A valid record on page 0 or page 1 (the layer erases a block itself before programming page 0, so the whole block is ours; page 0 may be one of ours that read back wrong) | Mounted |
| Foreign | Page 0 or the last page reads back without an ECC error, isn't erased throughout (data and spare area), and has no valid record | The mount fails; nothing touched |
| Ours | Otherwise, a valid record on the last page | Mounted |
| Torn | Page 0 or the last page is unreadable (ECC fails), the other unreadable or erased: what a power cut leaves of ours (a half-programmed page, a torn erase). Firmware that writes with the chip's ECC on leaves pages that read clean | Erased before a session writes its first record (section 3) |
| Blank | Both pages erased throughout | The same |

The check runs again just before any block not known to be ours is erased, so a read error at the mount can't lose
a block: one found foreign then is set aside (counted in the stats) and the layer goes on in the other blocks.

What it doesn't see: foreign data only in a block's middle pages, with its first and last pages erased. Reading
every page of every free block at each boot would cost about 2000 page reads on a 32-block region. Clearing a
region that holds foreign data is the owner's decision, made outside the layer.

## 5. Write and erase

| Operation | What happens |
|---|---|
| Read | From the current record's page; 0xFF for an unwritten or erased sector. Only the bytes asked for are read |
| Write | For each sector touched: the new content's CRCs are worked out from the old record and the new bytes, without a page buffer. A write that would set a 0 bit to 1 is refused whole, as NOR can't do it. A write that changes nothing programs nothing (it returns false if the start step could not finish, section 7; so does a write of no bytes). Otherwise two pages: each half is the old page moved inside the chip (`program` with a source page, the NAND's internal data move) with the new bytes and the spare area loaded over it, or programmed from an all-0xFF buffer when there is no old page or the write covers the whole half. Each page is read back (spare area exactly, data by CRC) before the map moves to the new record |
| Replace | The whole sector takes new content of any bits (`nand_sectors_replace`): the same two pages as a write, without the NOR rule, and no erase record before it. One record, so a power cut leaves the old or the new sector. An old page that can't be read doesn't stop it. `hal_flash_t.replace` offers it to `core/storage`, which rewrites a codeplug sector with it instead of its journal (the journal, the erase and the program add up to 11 page programs) |
| Erase | An erase record (two page programs), unless the sector is unwritten or erased already |

A failed attempt goes again in another block, up to 3 times. The later attempts neither collect garbage nor level wear:
those would put a newer block behind the page that failed, and the next mount would take that page as finished. When a
save, or a garbage collection copy, fails in all of them, the session saves nothing more (section 7).

The first save of a session may erase free blocks first (section 3), at most every free block of the region. The layer
calls the board's `busy` between two erases, as in garbage collection, so tasks that don't use the NAND go on. In a
region in use it is about one block a session. In a new one it is every block not used yet, one fewer each session. If
one of them can't be erased or retired, the save is refused with nothing written, and the next save tries again.

## 6. Space, wear and bad blocks

| Topic | Rule |
|---|---|
| Garbage collection | Before a new block is opened, or before a save that finds fewer than 2 blocks free because blocks went bad (only as many as the superseded pages can make free), while 2 or fewer blocks are free: the block with the fewest current pages is emptied (its current records moved to the stream under new sequence numbers, data moved inside the chip and read back), then erased |
| Wear | Blocks are opened in turn round the region. Every 16 blocks opened, the block holding the oldest data is emptied the same way, so blocks full of data that never changes take their turn too |
| Factory bad blocks | Never programmed or erased |
| A block the chip reports failing | Program failure: the block takes no more pages, its current records are moved out first, then it is retired. Erase failure: retired at once. Retiring erases it if it can and programs page 0 to 0x00 throughout (the factory bad-block form). The mark is read back. While it doesn't show, the block is not used, and retiring it is tried again |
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
4. An error the chip reports (a program, an erase or a read that fails, a block that doesn't answer) counts as a cut at
   that place. The page or block stays in doubt until it is erased, or its content is written again and sealed. Until
   then no newer block hides it, no older copy is erased, and no sequence number it may show is given out. Where that
   can't be kept, the session saves nothing more and the next start step decides.

| Rule 4 is kept in | How |
|---|---|
| `room`, the only way to a page for a save | No page while a write is unfinished or a block that may show old numbers isn't erased. No garbage collection in a later attempt of a save |
| `clear_hidden` | Numbers are given out only once every free block that may show one is erased or retired |
| `start_step`, `mount_settle` | The only way to a settled start |
| `give_way` | The only place that gives up a block that still counts |

Reads during the mount and in a save are tried up to 3 times, and so is an erase that ends without the chip's own failure
status. The read-back of a page just written is one try: a page that needs a second one isn't good.

| Cut during | After the mount, and after every later one |
|---|---|
| A write or erase record | The old sector or the new one. Other sectors don't move |
| Garbage collection's or wear leveling's copy | The same content: the original is still in the block being emptied |
| The erase of the block it emptied | The same content: the last copy is taken as unfinished and written again. It needs a free block for that (known limits) |
| A block erase | That block held nothing current, and everything that replaced its records is finished |
| The start step | The step runs again from the same records. A start block cut between its seals is copied whole into the next one |

**The promise to callers.** Once a start has finished its start step, every sector reads at all later starts what it
read at that one, until it is written again. This holds as well for a sector whose write, erase or replace was cut
before that start, and when several starts were cut before it. A caller that reads a record after a start can rely on
it from then on, except in a region with almost no free block left (known limits). The exceptions are:

| Case | What a caller sees |
|---|---|
| The start step couldn't finish: no free block, the chip took no program in any attempt, a block that has to be erased first couldn't be, or a block didn't say whether it is bad | `nand_sectors_mount` is true and every sector reads. A sector whose save was cut reads old or new, and may read the other way at a later start (known limits). Every write, replace and erase returns false in that session, also one that changes nothing, and no older copy is given up. `settled` is false. The next start tries again |
| 2 or fewer good blocks beyond the data, or few and small blocks (up to 10 of 8 or 16 pages), and many cuts | A sector can change or be lost although `settled` was true: the known limits |
| A page of finished content that no longer reads (decay, not a power cut) | Reads fail or give the record before it. A transient read error changes nothing |
| A save, or a garbage collection copy, that fails in all its attempts without a power cut | The old content for the rest of the session, in which every later save returns false and `settled` is false. The next start step settles the sector to the old or the new content and saves work again. One bad page or block that a retry gets past changes nothing. Two attempts in a row whose second page fails, each in the first record of its block, can keep both blocks from use and fail the save if no more blocks are to spare. In a region with only 3 blocks beyond the data, one page that fails during garbage collection can do the same |
| A free block that may show old records can't be erased or retired before the first save | That save returns false with nothing written, `settled` stays true, and the next save tries again |
| The mount fails (foreign data, unusable geometry) | Nothing reads |

So a write, replace or erase that returns true stays, also when the content was there already.

`hal_flash_t.settled` (`nand_sectors_settled`) tells a caller whether the start step finished and no save has failed
since. It can go from true to false within a session, and not back before the next start. False means that what is read
now may be gone at the next start. At the known limit it can be true and a sector still change. It is optional: without
it nothing is known, and callers answer as for flash that is settled. It says nothing about the range that
[nand_blocks](nand-blocks.md) keeps in the same chip, which has its own commit and does not follow this promise.

"The flash holds this already" is an answer that a save worked, so the code above asks first. While `settled` is false,
`core/storage`, `core/settings`, the board records and the codeplug's keys report every save as failed, also one that
would change nothing (`hal_flash_dependable`, `hal/hal_flash.h`). Programs on a PC compare for themselves (known limits).

Several cuts can follow each other. Each one inside the start step can hold back one more block until a start finishes.

Every place that gives up an old copy:

| Place | What proves the new copy complete | Known in this session because | The next start, if the power fails there |
|---|---|---|---|
| A save opens a free block and erases it, or erases one that shows no record | Every record that replaced something in it is finished | This session wrote and read back the later ones, and the start step sealed the earlier ones | Nothing current was in the block. A half-erased one holds only records with later replacements |
| Garbage collection and wear leveling erase the block they emptied | Each copy | It was read back | The last copy is unfinished and written again. **With no other free block, see the known limits** |
| The start step opens a block | The block holds no current record and no last finished one | The scan without the unfinished records | The step runs again from the same records |
| A START mark replaces the blocks before it | Every current record in them is copied | The map names them and the step counts them before it begins. It seals only when all are written and read back | Without a seal the mark counts for nothing |
| The second seal frees the blocks held for the step | The first seal, and so all copies before it | Both seals were written and read back | With one seal showing the step runs again. The blocks it needs in case that seal fails are held again |
| A start block with both seals ends what is listed | The second seal was begun after the first had worked | It doesn't rest on this session: whatever the second seal reads as later, the first stays | The same |
| A start block without a seal is ignored | No erase follows a step before its seals | Not needed: nothing is given up | The same |
| No free block: a replaced start block is given up | The seal of the one that replaced it | **Not known: that seal can be a cut page (known limits)** | The step runs again from the one that replaced it |
| No free block: the newest block is given up | The region has the same content for each of its records without it. A sector with no other record at all is not the same | The scan without the block, with the data CRCs compared | The records elsewhere are current |
| A torn record is set aside | The older record is used, and written again before a save | It is read whole | The same |
| A failed block is retired | As for the erase it stands for: its current records are moved and read back first | The same | A cut bad-block mark: the block is tried again |
| A block whose first page failed is erased | Only that page is in it | The page is the block's first, and no other page of the record was written | The same |
| An attempt of a save fails | None: its block is kept until the save is done | The next attempt goes to another block, without garbage collection | Both blocks are given up and the current record is copied |
| A save that fails without a cut | None: the old record stays current, and nothing is saved or erased after it | The map moves only after the read-back | The start step settles it like a cut save |

Known limits:

- **A change that was never reported as saved can show for one start.** After two power cuts in a row and with no spare
  block left, a start can show a change whose save was cut, and the next start can come up without it. `settled` is false
  in the start that shows it, and every save in that start is reported as failed. What was reported as saved before
  stays, the first start that finishes its start step decides, and from then on the sector stays as it is.
  `lone_seal_cut_save` in `nandLivesTest.c` is such a case, and `nandPowerTest.c` counts them on a line of their own; its
  quick set must have none.
- **In such a start a comparison made on a PC proves nothing.** The Codeplug Editor and the tools that write a codeplug
  read the radio first and send only what differs. When nothing differs they send nothing and report that the radio has
  the same content already. After saves were refused, restart the radio and compare again.
- **Almost no free block, and many cuts.** When cuts in a row leave no free block, one has to be given up on the word of
  a seal, and that seal can itself be the page a cut stopped. If it fails later, copied records are lost, also after
  `settled` was true. A region of 32 blocks of 64 pages, full (608 sectors), gets there with 11 bad blocks, which leaves
  2 good blocks beyond the data. In the tests, 4 of 1,000 lives of about 22 cuts each lost sectors there (57 sectors),
  and none of 4,000 lives of 1 to 3 cuts. With 10 bad blocks or fewer no life lost any. With 12, saves are refused and
  everything stays readable. Regions of 6 to 10 blocks of 8 or 16 pages, as in the tests, reach the limit sooner, also
  with 4 good blocks beyond the data: 4 of 112,000 lives of about 26 cuts lost a sector, and 25 more after a save had
  opened the last free block.
  Refusing instead would leave such a region without saves for good, far more often (147 of the 4,000 lives).
- **Chip errors use up free blocks too.** Two errors within a save or two, such as a block that wears out and a copy that
  reads back wrong, can take both free blocks before garbage collection has made up for them. Everything stays
  readable, but without a free block the start step can't run, and saves are refused at every start. In the tests, 1 to
  1.5% of the lives of a full region of 32 blocks of 64 pages with 4 bad blocks ended so when 3 more blocks wore out.
  Such a region also reaches the limit above sooner: 3 of 7,500 lives lost a sector.
- **The last free block can be needed.** After several blocks go bad at once in a full region, the last free one can hold
  the only finished copy of a sector whose newest record is a cut one. It is not erased then: everything reads, and
  saves are refused at every start.
- With an earlier release's flash in a region whose blocks are too small for one copy each (section 3), only the newest
  block's last record is written again at the first start.
- A block's first page that was cut, reads without an ECC error and has no valid spare area looks like foreign data
  (section 4): the mount refuses the region and touches nothing. The check is as it always was.
- Flash that goes from this layer to a release without the start step and back: that release leaves a record unfinished
  when it is cut, and after the return it can be taken for finished, because later writes follow it. At the first start
  after an earlier release, a one-page erase record that doesn't show can't be known of either.
- That release, after a cut, may refuse saves in a region with only 3 spare blocks. What was saved stays readable.
- `nand_blocks`, the block-mapped device for large read-mostly data, is separate and doesn't follow this rule: a cut in
  the last page of a block's copy can bring the block's old content back later.

## 8. Cost

| Item | Size |
|---|---|
| RAM, per sector | 2 bytes (the map) |
| RAM, per block | 6 bytes (current pages, flags, first sequence number) |
| RAM, fixed | About 244 bytes, 128 of them the read buffer. No page buffer: rewrites move pages inside the chip, reads go straight to the caller |
| Mount | One spare-area read per programmed page, plus a 2 KB read for every page of current data, plus two full page reads for each block that isn't ours (the foreign-data check). After a session with writes, the spare areas a second time and the start step: START, two pages per listed record, two seals, and the erase of the block they go to unless it is erased. The free blocks that show no record are erased first, 2 ms each as a rule and 7 ms at most on the chips in use: about one per session in a region in use, up to all free blocks in a new one. When few blocks are free the step collects garbage too, so it can fill that block |
| A write | Two page programs and reads, plus a read of the old pages to work out the CRCs |
| A replace | The same: two page programs (a CPS commit; a whole 1.06 MB codeplug takes 542 programs and 8 to 10 block erases) |

## 9. Testing

| Test | What |
|---|---|
| `tests/host/nandSectorsTest.c` | On a simulated NAND (one program per page, in order; programs only clear bits; internal data move; factory bad blocks; worn blocks; a page that reads back wrong): writes, erases, the NOR rules, remounts; thousands of rewrites with garbage collection and wear leveling (every block erased a similar number of times); a full device; foreign data (a block whose first page, last page or whole content someone else wrote, of three kinds, alone or among our blocks: the mount refuses and the chip is unchanged byte for byte; our blocks with a foreign-looking page; a torn first page; foreign data the mount missed found before the erase; a first page the chip fails to program, then a power cut); a power cut at every operation of a sector write, a small write, an erase, and the same with garbage collection, under two random histories, each in three ways (a half-programmed page ECC can't read, a page whose spare area made it but not all its data, a page left blank) and a torn erase. After each cut: every sector old or new, never mixed, others unchanged, a torn page dealt with once, and more writes and a remount still consistent. Then the open-firmware CPS on top (`core/cps`, `core/codeplug`) through `replace`: a whole codeplug written twice (the second time every byte changes, so every sector needs 0 to 1 bits), read back before and after a power cycle, the protected areas refused, the page programs per sector counted against the journaled path, a power cut at every operation of a CPS sector commit (six sectors, three tear kinds, with garbage collection running) with the sector old or new and everything else unchanged each time, and a channel written by the CPS showing up in `core/codeplug` after the session closes. Then `core/storage` and `core/settings` on top: saves loaded after reboots, the ring and garbage collection, a journaled sector rewrite, a cut at every operation of a save |
| `tests/host/nandPowerTest.c` | The fault model of section 7 on a simulated NAND: a cut at every point of a small edit, a sector replace, a two-sector edit, an erase record, garbage collection, wear leveling and the start after each, in regions with 5 and 3 spare blocks; random chains of 2 to 8 cuts, a full and a nearly full region of 32 blocks, two and three cuts aimed at the start step (the first at every operation of the saves right after a start and of those that collect garbage, the second at every operation of the next start, or one in several) in a full region with 3 spare blocks and with 1 or 2 of them gone bad, long lives with many cuts, blocks that go bad until saves stop, flash passed between this layer and the release before the start step (built from git), starts that write nothing, and the promise to callers: a write, replace, erase, garbage collection or wear leveling cut at each operation, then six clean starts and no save, also with a start between them in which the chip takes no program, and regions with no block left to write to; `settled` is checked at each. After each: several starts, every sector compared, more saves. Faults without a cut: one that a retry gets past, and a save or a copy that fails in all its attempts. A loss counts as the known limit of section 7 only if a save had opened the last free block, or a start erased a sealed start block with no other free and only cut seals after it. The host tests do a quick run, with every operation and fault in the small regions; `make -C tests/host -j6 nand-power` does the complete sets |
| `tests/host/nandLivesTest.c` | Whole lives of a region: 40 starts with about 26 cuts, in the start step or a save, where every page or block of an earlier cut is read anew at each start (old, new, half or unreadable). After each start every sector is compared; after a settled one it must stay that way, no save may be refused, and at the end the region must save. One fixed life for each cause of a loss an earlier form of the start step had. Another task that reads and saves in the pauses between the erases of a session's first save, with and without a cut. Regions from 6 to 32 blocks, new and long used, full, with bad blocks, with small pages for speed. The same lives with errors the chip reports: programs and erases that fail, reads and block marks that fail once or twice, pages that fail their read-back and read either way later, and blocks that wear out, in saves, their retries and start steps. The host tests do a quick run; `make -C tests/host nand-lives` does over 100,000 lives without errors and over 60,000 with them, and `NAND_LIVES_AT=<commit>` runs the layer of another commit |
| `tests/host/flashSettledTest.c` | The code above, on flash whose `settled` is false: each kind of save (sectors, bytes, settings, a reserved counter, board records, codeplug keys, the native area) asked for with the content the flash shows already is reported as failed. After a settled start without that content the same save works and stays. With `settled` true, or missing, it is true and writes nothing |
| `tests/host/spiNandTest.c` | The SPI NAND driver's write side at the bus |
