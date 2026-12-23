#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
#
# Checks the ci-cap guard at the top of tools/ci.sh with a stub in place of the wrapper: the script must behave as
# before (exit status, output) whether the wrapper exists or not, and must go through the wrapper only when it should.
#   tools/ci_cap_guard_test.sh
# Runs `ci.sh --board nosuchboard`, which fails at once (exit 2). It touches no radio and no network, and writes only
# under a private RFOUNDRY_CI_OUT, never the checkout's build tree.
set -u
cd "$(dirname "$0")/.." || exit 2
T=$(mktemp -d "${TMPDIR:-/tmp}/ci-cap-guard.XXXXXX") || exit 2
trap 'rm -rf "$T"' EXIT
fail=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { printf 'FAIL %s\n' "$1"; fail=1; }

# The stub logs its arguments and runs the command, as the wrapper does.
cat > "$T/stub" <<'S'
#!/bin/sh
echo "$@" >> "$STUB_LOG"
CRUCIBLE_CI_CAPPED=1
export CRUCIBLE_CI_CAPPED
if [ -n "${STUB_SELF:-}" ]; then
	CRUCIBLE_CI_CAP_RUN=run-1
	CRUCIBLE_CI_CAP_SELF=$STUB_SELF
	export CRUCIBLE_CI_CAP_RUN CRUCIBLE_CI_CAP_SELF
fi
exec "$@"
S
chmod +x "$T/stub"
export STUB_LOG="$T/log"
unset CRUCIBLE_CI_CAPPED CRUCIBLE_CI_CAP CRUCIBLE_CI_CAP_BIN BASH_ENV ENV
RFOUNDRY_CI_OUT="$T/ci-out"
export RFOUNDRY_CI_OUT

# run <name> <expected exit> <expected stub calls> <command...>
check() {
	name=$1 want=$2 calls=$3
	shift 3
	: > "$STUB_LOG"
	"$@" > "$T/out" 2>&1
	got=$?
	n=$(wc -l < "$STUB_LOG" | tr -d ' ')
	if [ "$got" = "$want" ] && [ "$n" = "$calls" ] && grep -q 'unknown board nosuchboard' "$T/out"; then
		ok "$name"
	else
		bad "$name (exit $got want $want, stub calls $n want $calls)"
		sed 's/^/     /' "$T/out"
	fi
}

check "no wrapper: as before"            2 0 env CRUCIBLE_CI_CAP_BIN="$T/missing" sh tools/ci.sh --board nosuchboard
check "wrapper present: goes through it" 2 1 env CRUCIBLE_CI_CAP_BIN="$T/stub" sh tools/ci.sh --board nosuchboard
check "CRUCIBLE_CI_CAP=0 bypasses"       2 0 env CRUCIBLE_CI_CAP_BIN="$T/stub" CRUCIBLE_CI_CAP=0 sh tools/ci.sh --board nosuchboard
check "already capped: no second pass"   2 0 env CRUCIBLE_CI_CAP_BIN="$T/stub" CRUCIBLE_CI_CAPPED=1 sh tools/ci.sh --board nosuchboard
check "a directory is not a wrapper"     2 0 env CRUCIBLE_CI_CAP_BIN="$T" sh tools/ci.sh --board nosuchboard
check "unset HOME, no override"          2 0 env -u HOME -u CRUCIBLE_CI_CAP_BIN sh tools/ci.sh --board nosuchboard
check "executable run, not via sh"       2 1 env CRUCIBLE_CI_CAP_BIN="$T/stub" tools/ci.sh --board nosuchboard

check "BASH_ENV set: not repeated"        2 0 env CRUCIBLE_CI_CAP_BIN="$T/stub" BASH_ENV=/dev/null sh tools/ci.sh --board nosuchboard
check "ENV set: not repeated"             2 0 env CRUCIBLE_CI_CAP_BIN="$T/stub" ENV=/dev/null sh tools/ci.sh --board nosuchboard
if command -v bash >/dev/null 2>&1; then
	check "bash -o pipefail: not repeated" 2 0 env CRUCIBLE_CI_CAP_BIN="$T/stub" bash -o pipefail tools/ci.sh --board nosuchboard
	check "bash: wrapped"                  2 1 env CRUCIBLE_CI_CAP_BIN="$T/stub" bash tools/ci.sh --board nosuchboard
fi

check "ignored SIGPIPE: not wrapped"      2 0 env CRUCIBLE_CI_CAP_BIN="$T/stub" sh -c 'trap "" PIPE; exec sh tools/ci.sh --board nosuchboard'
check "ignored SIGXFSZ: not wrapped"      2 0 env CRUCIBLE_CI_CAP_BIN="$T/stub" sh -c 'trap "" XFSZ; exec sh tools/ci.sh --board nosuchboard'

# the exit trap notes the end of a run that finishes by itself, through the wrapper's own path, and never changes the status
printf '#!/bin/sh\necho "$@" >> "%s/end.log"\n' "$T" > "$T/self-ok"
printf '#!/bin/sh\necho "$@" >> "%s/end.log"\nexit 9\n' "$T" > "$T/self-fail"
chmod +x "$T/self-ok" "$T/self-fail"
quick="--steps similarity"  # finishes in a fraction of a second: no step but a skipped scan
endcheck() { # endcheck <name> <expected end.log> <env...>
	name=$1 want=$2
	shift 2
	: > "$T/end.log"
	"$@" sh tools/ci.sh $quick > "$T/out" 2>&1
	got=$?
	if [ "$got" = 0 ] && [ "$(cat "$T/end.log")" = "$want" ]; then ok "$name"; else bad "$name (exit $got, end.log: $(cat "$T/end.log"))"; fi
}
endcheck "end trap: run and status written"  "--end run-1 0" env CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/self-ok"
endcheck "end trap fails: status kept"        "--end run-1 0" env CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/self-fail"
endcheck "end trap missing: status kept"      ""              env CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/nonexistent"
endcheck "no run id: no end call"             ""              env CRUCIBLE_CI_CAP_BIN="$T/missing" CRUCIBLE_CI_CAP_SELF="$T/self-ok"
: > "$T/end.log"
check "early exit: status kept, no end"   2 1 env CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/self-ok" sh tools/ci.sh --board nosuchboard
[ ! -s "$T/end.log" ] && ok "early exit: no end record" || bad "end written for an early exit ($(cat "$T/end.log"))"

# a cancelled run has no end record, whatever status the shell's trap sees: signal the script while a step runs
mkdir "$T/shim"
printf '#!/bin/sh\ncase "$*" in *similarity_scan*) echo up > "%s/up"; sleep 6; exit 1 ;; esac\nexec %s "$@"\n' "$T" "$(command -v python3)" > "$T/shim/python3"
chmod +x "$T/shim/python3"
for sig in TERM HUP PIPE; do
	: > "$T/end.log"; rm -f "$T/up"
	env PATH="$T/shim:$PATH" CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/self-ok" RFOUNDRY_SIMILARITY_REFS=x \
		sh tools/ci.sh $quick > /dev/null 2>&1 &
	pid=$!
	n=0
	while [ ! -f "$T/up" ] && [ $n -lt 100 ]; do sleep 0.1; n=$((n + 1)); done
	kill -$sig "$pid" 2> /dev/null   # our own background job
	wait "$pid" 2> /dev/null
	if [ -f "$T/up" ] && [ ! -s "$T/end.log" ]; then ok "cancelled by $sig: no end record"; else bad "cancelled by $sig ($(cat "$T/end.log"))"; fi
done

# INT and QUIT: a background job of this script has them ignored, and a shell waits for a child that survives them, so a
# small Python launcher sends them to the whole group, as a terminal does
for sig in INT QUIT; do
	: > "$T/end.log"; rm -f "$T/up"
	if env PATH="$T/shim:$PATH" CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/self-ok" RFOUNDRY_SIMILARITY_REFS=x python3 -I -c '
import os, signal, subprocess, sys, time
sig = getattr(signal, "SIG" + sys.argv[1])
def reset():
    signal.signal(signal.SIGINT, signal.SIG_DFL)
    signal.signal(signal.SIGQUIT, signal.SIG_DFL)
p = subprocess.Popen(["sh", "tools/ci.sh", "--steps", "similarity"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, preexec_fn=reset, start_new_session=True)
for _ in range(100):
    if os.path.exists(sys.argv[2]):
        break
    time.sleep(0.1)
os.killpg(p.pid, sig)  # a terminal sends it to the whole group
p.wait()
sys.exit(0 if os.path.exists(sys.argv[2]) and p.returncode == -sig else 1)
' "$sig" "$T/up" && [ ! -s "$T/end.log" ]; then ok "cancelled by $sig: no end record"; else bad "cancelled by $sig ($(cat "$T/end.log"))"; fi
done

# python3 missing: the wrapper cannot run, so the script runs as it always did
mkdir "$T/nopy"
for t in dirname env sh cat grep sed tr wc uname; do
	p=$(command -v "$t") && ln -s "$p" "$T/nopy/$t"
done
check "no python3: as before"            2 0 env PATH="$T/nopy" CRUCIBLE_CI_CAP_BIN="$T/stub" /bin/sh tools/ci.sh --board nosuchboard

# the wrapper's shell gets the caller's options (sh -e)
: > "$STUB_LOG"
CRUCIBLE_CI_CAP_BIN="$T/stub" sh -e tools/ci.sh --board nosuchboard > /dev/null 2>&1
if grep -q -- ' -e[a-zA-Z]* tools/ci.sh' "$STUB_LOG" || grep -q -- ' -e tools/ci.sh' "$STUB_LOG"; then
	ok "sh -e reaches the wrapped run"
else
	bad "sh -e reaches the wrapped run ($(cat "$STUB_LOG"))"
fi

# exit status and output are the same with and without the wrapper
CRUCIBLE_CI_CAP_BIN="$T/missing" sh tools/ci.sh --board nosuchboard > "$T/a" 2>&1; a=$?
CRUCIBLE_CI_CAP_BIN="$T/stub" sh tools/ci.sh --board nosuchboard > "$T/b" 2>&1; b=$?
if [ "$a" = "$b" ] && cmp -s "$T/a" "$T/b"; then ok "same status and output with and without"; else bad "status/output differ ($a vs $b)"; fi

[ "$fail" = 0 ] && echo "ci_cap_guard_test: all passed"
exit "$fail"
