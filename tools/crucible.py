# SPDX-License-Identifier: MIT
# Copyright (c) 2026 David Behnke
"""Crucible's scope, read from crucible.toml at the top of the tree (CRUCIBLE.md).

    tools/crucible.py boards [--within a,b,...]   the boards Crucible builds ([radios] and [[hidden]]), comma separated
                                                  (those of the list given)
    tools/crucible.py matrix                      the switches CI builds off, space separated
    tools/crucible.py version                     the next release, crucible.toml [release] version (0.1.0)
    tools/crucible.py tag TAG                     exit 0 for a Crucible release tag (v0.1.0), else 1
    tools/crucible.py prerelease                  exit 0 while releases are pre-releases ([release] prerelease)
    tools/crucible.py editor                      the codeplug-only radios' ids ([[editor.radios]]), comma separated
    tools/crucible.py experimental                the experimental radios' ids ([[experimental]]), comma separated
    tools/crucible.py paused                      the paused radios' ids ([[paused]]), comma separated
    tools/crucible.py hidden                      the hidden radios' ids ([[hidden]]), comma separated
    tools/crucible.py variants [--board ID]       the release variants ([[variants]]), board:id per line
    tools/crucible.py --self-test

Tools shared with RadioFoundry call these helpers instead of carrying their own Crucible logic, so each upstream file
changes by a line or two and merges stay clean. Without crucible.toml every helper answers as RadioFoundry would.
"""
import os
import re
import sys

try:
    import tomllib
except ImportError:		# Python before 3.11: the callers that need it say so
    tomllib = None

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def config(root=ROOT):
    """crucible.toml as a dict, or None when the tree has none (upstream)."""
    path = os.path.join(root, "crucible.toml")
    if not os.path.exists(path) or tomllib is None:
        return None
    with open(path, "rb") as f:
        return tomllib.load(f)


def board_ids(root=ROOT):
    """The board ids Crucible ships, or None for every board."""
    c = config(root)
    return set(c["radios"]["boards"]) if c else None


def shown(boards, root=ROOT):
    """boards ({id: board}) narrowed to the ones Crucible ships; all of them upstream."""
    ids = board_ids(root)
    if ids is None:
        return boards
    missing = ids - set(boards)
    if missing:
        raise ValueError("crucible.toml names boards not in boards/: %s" % ", ".join(sorted(missing)))
    return {k: v for k, v in boards.items() if k in ids}


def paused(root=ROOT, cfg=None):
    """crucible.toml [[paused]]: radios whose development is paused, as [{id, last, note}], last the version of their
    last image (MAJOR.MINOR.PATCH). They are not in [radios], so nothing builds them; the site still lists them and
    offers their releases up to last. [] without crucible.toml or the table."""
    c = config(root) if cfg is None else cfg
    if not c:
        return []
    shipped, out = set(c["radios"]["boards"]), []
    for e in c.get("paused", []):
        rid, last, note = e.get("id", ""), str(e.get("last", "")), e.get("note", "")
        if rid in shipped:
            raise ValueError("crucible.toml [[paused]] %s: also in [radios]" % rid)
        if VERSION_RE.fullmatch(last) is None:
            raise ValueError("crucible.toml [[paused]] %s: last must be MAJOR.MINOR.PATCH, not %r" % (rid, last))
        if not note or rid in (x["id"] for x in out):
            raise ValueError("crucible.toml [[paused]] %s: needs a note, once per radio" % rid)
        if cfg is None and not os.path.isfile(os.path.join(root, "boards", rid, "board.toml")):
            raise ValueError("crucible.toml [[paused]] %s: not in boards/" % rid)
        out.append({"id": rid, "last": last, "note": note})
    return out


def experimental(root=ROOT, cfg=None):
    """crucible.toml [[experimental]]: radios in [radios] marked Experimental, as [{id, note}]. They are built and
    released as the others; everything that lists a radio shows the mark and the note. [] without crucible.toml or
    the table."""
    c = config(root) if cfg is None else cfg
    if not c:
        return []
    shipped, out = set(c["radios"]["boards"]), []
    for e in c.get("experimental", []):
        rid, note = e.get("id", ""), e.get("note", "")
        if rid not in shipped:
            raise ValueError("crucible.toml [[experimental]] %s: not in [radios]" % rid)
        if not note or rid in (x["id"] for x in out):
            raise ValueError("crucible.toml [[experimental]] %s: needs a note, once per radio" % rid)
        out.append({"id": rid, "note": note})
    return out


def mark_experimental(radios, root=ROOT, cfg=None):
    """radios.json entries (radios: a list), each experimental one given experimental: {note}, which the flasher and
    the editor show."""
    by_id = {e["id"]: e for e in experimental(root, cfg)}
    for r in radios:
        e = by_id.get(r.get("id")) or by_id.get((r.get("flash") or {}).get("board"))
        if e:
            r["experimental"] = {"note": e["note"]}
    return radios


def hidden(root=ROOT, cfg=None):
    """crucible.toml [[hidden]]: radios Crucible builds and packages but never lists, as [{id, under}]. Each one's
    images go in the release ZIPs and the releases index, and the flasher installs one when the radio connected for
    the listed radio under turns out to be it; no picker, front page, docs block or news names it. [] without
    crucible.toml or the table."""
    c = config(root) if cfg is None else cfg
    if not c:
        return []
    shipped, out = set(c["radios"]["boards"]), []
    pause = {e.get("id") for e in c.get("paused", [])}
    for e in c.get("hidden", []):
        rid, under = e.get("id", ""), e.get("under", "")
        if rid in shipped or rid in pause or rid in (x["id"] for x in out):
            raise ValueError("crucible.toml [[hidden]] %s: once, and not in [radios] or [[paused]]" % rid)
        if under not in shipped:
            raise ValueError("crucible.toml [[hidden]] %s: under %r is not in [radios]" % (rid, under))
        if cfg is None and not os.path.isfile(os.path.join(root, "boards", rid, "board.toml")):
            raise ValueError("crucible.toml [[hidden]] %s: not in boards/" % rid)
        out.append({"id": rid, "under": under})
    return out


VARIANT_DIR = os.path.join("config", "crucible-variants")


def variants(root=ROOT, cfg=None):
    """crucible.toml [[variants]]: second images of a radio in [radios], as [{id, board, title, note}]. Each one is
    make VARIANT=<id> on that board, from config/crucible-variants/<id>.mk (docs/crucible/adr/013). The radio's normal
    image stays the full build. [] without crucible.toml or the table."""
    c = config(root) if cfg is None else cfg
    if not c:
        return []
    shipped, out = set(c["radios"]["boards"]), []
    for e in c.get("variants", []):
        vid, board = e.get("id", ""), e.get("board", "")
        title, note = e.get("title", ""), e.get("note", "")
        if not re.fullmatch(r"[a-z][a-z0-9-]*", vid) or vid == "full" or vid == "custom":
            raise ValueError("crucible.toml [[variants]] %r: id is lowercase letters, digits and -, not full or custom" % vid)
        if board not in shipped:
            raise ValueError("crucible.toml [[variants]] %s: board %r is not in [radios]" % (vid, board))
        if not title or not note:
            raise ValueError("crucible.toml [[variants]] %s: needs a title and a note" % vid)
        # The Makefile takes config/variants/<id>.mk first: a Crucible variant of the same name would never be read
        if os.path.isfile(os.path.join(root, "config", "variants", vid + ".mk")):
            raise ValueError("crucible.toml [[variants]] %s: RadioFoundry's config/variants/ has that name" % vid)
        if any(x["id"] == vid and x["board"] == board for x in out):
            raise ValueError("crucible.toml [[variants]] %s: once per board (%s)" % (vid, board))
        if cfg is None and not os.path.isfile(os.path.join(root, VARIANT_DIR, vid + ".mk")):
            raise ValueError("crucible.toml [[variants]] %s: no %s/%s.mk" % (vid, VARIANT_DIR, vid))
        out.append({"id": vid, "board": board, "title": title, "note": note})
    return out


def built_ids(root=ROOT, cfg=None):
    """The board ids Crucible builds and packages: [radios] and [[hidden]], or None for every board."""
    c = config(root) if cfg is None else cfg
    if not c:
        return None
    return set(c["radios"]["boards"]) | {e["id"] for e in hidden(root, c)}


def unhidden(boards, root=ROOT, cfg=None):
    """boards ({id: board}) without the hidden ones, for anything that lists radios."""
    ids = {e["id"] for e in hidden(root, cfg)}
    return {k: v for k, v in boards.items() if k not in ids}


def listed_ids(root=ROOT, cfg=None):
    """The board ids the site lists: those Crucible ships and the paused ones, or None for every board."""
    c = config(root) if cfg is None else cfg
    if not c:
        return None
    return set(c["radios"]["boards"]) | {e["id"] for e in paused(root, c)}


def mark_paused(radios, root=ROOT, cfg=None):
    """radios.json entries (radios: a list), each paused one given paused: {last, note}. The flasher and the editor
    read it: an Experimental notice, and in the flasher only its releases up to last (offered)."""
    by_id = {e["id"]: e for e in paused(root, cfg)}
    for r in radios:
        e = by_id.get(r.get("id")) or by_id.get((r.get("flash") or {}).get("board"))
        if e:
            r["paused"] = {"last": e["last"], "note": e["note"]}
    return radios


def offered(board, version, root=ROOT, cfg=None, pause=None):
    """Whether the site offers BOARD's image from the release VERSION (MAJOR.MINOR.PATCH, a leading v allowed): yes,
    unless the board is paused and VERSION is past its last. A name that is no version is one of the dated builds
    from before v0.1.0 (CRUCIBLE.md "Versions"), so older than any last. pause: paused()'s list."""
    e = next((x for x in (paused(root, cfg) if pause is None else pause) if x["id"] == board), None)
    have = parse_tag("v" + str(version).removeprefix("v"))
    return e is None or have is None or have <= parse_tag("v" + e["last"])


def active(root=ROOT):
    return config(root) is not None


# Crucible's release names are plain semantic versions (semver.org): vMAJOR.MINOR.PATCH, the patch raised for fixes,
# the minor for features. Whether a release is a test release is crucible.toml [release] prerelease, not part of the
# name: GitHub marks it a pre-release and the flasher lists it under "Show test builds". Upstream's calendar names
# (tools/release_version.py: v26.11) never match, so the two kinds of tag can't be confused. Build metadata (+...)
# stays out: the radio shows the name, and build.json carries the commits.
VERSION_RE = re.compile(r"(0|[1-9][0-9]{0,3})\.(0|[1-9][0-9]{0,3})\.(0|[1-9][0-9]{0,3})")
TAG_RE = re.compile(r"v" + VERSION_RE.pattern)


def release_version(root=ROOT):
    """crucible.toml [release] version: the next release, as MAJOR.MINOR.PATCH."""
    c = config(root) or {}
    version = str(c.get("release", {}).get("version", ""))
    if VERSION_RE.fullmatch(version) is None:
        raise ValueError("crucible.toml [release] version must be MAJOR.MINOR.PATCH, not %r" % version)
    return version


def release_prerelease(root=ROOT):
    """crucible.toml [release] prerelease: True (the default) while releases are test releases."""
    c = config(root) or {}
    value = c.get("release", {}).get("prerelease", True)
    if not isinstance(value, bool):
        raise ValueError("crucible.toml [release] prerelease must be true or false, not %r" % value)
    return value


def editor_radios(radios, root=ROOT, cfg=None):
    """The radios.json entries of crucible.toml [[editor.radios]], radios the codeplug editor reads and writes that
    Crucible builds no image for. Each copies the codeplug and features of the radios.json entry it is like, with its
    own names, codeplug end and switches off, and carries editor_only: no flash, backup or release data, so nothing
    offers an image for it. radios: radios.json's entries. [] without crucible.toml or the table."""
    c = config(root) if cfg is None else cfg
    if not c:
        return []
    shipped, by_id, out = set(c["radios"]["boards"]), {r["id"]: r for r in radios}, []
    for e in c.get("editor", {}).get("radios", []):
        rid, like = e["id"], by_id.get(e["like"])
        if rid in shipped:
            raise ValueError("crucible.toml [[editor.radios]] %s: in [radios], so it has its own entry" % rid)
        if e["like"] not in shipped or not like or not (like.get("codeplug") or {}).get("profiles"):
            raise ValueError("crucible.toml [[editor.radios]] %s: like %s is not a shipped radio with a codeplug"
                             % (rid, e["like"]))
        names, cp = list(e["names"]), like["codeplug"]
        end = e.get("end", cp["end"])
        if not names or not cp["base"] < end <= cp["end"]:
            raise ValueError("crucible.toml [[editor.radios]] %s: needs names and an end past the base, at most %s's"
                             % (rid, e["like"]))
        off = set(e.get("off", []))
        conf = {k: [f for f in v if f not in off] if isinstance(v, list) else v
                for k, v in (like.get("config") or {}).items()}
        # the first profile is the default image's; the one this radio's image reports is its first name
        profiles = [dict(cp["profiles"][0], board_name=names[0], build="", title="")]
        out.append({"id": rid, "name": e["name"], "maker": e["maker"], "model": e["model"], "editor_only": True,
                    "codeplug": dict(cp, end=end, names=sorted(set(names)), profiles=profiles), "config": conf})
    return out


def parse_tag(tag):
    """The sort key of a Crucible release tag (newer is larger), or None when TAG isn't one."""
    m = TAG_RE.fullmatch(tag or "")
    return None if m is None else tuple(int(x) for x in m.groups())


def self_test():
    for good in ("v0.1.0", "v1.20.3", "v0.1.12"):
        assert parse_tag(good) is not None, good
    for bad in ("0.1.0", "v0.1", "v01.1.0", "v0.1.0-beta.1", "v0.1.0-rc.1", "v0.1.0+abc", "v26.11", "v26.12b1",
                "crucible-3ebdbe50-62445a3e-261127-1", ""):
        assert parse_tag(bad) is None, bad
    order = ["v0.1.0", "v0.1.1", "v0.1.10", "v0.2.0", "v1.0.0"]
    assert sorted(reversed(order), key=parse_tag) == order
    assert VERSION_RE.fullmatch("0.1.0") and not VERSION_RE.fullmatch("v0.1.0") and not VERSION_RE.fullmatch("0.1")
    if config() is not None:
        release_version()
        release_prerelease()
    like = {"id": "a", "codeplug": {"base": 16, "end": 64, "tftp": False, "names": ["A"],
                                    "profiles": [{"board_name": "A", "build": "", "title": "", "names": ["L", "H"]}]},
            "config": {"full": ["DMR", "GPS"], "amateur": ["GPS"]}, "flash": {"board": "a"}}
    cfg = {"radios": {"boards": ["a"]}, "editor": {"radios": [
        {"id": "b", "name": "M B", "maker": "M", "model": "B", "like": "a", "names": ["B", "b"], "end": 48, "off": ["GPS"]}]}}
    (b,) = editor_radios([like], cfg=cfg)
    assert b["editor_only"] and "flash" not in b and "backup" not in b
    assert b["codeplug"] == {"base": 16, "end": 48, "tftp": False, "names": ["B", "b"], "profiles": [
        {"board_name": "B", "build": "", "title": "", "names": ["L", "H"]}]}
    assert b["config"] == {"full": ["DMR"], "amateur": []} and like["codeplug"]["end"] == 64
    for bad in ({"like": "x"}, {"end": 80}, {"end": 16}, {"names": []}, {"id": "a", "like": "a"}):
        e = dict(cfg["editor"]["radios"][0], **bad)
        try:
            editor_radios([like], cfg=dict(cfg, editor={"radios": [e]}))
        except ValueError:
            continue
        raise AssertionError("editor radio accepted: %s" % bad)
    assert editor_radios([like], cfg={"radios": {"boards": ["a"]}}) == []
    if config() is not None:
        paused()
        listed_ids()
    pcfg = {"radios": {"boards": ["a"]}, "paused": [{"id": "p", "last": "0.5.1", "note": "Paused."}]}
    assert paused(cfg=pcfg) == [{"id": "p", "last": "0.5.1", "note": "Paused."}]
    assert listed_ids(cfg=pcfg) == {"a", "p"} and listed_ids(cfg={"radios": {"boards": ["a"]}}) == {"a"}
    rs = mark_paused([{"id": "a"}, {"id": "p"}, {"id": "q", "flash": {"board": "p"}}], cfg=pcfg)
    assert "paused" not in rs[0] and rs[1]["paused"] == rs[2]["paused"] == {"last": "0.5.1", "note": "Paused."}
    for v, ok in (("0.5.1", True), ("v0.5.0", True), ("0.4.9", True), ("0.5.2", False), ("v0.6.0", False),
                  ("1.0.0", False), ("crucible-3ebdbe50-62445a3e-261127-1", True)):
        assert offered("p", v, cfg=pcfg) is ok, v
        assert offered("a", v, cfg=pcfg), v
    for bad in ({"id": "a"}, {"last": "v0.5.1"}, {"last": "0.5"}, {"note": ""}):
        try:
            paused(cfg=dict(pcfg, paused=[dict(pcfg["paused"][0], **bad)]))
        except ValueError:
            continue
        raise AssertionError("paused radio accepted: %s" % bad)
    try:
        paused(cfg=dict(pcfg, paused=pcfg["paused"] * 2))
    except ValueError:
        pass
    else:
        raise AssertionError("a radio paused twice accepted")
    hcfg = {"radios": {"boards": ["a"]}, "paused": [{"id": "p"}], "hidden": [{"id": "h", "under": "a"}]}
    assert hidden(cfg=hcfg) == [{"id": "h", "under": "a"}]
    assert built_ids(cfg=hcfg) == {"a", "h"} and built_ids(cfg={"radios": {"boards": ["a"]}}) == {"a"}
    assert unhidden({"a": 1, "h": 2, "z": 3}, cfg=hcfg) == {"a": 1, "z": 3}
    assert "h" not in listed_ids(cfg=dict(hcfg, paused=[]))
    for bad in ({"id": "a"}, {"id": "p"}, {"under": "p"}, {"under": ""}):
        try:
            hidden(cfg=dict(hcfg, hidden=[dict(hcfg["hidden"][0], **bad)]))
        except ValueError:
            continue
        raise AssertionError("hidden radio accepted: %s" % bad)
    try:
        hidden(cfg=dict(hcfg, hidden=hcfg["hidden"] * 2))
    except ValueError:
        pass
    else:
        raise AssertionError("a radio hidden twice accepted")
    if config() is not None:
        hidden()
        experimental()
    ecfg = {"radios": {"boards": ["a", "e"]}, "experimental": [{"id": "e", "note": "Known issues."}]}
    assert experimental(cfg=ecfg) == [{"id": "e", "note": "Known issues."}]
    assert experimental(cfg={"radios": {"boards": ["a"]}}) == []
    rs = mark_experimental([{"id": "a"}, {"id": "e"}, {"id": "f", "flash": {"board": "e"}}], cfg=ecfg)
    assert "experimental" not in rs[0] and rs[1]["experimental"] == rs[2]["experimental"] == {"note": "Known issues."}
    for bad in ({"id": "x"}, {"note": ""}):
        try:
            experimental(cfg=dict(ecfg, experimental=[dict(ecfg["experimental"][0], **bad)]))
        except ValueError:
            continue
        raise AssertionError("experimental radio accepted: %s" % bad)
    try:
        experimental(cfg=dict(ecfg, experimental=ecfg["experimental"] * 2))
    except ValueError:
        pass
    else:
        raise AssertionError("a radio marked experimental twice accepted")
    if config() is not None:
        variants()
    vcfg = {"radios": {"boards": ["a"]}, "variants": [{"id": "repeater", "board": "a", "title": "Repeater", "note": "N."}]}
    assert variants(cfg=vcfg) == [{"id": "repeater", "board": "a", "title": "Repeater", "note": "N."}]
    assert variants(cfg={"radios": {"boards": ["a"]}}) == []
    for bad in ({"board": "x"}, {"id": "full"}, {"id": "Rep"}, {"title": ""}, {"note": ""}, {"id": "amateur"}):
        try:
            variants(cfg=dict(vcfg, variants=[dict(vcfg["variants"][0], **bad)]))
        except ValueError:
            continue
        raise AssertionError("variant accepted: %s" % bad)
    try:
        variants(cfg=dict(vcfg, variants=vcfg["variants"] * 2))
    except ValueError:
        pass
    else:
        raise AssertionError("a variant twice on one board accepted")
    print("crucible: release tag checks passed")


def main(argv):
    if argv[:1] == ["--self-test"]:
        self_test()
        return 0
    if argv[:1] == ["tag"] and len(argv) == 2:
        return 0 if parse_tag(argv[1]) is not None else 1
    c = config()
    if c is None:
        print("crucible: no crucible.toml", file=sys.stderr)
        return 2
    if argv[:1] == ["boards"]:
        ids = sorted(built_ids())
        if argv[1:2] == ["--within"]:
            within = set(filter(None, argv[2].split(","))) if len(argv) > 2 else set()
            ids = [b for b in ids if b in within]
        print(",".join(ids))
        return 0
    if argv[:1] == ["matrix"]:
        print(" ".join(c.get("ci", {}).get("matrix", [])))
        return 0
    if argv[:1] == ["version"]:
        print(release_version())
        return 0
    if argv[:1] == ["prerelease"]:
        return 0 if release_prerelease() else 1
    if argv[:1] == ["experimental"]:
        print(",".join(e["id"] for e in experimental()))
        return 0
    if argv[:1] == ["paused"]:
        print(",".join(e["id"] for e in paused()))
        return 0
    if argv[:1] == ["hidden"]:
        print(",".join(e["id"] for e in hidden()))
        return 0
    if argv[:1] == ["variants"]:
        board = argv[2] if argv[1:2] == ["--board"] and len(argv) > 2 else None
        for e in variants():
            if board is None or e["board"] == board:
                print("%s:%s" % (e["board"], e["id"]))
        return 0
    if argv[:1] == ["editor"]:
        print(",".join(e["id"] for e in c.get("editor", {}).get("radios", [])))
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
