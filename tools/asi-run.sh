#!/bin/bash
# core/tools/asi-run.sh [-t seconds] [-n name] [-d display] [VAR=value ...] -- one original game exe (1.0) with the game repo's plugin
# (<BUILD>/<DLL>.asi of game.env) under Wine, on its own Xvfb with no sound, in the game repo's sandbox (<SANDBOX>/: gameasi/,
# gameasivc/; made on first use: the exe from EXE/ASI_EXE, models and data copied from the Steam install STEAM because the game writes
# there, the rest linked; the Steam original is never written). The game runs in <SANDBOX>/run/<name>/ (default `one`), a directory of
# links with its own coop-asi.log; stops after -t seconds (default 60).
# HIDDEN_GPU=1 (local.env): a hidden run draws on the GPU inside `gamescope --backend headless` instead of on Xvfb (software drawing);
# nothing is shown, and the game is started only on the X display gamescope made for it. Without gamescope: Xvfb.
# ASI_VISIBLE=1 runs on the desktop instead. The game is in a Wine virtual desktop: an X display alone offers no 640x480 mode and
# the game stops at start-up with "Cannot find 640x480 video mode".
# ASI_SIZE=WxH (default 1280x720): the Wine desktop's size and the game's resolution (COOP_RES).
# ASI_EXTRA="a.asi b.dll c.ini": other mods' files for this run (paths without spaces; asi-scn.sh and asi-pair.sh pass it on): .asi
# files and their .ini go to scripts/ beside the plugin, .dll files beside the exe; the next run without them takes them out again, and
# anything an extra wrote into scripts/ itself.
# ASI_BASE=<name>: the game files are <SANDBOX>/<name>/ instead of <SANDBOX>/base/ (a modded copy: real directories where the mods put
# files, never a link into the Steam install), its scripts/ files go in too, and its d3d8.dll/ddraw.dll are used if there.
# ASI_SKIP="a.asi b.asi": those files of the base's scripts/ are left out (bisecting a mod pack).
# -t 0: no time limit. NEEDS_AUDIO=1 in game.env: always a sound driver, into a null sink without ASI_SOUND. Without ASI_SOUND the game gets COOP_NOSOUND=1 (mission samples "finish", or the prologue script waits for good). ASI_SOUND=1: the name's Wine prefix keeps its sound driver (decided when the prefix is made; PULSE_SINK picks the sink).
# ASI_PLUGIN=<file>: run that plugin instead of the build's (a frozen copy for a long batch, so a rebuild meanwhile does not mix binaries).
# ASI_STEAM, ASI_EXE: another Steam install or exe than game.env's.
set -e
. "$(dirname "$0")/lib/roots.sh"	# core, root, game, game.env
g="$root/$SANDBOX"; xe=$XE; plugin="${ASI_PLUGIN:-$root/$BUILD/$DLL.asi}"
steam="${ASI_STEAM:-$STEAM}"; exe="${ASI_EXE:-$EXE}"; copy=$COPY; link=$LINK; uf=$USERFILES; loader=$LOADER
t=60; name=one; disp=:97; env=(); size=${ASI_SIZE:-1280x720}
while [ $# -gt 0 ]; do case "$1" in
	-t) t=$2; shift 2;; -n) name=$2; shift 2;; -d) disp=$2; shift 2;;
	*=*) env+=("$1"); shift;; *) echo "unknown argument $1" >&2; exit 2;; esac; done
if [ ! -f "$g/base/$xe" ]; then
	mkdir -p "$g/base/scripts"
	# the install's own DLLs beside the exe (III/VC: Mss32.dll; SA: eax, ogg, vorbis*), then the loader over any of theirs
	for f in "$steam"/*.dll "$steam"/*.DLL; do [ ! -f "$f" ] || cp "$f" "$g/base/"; done
	cp "$exe" "$g/base/$xe"; cp "$loader" "$g/base/"
	for d in $copy; do cp -r "$steam/$d" "$g/base/"; done
	for d in $link; do [ ! -e "$steam/$d" ] || ln -s "$steam/$d" "$g/base/$d"; done
fi
base="$g/${ASI_BASE:-base}"; [ -d "$base" ] || { echo "no $base" >&2; exit 2; }
r="$g/run/$name"; mkdir -p "$r/scripts"
# a test run's scripts/ holds only what this script puts there (the plugin, the base's scripts, the extras): it starts empty, so files an
# extra wrote there itself (an autosave mod's own .ini and log) do not change a later run's mod list. The hand sessions keep theirs.
case $name in hand-*) ;; *) find "${r:?}/scripts" -mindepth 1 -delete;; esac
for f in "$r"/*; do [ ! -L "$f" ] || rm "$f"; done	# the last run's links: it may have had another base
for f in "$base"/*; do b=$(basename "$f"); [ "$b" = scripts ] || ln -sfn "$f" "$r/$b"; done
own=$DLL	# the plugin under its own name always: a frozen copy (ASI_PLUGIN) beside the last run's coopvc.asi loaded both, the stale one first
for f in "$r/scripts"/coop*.asi "$r/scripts"/frozen*.asi; do [ -e "$f" ] && rm -f "$f"; done
cp "$plugin" "$r/scripts/$own.asi"
if [ -f "$r/extra.txt" ]; then while IFS= read -r f; do rm -rf "$r/${f:?}"; done < "$r/extra.txt"; rm -f "$r/extra.txt"; fi	# the last run's extras
[ -z "$ASI_BASE" ] || for f in "$base/scripts"/*; do [ -e "$f" ] || continue; b=$(basename "$f"); case " $ASI_SKIP " in *" $b "*) continue;; esac; cp -r "$f" "$r/scripts/$b"; echo "scripts/$b" >> "$r/extra.txt"; done
for f in $ASI_EXTRA; do
	f=$(realpath -e "$f"); b=$(basename "$f")
	case "${b,,}" in *.dll) to=$b;; *) to=scripts/$b;; esac
	[ -e "$r/$to" ] && { echo "ASI_EXTRA: $to is already in the sandbox" >&2; exit 2; }
	cp "$f" "$r/$to"; echo "$to" >> "$r/extra.txt"
done
# game.env NEEDS_AUDIO=1 (SA: no audio device stops it at start-up): the prefix keeps its sound driver, and without ASI_SOUND the game
# plays into a null sink (made once per login, `pactl unload-module module-null-sink` takes it away)
if [ -n "$NEEDS_AUDIO" ] && [ -z "$ASI_SOUND" ]; then
	pactl list short sinks 2>/dev/null | grep -q coop-null || pactl load-module module-null-sink sink_name=coop-null > /dev/null 2>&1
	export PULSE_SINK=coop-null
fi
export WINEPREFIX="$g/wine-$name" WINEDEBUG="${WINEDEBUG:--all}" WINEDLLOVERRIDES="dinput8=n,b;winemenubuilder.exe=d${ASI_BASE:+;d3d8=n,b;ddraw=n,b}"
if [ ! -d "$WINEPREFIX" ]; then
	wineboot -i > /dev/null 2>&1
	[ -n "$ASI_SOUND$NEEDS_AUDIO" ] || wine reg add 'HKCU\Software\Wine\Drivers' /v Audio /d '' /f > /dev/null 2>&1	# no sound
	wineserver -w
fi
# saves and the co-op profile: Wine links the prefix's Documents to ~/Documents, so every game shared the user's own folder (test saves
# landed among theirs, a test guest loaded the last run's profile). A test game gets its own empty folder (its settings file seeded from the
# user's), or a copy of COOP_USERFILES_FROM/<host|join> (asi-scn.sh KEEPUSERFILES); the hand sessions (hand-*) keep the user's folder
case $name in hand-*) ;; *)
	docs="$WINEPREFIX/drive_c/users/$USER/Documents"
	if [ -L "$docs" ]; then unlink "$docs"; mkdir -p "$docs"; fi
	ufd="$docs/$uf"; rm -rf "${ufd:?}"; mkdir -p "$ufd"
	for f in "$HOME/Documents/$uf"/*.set; do [ -f "$f" ] && cp "$f" "$ufd/"; done
	rm -f "$r/coopguest.sav" "$r/coopguest.sav.tmp" "$r/coop.txt"	# the guest's co-op profile is kept beside the exe: a fresh one too; coop.txt, the remembered join address (an invite code left by one run made the next auto join use it)
	from="$COOP_USERFILES_FROM/${name%%[0-9]*}"; if [ -n "$COOP_USERFILES_FROM" ] && [ -d "$from" ]; then cp -r "$from"/. "$ufd/"; [ -f "$ufd/coopguest.sav" ] && mv "$ufd/coopguest.sav" "$r/"; fi
	[ -z "$SET_MODE_AT" ] || for f in "$ufd"/*.set; do [ -f "$f" ] && printf '\0' | dd of="$f" bs=1 seek=$((SET_MODE_AT)) conv=notrunc 2> /dev/null; done;;	# the video mode (game.env)
esac
[ -z "$ASI_VISIBLE" ] || { wine reg add 'HKCU\Software\Wine\X11 Driver' /v GrabFullscreen /d Y /f > /dev/null 2>&1; wineserver -w; }	# on the desktop the game's mouse capture holds the pointer in its window (a Wine desktop does not grab it otherwise)
xp= gs=
[ -z "$HIDDEN_GPU" ] || [ -n "$ASI_VISIBLE" ] || ! command -v gamescope > /dev/null 2>&1 || gs=1
if [ -z "$ASI_VISIBLE$gs" ]; then
	Xvfb "$disp" -screen 0 ${size}x24 +extension GLX -nolisten tcp > /dev/null 2>&1 & xp=$!
	export DISPLAY=$disp; unset WAYLAND_DISPLAY
	for ((w = 0; w < 40; w++)); do [ -S "/tmp/.X11-unix/X${disp#:}" ] && break; sleep 0.05; done	# up when its socket is (a fixed second once)
fi
cd "$r"
cmd=(env COOP_BACKGROUND=1 COOP_NOLOGFILE=1 COOP_RES=$size $([ -n "$ASI_SOUND" ] || echo COOP_NOSOUND=1) "${env[@]}" LP_NUM_THREADS=2 $([ "$t" = 0 ] || echo "timeout $t") wine explorer /desktop=asi-$name,$size ./$xe)
if [ -z "$gs" ]; then
	"${cmd[@]}" > wine.log 2>&1 || true
else
	# gamescope gets neither of the caller's displays, and inside it the game starts only on a display that is not the caller's: it can
	# never open on the desktop. The prefix's processes end inside, so gamescope and its Xwayland end with the script
	env -u DISPLAY -u WAYLAND_DISPLAY gamescope --backend headless -W ${size%x*} -H ${size#*x} -w ${size%x*} -h ${size#*x} -- bash -c '
		unset WAYLAND_DISPLAY
		if [ -z "$DISPLAY" ] || [ "$DISPLAY" = "$1" ]; then echo "asi-run: no display of its own in gamescope (DISPLAY=$DISPLAY): not started"; exit 1; fi
		echo "asi-run: gamescope display $DISPLAY"; shift
		"$@" || true
		case " $* " in *" COOP_CRASHREPORT="*) timeout 300 wineserver -w 2> /dev/null || true;; esac	# its window, as below
		wineserver -k 2> /dev/null || true' asi-run "${DISPLAY:-}" "${cmd[@]}" > wine.log 2>&1 || true
fi
# COOP_CRASHREPORT=...: the crash report window runs on in this prefix after the game ends (a rundll32 of the plugin): wait for it (5 min at most)
case " ${env[*]} " in *" COOP_CRASHREPORT="*) timeout 300 wineserver -w 2> /dev/null || true;; esac
wineserver -k 2> /dev/null || true
[ -z "$xp" ] || kill "$xp" 2> /dev/null || true
cat coop-asi.log
