#!/bin/bash
# core/tools/asi-pair.sh [-s slot] [-t seconds] [-p port] [-h "VAR=value ..."] [-g "VAR=value ..."] [-d 'side:regex[#N];...'] [VAR=value ...] -- two original games with the ASI, a host and a guest joining it on this
# machine (core/tools/asi-run.sh twice: names host and join, displays :97 and :98, port 27046 unless -p). The variables go to both, -h's to the host only, -g's to the guest only (as asi-scn.sh's RUN; they come after COOP_AUTO, so a scenario can set its own: fkeys_join).
# -d: done when every side:regex (host or guest log; #N: at least N lines) has been printed: both games stop 1 s later instead of at -t.
# Logs: <SANDBOX>/run/host/coop-asi.log and <SANDBOX>/run/join/coop-asi.log (gameasi/ or gameasivc/, game.env); prints the last lines of each.
# ASI_EXTRA (asi-run.sh) goes to both games; ASI_HEXTRA / ASI_GEXTRA: more files for the host's / the guest's alone (an extra on one side).
# -s N (1..): a second pair beside the first: names hostN and joinN, displays :97+2N and :98+2N, port 27046+2N (asi-scn.sh -j).
. "$(dirname "$0")/lib/roots.sh"; ga="$root/$SANDBOX"; t=90; port=; slot=; env=(); henv=(); genv=(); done_re=
while [ $# -gt 0 ]; do case "$1" in -s) slot=$2; shift 2;; -t) t=$2; shift 2;; -p) port=$2; shift 2;; -h) henv=($2); shift 2;; -d) done_re=$2; shift 2;; -g) genv=($2); shift 2;; *) env+=("$1"); shift;; esac; done
H=host$slot; J=join$slot; n=${slot:-0}; port=${port:-$((27046 + 2*n))}; mkdir -p "$ga/run/$H" "$ga/run/$J"
base=(COOP_AUTOSTART=1 COOP_FORCE=1 COOP_QUIET=1 COOP_AUDIT=1 COOP_NOMOUSE=1 COOP_PORT=$port "${env[@]}")
hside=(COOP_AUTO=host); gside=(COOP_AUTO=join)
if [ -n "$ASI_MENU" ]; then	# ASI_MENU=1 (asi-scn.sh RUN -m menu): a new game through the co-op menu start, as asi-run.sh -m menu: host, and a guest joining 127.0.0.1
	base=(COOP_QUIET=1 COOP_AUDIT=1 COOP_NOMOUSE=1 COOP_PORT=$port "${env[@]}"); hside=(COOP_MENUSTART=1); gside=(COOP_MENUSTART=3 COOP_TYPE=127.0.0.1)
fi
: > "$ga/run/$H/coop-asi.log" 2> /dev/null; t0=$EPOCHREALTIME; how=limit; : > "$ga/run/$J/coop-asi.log" 2> /dev/null	# -d reads them from the first second: not the last run's
ASI_EXTRA="$ASI_EXTRA $ASI_HEXTRA" "$core/tools/asi-run.sh" -t "$t" -n $H -d :$((97 + 2*n)) "${base[@]}" "${hside[@]}" "${henv[@]}" > /dev/null 2>&1 &
sleep "${ASI_GUESTDELAY:-0.3}"	# the guest joins once its own world has settled, by then the host is up (its join retries); 2 s here once
[ -z "$ASI_SOLO" ] && ASI_EXTRA="$ASI_EXTRA $ASI_GEXTRA" "$core/tools/asi-run.sh" -t "$((t - 2))" -n $J -d :$((98 + 2*n)) "${base[@]}" "${gside[@]}" "${genv[@]}" > /dev/null 2>&1 &	# ASI_SOLO=1 (asi-scn.sh RUN -s): the host alone, nobody joins
if [ -n "$done_re" ]; then	# poll the logs four times a second; when every pattern has its lines, stop both games (their Wine servers)
	log(){ [ "$1" = host ] && echo "$ga/run/$H/coop-asi.log" || echo "$ga/run/$J/coop-asi.log"; }
	for ((i = 0; i < t*4; i++)); do
		sleep 0.25; ok=1
		while IFS= read -r -d ';' c; do
			c=${c//$'\n'/}; [ -z "$c" ] && continue; side=${c%%:*}; re=${c#*:}; n=1
			case "$re" in *'#'[0-9]*) n=${re##*#}; re=${re%#*};; esac
			[ "$(grep -cE "$re" "$(log "$side")" 2> /dev/null)" -ge "$n" ] 2> /dev/null || ok=0
		done <<< "$done_re;"
		grep -q "\[COOP\] CRASH" "$(log host)" "$(log guest)" 2> /dev/null && ok=1	# a crashed game prints nothing more
		[ $ok = 1 ] && { how=done; sleep 1; for w in $H $J; do WINEPREFIX="$ga/wine-$w" wineserver -k 2> /dev/null; done; break; }
	done
fi
wait
echo "$(awk -v a="$t0" -v b="$EPOCHREALTIME" 'BEGIN { printf "%.1f", b - a }') $how" > "$ga/run/$H/pair-time"	# wall seconds of the pair and how it ended (done: every -d line seen; limit: -t ran out): asi-scn.sh keeps them in scn/times.tsv
for s in $H $J; do echo "== $s"; grep -v "^\[COOP\] frame \|test: game state" "$ga/run/$s/coop-asi.log" | tail -${ASI_TAIL:-25} | cut -c1-230; done
