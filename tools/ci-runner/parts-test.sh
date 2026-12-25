#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 David Behnke
# tools/ci.sh's parts (launch, parts_wait, show): a part that fails, stops early, is killed or never ran fails by name,
# the output keeps its order, at most JOBS run at once, and an interrupt stops the run's own parts only.
#   tools/ci-runner/parts-test.sh     (tools/ci.sh runs it; the functions are read out of tools/ci.sh)
set -u
cd "$(dirname "$0")/../.." || exit 1
D=$(mktemp -d "${TMPDIR:-/tmp}/ci-parts.XXXXXX") || exit 1
trap 'rm -rf "$D"' EXIT
sed -n '/^ok()   {/,/^trap .stop_parts 143/p' tools/ci.sh > "$D/lib.sh"
n=0; fails=0
check() {	# WHAT COMMAND...
	what=$1; shift; n=$((n + 1))
	if "$@"; then echo "ok   $what"; else echo "FAIL $what"; fails=$((fails + 1)); fi
}
{ echo 'set -u; FAILED=""; SKIPPED=""; WARNED=""; OUT=$1; JOBS=$2; mkdir -p "$OUT"'; cat "$D/lib.sh"; } > "$D/head.sh"
has() { grep -qF -- "$2" "$1"; }
hasnt() { ! grep -qF -- "$2" "$1"; }

cat "$D/head.sh" - > "$D/a.sh" <<'EOF'
p_slow() { sleep 0.5; echo "a detail"; ok "slow passed"; }
p_fast() { ok "fast passed"; warn "a warning"; skip "a skip"; }
p_bad() { bad "one check"; bad "another check"; }
p_stops() { ok "began"; echo "$no_such_variable"; ok "went on"; }
p_killed() { ok "began too"; kill -9 "$(sh -c 'echo $PPID')"; sleep 1; ok "went on"; }
p_lost() { ok "lost"; }
parts_begin
for p in p_slow p_fast p_bad p_stops p_killed p_lost; do launch $p whole $p; done
launch cmd_ok true
launch cmd_bad false
parts_wait
rm "$OUT/part-p_lost.rc"
for p in p_slow p_fast p_bad p_stops p_killed p_lost p_never; do show $p; done
part_ok cmd_ok && ! part_ok cmd_bad && ! part_ok cmd_never && echo "commands told apart"
echo "FAILED:$FAILED"; echo "SKIPPED:$SKIPPED"; echo "WARNED:$WARNED"
EOF
for jobs in 1 4; do
	sh "$D/a.sh" "$D/out$jobs" "$jobs" > "$D/a.txt" 2>&1
	sed '1,/^FAILED:/d' "$D/a.txt" > "$D/sum.txt"
	check "JOBS=$jobs: reports in the order asked for, not the order they ended" \
		[ "$(grep -oE '(slow|fast) passed' "$D/a.txt" | tr '\n' ' ')" = "slow passed fast passed " ]
	check "JOBS=$jobs: a failed check" has "$D/sum.txt" "  one check"
	check "JOBS=$jobs: every failed check" has "$D/sum.txt" "  another check"
	check "JOBS=$jobs: a part that stops early" has "$D/sum.txt" "  p_stops: this part"
	check "JOBS=$jobs: a killed part" has "$D/sum.txt" "  p_killed: this part"
	check "JOBS=$jobs: a part without a result" has "$D/sum.txt" "  p_lost: this part"
	check "JOBS=$jobs: a part never started" has "$D/sum.txt" "  p_never: this part"
	check "JOBS=$jobs: good parts not blamed" hasnt "$D/sum.txt" "p_fast"
	check "JOBS=$jobs: skips and warnings kept" [ "$(grep -cE '^  a (skip|warning)$' "$D/sum.txt")" = 2 ]
	check "JOBS=$jobs: a command by its status" has "$D/a.txt" "commands told apart"
done

# each part counts the parts running beside it
cat "$D/head.sh" - > "$D/b.sh" <<'EOF'
p() { : > "$OUT/run.$1"; ls "$OUT" | grep -c '^run' >> "$OUT/seen"; sleep 0.2; rm "$OUT/run.$1"; }
parts_begin
for i in 1 2 3 4 5 6 7 8 9; do launch p$i p $i; done
parts_wait
sort -n "$OUT/seen" | tail -1
EOF
check "at most JOBS=3 parts at once" [ "$(sh "$D/b.sh" "$D/outb" 3)" -le 3 ]
check "JOBS=1 runs one after another" [ "$(sh "$D/b.sh" "$D/outc" 1)" = 1 ]

# a TERM: the part's own child ends too, a process of someone else goes on
sleep 30 & other=$!
cat "$D/head.sh" - > "$D/c.sh" <<'EOF'
p() { sh -c 'echo $$ > "$0"; sleep 30; echo late' "$OUT/child"; }
parts_begin; launch p p; parts_wait; echo "went on"
EOF
sh "$D/c.sh" "$D/outd" 2 > "$D/c.txt" 2>&1 & run=$!
i=0; while [ ! -s "$D/outd/child" ] && [ "$i" -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
child=$(cat "$D/outd/child")
kill -TERM "$run"; wait "$run"; rc=$?
i=0; while kill -0 "$child" 2>/dev/null && [ "$i" -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
gone() { ! kill -0 "$1" 2>/dev/null; }
check "a TERM ends the run with status 143" [ "$rc" = 143 ]
check "a TERM stops the part's own child" gone "$child"
check "a TERM leaves other processes" kill -0 "$other"
kill "$other"; wait "$other" 2> /dev/null
[ "$fails" = 0 ] || { echo "ci parts: $fails of $n checks failed"; sed 's/^/| /' "$D/a.txt"; exit 1; }
echo "ci parts: $n checks passed"
