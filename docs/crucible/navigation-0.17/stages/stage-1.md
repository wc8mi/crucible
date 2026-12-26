<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# Stage 1: PTT rules

**This is a starting draft for stage 1's pull request.** It is reviewed there, with the code and the tests. If it
disagrees with [the design](../../navigation-0.17.md), the design wins. Section numbers and appendices are those of the
design. [Its core](../../navigation-0.17.md#the-core-of-the-design) has the rules for all of these files.

Two rows here end with stage 6: A8b for today's picker, and the row of today's talkgroup picker in appendix B. After
that they count for the other lists only, and [stage 6](stage-6.md) has the rows of the new list. Where the last column
of a row says "dot", this stage checks the PTT row, and [stage 2](stage-2.md) checks the dot.

## The pull requests

**Stage 1 turns on as a whole** (section 10.2 of the design). It has one switch. It comes as the inventory and then five
pull requests with code, each reviewed alone with its own tests. The letters 1a to 1e are the ones of the earlier
reviews:

| | Contents | Needs | Flash (estimate) |
|---|---|---|---|
| Inventory | The list from the code and the search that repeats it (below), with its own review. No firmware code | | None |
| 1a. The one step and its contract | The function that changes the place, with its seven steps and its reasons. The identity of a place, a record and a tracking session. One request with the whole destination, from the screens, the web page and rigctl. The old debug link commands. What ends by itself, and what the channel in use does after a reload (A47, A47a). The comparison of what a channel sends (section 5.1). The start of hotspot, bench and repeater mode. *Use* in Mode Search and the SFR role with their VFO | The inventory accepted | 375 to 725 |
| 1b. Saves and editors | Holding OK and its cleanup, the channel editor, the zone editor, saving a talkgroup, a save that waits for an answer, an editor of a channel setting, and a key that sets something for now, with the picture that it belongs to | 1a | 200 to 425 |
| 1c. Satellite, dual watch and Quick Watch | The satellite is checked before the start, and tracking has a session and data of its own. The SO-50 arm and *Pass squelch* carry that session. Satellite channels that a computer writes use one fixed template. The screens of all three follow the radio core. *Copy to VFO* from Satellite. A text, a call alert or a radio check goes where PTT would go, or is refused as PTT is (section 5.6) | 1a | 300 to 950 |
| 1d. The right channel, or nothing | Rule 2: the checks run on the channel that will transmit, and another channel is never used in its place. A refused PTT leaves the scan or the watch running, and the press is used up, for every reason. A digital start sends the values that were copied when PTT was pressed. That copy is checked again before the carrier really starts. VOX and a computer go through the same checks. Rule 5: canceled keys | 1a | With 1e |
| 1e. The target on the screen. **It turns the switch on** | The send plan, the owners, the function of section 5.6, the PTT row on every screen, the wait for the picture and the full second (rule 3), the chosen channel of Quick Watch, and the reply window only after a group call | 1a to 1d | 850 to 1,700 with 1d |

1b, 1c and 1d do not need each other, so they can be reviewed at the same time. PTT is in two parts, because rules 2 and
5 need no owner and no picture. 1e cannot be cut further: the owner, the send plan and the row that shows it depend on
each other, and without the chosen channel, *Talk here* in Quick Watch has no defined plan.

**In each of the five:**

- **Every row of the inventory that belongs to it has a test that passes.** The switch stays off until that is true for
  all rows.
- **1a to 1d change nothing on a radio.** The switch is off in every image, and only host tests turn it on. The
  new PTT rules, the one step and Amendment 3 of ADR 015 take effect only with 1e.
- The test with the switch off runs (*Two checks of the code*, below). The AT-D578UV keeps the switch off, so this test
  stays for as long as the old code is there (section 5.2 of the design).
- Every image is also built with the switch on, in a configuration of its own that no user gets. Its free flash, its
  free RAM and the result of the stack check are written down. No limit is raised without Dave.
- The five sentences of section 5.2 hold for all code in it, also where no row names a case.

**Which rows and tests belong to which.** A row whose test needs the send plan, a new owner, the picture or PTT is
tested for its place in the pull request below, and as a whole in 1e:

| | Rows | Tests |
|---|---|---|
| 1a | The place in A1, A13, A17, A18, A30, A32, A33a, A36, A37, A37b, A47, A47a, A48 and A52 to A55 | *Changing the place* and *Refused*: the place, the tuning and the records, except the lines with Satellite, dual watch or Quick Watch. *A change during a scan*. *The old debug link commands*. *Copy to VFO*: what is stored, in each mode, and the refused copies. **T15 and T16. T19, T20 and T22 for the radio core alone.** **T23** for the DMR data service as it is, without the rows marked 1c. The test that reads the source, and the search of the inventory |
| 1b | The saves in A47 and A47a | *The editor of a channel setting*. **T2 to T7**, without the private question in T4. **T22** for saves and editors. *A key that waits* |
| 1c | The place in A28, A28a, A31, A39, A39a, A49 and A51a to A51c | The lines with Satellite, dual watch or Quick Watch in *Changing the place* and *Refused*. *Copy to VFO* from Satellite, with all its sets. **T1, T8 to T14, T21**. **T23**, the rows marked 1c, with a fixture for the chosen channel. **T19** with tracking that is running when the satellite data is replaced, and **T20** from tracking, both from end to end |
| 1d | A38a. In appendix B: *Any other key held*. *Quick Watch, marked slot empty, deleted or not tunable*. *Quick Watch, no slot filled*. *Scan, and PTT is refused*. *The refused key is still held*, without the second of rule 3. *Receive-only, transmit inhibited*. *A digital start waits*. *VOX, a computer*. *PTT released, transmission ending*. The rows marked Today. Here "the target in use" is today's target | From the table at the end of the tests, row 1: receive-only channel A with transmit channel B, the marked slot empty, deleted or not tunable, the dual side not tunable, the PA level guide, PTT refused while the scan searches and while it is stopped, a digital start whose permit tone is delayed. Row *1, not the operator*: hotspot, the arm burst, a listen-only pass, the repeater role. **T21** on the old path: no tone and no carrier. Row *1, keys*: all that need no picture |
| 1e | All rows in this file | **All tests in this file, also those of 1a to 1d again** |

**What 1a can test and what it cannot.** 1a tests the radio core alone, with no screens. So these parts come later:

- In 1c: T19 with a satellite that is tracked while its data is replaced, T20 from tracking, where the satellite service
  has to stop only after the new mode is accepted, and what the screens show in T13.
- In 1c: the rows of T23 that are marked 1c. The chosen channel of Quick Watch comes only with 1e, so 1c uses a fixture
  for it.
- In 1d: the check for tone and carrier in T21. It uses today's target.
- In 1e: the plan that is drawn and the full second in T19 and T22. Every PTT in T13, T19, T20, T21, T22 and T23. T23
  with the timeslot and code from the function of section 5.6.
- A case of 1d that needs a new way of 1c uses a fixture in its place, or it names 1c as something it needs.

T17 and T18 need the question of a private reply, so they are in [stage 5](stage-5.md). T4 and T12 run there again with
their own variants, and [stage 2](stage-2.md) repeats T2 to T5 and T7. T23 runs again with a real Reply in
[stage 5](stage-5.md), and with a heard call on a slot in [#604's Stage 3](604-stage-3.md).

## The inventory, the first work

**This is the complete list of places where the rule of section 5.2 counts** (decision 19). The table of owners in the
design gives the rule and the known cases. The inventory is made from the code as the first work of stage 1, before any
behavior changes, and it is kept in this folder. It is a pull request of its own without firmware code, so that 1a can
follow it at once.

**What gets a row:** every place that queues work, saves, restores, times out, transmits, or ends a session. That
includes:

- requests from the keys and screens, the web page, rigctl and the debug link
- changes that a timer starts
- requests of a service: Satellite, DMR data, APRS, roaming, WIRES-X, voice prompts
- a codeplug that is loaded, with `reload()` after every write
- **for the separate work of decision 20, and marked as belonging to it:** each writer of the codeplug (USB programming,
  TFTP, and every save with several records), with the first moment when stored data can change, where it reports its
  end, and where it can fail after a part was changed. Also the time between a write and its reload, and what can read
  from storage or transmit in it. The moves that navigation is known to add at these places are the five below. That
  list is provisional until the inventory is done
- **the places where the carrier really comes on**, and not only the callers of `key_tx()`, with what each start sends
  and where each value comes from
- emergency and trunking, in builds that have them: the request or control burst, and the voice after a grant, in rows
  of their own
- writes that are done later: a save in the storage job, a save that waits for an answer, and what is stored for the
  next start
- satellite channels that a computer writes

**What each row says:**

| Column | Answer |
|---|---|
| Where | File, function and line |
| Made for | The place, record, tracking session, question or press that the work belongs to |
| Captured | Where that identity is taken. For a key: from the last completed picture at the physical press |
| Checked | Where it is compared, and what puts the check and the effect in order, so that nothing can come between them |
| On a refusal | What the operator sees, and what a computer gets as its answer |
| Test | The test that covers it, by name, and the pull request that brings it |

A place that needs no identity gets a row too, with the reason. This is also so for work that concerns the whole radio.

**How completeness is checked.** Two things are needed, because neither is enough alone:

- **The independent review traces the call paths.** It starts at the effects: the transmitter, writes to the flash, and
  every change of a place, an owner or a session. From each one it goes back to everything that can cause it. That
  includes function pointers, wrappers, interrupts, messages between tasks, requests from a computer, timers, and code
  that only some builds have. A search alone cannot prove that the list is complete, because it finds only the names
  that it looks for.
- **A search that anyone can run again, or a guard in the build, detects later changes.** It lists every call that puts
  something in a queue, writes the codeplug or the settings, starts or checks a timer, calls `key_tx()`, or changes the
  place, a side, a slot or a session. A hit without a row in the inventory fails the check. It runs with the host tests.

**Then, in this order:**

1. The inventory gets its own independent review against the code, as above. The reviewer runs the search too.
2. 1a starts only when that review has accepted it.
3. If the inventory shows more work than the estimate of stage 1 (1,725 to 3,800 bytes), building stops, and Dave gets
   the new size.
4. The switch stays off until every row has a test that passes. The rows marked for the separate work of decision 20 are
   the exception: stage 1 only writes them down. 0.17 is not released until that work is in and covers the five moves
   below (decision 21), and any further read that the inventory finds.

**Known rows to start with.** They come from the reviews. They are a start and not the whole list. *Where today's code
does it another way*, below, has more of them with their lines.

| Known row | Where today | Made for | Test |
|---|---|---|---|
| The SO-50 arm and *Pass squelch* | `core/ui/ui_satellite.c:975`, `core/radio/radio_task.c:847`, `core/radio/radio_sm.c:10480` | The tracking session on the screen. The need for an arm is checked again before the carrier really starts | T21 |
| The timer of the arm | `core/radio/radio_sm.c:15602` | That arm | T21 |
| A contact that the channel uses | `core/radio/radio_sm.c:3113`, `:3214`, `reload()` at `:11857` | What the channel sends | T22 |
| PTT and every other start from the first byte of a codeplug write to the end of its reload. **Belongs to the separate work** (decision 20) | The writers of the codeplug, and the conditions of the reload: `core/radio/radio_sm.c:15363` to `:15372` | Written down as it is today. Navigation is known to add the five moves of the next row. Provisional: A31 is a possible sixth read (*Other reads in the same time*, below). What can go wrong with a write and at a restart: *Codeplug writes and restarts*, below | None in stage 1 |
| Five moves that go back and read a channel from storage where today's radio does not. They matter between a codeplug write and its reload, and after a write that was cut off. **Decided** (decision 21): they go back as designed, without an extra copy in memory | *The five moves*, below | The stored place, the start channel, or the channel where the receiver was | The moves: T19, and the rows A33a, A36, A39, A51a and A54. Their protection belongs to the separate work and has no test here |
| PTT and WIRES-X after the slots of Quick Watch were edited, or during a scan | The separate fix for 0.16 (Orca item 186) makes both transmit only on the channel that the screen names. It is carried to 0.17 | The channel on the screen. **Stage 1 builds on that check, and does not add a second one beside it** | The tests of that fix, which must still pass |
| A DMR message that waits | `core/dmr/dmrDataService.c`, `tx_target_edit()` of #603 (`core/radio/radio_sm.c:1660`). Which channel it goes to while dual watch, a scan or Quick Watch runs: `data_bind()` at `:8251`, `data_to_selected()` at `:8205` and `data_held()` at `:1648` of #603. Another selection while it waits: `dual_start()` at `:7551`. A stop just after sending: `scan_stop()` at `:6728` | The effective transmit frequency, mode, timeslot and code in use on the channel where PTT talks. 1c makes these functions and the check in the menu (`data_deny()` at `:4311`) use the channel in use of section 5.1 in every state, also when a scan is stopped just after sending: `scan_stop()` of #603 looks at the message first only when it goes back to the start | T23, with the rows marked 1c |
| The outer ring of DMR data, before the data service takes an item | `dmrAirQueue.c:332` to `:410` of #603. A change of the values in use empties the service's own lists, but not this ring | To be written down: either the values in use when the item was put in the ring, or the rule that a late item is sent with the new values | T23, a change before the service takes the item and after it |
| The permission to send DMR data, and the bursts that are ready but not on the air | `dmrDataService.c:2359` to `:2492` of #603 | The effective values at the time of the permission | T23, a change to other values and back before the first burst |
| Registration (ARS): the values that it compares, and its waiting time | `core/radio/radio_sm.c:4862` to `:4893` and `dmrDataService.c:42` to `:49`, `:1676` of #603 | Receive **and** transmit frequency, timeslot and code. That is not the same as for a message | T23, a change of only the receive frequency |
| DMR data that the radio sends by itself while dual watch, a scan or Quick Watch runs: position, registration, IP, APRS over DMR | `dmrDataService.c:1622`, `:1964`, `core/aprs/aprs.c:303` and `dmrAirQueue.c:332` of #603 | Nothing today: it uses the channel that the receiver is on (the table in *DMR data, the starting list for 1c*). Today's firmware does this too, and it is **open in #603**. Written down as it is, not changed or designed here | T23, the row for this data |
| The first receiver, when the second one fails and the radio goes on with one | `core/radio/radio_sm.c:6316` to `:6318` of #603 | The selected side. The receiver's channel becomes no side | T13, T23 |
| A key that waits in the queue | `core/input/input_task.c:56` to `:69`, `:204`. The screen reads the state again before it handles the key: `core/ui/ui.c:241` to `:264` | The last completed picture at the press | *A key that waits* |
| Satellite channels that a computer writes | `core/debuglink/debuglink_satellite.c:255`, `core/satellite/channels.c:90` to `:148`. The template is read again for every channel | One template and one list of satellites, from the request that was accepted | *Satellite channels from a computer* |
| The list of passes is made again | `core/radio/radio_task.c:309` to `:324`, `core/satellite/service.c:216` to `:248` | It never stops tracking | T9, T19 |
| The satellite that is stored as selected | `core/satellite/ui.c:92` to `:107`. Today it is stored before the request is made | Stored only when the core has accepted the start | T9, T14 |

**The five moves** (section 5.2, decision 21). The read is `channel_read()` (`core/radio/radio_sm.c:1150`). Some of
these moves are started by a key and not by the radio itself:

| Move | Today | What to trace |
|---|---|---|
| a. A scan or Quick Watch cannot go on (A33a, A39) | It stays on the channel that it read last: `scan_stop(false)`, `:6819` to `:6860` and `:6882` to `:6884` | When the operator ends Quick Watch, it can already read its origin again (`:6560` to `:6602`) |
| b. A zone scan moves on from a held call, by itself or after Scan skip (A33a, A36) | The start channel is read only when it is needed. PTT while the scan searches reads it already (`:6643`, `:10321`) | Going on already reads the candidates and the next channel (`:6081`, `:6868` to `:6895`). The plan of the start channel is one more read |
| c. PTT or a DMR message is refused in a zone scan (section 5.1) | Voice: PTT can stop the scan before it is refused (`:10321` to `:10349`), and the receiver stays. In #603, a failed tuning stops the scan (`:8271`), but a refused permission holds the radio until the ten seconds are over (`:4862`) | Name which refusal is compared. The new way can read twice: to try, and to go back |
| d. Tracking ends without a dual watch that waits (A51a) | The channel's own values come back from the memory of the session (`:1775` to `:1846`). After a scan or Quick Watch, that is the channel where it stopped | The read of the stored place |
| e. Hotspot mode or the bench mode ends, and it was started from a scan or Quick Watch (A54) | The radio tunes to the channel where the scan or Quick Watch stopped, which it has in memory (`:10899`, `:10946` to `:10962`, `:10997`, `:11019`) | The read of the stored place, when that is another channel |

The move cannot wait for the reload, because nothing tells the radio core that a computer is writing. It sees only that
a write has ended. The frequency of a VFO is in memory, but a contact or a list that it uses can come from storage.

**Other reads in the same time**, for the inventory to trace. They belong to the separate work too, and its protection
covers any further read that is found here:

- Already so today: the steps of dual watch, also to a channel in another zone (`:6128` to `:6145`, `:6177` to `:6215`,
  `:6819` to `:6824`), the steps of Quick Watch (`:7051` to `:7061`, `:7143`), and the look at the priority channel and
  the way back (`:6697` to `:6713`, `:6868` to `:6895`).
- **A31 is a possible sixth read**: the return to the selected side when dual watch cannot go on. Today a failed tuning
  calls `scan_stop(false)` and stays in place (`:6819` to `:6823`, `:7622` to `:7625`, `:7645` to `:7647`). Only a
  cancel restores the selected side (`:6616` to `:6621`). If A31 ends on a selected side that is already tuned, it adds
  no read. If it has to restore a selected side that is a memory channel, `dual_tune()` reads it through `dual_read()`.
  If the selected side is the one that could not be tuned, it stays not available, and PTT is refused. Trace the paths
  that need the restore, and give any read that they add to the separate work (Orca item 195).
- To check, because navigation can add a read: the resolved values of a chosen channel, the tuning for a DMR message,
  and the way back after a refusal outside a zone scan.
- A channel that is only partly written and an old contact can together make a plan that looks right and is not meant.
  The full second does not show that a record is complete.

**Codeplug writes and restarts.** These rows belong to the separate work too (Orca item 195). They are why section 5.2
promises nothing for a test build. Stage 1 only writes them down, and none has a test here:

| Known row | Where today | What happens |
|---|---|---|
| Nothing shows that a codeplug is loaded | `core/radio/radio_sm.c:15363` to `:15372` | `reload()` starts when `codeplug_serial()` has changed. It waits during a transmission, a zone write, hotspot mode and the bench mode. The screen shows nothing |
| The tools report what is stored, and not what is loaded | `core/cps/cps_openfw.c:443` to `:460`, `core/net/tftp.c:394` to `:429`, `site/static/js/editor/app.js:1772` to `:1784` | USB programming has an answer for each sector. A TFTP client gets its last answer after the copy. The web editor compares what it wrote, but before a later restart |
| A copy that fails at the start, without a message | `core/storage/storage.c:252` to `:284`, `core/cps/cps_fast.c:865` to `:895`, `core/net/tftp_codeplug.c:508` to `:537`. The results: `core/app/app.c:109` to `:129` | An interrupted sector, or the last copy of the web tools or of TFTP, is tried once at each start. If it fails, the start goes on with a codeplug that is partly old, and nothing is shown |
| A staged record that is left, and is copied over a newer codeplug | `core/cps/cps_fast.c:495` to `:514`, `:738` to `:752`. TFTP: `core/net/tftp_codeplug.c:276` to `:291` | A new staged write of the web tools is refused while the record is there. A new TFTP write first tries to finish an old TFTP copy, and goes on when that fails. A direct write and USB programming do not look at the record. The next start then copies the old record over what they wrote. If that copy fails before it changes anything, a comparison after that start would find no difference, and a later start can still copy it |
| The erase of the staging marker is not checked | `core/cps/cps_fast.c:850` to `:854`, `core/net/tftp_codeplug.c:470` to `:473` | A write can report success and still leave its record, with the result of the row above |
| Transmissions without PTT at a restart | The start of the radio core and the host link: `core/app/app.c:143`, `:162`. Hotspot: `core/hostlink/hostlink.c:746` to `:798`, `:924` to `:934`. APRS: `core/radio/radio_sm.c:8743` to `:8772`, `:15425` | They start after the attempt to finish a copy, whether it worked or not. Nothing holds them until the codeplug is known to be complete |

**TX inhibit.** The radio has this setting. Which transmissions it stops on each board, and whether it is always kept
over a restart, has not been checked. That has to be done before the separate work relies on it. What the code shows:

- `key_tx()` refuses while it is on, with and without PTT (`core/radio/radio_sm.c:2556`, `:2683`). The keying
  that hotspot mode keeps ready is dropped (`:11781`).
- It is kept in the radio's settings (`:11642`, `:11674`), which a codeplug write does not touch
  (`core/cps/cps_openfw.c:360`, `core/cps/cps_fast.c:159`), and it is loaded before anything can transmit
  (`core/app/app.c:117`, `:143`).
- It can only be set from a computer over the debug link, not on the radio or in the web tools. It is saved two seconds
  after the change. If the settings cannot be read at the start, it is off (`core/settings/settings.c:484` to `:500`).

**What a comparison with the radio does today.** The web editor and `tools/cps_client.py` both read what is stored after
the last copy (`core/cps/cps_fast.c:388` to `:436`, `core/cps/cps_openfw.c:244` to `:262`). Neither compares everything:

- **The comparison of the web editor belongs to its write, and is not read-only.** *Write to Radio* first makes the
  storage ready (`ensureStorage()`, `site/static/js/editor/app.js:1134` to `:1149`, `:1467`), and only then reads and
  compares (`:1475`, `:1495`). If the settings region is the radio's own and the range of the caller ID database holds
  foreign data, that range is claimed without a question. If the settings region is foreign, a dialog asks first, and
  then it is claimed (`:1153` to `:1170`). A claim can erase the foreign blocks
  (`site/static/js/codeplug/transport.js:378` to `:383`, `core/storage/storage.c:467` to `:494`,
  `drivers/flash/nand_store/nand_store.c:354` to `:374`). *Cancel* in the write dialog does not undo that. *Read from
  Radio* does not call `ensureStorage()` (`app.js:1321` to `:1349`).
- That comparison leaves out the VFOs and the last channel of each zone, which the radio changes itself
  (`site/static/js/editor/writeparts.js:25` to `:28`, `:57` to `:69`). It handles the caller ID data separately, and
  *The radio already has the same* is not a new comparison there.
- If the settings area of the file is not valid, or the radio's is of a newer format, the editor takes the radio's own
  and shows no difference there (`app.js:1485` to `:1497`, `site/static/js/codeplug/kv.js:273` to `:280`). The same
  happens in a page that is still open from the write, because the area counts as not edited, also when that area was
  not copied (`app.js:1489`, `:1812`).
- `tools/cps_client.py verify` compares byte by byte, but only in the selected regions, `radio` by default
  (`tools/cps_client.py:57` to `:62`, `:233` to `:248`, `:628`, `:692` to `:700`). A match is not a match of the whole
  image. It leaves the settings area out if the area in the file is not valid, or if the radio's is of a newer format
  (`:600` to `:615`). A difference in the VFO A record or in the last channel of a zone can come from the radio itself.

## Changes of owner (appendix A)

**By the operator, on a channel**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A1 | 1 | Any | Another channel by the knob, a number, a zone, a list, a shortcut, a computer | Own of the new channel. The rule for changing the place (section 5.2) says how a scan, Quick Watch or Satellite ends with it | No dots |
| A2 | 1 | Any | The same channel selected again | Own. **Changed from today**, where a picked talkgroup stays on a DMR channel | `Changes undone: TG 3100` |
| A3 | 1 | Any | Back on Home, when nothing before it in the order is open | Own | `Changes undone: TG 3100` |
| A4 | 1 | Any | OK on a talkgroup in the list or on a contact, a typed number and OK, or the *Call back* key | Picked. On the row *Channel*, or *Call back* again for the same call: own | Dot. When own: no dots |
| A5 | 1 | Any | The next or previous talkgroup key on Home | Picked, or own when the step comes back to the channel's talkgroup | Dot |
| A6 | 1 | Any | A move in the Talkgroup List | No change. The row is a candidate. The same in the other lists | The bottom line shows the row's PTT row |
| A7 | 1 | Any | Back from the list | No change | |
| A8b | 1 | Any | PTT on a row of another list, until stage 6 also of today's picker, and the transmission starts. DMR | One call. When it is over: own | The bottom line before. Rule 3 when it is over |
| A9 | 1 | Any | PTT on a row of any list, refused | No change | The reason. The list stays open |
| A10 | 1 | None, Picked | Timeslot or code set by hand | Picked, by section 5.3: the target in use, and the other value, stay | Dot on each value set by hand |
| A11 | 1. Reply: 5. Slot: #604 Stage 3 | Any other owner | The same | Picked, by section 5.3: Own with only the new value | Dot on that value only |
| A12 | 1 | Any | Timeslot by hand on an SFR channel | No change | `Fixed by SFR` |
| A13 | 1 | Any | Mode changed for now. For a mode that Mode Search found: A18 | Own, in the new mode, with the frequency and tone that then apply. The *Talkaround* and *Reverse* keys end, and so does Reverse on a channel that becomes DMR | Dot on the mode |
| A14 | 1 | Any | Bandwidth, squelch or a tone changed, also by Tone search | No change. The plan has the new tone or bandwidth | Dot on that value |
| A15 | 1 | Any | Talkaround or Reverse starts or ends. Reverse not on DMR | The owner stays. Its plan is made again for the new frequency, tone, and direct or repeater use (section 5.2) | `Direct` or `Reverse` in the PTT row, with the new tone on FM. Rule 3 for your own key |
| A16 | 1 | Any | The settings of P25, NXDN, YSF or M17 changed, for a channel that uses the radio's default | The owner stays. The channel's own value under it is the new one | As after any key press |
| A17 | 1 | Any | The channel in use copied to the VFO. While dual watch waits for Satellite, that is the satellite on the selected side that was kept | Own of the VFO, with the values of section 5.2. None and Picked: the target, timeslot and codes that the table there stores for the mode. Any other owner, in every mode: nothing of it, and the channel's own values. **Every transmit block goes with the copy.** A copy that is refused changes nothing. **Changed from today** in four cases: after One call, while a scan or Quick Watch listens on another channel, on a listen-only satellite, and while dual watch waits for Satellite with a VFO on its other side | No dots |
| A18 | 1 | VFO, any | Frequency, transmit frequency, SFR role or mode changed, *Use* in Mode Search, or A/B. In dual watch, A/B is A28 | The VFO's own. *Use* and the SFR role name the VFO and its frequency, and *Use* also the result on the screen. When one of them has changed: refused, and nothing is changed in either VFO. The search's own tuning is no change of place and is in no plan | No dots |

**Reply, Last heard and dual watch**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A22 | 1 | None, Automatic | A group call on the channel in use ends by itself, automatic reply on | Automatic. For the same talkgroup only the time starts again | Dot and seconds. A new talkgroup: rule 3 |
| A22a | 1 | Any | A call is received, or your PTT cuts it off | No change | The call screen |
| A22b | 1 | Any | A group call on another channel ends: another slot of Quick Watch, or the other side of dual watch | No automatic reply, also when talk back or the marker selects that channel in the same turn (section 5.5). That selection itself is A29 or A42 | |
| A23 | 1 | Any other | A group call ends, automatic reply on | No change. Automatic never replaces a deliberate choice | |
| A24 | 1 | Automatic | The time ends | Own | Rule 3 |
| A25 | 1 | Any | In Last heard, a row is highlighted (#604) | Row, with the values of section 5.6. A row that cannot be answered: PTT is refused | `PTT:` line in the list |
| A26 | 1 | Row | The list closed, 30 s, or the row gone | Own | By itself: `Row timed out`, rule 3 |
| A27a | 1 | Any | In Last heard, OK on a group call that can be answered | Jump, on that row's channel, with the values of section 5.6 | Dots |
| A27b | 1 | Any | In Last heard, OK on FM, a private call, an all call, a call with no target, a code that cannot be answered or is not known, or a timeslot that is not known through a repeater | Own of that row's channel. No owner | No dots |
| A27c | 1 | Any | In Last heard, *Reply privately*, for a call that can be answered | Jump, with the caller as private target and the values of section 5.6 | Dots, and the caller in the PTT row |
| A27d | 1 | Any | In Last heard, OK or *Reply privately*, and the channel was deleted, edited or moved, or the VFO changed | No change: nothing is tuned, and the row stays highlighted. When the list closes: A26 | `Channel changed` |
| A28 | 1 | Any | Dual watch side changed by the operator | That side's own record | That side's values |
| A28a | 1 | Any | Dual watch starts | **No scan, Quick Watch or tracking:** no change on the selected side when that is the channel that was in use. Any other side: own. **From a scan, searching or held:** side 1 is the place where the scan started, or the VFO with its tuning from before, with its own, and it is selected. The held channel's owner ends. **From Quick Watch or tracking:** the same with the stored place. **Changed from today**, where side 1 is the channel that the receiver is on | The selected side's values |
| A29 | 1 | Any | Dual watch talk back selects the other side (a setting, off by default) | That side's own record | By itself: rule 3 |
| A30 | 1 | Any | A side's channel changed | Own for that side. The other side is kept | |
| A31 | 1 | Any | The watch stops, by the operator or by itself | No change: the selected side stays the channel in use, with its record, as today. The other side's record ends. If the selected side is the one that cannot be tuned, PTT is refused: `Channel not available` | That side's values |

**Scan and Quick Watch**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A32 | 1 | Any | A scan starts | Own of the start channel. From Quick Watch or Satellite that is the stored place, and a dual watch that waits ends with both records | Scan screen, `PTT:` line |
| A33 | 1 | Scan | It stops on a call | Own of the held channel. While it is held, all rows of appendix A count there: *Call back* and a pick (A4), a value by hand (A10, A11), Automatic (A22) | Rule 3. The `PTT:` line has each change |
| A33a | 1 | Scan held, any | It moves on by itself, or it cannot go on | Own of the start channel. Everything that was set for now on the held channel ends | Rule 3 |
| A33b | 1 | Scan held, any | It looks at the priority channel for a moment and comes back | No change: the held channel stays in use, and PTT tunes back to it. **Changed from today**, where the held channel is loaded again after the look, so its values for now and its picked target are lost, and where PTT during the look goes to the start channel (`core/radio/radio_sm.c:10323`). If the scan stops there on a call: A33 | No change |
| A36 | 1 | Scan held on a call, zone or VFO scan | Scan skip, and the skip is done | Own of the start channel | Rule 3 |
| A37 | 1 | Scan | The operator stops it with the scan key or Back, a computer's command stops it, or *Scan resume: Stop* ends it on the channel that it found | Held: no change, and the radio stays on the held channel. **During a look at the priority channel it first tunes back to the held one, changed from today**, where it stays on the priority channel. Searching: own of the channel that the receiver is on, as today. In a VFO scan that frequency becomes the VFO's, with the VFO's own target. **Only Scan, Back, the computer's command that stops a scan, and the setting *Scan resume: Stop* do this.** PTT and a value set by hand on a held channel also stay on it (A38, A37b), and that is the channel in use. They never take the channel that the receiver is passing. Every other way out of a scan is a change of place: the start channel, or the VFO's tuning from before the scan, stays the stored place. The same when the scan cannot go on: own of that place (**changed from today**, where the radio stays wherever the receiver was) | Home, with that channel. PTT waits for this picture and for the tuning |
| A37a | 1 | Scan | OK in the scan's own list of channels heard opens Last heard (#604) | No change, and the scan goes on. Then a row there is A25 to A27d: a jump ends the scan, and a refused one changes nothing | Last heard |
| A37b | 1 | Scan | A timeslot, code, tone, bandwidth or mode set by hand, or Talkaround or Reverse turned on or off | **Accepted:** the scan ends on the channel in use, held or start. The change is made there: A10, A11 or A13 to A15. **Refused:** no change, and the scan goes on. **Changed from today**, where the change is made on the channel that the receiver is on, where a refused one ends the scan too, and where the *Talkaround* and *Reverse* keys are refused during a scan (`core/radio/radio_sm.c:14262`). Today only the combined *Talkaround/Rev* function ends it | Accepted: Home, with that channel and the change, and rule 3. Refused: the reason |
| A38 | 1 | Scan | PTT, and the transmission starts | No change. The scan ends on the channel in use, held or start, and the plan that was shown is sent (section 5.1, rule 1) | The transmit screen |
| A38a | 1 | Scan, dual watch, Quick Watch | PTT is refused | No change. The scan or watch goes on, and the press is used up | The reason |
| A39 | 1 | Any | Quick Watch starts or ends | Starts: own of the marked slot, or refused when that slot is empty, deleted or cannot be tuned. **Changed from today**, where PTT uses the first filled slot when the marked one is empty, and goes on with the channel that the receiver is on when the marked one cannot be tuned. With no slot filled: A39a. Ends with its key or Back, or because it cannot go on: own of the stored place. With *Scan resume: Stop* it ends on the slot that it found, as today, with that channel's own. Ends with a change of place: that action's own row counts, and nothing of a slot or of the chosen channel stays. The list of satellites that opens also ends it: own of the stored place | Rule 3 if it ended by itself |
| A39a | 1 | Quick Watch | No slot is filled any more | No channel in use, and a chosen channel ends too. PTT is refused until a slot is added (then own of it) or Quick Watch ends (A39) | The Empty view, `No slot: add a channel` |
| A41 | 1 | Quick Watch | The marker is moved by hand: no group call heard on that slot, the newest one cannot be answered, or before #604's Stage 3 | Own of the marked slot, its stored values | The marked slot's PTT row |
| A42 | 1 | Quick Watch | Auto moves the marker | Own of the marked slot, its stored values | Rule 3 |
| A44 | 1 | Quick Watch | The receiver goes to another slot to listen | No change | |
| A46b | 1 | Quick Watch | *Talk here* on a row of Last heard | The chosen channel of section 5.8: Jump, or own of that channel. No change when that section refuses it | That channel's PTT row, `HOLD` |
| A46c | 1 | Quick Watch, with a chosen channel | The marker is moved by hand, *Release hold* or *Clear slot* | The chosen channel ends (section 5.8). Then the marked slot, as A40, A41 or A46a, or refused. *Clear slot* on the last filled slot: A39a | The PTT row of the channel that is then in use, or the reason |

**By itself, or by another function**

| No. | From | Before | Event | After | On the screen |
|---|---|---|---|---|---|
| A47 | 1 | Any | The channel **in use** is edited **by something other than its own save**, or deleted, also by a codeplug that is loaded. Editing another channel, or adding or changing a contact that this channel does not use, is not this: no change | Refused until a channel is selected. A scan and Quick Watch end, and an editor closes. After its own save: no change of the channel in use, and the saved values are its own. This counts from the reload on | `Channel changed` |
| A47a | 1 | Any | The record of the channel in use is the same, but **what it sends is different** (section 5.1): its contact is now another talkgroup, another timeslot or a private ID, the first entry of its Talkgroup List has changed, or it may no longer transmit | Own of the same channel, by the new values, as one new plan with a new identity. What was set for now ends. A scan, Quick Watch and dual watch go on. An editor, a save and a key that started before do nothing. If the channel may no longer transmit: PTT is refused with the reason. This counts from the reload on | Rule 3 with its full second. Once the new values are shown, a new press sends them. The old work: `Channel changed` or `Not saved` |
| A48 | 1 | Any | Zone changed, the same channel record stays in use | No change, also of the values for now. This is not A2. **Changed from today**, where the channel is loaded again | |
| A49 | 1 | Any | Satellite tracking starts | PTT uses the satellite's uplink and tone (section 5.1). Dual watch waits, and the record of each side and the selected side are kept. Without dual watch no owner is kept. A scan or Quick Watch ends by the rule for changing the place, so the stored place is kept. The satellite is checked before anything ends, and a refused start changes nothing. Tracking keeps the data that it started with, also when new satellite data is loaded | Satellite screen |
| A50 | 1 | Satellite | Doppler step | No change, and no new plan | The frequency |
| A51a | 1 | Satellite, without dual watch before it | Tracking ends | Own of the stored place: the channel, or the VFO with its tuning, from before a scan, Quick Watch or Satellite | Drawn before PTT is allowed. If tracking ended by itself: rule 3 with its full second |
| A51b | 1 | Satellite, with dual watch that waits | Tracking ends | Dual watch goes on. The side that was selected is in use again. **Both sides have the record that they had before**, so a picked target stays on each of them | The same |
| A51c | 1 | Satellite, any | You change the place in any other way: another channel or a VFO, *Copy to VFO*, a zone scan or a VFO scan, Quick Watch, or dual watch turned on when none waits | Tracking ends in the same step, and that action's own row counts: A1, A17, A28a, A32 or A39. In dual watch with another channel: A30, and the other side keeps its record. In dual watch with a copy: the selected side is the VFO, with the Own of A17, the other side keeps its channel or its VFO, and its record, and dual watch goes on. The copy goes to the VFO that the other side is not on. A scan of either kind and Quick Watch also end a dual watch that waits. Both records end, and do not come back afterwards. **A change that is refused changes nothing:** tracking goes on with its session and its data, and dual watch waits with both records. Dual watch turned off while it waits is no end of tracking: only the wait ends, with both records, and the selected side is then the stored place | As in that row |
| A52 | 1 | None | Roaming settles on another site. A site that is only tried changes nothing. It does not search while a target or a value is set for now, as today | Own of the new channel | Rule 3 |
| A53 | 1 | Any | Hotspot, the bench mode or the SFR repeater role is accepted. Each has its own checks. Refused: no change | PTT is refused (section 5.1). A scan or Quick Watch ends then, with no plan in between, and no owner is kept | Its screen |
| A54 | 1 | Hotspot or repeater | It ends | Own. If dual watch goes on, own on both sides. **Changed from today** for the hotspot, where a value for now stays. The end of the repeater role does not touch these values today | |
| A55 | 1 | Any | APRS, a DMR data message, a WIRES-X command or a debug link detour uses the radio for a moment | No change. A DMR message uses the timeslot and code in use and its own destination (section 5.6). A record is used only on the channel it was made for. A command that has to end a scan or a watch does so by the rule for changing the place. A detour never brings back a record that has ended, and appendix E says what it may send. If another channel is then in use: own of that one. **Changed from today**, where APRS ends a picked target | |
| A56 | 1 | Any | The operator's PTT starts a transmission | No change of the target, except A8a and A8b. A scan ends: A38. Other transmissions: A55 | |
| A57 | 1 | Any | A transmission ends | No change. Only when it was the operator's own, to the talkgroup of Automatic, the time of Automatic starts again (section 5.5) | |
| A58 | 1 | Any | The radio is turned off or restarts | Own. The VFO keeps what it has stored, also its target | |

## What PTT does in every state (appendix B)

| State | From | PTT sends to |
|---|---|---|
| Idle, nothing changed | 1 | The channel's talkgroup, timeslot and code |
| Idle, a talkgroup picked, typed or stepped | 1 | That talkgroup, on the timeslot and code shown |
| A timeslot or code was set by hand, after any owner | 1. After Reply: 5. After Slot: #604 Stage 3 | The plan of section 5.3, as the PTT row shows |
| During a call, and Reply was not pressed for it | 1 | The target in use from before the call. The call itself does not change it. **Changed from today**, where PTT answers the caller. The call screen says so from stage 1: `PTT TG 3100 TS1 CC1`. Busy lockout still refuses where it is set. When your transmission ends, no automatic reply starts for the call that it cut off |
| After a group call on the channel in use that ended by itself, automatic reply on, no other owner | 1 | The call's talkgroup for the time set, on the same timeslot and code as before the call. The PTT row shows it. In the first second after it starts or ends: refused. Until stage 5 this is the default |
| After a group call on another slot of Quick Watch or on the other side of dual watch | 1 | The target in use, on the channel in use |
| After a private call to you | 1 | The target in use. The call itself does not select its caller, only *Call back* or a reply does. **Changed from today** |
| All call received | 1 | The target in use |
| The *Call back* key was pressed | 1 | The talkgroup or caller that it took, from a call on any channel, as today. It is sent on the channel in use, when the PTT row shows it |
| Today's talkgroup picker, a row highlighted | 1 to 5 | DMR: that row's target for one call, with the values of section 5.6, as the bottom line shows. Other modes: the target in use, as the bottom line shows |
| Contacts, Find, Recent, Messages or a caller's actions, a row highlighted | 1 | The same, also after stage 6 |
| After that one call, in the time that follows it | 1 | The same target, as the PTT row shows. Then the channel's own, and in the first second of that: refused |
| A number being typed | 1 | Refused: `OK or Back first`. **Changed from today**, where the digits are ignored |
| Last heard open, no row highlighted | 1 | The target in use |
| Last heard, a group call that can be answered, or an FM row, of the channel in use | 1 | The values of section 5.6, as the `PTT:` line shows |
| Last heard, any other row | 1 | Refused, with the text of #604 section 3 |
| On Home, after OK in Last heard on a group call that can be answered | 1 | That call's values by section 5.6, on its channel, until the channel changes |
| On Home, after OK in Last heard on FM, a private call, an all call, a call with no target, a code that cannot be answered or is not known, or a timeslot that is not known through a repeater | 1 | That channel's **own** stored values. Nothing is taken from the call |
| On Home, after *Reply privately* in Last heard | 1 | The caller, with the values of section 5.6, on that channel |
| After `Channel changed` in Last heard | 1 | On the row: refused. After the list is closed: the same channel as before, with its own target |
| Listen page, menus | 1 | The target in use, if its plan was drawn since it last changed. If not: this press draws it and sends nothing. A fresh press sends it after the full second (section 5.1, rule 3) |
| Any other key held | 1 | The target in use. PTT cancels the key |
| Listen rows open, monitor open | 1 | The target in use. What is heard never changes PTT |
| Quick Watch, with a chosen channel after *Talk here* | 1 | The chosen channel, with the plan of section 5.8, also when the marked slot cannot be used. If the chosen channel itself cannot be used, the row that refuses it wins. The rows about the marker, about the marked slot that cannot be used, and *Reply set* without a chosen channel are for Quick Watch with no chosen channel |
| Quick Watch, any other marker, also one that Auto moved | 1 | The target in use, on the marked slot's channel. It starts with the slot's stored values. In the first second after Auto moved it: refused |
| Quick Watch, marked slot empty, deleted or not tunable | 1 | Refused |
| Quick Watch, no slot filled | 1 | Refused: `No slot: add a channel`. After you leave it: the selected channel, with its own target |
| Quick Watch, and the chosen channel was edited, deleted or cannot be tuned | 1 | Refused, with the reason. Never the marked slot |
| Quick Watch, a row of another channel than the one in use highlighted in Last heard. With a chosen channel, that is also a row of the marked slot | 1 | Refused |
| Dual watch | 1 | The target in use, on the selected side, also while the other side is heard. If the radio cannot tune to it: refused |
| Dual watch, the first second after talk back selected the other side | 1 | Refused |
| Scan, stopped on a call, also during a look at the priority channel, and in the wait after it | 1 | The target in use, on the held channel, as the scan screen shows it. So after *Call back*, a value set by hand or an automatic reply, that one. The scan ends there, and during a look the radio tunes back first |
| Scan, searching | 1 | The target in use, on the start channel, as the scan screen shows it. The scan ends there |
| Scan, and PTT is refused: busy, receive-only, or by the transmitter itself | 1 | Nothing. The scan goes on, also while the key is still held. **Changed from today**, where a refused PTT also ends the scan (`core/radio/radio_sm.c:10324`) |
| The refused key is still held, and the scan stops, the channel becomes free, or the second of rule 3 ends | 1 | Nothing, until PTT is released and pressed again |
| Scan, the first second after it stopped, went on or skipped | 1 | Refused, and the new target is shown |
| SFR user or extended range | 1 | The target in use, with the values of section 5.6 |
| SFR repeater role | Today | Refused |
| Satellite, tracking, also while another satellite is highlighted | 1 | The uplink and tone of the tracked satellite, corrected for Doppler. Nothing that is set for a channel changes that. Reply says `Nothing to reply to on FM` |
| After Satellite, without dual watch before it | 1 | The channel from before, with its own target (A51a) |
| After Satellite, with dual watch before it | 1 | The side that was selected, with the plan that it had before, also a picked target (A51b) |
| Satellite, a pass that can only be received | Today | Refused |
| Satellite, OK was held for an SO-50 arm, and tracking has moved to another satellite or was started again | 1 | No burst: `Satellite changed`. PTT: the uplink and tone of the satellite that is tracked now. Holding OK again works at once if that one needs an arm |
| Satellite, while the SO-50 arm burst is sent | Today | The burst goes on. PTT does nothing until it is pressed again |
| Hotspot | Today | Refused |
| Receive-only, transmit inhibited, no transmit frequency, out of band | 1 | Refused, with today's message. Reply can be set, but PTT stays refused |
| The channel in use was edited by something other than its own save, or deleted | 1 | After the reload, refused: `Channel changed`, until a channel is selected |
| The contact of the channel in use has become another talkgroup, timeslot or private ID (A47a) | 1 | After the reload, refused until the new values are on the screen, and in the first second after that. Then a new press sends the new values |
| A digital start waits for the permit tone, and the channel or the frequency changes | 1 | The plan of the press, or nothing. It is checked again before the carrier really starts. PTT released while it waits: nothing |
| VOX, a computer, Bluetooth, the 1750 Hz key | 1 | The same as the PTT key. VOX does not start at all when PTT would be refused |
| PTT released, transmission ending | 1 | The target stays locked until the end of the transmission. PTT again is a new start, with all checks and the plan that is in use then. If it is refused, what is on the air goes to its end (appendix E) |
| Emergency (off in Crucible releases) | Today | Its own channel and target |

## Host tests (appendix C)

**Heard DMR calls, the sets of values.** SFR user and extended range: inbound TS1 CC1, a call to TG 91 heard as the
repeat on TS2 CC7. The plan is TG 91 TS1 CC1 with the inbound sync. Direct: the channel has TS1 CC1, the call is heard
on TS2 CC7. The plan is TG 91 TS1 CC7. Refused, and only tuned by OK: a code that is not known, a timeslot that is not
known through a repeater, and on SFR a code that is neither CC1 nor CC7. Each set goes through every place that offers
it, as a group and as a private call, and checks both the PTT row and the plan:

| Place | Stage |
|---|---|
| Last heard: a highlighted row, OK, *Reply privately* | 1 |
| Quick Watch, *Talk here*: the group calls. A refused one, or a private call, gives Own of the channel | 1 |

**Chosen DMR targets, the set of values.** One contact, TG 91 with its own TS2, on four channels with TS1 CC1:

| Channel | The plan |
|---|---|
| Memory channel through a repeater, and direct | TG 91 TS2 CC1 |
| The VFO | TG 91 TS1 CC1 |
| SFR user, inbound TS1 CC1 | TG 91 TS1 CC1, with the inbound sync |

- **Stage 1:** today's picker and Contacts, by PTT on the highlighted row and by OK.
- A second contact with TG 91 and its own TS1 is in the same list. On the memory channel each of the two rows gives its
  own timeslot, also when TG 91 is the target in use already. Typed: the one stored in the channel. On a channel whose
  own contact is one of the two, a typed 91 gives that contact's timeslot. The same when it is the own contact only as
  the first group of the channel's list.
- TG 92 is in exactly one contact, with its own TS2. On the memory channel a typed 92 gives TG 92 TS2 CC1, and so does a
  row for 92 in Recent, in Messages or in a caller's actions. A private call to the number 92 does not use that contact:
  TS1.
- The highlight moves from one row to the other, and the screen still has the picture of the first: PTT waits (rule 3),
  and never sends the first row's values. The same when the channel changes between the four.

**Automatic keeps the channel's own timeslot, the set of values** (stage 1). A memory channel through a repeater has TS1
CC1 stored. Its contact is TG 3100 with its own TS2. TG 91 is in its Talkgroup List, with no timeslot. Automatic reply
is on. A group call to TG 91 on TS2 CC1 ends by itself. Each row checks both the PTT row that was drawn and the plan of
a PTT press:

| When | Shown and sent |
|---|---|
| Before the call, and during it | TG 3100 TS2 CC1 |
| The first second after the call | TG 91 TS2 CC1 shown. PTT is refused |
| After it, while the time runs | TG 91 TS2 CC1 |
| After your own transmission to TG 91, for the full time again | TG 91 TS2 CC1 |
| The first second after the time ends | TG 3100 TS2 CC1 shown. PTT is refused |
| Later | TG 3100 TS2 CC1 |

- The same results when TG 91's contact has its own TS1, and when the call was heard on TS1 with the monitor open.
- In the VFO with TS1 the timeslot is TS1 in every row, and for an SFR user it is the inbound one, with its sync.
- The other candidates on this channel, for contrast: *Call back* gives TG 91 TS1, and so does TG 91 picked in the list.

**A value set by hand, the set of values** (section 5.3). The channel is a memory channel through a repeater with TG
3100 TS1 CC1, and TG 3100 has no timeslot of its own. The old plan is from a call to TG 91 heard on TS2 CC7:

| The old plan | Then set | Shown and sent | Then set | Shown and sent | Then pick TG 93 |
|---|---|---|---|---|---|
| TG 91 TS2 CC7 | Timeslot 1 | TG 3100 TS1 CC1 | Color code 5 | TG 3100 TS1 CC5 | TG 93 TS1 CC1 |
| TG 91 TS2 CC7 | Color code 5 | TG 3100 TS1 CC5 | Timeslot 2 | TG 3100 TS2 CC5 | TG 93 TS1 CC1 |

- In stage 1 the old plan comes from a jump, by OK in Last heard and by *Talk here*.
- One call to TG 91, and Automatic with TG 91, each with both edits: TG 3100, with only the new value.
- TG 93 picked, then both values set in either order: TG 93 with both.
- TG 3100 with its own TS2, and the call heard on TS1 CC7: color code 5 gives TG 3100 TS2 CC5.
- The VFO: the new value is stored in the VFO, and the other one is the VFO's. SFR user: timeslot 1 or 2 changes
  nothing, and the old plan stays. Color code 5 gives TG 3100 with the inbound timeslot and CC5.

***Talk here*, the set of cases** (section 5.8, stage 1, each with and without #604's Stage 3 in the build). Slot 1 is
marked and has channel A, TG 3100 TS1 CC1. Channel B is in no slot. The screen that was drawn is checked with the plan:

| Case | Shown and sent |
|---|---|
| B is a DMR channel, and the row is a call to TG 91 on TS2 CC7 | B, TG 91 TS2 CC7 |
| B is an FM channel | B, its frequency and tone |
| The row is a private call, an all call or a call with a code that is not known | B, its own target |
| The channel is in slot 3 | Its channel, with the same rule. The marker is on slot 3 |
| Quick Watch was on Auto, and a call comes on slot 2. Or the receiver has gone on to the slots. Or #604's 30 s pass | No change: B |
| Slot 1 is cleared by a computer while another slot is filled, or its channel is deleted | No change: B |
| The marker is moved to slot 2, or the number 1 is pressed. PTT is pressed before and after the new line is drawn | The plan of that slot. PTT waits for the picture, and never sends on B |
| *Release hold*, which is offered in each build, also with slot 1 empty. Or *Clear slot* on slot 3, while another slot is filled | A, TG 3100 TS1 CC1. With slot 1 empty: refused |
| *Clear slot* on slot 1, with slot 2 filled | The marker goes to slot 2: its own plan |
| *Clear slot* on the only filled slot | The Empty view. Refused: `No slot: add a channel`. After you leave Quick Watch: the selected channel, with its own plan, and nothing of B |
| *Release hold*, or a move of the marker, and the channel of the marked slot is deleted or cannot be tuned | Refused |
| The row's channel was edited, moved or deleted before *Talk here* | `Channel changed`. A as before, and the marker and Hold too |
| B cannot be tuned at *Talk here* | The reason. A as before, with its own target and not TG 91 |
| B is edited or deleted afterwards, or cannot be tuned at PTT. Also while PTT is held, and when another channel gets B's number | Refused, until a new press on a valid plan. Never A |
| *Talk here* on another row | That row's channel. Nothing of B |

**The channel in use, the set of cases** (section 5.1, stage 1). Quick Watch is on Hold, slot 1 is marked and has
channel A, and a call to TG 91 plays on slot 2, on another frequency. Each case is run again with channel B chosen by
*Talk here*, where B takes the place of A, and in dual watch with side A selected and the call on side B:

| Then | Shown and sent |
|---|---|
| The step key, OK on a talkgroup, a timeslot or code by hand, power | The new value, on A |
| *Call back*, during the call on slot 2 or after it | A, TG 91 TS1 CC1, on A's frequency. PTT waits until this is drawn. A second press: A, TG 3100 TS1 CC1 |
| The call ends, with automatic reply on | No change: A, with the target from before |
| Hold OK | The change is saved in A. The channel of slot 2 is the same byte for byte |

Automatic reply is on in these cases too. The end of the call is compared with the channel in use at that moment:

| Case | Shown and sent |
|---|---|
| Quick Watch on Auto: a call to TG 91 on slot 2 moves the marker there, and then ends by itself | Slot 2's channel, TG 91, with that channel's own timeslot and code. In the first second: refused |
| The call on slot 2 ends, and the marker moves to slot 2 in the same turn | Slot 2's own plan. No automatic reply |
| Dual watch: the call on side B ends, and talk back selects B in the same turn | B's own record. No automatic reply |
| A scan: the call on the held channel ends, and the scan moves on in the same turn | The start channel, with its own plan |

**A scan that is held, the set of cases** (section 5.1 and A33 to A38, stage 1). A zone scan starts on channel A with TG
3120 TS1 CC1. It stops on channel B, on another frequency, with TG 3100 TS1 CC1, on a call to TG 91. TG 91 is in B's
Talkgroup List, with no timeslot of its own. Each case runs during the call and in the wait after it. The third runs
only in the wait. PTT is pressed after the new line is drawn and the second of rule 3 is over:

| On B | Shown and sent |
|---|---|
| Nothing else | B, TG 3100 TS1 CC1 |
| *Call back* | B, TG 91 TS1 CC1 |
| The call has ended by itself, with automatic reply on | B, TG 91 TS1 CC1 |
| Timeslot 2 by hand | The scan has ended. B, TG 3100 TS2 CC1 |
| *Call back*, and then the scan key or Back | The scan has ended. No change: B, TG 91 TS1 CC1 |
| Each of the first three, and then the scan moves on | In the first second: refused. Then A, TG 3120 TS1 CC1, and nothing of B |
| Each of the first three, and the scan stops on B once more | B, TG 3100 TS1 CC1 |

- Each case checks B's frequency, and that no plan is made between the press and the start of the transmission.
- PTT before the new line is drawn waits, and never sends the plan from before the key.
- A VFO scan: the frequency where it is held takes the place of B, with the same cases. What the VFO stores as its own
  (section 5.2) stays there also after the scan moves on.
- *Call back* while the scan searches: A, TG 91 TS1 CC1.
- A zone with a priority channel P. *Call back* on B, and PTT during a look at P, 1 ms before the look and 1 ms after
  it: B, TG 91 TS1 CC1, on B's frequency. When the scan stops on a call on P: in the first second refused, then P with
  its own plan. **The scan key or Back during the look: the radio is back on B before PTT is allowed, and PTT sends B,
  TG 91 TS1 CC1. It never sends on P, and never TG 91 there.** A low power that was set on B stays after the look.
- The scan searches, and the scan key or Back is pressed while the receiver is on channel C: C, with its own plan, and
  not A. Timeslot 2 by hand at that moment instead: A, TG 3120 TS2 CC1, and nothing on C. In a VFO scan the scan key
  gives the frequency that the receiver is on, with the VFO's own target.

**Talkaround and Reverse, the set of cases** (section 5.2 and A15, stage 1). Each case checks the PTT row that was drawn
and the plan. PTT before that picture waits:

| Channel | Then | Sent |
|---|---|---|
| FM, receive tone 100.0 Hz, transmit tone 123.0 Hz | Reverse | On the receive frequency, 100.0 Hz |
| The same | Talkaround | On the receive frequency, 100.0 Hz |
| FM, no receive tone, transmit tone 123.0 Hz | Reverse. Then Talkaround | No tone. Then 123.0 Hz |
| The first one, with a transmit tone of 88.5 Hz set for now | Talkaround, then back | 100.0 Hz, then 88.5 Hz after the key and 123.0 Hz after the *Talkaround/Rev* function |
| DMR through a repeater, TG 93 picked | Talkaround, then back | TG 93, direct. Then TG 93 through the repeater |
| DMR, TS1 CC1, a jump to TG 91 on TS2 CC7 | Talkaround, then back | TG 91 TS1 CC7, direct. Then TG 91 TS2 CC7 |
| DMR | Reverse | Refused. No change |
| FM with Reverse on | The mode changed to DMR | The channel's own frequencies and own target |

**Copy to VFO, the set of cases** (section 5.2 and A17, stage 1). The channel is a memory channel through a repeater
with TS1 CC1 stored. Its contact is TG 3100 with its own TS2. After each copy the test reads the stored VFO, and reads
it again after a restart:

| Before the copy | Stored in the VFO |
|---|---|
| Nothing changed | TG 3100 TS2 CC1 |
| Timeslot 1 and color code 7 by hand | TG 3100 TS1 CC7 |
| TG 93 picked, and then color code 7 by hand | TG 93 TS1 CC7 |
| *Call back* to a private caller | That caller, private, TS1 CC1 |
| One call to TG 91, Automatic with TG 91, or a jump to TG 91 TS1 CC7 | TG 3100 TS2 CC1 |
| TG 93 picked, and then one call to TG 91 | TG 3100 TS2 CC1 |
| Each of these, with low power and 12.5 kHz set for now | Those too |
| FM with Reverse on and a tone set for now before it | The frequencies and tones that Reverse uses |
| One call to TG 91, on a channel with timeslot 1 and color code 7 set by hand before | TG 3100 TS2 CC1 |
| A scan that started on A searches, and the receiver is on C | A |
| A scan is held on B and looks at the priority channel | B |
| Quick Watch: A is in the marked slot, and the receiver is on C | A |
| Timeslot 1 and color code 7 by hand. Then a group call to TG 91 ends, with automatic reply on | TG 3100 TS1 CC7. No automatic reply starts |
| Timeslot 1 and color code 7 by hand, and undone with Back. Then an automatic reply to TG 91 is in use | TG 3100 TS2 CC1 |

**Copy to VFO, the transmit blocks** (stage 1). In each case PTT is refused on the channel, then in the VFO, then in the
VFO after a restart, and then after the VFO was set to another mode and back:

| Channel | PTT in the VFO |
|---|---|
| Conventional P25, marked encrypted, **receive-only not set** | Refused: encrypted. Nothing is sent |
| NXDN whose system is missing, and NXDN whose system does not allow transmitting | Refused |
| DMR with AES whose key is not in the radio | Refused. The VFO has the number of the key and not the key. With the key loaded: sent with AES, never in clear |
| Receive-only, in FM, DMR, P25, NXDN, YSF and M17 | Refused: receive-only |
| A listen-only satellite that is tracked. The set of cases below has the steps | Refused: receive-only, and tracking has ended |
| Each of these, with a reply set or low power for now, and with a target picked where the mode allows it | Refused, as without it |

**Copy to VFO on a listen-only satellite** (decision 13, stage 1). Today this makes a VFO that can transmit on the
downlink. The test uses the real *Copy to VFO* action, from its Quick Menu tile and from a key that is assigned to it,
and not a direct call of the copy function. In stage 1 that is tile 4, as today. Stage 5 repeats the test with number 2
of page 2:

1. Select a memory channel that can transmit. PTT there is allowed.
2. Track a satellite with no uplink. PTT is refused.
3. Use *Copy to VFO*. Home shows the VFO in FM on the downlink frequency that was tuned, receive-only. Tracking has
   ended, also after the request to end it that comes with going Home.
4. Press PTT, before and after the new picture and after the first second: refused each time, and the transmitter is
   never keyed.
5. Restart the radio. The VFO is still receive-only, and PTT is refused.
6. Set the VFO to DMR and back to FM. It is receive-only in both modes, and PTT is refused in both. Then restart again:
   the same.

Run it again from a memory channel that is receive-only already, with the same results from step 2 on. For comparison, a
satellite with an uplink, from the first channel: the VFO has the uplink and the tone in use, and is not receive-only.

**Copy to VFO that is refused** (A17, stage 1). In each case the VFO is as it was, also after a restart. The radio says
why, and `Copied to VFO` is never shown:

| Case | Result |
|---|---|
| Quick Watch: the channel of the marked slot was deleted or cannot be tuned, and the receiver is on channel C, which could be copied | Refused. Quick Watch goes on. C is not copied |
| The same with a marked slot that is empty | The same |
| Satellite: the copy was allowed when the key was pressed, but not any more when the radio core takes the request, for example because a transmission has started | Refused. Tracking goes on, and the PTT row is still the satellite's. The channel from before is not copied |

**Copy to VFO while dual watch waits for Satellite** (A51c, stage 1). Side A is selected, with TG 91 picked. Side B is a
memory channel with TG 3120 as its own and TG 93 picked. Tracking starts, and then *Copy to VFO* is used:

- Side A is the VFO with the satellite's values, and PTT there uses them. On a listen-only satellite it is refused. TG
  91 is not in use any more.
- The core takes the selected side that it saved when tracking started. It does not work it out from the receiver.
- Dual watch goes on, with A selected. Side B has its channel, and PTT after a change to B sends TG 93.
- No PTT is sent before the new picture is drawn, and no plan of side A's old channel is made in between.
- The same with B selected.

**The same when the other side is a VFO** (decision 14). The selected side is on a memory channel with TG 91 picked. The
other side is on a VFO with its own frequency, TG 3120 as its own and TG 93 picked. The satellite has an uplink.
Tracking starts, and then *Copy to VFO* is used:

| Selected | Other side | VFO used last | The copy goes to |
|---|---|---|---|
| A | B, on VFO B | VFO B, the other side's | VFO A |
| A | B, on VFO B | VFO A | VFO A |
| A | B, on VFO A | VFO A, the other side's | VFO B |
| B | A, on VFO A | VFO A, the other side's | VFO B |
| B | A, on VFO A | VFO B | VFO B |
| B | A, on VFO B | VFO B, the other side's | VFO A |

- In each case the VFO with the copy is the selected side, on the same side of dual watch as before. PTT uses its
  uplink and tone, after the new picture is drawn.
- Every stored field of the other side's VFO is as it was, also after a restart. Dual watch goes on with these two, and
  the receiver hears both. PTT after a change to the other side sends TG 93 on that side's frequency.
- Each case again with a listen-only satellite: the VFO with the copy is receive-only and PTT there is refused, also
  after a restart. The other side is as it was, and PTT there still sends TG 93.
- Each case again with a copy that is refused, as in the last row of the table for refused copies: both VFOs are as they
  were, tracking goes on, and dual watch still waits. When tracking ends, dual watch goes on with the pair, the selected
  side and both records from before (A51b).

**Copy to VFO in each mode** (stage 1). After each copy the test reads every field that section 5.2 lists for the mode,
and reads them again after a restart. **A temporary reply is set through the owner record in stage 1. Stage 5 runs the
same cases from the Reply key:**

| Before the copy | Stored in the VFO |
|---|---|
| Stored P25 channel, TG 100, NAC 293. A reply to TG 200 on NAC 300. Then a private reply to unit 1234567 | TG 100, NAC 293, a group call. Both times |
| Stored NXDN channel, group 100, RAN 1. A reply to group 200 on RAN 2. Then a private reply to unit 1234 | Group 100, RAN 1, a group call. Both times |
| Stored YSF channel, DG-ID 12 in both directions. A reply on DG-ID 34 | 12 in both directions |
| Stored M17 channel to `@ALL`, CAN 0. A reply to the caller `N0CALL` on CAN 5 | `@ALL`, CAN 0 |
| DMR, TG 3100 TS2 CC1. A reply to TG 91 TS1 CC7. Then a private reply | TG 3100 TS2 CC1. Both times |
| The same five with Row, Slot, Jump and Automatic, where the mode has them | The same |
| YSF, DG-ID 34 set by hand, and voice mode VW set by hand | 34 in both directions, and VW |
| M17 with the monitor open | Hear every CAN on. The CAN and the destination are the channel's own |
| P25 and NXDN with the monitor open | The channel's own codes and group |
| A channel with its mode changed to P25 or NXDN for now, and TG 200 picked. Then a unit picked | TG 200. Then that unit, a private call |
| The same, and then a reply to TG 300 | The radio's own group for the mode. Not 200 and not 300 |
| Stored P25, NXDN and M17 channel, with a code or a target set by hand for now | The channel's own |
| A trunked channel, a frequency outside the bands, a mode or an NXDN rate that the radio cannot run, a copy in the VFO, during a transmission and in hotspot mode | Nothing. The VFO is as it was, and the scan or the owner is too |

**A change during a scan, the set of cases** (A37b, stage 1). The scan started on A. Each line is run while it searches
with the receiver on C, while it is held on B, and during a look at the priority channel in both cases:

| Change | Result |
|---|---|
| The *Talkaround* key, turned on and later off, on an FM and on a DMR channel through a repeater | The scan ends. The change is on A, or on B. Nothing changes on C or on the priority channel |
| The *Reverse* key, turned on and later off, on FM | The same |
| The *Talkaround/Rev* function, through all its steps | The same |
| Timeslot, color code, tone, bandwidth and mode | The same |
| *Reverse* on DMR | Refused. The scan goes on, and no value and no owner changed |
| *Talkaround*, *Reverse* and *Talkaround/Rev* where receive and transmit frequency are the same, on a receive-only channel, and on an SFR channel | Refused where they are refused today without a scan. The scan goes on |
| A mode or a bandwidth that the channel cannot use | Refused. The scan goes on |
| Each accepted change, with PTT pressed before the new picture | Nothing is sent until PTT is released and pressed again, or the picture is drawn (rule 3) |
| Each accepted change, with PTT pressed after the new picture | The plan on the screen: A or B, with the change |
| Each refused change, and then PTT | As without the change: A38 |

**Changing the place, the set of cases** (section 5.2, stage 1). Stage 1 runs every case with the ways that exist in
stage 1. [Stage 5](stage-5.md) runs them all again with its new ways. **Each case checks four things:**

1. The new plan, on the screen and at PTT.
2. That nothing was in between: the test counts the plans that were published and the times the radio was tuned. Between
   the request and the new plan, a change has one of each, and a refused one has none.
3. The old place after going back, with its receive and transmit frequency.
4. That the next valid action works.

| Start | Then | Result | After that |
|---|---|---|---|
| VFO A with a valid split. A VFO scan has moved on, once searching and once held | Each of: VFO B, a channel from the list, a channel or a frequency from Find, Quick Watch, start to track | The new place. For a typed frequency it is VFO A | Back in VFO A: both frequencies from before the scan, except the one that was typed. PTT sends there |
| A zone scan from channel A, searching on C and held on B | To the VFO, and then back to the channels | The VFO, then A | The scan key scans that zone |
| Both scans | Dual watch | T1: side 1 is selected, and it is the channel or VFO A from before the scan, with its own | Dual watch off: the same place |
| Both scans | Scan, Back, or a computer's stop command. Then again with *Scan resume* on Stop, and the scan finds a signal | A37: the held channel, or the one that the receiver is on | To the VFO and back: that same channel or frequency. Dual watch: side 1 is that one, and keeps what was picked there |
| Both scans | The scan cannot go on: its channels are deleted, or the next one cannot be read. A VFO scan at the edge of the band | A, or VFO A with its tuning from before, with its own. The first second: refused | PTT sends there |
| Quick Watch with a chosen channel that is in no slot | The list of satellites opens | PTT in the list: the stored place, with its own target | The list closes: Quick Watch on the first filled slot. *Talk here* works again |
| Quick Watch | A zone scan, a VFO, another channel, dual watch | The new place, and nothing of a slot. Side 1 of dual watch is the stored place | Back: the stored place |
| Tracking without dual watch | Another channel, *Copy to VFO*, a zone scan, a VFO scan, Quick Watch, dual watch | The new place. The scan is in the stored zone, or in the band of the stored VFO. Side 1 of dual watch is the stored place | Quick Watch closes: the stored place |
| Tracking, and dual watch waits with a target picked on both sides | Another channel | That channel on the selected side, with its own target. Dual watch goes on | A change to the other side: its picked target |
| The same | A zone scan, a VFO scan, Quick Watch | Neither picked target is ever in a plan | The scan or Quick Watch ends: dual watch does not come back |
| The same | Dual watch is turned off | Tracking goes on | Tracking ends: the selected side's place |
| Dual watch runs | A satellite is tracked, and then tracking ends. Once from a screen that has already closed | Dual watch goes on, with both records | A late end from the closed screen changes nothing |

**Refused.** Each reason is run from each start where it can happen: a channel, a VFO, a zone scan and a VFO scan (both
searching, held, and during a look at the priority channel), dual watch, Quick Watch with and without a chosen channel,
and tracking with and without a dual watch that waits:

- The VFO, and there is no channel to go back to. A deleted channel. An empty zone. A frequency outside the bands.
- The channel or the VFO that the other side of dual watch is on.
- A scan in *All channels*, a scan with nothing to scan, and a satellite that cannot be tracked.
- A copy in the VFO, a copy of a chosen channel that has changed, and a chosen channel that is gone while the marked
  slot and the channel that the receiver is on are both valid: neither of these two is copied.
- *Copy to VFO* while dual watch waits: with the selected side on a VFO, and a copy that comes after a transmission has
  started.
- Any way during a transmission.

After each refusal, everything is as before: the plan and its number, the stored place, the owner, both records, the
marker, the chosen channel, tracking, and an open editor with what was typed. **A scan goes on in the same way as in a
second run without the request:** the held channel, the moment when its hold timer ends, the next channel in the list,
the skipped channels, and the time of the next look at the priority channel. The reason is shown, and the same key works
when the reason is gone.

**The editor of a channel setting:**

| Open | Then | Result |
|---|---|---|
| The transmit frequency of VFO A, which has a valid split, with digits typed | A change to VFO B by a computer. Then OK, holding OK, `*`, Back and a digit | Closed, `Not saved`. VFO A and VFO B are as before, also after a restart. Opened again on B: only B gets the new split |
| The same | The request to save is already in the queue when the change comes | `Not saved`, whichever task has the request |
| Color code, tone | A scan stops on another channel with the same mode. Quick Watch moves its marker | Closed, `Not saved` |
| The same | The receiver only listens elsewhere: the other side, another slot, the priority channel | It stays open, and saves to the right channel |
| Brightness | Each of these changes | It stays open, and OK keeps the value |
| Today's talkgroup picker, Contacts, a typed number | OK is already in the queue when another channel comes into use, by a computer, by a scan that moves on or by Auto | The new channel has its own target, and no plan has the one that was chosen. `Channel changed`. In the other order: the target on the old channel, and then the change ends it |
| Home, with a target or a power for now | The same with a step key, a timeslot by hand, and Back on Home | The same: nothing changes on the new channel |

### Work for a place that is gone, the set of cases

**One group of tests for the five sentences of section 5.2** (stage 1). Something is started for a place, a record or a
tracking session, and then that is no longer current. Where two things race, each line runs in **both orders**. Each
line then goes on with the next valid action. A, B and C are channels with different targets, except where the line says
satellite:

| | Start, and the two things | The change takes effect first | The work takes effect first | Next valid action |
|---|---|---|---|---|
| T1 | Zone scan from A: searching on C, held on B with TG 91 picked, and looking at the priority channel in both cases. Dual watch starts. The same from a VFO scan | One request, so one order. Side 1 is A with its own, and it is selected. TG 91 is in no plan. One plan, one tuning | | PTT sends A. Side 2 and back. Dual watch off: A. Second run: Scan first, then dual watch: side 1 is B with TG 91 |
| T2 | A has a tone and a power for now. Hold OK. Then a change to B, which also has values for now | Both records are the same byte for byte. `Channel changed`. B's values stay | A has the new values, complete. B's record and B's values stay | Hold OK on B saves B |
| T3 | A has a power for now. Hold OK, and then set another power on A | The save writes the first power, which was on the screen when the key went down. The second stays, with its dot | The same | Hold OK again saves the second |
| T4 | A to B to A, with the save started on the first A. Also with the save of an editor, and for a VFO | Nothing is written, `Not saved` or `Channel changed` | The first save is complete | Edit and save on the second A |
| T5 | A computer replaces the record of A, or loads a codeplug in which that number is another channel. Also while the save waits for the question about a foreign codeplug | Nothing is written over the new record. A47 where it applies | The save, and then the new record | Select a channel, change it, save |
| T6 | Channel 40 is open in the channel editor. The knob, a scan or Auto changes the place | Saved to 40. Nothing is cleared elsewhere | The same | Its record is replaced meanwhile: refused |
| T7 | *Save* of a talkgroup on A, then a change to B | No contact and no target | Both, on A | The same on B |
| T8 | Tracking starts from a scan (searching and held), from Quick Watch, and from dual watch with TG 91 and TG 93 picked | Accepted. The stored place, or the pair that waits, is the one to come back to | | Tracking ends: the stored place with its own, or the pair with TG 91 and TG 93 |
| T9 | Satellite A is tracked, and dual watch waits. Satellite B is selected. Meanwhile the satellite data is replaced, also with B at another place in the list, B is gone, or B cannot be used. In another run the list of passes is only made again | Refused. A goes on: its session, its next times, its uplink and tone, the name on the screen, and both sides. The stored selection is still A, also after a restart | B is tracked, by the data that it was started with | Select B again when it is there |
| T10 | The same refusal from a scan, held and searching, from Quick Watch with a chosen channel, and from dual watch | All go on as in a second run without the request | | The same key again |
| T11 | Satellite A is tracked, then B, then A again. A late stop from the screen of the first A, and a late update of it, arrive after each step | Nothing | The stop ends the first A. Then the next start | *Stop* ends the one that is tracked |
| T12 | Dual watch waits for Satellite, with TG 91 and TG 93 picked. Quick Watch or a scan starts by today's keys, and in stage 5 from page 2 | Neither target is ever in a plan. The pair that waits ends | | End it: the stored place. Dual watch does not come back |
| T13 | Dual watch runs. The core stops it by itself, or a computer changes the selected side while the receiver is on the other | The screen follows the core. The receiver's channel becomes no side | | PTT sends the selected side |
| T14 | The queue is full, or the core refuses: dual watch on, Quick Watch on, scan on, tracking | The screen, the stored flags, the stored satellite and the state after a restart are as before | | The same key again |
| T15 | A refused request during a roaming search, during an APRS beacon before it transmits, during a Mode Search with a result, and during a tone search | They go on, and the result stays | | An accepted request ends them |
| T16 | *Use* in Mode Search, or the SFR role, and a change to the other VFO or to another frequency | Nothing is changed in either VFO | The first VFO has it, with one new plan | *Use* after a new search |
| T19 | Any scan, dual watch or Quick Watch that ends by itself, a codeplug that is loaded in each state, a contact added, a contact changed that the channel does not use, another channel edited, a list of passes made again, and new satellite data while a satellite is tracked | As the table *What ends by itself* in section 5.2. Each scan also with *Scan resume* on Stop | | PTT after the picture, and after a full second |
| T20 | Hotspot, bench or repeater mode starts from a scan, Quick Watch, dual watch and tracking, and ends | No plan in between. Refused by its own checks: all goes on | | A54 |
| T21 | SO-50 is tracked, and OK is held for the arm. A change to satellite B, which needs no arm, is in the queue before it. The same with *Pass squelch*. Another run: SO-50, B, SO-50 again, and the arm is from the first SO-50 | No 74.4 Hz tone and no carrier. The squelch of B is as before. `Satellite changed` | The burst goes to SO-50. The change of satellite waits for its end or is refused, as for any transmission. The timer of the first arm never ends a later one | Hold OK on the new screen: with SO-50, the burst starts at once |
| T22 | The channel's record stays byte for byte the same. Its contact becomes another talkgroup, then another timeslot, then a private ID, then the channel may no longer transmit. Meanwhile: PTT, holding OK, an open editor, OK on a row or a slot with this channel, a held scan, dual watch with this channel on the other side. Second run: a contact, a name and a channel that this channel does not use | The old press sends nothing. Nothing is saved, and the editor closes. The row or slot: `Channel changed`. The scan and the watch go on. **Second run: no change at all**. | A transmission that is on the air, or the save, is complete with the old values. Then the new ones | PTT after the picture and the full second: the new values. Without permission: the reason |
| T23 | A channel with TS1 and CC1. TS2 is set by hand, and then a DMR message is sent. The same after a color code by hand, after Reply (stage 5), and after a contact with its own timeslot was picked. Then a message that waits, and the effective transmit frequency, the mode, the timeslot or the code changes | The message that waits is not sent, is shown as failed, and is not sent when the old values come back | It goes out in the timeslot and with the code in use, to its own destination. The voice target is as before | Send it again: with the new values. **The same values written again, and a change of only the receive frequency: no change.** In a build with Tier III: a grant ends nothing. After you leave the channel and come back: TS1. More cases below |

**The change in T22 counts from the reload that takes it over.** The time between the write and that reload is separate
work (section 5.2, decision 20) and has no test here.

**T22 with a chosen channel** (1a with a fixture, and again in 1e). Quick Watch runs. The chosen channel B is in no
slot, and A is the marked slot. Each edit is made alone: first the record, then only the contact, so that the channel
sends something else.

| Edit | Result |
|---|---|
| A | Nothing changes for B: it stays in use with what was set for now, and Quick Watch goes on. A press of PTT and a message still go to B. When A comes into use later, its new values count |
| B, its record | PTT is refused until a channel is selected (A47). It never uses A instead |
| B, only what it sends | B stays in use, with its Own by the new values (A47a). A stays as it is |
| A again, with no chosen channel | A is in use, so A47 or A47a counts for A |

**T22 for channels that are not in use, and for late work.** An edit of the other side of dual watch, of a slot that is
not marked and of the stored place during a scan. A save by the channel itself, and an edit by a computer just before
its reload: only the result of the own save keeps the channel in use. Work that started before the values changed does
nothing, also when they have changed back since.

**DMR messages, more cases of T23.** The rows without a mark describe what #603 does at `13b3ab770`. That pull request
is still in review. If it changes, they follow it. **The rows marked 1c are what stage 1 adds**, by the rules of section
5.6. 1c tests them, and 1e runs them again with a press of PTT in the same state. Both then use the same channel, or
both are refused, except for reasons that count only for DMR data, such as a missing DMR ID. "A message"
is a text, a call alert or a radio check. In each case the other channels have other effective transmit values, unless
the row says something else.

| Case | Result |
|---|---|
| One receiver, dual watch. A message is sent while the radio listens to the other side | The radio goes to the selected side first, and only then takes the message. It goes out there, with the timeslot and code in use on that side. The voice target and the selected side are as before |
| The message waits for a free channel, needs all its tries, or waits for its answer | The radio stays on the selected side the whole time: no step, no look at the other side or the priority channel. When the message is delivered or has failed, dual watch goes on |
| The same during a look at the other side while dual watch pauses, in a zone scan or a VFO scan that searches or has stopped, and in Quick Watch | The same. The channel is the selected side, the start channel or start frequency, the one where the scan has stopped, or the marked slot |
| Writing begins on one side, and the other side is selected before the message is sent | It goes out on the side that is selected when it is sent |
| The other side is selected while a message waits | The radio goes there. With other effective values the message ends, and is shown as failed. With the same values it stays, and is sent |
| While a message waits in dual watch, another channel is put on the selected side. The same with a message that waits without dual watch, and dual watch is then turned on with another channel selected | The radio goes to the selected channel at once, also when it is already on the other channel of the pair. Then as in the row above. The next message goes out on the new channel and nowhere else |
| While a message waits, the same channel is selected again, or the two sides are exchanged and the same channel stays selected | Nothing changes for the message |
| The radio listens to the other side of dual watch, or a zone scan searches. A message is sent, and the watch or the scan is ended with a return to the selected side or the start channel before the radio has taken the message | The message stays, and goes out on that side or on the start channel, never on the channel that the radio listened to |
| **1c.** A scan searches. A message is sent, and the scan is stopped with Scan or Back before the radio has taken the message, so that the radio stays on the channel that it was passing. The same with Quick Watch, which goes back to the stored place | The message belongs to the start channel, or to the channel that was in use in Quick Watch. When the channel that is now in use has other effective values, the message ends, and is shown as failed. With the same values it stays, and is sent |
| **1c.** Quick Watch with a chosen channel after *Talk here*, once in a slot and once in no slot. A message is sent while the radio listens to the chosen channel, to the marked slot and to another slot. Again with an empty marked slot | It goes out on the chosen channel, with the timeslot and code in use there, and never on the marked slot |
| **1c.** The same, and the chosen channel was edited or deleted | Refused, with the reason that PTT gives. Nothing goes out on the marked slot |
| **1c.** The marker of Quick Watch is moved by hand, and then a message is sent | It goes out on the new slot |
| **1c.** The marker of Quick Watch is moved by hand while a message waits: to a slot with other effective values, to a slot with the same values, and to a slot for which PTT is refused | The radio follows to the new slot. With other effective values the message ends, and is shown as failed. With the same values it stays, and is sent there. Where PTT is refused, it fails with that reason. In each case nothing goes out on the old slot, and Quick Watch goes on |
| **1c.** The marked slot is empty or deleted, and there is no chosen channel. A message is sent while Quick Watch searches, and while it has stopped on another slot | Refused, with the reason that PTT gives. Nothing goes out on another slot or on the channel from before Quick Watch. Quick Watch goes on |
| **1c.** A zone scan has stopped on a call. A message is sent during the look at the priority channel | The radio tunes back to the channel where the scan has stopped, and the message goes out there. Never on the start channel or the priority channel |
| **1c.** The channel in use cannot be tuned when a message is sent: in a zone scan and a VFO scan that search or have stopped, in Quick Watch, and in dual watch | The message is refused as PTT is. It fails with `Channel not available`, is shown as failed, and nothing is sent on another channel. Nothing else changes: the receiver goes back to where it was, and the scan, dual watch or Quick Watch goes on with the same place, start channel, selected side and marker |
| **1c.** The tuning fails only when the radio already stays on the channel for the message, for example when it follows to the other side of dual watch or to the new slot | The message fails and is shown as failed. The scan or the watch goes on as after a message that was delivered |
| **1c.** The same, and the scan or the watch cannot go on either | It ends by the rule of section 5.2: a scan and Quick Watch go back to where they started, and dual watch ends on the selected side |
| **1c.** The channel refuses data for ten seconds without a break | The scan or the watch goes on. A message that is not sent yet fails then, is shown as failed, and is never sent later. The next message that is sent by hand keeps the radio on the channel again |
| **1c.** Channels A and B have the same effective values. A is in use and refuses, and B permits. A message is sent on A, and more than ten seconds pass, so that the scan, dual watch or Quick Watch goes on and comes to B | Nothing is sent on B. The message has failed and is shown as failed. The next message that is sent by hand works |
| **1c.** The ten seconds pass while a message is already on the air, or while the radio waits for its answer | Nothing changes for that message |
| A scan is started while a message waits | It begins when the message is delivered or has failed |
| **1c.** The radio listens to an analog channel, and then to a receive-only channel, when the menu is asked to send. The channel in use can send DMR data | The menu accepts the message, and it goes out on the channel in use |
| **1c.** The other way round: the radio listens to a DMR channel, and the channel in use is analog, and then receive-only | The menu refuses and shows the reason. Nothing is sent. When the channel in use becomes such a channel only after the menu has accepted the message, the message fails and is shown as failed |
| A message that has already been on the air, and the operator changes the effective values | It goes to its end. It is not tried again |
| Two receivers | The second receiver goes on listening. When it fails and the first one does both: as with one receiver |
| Position, registration, IP and APRS over DMR while dual watch, a scan or Quick Watch runs, and no message waits | They do not keep the radio there. The table in *DMR data, the starting list for 1c* says what can get lost and what can go out on the other channel. That is open in #603, so this row follows its answer. While a message waits, they go out on its channel |
| The place changes before the data service takes the message from the outer ring, and after it | As the row of the inventory for the ring says |
| Only the receive frequency changes | The message stays. The waiting time of a registration can start again |
| A timeslot or a code by hand, a picked contact with its own timeslot, a save, and Back | It counts as a change only when the effective values are different afterwards |

T17 and T18, and T4 with the question of a private reply, are in [stage 5](stage-5.md). [Stage 2](stage-2.md) runs T2 to
T5 and T7 again with a talkgroup in the save, because holding OK saves a talkgroup only from then on. In stage 1, T7
uses the picker's own *Save*. *Changing the place*, *The editor of a channel setting*, *PTT together with a change of
place* and *Satellite and the VFO* belong to the same group and have their own sets here.

**To hold the save at the two points that matter**, the storage code gets two hooks that only the host tests use: one
after the check, and one before the write. A change is let in at each of them.

**What a wrong build fails:**

| Wrong build | Fails |
|---|---|
| The check is made when the save is requested, and not when it writes | T2, the change first |
| The cleanup names no place | T2, the save first. T3 |
| The identity is only the channel's number | T4, T5 |
| The identity is only the place, so the knob cancels the channel editor | T6 |
| Satellite still stops things before it checks | T9, T10 |
| The scan is kept, but Satellite refuses because a scan is on | T8 |
| A stop or an update that names no session | T11 |
| The screen puts dual watch back from the receiver | T1, T13 |
| The screen shows the new state before the answer | T14 |
| A refusal ends a roaming search, a beacon or a Mode Search | T15 |
| The arm checks only that some satellite is tracked, or the check is made when OK is held | T21 |
| The channel's record is compared, and not what it sends | T22 |
| Every write counts as a change | T22, the second run. T19 |
| DMR data uses the channel's stored timeslot, or a message takes the voice target | T23 |
| A message goes out on the channel that the receiver is on, or dual watch, a scan or Quick Watch goes on while it waits | T23, the cases with dual watch |
| An edit of the marked slot changes or ends the chosen channel, or an edit of the chosen channel is not seen | T22 with a chosen channel |
| An unsent message is kept after the ten seconds, and goes out on another channel with the same values | T23, the rows about ten seconds |
| A message goes to the marked slot although there is a chosen channel, to any channel when the marked slot is empty, or to the start channel during a look at the priority channel. After a failed tuning the scan or the watch stops, or goes back to where it started although it can go on. After the marker is moved, a waiting message is sent on the old slot, or the radio stays there until the message is done. The menu checks the channel that the receiver is on | T23, the rows marked 1c |
| The identity of a key is taken when the key is handled | *A key that waits* |
| A scan that cannot go on stays where the receiver is, or *Scan resume: Stop* goes back | T19 |
| The switch does not cover Satellite, the saves or the requests of the screens | The build with the switch off |

**A key that waits, the set of cases** (1b). Each key is stopped at two points: before the screen handles it, and before
the radio core takes it. At each point, another channel comes into use.

| Case | Result |
|---|---|
| OK, holding OK, a typed number, a talkgroup step, a timeslot by hand and Back, pressed while A was on the screen. Then B | Nothing changes on B: `Channel changed` |
| A, then B, then A again | The press belongs to the first A: nothing changes |
| A list, and the highlighted row has been replaced by another one | `Channel changed` |
| B has the same tile and the same values as A, so the picture looks the same | Still nothing |
| Two quick steps of the channel knob | Two channels. They are worked out one after the other in the core, and are not refused |
| Two quick steps of the talkgroup key, and the channel changes between them | The first counts on A. The second: nothing |
| A step of a knob, which has no moment of pressing down | It belongs to the picture at the moment of the step |
| A key that repeats while it is held | Every repeat belongs to the picture of the first press |
| A key that a computer sends | It belongs to the last completed picture when the command arrives |

**Satellite channels from a computer** (1c). A computer asks for satellite channels, with A as the channel in use.
Halfway through, B comes into use. In a second run, new satellite data is loaded halfway. All channels are made from A's
template and from the list of satellites at the request, or none is. Next valid action: the same request again uses B's
template.

**One limit.** These tests decide the order of two tasks only at the points where a test can stop them. They do not find
a fault between two instructions. The review of 1b and 1c has to read the code for that.

**PTT together with a change of place.** PTT is pressed, and in a second run already held, in the same reading of the
keys as each way. The radio sends the old plan or the new one by rules 3 and 5, or refuses. It never sends anything
else. A new press then sends the new plan.

**The old debug link commands, one after the other** (section 5.2). The radio starts in the VFO, then in a zone scan,
in Quick Watch, and with a satellite tracked:

| Sent | Result |
|---|---|
| VFO off, zone, channel | Three changes, in this order, each with its own plan and number. The last place is that channel |
| The same, and the zone does not exist | The zone is refused. The program gets the same answer as today, which only says that the command was accepted for the radio. The result and its reason can be read with a debug link view key. The channel counts in the zone that is in use, as today |
| VFO on, then a frequency | The VFO that was used last, then its new frequency. The other VFO is as before |
| The same with a frequency outside the bands | The VFO, with its frequency from before |
| PTT between two of them | The place in between, by rules 3 and 5, or nothing |
| The new request with the whole destination, from the screens, the web page and rigctl | One change with one plan |

**Two checks of the code.** A test reads the source. It fails on a caller of `scan_stop(…, false, …)` that is not
allowed, and on a call that moves the radio to another place past the one function. Allowed are Scan, Back, the
computer's stop command, *Scan resume: Stop*, and PTT or a setting by hand on a held channel. It allows the old calls
only inside the part for the switch off.

One build test has the switch off, on the AnyTone boards and on one other board. It runs today's tests without a change.
It also runs some of today's commands and screens, so that a missing part of the switch is found: dual watch from a
scan, tracking from a scan, holding OK and then turning the knob, and the debug link commands in a row.

**Satellite and the VFO, two more sets** (section 5.1, stage 1):

- Satellite tracks. The step key, a typed number, *Call back*, a timeslot, a code and a tone set for the channel change
  nothing in what is shown and sent: the tracked satellite's uplink and tone.
- Dual watch, side A selected. A has TG 3100 as its own and TG 91 picked, B has TG 3120 as its own and TG 93 picked.
  Tracking starts and ends. The first PTT afterwards sends A, TG 91 TS1 CC1, and after a change to side B: TG 93. The
  same when tracking is refused at its start. When a VFO scan, a zone scan or Quick Watch is started during tracking
  instead: afterwards neither TG 91 nor TG 93 is in use, and dual watch does not come back. No PTT is sent before the
  new picture is drawn, and when tracking ends by itself, none in the first second.
- The same without dual watch, with TG 91 picked before: the first PTT afterwards sends TG 3100 TS1 CC1.
- VFO A has a jump to TG 91. Its frequency is changed and then set back: the VFO's own target. The same for the mode,
  the SFR role and a change of only the transmit frequency. VFO B on the same frequency and mode is another channel.
  Dual watch that listens to B and comes back does not end the jump on A.

**PTT in a menu, the set of cases** (section 5.1, rule 3, stage 1). The own target is TG 3100, and an automatic reply to
TG 91 is in use. Settings is open when its time ends. The times count from that change:

| PTT | Result |
|---|---|
| Pressed at 0.1 s | Nothing is sent. The menu draws `PTT TG 3100 TS1 CC1` |
| Pressed again at 0.3 s | Refused: `Not sent: target changed` |
| Pressed again at 1.1 s | TG 3100 TS1 CC1 |
| Pressed at 0.1 s and held down past 1 s | Nothing, until it is released and pressed again |
| Not pressed before 1.5 s, then pressed twice | The first press only draws the plan. The second sends TG 3100 TS1 CC1 |
| Pressed at 0.1 s. At 0.6 s the plan changes by itself again. Pressed at 0.8 s and at 1.1 s | The press at 0.8 s only draws the new plan. The one at 1.1 s is refused |
| Then pressed at 1.7 s | The new plan |
| The plan changes 1 ms before or after the second press | Never the new plan with that press |
| Home drew the plan before the menu was opened, and more than a second has passed | The first press sends |

| Stage | Tests (in `tests/host`) |
|---|---|
| 1 | **Every row of appendix B that starts with 1, asserts the plan.** A call to TG 91 on a channel with TG 3100, reply window on: **the call screen that was drawn shows `PTT TG 3100 TS1 CC1` before the first PTT**, and `PTT replies` is nowhere. Then PTT during the call sends 3100 and no window follows. The same line in P25, NXDN, YSF and M17, on each display size, in large text, with the monitor open, with a scan stopped on the call, and in dual watch with the call on either side. The notice after a private call shows the line too. PTT after the call ended by itself sends 91 after the first second. After a private call: 3100. Last heard: OK on each kind of row (group, FM, private, all call, no target, code that differs, code not known, channel deleted, edited and moved, VFO changed) and *Reply privately*, **then PTT on Home**: A27a to A27d. Today's picker and each other list: a contact with no timeslot, with the same one and with another one, a caller with no contact, after a timeslot set by hand, after a jump, during the time after the call and when it ends, and in each other mode. **The later parts are not there yet**: no Reply key (*Call back* only), no private question, a marked slot of Quick Watch with stored values only when it is built without #604's Stage 3, one call from the picker, no shortcut list. Receive-only channel A with transmit channel B, both ways round, in dual watch, Quick Watch and scan. The marked slot empty, deleted, or not tunable. The dual side not tunable. PTT 1 ms before and after: a scan stops, a scan moves on, the marker moves by itself, talk back, the reply window ends, a row times out. The sets above for changing the place, work for a place that is gone (T1 to T16, T19 and T20), a value set by hand, *Talk here*, the channel in use, a held scan, a change during a scan, Copy to VFO with its transmit blocks and its modes, Satellite, the VFO and a menu. The PA level guide, with its test armed: something ends the test while PTT is held, and nothing is sent until PTT is released and pressed again (`pa_wait_release`, `core/radio/radio_sm.c:14326`). FM with and without a transmit tone, and with Reverse and Talkaround: the frequency and tone on the screen are those sent. PTT refused while the scan searches and while it is stopped: busy, receive-only, and refused late by the transmitter. The scan goes on with the key held. It then stops on a free channel, and the second of rule 3 ends: nothing is sent until a new press. A digital start whose permit tone is delayed (P25, NXDN, YSF, M17 and DMR), and in that time the channel or frequency changes, or PTT is released: never the new channel, and no second try. The scan, Quick Watch and dual watch moving to another channel **while PTT waits**. The channel edited or deleted during a call |
| 1, not the operator | **Every row of appendix E that is not the operator's PTT, asserts the plan**, with a target picked by the operator that must not appear in it. Hotspot: a host burst for each timeslot and mode, before, during and after a refused PTT key. Satellite: PTT on an uplink with CTCSS during a Doppler step, 1 ms before and after it, refused in no case. Satellite A tracked and B highlighted, on every satellite screen and size: the screen that was drawn names A with its uplink and tone, and PTT sends those, or PTT is refused. The arm burst sends 74.4 Hz on the uplink of the satellite that was on the screen, and the tone of the channel is back afterwards. T21. A listen-only pass refuses PTT and the arm burst. SFR user and extended range: the values of section 5.6. Repeater role: PTT is refused, and the repeat goes on. A private call never opens the reply window |
| 1, keys | `inputTest`, on FM and on each digital mode: a key and PTT in the same sample, in both orders of the key map. A key whose action still waits in the queue, and a full queue. A frame drawn with the plan before: PTT waits. The key accepted but no frame drawn: PTT waits. PTT released while it waits: nothing is sent. A DTMF key held past the end of the transmission: nothing. PTT just before and just after the hold time. PTT released before the number. A key down before DTMF is ready. A lost microphone link while a key is held, then PTT. Keys locked. Press and hold assigned to different jobs, and Reverse or Talkaround on either. The screen 100, 499 and 600 ms late. VOX, a computer, Bluetooth and the 1750 Hz key in each |
| 1, owners | Every row of appendix A that starts with 1, and leaving channel A and coming back. Dual watch started on A with TG 91 picked: A keeps it, and B has its own. APRS sends while TG 91 is picked: it stays. A change to a zone that has the same channel first: no change. The hotspot starts and ends with TG 93 picked on the other side of dual watch: own on both sides. A DMR data message, new and waiting, at each change (T23). A contact that changes, and PTT after the reload (T22). WIRES-X |

### DMR data, the starting list for 1c

These are cases to check against the code of PR #603 as merged. **They are a starting list and not rules of the
design.** The rules are in section 5.6. The cases of T23 above test them. Lines are of #603 at `13b3ab770`.

**Which channel, and the order of things:**

- The selected side of dual watch, the chosen channel or else the marked slot, the channel on which a scan has stopped,
  also during a look at the priority channel, or the start channel of a scan that searches (section 5.1).
- #603 first tunes to the channel, and only then takes the message (`data_bind()`, `core/radio/radio_sm.c:8251`). All
  tries go out there, and the radio waits there for the answer.
- A scan or a watch that is stopped before the radio has taken the message: the message still belongs to the channel
  that was in use when it was sent. The stop then counts as any other change of place.
- A message that waits while the operator selects the other side, puts another channel on the selected side, turns dual
  watch on, or moves the marker. Test both orders in the queue, with and without a chosen channel, with the same and
  with other values, and with one more move of the marker just before the first burst.
- The menu checks the channel in use, and not the one that the receiver is on (`data_deny()`, `:4311`).

**When a message ends:**

- "Effective" values are those that the transmitter is set to at that moment. The same values written again are no
  change. A change to other values and back is two changes.
- After a reload the permission is needed again, also when the four values are the same.
- The channel cannot be tuned when the message is sent: `Channel not available`, and the receiver goes back to where it
  was. The scan keeps its timers and its list. If the way back fails too, use a safe state that is not available, and
  send nothing.
- The tuning fails later, while the radio stays there for the message: the scan or the watch goes on as after a message
  that was delivered. A refusal at the start and a failure while the radio follows a later selection are two cases.
- A message that has been on the air goes to its end when the values change. It is not tried again, and its answer is
  accepted for one more waiting time (`dmrDataService.c:2412` to `:2443`).
- The ten seconds: #603 marks `data_stuck`, and `data_held()` then no longer holds the radio
  (`core/radio/radio_sm.c:1648`, `:4862` to `:4877`, `:7870` to `:7884`, `:8257` to `:8267`). The data service still
  has the message, and asks for the permission of the channel that the receiver is on. So 1c has to end the message
  there.
- A Tier III grant (off in Crucible releases) is exempt: the system moves the message to the channel that it grants.

**The other data, the ring and registration:**

- `tx_target_edit()` and `dmr_configure()` (`core/radio/radio_sm.c`) and `tx_start_data()`
  (`core/dmr/call/dmr_call.c`) already use the timeslot and code in use, so nothing is worked out a second time.
- The outer ring keeps items that the service has not taken yet. A change of the values does not empty it.
- Registration also looks at the receive frequency, and starts only when all values have stayed the same for about five
  seconds (`core/radio/radio_sm.c:4879`). A new timeslot or code can start a new registration, because it can be another
  network. It may not start while dual watch or a scan keeps changing the values.

**What 1c adds to #603:** the chosen channel, the refusal for an empty slot, the held channel during a look at the
priority channel, a waiting message that follows the marker, a scan that is stopped just after sending, the scan or
watch that goes on when the channel cannot be tuned, the check in the menu, and the end of an unsent message after ten
seconds.

**The pull request says** which checks of PTT count only for voice, which busy states a message may wait for, and where
the permission is checked for the last time before the first burst. *Refused means that everything goes on* in section
5.2 is about checks that never tune. PTT and a message can also be refused after the radio has tuned (section 5.1,
rule 2), and then the receiver goes back.

**Position, registration, IP and APRS over DMR while no message keeps the radio on a channel.** On a radio with one
receiver, dual watch, a scan or Quick Watch goes on. The data then uses the channel that the receiver is on at that
moment, and a change to other effective values ends what waits. Radios with two receivers have this only in a scan and
in Quick Watch, and in dual watch while the second receiver does not work. This is open in #603. Today's firmware does
it too:

| Data | Can it get lost? | Can it go out on a channel that is only listened to? |
|---|---|---|
| A position by APRS over DMR | Yes: when that channel is not DMR, when other data is being sent, or when the radio goes on before it is on the air. It is not sent again. The next one is the next beacon | Yes |
| A location report that a server or a radio has asked for at intervals | Yes, that one report. The next one comes after the interval | Yes |
| The answer to a request for the location | Yes, when it waits to be sent and the radio goes on | Yes, when the radio has gone on before it prepares the answer |
| A registration | One that waits ends, and has used one of its six tries. The next try follows its schedule. After the last one there is none until something changes or the server asks | Yes, when the receiver stays there for about five seconds, for example during a call. The radio then registers with the values of that channel. Signing off goes out on the channel that the receiver is on |
| IP packets | Yes: one that the data service has already taken. One that waits in the outer ring stays, until it is too old | Yes, one from the outer ring |
| Acknowledgments and other answers of the radio | Yes, when the radio goes on before they are sent | No. They go out where the request was heard, or not at all |

## Starting point for the code

**A help for whoever writes stage 1, and no rule.** The design says what must hold (section 5.2). How the code does it
is decided in the review of each pull request. Line numbers are those of the baseline.

**What the reviews propose:**

- **Saves.** Bind the values, the write and the cleanup to one number for the place and one for the stored record. Check
  both under the storage lock, or give the write a guard that fails when one has changed. Do not let the radio task wait
  for the flash. The save that waits for an answer, and the save of a talkgroup, use the same guard.
- **Satellite.** Prepare the start with no effect, against the stored place. Name the satellite by its catalog number
  and the number of the data file. One step in the radio task then takes the prepared start or refuses it. Updates and
  stops name their session.
- **Two traps in Satellite.** The check of a new satellite must not use the work buffer of the one that is tracked, or
  that of the search for passes (`record_scratch`, `core/satellite/service.c:186`, `:351`). A stop has to do nothing
  also when no session is its own (`core/radio/radio_sm.c:1874` to `:1885`).
- **Dual watch from a scan.** The place to change is `core/radio/radio_sm.c:8014` to `:8021`, and the side that the
  screen takes from the receiver, `core/ui/ui_dual.c:556`. The radio core works out side 2 against side 1 in today's
  order (`:527` to `:566`): the last side 2. If that is the same channel as side 1, the last side 1, else today's
  default. When nothing is left, the start is refused and the scan goes on.

**Where today's code does it another way:**

| Subject | Where |
|---|---|
| A request ends a scan or Quick Watch before it is checked | `radio_sm_request`, `core/radio/radio_sm.c:14439` to `:14464` |
| Separate stops before a change of place | `scan_start`, `quickwatch_start`, `dual_start`, `radio_sm_satellite_prepare` (`core/radio/radio_sm.c:8068`), and the change to the other VFO |
| A scan is told to stay on its channel | `scan_stop(…, false, …)`. *Two checks of the code* has the callers that stay |
| A scan, dual watch or Quick Watch ends by itself where the receiver is | `core/radio/radio_sm.c:6821` to `:6883`, `:7511`, `:7528`, `:7623`, `:7646`. *Scan resume: Stop*: `:7919`, and `core/radio/scan.c:212` |
| A codeplug is loaded | `reload()`, `core/radio/radio_sm.c:11857` to `:11937`. It runs after **every** write, also after the radio's own save, and it can wait for minutes. The conditions are at `:15363` to `:15372`. One of them is that no PTT is held, and `ptt_down()` (`:10258`) notes the key before the checks that can refuse it. So today a refused key that is held holds the reload back. Stage 1 changes none of this |
| The stored codeplug has been written | `codeplug_serial()` goes up under the storage lock with each write. The radio core has the number of its last reload in `sm->codeplug_serial`. The same number means only that no finished write was reported. A write that is running or was cut off does not change it |
| What is stored for the next start | `persist()`, `core/radio/radio_sm.c:11390` to `:11490`. Also `zone_settle.c:21`, `:83`, where the core has to have the last word |
| The order when the stored channel is gone | `core/radio/radio_sm.c:11331` |
| Holding OK, and its cleanup | `save_channel_job`, `core/ui/ui_svc_storage.c:2102` to `:2166`. `radio_req_clear_temporary()` at `:2143`. The squelch default at `:2133` |
| The channel editor, the talkgroup save, the save that waits, the zone editor | `core/ui/ui_svc_storage.c:2221`, `:2410` to `:2462`, `:1775` to `:1795`, and `core/ui/ui_svc_zone.c:224` |
| A channel made from a satellite | `core/satellite/channels.c`: its template is the channel in view when the save runs. It has to be the one from the moment of the key, or of the computer's request |
| Satellite: request, updates, the list of passes | `core/radio/radio_task.c:287` to `:305`, `core/satellite/service.c:165` to `:300`, `:415`. A satellite is known by its place in the list, and opening the passes after a new data file ends tracking |
| The satellite screens stop what is tracked | `core/ui/ui_satellite.c:834`, `:1000`, `:1032` |
| Hotspot, bench mode, SFR role, *Use* in Mode Search | `core/radio/radio_sm.c:10878`, `:10984`, `:13053`, `:13369` to `:13406` |
| Roaming, APRS, the detour of the debug link | `core/radio/radio_sm.c:8119` to `:8525`, `:8545` to `:8743`, `:11938` to `:12180` |
| The screens of dual watch work out the sides | `core/ui/ui_dual.c:1046` to `:1069` |
| Two or three requests in a row | `core/ui/ui_app.c:1294`, `core/ui/ui_menus.c:1578`, `:1959`, `:2979`, `core/ui/ui_find.c:456`, `core/net/radio_ctl.c:66`, `core/net/rigctld.c:103` |
| A request that does not fit in the queue is lost without a word | `req_dropped` |
| Old debug link commands, and their answer | `core/debuglink/debuglink.c:501` to `:574`, `core/radio/radio_task.c:832` to `:837`. A view key checks a copy: `core/debuglink/debuglink_view_radio.c:682` |

**Today's code that the design names without a line:**

| Subject | Where |
|---|---|
| Talkaround and Reverse, and why a repeater key is refused | `core/radio/radio_sm.c:735`, `:760`, `:14262`, `repeater_reply` |
| *Copy to VFO*: the action and its fields | `core/radio/radio_sm.c:2212`, `:2289` to `:2397` |
| *Copy to VFO*: the marks for encrypted P25 and for NXDN | `core/radio/radio_sm.c:2299`, `:2778`, `core/radio/radio_nxdn.c:204` |
| *Copy to VFO*: a timeslot by hand during one call, and a listen-only satellite | `core/radio/radio_sm.c:2380`, `:2371` |
| *Copy to VFO*: which VFO in dual watch, and why the other side is lost while it waits | `core/radio/radio_sm.c:14441`, `core/ui/ui_dual.c:1049` |
| Back on Home, and `Nothing to save` | `core/ui/ui_app.c:1895`, `:1257` |
| The contact's timeslot is ignored for a list's row | `core/ui/ui_app.c:199` |

**What the switch covers:** the step in the radio core, the way of a Satellite request through the radio task and the
service, the requests of the screens, the web page and rigctl, the screens of dual watch and Quick Watch, and the
storage job of a save.

## Notes from review

- What turns stage 1 on, and what Satellite gives back, are in the design (sections 10.2 and 5.1). This file only tests
  them.
- Satellite: test the end by the operator and by a timeout, a refused start, and a new channel and a VFO scan while dual
  watch waits. Press PTT just before and just after the first picture of the new plan, also with a key that is held
  already. After the VFO scan has stopped, the records of the dual watch that waited must not come back.
- *Copy to VFO* while dual watch waits for Satellite: the choice of the VFO in running dual watch
  (`core/radio/radio_sm.c:14441`) is not made today while dual watch waits. Use the same code for both (decision 14).
- A start of Satellite that is refused without dual watch keeps the owner. A scan or Quick Watch goes on as it was,
  because nothing ends before the checks have passed (section 5.2).
- A33b: during the look at the priority channel, the plan of the held channel is on the screen. PTT tunes back to
  exactly that channel before the busy check. If that fails, PTT is refused and uses no other channel.
- *Talk here*: a computer that empties one slot of several is not *Clear slot*, and the chosen channel stays. *Clear
  slot* ends it, and so does the end of the last filled slot.
- A15 and A17: the tables for Talkaround, Reverse and Copy to VFO are in section 5.2 of the design. A2, A17, A33b, A37,
  A37b, A39, A48, A54 and A55 differ from today, and the reason is in the row.
- Test both orders of merging with #604's Stage 3.
- The guard of a save (1b): the pull request names the exact point in the storage writer where the identity is checked.
  The storage lock keeps other writers out. It does not keep a change of place out, so the guard has to order the two,
  and the radio core must not wait for the flash.
- The identity of a key (1b): the queue holds 16 entries (`core/input/input_task.c:25`). When it is full, steps of a
  knob are added up and other keys are dropped (`:67`). A dropped key counts as refused, and added-up steps keep the
  picture of the last step.
- A question and a list row have an identity of their own beside that of the place. OK counts only for that question or
  row.
- Satellite (1c): just before the start takes effect, check the number of the data file and the catalog number again.
  The data of the satellite that is tracked and the work area for checking another one are two different buffers. T9 and
  T14 check what is stored and the state after a restart, not only what is drawn.
- Anything that can still fail after the destination was checked is handled at the moment of the change, with the same
  result as a refusal: everything goes on.
- The arm (1c): 1c checks the request, the session and the timer. 1e checks the tone and the uplink together with PTT.
- DMR data needs PR #603 in the tree. If a statement of section 5.6 and that code differ when 1a starts, stop and ask.
  Do not choose. The rows of T23 that are marked 1c are known differences, and 1c changes the code to the rules of
  section 5.6. The other details are a starting list, checked against the code of #603 as merged.
- DMR data that the radio sends by itself (1a): that it can go out on a channel that is only listened to is open in
  #603. Today's firmware does it too. Stage 1 neither changes nor solves it.
- *Talk here* (1e): Dave left it out of Last heard for 0.16 on 2026-12-24. In Quick Watch it is there today
  (`core/ui/ui_quickwatch.c:1540`), and A46b and the chosen channel depend on it. If the entry is missing in the menu of
  Quick Watch when 1e starts, 1e brings it.
- The last check before the carrier (1d, 1e): the pull request names the exact point where the carrier really starts,
  for each path and each platform, and shows that every start of the operator and the SO-50 arm pass the last check of
  the target before it (appendix E). A start that is canceled must not come out later. The estimate has no part of its
  own for this, so the inventory says if it needs more.
- DMR data (1a, 1e): with #603, the time for the answer to a request that was already sent goes on after a change of
  the effective values, and only its repeats are dropped. The statement about two receivers is only about dual watch. A
  scan or Quick Watch can tune the first receiver elsewhere on such a radio too, except while a message waits.
- DMR data (1e): a finished reload alone never allows the same item to go. The permission is needed after the reload
  too, and an item that has lost it ends, also when the four tuning values are the same. The outer ring keeps its own
  rule from the inventory, because #603 does not empty it.
- Two tests that look alike are different (1b, 1c, 1e): work from an old session or place against work from the same one
  (T1 to T21), and a change to something unrelated (the second run of T22).
- The same carrier after a new press (1d): a new press while a transmission ends may use the carrier that is still on
  only when that carrier already matches the checked plan and the protocol can begin a new transmission there. Otherwise
  the old one finishes, and the new one starts by itself after a new check. On the HR_C7000, `tx()` can arm the RF task
  before the modem's interrupt (`docs/spec/modem-hrc7000.md:550` to `:565`), and DMR can use `dmr_keyed` again
  (`core/radio/radio_sm.c:4276` to `:4297`). Test another frequency, another tone and another digital destination, and
  the same plan.
- An own save (1a, 1b): its identity counts for the result of that save only. An edit by a computer before the reload
  does not become an own save.
- The release note about editing (1b, 1e): the new behavior starts when the radio has loaded the change. Say so in the
  note when it is written for the release. A47a can point directly to the rule of the full second.
- An own save and then a change by a computer before the reload (1b, 1e): keep that test, also when both change the same
  record.
- The end of an unsent message (1c): #603 stops holding the radio after the ten seconds, but it does not cancel a
  request that it has accepted (`core/radio/radio_sm.c:1648`, `:4862` to `:4877`, `:7870` to `:7884`, `:8257` to
  `:8267`). Show with the merged code that an unsent message sent by hand cannot come back from the data service or from
  the outer ring after its end. A burst that has already gone out, and the wait for its answer, follow their own rule.
- The way back in a zone scan (1c, 1e): move b also counts for Scan skip (A36). After PTT or a message is refused, the
  receiver can be tuned back after a short change, while the scan and its timer go on.
- "Never tunes" (1d) is about the check before a change of place. A try to transmit does tune, checks again if the
  channel is busy, and goes back when it is refused. Test that, and a way back that fails.
- Flash (1e): measure first, and drop only what Dave approved. The separate work adds 350 to 800 bytes, of 400 to 900 in
  total, because 50 to 100 are already in stage 1.
- Hand-over to later stages: stage 2 runs T22 again for a save with several records, only for the reload and the own
  save. Stage 5 and #604's Stage 3 run T23 again with a real Reply, a marked slot with a heard call and a chosen
  channel.
- VOX (1d): it is held off only by a plan that has changed or is not on the screen yet. After an unrelated change it
  works, with its usual checks.
- A step (next talkgroup, next channel) and a target (this talkgroup, this channel) are different kinds of waiting work
  (1b). Two steps in the queue are two steps from the place that they were pressed on. A target is the same however
  often it is asked for.
- The parts of T21 to T23: T21 is in 1c, its check for tone and carrier on the old path in 1d, and all of it again in
  1e. T22 is in 1a for the radio core, in 1b for the storage, and in 1e with the drawn plan and the full second. T23 is
  in 1a for the data service as it is, in 1c with the rows marked 1c, and all of it again in 1e with the function of
  section 5.6.
