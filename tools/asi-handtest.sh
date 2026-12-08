#!/bin/bash
# core/tools/asi-handtest.sh [VAR=value ...] -- the hand-test session of the ASI: two original games on the desktop with sound, a host and a
# guest joining it on this machine, new game, movies skipped, linked as soon as both worlds run (COOP_FORCE: no first mission needed),
# both at the game's hand-test spot (HAND_HOST/HAND_JOIN of game.env; VC: the intro mission dropped). Port 27016. Each game is a Wine desktop window of its own (asi-host, asi-join); the
# one with the focus takes the keys. Logs <SANDBOX>/run/hand-host/coop-asi.log and <SANDBOX>/run/hand-join/coop-asi.log.
# Each game fills a monitor at its resolution, the host on the primary one, the guest on the second (ASI_SIZE=WxH for another size); the mouse stays in the game with the focus (Alt+Tab to the other).
# Ctrl+C stops both; so does either one exiting. Extra variables go to both games.
. "$(dirname "$0")/lib/roots.sh"; port=${COOP_PORT:-27016}
# ASI_BASE=base-rainbomizer etc. as for asi-run.sh
g="$root/$SANDBOX"; hostat=$HAND_HOST; joinat=$HAND_JOIN; extra=($START_ENV)
skip=(COOP_SKIPINTRO=1); start=(COOP_AUTOSTART=1 COOP_FORCE=1); hside=(COOP_AUTO=host); jside=(COOP_AUTO=join)
[ -n "$HAND_INTRO" ] && { skip=(); extra=(); hostat=; joinat=; start=(); hside=(COOP_MENUSTART=1); jside=(COOP_MENUSTART=3 COOP_TYPE=127.0.0.1); }	# HAND_INTRO=1: the game from its beginning as players start it, CO-OP > HOST and > JOIN from the menu (the host's story waits for the guest, the guest runs no script of its own), nobody teleported	# HAND_INTRO=1: the intro plays (each game its own) and nobody is teleported (the host sits in the intro's car: moved, the scene never reached the alley)
base=("${start[@]}" "${skip[@]}" COOP_AUDIT=1 COOP_PORT=$port COOP_TELEPORT_AT=entered "${extra[@]}" "$@")
stop(){ for n in hand-host hand-join; do WINEPREFIX="$g/wine-$n" wineserver -k 2> /dev/null; done; }
trap stop INT TERM
mons=($(xrandr | awk '/ connected/ { for(i = 3; i <= NF; i++) if($i ~ /^[0-9]+x[0-9]+\+/){ print ($3 == "primary" ? "0 " : "1 ") $i; break } }' | sort | cut -d' ' -f2))	# primary first
size=${ASI_SIZE:-${mons[0]%%+*}}; size=${size:-1920x1080}
place(){	# place <name>: that game's Wine desktop window to the other monitor, once it exists (KWin does not move a full-screen window by position: its own shortcut does)
	local id; for ((i = 0; i < 120; i++)); do id=$(xdotool search --name "asi-$1 " 2> /dev/null | head -1); [ -n "$id" ] && break; sleep 0.5; done
	[ -n "$id" ] && { sleep 2; xdotool windowactivate "$id"; sleep 0.5; qdbus6 org.kde.kglobalaccel /component/kwin org.kde.kglobalaccel.Component.invokeShortcut "Window to Next Screen" > /dev/null; }
}
[ ${#mons[@]} -gt 1 ] && place hand-join &
ASI_VISIBLE=1 ASI_SOUND=1 ASI_SIZE=$size "$core/tools/asi-run.sh" -t 0 -n hand-host "${base[@]}" ${hostat:+COOP_TELEPORT=$hostat} "${hside[@]}" COOP_DEBUGPORT=27120 > /dev/null 2>&1 & hp=$!
sleep 2
ASI_VISIBLE=1 ASI_SOUND=1 ASI_SIZE=$size "$core/tools/asi-run.sh" -t 0 -n hand-join "${base[@]}" ${joinat:+COOP_TELEPORT=$joinat} "${jside[@]}" COOP_DEBUGPORT=27121 > /dev/null 2>&1 & jp=$!
wait -n $hp $jp; stop; wait
for n in hand-host hand-join; do grep -m1 "\[COOP\] CRASH" "$g/run/$n/coop-asi.log" | cut -c1-300; done
