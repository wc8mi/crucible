#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The runs of decisionModelTest and decisionRecordTest over core/storage/decision_record.c.

  decisionRecordRuns.py            for each pull request: the plans up to a cut limit, then every broken rule
  decisionRecordRuns.py --full     every plan as deep as it is declared (make decision-record-full)

A broken rule is one change in a copy of the source. Its run must end in a fault: a rule nothing notices is a rule the
tests do not check. Each old text must be in the source exactly once, so a change of the code cannot disarm a run."""
import argparse
import os
import pathlib
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
NAND = ROOT / "drivers/flash/nand_sectors/nand_sectors.c"
SRC = ROOT / "core/storage/decision_record.c"
TIMEOUT = 3600

# Plan numbers of decisionModelTest.c, with the cut limit of the short runs (0: no limit)
PLANS = {0: 0, 1: 0, 2: 2, 3: 2, 4: 1, 5: 1, 6: 2, 7: 0, 8: 0, 9: 0, 10: 2, 11: 2, 12: 1, 13: 1, 14: 2, 15: 0}

SETTLE = "firm(a + AT_STEP, s->step)"
CANT = "\t\tif (!s[u].readable || raised(&s[u])) {\n\t\t\treturn;\n\t\t}"
ZERO = "!put(a, zeros, BODY_LEN) ||\n\t\t   !put(a + AT_NOTE, zeros, NOTE_LEN)"
# name, plan of the model or None for decisionRecordTest, [(old text, new text)]
RECORD = [
    ("nothing settled", 0, [("if (s[u].valid && !s[u].sealed) {", "if (false) {")]),
    ("settled on the step that was read", 8, [(SETTLE, "(s->step == 0 || step(a + AT_STEP, s->step))")]),
    ("settled one step above", 0, [(SETTLE, "((s->step == 0 || step(a + AT_STEP, s->step)) && "
                                            "step(a + AT_STEP, s->step + ((s->step & 1u) ? 2u : 1u)))")]),
    ("the step that was read not written again", 0, [(SETTLE, "step(a + AT_STEP, s->step + 2u)")]),
    ("seal before the step", 0, [("step(a + AT_STEP, 1) && put(a + AT_SEAL, zeros, SEAL_LEN)",
                                  "put(a + AT_SEAL, zeros, SEAL_LEN) && step(a + AT_STEP, 1)")]),
    ("step before the body", 0, [("put(a, b, BODY_LEN) && step(a + AT_STEP, 1)",
                                  "step(a + AT_STEP, 1) && put(a, b, BODY_LEN)")]),
    ("erased without zeros first", 0, [(ZERO, "false")]),
    ("a note next to half an entry", 3, [("(raised(&s) ? put(a, zeros, BODY_LEN) : wipe(d, u, false))",
                                          "(raised(&s) ? put(a, zeros, BODY_LEN) : true)")]),
    ("half an entry next to a raised note", 2, [("(raised(&s) ? put(a, zeros, BODY_LEN) : wipe(d, u, false))",
                                                 "(raised(&s) || wipe(d, u, false))")]),
    ("note raised one step above", 2, [("h + 3u <= NOTE_TOP ? firm(word, h) && step(word, h + 3u)",
                                        "h + 1u <= NOTE_TOP ? step(word, h + 1u)")]),
    ("raised note left on the step that was read", 10, [("h == NOTE_TOP ? step(word, h) : firm(word, h)", "step(word, h)")]),
    ("canceled note not certain before the erase", 2, [("!firm(a + AT_NSTEP, s.nstep)", "false")]),
    ("no note in a recovery", 2, [("raise_note(d, o) && wipe(d, d->target, true)", "wipe(d, d->target, true)")]),
    ("note after the erase", 2, [("raise_note(d, o) && wipe(d, d->target, true)",
                                  "wipe(d, d->target, true) && raise_note(d, o)")]),
    ("number used again", 0, [("d->number + 1u", "d->number")]),
    ("newer format overwritten", 7, [("d->failed || d->state == DECISION_NEWER", "d->failed"),
                                     ("any && !s[0].newer && !s[1].newer", "any")]),
    ("one unreadable unit passed over", 2, [(CANT, "\t\tif ((!s[0].readable && !s[1].readable) || raised(&s[u])) {\n"
                                                   "\t\t\treturn;\n\t\t}\n\t\tif (!s[u].readable) {\n\t\t\tcontinue;\n\t\t}")]),
    ("an unreadable unit taken as never decided", 2,
     [(CANT, "\t\tif (!s[u].readable || raised(&s[u])) {\n\t\t\td->state = raised(&s[u]) ? d->state : DECISION_NONE;\n"
             "\t\t\treturn;\n\t\t}")]),
    ("a step that could not be settled believed", None, [("s[u].readable = false;", ";")]),
    ("a half-raised note left when a sync begins", None,
     [("(!l->note || l->nstep > NOTE_MOVE || firm(unit_addr(d, d->live) + AT_NSTEP, l->nstep)) &&", "")]),
    ("an entry whose steps are used up kept", None, [("(!s.valid || s.sealed || put(a, zeros, BODY_LEN))", "true")]),
    ("the note never moves", None, [("if (ok && s[o].nstep > NOTE_MOVE) {", "if (false) {")]),
    ("the last note steps used up", None, [("h == NOTE_TOP ? step(word, h) : firm(word, h)", "firm(word, h) && h < NOTE_TOP")]),
    ("settled beside a newer format", None, [("u < 2 && !s[0].newer && !s[1].newer; u++", "u < 2; u++")]),
    ("one of two equal numbers picked", None, [("if (live >= 0 && s[u].number == s[live].number) {", "if (false) {")]),
    ("write without a prepare", None, [("if (!d->ready || d->failed) {", "if (d->failed) {")]),
]
# Rules of the program that uses the record: name, plan. Their numbers are decisionModelTest.c's, from 1
PROGRAM = [("bank filled before the unit is freed", 2), ("the same bank again", 0), ("journal kept", 0),
           ("list written before it is marked", 4), ("list called valid too early", 4), ("list not marked at all", 4),
           ("list of older firmware's work kept", 5), ("and marked too late", 5), ("done told too early", 0),
           ("the same codeplug written again", 0)]


def build(out, test, src):
    cc = os.environ.get("CC", "cc").split()
    subprocess.run([*cc, "-std=gnu99", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", f"-I{ROOT}/core",
                    f"-I{ROOT}/hal", f"-I{ROOT}/drivers", f"-I{HERE}", "-o", str(out), *map(str, test), str(src), str(NAND)], check=True)
    return str(out)


def broken_copy(folder, n, changes):
    text = SRC.read_text(encoding="utf-8")
    for old, new in changes:
        if text.count(old) != 1:
            raise SystemExit(f"{SRC.name}: the text a broken rule changes is there {text.count(old)} times: {old!r}")
        text = text.replace(old, new)
    path = folder / f"broken{n}.c"
    path.write_text(text, encoding="utf-8")
    return path


def run(job):
    name, cmd, expect = job
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=TIMEOUT)
    # 1 is a fault the test found. Anything else (a crash, a wrong argument) is never the expected end
    return name, p.stdout.strip().splitlines()[-1:] or [p.stderr.strip()[-200:]], p.returncode == expect


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--full", action="store_true", help="every plan to its declared depth")
    ap.add_argument("--jobs", type=int, default=4)
    args = ap.parse_args()
    good = True
    with tempfile.TemporaryDirectory(prefix="decision-") as tmp, ThreadPoolExecutor(args.jobs) as pool:
        tmp = pathlib.Path(tmp)
        model, record = [HERE / "decisionModelTest.c"], [HERE / "decisionRecordTest.c"]
        exe = build(tmp / "model", model, SRC)
        full = build(tmp / "record", record, SRC)
        jobs = [("", [full, "full", "20000"], 0)] if args.full else []
        jobs += [("", [exe, str(p), "0", "-1" if args.full else str(c), "0"], 0) for p, c in PLANS.items()]
        broken = list(pool.map(lambda t: (f"broken: {t[1][0]}", t[1][1], build(
            tmp / f"m{t[0]}", record if t[1][1] is None else model, broken_copy(tmp, t[0], t[1][2]))), enumerate(RECORD)))
        for name, plan, prog in broken:
            jobs.append((name, [prog, "first"] if plan is None else [prog, str(plan), "0", "-1", "1"], 1))
        for i, (name, plan) in enumerate(PROGRAM):
            jobs.append((f"broken: {name}", [exe, str(plan), str(i + 1), "-1", "1"], 1))
        for name, last, ok in pool.map(run, jobs):
            print(f"{'ok' if ok else 'FAIL'}  {name + ': ' if name else ''}{last[0]}", flush=True)
            good = good and ok
    print("decisionRecordRuns: all runs ended as expected" if good else "decisionRecordRuns: FAILED")
    return 0 if good else 1


if __name__ == "__main__":
    sys.exit(main())
