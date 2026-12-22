#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A reminder moved to another list can still be ticked in Today, which kept its row (today-moved.c, with Today's own code). A home
# and a screen of its own. In the VM:   make -C apps/today && scripts/tests/today-moved.sh
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/today-moved.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X; rm -rf "${W:?}"' EXIT
Xvfb -displayfd 3 -screen 0 800x600x24 -nolisten tcp 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
P="gtk+-3.0 libical libsoup-3.0 json-glib-1.0"
cc -std=gnu11 -g -Wall -Wextra -I$S/apps/today $(pkg-config --cflags $P) -o $W/moved $S/scripts/tests/today-moved.c \
	$(cd $S/apps/today && ls -d $PWD/{weather,places,settings,data}.o) $(pkg-config --libs $P) -lm || exit 1
export HOME=$W XDG_RUNTIME_DIR=$W DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 DBUS_SESSION_BUS_ADDRESS=disabled: G4_TODAY_NO_NETWORK=1
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY
$W/moved
