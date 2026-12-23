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

# the exit trap notes the end of the run through the wrapper's own path, and never changes the status
printf '#!/bin/sh\necho "$@" >> "%s/end.log"\n' "$T" > "$T/self-ok"
printf '#!/bin/sh\necho "$@" >> "%s/end.log"\nexit 9\n' "$T" > "$T/self-fail"
chmod +x "$T/self-ok" "$T/self-fail"
: > "$T/end.log"
check "end trap: status kept"             2 1 env CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/self-ok" sh tools/ci.sh --board nosuchboard
if [ "$(cat "$T/end.log")" = "--end run-1 2" ]; then ok "end trap: called with the run and the status"; else bad "end trap call ($(cat "$T/end.log"))"; fi
check "end trap fails: status kept"       2 1 env CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/self-fail" sh tools/ci.sh --board nosuchboard
check "end trap missing: status kept"     2 1 env CRUCIBLE_CI_CAP_BIN="$T/stub" STUB_SELF="$T/nonexistent" sh tools/ci.sh --board nosuchboard
: > "$T/end.log"
check "no run id: no end call"            2 0 env CRUCIBLE_CI_CAP_BIN="$T/missing" CRUCIBLE_CI_CAP_SELF="$T/self-ok" sh tools/ci.sh --board nosuchboard
[ ! -s "$T/end.log" ] && ok "no run id: nothing written" || bad "end called without a run id"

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
