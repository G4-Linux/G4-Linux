#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The three Quakes' launcher (apps/quake), with engines that only say what they were told, and files made here that hold nothing: does it start
# with the free version, find somebody's own files whatever their letters, say what's missing, and leave settings and files alone?
#   bin/forge run scripts/tests/quake.sh
set -u
R=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d /var/tmp/quake-test.XXXXXX); trap 'rm -rf --one-file-system "$T"' EXIT; bad=0
ok() { if [ "$2" = "$3" ]; then echo "PASS  $1"; else echo "FAIL  $1: “$2”, not “$3”"; bad=1; fi; }
S=$T/shared; mkdir -p "$T"/{bin,libexec,native} "$S"/quake1/demo "$S"/quake2/demo/players "$S"/quake3/demoq3
for g in 1 2 3; do n=g4-quake${g#1}
	gcc -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -DGAME=$g -DLIBEXEC="\"$T/libexec\"" -DSHARED="\"$S\"" $([ $g = 3 ] && echo "-DENGINE=\"$T/bin/ioquake3\" -DNATIVE=\"$T/native\"") -o "$T/bin/$n" "$R/apps/quake/main.c" -ldl || exit 1
	printf '#!/bin/sh\necho "window: $*" >> %s/said\n' "$T" > "$T/libexec/$n-window"
done
for e in quakespasm yquake2 ioquake3; do printf '#!/bin/sh\necho "engine: $*" >> %s/said\nexit ${ENDS:-0}\n' "$T" > "$T/bin/$e"; done; chmod +x "$T"/bin/* "$T"/libexec/*
pack() { printf "$3" > "$1"; truncate -s "$2" "$1"; }          # FILE SIZE MARK (sparse: takes no room)
pack "$S/quake1/demo/PAK0.PAK" 18M PACK; : > "$S/quake1/quakespasm.pak"; pack "$S/quake2/demo/pak0.pak" 49M PACK; pack "$S/quake3/demoq3/pak0.pk3" 46M 'PK\3\4'; : > "$T/native/uippc.so"; : > "$T/native/cgameppc.so"
H=$T/home; V=$H/.local/share/g4-quake
fresh() { rm -rf "$H"; mkdir -p "$H"; }
run() { rm -f "$T/said"; env -i HOME="$H" PATH="$T/bin:/usr/bin:/bin" G4_QUAKE_GL="${GL:-1}" ENDS="${ENDS:-0}" "$T/bin/$@" > "$T/out" 2>&1; sed "s|$T/||g" "$T/said" 2>/dev/null | paste -sd'|'; }
links() { (cd "$1" 2>/dev/null && find . -type l | sort | while read -r l; do echo "${l#./}>$(readlink "$l" | sed "s|$T/||")"; done | paste -sd' '); }
QF="home/.local/share/g4-quake/Quake/free" QA="home/.local/share/g4-quake/Quake/full"

# Quake
fresh; ok "Quake: the free version at once, then a word about the full game" "$(run g4-quake)" "engine: -basedir $QF|window: --hint"
ok "   that word only once" "$(run g4-quake)" "engine: -basedir $QF"
ok "   its files, in small letters" "$(links "$V/Quake/free")" "id1/pak0.pak>shared/quake1/demo/PAK0.PAK quakespasm.pak>shared/quake1/quakespasm.pak"
ok "   the whole screen, from its first start" "$(grep -c 'fullscreen "1"' "$H/.quakespasm/id1/config.cfg")" 2
echo mine > "$H/.quakespasm/id1/config.cfg"; run g4-quake > /dev/null; ok "   the player's settings stay" "$(cat "$H/.quakespasm/id1/config.cfg")" mine
ok "   what comes after -- goes to the engine" "$(run g4-quake -- +map e1m3)" "engine: -basedir $QF +map e1m3"
mkdir -p "$H/Games/Quake/ID1"; pack "$H/Games/Quake/ID1/PAK0.PAK" 18M PACK
ok "   only half of the full game: says what's missing, and plays the free one" "$(run g4-quake)" "window: --some PAK1.PAK|engine: -basedir $QF"
echo "<html>" > "$H/Games/Quake/ID1/PAK1.PAK"; ok "   a file that isn't one" "$(run g4-quake | cut -d'|' -f1)" "window: --some PAK1.PAK"
pack "$H/Games/Quake/ID1/PAK1.PAK" 33M PACK; ok "   all of it" "$(run g4-quake)" "engine: -basedir $QA"
ok "   its links" "$(links "$V/Quake/full")" "id1/pak0.pak>home/Games/Quake/ID1/PAK0.PAK id1/pak1.pak>home/Games/Quake/ID1/PAK1.PAK quakespasm.pak>shared/quake1/quakespasm.pak"
ok "   the free one all the same" "$(run g4-quake --free)" "engine: -basedir $QF"
mv "$H/Games/Quake/ID1/"* "$H/Games/Quake/"; rmdir "$H/Games/Quake/ID1"; run g4-quake > /dev/null; ok "   without the inner folder" "$(links "$V/Quake/full" | cut -d' ' -f2)" "id1/pak1.pak>home/Games/Quake/PAK1.PAK"
echo save > "$V/Quake/full/id1/s0.sav"; run g4-quake > /dev/null; ok "   a file that got there stays" "$(cat "$V/Quake/full/id1/s0.sav")" save
fresh; ok "   no 3D: says so" "$(GL=0 run g4-quake)" "window: --no-3d"
fresh; ok "   a game that failed isn't followed by the word" "$(ENDS=1 run g4-quake)" "engine: -basedir $QF"
ok "   how the full game gets here" "$(run g4-quake --add)" "window: --add"

# Quake II
F2="home/.local/share/g4-quake/Quake II/free" A2="home/.local/share/g4-quake/Quake II/full"; C=$H/.local/share/YamagiQ2/baseq2/config.cfg
fresh; ok "Quake II: the free version" "$(run g4-quake2 | cut -d'|' -f1)" "engine: -datadir $F2"
ok "   drawn by the chip" "$(grep -c 'vid_renderer "gl1"' "$C")" 1; fresh; GL=0 run g4-quake2 > /dev/null; ok "   without 3D: by the processor" "$(grep -c 'vid_renderer "soft"' "$C")" 1
mkdir -p "$H/Games/Quake II/baseq2/players"; pack "$H/Games/Quake II/baseq2/pak0.pak" 49M PACK; ok "   the free version's own file isn't the full game" "$(run g4-quake2)" "engine: -datadir $F2"
pack "$H/Games/Quake II/baseq2/pak0.pak" 175M PACK; ok "   the full game without its update: said once, and played" "$(run g4-quake2)|$(run g4-quake2)" "window: --update pak1.pak, pak2.pak|engine: -datadir $A2|engine: -datadir $A2"
ok "   its links" "$(links "$V/Quake II/full")" "baseq2/pak0.pak>home/Games/Quake II/baseq2/pak0.pak baseq2/players>home/Games/Quake II/baseq2/players"

# Quake III Arena
F3="home/.local/share/g4-quake/Quake III Arena/free" A3="home/.local/share/g4-quake/Quake III Arena/full"; W="+set cl_renderer opengl1 +set vm_game 0 +set vm_cgame 0 +set vm_ui 0 +set sv_pure 0"
fresh; ok "Quake III: the free version, the whole screen the first time" "$(run g4-quake3 | cut -d'|' -f1)" "engine: +set fs_basepath $F3 $W +set com_basegame demoq3 +set r_fullscreen 1 +set r_mode -2 +set r_swapInterval 1"
ok "   then as the player left it" "$(run g4-quake3)" "engine: +set fs_basepath $F3 $W +set com_basegame demoq3"
ok "   its files, and its code for the G4" "$(links "$V/Quake III Arena/free")" "demoq3/cgameppc.so>native/cgameppc.so demoq3/pak0.pk3>shared/quake3/demoq3/pak0.pk3 demoq3/uippc.so>native/uippc.so"
mkdir -p "$H/Games/Quake III Arena"; G="$H/Games/Quake III Arena"; pack "$G/PAK0.PK3" 457M 'PK\3\4'; for i in 1 2 3 4 5 6 7; do pack "$G/pak$i.pk3" 1K 'PK\3\4'; done
ok "   without its last update it can't: says what's missing" "$(run g4-quake3 | cut -d'|' -f1)" "window: --some pak8.pk3"
pack "$G/pak8.pk3" 1K 'PK\3\4'; run g4-quake3 > /dev/null; ok "   all of it" "$(run g4-quake3)" "engine: +set fs_basepath $A3 $W"
ok "   its links: nine files, two of our code" "$(find "$V/Quake III Arena/full/baseq3" -type l -name '*.pk3' | wc -l) $(find "$V/Quake III Arena/full/baseq3" -type l -name '*.so' | wc -l)" "9 2"
fresh; mv "$S/quake3" "$S/away"; ok "   its package gone: says so" "$(run g4-quake3)" "window: --missing"; mv "$S/away" "$S/quake3"
for f in "$R"/apps/quake/*.desktop; do desktop-file-validate "$f" 2>/dev/null && echo "PASS  ${f##*/}" || { command -v desktop-file-validate > /dev/null && { echo "FAIL  ${f##*/}"; bad=1; }; }; done
[ $bad = 0 ] && echo "all fine"; exit $bad
