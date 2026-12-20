#!/bin/bash
# core/tools/cutfollow-review.sh [scene]... -- the cutscene follower's plan as pictures: a linked pair plays the scenes (through their
# mission: the actors, props and players the script sets), each side dumps a frame at the middle of every planned shot (COOP_CUTSHOTS),
# taken off its X display by the loop below, and each scene gets <sandbox>/review/<scene>/shotNN.png (the host's view; shotNN-guest.png the guest's) and a contact sheet,
# <sandbox>/review/<scene>.png, each frame labelled with its shot's plan line. Default: LAW_1A LAW_1B (The Party: the office, the yacht);
# COL_4A and BUD_2 have long walks.
. "$(dirname "$0")/lib/roots.sh"
scenes=("$@"); [ ${#scenes[@]} -gt 0 ] || scenes=(LAW_1A LAW_1B)
out="$root/$SANDBOX/review"; raw="$out/raw"
rm -rf "$raw"; mkdir -p "$raw/host" "$raw/guest"
scn="$raw/review.sh"
# each scene's way in: the mission that plays it (steps as its tools/missions script) and the scene that ends the run
declare -A route=(
	[LAW_1A]="LAW_1B|+8000:launch:3;@2246:tp:95.4,-1135.5,9.4,0;@3598:tp:-237,-1360.1,7.1,0"	# The Party: the office, then the yacht
	[LAW_1B]="LAW_1B|+8000:launch:3;@2246:tp:95.4,-1135.5,9.4,0;@3598:tp:-237,-1360.1,7.1,0"
	[COL_4A]="COL_4A|+8000:launch:10"	# Sir, Yes Sir!: the lead walks 6.6 m in its first shot
	[BUD_2]="BUD_2|+8000:launch:32"	# the protection racket: walks 5.6 m twice
)
runs=()
for s in "${scenes[@]}"; do
	[ -n "${route[$s]}" ] || { echo "no route to $s: add its mission's steps here"; exit 1; }
	[[ " ${runs[*]} " == *" ${route[$s]} "* ]] || runs+=("${route[$s]}")
done
{
	echo 'scn_cutreview(){'
	for r in "${runs[@]}"; do
		echo "	RUN -t 260 -d \"host:cutscene ${r%%|*} ended\" -h \"COOP_KEEPCUTS=1 COOP_CUTSHOTS=$raw/host COOP_STEPS=${r#*|}\" -g \"COOP_CUTSHOTS=$raw/guest\""
		echo '	EXPECT host "cutscene follower plan"'
		echo "	cat \"\$(LOG host)\" >> $raw/host.log"	# each RUN's log replaces the last
	done
	echo '}'
} > "$scn"
(	# the games ask for a frame with a .want file: the screen is taken off their Xvfb at once
	while :; do
		for w in "$raw"/*/*.want; do
			[ -e "$w" ] || continue
			case $w in */host/*) d=:97;; *) d=:98;; esac	# asi-pair.sh's displays (slot 0)
			import -display "$d" -window root "${w%.want}.png" 2>> "$raw/grab.log"; rm -f "$w"
		done
		sleep 0.05
	done
) & grab=$!
"$core/tools/asi-scn.sh" "$scn"
kill $grab 2> /dev/null
log="$raw/host.log"
crop=${CUTREVIEW_CROP:-640x480+0+0}	# the game's own picture in the top left of its Xvfb screen (its video mode)
for s in "${scenes[@]}"; do
	d="$out/$s"; rm -rf "$d"; mkdir -p "$d"
	args=()
	for f in "$raw/host/$s".shot*.png; do
		[ -e "$f" ] || continue
		n=${f##*.shot}; n=${n%.png}	# NN, or NNa to NNd through a walk
		magick "$f" -crop "$crop" +repage "$d/shot$n.png"
		[ -e "$raw/guest/$s.shot$n.png" ] && magick "$raw/guest/$s.shot$n.png" -crop "$crop" +repage "$d/shot$n-guest.png"
		label=$(grep -aoE "plan $s shot $((10#${n%[a-d]})) .*" "$log" | head -1 | sed 's/^plan //')
		args+=(-label "${label:-shot $n}" "$d/shot$n.png")
	done
	[ ${#args[@]} -gt 0 ] || { echo "$s: no frames (see $log)"; continue; }
	montage "${args[@]}" -tile 3x -geometry 480x360+4+4 -pointsize 14 "$out/$s.png"
	echo "$s: $(( ${#args[@]} / 3 )) shots, $out/$s.png"
done
