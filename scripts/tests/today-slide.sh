#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Today's panel slides in once it's drawn, never before: on a G4 it came in showing whatever the graphics memory held (today-slide.c, with
# Today's own code, its drawing held up). A home and a screen of its own. In the VM:   make -C apps/today && scripts/tests/today-slide.sh
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/today-slide.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X; rm -rf "${W:?}"' EXIT
Xvfb -displayfd 3 -screen 0 800x600x24 -nolisten tcp 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
P="gtk+-3.0 libical libsoup-3.0 json-glib-1.0 x11"
cc -std=gnu11 -g -Wall -Wextra -I$S/apps/today $(pkg-config --cflags $P) -o $W/slide $S/scripts/tests/today-slide.c \
	$(cd $S/apps/today && ls -d $PWD/*.o | grep -v -e /main.o -e /panel.o -e /test.o) $(pkg-config --libs $P) -lm || exit 1
export HOME=$W XDG_RUNTIME_DIR=$W DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 DBUS_SESSION_BUS_ADDRESS=disabled: G4_TODAY_NO_NETWORK=1
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY G4_TODAY_NO_SLIDE
$W/slide 2> $W/said; e=$?
[ $e = 0 ] || tail -5 $W/said
exit $e
