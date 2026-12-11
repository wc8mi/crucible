#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 David Behnke
"""Publish a package tools/kf8s_build.py made as a GitHub release of Crucible (CRUCIBLE.md "Publishing a release").

    tools/crucible_release.py notes build/kf8s/v0.1.0 > notes.md      draft release notes to edit
    tools/crucible_release.py publish build/kf8s/v0.1.0 --notes notes.md [--dry-run]
    tools/crucible_release.py --self-test

publish checks the package before anything leaves this computer: the tag is a Crucible version (v0.1.0), the ZIP matches its .zip.sha256 sidecar, and the firmware commit in build.json is on origin's main.
Then it makes the annotated tag on that commit, pushes the tag, and creates the release with the ZIP and its sidecar
attached. A package built while crucible.toml [release] prerelease is true (build.json "prerelease") is marked a
pre-release, a test release: the flasher hides it behind "Show test builds" once a radio has a full release. A tag that already exists on that same commit is reused, so an interrupted publish can be run again; an
existing release is never changed.
"""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import crucible  # noqa: E402
sys.path.insert(0, str(ROOT / 'tools' / 'rfoundry'))
from rfoundry import boards  # noqa: E402

USAGE_GUIDE = 'docs/kf8sfork/README.md'


def git(*args, check=True):
    out = subprocess.run(['git', '-C', str(ROOT), *args], capture_output=True, text=True)
    if check and out.returncode:
        raise ValueError('git ' + ' '.join(args) + ': ' + out.stderr.strip())
    return out.stdout.strip() if out.returncode == 0 else None


class Package:
    """A package directory (build/kf8s/<tag>): its build.json, ZIP and sidecar, checked."""

    def __init__(self, directory):
        self.dir = Path(directory)
        build = self.dir / 'package' / 'build.json'
        if not build.exists():
            raise ValueError(f'{build} not found: give the directory tools/kf8s_build.py printed (build/kf8s/<version>)')
        self.build = json.loads(build.read_text())
        self.tag = self.build['version']
        if crucible.parse_tag(self.tag) is None:
            raise ValueError(f'{self.tag} is not a Crucible version (v0.1.0): an older label, not published here')
        self.prerelease = bool(self.build.get('prerelease', True))
        self.commit = self.build['commit']
        self.zip = self.dir / f'crucible-{self.tag}.zip'
        self.sidecar = self.zip.with_suffix('.zip.sha256')
        for f in (self.zip, self.sidecar):
            if not f.exists():
                raise ValueError(f'{f} not found: the build did not finish')
        if sidecar_ok(self.sidecar.read_text(), self.zip.name, hashlib.sha256(self.zip.read_bytes()).hexdigest()) is False:
            raise ValueError(f'{self.zip.name} does not match {self.sidecar.name}')

    def radios(self):
        return radio_names(self.build.get('images', []), {e['id'] for e in crucible.hidden(ROOT)})

    def experimental(self):
        return experimental_lines(self.build.get('images', []), crucible.experimental(ROOT))

    def variants(self):
        return variant_lines(self.build.get('images', []), crucible.variants(ROOT),
                             {e['id'] for e in crucible.hidden(ROOT)})


def radio_names(images, hidden=()):
    """The radios a package's images are for, by name; a hidden radio (crucible.toml [[hidden]]) is never named."""
    ids = sorted({img['board'] for img in images} - set(hidden))
    return [boards.BOARDS[i].name if i in boards.BOARDS else i for i in ids]


def variant_lines(images, variants, hidden=()):
    """A package's second images (crucible.toml [[variants]], ADR 013): [(title, note, radio names)], one per variant
    id that has an image here, in the table's order."""
    out = []
    for vid in dict.fromkeys(v['id'] for v in variants):
        have = [i for i in images if i.get('variant') == vid]
        if have:
            v = next(v for v in variants if v['id'] == vid)
            out.append((v['title'], v['note'], radio_names(have, hidden)))
    return out


def experimental_lines(images, marked):
    """The experimental radios ([[experimental]], marked: [{id, note}]) a package has images for: [(name, note)]."""
    have = {img['board'] for img in images}
    return [(boards.BOARDS[e['id']].name if e['id'] in boards.BOARDS else e['id'], e['note'])
            for e in marked if e['id'] in have]


def sidecar_ok(text, name, digest):
    parts = text.split()
    return len(parts) == 2 and parts[1] == name and parts[0] == digest


def previous_tag(tag, tags):
    """The newest Crucible version below tag, or None."""
    key = crucible.parse_tag(tag)
    older = [t for t in tags if crucible.parse_tag(t) is not None and crucible.parse_tag(t) < key]
    return max(older, key=crucible.parse_tag) if older else None


def changes(since, commit):
    """The first-parent commit subjects (on main: the merged pull requests) since a tag or commit."""
    if since is None:
        return []
    log = git('log', '--first-parent', '--format=%s', f'{since}..{commit}', check=False) or ''
    return [line for line in log.splitlines() if line]


def notes(pkg, project, since, subjects):
    lines = [f'{project["name"]} {pkg.tag}' + (': a test release.' if pkg.prerelease else '.'), '',
             'Radios: ' + ', '.join(pkg.radios()) + '.',
             f'Based on RadioFoundry {(pkg.build.get("upstream") or "unknown")[:8]}; Crucible commit {pkg.commit[:8]}.']
    behind = pkg.build.get('upstream_behind') or 0
    if behind:	# a release never waits on upstream; the notes say what it left out (CRUCIBLE.md "Build and package")
        lines.append(f'RadioFoundry main had {behind} newer commit{"s" if behind != 1 else ""} not included '
                     f'(main {pkg.build.get("upstream_main", "")[:8]} at build time).')
    elif 'upstream_behind' in pkg.build and pkg.build.get('upstream') is None:
        lines.append('RadioFoundry drift unknown at build time (no upstream main ref).')
    lines.append('')
    exp = getattr(pkg, 'experimental', lambda: [])()
    if exp:	# crucible.toml [[experimental]]: the mark and the note, before anything else a reader decides on
        lines += ['EXPERIMENTAL radios: they have known problems. Install one only if you accept them.']
        lines += [f'- {name} (EXPERIMENTAL): {note}' for name, note in exp] + ['']
    for title, note, radios in getattr(pkg, 'variants', lambda: [])():
        # a second image per radio (ADR 013 revision 2): what it is for, and how to pick it
        lines += [f'{title} image, for {", ".join(radios)}: {note}',
                  f'In the flasher, pick Image > {title}. An update keeps the image a radio has.',
                  'Its transmit limits do not replace a check of your station: you choose the power and the duty cycle,',
                  'and keep the radio cool.', '']
    if subjects:
        lines += [f'Changes since {since}:'] + [f'- {s}' for s in subjects] + ['']
    lines += ['Validation: the builds and host tests passed. Listening tests on each radio are in the bring-up records;',
              'a radio or feature not listed there is untested.', '']
    if pkg.prerelease:
        lines += ['This is a test release: YSF is incomplete, and settings may change in later versions.', '']
    lines += [f'Update with the Crucible flasher (radios that run RadioFoundry or Crucible): {project["flasher"]}',
              f'Usage and testing guide: {project["repo"]}/blob/main/{USAGE_GUIDE}',
              f'Help and bug reports: {project["issues"]} (not RadioFoundry).', '',
              'Crucible is GPL-3.0-or-later and builds on RadioFoundry (MIT; see LICENSE-MIT and CREDITS.md).',
              'Crucible is not affiliated with RadioFoundry. The ZIP keeps every license notice; keep them when sharing it.',
              'No AMBE codec is included.']
    return '\n'.join(lines) + '\n'


def draft(pkg, project):
    since = previous_tag(pkg.tag, git('tag', '--list').split())
    if since is None:	# the first version: since the last dated test label
        since = git('describe', '--tags', '--abbrev=0', '--match', 'crucible-*', pkg.commit, check=False)
    return notes(pkg, project, since, changes(since, pkg.commit))


def publish(pkg, project, notes_file, dry_run):
    repo = project['repo'].removeprefix('https://github.com/')
    git('fetch', 'origin', 'main')
    if git('merge-base', '--is-ancestor', pkg.commit, 'origin/main', check=False) is None:
        raise ValueError(f'{pkg.commit[:8]} is not on origin/main: merge and push main first')
    if subprocess.run(['gh', 'release', 'view', pkg.tag, '--repo', repo], capture_output=True).returncode == 0:
        raise ValueError(f'release {pkg.tag} already exists on {repo}: never changed here')
    local = git('rev-list', '-n1', f'refs/tags/{pkg.tag}', check=False)
    remote = git('ls-remote', 'origin', f'refs/tags/{pkg.tag}^{{}}', check=False) or ''
    remote = remote.split()[0] if remote else None
    for where, sha in (('here', local), ('on origin', remote)):
        if sha is not None and sha != pkg.commit:
            raise ValueError(f'tag {pkg.tag} {where} is on {sha[:8]}, not the package commit {pkg.commit[:8]}')
    steps = []
    if local is None:
        steps.append(['git', '-C', str(ROOT), 'tag', '-a', pkg.tag, '-m', f'{project["name"]} {pkg.tag}', pkg.commit])
    if remote is None:
        steps.append(['git', '-C', str(ROOT), 'push', 'origin', f'refs/tags/{pkg.tag}'])
    steps.append(['gh', 'release', 'create', pkg.tag, str(pkg.zip), str(pkg.sidecar), '--repo', repo, '--verify-tag',
                  '--title', f'{project["name"]} {pkg.tag}', '--notes-file', str(notes_file)]
                 + (['--prerelease'] if pkg.prerelease else ['--latest']))
    for step in steps:
        print('+ ' + ' '.join(step), flush=True)
        if not dry_run:
            subprocess.run(step, check=True)
    if not dry_run:
        print(f'published {pkg.tag}' + (' (pre-release)' if pkg.prerelease else '') +
              '. Rebuild and deploy the flasher site so it lists it (CRUCIBLE.md "Flasher page").')


def self_test():
    assert sidecar_ok('ab  crucible-v0.1.0.zip\n', 'crucible-v0.1.0.zip', 'ab')
    assert sidecar_ok('ab  x.zip\n', 'crucible-v0.1.0.zip', 'ab') is False
    assert sidecar_ok('ac  crucible-v0.1.0.zip\n', 'crucible-v0.1.0.zip', 'ab') is False
    tags = ['v0.1.0-beta.1', 'crucible-1-2-261127-1', 'v26.11', 'v0.1.0', 'v0.1.1', 'v0.2.0']
    assert previous_tag('v0.1.2', tags) == 'v0.1.1'
    assert previous_tag('v0.2.1', tags) == 'v0.2.0'
    assert previous_tag('v0.1.0', tags) is None

    assert radio_names([{'board': 'zz1'}, {'board': 'zz2'}, {'board': 'zz1'}], {'zz2'}) == ['zz1']
    assert radio_names([{'board': 'zz1'}]) == ['zz1']
    assert experimental_lines([{'board': 'zz1'}], [{'id': 'zz1', 'note': 'Hiss.'}, {'id': 'zz2', 'note': 'X.'}]) == [('zz1', 'Hiss.')]
    vs = [{'id': 'hs', 'board': 'zz1', 'title': 'Hot', 'note': 'N.'}, {'id': 'hs', 'board': 'zz2', 'title': 'Hot', 'note': 'N.'}]
    imgs = [{'board': 'zz1'}, {'board': 'zz1', 'variant': 'hs'}, {'board': 'zz2', 'variant': 'hs'}, {'board': 'zz3'}]
    assert variant_lines(imgs, vs) == [('Hot', 'N.', ['zz1', 'zz2'])]
    assert variant_lines(imgs, vs, {'zz2'}) == [('Hot', 'N.', ['zz1'])]
    assert variant_lines([{'board': 'zz1'}], vs) == []

    class Fake:
        tag, prerelease, commit = 'v0.1.1', True, '0123456789abcdef'
        build = {'upstream': 'fedcba9876543210'}

        def radios(self):
            return ['A', 'B']
    project = {'name': 'Crucible', 'flasher': 'https://f.invalid/', 'repo': 'https://github.com/o/r',
               'issues': 'https://github.com/o/r/issues'}
    text = notes(Fake(), project, 'v0.1.0', ['Merge pull request #1 from o/x'])
    assert text.startswith('Crucible v0.1.1: a test release.')
    assert '- Merge pull request #1 from o/x' in text and 'Changes since v0.1.0:' in text
    assert 'RadioFoundry fedcba98' in text and 'test release:' in text and 'not affiliated' in text
    assert 'GPL-3.0-or-later' in text and 'LICENSE-MIT' in text
    assert 'newer commit' not in text
    Fake.tag, Fake.prerelease = 'v0.1.0', False
    text = notes(Fake(), project, None, [])
    assert text.startswith('Crucible v0.1.0.\n') and 'Changes since' not in text and 'test release' not in text
    Fake.build = {'upstream': 'fedcba9876543210', 'upstream_main': 'aaaabbbbcccc', 'upstream_behind': 3}
    text = notes(Fake(), project, None, [])
    assert 'RadioFoundry main had 3 newer commits not included (main aaaabbbb at build time).' in text
    Fake.variants = lambda self: [('Hot', 'For a hotspot.', ['A', 'B'])]
    text = notes(Fake(), project, None, [])
    assert 'Hot image, for A, B: For a hotspot.' in text and 'pick Image > Hot' in text
    Fake.build = {'upstream': 'fedcba9876543210', 'upstream_main': 'fedcba9876543210', 'upstream_behind': 0}
    assert 'newer commit' not in notes(Fake(), project, None, [])
    assert 'EXPERIMENTAL' not in notes(Fake(), project, None, [])
    Fake.experimental = lambda self: [('B', 'Hiss.')]
    text = notes(Fake(), project, None, [])
    assert 'EXPERIMENTAL radios: they have known problems.' in text and '- B (EXPERIMENTAL): Hiss.' in text
    print('crucible release: package, tag and notes checks passed')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--self-test', action='store_true')
    ap.add_argument('action', nargs='?', choices=('notes', 'publish'))
    ap.add_argument('package', nargs='?', help='build/kf8s/<version>')
    ap.add_argument('--notes', help='the release notes (publish): edit the draft that "notes" prints')
    ap.add_argument('--dry-run', action='store_true', help='check and print the commands, change nothing')
    args = ap.parse_args()
    if args.self_test:
        self_test()
        return
    if not args.action or not args.package:
        ap.error('give an action and a package directory')
    project = crucible.config(ROOT)['project']
    pkg = Package(args.package)
    if args.action == 'notes':
        sys.stdout.write(draft(pkg, project))
        return
    if not args.notes:
        ap.error('publish needs --notes FILE: write the draft with "notes", read and edit it first')
    publish(pkg, project, Path(args.notes).resolve(), args.dry_run)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit('crucible release: ' + str(error))
