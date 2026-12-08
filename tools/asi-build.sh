#!/bin/bash
# core/tools/asi-build.sh [release|selftest] -- the co-op plugin of the game repo this core sits in (core/tools/lib/roots.sh): the core
# (core/src/), the shared co-op files (core/shared/) and the game's own (shared/<game>/, <game>/), cross-built as a 32-bit MSVC-ABI DLL
# with clang-cl and the MSVC SDK in /opt/msvc (MSVC_ROOT): <BUILD>/<DLL>.asi of game.env (build/coop3.asi, build-vc/coopvc.asi).
# `selftest` also builds core/test/host.cpp, a stand-in for the game, and runs it under Wine: it loads the patch layer and checks a
# detour and a jump took (no game needed). A first argument iii|vc (the old ASI_GAME) is accepted when it names the repo's game.
# ASI_OBJDIR=<dir> (core/tools/asi-objcmp.sh): only compile every object, one .obj per source, into <dir>; no link, no output in <BUILD>.
# ASI_CCEXTRA="<flags>" is added to every compile (objcmp: /Brepro).
set -e
case "$1" in iii|vc|sa) ASI_GAME=$1; shift;; esac
. "$(dirname "$0")/lib/roots.sh"	# core, root, game, game.env
TH=/DCOOP_TESTHOOKS; rel=; [ "$1" = release ] && { TH=; rel=-release; shift; }	# release: no test hooks (every COOP_* test switch, F8, the debug port), its own output dir
[ -d "$root/$game" ] || { echo "$game/ does not exist yet" >&2; exit 2; }
msvc="${MSVC_ROOT:-/opt/msvc}"
v=$(ls "$msvc/vc/tools/msvc" | sort -V | tail -1); k=$(ls "$msvc/kits/10/include" | sort -V | tail -1)
inc=(/imsvc "$msvc/vc/tools/msvc/$v/include" /imsvc "$msvc/kits/10/include/$k/ucrt" /imsvc "$msvc/kits/10/include/$k/um" /imsvc "$msvc/kits/10/include/$k/shared")
lib=("/libpath:$msvc/vc/tools/msvc/$v/lib/x86" "/libpath:$msvc/kits/10/lib/$k/ucrt/x86" "/libpath:$msvc/kits/10/lib/$k/um/x86")
cc=(clang-cl --target=i686-pc-windows-msvc /nologo /O2 /Oy- /MT /EHsc /W3 /GS- -fuse-ld=lld "${inc[@]}" ${ASI_CCEXTRA:-})
dll=$DLL; out="$root/$BUILD$rel"; [ -z "${ASI_OBJDIR:-}" ] || out=$ASI_OBJDIR	# each game its own output
mkdir -p "$out"; cd "$out"
X="$core/shared"; G="$root/shared/$game"	# the shared co-op files and this game's own (coop_game.h, coop_game.cpp, *_game.inc)
shared=("$X/coop_transport.cpp" "$X/coop_channel.cpp" "$X/coop_os.cpp" "$X/coop_rules.cpp")
objs=()	# shared files take the prefix header, so they compile apart from the tree's own
for f in "${shared[@]}"; do o="$(basename "$f" .cpp).obj"; "${cc[@]}" /c $TH /FI "$core/shim/prefix.h" /I "$core/shim" /I "$G" /I "$X" "$f" /Fo:"$o"; objs+=("$o"); done
# the engine-facing ones, against this game's own engine headers ($game/engine, committed: tools/asi-headers.py and asi-opcodes.py write them from plugin-sdk)
mkdir -p gen; cmake "-DHEADERS=$X/coop_packets.h,$X/coop_channel.h,$G/coop_game.h" "-DOUT=$out/gen/coop_wire.h" -P "$core/tools/wirehash.cmake" > /dev/null
eng=(/std:c++17 -w -Wno-c++11-narrowing $TH "/DCOOP_VERSION=\"$(cat "$root/VERSION")\"" /D_CRT_SECURE_NO_WARNINGS /FI "$core/shim/prefix.h" /I "$core/shim" /I "$root/$game/engine" /I "$out/gen" /I "$G" /I "$X")
pids=()
for f in coop coop_anim coop_audit coop_avatar coop_avatar_model coop_content coop_doors coop_game coop_logs coop_mirror coop_net coop_npclist coop_ownership coop_profile coop_remote_state coop_script coop_script_car coop_sidejob coop_standin coop_vehgun coop_world coopupnp; do s="$X/$f.cpp"; [ -e "$s" ] || s="$G/$f.cpp"; "${cc[@]}" /c "${eng[@]}" "$s" /Fo:"$f.obj" & pids+=($!); objs+=("$f.obj"); done
bad=0; for p in "${pids[@]}"; do wait "$p" || bad=1; done; [ $bad = 0 ] || { echo "BUILD FAILED: a shared file did not compile" >&2; exit 1; }	# set -e does not see a background job
dllf=(/std:c++17 -Wno-invalid-offsetof /D_CRT_SECURE_NO_WARNINGS $TH /I "$core/shim" /I "$G" /I "$X" /I "$core/src" /I "$root/$game/engine")
if [ -n "${ASI_OBJDIR:-}" ]; then	# objects only: the core's and the game directory's files one by one (names prefixed: core_, game_)
  pids=(); for s in "$core"/src/*.cpp "$root/$game"/*.cpp; do p=core_; [ "$(dirname "$s")" = "$root/$game" ] && p=game_
    "${cc[@]}" /c /LD "${dllf[@]}" "$s" /Fo:"$p$(basename "$s" .cpp).obj" & pids+=($!); done
  bad=0; for p in "${pids[@]}"; do wait "$p" || bad=1; done; [ $bad = 0 ] || { echo "BUILD FAILED: a file did not compile" >&2; exit 1; }
  echo "OBJECTS OK ($(ls *.obj | wc -l) in $out)"; exit 0
fi
"${cc[@]}" "${dllf[@]}" /LD "$core"/src/*.cpp "$root/$game"/*.cpp "${objs[@]}" /Fe:$dll.asi /link "${lib[@]}" ws2_32.lib iphlpapi.lib user32.lib /nologo /errorlimit:0 /map:$dll.ma
echo "BUILD OK (${out#$root/}/$dll.asi, $(stat -c %s $dll.asi) bytes)"
[ "$1" = selftest ] || exit 0
"${cc[@]}" /D_CRT_SECURE_NO_WARNINGS /LD "$core/test/patchtest.cpp" "$core/src/patch.cpp" /Fe:patchtest.dll /link "${lib[@]}" /nologo || exit 1	# the patch layer alone
"${cc[@]}" "$core/test/host.cpp" /Fe:host.exe /link "${lib[@]}" /dynamicbase:no /nologo || exit 1
rm -f coop-asi.log
export WINEPREFIX="$root/$BUILD/wine" WINEDEBUG=-all
[ -d "$WINEPREFIX" ] || wineboot -i > /dev/null 2>&1
timeout 10 wine ./host.exe; r=$?; [ $r = 124 ] && echo "FAIL: selftest timed out (10 s)"; cat coop-asi.log 2>/dev/null; exit $r
