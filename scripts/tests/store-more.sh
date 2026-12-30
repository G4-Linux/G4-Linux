#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The App Store's search beyond its shelves: "More Packages" (store-more.c). Nothing is installed: its g4 and pkexec are the test's own. In the VM:
#   scripts/tests/store-more.sh [CASE...]    STORE=FILE: another g4-store.c, with what it includes beside it
#   INDEX=FILE scripts/tests/store-more.sh time      what a letter costs with that index (forge/release-index.py programs), and this tree's shelves
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/store-more.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
H=$(dirname "${STORE:-$S/shell/g4-store.c}")
sed 's/^int main(int argc, char \*\*argv)$/int store_main(int argc, char **argv)/' "$H/g4-store.c" > $W/g4-store.c
[ "${1:-}" = time ] && F= || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
cc -std=gnu11 -O2 -g -Wall -Wextra $F -I$W -I"$H" -o $W/test "$S/scripts/tests/store-more.c" $(pkg-config --cflags --libs gtk+-3.0) -lm || exit 1
mkdir -p $W/bin $W/data/shell $W/db/{app-editors/haseditor-1.0,media-libs/libjpeg-x-1.0} $W/cache
# The list that came with the system has a game that's left out, and one for older releases; the website's has only the name of another.
app() { printf '\n[%s]\npackage=%s\nblurb=%s\ncategory=Tools\nopen=%s\n' "$1" "$2" "$3" "${2#*/}"; }
{ printf '[Store]\ncategories=Tools;\n'; app Pictures g4linux/pictures "Your pictures"; app "Frozen Bubble" games/frozen-bubble "Bubbles"; echo untested = true
	app "Bubble Old" games/bubble-old "Bubbles for older releases"; echo before=1; } > $W/data/shell/store.conf
{ printf '[Store]\nwithheld=games/bubble-web\ncategories=Tools;\n'; app Pictures g4linux/pictures "Your pictures"; } > $W/website
pkg() { printf '\nCPV: %s\nSIZE: %s\n' "$1" "$2"; [ -z "$3" ] || printf 'DESC: %s\n' "$3"; [ -z "$4" ] || printf 'PROGRAMS: %s\n' "$4"; [ -z "${5:-}" ] || printf 'RDEPEND: %s\n' "$5"; }
{ printf 'VERSION: 0\n'
	pkg g4linux/pictures-1 5000 "Your pictures" "g4-pictures.desktop g4-pictures"
	pkg media-gfx/picturetool-1.2 1000000 "Turns pictures around" "turnpic flippic" ">=media-libs/libpicture-1:0= media-libs/libjpeg-x"
	pkg media-libs/libpicture-1.0 200000 "What pictures are made of" ""; pkg media-libs/libjpeg-x-1.0 7000 "Picture files" ""
	pkg app-editors/neweditor-1.0 1000 "An editor" "org.example.NewEditor.desktop neweditor"; pkg app-editors/haseditor-1.0 1000 "Another editor" haseditor
	pkg games/frozen-bubble-1 1000 "Bubbles" frozen-bubble; pkg games/bubble-old-1 1000 "Bubbles" bubble-old; pkg games/bubble-web-1 1000 "Bubbles" bubble-web
	pkg games/bubblewrap-game-1 1000 "Bubbles, too" bubblewrap-game; } > $W/Packages
grep -v '^DESC\|^PROGRAMS' $W/Packages > $W/plain
printf '#!/bin/bash\necho "$*" >> "$G4_LOG"\n[ "$1" = catalogue ] || exit 1\nprintf "media-libs/libpicture\\t1.0\\t-\\tWhat pictures are made of\\ngames/frozen-bubble\\t1\\t-\\tA picture of bubbles\\n"\n' > $W/bin/g4
printf '#!/bin/bash\necho "${1##*/} ${*:2}" > "$PKEXEC_LOG"\nexit 126\n' > $W/bin/pkexec
printf '#!/bin/bash\nexit 1\n' > $W/bin/curl      # (the website doesn't answer: its list is the one kept from last time)
chmod +x $W/bin/*
Xvfb -displayfd 5 -screen 0 1100x800x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 GTK_USE_PORTAL=0 PATH=$W/bin:$PATH ASAN_OPTIONS=detect_leaks=0
export G4_STORE_PKGDB=$W/db G4_STORE_REPOS=$W/none
[ $# -gt 0 ] || { mapfile -t cases < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' "$S/scripts/tests/store-more.c" | grep -v '^time$'); set -- "${cases[@]}"; }
n=0 bad=0
for c; do
	rm -rf "${W:?}/home"; mkdir -p $W/home/.cache/g4linux; cp $W/website $W/home/.cache/g4linux/store.conf
	printf 'old/old\t1\t-\tOld\n' > $W/home/.cache/g4linux/catalogue; touch -d '8 hours ago' $W/home/.cache/g4linux/catalogue
	args=() index=$W/Packages data=$W/data; unset G4_STORE_OFFLINE
	case $c in
		time) export G4_STORE_OFFLINE=1; mkdir -p $W/real/shell; cp "$S/shell/store.conf" $W/real/shell/; data=$W/real index=${INDEX:?} ;;
		Get*) export G4_STORE_OFFLINE=1 ;;      # (or it asks whether to go on without a network)
		Typed*) args=("" --search picture) ;;
		"An index that"*) index=$W/plain ;;
	esac
	HOME=$W/home XDG_CACHE_HOME=$W/home/.cache PKEXEC_LOG=$W/home/log G4_LOG=$W/home/g4 G4_STORE_INDEX=$index G4_STORE_DATA=$data timeout ${LIMIT:-60} \
		unshare -Urnpf --kill-child --mount-proc dbus-run-session -- $W/test "$c" ${args[@]+"${args[@]:1}"} > $W/out 2>&1; r=$?
	n=$((n + 1)); grep -a '^time' $W/out
	if [ $r = 0 ] && ! grep -qE 'CRITICAL|runtime error|ERROR: Addr' $W/out; then echo "ok   $c"; else
		bad=$((bad + 1)); echo "FAIL $c"; [ $r -le 1 ] || echo "     ended with $r"; grep -aE '^     |CRITICAL|runtime error|ERROR: Addr|    #[0-6] ' $W/out | head -${LINES_SHOWN:-12}; fi
done
echo "App Store, packages beyond the shelves: $((n - bad)) passed, $bad failed"
[ $bad = 0 ]
