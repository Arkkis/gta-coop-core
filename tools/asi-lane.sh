#!/bin/bash
# core/tools/asi-lane.sh <scenario>... -- core/tools/asi-scn.sh in whichever of the two test lanes is free (lane0.lock, lane1.lock in the
# lock directory ASI_LOCKDIR, default /tmp/gta-coop-asi-locks, one for both game repos: never more than two pairs of games on the machine,
# whoever starts them), waiting for one. No build replaces the plugin while a pair copies it.
. "$(dirname "$0")/lib/roots.sh"; locks="${ASI_LOCKDIR:-/tmp/gta-coop-asi-locks}"; mkdir -p "$locks"
while :; do
	for l in 0 1; do
		exec 9> "$locks/lane$l.lock"
		if flock -n 9; then
			for s in "$@"; do
				flock -s "$locks/build.lock" sleep 10 &	# the pair copies the plugin in its first seconds
				sleep 1; ASI_LANEHELD=1 ASI_SLOT=$([ $l = 0 ] || echo $l) "$core/tools/asi-scn.sh" "$s" | grep -v "^\["
			done
			exit 0
		fi
	done
	sleep 5
done
