#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""The runs of core/storage/decision_record.c (docs/spec/decision-record.md 7), started by the Makefile here.

  decisionRecordRuns.py            random lives in the model, every place for one fault from a full list, and every rule
                                   of the record broken once
  decisionRecordRuns.py --lives    the random lives only (the sanitized run: the same code, fewer lives)
  decisionRecordRuns.py --full     many more lives, and every place for one and for two faults (about two hours of
                                   processor time)

A broken rule is a copy of decision_record.c with one text replaced. It names the test that has to fail and what that
test has to say, so a copy that fails for another reason is an error here. CC and CFLAGS come from the Makefile.
"""
import argparse
import concurrent.futures
import os
import pathlib
import re
import shlex
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent.parent
SOURCE = ROOT / "core/storage/decision_record.c"
LIVES = 1500    # for a broken rule

# (name, [(old, new), ...], test, what it says). test: a test of decisionRecordTest and the flash, or the first words for
# decisionModelTest: "lives nor", "lives nand" for random lives, "faults nand" for one fault from a full list. No edits:
# the record as it is, on a NAND layer that says settled and is not
RULES = [
    ("the NAND layer does not fix what a cut left", [], "full_list, NAND", "the result changes at a later start"),
    ("the NAND layer does not fix what a cut left, in the model", [], "faults nand", "a result that is not allowed"),
    ("settled() is not asked",
     [("board.flash->replace == NULL || (board.flash->settled != NULL && board.flash->settled())", "true")],
     "not_settled, NAND", "answers on flash that may still change"),
    ("settled() is not asked again before a sync",
     [("bool ok = !lost(d) && make_room(d);", "bool ok = make_room(d);")],
     "not_settled, NAND", "changes the flash where it must refuse"),
    ("settled() is not asked after the record's own writes",
     [("memcmp(b, p, n) == 0 && dependable();", "memcmp(b, p, n) == 0;")],
     "settled_ends, NAND", "goes on after settled() turned false"),
    ("settled() is not asked after an erase", [("!board.flash->erase(a) || !dependable()", "!board.flash->erase(a)")],
     "settled_ends, NAND", "goes on after settled() turned false"),
    ("settled() is not asked after a replace", [("board.flash->replace(unit_addr(d, k), b) && dependable();", "board.flash->replace(unit_addr(d, k), b);")],
     "settled_ends, NAND", "goes on after settled() turned false"),
    ("settled() is not asked before the answer is written", [("	if (lost(d)) {			// while", "	if (0) {			// while")],
     "failed_writes, NAND", "writes on flash that may still change"),
    ("an answer that may have landed is reported as not written",
     [("	d->state = DECISION_UNKNOWN;\n	d->failed = true;\n	return true;", "	d->state = DECISION_UNKNOWN;\n	d->ready = false;\n	d->failed = true;\n	return true;")],
     "failed_writes, NAND", "does not say that the answer may have landed"),
    ("a later prepare forgets that the answer may have landed",
     [("	if (d->failed || d->state == DECISION_NEWER) {", "	bool was = d->failed;\n	d->ready = false;\n	if (was || d->state == DECISION_NEWER) {")],
     "failed_writes, NOR", "a refused call changes what the write said"),
    ("the last answer stays when settled() turns false", [("	d->state = DECISION_UNKNOWN;\n	d->failed = true;\n	return true;", "	d->failed = true;\n	return true;")],
     "settled_ends, NAND", "answers after settled() turned false"),
    ("a missing settled() is taken as true", [("(board.flash->settled != NULL && board.flash->settled())",
                                              "board.flash->settled == NULL || board.flash->settled()")],
     "not_settled, NAND", "answers on flash that may still change"),
    ("a replaced list is not read back", [("i = 0; ok && i < STORAGE_SECTOR;", "i = 0; false && i < STORAGE_SECTOR;")],
     "replace_lies, NAND", "goes on after a replace that did nothing"),
    ("a sync goes on when the sector that answers can't be read", [("DECISION_MADE ? s[d->live].ok : wipe", "DECISION_MADE ? true : wipe")],
     "read_errors, NOR", "goes on where it must refuse"),
    ("the last number is written", [("	if (d->number >= UINT32_MAX - 1u) {", "	if (0) {")], "last_number, NOR", "goes on where it must refuse"),
    ("the kept sector's own entry is trusted, not raised again",
     [("	bool empty = !s->counts && !s->unsure;\n", "	bool empty = !s->counts && !s->unsure;\n	if (cannot_tell(s)) return true;\n")],
     "half_wiped, NOR", "an answer that is not allowed"),
    ("a recovery wipes without a \"cannot tell\" on the other sector",
     [("raise_unit(d, k, &s[k], &s[x]) && wipe(d, x)", "wipe(d, x)")], "repeated_cuts, NOR", "the result changes at a later start"),
    ("no zeros before an erase on NOR", [("!whole && i < SLOTS", "false")], "lives nor", "a result that is not allowed"),
    ("the zeros are not checked", [("		if (!put(a + i * SLOT_LEN, zeros, BODY_LEN)) {\n			return false;\n		}\n",
                                  "		(void)put(a + i * SLOT_LEN, zeros, BODY_LEN);\n")], "unreadable_sector, NOR", "erases a sector that refused its zeros"),
    ("the start settles nothing", [("			if (!settle(a, h)) {", "			if (0 && !settle(a, h)) {")], "one_cut, NOR", "the result changes at a later start"),
    ("no second step above the settled one", [(" && (h == STEPS || step(a, h + 2u))", "")], "one_cut, NOR", "the result changes at a later start"),
    ("\"cannot tell\" does not beat the other sector", [(" || cannot_tell(&s[u]) ||", " ||")], "one_cut, NOR", "an answer that is not allowed"),
    ("a newer format is looked for after the steps", [("		if (valid && b[4] > FORMAT) {", "		if (valid && b[4] > FORMAT && !bad && board.flash->read(a + AT_STEP, steps, STEPS)) {")], "newer_format, NOR", "a newer format is hidden by a read error"),
    ("a failure does not stop the calls after it",
     [("	if (d->failed || d->state == DECISION_NEWER) {", "	if (d->state == DECISION_NEWER) {"),
      ("	if (!d->ready || d->failed) {", "	if (!d->ready) {")], "read_errors, NOR", "goes on where it must refuse"),
    ("a sector is wiped before \"cannot tell\" is on the other one",
     [("raise_unit(d, k, &s[k], &s[x]) && wipe(d, x) && append_cannot_tell(d, x, 0);\n	return d->settled[x] && wipe(d, k);",
       "raise_unit(d, k, &s[k], &s[x]) && wipe(d, x) && wipe(d, k) && append_cannot_tell(d, x, 0);\n	return d->settled[x];")],
     "one_cut, NOR", "the result changes at a later start"),
    ("a NOR sector that can't be read is erased anyway",
     [("(!s.ok && !whole)", "false"), ("(!s[x].ok && board.flash->replace == NULL)", "false")], "unreadable_sector, NOR", "changes the flash where it must refuse"),
    ("an entry that can't be settled is passed over", [("s[u].unsure || ", ""), ("&& !s->unsure && s->body", "&& s->body")], "strange_content, NOR", "an entry that nobody writes is used or passed over"),
    ("only the first entry gets zeros on NOR", [("!whole && i < SLOTS", "!whole && i < 1u")], "ended_entry, NOR", "a cut erase brings an ended entry back"),
    ("a sector is kept that the start could not settle", [("	if (!d->settled[k] || !s[k].ok", "	if (!s[k].ok")], "unsettled_sector, NOR", "goes on where it must refuse"),
    ("the erase is not checked", [("	return s.ok && s.next == 0;", "	return true;")], "lives nand", "a result that is not allowed"),
    ("a full list on NOR is always taken as certain", [("		return cannot_tell(s) && other->ok && !cannot_tell(other);", "		return true;")], "full_list, NOR", "goes on where it must refuse"),
    ("a full list on NOR is certain whatever the other sector holds",
     [("		return cannot_tell(s) && other->ok && !cannot_tell(other);", "		return cannot_tell(s);")], "both_lists_full, NOR", "goes on with both lists full"),
    ("a sector that can't be read counts as empty", [("if (!s[u].ok || s", "if (s")], "unreadable_sector, NOR", "a sector that can't be read is passed over"),
    ("an entry that nobody writes is used", [("valid && (b[4] != FORMAT || b[6] > KIND_CANNOT_TELL || b[7] != 0)", "false")], "strange_content, NOR", "an entry that nobody writes is used or passed over"),
    ("the last number is used", [(" || (s[u].counts && n == UINT32_MAX)", "")], "last_number, NOR", "the last number answers"),
    ("the place is not checked", [("board.flash == NULL || board.flash->erase_size != STORAGE_SECTOR", "board.flash == NULL"),
                                 ("base % STORAGE_SECTOR != 0 ||\n	    board.flash->size < 2u * STORAGE_SECTOR || base > board.flash->size - 2u * STORAGE_SECTOR", "false")], "bad_place, NOR", "reads outside its sectors"),
    ("two equal numbers: the first sector answers", [("			if (live >= 0 && n == get32(&s[live].body[8])) {\n				return;\n			}\n", "")], "strange_content, NOR", "one of two equal numbers is picked"),
]


def build(out, program, source=SOURCE, extra=()):
    """One program, with the flags of the Makefile, so that SANITIZE=1 reaches it"""
    command = shlex.split(os.environ.get("CC", "cc")) + shlex.split(os.environ.get("CFLAGS", "-std=gnu99")) + [
        "-O2", "-U_FORTIFY_SOURCE", f"-I{ROOT}/core", f"-I{ROOT}/hal", f"-I{ROOT}/drivers", f"-I{ROOT}/boards"]
    binary = out / (pathlib.Path(source).stem + "-" + program)
    subprocess.run(command + ["-o", str(binary), str(HERE / f"{program}.c"), str(source), *extra], check=True)
    return binary


def run(command):
    done = subprocess.run([str(c) for c in command], capture_output=True, text=True, check=False)
    return done.returncode, done.stdout + done.stderr


def broken(out, number, rule):
    """Break one rule and run the test that has to see it. Returns (what went wrong or None, a line to print)"""
    name, edits, test, text = rule
    source = SOURCE.read_text()
    for old, new in edits:
        if source.count(old) != 1:
            return f"rule {number} ({name}): its text is not in decision_record.c exactly once", ""
        source = source.replace(old, new)
    copy = out / f"rule{number}.c"
    copy.write_text(source)
    # A broken copy may leave a function or a variable unused
    flags = [] if edits else ["-DLAYER_STAYS_OPEN"]
    flags += ["-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-Wno-unused-parameter"]
    if test.startswith(("lives ", "faults ")):
        rest = [LIVES, 1] if test.startswith("lives ") else [1, 2, "answer", 0, 1]
        code, said = run([build(out, "decisionModelTest", copy, flags), *test.split(), *rest])
        want = f"FAULT {text}"
    else:
        code, said = run([build(out, "decisionRecordTest", copy, flags), test.split(",")[0]])
        want = f"FAIL {test}: {text}"
    if code != 1 or want not in said.splitlines():
        return f"rule {number} ({name}): not found by {test} as \"{text}\"\n{said[-1500:]}", ""
    return None, f"  broken: {name}. Found by {test}"


def model(binary, *args):
    code, said = run([binary, *args])
    return (None if code == 0 else said[-3000:]), "  " + said.strip().splitlines()[-1]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--lives", action="store_true")
    ap.add_argument("--full", action="store_true")
    ap.add_argument("--jobs", type=int, default=int(os.environ.get("DECISION_JOBS", "4")))
    args = ap.parse_args()
    lives, seeds = (1000, 1) if args.lives else (20000, 8) if args.full else (5000, 1)

    with tempfile.TemporaryDirectory() as d, concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        out = pathlib.Path(d)
        binary = build(out, "decisionModelTest")
        jobs = [pool.submit(model, binary, "lives", kind, lives, seed)
                for kind in ("nor", "nand") for seed in range(1, seeds + 1)]
        jobs += [pool.submit(model, binary, "faults", kind, 1, 2, fill, 0, 1)
                 for kind in ("nor", "nand") for fill in ("answer", "unknown")]
        if not args.lives:
            jobs += [pool.submit(broken, out, n, rule) for n, rule in enumerate(RULES)]
        if args.full:
            for fill in ("blank", "foreign", "zeros", "answer", "unknown"):
                for kind, parts in (("nor", 60), ("nand", 1)):
                    if fill not in ("answer", "unknown"):
                        jobs.append(pool.submit(model, binary, "faults", kind, 1, 2, fill, 0, 1))
                    jobs += [pool.submit(model, binary, "faults", kind, 2, 2, fill, part, parts) for part in range(parts)]
        bad, totals = 0, {}
        for job in jobs:
            wrong, line = job.result()
            if wrong:
                bad += 1
                print(f"FAIL {wrong}", flush=True)
                continue
            found = re.match(r"  decisionModelTest: (\w+ \w+): (\d+) rounds, (\d+) faults", line)
            if found:
                total = totals.setdefault(found[1], [0, 0, 0])
                for i, value in enumerate((1, int(found[2]), int(found[3]))):
                    total[i] += value
            else:
                print(line, flush=True)
    for what, (runs, rounds, faults) in totals.items():
        print(f"  {what}: {runs} runs, {rounds} rounds, {faults} faults, nothing found")
    print(f"decisionRecordRuns: {len(jobs)} runs, {bad} failed")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
