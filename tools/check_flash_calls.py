#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Check that every function that reads or writes the data flash is listed, with how it treats the codeplug banks.

    tools/check_flash_calls.py             # exit status 0 when code and lists agree, 1 otherwise
    tools/check_flash_calls.py --print     # the calls the code makes, as list lines without a reason
    tools/check_flash_calls.py --self-test

The codeplug may be in one of three places (docs/spec/settings-store.md 4.1). A reader that goes to the flash by the
codeplug's address in the open-firmware images reads the wrong codeplug while a bank is in use, and nothing shows it.
So each use of the flash is listed by file and function, in core/storage/flash_calls.txt or, for a file under
boards/<board>/, in that board's flash_calls.txt. A line is

    <file> <function> <mark> <uses> <reason>

    bank      goes through storage_codeplug_*, which finds the bank in use (or through a bank function of storage)
    refused   works on the open-firmware images alone, and is refused while a bank is in use
    raw       an address outside the codeplug, or the storage layer itself

Counted as a use: read, write, erase, replace and sync of a hal_flash_t (board.flash, a flash driver's object, a
variable or a parameter), the storage functions that read or write (STORAGE_CALLS), record_sector_load and _save, and
any place where board.flash, a driver's object or one of these functions is handed on or stored instead of called. The
last kind is what a search for calls would miss.
"""
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SCAN = ("core", "drivers", "platform", "boards")
CORE_LIST = "core/storage/flash_calls.txt"
BOARD_LIST = "flash_calls.txt"
MARKS = ("bank", "refused", "raw")
OPS = "read|write|erase|replace|sync"
BANK_CALLS = ("storage_codeplug_read", "storage_codeplug_write", "storage_codeplug_sector_write")
STORAGE_CALLS = BANK_CALLS + ("storage_write", "storage_sector_write", "storage_sync")
RECORD_CALLS = ("record_sector_load", "record_sector_save")
NAMES = "|".join(STORAGE_CALLS + RECORD_CALLS)
# What may follow a flash object without using the flash: its description, or a test for one
HARMLESS = re.compile(r"\s*(?:(?:->|\.)\s*(?:init|size|erase_size|map|jedec|settled)\b|[!=]=\s*NULL|\)?\s*(?:&&|\|\||\?))")


def strip(text):
    """The text with comments and string contents blanked, line numbers kept"""
    def blank(m):
        s = m.group(0)
        return '""' if s[0] in "\"'" else "\n" * s.count("\n") or " "
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', blank, text, flags=re.S)


def functions(text):
    """[(name or "-", first line, text)]: the functions, and what is outside them ("-")"""
    out, name, start, buf = [], "-", 1, []
    head = at = None
    lines = text.split("\n")
    for i, line in enumerate(lines, 1):
        if name == "-" and re.match(r"[A-Za-z_]", line) and "(" in line and "=" not in line.split("(")[0]:
            m = re.search(r"([A-Za-z_]\w*)\s*\(", line)
            head, at = (m.group(1), i) if m else (None, None)
        if name == "-" and head and line.endswith(";"):
            head = None
        if name == "-" and head and (line == "{" or (line and line[0] not in " \t#" and line.rstrip().endswith("{"))):
            out.append(("-", start, "\n".join(buf[:at - start])))     # the parameters belong to the function
            name, start, buf, head = head, at, buf[at - start:], None
        one_line = name != "-" and line[:1] not in ("{", "}") and start == i and line.rstrip().endswith("}")
        buf.append(line)
        if name != "-" and (line.startswith("}") or one_line):
            out.append((name, start, "\n".join(buf)))
            name, start, buf = "-", i + 1, []
    out.append((name, start, "\n".join(buf)))
    return out


def drivers(files):
    """The names of the flash objects: every hal_flash_t defined at file level"""
    names = set()
    for text in files.values():
        names.update(re.findall(r"^(?:static |const |extern )*hal_flash_t (\w+)\s*(?:=|;)", text, re.M))
    for text in files.values():     # and another name for one
        names.update(a for a, of in re.findall(r"^#define (\w+)\s+(\w+)\s*(?://.*)?$", text, re.M) if of in names)
    return names


def uses(files):
    """{(file, function): [(line, what, direct)]} for every use of the flash"""
    objects = drivers(files)
    found = {}
    for path, text in sorted(files.items()):
        text = strip(text)
        # A file-level hal_flash_t pointer is a flash in the whole file, a parameter or a local in its function
        static = set(re.findall(r"^(?:static |const )*hal_flash_t\s*\*\s*(\w+)\s*[;=]", text, re.M))
        for name, first, body in functions(text):
            if name == "-":     # leave out the board's own .flash and other names,
                #                 prototypes and definitions' own names
                body = re.sub(r"\.flash\s*=\s*&\w+|^#define \w+\s+\w+\s*$", " ", body, flags=re.M)
                body = re.sub(r"^(?:static |const |extern )*hal_flash_t\s*\*?\s*\w+", " ", body, flags=re.M)
                body = re.sub(r"^[A-Za-z_][^;={}]*\([^;{}]*\);", lambda m: "\n" * m.group(0).count("\n"), body, flags=re.M)
                body = re.sub(r"^#define[^\n]*", " ", body, flags=re.M) if path == "core/storage/storage.h" else body
            pointers = static | set(re.findall(r"hal_flash_t\s*\*\s*(?:const\s+)?(\w+)", body))
            here = []

            def add(m, what, direct):
                here.append((first + body.count("\n", 0, m.start()), what, direct))
            flash = [r"board\s*\.\s*flash"] + [r"(?<![\w.>])&?\s*%s" % re.escape(n) for n in sorted(objects | pointers)]
            for m in re.finditer(r"(?<![\w.>])(?:%s)\b" % "|".join(flash), body):
                rest = body[m.end():]
                before = body[:m.start()]
                op = re.match(r"\s*(?:->|\.)\s*(%s)\b\s*(\()?" % OPS, rest)
                if op:
                    if re.match(r"\s*[!=]=\s*NULL", rest[op.end():]) and not op.group(2):
                        continue
                    add(m, op.group(1) if op.group(2) else "stores " + op.group(1), True)
                elif re.search(r"hal_flash_t\s*\*\s*(?:const\s+)?$", before) or HARMLESS.match(rest):
                    continue
                elif re.match(r"\s*=[^=]", rest) and not m.group(0).startswith("board"):
                    continue    # the variable is set; what it is set from counts
                else:
                    add(m, "hands on the flash", True)
            for m in re.finditer(r"(?<![\w.>])(%s)\b\s*(\()?" % NAMES, body):
                if name == m.group(1) and "\n" not in body[:m.start()]:
                    continue    # its definition
                add(m, m.group(1) if m.group(2) else "stores " + m.group(1), m.group(1) not in BANK_CALLS)
            if here:
                key = (path, name)
                found[key] = sorted(found.get(key, []) + here)
    return found


def list_of(path):
    m = re.match(r"boards/([^/]+)/", path)
    return "boards/%s/%s" % (m.group(1), BOARD_LIST) if m else CORE_LIST


def compare(files, lists):
    """The differences between the code (files) and the lists ({list path: text}), as messages"""
    found = uses(files)
    errors, listed = [], {}
    for lp, text in sorted(lists.items()):
        for n, line in enumerate(text.split("\n"), 1):
            if not line.strip() or line.startswith("#"):
                continue
            f = line.split(None, 4)
            at = "%s:%d" % (lp, n)
            if len(f) != 5 or f[2] not in MARKS or not f[3].isdigit():
                errors.append("%s: not <file> <function> <%s> <uses> <reason>" % (at, "|".join(MARKS)))
                continue
            key = (f[0], f[1])
            if key in listed:
                errors.append("%s: %s %s is listed twice" % (at, *key))
            if list_of(f[0]) != lp:
                errors.append("%s: %s belongs in %s" % (at, f[0], list_of(f[0])))
            listed[key] = (at, f[2], int(f[3]))
            if key not in found:
                errors.append("%s: %s in %s no longer uses the flash: remove the line" % (at, f[1], f[0]))
    for (path, name), here in sorted(found.items()):
        where = "%s:%d: %s" % (path, here[0][0], name)
        what = ", ".join(sorted({w for _, w, _ in here}))
        if (path, name) not in listed:
            errors.append("%s uses the flash (%s) and is not in %s" % (where, what, list_of(path)))
            continue
        at, mark, count = listed[(path, name)]
        if len(here) != count:
            errors.append("%s uses the flash %d times (%s), %s says %d: check the new use, then correct the line"
                          % (where, len(here), what, at, count))
        if mark == "bank" and any(direct for _, _, direct in here) and path != "core/storage/storage.c":
            errors.append("%s is marked bank, but uses the flash past storage_codeplug_* (%s)" % (where, what))
    return errors, found, listed


def tree():
    files, lists = {}, {}
    for top in SCAN:
        for d, dirs, names in os.walk(os.path.join(ROOT, top)):
            dirs[:] = sorted(x for x in dirs if x not in ("tests", "hil"))
            for n in names:
                p = os.path.relpath(os.path.join(d, n), ROOT)
                if n.endswith((".c", ".h")):
                    files[p] = open(os.path.join(ROOT, p), encoding="utf-8").read()
                elif n == BOARD_LIST:
                    lists[p] = open(os.path.join(ROOT, p), encoding="utf-8").read()
    return files, lists


SAMPLE = """// board.flash->read(in a comment)
static bool rd(uint32_t a, void *b, uint32_t n)
{
	return board.flash != NULL && board.flash->size != 0u && storage_codeplug_read(a, b, n);
}
"""


def self_test():
    ok = {"core/a.c": SAMPLE}
    line = "core/a.c rd bank 1 the codeplug\n"
    fails = []

    def expect(name, files, text, want, lp=CORE_LIST):
        got = compare(files, {lp: text})[0]
        if (want is None) != (not got) or (want and not any(want in g for g in got)):
            fails.append("%s: %s" % (name, got))

    def with_code(body, head="static void f(void)"):
        return {"core/a.c": SAMPLE + "\n%s\n{\n\t%s\n}\n" % (head, body)}
    expect("clean", ok, line, None)
    expect("not listed", ok, "", "is not in core/storage")
    expect("gone", {"core/a.c": "int x;\n"}, line, "no longer uses")
    expect("twice", ok, line + line, "listed twice")
    expect("no reason", ok, "core/a.c rd bank 1\n", "not <file>")
    expect("wrong list", ok, line, "belongs in", "boards/x/flash_calls.txt")
    for what, body in (
            ("read", "board.flash->read(a, b, 4);"), ("write", "board.flash->write(a, b, 4);"),
            ("erase", "board.flash->erase(a);"), ("replace", "board.flash->replace(a, b);"),
            ("read", "board.flash\n\t\t->read(a, b, 4);"), ("storage_write", "storage_write(a, b, 4);"),
            ("storage_sector_write", "storage_sector_write(a, b);"), ("storage_codeplug_read", "storage_codeplug_read(a, b, 4);"),
            ("hands on the flash", "const hal_flash_t *f = board.flash;"), ("hands on the flash", "g(board.flash);"),
            ("hands on the flash", "x.f = board.flash;"), ("stores read", "x = board.flash->read;"),
            ("stores storage_write", "x = storage_write;"), ("record_sector_load", "record_sector_load(s, t, b);"),
            ("read", "const hal_flash_t *q = g();\n\tq->read(a, b, 4);")):
        expect("found: " + body, with_code(body), line, "f uses the flash")
        expect("named: " + body, with_code(body), line, what)
    expect("parameter", with_code("return m->read(a, b, 4);", "bool f(const hal_flash_t *m)"), line, "f uses the flash (read)")
    expect("object", {**with_code("drv.read(a, b, 4);"), "platform/d.c": "hal_flash_t drv = {\n\t.size = 0,\n};\n"}, line,
           "f uses the flash (read)")
    expect("object handed on", {**with_code("g(&drv);"), "platform/d.c": "hal_flash_t drv;\n"}, line, "hands on the flash")
    expect("other name", {**with_code("alias.read(a, b, 4);"), "platform/d.h": "hal_flash_t drv;\n#define alias drv\n"},
           line, "f uses the flash (read)")
    expect("the board's flash", {"core/a.c": SAMPLE, "boards/x/board.c": "hal_flash_t drv;\nconst board_t board = {\n"
                                 "\t.flash = &drv,\n};\n"}, line, None)
    expect("table", {"core/a.c": SAMPLE + "static const ops_t o = {\n\t.rd = storage_codeplug_read,\n};\n"}, line,
           "- uses the flash (stores")
    expect("not the flash", with_code("board.system->read(a, b, 4);"), line, None)
    expect("one more", {"core/a.c": SAMPLE.replace("return", "storage_codeplug_read(0, b, 1);\n\treturn")}, line, "2 times")
    expect("bank goes past", {"core/a.c": SAMPLE.replace("storage_codeplug_read", "board.flash->read")}, line, "is marked bank")
    if fails:
        print("\n".join(fails))
        print("check_flash_calls: self-test failed")
        return 1
    print("check_flash_calls: self-test passed")
    return 0


def main(argv):
    if argv == ["--self-test"]:
        return self_test()
    files, lists = tree()
    if argv == ["--print"]:
        for (path, name), here in sorted(uses(files).items()):
            print(path, name, "?", len(here), ", ".join(sorted({w for _, w, _ in here})))
        return 0
    if argv:
        print(__doc__)
        return 2
    path = os.path.join(ROOT, CORE_LIST)
    lists[CORE_LIST] = open(path, encoding="utf-8").read() if os.path.exists(path) else ""
    errors, found, listed = compare(files, lists)
    if errors:
        print("\n".join(errors))
        print("check_flash_calls: %d errors (the rules are at the top of tools/check_flash_calls.py)" % len(errors))
        return 1
    marks = [m for _, m, _ in listed.values()]
    print("check_flash_calls: %d functions use the flash: %s" %
          (len(found), ", ".join("%d %s" % (marks.count(m), m) for m in MARKS)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
