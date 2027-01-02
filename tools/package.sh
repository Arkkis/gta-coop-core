#!/usr/bin/env bash
# core/tools/package.sh -- the release zip of the game repo this core sits in: dist/<LABEL>-Coop-<VERSION>.zip (GTA3-Coop-..., GTAVC-Coop-...),
# built from the release plugin (<BUILD>-release/<DLL>.asi of game.env; built first when missing or older than its sources) and those of the
# variants named in ALSO (game-<name>.env): every plugin goes in the one zip, and the one made for the player's exe is the one that runs.
# Unzips into the game folder: scripts/<plugin>.asi and scripts/<plugin>.ini.example of each, README.txt, LICENSE.txt, CHANGELOG.txt.
# No exe, no dinput8.dll, no game files. Refuses while the game's changelog has entries under "## Unreleased" (or no heading for
# VERSION); PACKAGE_DRAFT=1 packages anyway and names the zip -draft (a ready changelog still gives the release zip). A first argument iii|vc must name the repo's game.
set -euo pipefail
case "${1:-}" in iii|vc) ASI_GAME=$1;; esac
. "$(dirname "$0")/lib/roots.sh"
cd "$root"
name=$DLL; label=$LABEL; changelog=$CHANGELOG; bdir=$BUILD-release
version="$(tr -d ' \r\n' < VERSION)"
draft=""	# set only when the changelog check fails: PACKAGE_DRAFT=1 on a ready changelog still packages the release

# the changelog: nothing under Unreleased, a heading for this version
unreleased="$(awk '/^## /{on = ($0 ~ /^## Unreleased/); next} on && NF' "$changelog")"
if [ -n "$unreleased" ] || ! grep -q "^## $version\b" "$changelog"; then
	why="$changelog has entries under '## Unreleased' or no '## $version' heading: bump the version and rename the heading first"
	if [ -z "${PACKAGE_DRAFT:-}" ]; then echo "package.sh: refused: $why (PACKAGE_DRAFT=1 packages a draft)" >&2; exit 1; fi
	echo "package.sh: draft: $why" >&2
	draft=1
fi

# the release plugins, current: this repo's own, then those of its variants in ALSO (game.env; III: the 1.1 exe's), each built like ASI_VARIANT does
plugins=("$name:$bdir:$GNAME:")
[ -z "${ASI_VARIANT:-}" ] || ALSO=
for v in ${ALSO:-}; do plugins+=("$(. "./game-$v.env"; echo "$DLL:$BUILD-release:$GNAME:$v")"); done
for p in "${plugins[@]}"; do
	IFS=: read -r pname pdir _ variant <<< "$p"
	asi="$pdir/$pname.asi"
	stale=0
	if [ ! -f "$asi" ]; then stale=1
	elif [ -n "$(find -L core/src core/shim core/shared "shared/$game" "$game" core/tools/asi-build.sh VERSION -type f -newer "$asi" -print -quit)" ]; then stale=1; fi
	if [ "$stale" = 1 ]; then
		echo "package.sh: $asi missing or older than its sources: building" >&2
		ASI_VARIANT=$variant core/tools/asi-lock-build.sh release || { echo "package.sh: the release build failed" >&2; exit 1; }
	fi
	[ -f "$asi" ] || { echo "package.sh: $asi not built" >&2; exit 1; }
done

zipname="dist/$label-Coop-$version${draft:+-draft}.zip"
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
mkdir -p "$stage/scripts" dist

for p in "${plugins[@]}"; do
IFS=: read -r name pdir gname _ <<< "$p"
cp "$pdir/$name.asi" "$stage/scripts/$name.asi"
cat > "$stage/scripts/$name.ini.example" <<INI
; $name.ini: copy this file to $name.ini (same folder as $name.asi) to change the settings.
; You do not need this file: they are all in the game, main or pause menu > CO-OP, and what you set there is written here.
; A key is F1-F12, a letter or a digit. Trainers and mod menus take F keys: move these if one clashes.
; No file, or a line missing: the default below. $gname co-op reads the file when the game starts.
[keys]
; host a game from the pause menu or in game
host=F9
; join the address in coop.txt (the game folder)
join=F10
; host online (opens a router port)
online=F11
; with Ctrl held: paste the clipboard into the join address box (a letter or digit, no F key)
paste=V
; open the text chat (nothing after the =: no chat here)
chat=F5

[net]
; the largest packet co-op sends, in bytes (576-1472); lower it if a VPN or tunnel between the players drops the link
;mtu=1200

[coop]
; your name on the tag the other player sees over your head (16 letters, digits, - . '); none: PLAYER 1 for the host, PLAYER 2 for the other;
; also in the game: pause menu > CO-OP > PLAYER > PLAYER NAME
;name=
; the tag over the other player's head on your own screen: on or off (also in the game: pause menu > CO-OP > PLAYER > PLAYER TAG)
;tag=on

[mouse]
; milliseconds over which mouse movement is averaged, so a mouse that reports unevenly against the frames does not move the
; camera in uneven steps; the camera follows half of it late. 16 is about a frame at 60 fps; 0 turns smoothing off
;smoothing=16

[update]
; at start the game asks whether to install a newer release of co-op from GitHub; off: never asks
check=ask
; stable: releases only; dev: development builds too (the default when this is a development build)
;channel=stable
INI
done

# plain text, CRLF: markdown marks stripped, links as "text (url)"
plain() {
	python3 - "$1" <<'PY'
import re, sys
out = []
for line in open(sys.argv[1], encoding="utf-8").read().split("\n"):
	line = re.sub(r"\[([^\]]+)\]\(([^)]+)\)", r"\1 (\2)", line)
	line = line.replace("**", "").replace("`", "")
	line = re.sub(r"^#{1,6} ", "", line)
	if re.match(r"^\s*\|[\s|:-]+\|\s*$", line): continue
	if line.lstrip().startswith("|"):
		line = "  " + "  ".join(c.strip() for c in line.strip().strip("|").split("|"))
	out.append(line.rstrip())
sys.stdout.write("\r\n".join(out).rstrip("\r\n") + "\r\n")
PY
}
plain README.md > "$stage/README.txt"
plain "$changelog" > "$stage/CHANGELOG.txt"
sed 's/$/\r/' LICENSE > "$stage/LICENSE.txt"

rm -f "$zipname"
python3 - "$stage" "$zipname" <<'PY'
import os, sys, zipfile
stage, out = sys.argv[1:3]
order = ["scripts/%s" % f for f in sorted(os.listdir(os.path.join(stage, "scripts")))] + ["README.txt", "LICENSE.txt", "CHANGELOG.txt"]
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
	for rel in order:
		zi = zipfile.ZipInfo(rel, date_time=(2026, 1, 1, 0, 0, 0))
		zi.compress_type = zipfile.ZIP_DEFLATED
		zi.external_attr = 0o644 << 16
		z.writestr(zi, open(os.path.join(stage, rel), "rb").read())
PY
echo "package.sh: $zipname"
python3 -c "import sys,zipfile; [print('  %8d  %s' % (i.file_size, i.filename)) for i in zipfile.ZipFile(sys.argv[1]).infolist()]" "$zipname"
