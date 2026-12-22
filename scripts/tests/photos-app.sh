#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Photos (apps/photos) on a headless screen of its own in the forge VM (x86-64), 1024x768: g4-wm, this
# tree's theme, the build root's icons and Inter, a session bus of its own, and a scratch home with
# made-up photos. All of it is in G4PHOTOS_DIR (~/work/photos-app): on the VM's disk, not in /tmp, which
# is memory, as indexing and thumbnails should meet a disk. G4PHOTOS_DARK=yes: dark.
#   scripts/tests/photos-app.sh build                  compile g4-photos, vmshot, g4-wm
#   scripts/tests/photos-app.sh data [COUNT] [BIG]     a fresh home: COUNT photos (3000), BIG 12 MP ones (100)
#   scripts/tests/photos-app.sh fresh                  the same photos, but no index or thumbnails yet
#   scripts/tests/photos-app.sh start                  Xvfb, the bus, g4-wm (once)
#   scripts/tests/photos-app.sh photos ARGS...         run g4-photos ARGS with the test's environment
#   scripts/tests/photos-app.sh shot NAME [X Y W H]    screenshot -> G4PHOTOS_SHOTS/NAME.png (G4PHOTOS_DIR/shots)
#   scripts/tests/photos-app.sh x CMD...               run a command with the test's environment
#   scripts/tests/photos-app.sh settled | stop | wipe  wait until it has nothing to do; stop all; remove the folder too
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
export G4PHOTOS_DIR=${G4PHOTOS_DIR:-$HOME/work/photos-app}
T=$G4PHOTOS_DIR
B=$T/build
H=$T/home
SHOTS=${G4PHOTOS_SHOTS:-$T/shots}
. "$REPO/scripts/tests/app-screen.sh"
export XDG_PICTURES_DIR=$H/Pictures
gtk_settings() {
	gtk_look "${G4PHOTOS_DARK:-no}"
	mkdir -p $H/.config && printf 'XDG_PICTURES_DIR="$HOME/Pictures"\n' > $H/.config/user-dirs.dirs
}
case "${1:-}" in
build)
	rm -rf "${B:?}" && mkdir -p $B/bin && cp -a $REPO/apps/photos $B/
	(cd $B/photos && make -j3 > build.log 2>&1; echo "photos: make exit=$? warnings=$(grep -c -E 'warning|error' build.log)"; grep -E 'warning|error' build.log | head)
	ln -sf $B/photos/g4-photos $B/bin/g4-photos
	# Stand-ins for what Photos opens: each notes how it was asked.
	for p in g4-mail g4-pictures; do
		printf '#!/bin/sh\necho "%s $*" >> %s/opened\n' "$p" "$T" > $B/bin/$p; chmod 755 $B/bin/$p
	done
	build_screen
	ls -la $B/photos/g4-photos | awk '{print $5, $9}' ;;
data)
	"$0" stop > /dev/null 2>&1
	rm -rf "${H:?}" && mkdir -p $H && gtk_settings
	python3 $REPO/scripts/tests/photos-data.py $H "${2:-3000}" "${3:-100}" ;;
fresh)
	rm -rf $H/.local/share/g4linux/photos $H/.cache/thumbnails $H/.config/g4linux/photos.ini
	echo "no index, no thumbnails" ;;
start)
	gtk_settings; start_screen ;;
photos)
	shift; gtk_settings; save_proc app $$; exec $B/photos/g4-photos "$@" ;;
shot)
	mkdir -p "$SHOTS"; $B/vmshot "$SHOTS/$2.png" ${3:-} ${4:-} ${5:-} ${6:-} && echo "$SHOTS/$2.png" ;;
x)
	shift; "$@" ;;
settled)
	settled ;;
pid)
	saved_procs app | tail -1 ;;
stop)
	stop_screen ;;
wipe)
	stop_screen > /dev/null
	rm -rf "${T:?}"
	echo wiped ;;
*)
	sed -n '3,15p' "$0" ;;
esac
