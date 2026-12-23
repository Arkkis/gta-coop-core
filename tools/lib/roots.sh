# roots.sh -- sourced by every shell tool of the core: sets `core` (this repo, as a game repo's core/), `root` (the game repo: iii/ or vc/,
# shared/<game>/, VERSION, the build dirs, the sandbox) and `game`, and reads the game's values from $root/game.env (plugin name, build
# and sandbox dirs, exe, Steam install, test spots, ...). The game repo is the parent of core/ (core/tools/x.sh run from anywhere),
# else ASI_ROOT, else the current directory when it holds a game.env. ASI_GAME is not needed; set, it must name the repo's game.
core="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"	# logical path: a game repo's core/ (symlink or submodule) stays core/
if [ -n "${ASI_ROOT:-}" ]; then root=$ASI_ROOT
elif [ "$(basename "$core")" = core ] && [ -f "$(dirname "$core")/game.env" ]; then root=$(dirname "$core")
elif [ -f "$PWD/game.env" ]; then root=$PWD
else echo "$(basename "$0"): run it from a game repo (gta3-coop-asi, gtavc-coop-asi) as core/tools/$(basename "$0"), or set ASI_ROOT" >&2; exit 2; fi
. "$root/game.env"
[ -f "$root/local.env" ] && . "$root/local.env"	# this machine's paths (EXE, STEAM, LOADER, PLUGIN_SDK; untracked)
# ASI_VARIANT=<name>: a second build of the same game (III: the 1.1 exe): game-<name>.env's values over the ones above
if [ -n "${ASI_VARIANT:-}" ]; then
	[ -f "$root/game-$ASI_VARIANT.env" ] || { echo "$(basename "$0"): no $root/game-$ASI_VARIANT.env" >&2; exit 2; }
	. "$root/game-$ASI_VARIANT.env"; export ASI_VARIANT
fi
game=$GAME
[ -z "${ASI_GAME:-}" ] || [ "$ASI_GAME" = "$game" ] || { echo "$(basename "$0"): ASI_GAME=$ASI_GAME, but $root is the $game repo" >&2; exit 2; }
export ASI_ROOT=$root ASI_GAME=$game
EXE=${EXE/#\~/$HOME}
