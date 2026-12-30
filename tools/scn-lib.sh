# scn-lib.sh -- the scenario checks (LOG, MAPC, MAPE, EXPECT, REJECT, ...), sourced by core/tools/asi-scn.sh (then the game repo's tools/scn-game.sh, if any)
# The verdict lines are a contract (asi-scn.sh status, scn-select.py and the user read them): "  ok   <text>" and "  FAIL <text>" (a check that
# fails adds one to $fails), "  n/a  ..." for a check the original game cannot show (NA below, asi-scn.sh's). Every check prints through FAIL or VERDICT.
FAIL(){	# text: a failed check
	echo "  FAIL $1"; fails=$((fails+1))
}
VERDICT(){	# status text [failtext]: "  ok   text" when status is 0 (a test's $?), else "  FAIL failtext" (default: the same text)
	if [ "$1" -eq 0 ]; then echo "  ok   $2"; else FAIL "${3-$2}"; fi
}
NA(){	# prefix side regex: 0 after printing "  n/a  ..." when this scenario's check of that regex does not apply to the original game; none apply here (asi-scn.sh's own)
	return 1
}
MAPC(){	# per-game spots: the scenarios are written for the III harbour yard (x 1296..1312, y -880..-860, z 15); a game repo whose spots differ redefines MAPC in its tools/scn-game.sh (Vice City: the Ocean Beach car park)
	printf %s "$1"
}
LOG(){ local d=${scndir:-$root/$cgame/scn}; [ "$1" = host ] && echo "$d/$cur.host.log" || echo "$d/$cur.guest.log"; }	# scndir: asi-scn.sh's, scn/tmp for a throw-away scenario
MAPE(){	# per-game patterns for EXPECT/REJECT/MEDIAN/MAXCMP: what the scenarios expect to read in a log, in III names, numbers and places; a game repo redefines MAPE in its tools/scn-game.sh (Vice City)
	printf %s "$1"
}
EXPECT(){	# side regex [min count]
	NA "" "$1" "$2" && return
	set -- "$1" "$(MAPE "$2")" "${@:3}"
	local n; n=$(grep -cE "$2" "$(LOG "$1")"); local want=${3:-1}
	[ "$n" -ge "$want" ]; VERDICT $? "$1: $2 ($n)" "$1: $2 (seen $n, want >= $want)"
}
HUDSAME(){	# every snapshot of COOP_HUDEVERY (both sides) the same: tools/hud-diff.py (blips, markers, clock, counters, text; a difference counts when two snapshots running show it)
	local out; out=$("$core/tools/hud-diff.py" "$(LOG host)" "$(LOG guest)")
	local st=$?
	VERDICT $st "$(tail -1 <<< "$out")"
	[ $st -eq 0 ] || grep -v '^hud:' <<< "$out" | head -12 | sed 's/^/       /'
}
REJECT(){	# side regex
	NA "no " "$1" "$2" && return
	set -- "$1" "$(MAPE "$2")"
	local n; n=$(grep -cE "$2" "$(LOG "$1")")
	[ "$n" -eq 0 ]; local st=$?
	VERDICT $st "$1: no $2" "$1: $2 seen $n times"
	[ $st -eq 0 ] || grep -E "$2" "$(LOG "$1")" | head -3 | sed 's/^/       /'
}
REJECTAFTER(){	# side marker-regex N regex: no line matching regex after the Nth line matching marker-regex (a state to hold from some moment on, not from the start)
	local c; c=$(awk -v m="$2" -v n="$3" -v r="$4" '$0 ~ m {k++} k>=n && $0 ~ r {c++} END{print c+0}' "$(LOG "$1")")
	[ "$c" -eq 0 ]; VERDICT $? "$1: no $4 after the $3. $2" "$1: $4 seen $c times after the $3. $2"
}
ANIMSWEEP(){	# who (npc, hostplayer, guestplayer): tools/anim-sweep.py on both logs, every problem it prints counts as a failure
	local out; out=$(python3 -I "$core/tools/anim-sweep.py" "$(LOG host)" "$(LOG guest)" "$1")	# anim names: plugin-sdk's eAnimations.h of the game (ASI_GAME)
	local st=$?
	echo "$out" | sed 's/^/       /' | tail -40
	VERDICT $st "anim sweep $1"
}
ANIMMATCH(){	# who... (npc, hostplayer, guestplayer): COOP_ANIMWATCH=all on both sides, what one game shows the other has to (tools/anim-match.py)
	local out; out=$(GAME=$gkey python3 -I "$core/tools/anim-match.py" "$(LOG host)" "$(LOG guest)" "$@")
	local st=$?
	echo "$out" | sed 's/^/       /' | tail -40
	VERDICT $st "the same animations on both sides: $*"
}
WALLDIFF(){	# side1 regex1 side2 regex2 maxms: the first lines matching each ("... at wall N") are at most maxms apart
	local a b; a=$(grep -m1 -E "$2" "$(LOG "$1")" | grep -oE "wall [0-9]+" | cut -d' ' -f2); b=$(grep -m1 -E "$4" "$(LOG "$3")" | grep -oE "wall [0-9]+" | cut -d' ' -f2)
	if [ -z "$a" ] || [ -z "$b" ]; then FAIL "wall times: '$2' ($1) or '$4' ($3) missing"; return; fi
	local d=$((b - a)); local ad=${d#-}
	HIST "walldiff $1 '$2' / $3 '$4'" "$d"
	[ "$ad" -le "$5" ]; VERDICT $? "$3 '$4' is $d ms after $1 '$2' (max $5)"
}
PAIRDIFF(){	# side1 regex1 side2 regex2 maxmedian: the k-th "... at wall N" line of each side are one event (host change, guest apply): the median of the differences must be at most maxmedian ms; HIST keeps median and max (a guest line missing for a host line counts as a failure)
	local a b; a=($(grep -E "$2" "$(LOG "$1")" | grep -oE "wall [0-9]+" | cut -d' ' -f2)); b=($(grep -E "$4" "$(LOG "$3")" | grep -oE "wall [0-9]+" | cut -d' ' -f2))
	local n=${#a[@]}; local d=() i
	if [ "$n" = 0 ] || [ ${#b[@]} -lt "$n" ]; then FAIL "pairs: '$2' ($1) x$n, '$4' ($3) x${#b[@]}"; return; fi
	for ((i = 0; i < n; i++)); do d+=($((b[i] - a[i]))); done
	local sorted; sorted=($(printf '%s\n' "${d[@]}" | sort -n)); local med=${sorted[$(( (n-1)/2 ))]} max=${sorted[$((n-1))]}
	HIST "pairdiff median $1 '$2' / $3 '$4'" "$med"; HIST "pairdiff max $1 '$2' / $3 '$4'" "$max"
	[ "$med" -le "$5" ]; VERDICT $? "$3 '$4' median $med ms after $1 '$2' (max $max, n $n: ${d[*]}; limit $5)"
}
MEDIAN(){	# side 'regex with one ([0-9.-]+) group' op limit: the median of the captured numbers must satisfy op (le/ge) limit
	NA "median of " "$1" "$2" && return
	local vals; vals=$(grep -oE "$2" "$(LOG "$1")" | sed -E "s/$2/\1/" | sort -g)
	local n; n=$(echo "$vals" | grep -c .)
	if [ "$n" = 0 ]; then FAIL "$1: no '$2'"; return; fi
	local m; m=$(echo "$vals" | sed -n "$(( (n+1)/2 ))p")
	HIST "median $1 '$2'" "$m"
	awk -v m="$m" -v l="$4" -v op="$3" 'BEGIN{exit !((op=="le" && m<=l) || (op=="ge" && m>=l))}'
	VERDICT $? "$1: median $m of $n '$2' $3 $4" "$1: median $m of $n '$2' not $3 $4"
}
MEDIANAFTER(){	# side 'marker regex' skip 'regex with one ([0-9.-]+) group' op limit: MEDIAN of the captures after the first line matching the marker, its first skip captures left out (a street fills in the seconds after a teleport)
	NA "median of " "$1" "$4" && return
	local vals; vals=$(awk -v m="$2" '$0 ~ m {on=1} on' "$(LOG "$1")" | grep -oE "$4" | sed -E "s/$4/\1/" | tail -n +$(( $3 + 1 )) | sort -g)
	local n; n=$(echo "$vals" | grep -c .)
	if [ "$n" = 0 ]; then FAIL "$1: no '$4' after '$2'"; return; fi
	local m; m=$(echo "$vals" | sed -n "$(( (n+1)/2 ))p")
	HIST "median $1 '$4'" "$m"
	awk -v m="$m" -v l="$6" -v op="$5" 'BEGIN{exit !((op=="le" && m<=l) || (op=="ge" && m>=l))}'
	VERDICT $? "$1: median $m of $n '$4' $5 $6" "$1: median $m of $n '$4' not $5 $6"
}
CMPTOL(){	# kind side1 a side2 b tol: the two numbers differ by at most tol (the end of MAXCMP and NEARCMP; kind is the word of the verdict and of HIST's key)
	HIST "$1 $2 / $4" "$3 $5"
	awk -v a="$3" -v b="$5" -v t="$6" 'BEGIN{d=a-b; if(d<0)d=-d; exit !(d<=t)}'
	VERDICT $? "$1 $2 $3 vs $4 $5 (tol $6)"
}
MAXCMP(){	# side1 'regex1 (number)' side2 'regex2 (number)' tol: the largest captured numbers of both sides differ by at most tol
	local a b; a=$(grep -oE "$2" "$(LOG "$1")" | sed -E "s/$2/\1/" | sort -g | tail -1); b=$(grep -oE "$4" "$(LOG "$3")" | sed -E "s/$4/\1/" | sort -g | tail -1)
	if [ -z "$a" ] || [ -z "$b" ]; then FAIL "max: '$2' or '$4' missing"; return; fi
	CMPTOL max "$1" "$a" "$3" "$b" "$5"
}
NEARCMP(){	# side1 'regex1 (number)' side2 'regex2 (number)' tol: side1's largest captured number has a sample of side2 within tol (MAXCMP for a value still climbing when the run stops: one side's last sample comes later)
	local a b; a=$(grep -oE "$2" "$(LOG "$1")" | sed -E "s/$2/\1/" | sort -g | tail -1)
	[ -n "$a" ] && b=$(grep -oE "$4" "$(LOG "$3")" | sed -E "s/$4/\1/" | awk -v a="$a" 'BEGIN{bd=-1} {d=$1-a; if(d<0)d=-d; if(bd<0||d<bd){bd=d; bv=$1}} END{if(bd>=0) print bv}')
	if [ -z "$a" ] || [ -z "$b" ]; then FAIL "near: '$2' or '$4' missing"; return; fi
	CMPTOL near "$1" "$a" "$3" "$b" "$5"
}
