#!/bin/bash
# core/tools/scn-repeat.sh [-j N] <rounds> <scenario>... -- runs the scenarios <rounds> times (core/tools/asi-scn.sh -j N, default 4) to
# find and study the flaky ones. Every failed run's verdict and logs are kept as <SANDBOX>/scn/repeat/<name>.<round>.out|.host.log|.guest.log
# (a later run of the scenario overwrites the usual ones); at the end one line per scenario: passes of rounds, and each failed check
# with how often it failed. Run it from a game repo; ASI_PLUGIN=<frozen copy> as for any batch.
. "$(dirname "$0")/lib/roots.sh"
j=4; [ "$1" = -j ] && { j=$2; shift 2; }
rounds=$1; shift
[ -n "$rounds" ] && [ $# -gt 0 ] || { echo "usage: scn-repeat.sh [-j N] <rounds> <scenario>..." >&2; exit 2; }
scn="$root/$SANDBOX/scn"; keep="$scn/repeat"; mkdir -p "$keep"
for s in "$@"; do rm -f "$keep/$s".*; done
for r in $(seq 1 "$rounds"); do
	"$core/tools/asi-scn.sh" -j "$j" "$@" > "$keep/round.log" 2>&1
	for s in "$@"; do
		if grep -q "^PASS $s\$" "$keep/round.log"; then
			echo pass >> "$keep/$s.tally"
		elif grep -q "^SKIP $s " "$keep/round.log"; then
			echo skip >> "$keep/$s.tally"
		else
			echo fail >> "$keep/$s.tally"
			for e in out host.log guest.log; do cp "$scn/$s.$e" "$keep/$s.$r.$e" 2> /dev/null; done
		fi
	done
	echo "round $r of $rounds: $(grep -c '^PASS' "$keep/round.log") of $# passed"
done
for s in "$@"; do
	printf '%-36s %s of %s\n' "$s" "$(grep -c pass "$keep/$s.tally")" "$rounds"
	cat "$keep/$s".*.out 2> /dev/null | grep -a '^  FAIL' | sed -E 's/\(seen [0-9]+,/(seen N,/; s/ [0-9.]+ (m|ms)\b/ N \1/g' | cut -c1-200 | sort | uniq -c | sort -rn
done
