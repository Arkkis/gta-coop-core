#!/bin/bash
# core/tools/asi-try.sh [-v] [file.cpp ...] -- compiles the engine-facing shared co-op files (default: all of them) against the game repo's
# own engine headers (<game>/engine, regenerate with core/tools/asi-headers.py) and prints each file's error count and the errors
# by kind; -v prints every error. It also names a file that pulled in a header of the other game (shared/<other>/).
case "$1" in iii|vc) ASI_GAME=$1; shift;; esac
. "$(dirname "$0")/lib/roots.sh"; msvc="${MSVC_ROOT:-/opt/msvc}"
other=vc; [ "$game" = vc ] && other=iii; X="$core/shared"; G="$root/shared/$game"
v=$(ls "$msvc/vc/tools/msvc" | sort -V | tail -1); k=$(ls "$msvc/kits/10/include" | sort -V | tail -1)
verbose=; [ "$1" = -v ] && { verbose=1; shift; }
files=("$@"); [ ${#files[@]} -gt 0 ] || files=(coop.cpp coop_anim.cpp coop_audit.cpp coop_avatar.cpp coop_avatar_model.cpp coop_bugreport.cpp coop_chat.cpp coop_content.cpp coop_cutfollow.cpp coop_doors.cpp coop_game.cpp coop_guestcar.cpp coop_guestspawn.cpp coop_mirror.cpp coop_net.cpp coop_npclist.cpp coop_ownership.cpp coop_profile.cpp coop_remote_state.cpp coop_script.cpp coop_revive.cpp coop_script_car.cpp coop_settings.cpp coop_sidejob.cpp coop_skins.cpp coop_standin.cpp coop_tag.cpp coop_vehgun.cpp coop_world.cpp coopupnp.cpp cooptest.cpp cooptest_cars.cpp cooptest_hooks.cpp cooptest_net.cpp cooptest_peds.cpp cooptest_script.cpp cooptest_steps.cpp); [ $# -gt 0 ] || for s in "$G"/*.cpp; do [ "$(basename "$s")" = coop_game.cpp ] || files+=("$(basename "$s")"); done	# and the game's coop_<area>_game.cpp, cooptest_game.cpp
tmp=$(mktemp -d); all="$tmp/all"; : > "$all"
mkdir -p "$root/$BUILD/gen"	# the wire layout's hash, as the build makes it
cmake "-DHEADERS=$X/coop_packets.h,$X/coop_channel.h,$G/coop_game.h" "-DOUT=$root/$BUILD/gen/coop_wire.h" -P "$core/tools/wirehash.cmake" > /dev/null
for f in "${files[@]}"; do
	clang-cl --target=i686-pc-windows-msvc /nologo /c /O2 /MT /EHsc /GS- /std:c++17 -w -Wno-c++11-narrowing -ferror-limit=0 /showIncludes \
		/imsvc "$msvc/vc/tools/msvc/$v/include" /imsvc "$msvc/kits/10/include/$k/ucrt" /imsvc "$msvc/kits/10/include/$k/um" /imsvc "$msvc/kits/10/include/$k/shared" \
		/DCOOP_TESTHOOKS "/DCOOP_VERSION=\"$(cat "$root/VERSION")\"" /D_CRT_SECURE_NO_WARNINGS /FI "$core/shim/prefix.h" /I "$core/shim" /I "$root/$game/engine" /I "$root/$BUILD/gen" /I "$G" /I "$X" \
		"$([ -e "$X/$f" ] && echo "$X/$f" || echo "$G/$f")" /Fo:"$tmp/$f.obj" > "$tmp/out" 2>&1
	n=$(grep -c ' error: ' "$tmp/out"); otherh=$(grep 'Note: including file:' "$tmp/out" | grep "/shared/$other/" | sed 's/.*\///' | sort -u | tr '\n' ' ')
	echo "$f: $n errors$([ -n "$otherh" ] && echo ", the other game's headers included: $otherh")"
	grep ' error: ' "$tmp/out" >> "$all"
	[ -n "$verbose" ] && grep -A3 ' error: ' "$tmp/out" | grep -v 'Note: including'
done
if [ $# -eq 0 ]; then	# every file compiled: what a link of them would still miss (the engine-free shared files stand in as built)
	for f in coop_transport.cpp coop_channel.cpp coop_os.cpp coop_rules.cpp coop_plugins.cpp; do clang-cl --target=i686-pc-windows-msvc /nologo /c /O2 /MT /EHsc /GS- -w /imsvc "$msvc/vc/tools/msvc/$v/include" /imsvc "$msvc/kits/10/include/$k/ucrt" /imsvc "$msvc/kits/10/include/$k/um" /imsvc "$msvc/kits/10/include/$k/shared" /DCOOP_TESTHOOKS /FI "$core/shim/prefix.h" /I "$core/shim" /I "$X" "$X/$f" /Fo:"$tmp/$f.obj" > /dev/null 2>&1; done
	llvm-nm --defined-only "$tmp"/*.obj 2> /dev/null | awk 'NF == 3 { print $3 }' | sort -u > "$tmp/def"
	llvm-nm -u "$tmp"/*.obj 2> /dev/null | awk 'NF == 2 && $1 == "U" { print $2 }' | sort -u | comm -23 - "$tmp/def" | grep '^?' | llvm-undname 2> /dev/null | grep -v '^$' | grep -v '^?' | grep -v ' std::\|__cdecl operator \(new\|delete\)\|type_info' > "$tmp/undef"
	echo "a link would miss $(wc -l < "$tmp/undef") C++ symbols (-v names them)"
	[ -n "$verbose" ] && sed 's/^/  /' "$tmp/undef"
fi
echo "by kind:"; sed -E "s/.* error: //; s/'[^']*'/'X'/g" "$all" | cut -c1-90 | sort | uniq -c | sort -rn | head -25
echo "most missed names:"; grep -oE "(undeclared identifier|no member named|unknown type name|no type named) '[^']*'( in '[^']*')?" "$all" | sort | uniq -c | sort -rn | head -40
