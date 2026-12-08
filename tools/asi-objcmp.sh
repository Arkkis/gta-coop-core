#!/bin/bash
# core/tools/asi-objcmp.sh save|cmp [iii|vc] [release] -- the object gate (docs/PLAN-refactor-merged.md, rule 5): compile every object the
# plugin is made of (core/shared, core/src, the game's directories) with core/tools/asi-build.sh's own flags (ASI_OBJDIR: objects only, no
# link, no install, nothing in <BUILD>) plus /Brepro, SOURCE_DATE_EPOCH=0, into a scratch directory, and
#   save  keep them as the reference;
#   cmp   compile again and compare: whole objects first (`cmp`), then, for the objects that differ, the hash of every function's
#         disassembly (core/tools/lib/objfuncs.py) as a set over those objects before and after: a function moved to another place or
#         file hashes the same. Exit 0 when the function sets are equal (whole objects identical, or only moved code), 1 when not.
# The game is the repo's (game.env). Scratch: ${ASI_OBJCMP_DIR:-~/.cache/asi-objcmp}/<repo>-<game>[-release]/{ref,new}; a lock on it
# keeps two runs of the same repo apart (the real build directories are never used, so no build lock is needed).
case "$1" in save|cmp) mode=$1; shift;; *) sed -n '2,10p' "$0" | cut -c4-; exit 2;; esac
case "$1" in iii|vc|sa) ASI_GAME=$1; shift;; esac
. "$(dirname "$0")/lib/roots.sh"	# core, root, game
rel=; [ "$1" = release ] && { rel=-release; set -- release; } || set --
work="${ASI_OBJCMP_DIR:-$HOME/.cache/asi-objcmp}/$(basename "$root")-$game$rel"; mkdir -p "$work"
exec 9> "$work/lock"; flock 9
dir=ref; [ $mode = cmp ] && dir=new
rm -rf "$work/$dir"
SOURCE_DATE_EPOCH=0 ASI_OBJDIR="$work/$dir" ASI_CCEXTRA=/Brepro "$core/tools/asi-build.sh" "$@" > "$work/$dir.log" 2>&1 || { grep -m20 ' error\|FAILED' "$work/$dir.log" | cut -c1-260; echo "compile failed ($work/$dir.log)"; exit 2; }
rm -rf "$work/$dir/gen"
[ $mode = save ] && { echo "saved $(ls "$work/ref" | wc -l) objects ($game$rel) in $work/ref"; exit 0; }
[ -d "$work/ref" ] || { echo "no reference: run save first" >&2; exit 2; }
cd "$work"
diffobj=(); for o in $(cd ref; ls) $(cd new; ls); do echo "$o"; done | sort -u > all.txt
while read -r o; do cmp -s "ref/$o" "new/$o" 2>/dev/null || diffobj+=("$o"); done < all.txt
[ ${#diffobj[@]} = 0 ] && { echo "equal: all $(wc -l < all.txt) objects identical ($game$rel)"; exit 0; }
echo "${#diffobj[@]} of $(wc -l < all.txt) objects differ: ${diffobj[*]}"
for s in ref new; do
  files=(); for o in "${diffobj[@]}"; do [ -e "$s/$o" ] && files+=("$s/$o"); done
  python3 "$core/tools/lib/objfuncs.py" "${files[@]}" | sort -u > "$s.fn"
done
if cmp -s ref.fn new.fn; then echo "equal: function sets identical ($(wc -l < ref.fn) functions in the differing objects; only code order, padding or moves between objects)"; exit 0; fi
cut -f1 ref.fn | sort -u > ref.names; cut -f1 new.fn | sort -u > new.names
echo "function sets DIFFER:"
comm -23 ref.fn new.fn | cut -f1 | sort -u > gone.names; comm -13 ref.fn new.fn | cut -f1 | sort -u > come.names
echo "changed:"; comm -12 gone.names come.names | sed 's/^/  /'
echo "removed:"; comm -23 gone.names come.names | sed 's/^/  /'
echo "added:"; comm -13 gone.names come.names | sed 's/^/  /'
exit 1
