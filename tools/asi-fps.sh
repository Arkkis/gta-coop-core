#!/bin/bash
# core/tools/asi-fps.sh [-t s] [-n name] -- one game alone (new game, no link) for t seconds (default 90) under the current ASI_BASE/ASI_SKIP:
# prints the frame rates the plugin logged (every 300 frames). For a mod pack's cost.
. "$(dirname "$0")/lib/roots.sh"; t=90; name=fps
while [ $# -gt 0 ]; do case "$1" in -t) t=$2; shift 2;; -n) name=$2; shift 2;; *) break;; esac; done
"$core/tools/asi-run.sh" -t "$t" -n "$name" -d :$((140 + RANDOM % 20)) COOP_AUTOSTART=1 COOP_QUIET=1 COOP_SKIPINTRO=1 > /dev/null 2>&1
echo "${ASI_BASE:-base} skip=[${ASI_SKIP}]: $(grep -o -E 'frame [0-9]+, .*, [0-9.]+ fps' "$root/$SANDBOX/run/$name/coop-asi.log" | grep -o -E '[0-9.]+ fps' | tr '\n' ' ')"
