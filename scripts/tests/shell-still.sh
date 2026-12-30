#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Settings > Accessibility > Reduce motion in g4-shell (in the forge VM): with "motion=reduced" in _G4_ACCESS a program's
# icon doesn't hop when it's clicked, nor when a file is dropped on it; a notification is in its place at once; Launchpad
# opens at once. Without it each of them moves (so the test would see it). And beside a compositor that draws windows where they're
# said to go (_G4_MOVE_TO), a notification slides in and out by saying so: its window is really moved once, to its place.
#   scripts/tests/shell-still.sh        (G4_BUILDROOT: the build root, for the pictures and the theme)
[ -n "${STILL_BUS:-}" ] || STILL_BUS=1 exec dbus-run-session -- bash "$0" "$@"
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/shell-still.XXXXXX) || exit 2; BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}; X=; S=; V=; Q=; bad=0
cleanup() { for p in $Q $V $S $X; do kill $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
mkdir -p $T/data $T/home/.config/g4linux $T/home/.config/gtk-3.0 $T/share/applications; mkdir -m 700 $T/runtime
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null; rm -f $T/data/shell/dock.conf; mkdir -p $T/data/shell
printf '[Stilltest]\nIcon=text\nExec=g4-stilltest\nMatch=g4-stilltest;\n' > $T/data/shell/dock.conf
printf '#!/bin/sh\necho "$*" >> %s/ran\n' $T > $T/g4-stilltest; chmod 755 $T/g4-stilltest; echo words > $T/home/letter.txt
printf '[Desktop Entry]\nType=Application\nName=Stilltest\nExec=g4-stilltest %%U\nMimeType=text/plain;\n' > $T/share/applications/g4-stilltest.desktop
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $T/home/.config/gtk-3.0/settings.ini
touch $T/home/.config/g4linux/welcomed; cp -a shell $T/shell
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
make -s -C $T/shell g4-shell CFLAGS="-O1 -g" 2>&1 | grep -E 'warning|error' && exit 2
cat > $T/drag.c <<'C'
#include <gtk/gtk.h>
static void get(GtkWidget *w, GdkDragContext *c, GtkSelectionData *d, guint i, guint t, gpointer u) { (void)w; (void)c; (void)i; (void)t; char *l[] = {u, NULL}; gtk_selection_data_set_uris(d, l); }
int main(int n, char **a) { gtk_init(&n, &a); GtkWidget *w = gtk_window_new(GTK_WINDOW_POPUP), *e = gtk_event_box_new(); static GtkTargetEntry t = {"text/uri-list", 0, 0};
	gtk_container_add(GTK_CONTAINER(w), e); gtk_widget_set_size_request(e, 80, 80); gtk_window_move(GTK_WINDOW(w), 100, 300); gtk_drag_source_set(e, GDK_BUTTON1_MASK, &t, 1, GDK_ACTION_COPY);
	g_signal_connect(e, "drag-data-get", G_CALLBACK(get), a[1]); gtk_widget_show_all(w); gtk_main(); return 0; }
C
gcc -O1 -o $T/drag $T/drag.c $(pkg-config --cflags --libs gtk+-3.0) || exit 2
cat > $T/cm.c <<'C'
/* A compositor, as far as the shell can tell; for so many seconds, what is said on a banner (310 to 399 wide), and where X moves it. */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/select.h>
#include <time.h>
static int quiet(Display *d, XErrorEvent *e) { (void)d; (void)e; return 0; }
int main(int n, char **a)
{
	Display *d = XOpenDisplay(NULL); if (!d || n < 2) return 2;
	XSetErrorHandler(quiet);
	Window r = DefaultRootWindow(d), cm = XCreateSimpleWindow(d, r, -10, -10, 1, 1, 0, 0, 0), b = 0;
	Atom to = XInternAtom(d, "_G4_MOVE_TO", False);
	long one = 1; int said = 0, moved = 0, x = 0, last = -1, left = 0;
	XChangeProperty(d, cm, to, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&one, 1);
	XSetSelectionOwner(d, XInternAtom(d, "_NET_WM_CM_S0", False), cm, CurrentTime);
	XSelectInput(d, r, SubstructureNotifyMask); XSync(d, False); puts("up"); fflush(stdout);
	for (time_t end = time(NULL) + atoi(a[1]); time(NULL) < end;) {
		while (XPending(d)) {
			XEvent e; XNextEvent(d, &e);
			if (e.type == CreateNotify) XSelectInput(d, e.xcreatewindow.window, PropertyChangeMask);
			if (e.type == ConfigureNotify && e.xconfigure.width >= 310 && e.xconfigure.width < 400 && e.xconfigure.override_redirect) {
				if (e.xconfigure.window != b) { b = e.xconfigure.window; x = e.xconfigure.x; }
				else if (e.xconfigure.x != x) { moved++; x = e.xconfigure.x; }
			}
			if (e.type == PropertyNotify && e.xproperty.atom == to) {
				Atom t; int f; unsigned long k = 0, o; unsigned char *v = NULL;
				if (e.xproperty.state == PropertyDelete) { left = 0; last = -1; continue; }
				if (XGetWindowProperty(d, e.xproperty.window, to, 0, 2, False, XA_CARDINAL, &t, &f, &k, &o, &v) == Success && v && k == 2 && ((long *)v)[0] != last) { last = ((long *)v)[0]; said++; left = x; }
				if (v) XFree(v);
			}
			if (e.type == DestroyNotify && e.xdestroywindow.window == b) left = 0;
		}
		fd_set s; struct timeval t = {0, 50000}; FD_ZERO(&s); FD_SET(ConnectionNumber(d), &s); select(ConnectionNumber(d) + 1, &s, NULL, NULL, &t);
	}
	printf("%d %d %d %d\n", said, moved, x, left);
	return 0;
}
C
gcc -O1 -o $T/cm $T/cm.c -lX11 || exit 2
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset 3> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .2; done; [ -s $T/display ] || { echo "Xvfb didn't start"; exit 2; }
export DISPLAY=:$(cat $T/display) HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/share PATH=$T:$PATH LANG=C.UTF-8 NO_AT_BRIDGE=1 GTK_MODULES= G4_SHELL_TEST=1 G4_SHELL_TIMING=1
$T/shell/g4-shell 2> $T/log > /dev/null & S=$!
for i in $(seq 100); do xdotool search --name '^menubar$' > /dev/null 2>&1 && break; sleep .3; done; sleep 4
$T/drag "file://$T/home/letter.txt" 2> /dev/null & Q=$!
said() { tr -d '\000' < $T/log | grep -ac -- "$1"; }
# the icon's place in the Dock: where the shell says the pointer is over it
at=; for x in $(seq 380 12 640); do n=$(said 'over Stilltest'); xdotool mousemove $x 742; sleep .15; [ "$(said 'over Stilltest')" -gt "$n" ] && { at=$((x + 10)); break; }; done
[ -n "$at" ] || { echo "the Dock's icon wasn't found"; tail -5 $T/log; exit 2; }
away() { xdotool mousemove 500 300; sleep 1.5; }
# how many of the looks at the icon in 1.5 s (over the tag's and the pointer's place too) differ from the one before
looks() { local i a b= n=0; for i in $(seq 9); do a=$(import -window root -crop 90x90+$((at - 45))+678 rgb:- | md5sum); [ -n "$b" ] && [ "$a" != "$b" ] && n=$((n + 1)); b=$a; sleep .06; done; echo $n; }
click() { xdotool mousemove $at 742; sleep 1; xdotool click 1; xdotool mousemove 500 300; sleep .2; looks; }
drop() { xdotool mousemove 140 340 mousedown 1; sleep .3; for i in 1 2 3 4 5; do xdotool mousemove $((140 + 20 * i)) $((340 + 40 * i)); sleep .1; done
	for i in 1 2 3 4 5 6; do xdotool mousemove $((at - 6 + i)) 742; sleep .2; done; xdotool mouseup 1; sleep .15; xdotool mousemove 500 300; sleep .2; looks; }
note() {  # how many places a notification is seen at, sliding in
	timeout 4 xev -root -event substructure > $T/xev 2>/dev/null & V=$!; sleep 1
	gdbus call --session --dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications --method org.freedesktop.Notifications.Notify t 0 '' Backups Finished '[]' '{}' 1200 > /dev/null
	wait $V; V=; grep -A2 '^ConfigureNotify' $T/xev | grep -oE '\([0-9]+,[0-9]+\), width 3[0-9][0-9]' | sort -u | wc -l; }
pad() { local n; n=$(said 'launchpad: opened in'); $T/shell/g4-shell --open launchpad; sleep 3; import -window root $T/pad-$1.png; n=$(($(said 'launchpad: opened in') - n)); xdotool key Escape; sleep 2; echo $n; }
ran() { wc -l < $T/ran 2>/dev/null || echo 0; }
export G4_LAUNCHPAD_DRAWN=1
away; c0=$(click); away; r=$(ran); d0=$(drop); r0=$(($(ran) - r)); away; n0=$(note); p0=$(pad moving)
# beside a compositor: said, not moved
$T/cm 6 > $T/cm.out & V=$!; for i in $(seq 50); do grep -q up $T/cm.out && break; sleep .1; done; sleep 1
gdbus call --session --dest org.freedesktop.Notifications --object-path /org/freedesktop/Notifications --method org.freedesktop.Notifications.Notify t 0 '' Backups Finished '[]' '{}' 1200 > /dev/null
wait $V; V=; read s0 m0 x0 l0 < <(tail -n 1 $T/cm.out); sleep 1
xprop -root -f _G4_ACCESS 8u -set _G4_ACCESS "text=130 motion=reduced"; sleep 1
away; c1=$(click); away; r=$(ran); d1=$(drop); r1=$(($(ran) - r)); away; n1=$(note); p1=$(pad reduced)
is() { if [ "$2" -ge "$3" ] && [ "$4" -le "$5" ]; then echo "ok   $1: $2 without it, $4 with it"; else echo "FAIL $1: $2 without it (at least $3), $4 with it (at most $5)"; bad=1; fi; }
is "a click: how often the icon changed" $c0 3 $c1 1
is "a file dropped: how often the icon changed" $d0 3 $d1 1
[ $r0 = 1 ] && [ $r1 = 1 ] && grep -q letter.txt $T/ran && echo "ok   the program was given the file both times" || { echo "FAIL the dropped file: opened $r0 and $r1 times"; bad=1; }
# (off the screen, in its place, and off again)
is "a notification: places it was seen at" $n0 8 $n1 3
[ "$s0" -ge 12 ] && [ "$m0" = 1 ] && [ "$l0" = 0 ] && echo "ok   a notification beside a compositor: $s0 places said, in and out, its window moved once (to $x0)" ||
	{ echo "FAIL a notification beside a compositor: $s0 places said (at least 12), its window moved $m0 times (once), left said: $l0"; bad=1; }
is "Launchpad: opened by stages" $p0 1 $p1 0
d=$(compare -metric AE $T/pad-moving.png $T/pad-reduced.png null: 2>&1 | cut -d' ' -f1); [ "${d%%.*}" -lt 400 ] && echo "ok   Launchpad open looks the same ($d pixels: the clock)" || { echo "FAIL Launchpad open: $d pixels differ"; bad=1; }
kill -0 $S 2>/dev/null && echo "ok   the shell is still up" || { echo "FAIL the shell went"; tail -5 $T/log; bad=1; }
exit $bad
