#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Check that no code takes a codeplug read that failed for "not there" on the way to a write.

    tools/check_codeplug_reads.py [--self-test] [--list]

A codeplug reader answers cp_got_t and a writer cp_put_t (core/codeplug/codeplug_result.h, docs/spec/codeplug-settings.md
4.1). The rules, over the C files of core/, boards/, platform/ and drivers/, code behind an #if too:

- mark: unread_as_absent(), unread_as_none() and unread_as_no_length() in a function that calls a writer need a reason in
  a comment on that line or the line above that starts with "unread:";
- plain: a function of the codeplug code that reads the codeplug's flash or calls a typed reader answers with a type, or
  stands in PLAIN with the reason. A type is cp_got_t, cp_put_t, or an enum with a value for "unread" or "failed read";
- struct: only codeplug_result.h opens or builds the two types;
- bare: a typed answer is not used as a yes or no by itself;
- number: cp_good() and unread_as_absent() around the call don't stand for the yes or no of a reader that answers 0 or 1;
- raw: a chip read outside the storage layer stands in RAW with the reason;
- figure: the count of records that couldn't be read is for the debug link's page alone.

--list prints each marked line that has a reason. Exit status 0 when all hold, 1 otherwise.
"""
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SCAN = ("core", "boards", "platform", "drivers")
RESULT_H = "core/codeplug/codeplug_result.h"
MARKS = ("unread_as_absent", "unread_as_none", "unread_as_no_length")
WRAPPERS = MARKS + ("cp_good", "cp_absent", "cp_is_unread", "cp_value", "cp_stop", "cp_done", "cp_code")
FIGURE = "codeplug_channel_errors"
FIGURE_FILES = {"core/codeplug/codeplug.c", "core/codeplug/codeplug.h", "core/debuglink/debuglink_view.c"}
# A chip read that isn't the codeplug's, or is the one that checks
RAW = {
    "core/codeplug/codeplug.c": "codeplug_flash_read, the one codeplug read",
    "core/codeplug/dmr_iddb.c": "the DMR ID database's area",
    "core/debuglink/debuglink.c": "the raw memory read of the debug link",
    "core/net/tftp_iddb.c": "the DMR ID database's area",
    "core/satellite/store.c": "the satellite data's area",
    "core/settings/settings.c": "the settings log, which checks each slot",
    "core/storage/storage.c": "the storage layer",
    "core/ui/theme_pack.c": "the theme pack's area",
    "core/voice/voice_play.c": "the voice pack's area",
    "drivers/cal/baofeng/baofeng_cal.c": "the calibration area",
}
# Why a function that reads the codeplug may answer without a type
RADIO = "what the radio runs with; nothing is written from it"
EDITOR = ("the radio and the channel editor; the editor refuses to write a block it could not read "
          "(ced_air_unread)")
SCREEN = "what the radio runs with and what its own screen shows; the edit writes the whole value"
# "path:function", or a whole file
PLAIN = {
    "core/net/tftp_codeplug.c": "a host transfer over bytes: yes means the read worked, and a no ends the transfer with an error",
    "core/codeplug/zone_import.c": "open until the import and export part of this work: a failed read there still counts as not there",
    "core/codeplug/codeplug.c:flash_read": "yes means the read worked",
    "core/codeplug/codeplug.c:index_channels": "what a read left out stands in banks_unread",
    "core/codeplug/codeplug.c:index_zones": "what a read left out stands in zones_unread",
    "core/codeplug/codeplug.c:index_evidence": "what a read left out stands in none_read and keyring",
    "core/codeplug/codeplug.c:index_all": "the source shown; codeplug_ours says whether it is known",
    "core/codeplug/codeplug.c:look_again": "reads the index again and keeps what it still could not read marked",
    "core/codeplug/codeplug.c:codeplug_power_migrate": "writes only after every power byte was read; its enum says when it could not",
    "core/codeplug/zone_settle.c:settle": "no leaves the note for the next time",
    "core/codeplug/codeplug_tag.c:codeplug_tag_apply": "sets tag_unread in the channel, and a write of that channel is refused",
    "core/codeplug/codeplug_kv.c:codeplug_kv_keep": "a whole codeplug is written over a bad spot, as the function says",
    "core/codeplug/contact_name.h:contact_text_lookup": "text to show",
    "core/dstar/dstar_codeplug.c:dstar_chan_load": RADIO,
    "core/dstar/dstar_codeplug.c:dstar_callsign": RADIO,
    "core/ysf/ysf_codeplug.c:ysf_radio_load": SCREEN,
    "core/ysf/ysf_codeplug.c:ysf_chan_load": EDITOR,
    "core/p25/p25_codeplug.c:p25_radio_unit_id": RADIO,
    "core/p25/p25_codeplug.c:unit_id": RADIO,
    "core/p25/p25_codeplug.c:talk_target": RADIO,
    "core/p25/p25_codeplug.c:p25_conv_params": EDITOR,
    "core/p25/p25_codeplug.c:p25_conv_encrypted": RADIO,
    "core/p25/p25_codeplug.c:p25_trunk_load": RADIO,
    "core/nxdn/nxdn_codeplug.c:nxdn_radio_unit_id": RADIO,
    "core/nxdn/nxdn_codeplug.c:nxdn_radio_unit_id_stored": SCREEN,
    "core/nxdn/nxdn_codeplug.c:talk_target": RADIO,
    "core/nxdn/nxdn_codeplug.c:nxdn_conv_load": EDITOR,
    "core/nxdn/nxdn_codeplug.c:nxdn_system_load": RADIO,
    "core/nxdn/nxdn_codeplug.c:nxdn_system_key": RADIO,
    "core/m17/m17_codeplug.c:m17_radio_load": SCREEN,
    "core/m17/m17_codeplug.c:m17_callsign": RADIO,
    "core/m17/m17_codeplug.c:m17_chan_load": EDITOR,
}


def is_codeplug(path):
    return path.startswith("core/codeplug/") or path.endswith("_codeplug.c")


def blank(text):
    """The text with comments and string contents as spaces: every character stays at its place"""
    def spaces(m):
        s = m.group(0)
        return s if s[0] in "\"'" and len(s) < 3 else re.sub(r"[^\n]", " ", s)
    text = re.sub(r"__attribute__\s*\(\(.*?\)\)", spaces, text)
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', spaces, text, flags=re.S)


def functions(code):
    """(name, return type, start, end) of each function defined in blanked code"""
    out = []
    for m in re.finditer(r"^([A-Za-z_][\w \t\*]*?)\b(\w+)\(([^;{}]*?)\)\s*\{", code, re.M):
        if m.group(1).split()[0] in ("else", "if", "for", "while", "switch", "return", "typedef", "do"):
            continue
        end = re.compile(r"^\}", re.M).search(code, m.end())
        one_line = code.find("\n", m.end())
        line = code[m.end() - 1:one_line]
        stop = one_line if line.count("{") == line.count("}") else end.end() if end else len(code)
        out.append((m.group(2), m.group(1).strip(), m.start(), stop))
    return out


def close(code, at):
    """The index after the parenthesis that closes the one at `at`"""
    depth = 0
    for i in range(at, len(code)):
        depth += (code[i] == "(") - (code[i] == ")")
        if depth == 0:
            return i + 1
    return len(code)


def check(files, plain=None, raw=None):
    """(errors, marked lines with a reason) for {path: text}"""
    plain, raw = PLAIN if plain is None else plain, RAW if raw is None else raw
    errors, reasons, used = [], [], set()
    code = {p: blank(t) for p, t in files.items()}
    decl = re.compile(r"^(?:static |inline |CP_CHECK )*cp_(got|put)_t (\w+)\(", re.M)
    shared, own = {}, {}
    for p, c in code.items():
        if p == RESULT_H:
            continue
        for m in decl.finditer(c):
            line = c[c.rfind("\n", 0, m.start()) + 1:m.end()]
            (own.setdefault(p, {}) if "static" in line else shared)[m.group(2)] = m.group(1)
    enums = {m.group(2) for c in code.values() for m in re.finditer(r"typedef enum\s*\w*\s*\{([^}]*)\}\s*(\w+);", c)
             if re.search(r"\w+_(?:UNREAD|FLASH)\b", m.group(1))}
    # A reader whose declaration says "1 or 0" at its end
    numbers = set()
    for p, t in files.items():
        for m in decl.finditer(t):
            note = t[m.start():t.find("\n", m.start())]
            if note.endswith("// 1 or 0"):
                numbers.add(m.group(2))
    for p, c in code.items():
        t, typed = files[p], dict(shared, **own.get(p, {}))
        lines = t.split("\n")

        def say(at, rule, what):
            errors.append(f"{p}:{c.count(chr(10), 0, at) + 1}: {rule}: {what}")

        if p != RESULT_H:
            for m in re.finditer(r"\(cp_(?:got|put)_t\)\s*\{|\bcp_(?:got|put)_t \w+ = \{", c):
                say(m.start(), "struct", "built by hand: use cp_got(), cp_unread(), cp_put() ...")
            names = set(re.findall(r"\bcp_(?:got|put)_t (\w+)\b(?!\()", c))
            for m in re.finditer(r"\b(\w+)(?:\.|->)(v|code)\b", c):
                if m.group(1) in names and not re.search(r"cp_code_t|\bop", m.group(0)):
                    fn = [f for f in functions(c) if f[2] <= m.start() < f[3]]
                    if fn and re.search(r"\bcp_(?:got|put)_t (?:\w+(?: = [^;]*)?, )*%s\b" % m.group(1), c[fn[0][2]:fn[0][3]]):
                        say(m.start(), "struct", f"{m.group(0)}: ask cp_good(), cp_value(), cp_code() ...")
        if p not in raw:
            for m in re.finditer(r"\bflash->read\(", c):
                say(m.start(), "raw", "a chip read: codeplug_flash_read() for the codeplug, else a line in RAW")
        if p not in FIGURE_FILES:
            for m in re.finditer(r"\b%s\b" % FIGURE, c):
                say(m.start(), "figure", f"{FIGURE} says nothing about one read: use the reader's answer")
        if typed:
            for m in re.finditer(r"\b(%s)\(" % "|".join(map(re.escape, typed)), c):
                before, after = c[:m.start()].rstrip(), c[close(c, m.end() - 1):].lstrip()
                if re.search(r"(?:^|\n)(?:static |inline |CP_CHECK )*cp_(?:got|put)_t$", before[-60:]):
                    continue        # its declaration
                call = re.search(r"(\w+)\($", before)
                if call and call.group(1) in WRAPPERS:
                    if m.group(1) in numbers and call.group(1) in ("cp_good", "unread_as_absent"):
                        # its answer dropped on purpose is right
                        if not before.endswith("(void)" + call.group(0)):
                            say(m.start(), "number", f"{m.group(1)}() answers 0 or 1: unread_as_none(...) != 0")
                    continue
                if (re.search(r"(?:!|&&|\|\||\b(?:if|while) \()$", before) or
                        re.match(r"(?:&&|\|\||[=!<>]=|<|>|\?)", after)):
                    say(m.start(), "bare", f"{m.group(1)}() by itself is no yes or no: cp_good(), cp_done() ...")
        writers = [n for n, k in typed.items() if k == "put"]
        readers = [n for n, k in typed.items() if k == "got"] + ["codeplug_flash_read", "flash_read"]
        writes = re.compile(r"\b(?:%s)\(" % "|".join(map(re.escape, writers + ["storage_write", "storage_write_at"])))
        reads = re.compile(r"\b(?:%s)\(" % "|".join(map(re.escape, readers)))
        for name, kind, start, end in functions(c):
            body = c[c.index("{", start):end]
            at0 = c.index("{", start)
            if writes.search(body):
                for m in re.finditer(r"\b(%s)\(" % "|".join(MARKS), body):
                    n = c.count("\n", 0, at0 + m.start())
                    above = lines[n - 1].strip() if n else ""
                    if "// unread: " in lines[n] or above.startswith("// unread: "):
                        reasons.append(f"{p}:{n + 1}: {lines[n].strip()}")
                    else:
                        say(at0 + m.start(), "mark", f"{m.group(1)}() in {name}(), which writes: handle the answer, or say why")
            if is_codeplug(p) and not re.search(r"\bcp_(?:got|put)_t\b", kind) and reads.search(body):
                key = p if p in plain else f"{p}:{name}"
                used.add(key)
                if key not in plain and not enums & set(kind.split()):
                    say(start, "plain", f"{name}() reads the codeplug and answers {kind}: cp_got_t, or a line in PLAIN")
    for key in sorted(set(plain) - used):
        errors.append(f"{key}: plain: no such function reads the codeplug any more: remove it from PLAIN")
    return errors, reasons


# One wrong example of each rule, and right ones
HEAD = {"core/codeplug/a.h": "CP_CHECK cp_got_t get(int n);\nCP_CHECK cp_put_t put(int n);\n"
                             "CP_CHECK cp_got_t flag(void);\t// 1 or 0\n"}
WRONG = (
    ("mark", "core/x.c", "void f(void)\n{\n\tif (unread_as_absent(get(1))) {\n\t\t(void)cp_done(put(1));\n\t}\n}\n"),
    ("mark", "core/x.c", "#if NEVER\nint f(void)\n{\n\tint n = unread_as_none(get(1));\n\treturn cp_done(put(n));\n}\n#endif\n"),
    ("plain", "core/codeplug/x.c", "bool f(void)\n{\n\treturn unread_as_absent(get(1));\n}\n"),
    ("plain", "core/m/m_codeplug.c", "static int f(void)\n{\n\tuint8_t b;\n\treturn codeplug_flash_read(1, &b, 1) ? b : 0;\n}\n"),
    ("struct", "core/x.c", "int f(void)\n{\n\tcp_got_t g = get(1);\n\treturn g.v;\n}\n"),
    ("struct", "core/x.c", "cp_got_t f(void)\n{\n\treturn (cp_got_t){ 1 };\n}\n"),
    ("bare", "core/x.c", "int f(void)\n{\n\tif (!get(1)) {\n\t\treturn 1;\n\t}\n\treturn 0;\n}\n"),
    ("bare", "core/x.c", "int f(void)\n{\n\treturn get(1) > 0;\n}\n"),
    ("number", "core/x.c", "bool f(void)\n{\n\treturn unread_as_absent(flag());\n}\n"),
    ("raw", "core/x.c", "bool f(void)\n{\n\treturn board.flash->read(0, 0, 0);\n}\n"),
    ("figure", "core/x.c", "bool f(void)\n{\n\treturn codeplug_channel_errors() != 0;\n}\n"),
)
RIGHT = (
    ("core/x.c", "void f(void)\n{\n\tif (unread_as_absent(get(1))) {\t// unread: shown only\n\t\t(void)cp_done(put(1));\n\t}\n}\n"),
    ("core/x.c", "bool f(void)\n{\n\tcp_got_t g = get(1);\n\treturn cp_good(g) && cp_value(g) != 0 && cp_done(put(2));\n}\n"),
    ("core/x.c", "bool f(void)\n{\n\treturn unread_as_none(flag()) != 0;\t// \"get(1) > 0\"\n}\n"),
    ("core/codeplug/x.c", "cp_got_t f(void)\n{\n\treturn get(1);\n}\n"),
)


def self_test():
    bad = 0
    for rule, path, text in WRONG:
        errors, _ = check(dict(HEAD, **{path: text}), {}, {})
        if len(errors) != 1 or f": {rule}: " not in errors[0]:
            print(f"self-test: a wrong example of '{rule}' gives {errors}")
            bad += 1
    for path, text in RIGHT:
        errors, _ = check(dict(HEAD, **{path: text}), {}, {})
        if errors:
            print(f"self-test: a right example gives {errors}")
            bad += 1
    errors, _ = check(HEAD, {"core/codeplug/gone.c:f": "reason"}, {})
    if len(errors) != 1:
        print(f"self-test: a stale line of PLAIN gives {errors}")
        bad += 1
    return bad


def main(argv):
    bad = self_test()
    if "--self-test" in argv or bad:
        print(f"check_codeplug_reads: self-test, {bad} of {len(WRONG) + len(RIGHT) + 1} examples wrong")
        return bad != 0
    files = {}
    for top in SCAN:
        for d, _, names in os.walk(os.path.join(ROOT, top)):
            for n in names:
                if n.endswith((".c", ".h")):
                    path = os.path.join(d, n)
                    files[os.path.relpath(path, ROOT)] = open(path, encoding="utf-8", errors="replace").read()
    errors, reasons = check(files)
    if "--list" in argv:
        print("\n".join(reasons))
    for e in errors:
        print(e)
    print(f"check_codeplug_reads: {len(errors)} errors, {len(reasons)} marks with a reason, {len(PLAIN)} plain functions")
    return errors != []


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
