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

1. **Analog channels only, by a whitelist.** CHIRP may change a plain FM channel and nothing else, and a channel is
   plain FM only when every fact that proves it is verified in the bytes: the settings area is complete and canonical
   (valid, version 1, a 16-byte header, no continuation, unique keys, every byte after the data erased), no tag key
   names the channel and no channel tag or system record names it as a fallback, the layout passes the Codeplug Editor's evidence rule, and the
   record itself is in use, mode FM, readable, named in printable ASCII, inside the radio's transmit bands and outside
   the air band and broadcast FM, with tone words the spec defines and a power byte of 0-10. Anything not proven is
   locked. An erased settings area is unknown (a `qdmr`-region read omits the sector and the file cannot say so, so no
   flag is believed), and so is one with bytes after its data (the header is outside the CRC). An occupied channel the
   driver cannot decode stays visible as a locked placeholder. A locked channel is shown as an immutable `DMR`
   channel, never changed, never deleted and never removed from a zone. When the settings area or the layout is not
   proven, the whole image is read only. The rules and the tests that prove them are in the plan, sections 5 and 9.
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
| Let CHIRP edit DMR and fix tags | A tag-following writer is a fourth implementation of channel-modes.md, and Dave's rule forbids it |
| Detection on from the start | The probe's effect on a radio of the other family is untested |
| A native protocol for CHIRP | A firmware change for one client |

## Consequences

- No firmware change and no flash cost.
- A CHIRP user sees digital channels and cannot change them. The Codeplug Editor stays the tool for those.
- The driver ships as one file (CHIRP's Load Module, developer mode). Support goes to Crucible's issues.

## Phases

| Phase | What |
|---|---|
| 1 | Read only on image files: classification, `get_memory`, zones as banks. **This record's first step** |
| 2 | Edits on files, whitelist, zones |
| 3 | The CPS link against `cpsSim` |
| 4 | Every radio's power levels and bands |
| 5 | Bench by Dave, no RF |
| 5b | Detection, after the bench check |
| 6 | Docs and release |

See the plan, section 12.
