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

**Stage 1 turns on as a whole** (section 10.2 of the design). It has one switch. It comes as the inventory and then six
pull requests with code, each reviewed alone with its own tests. The letters 1a to 1e are the ones of the earlier
reviews:

| | Contents | Needs | Flash (estimate) |
|---|---|---|---|
| Inventory | The list from the code and the search that repeats it (below), with its own review. No firmware code | | None |
| 1w. The codeplug write | What the radio may transmit from just before the first changed byte to the end of the reload, for every transmitter: the state of the stored codeplug, the gate between write and carrier, the write check for every source, the unfinished write with its ways out, and the two texts. It brings the comparison of what a channel sends, which 1a uses too. [Its section](#the-codeplug-write-1w) | The inventory accepted | 400 to 900 |
| 1a. The one step and its contract | The function that changes the place, with its seven steps and its reasons. The identity of a place, a record and a tracking session. One request with the whole destination, from the screens, the web page and rigctl. The old debug link commands. What ends by itself, and what the channel in use does after a reload (A47, A47a). The start of hotspot, bench and repeater mode. *Use* in Mode Search and the SFR role with their VFO | 1w | 325 to 625 |
| 1b. Saves and editors | Holding OK and its cleanup, the channel editor, the zone editor, saving a talkgroup, a save that waits for an answer, an editor of a channel setting, and a key that sets something for now, with the picture that it belongs to | 1w, 1a | 200 to 425 |
| 1c. Satellite, dual watch and Quick Watch | The satellite is checked before the start, and tracking has a session and data of its own. The SO-50 arm and *Pass squelch* carry that session. Satellite channels that a computer writes use one fixed template. The screens of all three follow the radio core. *Copy to VFO* from Satellite. A text, a call alert or a radio check goes where PTT would go, or is refused as PTT is (section 5.6) | 1w, 1a | 300 to 950 |
| 1d. The right channel, or nothing | Rule 2: the checks run on the channel that will transmit, and another channel is never used in its place. A refused PTT leaves the scan or the watch running, and the press is used up, for every reason. A digital start sends the values that were copied when PTT was pressed. The write check of 1w is made on that copy. VOX and a computer go through the same checks. Rule 5: canceled keys | 1w, 1a | With 1e |
| 1e. The target on the screen. **It turns the switch on** | The send plan, the owners, the function of section 5.6, the PTT row on every screen, the wait for the picture and the full second (rule 3), the chosen channel of Quick Watch, and the reply window only after a group call | 1w, 1a to 1d | 850 to 1,700 with 1d |

1b, 1c and 1d do not need each other, so they can be reviewed at the same time. PTT is in two parts, because rules 2 and
5 need no owner and no picture. 1e cannot be cut further: the owner, the send plan and the row that shows it depend on
each other, and without the chosen channel, *Talk here* in Quick Watch has no defined plan.

**In each of the six:**

- **Every row of the inventory that belongs to it has a test that passes.** The switch stays off until that is true for
  all rows.
- **1w and 1a to 1d change nothing on a radio.** The switch is off in every image, and only host tests turn it on. The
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
| 1w | In appendix B: *A codeplug write that is not taken over yet*. In A47 and A47a: the time until the reload | **T22a to T22w**, with today's target, and the tests of the independent sessions |
| 1a | The place in A1, A13, A17, A18, A30, A32, A33a, A36, A37, A37b, A47, A47a, A48 and A52 to A55 | *Changing the place* and *Refused*: the place, the tuning and the records, except the lines with Satellite, dual watch or Quick Watch. *A change during a scan*. *The old debug link commands*. *Copy to VFO*: what is stored, in each mode, and the refused copies. **T15 and T16. T19, T20 and T22 for the radio core alone**, and T22a, T22b, T22e, T22k, T22l and T22w again with A47 and A47a. **T23** for the DMR data service as it is, without the rows marked 1c. The test that reads the source, and the search of the inventory |
| 1b | The saves in A47 and A47a | *The editor of a channel setting*. **T2 to T7**, without the private question in T4. **T22** for saves and editors, and T22i to T22k, T22n and T22r again with the saves as writers. *A key that waits* |
| 1c | The place in A28, A28a, A31, A39, A39a, A49 and A51a to A51c | The lines with Satellite, dual watch or Quick Watch in *Changing the place* and *Refused*. *Copy to VFO* from Satellite, with all its sets. **T1, T8 to T14, T21**. **T23**, the rows marked 1c, with a fixture for the chosen channel. **T19** with tracking that is running when the satellite data is replaced, and **T20** from tracking, both from end to end |
| 1d | A38a. In appendix B: *Any other key held*. *Quick Watch, marked slot empty, deleted or not tunable*. *Quick Watch, no slot filled*. *Scan, and PTT is refused*. *The refused key is still held*, without the second of rule 3. *Receive-only, transmit inhibited*. *A digital start waits*. *VOX, a computer*. *PTT released, transmission ending*. *A codeplug write that is not taken over yet*, again. The rows marked Today. Here "the target in use" is today's target | From the table at the end of the tests, row 1: receive-only channel A with transmit channel B, the marked slot empty, deleted or not tunable, the dual side not tunable, the PA level guide, PTT refused while the scan searches and while it is stopped, a digital start whose permit tone is delayed. Row *1, not the operator*: hotspot, the arm burst, a listen-only pass, the repeater role. **T21** on the old path: no tone and no carrier. **T22e to T22i, T22m and T22n** again, on the right channel and with the copied start. Row *1, keys*: all that need no picture |
| 1e | All rows in this file | **All tests in this file, also those of 1w and 1a to 1d again** |

**What 1a can test and what it cannot.** 1a tests the radio core alone, with no screens. So these parts come later:

- In 1c: T19 with a satellite that is tracked while its data is replaced, T20 from tracking, where the satellite service
  has to stop only after the new mode is accepted, and what the screens show in T13.
- In 1c: the rows of T23 that are marked 1c. The chosen channel of Quick Watch comes only with 1e, so 1c uses a fixture
  for it.
- In 1d: the check for tone and carrier in T21. It uses today's target, as 1w does in T22a to T22w.
- In 1e: the plan that is drawn and the full second in T19 and T22, also after the reload in T22a to T22w. Every PTT in
  T13, T19, T20, T21, T22 and T23. T23 with the timeslot and code from the function of section 5.6.
- A case of 1d that needs a new way of 1c uses a fixture in its place, or it names 1c as something it needs.

T17 and T18 need the question of a private reply, so they are in [stage 5](stage-5.md). T4 and T12 run there again with
their own variants, and [stage 2](stage-2.md) repeats T2 to T5 and T7. T23 runs again with a real Reply in
[stage 5](stage-5.md), and with a heard call on a slot in [#604's Stage 3](604-stage-3.md).

## The inventory, the first work

**This is the complete list of places where the rule of section 5.2 counts** (decision 19). The table of owners in the
design gives the rule and the known cases. The inventory is made from the code as the first work of stage 1, before any
behavior changes, and it is kept in this folder. It is a pull request of its own without firmware code, so that 1w can
follow it at once.

**What gets a row:** every place that queues work, saves, restores, times out, transmits, or ends a session. That
includes:

- requests from the keys and screens, the web page, rigctl and the debug link
- changes that a timer starts
- requests of a service: Satellite, DMR data, APRS, roaming, WIRES-X, voice prompts
- a codeplug that is loaded or written, `reload()` after every write, and the time between the two
- for each writer of the codeplug (USB programming, TFTP, and every save with several records): **the first moment when
  stored data can change**, where it reports its end, and where it can fail after a part was changed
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
2. 1w starts only when that review has accepted it.
3. If the inventory shows more work than the estimate of stage 1 (2,075 to 4,600 bytes), building stops, and Dave gets
   the new size.
4. The switch stays off until every row has a test that passes.

**Known rows to start with.** They come from the reviews. They are a start and not the whole list. *Where today's code
does it another way*, below, has more of them with their lines.

| Known row | Where today | Made for | Test |
|---|---|---|---|
| The SO-50 arm and *Pass squelch* | `core/ui/ui_satellite.c:975`, `core/radio/radio_task.c:847`, `core/radio/radio_sm.c:10480` | The tracking session on the screen. The need for an arm is checked again just before keying | T21 |
| The timer of the arm | `core/radio/radio_sm.c:15602` | That arm | T21 |
| A contact that the channel uses | `core/radio/radio_sm.c:3113`, `:3214`, `reload()` at `:11857` | What the channel sends | T22 |
| PTT and every other start from the first byte of a codeplug write to the end of its reload | The writers and the carrier: the tables of [the codeplug write](#the-codeplug-write-1w). The conditions of the reload: `core/radio/radio_sm.c:15363` to `:15372` | The values that this start sends, compared with stored data that is complete and readable, at the press and just before the carrier. A write to something unrelated and a change to the source's own settings are two different tests | T22a to T22w |
| A DMR message that waits | `core/dmr/dmrDataService.c`, `tx_target_edit()` of #603 (`core/radio/radio_sm.c:1657`). Which channel it goes to while dual watch, a scan or Quick Watch runs: `data_bind()` at `:8226`, `data_to_selected()` at `:8180` and `data_held()` at `:1645` of #603 | The effective transmit frequency, mode, timeslot and code in use on the channel where PTT talks. 1c makes these functions and the check in the menu (`data_deny()` at `:4308`) use the channel in use of section 5.1 in every state | T23, with the rows marked 1c |
| The outer ring of DMR data, before the data service takes an item | `dmrAirQueue.c:332` to `:410` of #603. A change of the values in use empties the service's own lists, but not this ring | To be written down: either the values in use when the item was put in the ring, or the rule that a late item is sent with the new values | T23, a change before the service takes the item and after it |
| The permission to send DMR data, and the bursts that are ready but not on the air | `dmrDataService.c:2359` to `:2492` of #603 | The effective values at the time of the permission | T23, a change to other values and back before the first burst |
| Registration (ARS): the values that it compares, and its waiting time | `core/radio/radio_sm.c:4859` to `:4890` and `dmrDataService.c:42` to `:49`, `:1676` of #603 | Receive **and** transmit frequency, timeslot and code. That is not the same as for a message | T23, a change of only the receive frequency |
| DMR data that the radio sends by itself while dual watch, a scan or Quick Watch runs: position, registration, IP, APRS over DMR | `dmrDataService.c:1622`, `:1964`, `core/aprs/aprs.c:303` and `dmrAirQueue.c:332` of #603 | Nothing today: it uses the channel that the receiver is on (the table in section 5.6). Today's firmware does this too, and it is **open in #603**. Written down as it is, not changed or designed here | T23, the row for this data |
| The first receiver, when the second one fails and the radio goes on with one | `core/radio/radio_sm.c:6313` to `:6315` of #603 | The selected side. The receiver's channel becomes no side | T13, T23 |
| A key that waits in the queue | `core/input/input_task.c:56` to `:69`, `:204`. The screen reads the state again before it handles the key: `core/ui/ui.c:241` to `:264` | The last completed picture at the press | *A key that waits* |
| Satellite channels that a computer writes | `core/debuglink/debuglink_satellite.c:255`, `core/satellite/channels.c:90` to `:148`. The template is read again for every channel | One template and one list of satellites, from the request that was accepted | *Satellite channels from a computer* |
| The list of passes is made again | `core/radio/radio_task.c:309` to `:324`, `core/satellite/service.c:216` to `:248` | It never stops tracking | T9, T19 |
| The satellite that is stored as selected | `core/satellite/ui.c:92` to `:107`. Today it is stored before the request is made | Stored only when the core has accepted the start | T9, T14 |

## The codeplug write (1w)

**A pull request of its own, straight after the inventory and before everything that relies on it.** It builds the six
rules of section 5.2 of the design, for every transmitter. It has its own review against the code. That review follows
every path from the first changed byte to the carrier, and not only the callers of `key_tx()`. 1w works with today's
target and today's screens. What the channel in use does after the reload (A47, A47a) comes with 1a.

**The states of the stored codeplug.** The radio core has one state for the codeplug:

| State | From | To | A start with values from the codeplug |
|---|---|---|---|
| Loaded | A reload that has loaded and checked the codeplug | The next write begins | Allowed. Nothing has to be read: one number is compared |
| Writing | Just before the first stored byte can change. The writer says what it can touch: which records, or the whole codeplug | The writer reports its end | Only when it is proven unchanged |
| Written | The writer has finished, and the reload is still to come | The reload has loaded and checked the codeplug | Only when it is proven unchanged |
| Unfinished | The write stopped halfway or was never closed, or the reload failed or never came | A way out, below | Only when it is proven unchanged |

- **Every write that begins ends with one of three answers:** nothing was changed, finished, or stopped halfway. A
  writer that goes away without an answer has stopped halfway.
- "Nothing was changed" takes back only the mark of that write. When an earlier write still waits for its reload, that
  state stays.
- **Proven unchanged** means: the stored data is read again, it is complete and readable, and it gives the same values
  and the same permission as the copy that this start will send.
- **Complete** means: the record with its in-use bit and its tag, its contact, its list, and the own ID or callsign that
  is sent all come from finished steps of the write or from parts that the write did not touch. They are readable and
  valid. After a write that stopped halfway they must also be **all old or all new**. A new channel with an old contact
  is not complete.

**The places in the code.** Line numbers are those of the baseline. The inventory adds what is missing here:

| Writer | The first byte can change | Finished today | Stopped halfway |
|---|---|---|---|
| USB programming (`core/cps/cps_openfw.c`) | The commit of the first sector, `:448`. The radio acknowledges each sector at once | `codeplug_written()` in `end_session()`, `:107` to `:114`, after the program closes the session (`:481`, `:495`) | The session ends because nothing came for 10 s (`CPS_SESSION_MS`, `:720`). Today that looks the same as a closed one. The radio cannot know whether more was to come |
| Fast USB programming, direct (`core/cps/cps_fast.c`) | `codeplug_kv_commit()` at `:724` | `end_session()`, `:333`, after the close at `:750` | The host stops the session or goes away: `:817`, `:828` |
| Fast USB programming, stored first | The first sector that is copied, `:296`. Storing it before that changes nothing | `codeplug_written()` at `:854` | One copy fails: the state is "failed", the next start copies again, and no message comes |
| Network, TFTP (`core/net/tftp_codeplug.c`) | The first sector that is copied, `:397`. The record that is written first changes nothing | `codeplug_written()` at `:472` | One copy fails, `:461` to `:473`: the next start finishes it, and no message comes |
| Saving a channel (`codeplug_set_channel()`, `core/codeplug/codeplug.c:1205`) | The record, `:1229` | After the tag, `:1244` | The record is written, and the in-use bit or the tag fails |
| Making or deleting a channel, a zone, a contact, a list | `:1136` to `:1184`, `:1277` to `:1429`, `:1843`, `:1859`, `:1912` to `:1928` | After the last record of the change | Any record after the first one fails |
| Own ID and callsign | `:1684`, `:1751` | The same call | The write fails after the erase has begun |
| Records with a key (`core/codeplug/codeplug_kv.c`) | `:244`, `:387` | The same call | As for the writer that called it |

`codeplug_serial()` (`core/codeplug/codeplug.c:659`) goes up when a write is over, so it cannot show one that is still
running. It stays as it is for its other users.

**The gate between write and carrier** (rule 3). Both sides pass one short gate that only guards a few values in memory:

1. The writer takes the gate, marks the write as begun with what it can touch, and lets the gate go. Then it writes. The
   flash work is outside the gate.
2. The radio core reads and compares the stored data first, outside the gate. Then it tries the gate, without waiting,
   and looks whether a write has begun since that comparison. If not, it marks its start and lets the gate go. Then it
   switches the transmitter on.
3. A writer that finds a marked start holds its first byte back until the carrier is on or has failed to start. That is
   one keying step, with a fixed limit.
4. If the radio core cannot have the gate at once, or a write has begun, this start is canceled. So a write that began
   first always counts, also when its message is late or never comes.
5. If the carrier does not come on (`key_tx()` returns false), the mark of the start is dropped, nothing was sent, and
   the press is used up.

The check belongs inside `key_tx()` (`core/radio/radio_sm.c:2676`), before `board.radio->tx()` and `tx_ptt()` (`:2702`,
`:2725`, `:2739`). `storage_lock()` waits today (`core/storage/storage_rtos.c:25`), so the radio core needs a way to try
it that returns at once. **No lock, or the data cannot be read: "cannot be checked yet".** A start is every time that
the carrier comes on after it was off, also for a repeated burst of data. The timeslots within one transmission are not
new starts.

**A reload that never comes.** The reload is held back on purpose during a transmission, in hotspot and bench mode,
while a zone is written, and while PTT is held (`core/radio/radio_sm.c:15363` to `:15372`). As long as one of these
holds it, the state stays *Written*. A refused key that is still held does not count as held PTT. When nothing holds it
back and it has still not come after a fixed time, the state becomes *Unfinished*. A write that makes no progress for
the time of a session (10 s today) and a margin becomes *Unfinished* too, also a zone write. The pull request sets both
times and says why.

**Failures and the way out of them:**

| What fails | State after it | PTT | The way out |
|---|---|---|---|
| The write, before anything was changed | As before the write | As before | None needed |
| The write, after a part was changed | Unfinished | Works on a channel that is complete and unchanged. Else `Codeplug error: restart` | Any of the four below |
| USB programming that was never closed | Unfinished. The reload runs, so that the screens show what is stored | The same | The same |
| The reload cannot read the codeplug | Unfinished | The same, and refused for everything that cannot be read | The same |
| The reload never comes | Unfinished, after the fixed time | The same | The same. A reload that comes late is a check that succeeds |
| The carrier does not come on | Not changed | Nothing was sent. A new press is needed | None needed |

The four ways out, each tested alone:

1. **A later check succeeds.** The stored data can be read again and is complete and unchanged: this start goes out. A
   reload that loads and checks the whole codeplug clears the state.
2. **A channel is selected, its stored data is read again and is found complete.** That frees this channel only. Its new
   values are shown first, with the full second of rule 3. A copy in memory is not enough. If it is not complete, the
   radio shows the channel and refuses PTT.
3. **The codeplug is loaded again,** and that write is finished and reloaded.
4. **A restart that reads it.** TFTP and the stored fast write finish their copy at the start (`tftp_codeplug_resume()`,
   `cps_fast_resume()`), and nothing may transmit before that. If that fails again, the state is Unfinished again. The
   direct ways over USB have no stored copy. After a restart the radio takes what is stored, which can be a mix of old
   and new, and shows it. The documentation tells the operator to load the codeplug again.

**The two texts.** `Codeplug changed: wait` (22 characters) in the states *Writing* and *Written*. `Codeplug error:
restart` (23 characters) in the state *Unfinished*. The narrowest color screen has room for 25. A computer gets the same
two reasons as its answer.

**Every source and its values** (rule 2). The write check is made on the values in the second column. The values in the
third belong to a session that does not depend on the write, and the rule of that session counts:

| Source | From the codeplug: the write check | Independent of the write |
|---|---|---|
| PTT on the radio or a microphone, Bluetooth, PTT on a calibration or bench screen, rigctl, host audio, the debug link | Everything that section 5.1 compares for the channel that will transmit, its permission, the own ID or callsign | A target or a timeslot set for now, but only on a channel that is proven unchanged |
| VOX, the 1750 Hz key, the channel's own burst, tones before the voice, a digital start that waits for a permit tone | The same, with the copy of the press or of the start. VOX does not start on a plan that is changed or not checked. A write that is proven unrelated does not switch VOX off | |
| In the VFO | What the VFO takes from the codeplug: a contact, a list, the own ID | The frequency and mode of the VFO itself |
| DMR data: messages, acknowledgments, position, registration, IP, APRS over DMR | Transmit frequency, mode, timeslot, color code, own ID, and the permission. While they cannot be checked, the item waits. When they or the permission have changed, it ends, also when the four tuning values are the same | The item's own destination |
| WIRES-X command | The channel's record, its DG-ID, the callsign | |
| SFR: the repeat, the idle beacon, the CW identification | The repeater's channel, its callsign. What is on the air goes to its end | The words of the user that is repeated |
| Roaming probe | The channel of the site that is tested | |
| APRS on FM, with a job that waits for a free channel | What the job has copied from the APRS settings: frequency, tone, path, own callsign with SSID, and the permission (`core/aprs/aprs_ax25.c:131`, `:274`, `:315`, `:703`, `:1360`, `core/radio/radio_sm.c:8677`). When one has changed, the job ends, and the service can make a new one | The position. **The voice channel is not one of its values,** so a change there does not stop it |
| Bench signals, each new burst | The channel's frequency and its permission (`core/radio/radio_sm.c:11029`). The reload is held back in bench mode, so the check is needed at every burst | A fixture that brings its own frequency |
| Emergency: the alarm and the open microphone (`core/radio/radio_sm.c:4672`, `:5860`, `:6021`) | The emergency settings and the channel that they name, with its permission. Being an emergency is no way past the check | |
| Trunking, control bursts (`core/radio/radio_sm.c:4988`, `:10096`) | The control channel and the system that allow this request, own ID | |
| Trunking, voice after a grant | The system and the permission that the request was made with | The channel of the grant. **Moving there is not a codeplug change** |
| Hotspot, with its identification (`core/radio/radio_sm.c:10675`, `:10809`, `:10929`) | Only a value that the host leaves to the codeplug, if there is one | Frequency, destination, timeslot and callsign from the host, with the band and inhibit checks as today |
| Voice and the SO-50 arm on a tracked satellite | The own callsign or ID, if one is sent | The session, with the data that it started with. A new write of satellite data does not change it |

*Pass squelch* is not in this table. It opens the receiver of its session and starts no carrier.

**The moments:**

| Moment | What happens |
|---|---|
| a. Before the first byte can change, or the write failed before that | The old values count, as now |
| b. The write has begun, and the radio core has not yet loaded and checked the codeplug. PTT is pressed | The write check. **Proven unchanged:** PTT works as always, also with a value set for now. **Changed, or not possible to check:** refused, and the press is used up. A scan or a watch goes on, because this check comes before anything ends. The screen may keep the old picture |
| c. A press or another start was accepted, and the carrier is not on yet. The write begins now, or it began before | The write check again, just before the carrier. It goes out with the values that it copied, or it is canceled and the press is used up. It never takes the new values |
| d. The carrier is on, also during the roger tone, the MDC burst or the tail after the voice | It goes to its end with the values that it started with. The reload comes after it. PTT pressed again in that time is a new press: row b, also where today `ptt_down()` returns early (`core/radio/radio_sm.c:10276` to `:10294`) |
| e. The reload has loaded and checked the codeplug | What the channel sends has changed: the new values are shown, then the full second, then a new press sends them (A47a). Nothing has changed for this channel: no new plan and no second. Only the own ID has changed: the same, and the next start sends the new ID |
| f. The channel is gone after the reload, or its record was changed by something other than its own save | Refused with `Channel changed` until a channel is selected (A47) |
| g. The write stopped halfway, or the reload failed or never came | The table of failures above |

### The cases of a codeplug write (T22a to T22w)

**1w brings all of them, with today's target.** "Refused" means: no carrier, `Codeplug changed: wait`, the press is used
up, and a scan or a watch goes on. In a line that is refused, the next valid action is this, unless the line says
something else: the reload is let go, the new values are drawn, the full second passes, and a new press sends them. The
picture and the full second are checked in 1e.

| | Written | PTT or another start | After the reload |
|---|---|---|---|
| T22a | The channel in use is replaced by a receive-only copy. The reload is held | Refused. The screen may show the old picture | A47: refused with `Channel changed`. When the channel is selected again: refused, because it is receive-only |
| T22b | The contact of the channel becomes another talkgroup, then another timeslot, then a private ID. The first entry of the channel's list changes. The same with a talkgroup set for now. The reload is held | Refused. Neither the old nor the new values are sent | A47a: the new values. What was set for now has ended |
| T22c | A contact, a list and another channel that this channel does not use. The reload is held | **Sends, as without the write**, also with a value set for now, and also in the first second after the write | No new plan, and no second to wait |
| T22d | A zone write that is still running, so the stored data cannot be read | Refused, also when the channel turns out to be unchanged | By what was written. Unchanged: a new press sends at once, with no full second. Else A47 or A47a |
| T22e | T22a to T22c while a scan searches, while it is held, on each side of dual watch, on a marked slot and on a chosen channel of Quick Watch, and in the VFO | The check is about the channel that will transmit. Another channel that was changed refuses nothing | The scan or the watch as in A47 and A47a |
| T22f | T22a and T22b begin after PTT was accepted and **before the carrier is on**: while PTT waits for the picture, for the permit tone in each digital mode, and while an FM start prepares its tones | Canceled just before the carrier. The press is used up, and nothing starts later. With the write of T22c instead: it goes out, with the plan of the press | With T22a: select the channel again, and receive-only still refuses. With T22b: the new plan, the full second, and a new press sends |
| T22g | T22a and T22b begin while a transmission is **on the air**. Runs: voice in each mode, FM tones before the voice with the carrier already on, the roger tone, the MDC burst, the tail with its subtone | It goes to its end with the values that it started with. The reload runs after it. A new press during the tail, before the reload: refused | With T22a and with T22b as in T22f |
| T22h | T22b, with a refused key that is held down | Nothing more is sent. **The held key does not hold the reload back** | Nothing until the key is released and pressed again |
| T22i | The write begins just before the last check, and just after the carrier is on | Before: canceled. After: T22g | As T22f and T22g |
| T22j | The write is refused, or fails before any byte was changed. A second run: the same while an earlier write still waits for its reload | The old values are sent, as without the write. Second run: the state of the earlier write stays | No reload is needed |
| T22k | The channel's own save, with the same values as on the screen. Then a save, and another write to the same record before the reload | The first sends. The second is refused | The first: the saved values are the channel's own. The second: A47 |
| T22l | The reload fails because the codeplug cannot be read. Another run: the reload works, and the channel is gone | Before the reload: refused. After a failed one: `Codeplug error: restart`. Channel gone: `Channel changed` | Failed: each of the four ways out. Selecting a channel that is only in memory does not free it. Gone: select a channel, and a new press sends it |
| T22m | T22a, T22b and T22c with **every other source of the table above** that uses the channel, one by one | T22a and T22b send nothing. T22c sends. VOX does not start with T22a and T22b, and works with T22c. A DMR message waits while it cannot be checked, and ends when its values or its permission have changed | The next one goes out with the new values, or is refused. DMR data needs no full second |
| T22n | A write begins **between the last check and the carrier**, with a hook at that point. Both orders | The write marks first: no carrier. The start marks first: the carrier comes on with the old values, and the first byte is written only after that | As T22f and T22g |
| T22o | The carrier fails to start, with a writer that waits for it | Nothing is sent, the press is used up, and the writer goes on. No mark of a start is left behind | A new press is checked again |
| T22p | USB programming has acknowledged the sector with T22a or T22b in it, and **the session is not closed yet** | Refused, with no message from the writer. With T22c: sends | After the close: as T22a to T22c |
| T22q | A write over several sectors **stops halfway**: TFTP, the stored fast write, the direct fast write, and USB programming that goes quiet. The receive-only copy of the channel is in a sector that was copied, and the next one fails. Second run: the channel is in no touched part. Third run: the channel is new and its contact is old | First and third: no carrier, `Codeplug error: restart`. Second: sends | Each way out alone. After a restart, TFTP and the stored write have finished their copy |
| T22r | A save fails after a part of it: the record is written, and the in-use bit or the tag fails | This channel: `Codeplug error: restart`. Another channel that is complete and unchanged: sends | Saving again, selecting it after a good read, or a restart |
| T22s | Bench mode is on, and the channel becomes receive-only, then gets another frequency. Then a new burst. Second run: an unrelated write | No carrier. The computer gets the reason. A burst that is on the air goes to its end. Second run: the burst goes out | After bench mode ends and the reload has run: the new values |
| T22t | An APRS job on FM waits for a free channel. The APRS frequency in the codeplug changes, then only the callsign or the path. Second run: only the voice channel changes, as in T22a and T22b | The waiting job ends, and nothing is sent on the old frequency. **Second run: the job goes out.** A burst that is on the air goes to its end | A new job uses the new values. After a second run, the voice channel is as in T22a and T22b |
| T22u | Test builds with emergency and with trunking. The emergency channel, the control channel or the permission changes before the alarm, the open microphone and a control burst. Second run: a grant moves the call to another channel, with no write, and with an unrelated write | Nothing starts. **Second run: the voice goes out on the granted channel** | The next request is made with the new values |
| T22v | The reload never comes. Runs: nothing holds it back. Hotspot, bench mode, a long transmission and a zone write hold it back | Nothing holds it: after the fixed time `Codeplug error: restart`. Held back: the state stays *Written*, and the time does not run. A zone write that makes no progress: *Unfinished* | A late reload clears it |
| T22w | Only the own ID changes, then only the callsign | A start that sends it is refused. One that does not send it goes out | No new plan and no full second. The next start sends the new ID |

**Independent sessions go on during T22a, T22b and T22q:** the hotspot with its identification, and voice and the arm
burst on a tracked satellite, each with its own checks. One test for each says so.

**The hooks** that only the host tests use: after a writer's check, just before its first byte, between two parts of one
write, before its answer, the reload held or made to fail, just before the carrier, and a carrier that fails. The host
tests cannot find a fault between two instructions of two tasks. The review reads the gate for that.

**What a wrong build fails:**

| Wrong build | Fails |
|---|---|
| PTT uses the old values until the reload | T22a, T22b |
| The write counts from its message, and not from its first byte | T22p, T22q, T22r |
| Every write stops PTT until the reload | T22c, the second run of T22t |
| The stored codeplug is checked at the press, and not again before the carrier | T22f, T22i |
| The check and the carrier have no order with the writer | T22n |
| A failed carrier leaves its mark behind, and the writer waits for ever | T22o |
| A canceled start takes the new values and goes out later | T22f |
| A write ends a transmission that is on the air | T22g |
| A refused key that is held holds the reload back | T22h |
| The check is only in the way of the PTT key | T22m |
| A mode is exempt as a whole | T22s, T22t, T22u |
| A failed write counts as "nothing changed" | T22q, T22r |
| Selecting a channel from memory clears the error | T22l, T22q |
| One finished write clears the mark of another | The second run of T22j |
| The error never goes away, or comes while the reload is held back on purpose | T22v |

**Who runs these tests again:**

| Pull request | Which | Why |
|---|---|---|
| 1a | T22a, T22b, T22e, T22k, T22l, T22w | A47 and A47a after the reload, and the new identity of the place |
| 1b | T22i to T22k, T22n, T22r | The saves become writers with an identity |
| 1c | The independent sessions, T22c and T22e with Satellite, dual watch and Quick Watch | The tracking session and its data |
| 1d | T22e to T22i, T22m, T22n | The right channel, the refused press on every screen, and the copied digital start |
| 1e | All, with the drawn plan and the full second. T22m with DMR data and the function of section 5.6 | It turns the switch on |

After stage 1, a stage that adds a new way to transmit or to write the codeplug adds a line to the table of sources or
of writers and runs T22m or T22q for it. That is [stage 2](stage-2.md) for its saves and [stage 5](stage-5.md) for a
reply.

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
| A47 | 1 | Any | The channel **in use** is edited **by something other than its own save**, or deleted, also by a codeplug that is loaded. Editing another channel, or adding or changing a contact that this channel does not use, is not this: no change | Refused until a channel is selected. A scan and Quick Watch end, and an editor closes. After its own save: no change of the channel in use, and the saved values are its own. **Until the reload:** the six rules of section 5.2. "Selected" means that its stored data was read again and is complete | `Channel changed`. Until the reload: `Codeplug changed: wait` |
| A47a | 1 | Any | The record of the channel in use is the same, but **what it sends is different** (section 5.1): its contact is now another talkgroup, another timeslot or a private ID, the first entry of its Talkgroup List has changed, or it may no longer transmit | Own of the same channel, by the new values, as one new plan with a new identity. What was set for now ends. A scan, Quick Watch and dual watch go on. An editor, a save and a key that started before do nothing. If the channel may no longer transmit: PTT is refused with the reason. **Until the reload:** the six rules of section 5.2, so a new press is refused | Until the reload: `Codeplug changed: wait`. Then rule 3 with its full second. Once the new values are shown, a new press sends them. The old work: `Channel changed` or `Not saved` |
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
| A codeplug write that is not taken over yet: from just before its first byte to the end of the reload | 1 | The stored data of the channel that will transmit is checked. Proven unchanged: as always. Changed, or not possible to check yet: refused with `Codeplug changed: wait`, and the press is used up. A scan or a watch goes on. The write stopped halfway, or the reload failed or never came: the same check, and the refusal is `Codeplug error: restart` |
| The channel in use was edited by something other than its own save, or deleted | 1 | After the reload, refused: `Channel changed`, until a channel is selected |
| The contact of the channel in use has become another talkgroup, timeslot or private ID (A47a) | 1 | Before the new values are on the screen and in the first second after: refused. Then a new press sends the new values. Never the old ones |
| A digital start waits for the permit tone, and the channel, the frequency or the stored codeplug changes | 1 | The plan of the press, or nothing. It is checked again just before keying. PTT released while it waits: nothing |
| VOX, a computer, Bluetooth, the 1750 Hz key | 1 | The same as the PTT key. VOX does not start at all when PTT would be refused |
| PTT released, transmission ending | 1 | The target stays locked until the end of the transmission. PTT again: the same transmission goes on, or a new one starts with all checks (appendix E) |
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
| T22 | The channel's record stays byte for byte the same. Its contact becomes another talkgroup, then another timeslot, then a private ID, then the channel may no longer transmit. Meanwhile: PTT, holding OK, an open editor, OK on a row or a slot with this channel, a held scan, dual watch with this channel on the other side. Second run: a contact, a name and a channel that this channel does not use | The old press sends nothing. Nothing is saved, and the editor closes. The row or slot: `Channel changed`. The scan and the watch go on. **Second run: no change at all**. From the first byte of the write to the end of the reload: [T22a to T22w](#the-cases-of-a-codeplug-write-t22a-to-t22w) | A transmission that is on the air, or the save, is complete with the old values. Then the new ones | PTT after the picture and the full second: the new values. Without permission: the reason |
| T23 | A channel with TS1 and CC1. TS2 is set by hand, and then a DMR message is sent. The same after a color code by hand, after Reply (stage 5), and after a contact with its own timeslot was picked. Then a message that waits, and the effective transmit frequency, the mode, the timeslot or the code changes | The message that waits is not sent, is shown as failed, and is not sent when the old values come back | It goes out in the timeslot and with the code in use, to its own destination. The voice target is as before | Send it again: with the new values. **The same values written again, and a change of only the receive frequency: no change.** In a build with Tier III: a grant ends nothing. After you leave the channel and come back: TS1. More cases below |

**A codeplug write, T22a to T22w,** has its own set of cases in [the codeplug
write](#the-cases-of-a-codeplug-write-t22a-to-t22w), with its hooks and its wrong builds. T22 here is about what happens
when the change has been taken over.

**DMR messages, more cases of T23.** The rows without a mark describe what #603 does at `aff8cdbc5`. That pull request
is still in review. If it changes, they follow it. **The rows marked 1c are the rule of section 5.6 that stage 1 adds:**
a message goes where PTT would go at the moment of sending, or is refused with the same reason. 1c tests them, and 1e
runs them again with a press of PTT in the same state. Both then use the same channel, or both are refused. "A message"
is a text, a call alert or a radio check. In each case the other channels have other effective transmit values, unless
the row says something else.

| Case | Result |
|---|---|
| One receiver, dual watch. A message is sent while the radio listens to the other side | The radio goes to the selected side first, and only then takes the message. It goes out there, with the timeslot and code in use on that side. The voice target and the selected side are as before |
| The message waits for a free channel, needs all its tries, or waits for its answer | The radio stays on the selected side the whole time: no step, no look at the other side or the priority channel. When the message is delivered or has failed, dual watch goes on |
| The same during a look at the other side while dual watch pauses, in a zone scan or a VFO scan that searches or has stopped, and in Quick Watch | The same. The channel is the selected side, the start channel or start frequency, the one where the scan has stopped, or the marked slot |
| Writing begins on one side, and the other side is selected before the message is sent | It goes out on the side that is selected when it is sent |
| The other side is selected while a message waits | The radio goes there. With other effective values the message ends, and is shown as failed. With the same values it stays, and is sent |
| **1c.** Quick Watch with a chosen channel after *Talk here*, once in a slot and once in no slot. A message is sent while the radio listens to the chosen channel, to the marked slot and to another slot. Again with an empty marked slot | It goes out on the chosen channel, with the timeslot and code in use there, and never on the marked slot |
| **1c.** The same, and the chosen channel was edited or deleted | Refused, with the reason that PTT gives. Nothing goes out on the marked slot |
| **1c.** The marker of Quick Watch is moved by hand, and then a message is sent | It goes out on the new slot |
| **1c.** The marker of Quick Watch is moved by hand while a message waits: to a slot with other effective values, to a slot with the same values, and to a slot for which PTT is refused | The radio follows to the new slot. With other effective values the message ends, and is shown as failed. With the same values it stays, and is sent there. Where PTT is refused, it fails with that reason. In each case nothing goes out on the old slot, and Quick Watch goes on |
| **1c.** The marked slot is empty or deleted, and there is no chosen channel. A message is sent while Quick Watch searches, and while it has stopped on another slot | Refused, with the reason that PTT gives. Nothing goes out on another slot or on the channel from before Quick Watch. Quick Watch goes on |
| **1c.** A zone scan has stopped on a call. A message is sent during the look at the priority channel | The radio tunes back to the channel where the scan has stopped, and the message goes out there. Never on the start channel or the priority channel |
| **1c.** The channel in use cannot be tuned when a message is sent: in a zone scan and a VFO scan that search or have stopped, in Quick Watch, and in dual watch | The message is refused as PTT is. It fails with `Channel not available`, is shown as failed, and nothing is sent on another channel. Nothing else changes: the receiver goes back to where it was, and the scan, dual watch or Quick Watch goes on with the same place, start channel, selected side and marker |
| **1c.** The tuning fails only when the radio already stays on the channel for the message, for example when it follows to the other side of dual watch or to the new slot | The message fails and is shown as failed. The scan or the watch goes on as after a message that was delivered |
| **1c.** The same, and the scan or the watch cannot go on either | It ends by the rule of section 5.2: a scan and Quick Watch go back to where they started, and dual watch ends on the selected side |
| The channel refuses data for ten seconds without a break | The scan or the watch goes on, and the first change to other effective values ends the message. A message that is sent after that keeps the radio on the channel again |
| A scan is started while a message waits | It begins when the message is delivered or has failed |
| **1c.** The radio listens to an analog channel, and then to a receive-only channel, when the menu is asked to send. The channel in use can send DMR data | The menu accepts the message, and it goes out on the channel in use |
| **1c.** The other way round: the radio listens to a DMR channel, and the channel in use is analog, and then receive-only | The menu refuses and shows the reason. Nothing is sent. When the channel in use becomes such a channel only after the menu has accepted the message, the message fails and is shown as failed |
| A message that has already been on the air, and the operator changes the effective values | It goes to its end. It is not tried again |
| Two receivers | The second receiver goes on listening. When it fails and the first one does both: as with one receiver |
| Position, registration, IP and APRS over DMR while dual watch, a scan or Quick Watch runs, and no message waits | They do not keep the radio there. The table in section 5.6 says what can get lost and what can go out on the other channel. That is open in #603, so this row follows its answer. While a message waits, they go out on its channel |
| The place changes before the data service takes the message from the outer ring, and after it | As the row of the inventory for the ring says |
| Only the receive frequency changes | The message stays. The waiting time of a registration can start again |
| A timeslot or a code by hand, a picked contact with its own timeslot, a save, and Back | It counts as a change only when the effective values are different afterwards |

T17 and T18, and T4 with the question of a private reply, are in [stage 5](stage-5.md). [Stage 2](stage-2.md) runs T2 to
T5 and T7 again with a talkgroup in the save, because holding OK saves a talkgroup only from then on. In stage 1, T7
uses the picker's own *Save*. *Changing the place*, *The editor of a channel setting*, *PTT together with a change of
place* and *Satellite and the VFO* belong to the same group and have their own sets here.

**To hold the save at the two points that matter**, the storage code gets two hooks that only the host tests use: one
after the check, and one before the write. A change is let in at each of them. The codeplug write has more hooks, in
[its section](#the-cases-of-a-codeplug-write-t22a-to-t22w).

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
| 1, owners | Every row of appendix A that starts with 1, and leaving channel A and coming back. Dual watch started on A with TG 91 picked: A keeps it, and B has its own. APRS sends while TG 91 is picked: it stays. A change to a zone that has the same channel first: no change. The hotspot starts and ends with TG 93 picked on the other side of dual watch: own on both sides. A DMR data message, new and waiting, at each change (T23). A contact that changes, and PTT before the reload (T22, T22a to T22w). WIRES-X |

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
| A codeplug is loaded | `reload()`, `core/radio/radio_sm.c:11857` to `:11937`. It runs after **every** write, also after the radio's own save, and it can wait for minutes. The conditions are at `:15363` to `:15372`. One of them is that no PTT is held, and `ptt_down()` (`:10258`) notes the key before the checks that can refuse it. So today a refused key that is held holds the reload back |
| The stored codeplug has been written | `codeplug_serial()` goes up under the storage lock with each write. The radio core has the number of its last reload in `sm->codeplug_serial`. The same number means that nothing was written |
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
  Do not choose. The rows of T23 that are marked 1c are known differences and are decided: 1c changes the code to the
  rule of section 5.6.
- DMR data that the radio sends by itself (1a): that it can go out on a channel that is only listened to is open in
  #603. Today's firmware does it too. Stage 1 neither changes nor solves it.
- *Talk here* (1e): Dave left it out of Last heard for 0.16 on 2026-12-24. In Quick Watch it is there today
  (`core/ui/ui_quickwatch.c:1540`), and A46b and the chosen channel depend on it. If the entry is missing in the menu of
  Quick Watch when 1e starts, 1e brings it.
- The check before the carrier (1w): the pull request names the exact point where a start and a write are put in order,
  and shows that every path to the transmitter passes it. A zone write has several steps, so its start counts. The radio
  core never waits for the storage lock there. If it cannot have the lock at once, the answer is "cannot be checked
  yet".
- DMR data (1a, 1w, 1e): with #603, the time for the answer to a request that was already sent goes on after a change of
  the effective values, and only its repeats are dropped. The statement about two receivers is only about dual watch. A
  scan or Quick Watch can tune the first receiver elsewhere on such a radio too, except while a message waits.
- DMR data (1e): a finished reload alone never allows the same item to go. The permission is needed after the reload
  too, and an item that has lost it ends, also when the four tuning values are the same. The outer ring keeps its own
  rule from the inventory, because #603 does not empty it.
- Two tests that look alike are different (1b, 1c, 1e): work from an old session or place against work from the same one
  (T1 to T21), and a codeplug write to something unrelated (T22c, T22m).
- VOX (1w, 1d): it is held off only by a plan that is changed or not checked. After a write that is proven unrelated it
  works, with its usual checks.
- A step (next talkgroup, next channel) and a target (this talkgroup, this channel) are different kinds of waiting work
  (1b). Two steps in the queue are two steps from the place that they were pressed on. A target is the same however
  often it is asked for.
- The parts of T21 to T23: T21 is in 1c, its check for tone and carrier on the old path in 1d, and all of it again in
  1e. T22 is in 1a for the radio core, in 1b for the storage, and in 1e with the drawn plan and the full second. T22a to
  T22w are in 1w, and again as its section says. T23 is in 1a for the data service as it is, in 1c with the rows marked
  1c, and all of it again in 1e with the function of section 5.6.
