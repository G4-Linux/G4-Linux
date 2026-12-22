#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A window whose program is on another session bus (shown here from another Mac over SSH, or given a bus of its own) leaves g4-shell at
# rest (in the forge VM): the Dock looked for its name on ours, found it missing, read every window again, and began again, for ever.
# And a program on our own bus still keeps its place in the Dock with no window open, until it ends.
#   scripts/tests/shell-otherbus.sh        (G4_BUILDROOT: the build root, for the pictures and the theme)
[ -n "${OTHERBUS_BUS:-}" ] || OTHERBUS_BUS=1 exec dbus-run-session -- bash "$0" "$@"
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/shell-otherbus.XXXXXX) || exit 2; BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}; X=; S=; W=; bad=0
cleanup() { for p in $W $S $X; do kill $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
mkdir -p $T/data $T/home/.config/g4linux $T/home/.config/gtk-3.0; mkdir -m 700 $T/runtime; cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $T/home/.config/gtk-3.0/settings.ini
touch $T/home/.config/g4linux/welcomed; cp -a shell $T/shell
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
make -s -C $T/shell g4-shell CFLAGS="-O1 -g" 2>&1 | grep -E 'warning|error' && exit 2
# program NAME: a window that says its program is NAME on the session bus ("ours": its real one); a line on its input closes the window
cat > $T/program.c <<'C'
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <gio/gio.h>
#include <string.h>
#include <unistd.h>
static Display *d;
static void text(Window w, const char *p, const char *s) { XChangeProperty(d, w, XInternAtom(d, p, 0), XInternAtom(d, "UTF8_STRING", 0), 8, PropModeReplace, (const unsigned char *)s, strlen(s)); }
static void list(Window *w, int n) { XChangeProperty(d, DefaultRootWindow(d), XInternAtom(d, "_NET_CLIENT_LIST", 0), XA_WINDOW, 32, PropModeReplace, (unsigned char *)w, n); XSync(d, 0); }
int main(int n, char **a) { d = XOpenDisplay(0); Window w = XCreateSimpleWindow(d, DefaultRootWindow(d), 200, 150, 300, 200, 0, 0, 0xffffff); XClassHint h = {"otherbus", "Otherbus"}; char c;
	GDBusConnection *b = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL); XSetClassHint(d, w, &h); text(w, "_GTK_APPLICATION_OBJECT_PATH", "/org/g4linux/otherbus");
	text(w, "_GTK_UNIQUE_BUS_NAME", n > 1 && strcmp(a[1], "ours") ? a[1] : g_dbus_connection_get_unique_name(b)); XMapWindow(d, w); list(&w, 1);
	if (read(0, &c, 1) < 1) pause(); list(&w, 0); XDestroyWindow(d, w); XSync(d, 0); pause(); return 0; }
C
gcc -O1 -o $T/program $T/program.c $(pkg-config --cflags --libs gio-2.0 x11) || exit 2
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset 3> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .2; done; [ -s $T/display ] || { echo "Xvfb didn't start"; exit 2; }
export DISPLAY=:$(cat $T/display) HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$BR/usr/share:/usr/share PATH=$T:$PATH LANG=C.UTF-8 NO_AT_BRIDGE=1 GTK_MODULES= G4_SHELL_TEST=1
$T/shell/g4-shell 2> $T/log > /dev/null & S=$!
for i in $(seq 100); do xdotool search --name '^menubar$' > /dev/null 2>&1 && break; sleep .3; done; sleep 4; xdotool mousemove 500 300; sleep 1
dock() { import -window root -crop 1024x92+0+676 rgb:- | md5sum | cut -c1-12; }
used() { local a b; a=$(awk '{print $14 + $15}' /proc/$S/stat); sleep 5; b=$(awk '{print $14 + $15}' /proc/$S/stat); echo $((b - a)); }   # hundredths of a second in 5 s
is() { if [ "$2" ]; then echo "ok   $1"; else echo "FAIL $1"; bad=1; fi; }
none=$(dock); u0=$(used)
$T/program :1.99999 < /dev/null 2> /dev/null & W=$!; sleep 2; other=$(dock); u1=$(used)
is "a program on another bus is in the Dock" "$([ $other != $none ] && echo y)"
is "and the shell rests: $u1 hundredths of a second in 5 s ($u0 before it)" "$([ $u1 -le $((u0 + 15)) ] && echo y)"
kill $W; wait $W 2>/dev/null; W=; xprop -root -remove _NET_CLIENT_LIST; sleep 2
is "closed, it has gone from the Dock" "$([ "$(dock)" = $none ] && echo y)"
mkfifo $T/line; $T/program ours < $T/line 2> /dev/null & W=$!; exec 4> $T/line; sleep 2; ours=$(dock); echo >&4; sleep 2; kept=$(dock)
is "a program on our bus is in the Dock" "$([ $ours != $none ] && echo y)"
is "and stays there while it runs with its window closed" "$([ $kept != $none ] && echo y)"
kill $W; wait $W 2>/dev/null; W=; sleep 2
is "ended, it has gone from the Dock" "$([ "$(dock)" = $none ] && echo y)"
kill -0 $S 2>/dev/null && echo "ok   the shell is still up" || { echo "FAIL the shell went"; tail -5 $T/log; bad=1; }
exit $bad
