#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
"""Crucible's CI in one command: tools/ci.sh for the Arm boards and every other step, and the C-SKY boards' firmware
in the toolchain container (tools/docker/csky-toolchain/run.sh), side by side, each in its own build tree
(build/ci and build/ci-csky, RFOUNDRY_CI_OUT). About half the time of running them one after the other.

    python3 tools/crucible_ci.py                    the release gate: every step, every board in crucible.toml
    python3 tools/crucible_ci.py --quick            default and maximal builds only
    python3 tools/crucible_ci.py --board dm32,md9600 --steps firmware   a fix PR: the full matrix of the boards it touches
    python3 tools/crucible_ci.py --dry-run ...      print the two commands, run nothing

Other tools/ci.sh options pass through. The Arm run goes through uv with pytest, pyserial and numpy (the HIL steps
need them) unless --no-uv; put the Arm toolchain on PATH first. The run fails unless both runs pass AND each board
selected has its "ci: ok <board> default" (or a variant) line: a run whose toolchain is missing skips its boards and
still says "all checks passed". Logs: build/crucible-ci/arm.log and csky.log. CRUCIBLE.md "CI" says when to run what.
"""
import os
import re
import subprocess
import sys
import tomllib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSKY_PLATFORM = 'hrc7000'
LOGS = 'build/crucible-ci'


def radios(root=ROOT):
    with open(os.path.join(root, 'crucible.toml'), 'rb') as f:
        t = tomllib.load(f)
    return list(t['radios']['boards']) + [h['board'] for h in t.get('hidden', []) if 'board' in h]


def platform(board, root=ROOT, depth=0):
    """The board's PLATFORM from its board.mk, following an include of another board's (the DM-36's is the DM-32's)."""
    with open(os.path.join(root, 'boards', board, 'board.mk')) as f:
        text = f.read()
    m = re.search(r'^\s*PLATFORM\s*:?=\s*(\S+)', text, re.MULTILINE)
    if m:
        return m.group(1)
    inc = re.search(r'^\s*include\s+boards/([\w-]+)/board\.mk', text, re.MULTILINE)
    return platform(inc.group(1), root, depth + 1) if inc and depth < 4 else ''


def ci_steps(root=ROOT):
    """tools/ci.sh's default steps (its STEPS= line)."""
    with open(os.path.join(root, 'tools', 'ci.sh')) as f:
        return re.search(r'^STEPS="([^"]+)"', f.read(), re.MULTILINE).group(1).split(',')


def split_args(argv):
    """(boards or None, steps or None, the other ci.sh args, dry_run, no_uv) from this tool's arguments."""
    boards = steps = None
    rest, dry, no_uv = [], False, False
    i = 0
    while i < len(argv):
        a = argv[i]
        if a in ('--board', '--steps') and i + 1 < len(argv):
            v = [x for x in argv[i + 1].split(',') if x]
            if a == '--board':
                boards = (boards or []) + v
            else:
                steps = v
            i += 2
            continue
        if a == '--dry-run':
            dry = True
        elif a == '--no-uv':
            no_uv = True
        else:
            rest.append(a)
        i += 1
    return boards, steps, rest, dry, no_uv


def plan(boards, steps, rest, all_boards, platform_of, no_uv=False):
    """The commands to run: [(name, argv, env extra, the boards it must report ok)]."""
    sel = boards if boards is not None else all_boards
    unknown = [b for b in sel if b not in all_boards]
    if unknown:
        raise ValueError('not a Crucible radio: ' + ','.join(unknown))
    firmware = steps is None or 'firmware' in steps
    csky = [b for b in sel if platform_of(b) == CSKY_PLATFORM] if firmware else []
    arm = [b for b in sel if b not in csky]
    runs = []
    arm_steps = steps
    if csky and not arm:
        # C-SKY boards only: the native run keeps the other steps and leaves firmware to the container
        arm_steps = [s for s in (steps or ci_steps()) if s != 'firmware']
    if arm or arm_steps:
        cmd = ['tools/ci.sh'] + rest
        if arm and (boards is not None or csky):
            cmd += ['--board', ','.join(arm)]
        if arm_steps is not None:
            cmd += ['--steps', ','.join(arm_steps)]
        if not no_uv:
            cmd = ['uv', 'run', '--no-project', '--with', 'pytest', '--with', 'pyserial', '--with', 'numpy'] + cmd
        runs.append(('arm', cmd, {}, arm if firmware and (arm_steps is None or 'firmware' in arm_steps) else []))
    if csky:
        inner = ' '.join(['RFOUNDRY_CI_OUT=build/ci-csky', 'tools/ci.sh', '--steps', 'firmware', '--board',
                  ','.join(csky)] + [a for a in rest if a in ('--quick', '--matrix')])
        runs.append(('csky', ['tools/docker/csky-toolchain/run.sh', 'sh', '-c', inner], {}, csky))
    return runs


def missing_ok(log_text, boards):
    """The boards with no "ci: ok <board> <config>:" line in the log."""
    return [b for b in boards if not re.search(r'^ci: ok +' + re.escape(b) + r' \S+:', log_text, re.MULTILINE)]


def run(argv):
    boards, steps, rest, dry, no_uv = split_args(argv)
    try:
        runs = plan(boards, steps, rest, radios(), platform, no_uv)
    except ValueError as e:
        print('crucible ci: ' + str(e), file=sys.stderr)
        return 2
    for name, cmd, _, _ in runs:
        print(f'crucible ci: {name}: ' + ' '.join(cmd))
    if dry:
        return 0
    os.makedirs(os.path.join(ROOT, LOGS), exist_ok=True)
    procs = []
    for name, cmd, extra, want in runs:
        log = open(os.path.join(ROOT, LOGS, name + '.log'), 'w')
        procs.append((name, subprocess.Popen(cmd, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT,
                             env={**os.environ, **extra}), log, want))
    bad = False
    for name, p, log, want in procs:
        code = p.wait()
        log.close()
        with open(log.name) as f:
            text = f.read()
        for line in text.splitlines():
            if line.startswith(('ci: FAIL', 'ci: all checks passed')):
                print(f'{name}: {line[:200]}')
        lost = missing_ok(text, want)
        if lost:
            print(f'{name}: FAIL no ok line for ' + ','.join(lost) + ' (toolchain missing?)')
        print(f'crucible ci: {name}: exit {code}, log {LOGS}/{name}.log')
        bad = bad or code != 0 or bool(lost)
    print('crucible ci: ' + ('FAILED' if bad else 'all runs passed'))
    return 1 if bad else 0


def self_test():
    plat = {'db25d': 'hrc7000', 'dm32': 'hrc7000', 'dm1701': 'stm32f4', 'md9600': 'stm32f4'}.get
    allb = ['db25d', 'dm1701', 'dm32', 'md9600']
    r = plan(None, None, [], allb, plat, no_uv=True)
    assert [x[0] for x in r] == ['arm', 'csky'], r
    assert r[0][1] == ['tools/ci.sh', '--board', 'dm1701,md9600'] and r[0][3] == ['dm1701', 'md9600'], r[0]
    assert 'db25d,dm32' in r[1][1][-1] and r[1][3] == ['db25d', 'dm32'], r[1]
    r = plan(['md9600'], ['firmware'], ['--quick'], allb, plat, no_uv=True)
    assert len(r) == 1 and r[0][1] == ['tools/ci.sh', '--quick', '--board', 'md9600', '--steps', 'firmware'], r
    r = plan(['dm32'], ['firmware'], [], allb, plat, no_uv=True)
    assert [x[0] for x in r] == ['csky'] and r[0][3] == ['dm32'], r
    r = plan(['dm32'], None, ['--quick'], allb, plat, no_uv=True)
    assert [x[0] for x in r] == ['arm', 'csky'] and 'firmware' not in r[0][1][-1] and r[0][3] == [], r
    assert '--quick' in r[1][1][-1]
    r = plan(None, ['host', 'python'], [], allb, plat, no_uv=True)
    assert len(r) == 1 and r[0][1] == ['tools/ci.sh', '--steps', 'host,python'] and r[0][3] == [], r
    assert plan(None, None, [], allb, plat)[0][1][:2] == ['uv', 'run']
    try:
        plan(['x9'], None, [], allb, plat)
        raise AssertionError('unknown board accepted')
    except ValueError:
        pass
    assert split_args(['--board', 'a,b', '--quick', '--dry-run', '--steps', 'firmware']) == \
        (['a', 'b'], ['firmware'], ['--quick'], True, False)
    log = 'ci: ok    dm32 default: 1 bytes\nci: skip  db25d: no csky-elf-gcc\n'
    assert missing_ok(log, ['dm32', 'db25d']) == ['db25d']
    assert all(platform(b) for b in radios())
    print('crucible ci: plan, arguments and ok-line checks passed')
    return 0


if __name__ == '__main__':
    sys.exit(self_test() if sys.argv[1:] == ['--self-test'] else run(sys.argv[1:]))
