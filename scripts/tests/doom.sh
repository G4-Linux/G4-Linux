#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Doom's launcher (apps/doom), with an engine that only says what it was told, and WAD files made here that hold nothing but names: is each game
# known by what's in it, is a person's own never overwritten, and does Doom take Chocolate Doom's place (installer/migrate.d)?
#   bin/forge run scripts/tests/doom.sh
set -u
R=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d /var/tmp/doom-test.XXXXXX); trap 'rm -rf --one-file-system "$T"' EXIT; bad=0
ok() { if [ "$2" = "$3" ]; then echo "PASS  $1"; else echo "FAIL  $1: “$2”, not “$3”"; bad=1; fi; }
mkdir -p "$T"/{bin,libexec,home,shared}
gcc -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -DLIBEXEC="\"$T/libexec\"" -DWAD_SHARED="\"$T/shared\"" -o "$T/bin/g4-doom" "$R/apps/doom/main.c" "$R/apps/doom/wad.c" -ldl || exit 1
printf '#!/bin/sh\necho "engine: $*" >> %s/said\n[ -z "$CRASH" ] || { [ -e %s/crashed ] || { : > %s/crashed; kill -SEGV $$; }; }\n' "$T" "$T" "$T" > "$T/bin/crispy-doom"
printf '#!/bin/sh\necho "window: $*" >> %s/said\n' "$T" > "$T/libexec/g4-doom-window"; chmod +x "$T"/bin/* "$T"/libexec/*
wad() {      # FILE IWAD|PWAD NAME...
	python3 -I - "$@" <<'P'
import struct, sys
f, kind, *names = sys.argv[1:]
open(f, "wb").write(kind.encode() + struct.pack("<II", len(names), 12) + b"".join(struct.pack("<II8s", 12, 0, n.encode()) for n in names))
P
}
H=$T/home G=$T/home/Games/Doom
run() { rm -f "$T/said"; env -i HOME="$H" PATH="$T/bin:/usr/bin:/bin" G4_DOOM_GL="${GL:-2}" G4_DOOM_MHZ="${MHZ:-1000}" ${CRASH:+CRASH=1} "$T/bin/g4-doom" "$@" > "$T/out" 2>&1; sed "s|$T/||g" "$T/said" 2>/dev/null | paste -sd'|'; }
fresh() { rm -rf "$H"; mkdir -p "$G"; }
value() { awk -v k="$1" '$1 == k { print $2 }' "$H/.local/share/crispy-doom/${2:-crispy-doom.cfg}"; }

wad "$T/shared/doom1.wad" IWAD PLAYPAL TITLEPIC E1M1 E1M2
fresh; rmdir "$G"
ok "nothing of one's own: the first episode, at once; then a word about the full game" "$(run)" "engine: -iwad shared/doom1.wad|window: --hint"
ok "that word only once" "$(run)" "engine: -iwad shared/doom1.wad"
ok "what comes after -- goes to the engine" "$(run -- -warp 1 3)" "engine: -iwad shared/doom1.wad -warp 1 3"
picture() { echo "$(value force_software_renderer) $(value crispy_hires) $(value crispy_smoothscaling) $(value crispy_uncapped) $(value crispy_vsync)"; }
ok "a chip that draws" "$(picture)" "0 1 1 1 1"
fresh; GL=1 run > /dev/null; ok "a chip that can't scale smoothly" "$(picture)" "0 1 0 1 1"
fresh; GL=0 run > /dev/null; ok "a chip that doesn't draw" "$(picture)" "1 0 0 1 0"
fresh; MHZ=500 run > /dev/null; ok "a slower G4" "$(picture)" "0 0 0 1 1"
fresh; GL=0 MHZ=500 run > /dev/null; ok "a slower G4 whose chip doesn't draw" "$(picture)" "1 0 0 0 0"
printf 'crispy_hires 1\nfullscreen 0\n' > "$H/.local/share/crispy-doom/crispy-doom.cfg"; run > /dev/null; ok "the player's settings stay" "$(value crispy_hires) $(value fullscreen) $(value force_software_renderer)" "1 0 "
echo "another Mac" > "$H/.local/share/g4-doom/mac"; GL=0 run > /dev/null; ok "another Mac: only what a Mac can or can't" "$(value fullscreen) $(value force_software_renderer) $(value crispy_hires)" "0 1 0"

wad "$T/shared/freedoom1.wad" IWAD TITLEPIC FREEDOOM E1M1 E3M1 E4M1; wad "$T/shared/freedoom2.wad" IWAD TITLEPIC FREEDOOM MAP01
fresh; ok "Freedoom isn't one's own" "$(run | cut -d'|' -f1)" "engine: -iwad shared/doom1.wad"
ok "Freedoom" "$(run --freedoom)|$(run --freedoom 1)" "engine: -iwad shared/freedoom2.wad|engine: -iwad shared/freedoom1.wad"

known() {    # WHAT ENGINE'S-NAME LUMP...
	local w=$1 e=$2; shift 2; fresh; wad "$T/a copy (1).WAD" IWAD PLAYPAL "$@"
	ok "$w, whatever its name" "$(run "$T/a copy (1).WAD")" "engine: -iwad home/.cache/g4-doom/$e"; [ "$(readlink "$H/.cache/g4-doom/$e")" = "$T/a copy (1).WAD" ] || { echo "FAIL  its link"; bad=1; }
	ok "   and offered from then on" "$(run)" "window: --choose"; }
known "Doom" doom.wad TITLEPIC E1M1 E3M1; known "The Ultimate Doom" doom.wad TITLEPIC E1M1 E3M1 E4M1; known "Doom II" doom2.wad TITLEPIC MAP01 MAP30
known "TNT: Evilution" tnt.wad TITLEPIC MAP01 REDTNT2; known "The Plutonia Experiment" plutonia.wad TITLEPIC MAP01 CAMO1; known "Freedoom from elsewhere" freedoom2.wad TITLEPIC MAP01 FREEDOOM
fresh; wad "$G/DOOM2.WAD" IWAD TITLEPIC MAP01; ok "in the folder, with its own name: as it is" "$(run "$G/DOOM2.WAD")" "engine: -iwad home/Games/Doom/DOOM2.WAD"
wad "$T/more.wad" PWAD MAP07; ok "an add-on for Doom II" "$(run "$T/more.wad")" "engine: -iwad home/Games/Doom/DOOM2.WAD -file more.wad"
wad "$T/one.wad" PWAD E2M1; ok "an add-on for Doom goes with Freedoom" "$(run "$T/one.wad")" "engine: -iwad shared/freedoom1.wad -file one.wad"
rm "$T"/shared/freedoom?.wad; ok "an add-on isn't played with the first episode alone" "$(run "$T/one.wad")" "window: --needs doom"
wad "$T/h.wad" IWAD TITLE E1M1 MUS_E1M1; ok "another game" "$(run "$T/h.wad")" "window: --other-game h.wad"
echo "no game" > "$T/x.wad"; ok "no game" "$(run "$T/x.wad")" "window: --not-doom x.wad"
printf 'IWAD\377\377\377\377\377\377\377\377' > "$T/x.wad"; ok "a damaged one" "$(run "$T/x.wad")" "window: --not-doom x.wad"
fresh; CRASH=1; ok "a driver that can't: once more without it" "$(run | cut -d'|' -f1,2)|$(value force_software_renderer)" "engine: -iwad shared/doom1.wad|engine: -iwad shared/doom1.wad|1"; unset CRASH

# from Chocolate Doom
fresh; c=$H/.local/share/chocolate-doom; mkdir -p "$c/savegames/doom.wad" "$c/savegames/doom2.wad" "$H/.local/share/crispy-doom/savegames/doom.wad"
echo one > "$c/savegames/doom.wad/doomsav0.dsg"; echo old > "$c/savegames/doom.wad/doomsav1.dsg"; echo new > "$H/.local/share/crispy-doom/savegames/doom.wad/doomsav1.dsg"; echo two > "$c/savegames/doom2.wad/doomsav0.dsg"
echo "mouse_sensitivity 9" > "$c/default.cfg"; printf 'fullscreen 0\nsnd_musicdevice 5\n' > "$c/chocolate-doom.cfg"; (cd "$c" && find . -type f -exec sha1sum {} + | sort) > "$T/was"
run > /dev/null; s=$H/.local/share/crispy-doom/savegames
ok "saved games come over, none over another" "$(cat "$s/doom.wad/doomsav0.dsg" "$s/doom.wad/doomsav1.dsg" "$s/doom2.wad/doomsav0.dsg" | paste -sd' ')" "one new two"
ok "settings come over" "$(value mouse_sensitivity default.cfg) $(value snd_musicdevice)" "9 5"
ok "Chocolate Doom's own stay as they were" "$( (cd "$c" && find . -type f -exec sha1sum {} + | sort) | cmp - "$T/was" && echo same)" same

# the update's last step
M=$R/installer/migrate.d/2027-16-doom.sh; db=$T/db W=$T/world
printf '#!/bin/sh\necho "$*" >> %s/emerged\nrm -r %s/db/games-fps/chocolate-doom-*\n' "$T" "$T" > "$T/bin/emerge"; chmod +x "$T/bin/emerge"
step() { G4_PKGDB=$db G4_WORLD=$W G4_EMERGE=$T/bin/emerge bash "$M"; echo $?; }
mkdir -p "$db/games-fps"; printf 'app-editors/nano\ngames-fps/quakespasm\n' > "$W"; ok "a Mac that never had it" "$(step) $(paste -sd' ' "$W")" "0 app-editors/nano games-fps/quakespasm"
printf 'app-editors/nano\ngames-fps/chocolate-doom\ngames-fps/quakespasm\n' > "$W"; mkdir "$db/games-fps/chocolate-doom-3.1.1-r1"
ok "not before the new one is there" "$(step) $(grep -c chocolate "$W")" "1 1"
rmdir "$db"/games-fps/*; mkdir "$db"/games-fps/{chocolate-doom-3.1.1-r400,doom-1,doom-data-1.9-r400}
ok "Doom instead of it" "$(step) $(paste -sd' ' "$W") $(ls "$db/games-fps" | paste -sd' ')" "0 app-editors/nano games-fps/doom games-fps/quakespasm doom-1 doom-data-1.9-r400"
ok "and once more: nothing" "$(step) $(grep -c '' "$T/emerged")" "0 1"
fresh; mkdir -p "$H/.config/g4linux"; printf '[Files]\nExec=g4-files\n\n[Chocolate Doom]\nExec=chocolate-doom\nIcon=chocolate-doom\nMatch=chocolate-doom;\n' > "$H/.config/g4linux/dock.conf"
HOME=$H XDG_CONFIG_HOME="" bash "$R/installer/migrate.d/user/2027-16-doom.sh"; ok "its icon in the Dock" "$(paste -sd' ' "$H/.config/g4linux/dock.conf")" "[Files] Exec=g4-files  [Doom] Exec=g4-doom Icon=g4-doom Match=g4-doom;"
exit $bad
