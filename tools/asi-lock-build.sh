#!/bin/bash
# core/tools/asi-lock-build.sh [release|selftest] -- core/tools/asi-build.sh of this game repo, one at a time across sessions, agents and both
# game repos (build.lock in the lock directory, exclusive; asi-lane.sh holds it shared while its games copy the plugin). Output to
# <BUILD>/build-<pid>.txt; prints the exit status and the error lines (the status is what counts).
case "$1" in iii|vc|sa) ASI_GAME=$1; shift;; esac
. "$(dirname "$0")/lib/roots.sh"
locks="${ASI_LOCKDIR:-/tmp/gta-coop-asi-locks}"; mkdir -p "$root/$BUILD" "$locks"; out="$root/$BUILD/build-$$.txt"
flock "$locks/build.lock" "$core/tools/asi-build.sh" "${@}" > "$out" 2>&1; r=$?
echo "build $r"; grep " error" "$out" | grep -v mismatched | head -20 | cut -c1-260; exit $r
