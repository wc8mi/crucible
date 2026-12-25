<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 David Behnke -->

# 017. A CHIRP driver: analog channels only, written from our specs

| | |
|---|---|
| Status | Proposed |
| Date | 2026-12-23 |
| Supersedes | The closed ADR 010 proposal (PR #104, branch `chirp/adr-010`). Its number now belongs to the DMR talkgroup record |
| Decides | How CHIRP reads and, later, writes a Crucible radio: what it may change, how it learns which radio is on the port, how the driver is licensed and shipped |
| Plan | [chirp-plan.md](../chirp-plan.md), the survey, tests and phases |

## Context

CHIRP is the programming tool many operators already have. PR #104 and #105 proposed and built a driver for Crucible
radios. Both closed on 2026-11-30 in favor of the web Codeplug Editor. Dave asked for CHIRP again on 2026-12-23
(item 170) with a stricter rule: CHIRP never changes a digital channel.

CHIRP now ships its own driver for the DM-32UV on the original firmware (`baofeng_dm32uv.py`). It cannot talk to a
radio that runs Crucible: other protocol, other codeplug layout.

## Decision

1. **CHIRP never sees a digital channel.** The driver does not hand CHIRP the codeplug. The importer (`--make-img`)
   writes a **synthetic image**: one row for each analog FM channel the whitelist proves and one for each truly empty
   slot, and nothing else. A digital channel, a channel the driver cannot read, the settings area, zones, contacts and
   every other byte of the codeplug are not in the file. CHIRP edits the rows as it edits any radio's channels. A
   **merge step** of ours (`--merge`) then writes the edits back into the full codeplug, into the rows' own slots
   only, and checks every other byte before it saves.
   - **The whitelist** decides which channels are analog. A channel is analog only when every fact that proves it is
     verified in the bytes: the settings area is complete and canonical (valid, version 1, a 16-byte header, no
     continuation, unique keys, every byte after the data erased), no tag key names the channel and no channel tag or
     system record names it as a fallback, the layout passes the Codeplug Editor's evidence rule, and the record is in
     use, mode FM, readable, named in printable ASCII, inside the radio's transmit bands and outside the air band and
     broadcast FM, with tone words the spec defines, tones CHIRP can show and a power byte of 0-10. Anything not
     proven is left out, never shown as a locked row.
   - **A truly empty slot** has no record the radio reads (in-use bit clear, or an erased record), no tag key, no
     fallback reference from a tag or a system, and no zone that lists it. A new channel goes only into such a slot.
   - **An image the driver cannot prove** gives no rows: when the settings area or the layout is not proven, the
     importer refuses and writes no file. An erased settings area is unknown (a `qdmr`-region read omits the sector),
     so it refuses too.
   - **The mapping.** CHIRP numbers the rows 1 to N. Each row's radio slot is in the synthetic image, and the row's
     Comment shows it (`Slot 12`). The driver never takes a slot from the Comment, so an edited Comment cannot move a
     channel.
   - **The merge** refuses, and writes nothing, when the full codeplug is not the one the synthetic image was made
     from (SHA-256 of every byte), when the synthetic image's slots are not exactly the slots that codeplug offers,
     when an edited record fails the whitelist, or when any bit outside the changed slots' records and in-use bits
     differs. It writes a new file only and never replaces the input.

   This supersedes the guard approach of PR #597's first rounds, which showed digital channels as locked rows and
   guarded CHIRP's inherited copy, export and serializer paths one by one (a power level that refused conversion, a
   memory that refused renumbering and kept its fields out of `__dict__`, a wrapper on `mem_to_text`). Each review
   found another CHIRP path out of a locked row. With no digital data in the image, no CHIRP path can reach a digital
   channel, and the rows are ordinary memories: CHIRP's Export, Copy, Paste and Import work on them as on any radio.
2. **Revive our own driver** (`chirp/driver`, PR #105), not CHIRP's DM-32UV driver. It is written from Crucible's specs and
   copies no CHIRP code. The old branch stays as it is, never force-pushed; the work continues on new branches.
3. **Transport: the host link as it is, no firmware change.** CPS reads and changed-sector writes, `C 5` to reload,
   no reboot (ADR 010 of the old record, kept in the plan, section 10). Phase 1 has no transport at all.
4. **One `Crucible` entry in CHIRP is the target.** Detection of the radio on the port is **not written yet**: it is
   designed in the plan (section 14) and is built last, off, and stays off until Dave benches the probe on one radio of
   each family (a Mini5 and a DM-32UV-style radio). Per-radio entries ship first and open image files only. Detection
   will refuse when the answer is ambiguous (both protocols answer) and never guess or prefer the first answer. CHIRP's own `Baofeng UV-5R Mini` entry keeps
   working unchanged. Every write re-checks the radio's identity first.
5. **The radio table is generated** from crucible.toml and the board registry, with a check in `tools/ci.sh`.
6. **License.** GPL-3.0-or-later, `Copyright (c) 2026 David Behnke`. CHIRP is imported at run time. [CREDITS.md](../../../CREDITS.md)
   names it.

## Alternatives

| Option | Why not |
|---|---|
| Start from CHIRP's DM-32UV driver | Its layout comes from the vendor CPS and firmware, and it edits digital channels |
| Show digital channels as locked rows and guard every CHIRP path out of them | CHIRP's copy, export and serializer surface is large and inherited; PR #597 rounds 3-8 closed paths one at a time and each review found another |
| Let CHIRP edit DMR and fix tags | A tag-following writer is a fourth implementation of channel-modes.md, and Dave's rule forbids it |
| Detection on from the start | The probe's effect on a radio of the other family is untested |
| A native protocol for CHIRP | A firmware change for one client |

## Consequences

- No firmware change and no flash cost.
- A CHIRP user sees the analog channels and the free slots only. Digital channels are absent in CHIRP and stay in the
  Codeplug Editor, which shows every channel. CHIRP's row numbers are not the radio's channel numbers; the Comment
  names each row's slot.
- Two steps for the user: `--make-img` before CHIRP and `--merge` after. The merge is the only writer of a codeplug,
  and it checks the result byte by byte.
- The driver ships as one file (CHIRP's Load Module, developer mode). Support goes to Crucible's issues.

## Phases

| Phase | What |
|---|---|
| 1 | Analog edits on image files: the whitelist, the synthetic image, CHIRP's edits, the merge. **This record's first step** |
| 2 | Zones over the synthetic rows (CHIRP banks), with the merge checking zone bytes too. Planned, not built: `--make-img` prints each zone's analog members, left-out channels (every member that is not a row: digital, air band, broadcast FM, tagged, unreadable and so on) and free places out of 80, for example `Local: 10 analog, 62 digital, 8 free`; the merge refuses to delete a zone with left-out channels and writes nothing |
| 3 | The CPS link against `cpsSim` |
| 4 | Every radio's power levels and bands |
| 5 | Bench by Dave, no RF |
| 5b | Detection, after the bench check |
| 6 | Docs and release |

See the plan, section 12.
