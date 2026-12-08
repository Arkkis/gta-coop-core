#!/bin/bash
# core/tools/asi-scn.sh [-j N] <scenario>... -- scenarios against the plugin of the game repo this core sits in, in two original games
# (core/tools/asi-pair.sh), one pair at a time. The scenarios: core/tools/scenarios.sh (those both games run) and the game repo's own
# tools/scenarios.sh (that game's only; it sources its tools/missions/ and the rest). The scenario text and its checks (EXPECT, REJECT, ...)
# are core/tools/scn-lib.sh's, with the game repo's tools/scn-game.sh after it if there (Vice City: MAPC/MAPE, the III spots and names
# turned into its own); only RUN is this script's: the RUN options it understands are -t, -d, -h, -g and -f (the flat test spot).
# Logs and verdicts: <SANDBOX>/scn/<name>.host.log, .guest.log, .out; `asi-scn.sh status` prints the last verdict of each. -j N: N pairs
# at once (lanes of asi-pair.sh -s; the scenarios dealt round robin), each lane printing its verdicts as they come. The game repo's
# tools/asi-na.txt lists the checks that do not apply to the original game (printed as n/a, not counted); a scenario's COOP_DENSITY (host,guest)
# is the 4th column of its row in scn-tags.tsv.
. "$(dirname "$0")/lib/roots.sh"	# core, root, game and game.env: the sandbox, the flat spot, START_ENV
cgame=$SANDBOX; gkey=$game; na="$root/tools/asi-na.txt"	# gkey: the scenarios' gates (VCONLY, IIIONLY) and per-game branches
flath=$FLATH; flatg=$FLATG	# the flat spot, as asi-pair.sh -f
mkdir -p "$root/$cgame/scn"; touch "$na"
if [ "$1" = status ]; then for f in "$root/$cgame/scn"/*.out; do [ -e "$f" ] && printf "%-28s %s\n" "$(basename "$f" .out)" "$(tail -1 "$f")"; done; exit 0; fi
HIST(){ :; }; CPUS(){ :; }; SHOT(){ :; }
. "$core/tools/scn-lib.sh"	# MAPC, LOG, MAPE, FAIL, VERDICT, NA, EXPECT, REJECT, REJECTAFTER, WALLDIFF, PAIRDIFF, MEDIAN, MAXCMP, NEARCMP
[ -f "$root/tools/scn-game.sh" ] && . "$root/tools/scn-game.sh"	# the game's own MAPC/MAPE (VC: the suite's III spots -> its own)
# checks of things the original game cannot show: the game repo's tools/asi-na.txt, one per line, scenario<TAB>regex<TAB>reason; EXPECT, REJECT
# and MEDIAN of scn-lib.sh ask NA (prefix of the printed check, side, the check's regex as the scenario wrote it) and skip a listed one
NA(){ local why; why=$(R="$3" awk -F'\t' -v s="$cur" '$1 == s && $2 == ENVIRON["R"] { print $3 }' "$na"); [ -n "$why" ] && echo "  n/a  $2: $1$3 ($why)"; }
# the density a scenario was written for (COOP_DENSITY, "host,guest"): the 4th column of its row in core/tools/scn-tags.tsv or the game repo's (street-life counts)
DENSITY(){ awk -F'\t' -v s="$cur" '/^#/ { next } $1 == s && $4 != "" { d = $4 } END { if (d != "") print d }' "$core/tools/scn-tags.tsv" "$root/tools/scn-tags.tsv" 2> /dev/null; }
RUN(){
	local a=() x; for x in "$@"; do a+=("$(MAPC "$x")"); done; set -- "${a[@]}"	# the tree's own spots (VC)
	local t=60 henv="" genv="" done_re="" flat=0 menu="" o OPTIND=1
	while getopts t:m:b:h:g:d:f o; do case $o in d) done_re=$OPTARG;; f) flat=1;; m) [ "$OPTARG" = menu ] && menu=1;; t) t=$OPTARG;; h) henv=$OPTARG;; g) genv=$OPTARG;; esac; done
	henv="COOP_TELEPORT=$flath COOP_TELEPORT_AT=entered $henv"; genv="COOP_TELEPORT=$flatg COOP_TELEPORT_AT=entered $genv"	# the flat spot, as asi-pair.sh -f
	[ -n "$START_ENV" ] && { henv="$START_ENV $henv"; genv="$START_ENV $genv"; }	# game.env's START_ENV (VC starts on the intro mission seated in Ken's car: both sides drop it, as the other runners do)
	local dens; dens=$(DENSITY); [ -n "$dens" ] && henv="COOP_DENSITY=$dens $henv"	# street-life counts: the density the street-life checks were written for
	done_re=$(printf %s "$done_re" | tr ';' '\n' | grep -v 'frame dumped' | paste -sd';')	# SHOT is nothing here: no frame is dumped, a -d waiting for one ran to -t
	henv="$henv $ASI_HENV"; genv="$genv $ASI_GENV"	# ASI_HENV/ASI_GENV: more variables for every run's host/guest (a trace: ASI_HENV=COOP_SCRIPTTRACE=1)
	[ "$COOP_SETFPS" = none ] && unset COOP_SETFPS; ASI_MENU=$menu "$core/tools/asi-pair.sh" ${ASI_SLOT:+-s $ASI_SLOT} -t $((t + 30)) ${done_re:+-d "$done_re"} -h "$henv" -g "$genv" COOP_SKIPINTRO=1 > /dev/null 2>&1	# +30: Wine's start and the load come out of the scenario's time
	local pt pl; pt=$(cat "$root/$cgame/run/host$ASI_SLOT/pair-time" 2> /dev/null); pl=$(grep -aoE 'both players placed .*, ([0-9]+) ms after the process started' "$root/$cgame/run/host$ASI_SLOT/coop-asi.log" | grep -oE '[0-9]+ ms after' | cut -d' ' -f1)
	printf '%s\t%s\t%s\t%s\t%s\n' "$(date +%F\ %T)" "$cur" "${pt% *}" "${pt#* }" "${pl:--}" >> "$root/$cgame/scn/times.tsv"	# date, scenario, wall seconds of this RUN, done|limit, ms from the host's start to both players placed
	cp "$root/$cgame/run/host$ASI_SLOT/coop-asi.log" "$(LOG host)"; cp "$root/$cgame/run/join$ASI_SLOT/coop-asi.log" "$(LOG guest)"
	local nolink; declare -f scn_$cur | grep -q 'REJECT host "\\\[COOP\\\] linked"' && nolink=1	# a scenario where nothing may link (a refused join) is never placed
	local s; for s in host guest; do
		grep -q "\[COOP\] CRASH" "$(LOG $s)" && {
			FAIL "$s crashed: $(grep -m1 "\[COOP\] CRASH" "$(LOG $s)" | cut -c1-200)"
			"$core/tools/asi-sym.py" "$(grep -m1 "\[COOP\] CRASH" "$(LOG $s)")" | head -6 | sed 's/^/       /'
		}
		[ -z "$nolink" ] && { grep -q "both players placed" "$(LOG $s)" || FAIL "$s: the players were never placed"; }
	done
	local heal; heal=$(grep -hoE "\[COOP\] (seated avatar adrift|seated avatar was in state [0-9]+, sat back down|avatar adrift on foot|player swap leaked|guest stuck landing)" "$(LOG host)" "$(LOG guest)" | sort | uniq -c)
	[ -n "$heal" ] && [ -z "$HEALS_OK" ] && { FAIL "a heal fired:"; echo "$heal" | sed 's/^/       /'; }
	local nb; nb=$(grep -h "^not built: " "$(LOG host)" "$(LOG guest)" | sort -u | cut -c12- | tr '\n' ',' | sed 's/,$//; s/,/, /g'); [ -n "$nb" ] && echo "  not built, reached: $nb"
}
# KEEPUSERFILES: copies both sides' saves and guest profile of the last RUN to <sandbox>/scn/keep-<scenario>/host|join and prints that directory;
# the scenario's next RUN starts from them: local -x COOP_USERFILES_FROM=$(KEEPUSERFILES) (asi-run.sh copies <dir>/host|join into the game's User Files)
KEEPUSERFILES(){ local k="$root/$cgame/scn/keep-$cur" s uf=$USERFILES; rm -rf "${k:?}"; for s in host join; do mkdir -p "$k/$s"; cp -r "$root/$cgame/wine-$s$ASI_SLOT/drive_c/users/$USER/Documents/$uf"/. "$k/$s/"; [ -f "$root/$cgame/run/$s$ASI_SLOT/coopguest.sav" ] && cp "$root/$cgame/run/$s$ASI_SLOT/coopguest.sav" "$k/$s/"; done; echo "$k"; }
PLAY(){	# the scenario $cur, its verdict lines and the last line, PASS <name> or FAIL <name> (<number of failed checks>): what status and scn-select.py read
	echo "== $cur"
	if declare -F scn_$cur > /dev/null; then scn_$cur; else echo "  FAIL no scenario scn_$cur in core/tools/scenarios.sh or tools/scenarios.sh"; fails=1; fi
	[ $fails = 0 ] && echo "PASS $cur" || echo "FAIL $cur ($fails)"
}
. "$core/tools/scenarios.sh"	# the scenarios both games run
. "$root/tools/scenarios.sh"	# this game's own (and its missions)
if [ "$1" = -j ]; then	# lanes: this script again, one per slot
	j=$2; shift 2
	for ((l = 0; l < j; l++)); do
		lane=(); i=0; for a in "$@"; do [ $((i++ % j)) = $l ] && lane+=("$a"); done
		[ ${#lane[@]} = 0 ] || { ASI_SLOT=$([ $l = 0 ] || echo $l) "$0" "${lane[@]}" | grep --line-buffered -v "^\[" & sleep 3; }
	done
	wait; n=0; for a in "$@"; do grep -q "^PASS " "$root/$cgame/scn/${a#scn_}.out" && n=$((n+1)); done
	echo "$n of $# passed"; exit 0
fi
total=0; bad=0
for cur in "$@"; do
	cur=${cur#scn_}; fails=0; total=$((total+1))
	PLAY > "$root/$cgame/scn/$cur.out" 2>&1; cat "$root/$cgame/scn/$cur.out"
	grep -q "^PASS " "$root/$cgame/scn/$cur.out" || bad=$((bad+1))
	echo "[$total/$#] $((total - bad)) passed, $bad failed"
done
