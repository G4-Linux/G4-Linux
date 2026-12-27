#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The menu of a program in the Dock (a right click) stays open while the program's last window closes, and its icon goes from the Dock with it.
# "Quit" does nothing then: it doesn't read what has gone, and quits no other program. Else it quits the one it was opened for, also when another
# has the same name (the menu bar's Quit too). In the build VM, with the address sanitizer (PLAIN=1: without), on a screen, a bus and a home of its own:
#   scripts/tests/dock-menu-gone.sh        (SHELL_SRC=FOLDER: another tree's shell; G4_BUILDROOT: the build root, for the pictures and the theme)
[ -n "${DOCK_GONE_BUS:-}" ] || DOCK_GONE_BUS=1 exec dbus-run-session -- bash "$0" "$@"
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d /var/tmp/dock-gone.XXXXXX) || exit 2; BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}; X=; S=; W=; pass=0 fail=0
cleanup() { for p in $W $S $X; do kill $p 2>/dev/null; done; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
mkdir -p $T/data $T/home/.config/g4linux $T/home/.config/gtk-3.0 $T/share/applications; mkdir -m 700 $T/runtime; cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $T/home/.config/gtk-3.0/settings.ini
touch $T/home/.config/g4linux/welcomed; cp -a "${SHELL_SRC:-shell}" $T/shell; rm -f $T/shell/g4-shell $T/shell/*.o
for n in one two; do printf '[Desktop Entry]\nType=Application\nName=Twin\nExec=true\nStartupWMClass=%s\n' $n > $T/share/applications/twin-$n.desktop; done
printf '[Kept]\nExec=touch %s/opened\nMatch=kept;\n[Trash]\nIcon=trash\nExec=true\n' $T > $T/home/.config/g4linux/dock.conf
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
A="-fsanitize=address -fno-omit-frame-pointer"; [ -z "${PLAIN:-}" ] || A=
make -s -C $T/shell g4-shell CFLAGS="-O1 -g $A" 2>&1 | grep -E 'warning|error' && exit 2
[ -x $T/shell/g4-shell ] || { echo "build failed: g4-shell"; exit 2; }
# Windows, by their program's name: "open NAME", "shut NAME", "front NAME", "where NAME" (the middle of its icon); it says "asked NAME" when one is asked to close
cat > $T/windows.c <<'C'
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static Display *d;
static Window win[20]; static char name[20][40]; static int n;
static Atom at(const char *s) { return XInternAtom(d, s, 0); }
static void list(void) { XChangeProperty(d, DefaultRootWindow(d), at("_NET_CLIENT_LIST"), XA_WINDOW, 32, PropModeReplace, (unsigned char *)win, n); XSync(d, 0); }
int main(void)
{
	d = XOpenDisplay(0);
	XSelectInput(d, DefaultRootWindow(d), SubstructureNotifyMask);
	setvbuf(stdout, 0, _IOLBF, 0);
	for (char line[80], who[40]; ;) {
		while (XPending(d)) {
			XEvent e;
			XNextEvent(d, &e);
			for (int i = 0; e.type == ClientMessage && e.xclient.message_type == at("_NET_CLOSE_WINDOW") && i < n; i++)
				if (win[i] == e.xclient.window) printf("asked %s\n", name[i]);
		}
		struct pollfd p[] = {{0, POLLIN, 0}, {ConnectionNumber(d), POLLIN, 0}};
		poll(p, 2, -1);
		if (!p[0].revents) continue;
		int k = 0; char c;
		while (read(0, &c, 1) == 1 && c != '\n') if (k < 79) line[k++] = c;
		if (!k) return 0;
		line[k] = 0;
		int i = 0;
		sscanf(strchr(line, ' '), " %39s", who);
		while (i < n && strcmp(name[i], who)) i++;
		if (line[0] == 'o') {
			XClassHint h = {who, who};
			win[n] = XCreateSimpleWindow(d, DefaultRootWindow(d), 100 + 40 * n, 100, 200, 100, 0, 0, 0xffffff);
			strcpy(name[n], who); XSetClassHint(d, win[n], &h); XStoreName(d, win[n], who); XMapWindow(d, win[n++]); list();
		} else if (line[0] == 's' && i < n) {
			XDestroyWindow(d, win[i]); n--;
			memmove(win + i, win + i + 1, (n - i) * sizeof *win); memmove(name + i, name + i + 1, (n - i) * sizeof *name); list();
		} else if (line[0] == 'f' && i < n) {
			XChangeProperty(d, DefaultRootWindow(d), at("_NET_ACTIVE_WINDOW"), XA_WINDOW, 32, PropModeReplace, (unsigned char *)(win + i), 1); XSync(d, 0);
		} else if (i < n) {
			Atom t; int f; unsigned long got, left; unsigned char *v = 0;
			XGetWindowProperty(d, win[i], at("_NET_WM_ICON_GEOMETRY"), 0, 4, 0, XA_CARDINAL, &t, &f, &got, &left, &v);
			long *g = (long *)v;
			got == 4 ? printf("at %ld %ld\n", g[0] + g[2] / 2, g[1] + g[3] / 2) : printf("at nowhere\n");
		}
	}
}
C
gcc -O1 -o $T/windows $T/windows.c -lX11 || exit 2
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset 3> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 200); do [ -s $T/display ] && break; sleep .2; done; [ -s $T/display ] || { echo "Xvfb didn't start"; exit 2; }
export DISPLAY=:$(cat $T/display) HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/share LANG=C.UTF-8 NO_AT_BRIDGE=1 GTK_MODULES= G4_SHELL_TEST=1 ASAN_OPTIONS=detect_leaks=0 G4_APPLICATIONS=$T/none
mkfifo $T/line; $T/windows < $T/line >> $T/said & W=$!; exec 4> $T/line
start() { $T/shell/g4-shell 2> $T/log > /dev/null & S=$!; for i in $(seq 200); do xdotool search --name '^menubar$' > /dev/null 2>&1 && break; sleep .3; done; sleep 5; xdotool mousemove 500 300; sleep 1; }
tell() { echo "$*" >&4; sleep ${WAIT:-1.5}; }
menu() { : > $T/said; WAIT=.5 tell where $1; set -- $(sed -n 's/^at //p' $T/said); [ "${2:-}" ] || return; xdotool mousemove $1 $2; sleep 1; xdotool click 3; sleep 1.5; [ -z "${SHOT:-}" ] || import -window root "$SHOT-$pass.png"; : > $T/said; }
last() { for i in $(seq ${1:-1}); do xdotool key Up; sleep .3; done; xdotool key Return; sleep 1.5; xdotool mousemove 500 300; sleep .5; }
is() { if [ "$2" = "$3" ]; then pass=$((pass + 1)); echo "ok   $1"; else fail=$((fail + 1)); echo "FAIL $1: \"$2\", not \"$3\""; fi; }
there() {     # (one that ended is started again, for what's still to be tried)
	local was=there; kill -0 $S 2>/dev/null || was=$(grep -a -m1 AddressSanitizer $T/log | sed 's/==[0-9]*==//' | cut -c1-60)
	is "$1" "${was:-it ended}" there; [ "$was" = there ] || { wait $S 2>/dev/null; start; }
}
start
tell open stays
menu stays; last
is "Quit, the ordinary way: the one asked" "$(cat $T/said)" "asked stays"
tell open gone; menu gone; tell shut gone; last
is "its window closed while the menu was open, then Quit: nothing is asked to close" "$(cat $T/said)" ""
there "  and the menu bar and Dock are still there"
tell open gone; menu gone; tell shut gone; tell open newcomer; last
is "the same, and another program has come meanwhile: that one isn't quit" "$(cat $T/said)" ""
there "  and the menu bar and Dock are still there"
tell open one; tell open two
menu two; last; is "two programs of one name: the second one's Quit is for the second" "$(cat $T/said)" "asked two"
menu one; last; is "  and the first one's for the first" "$(cat $T/said)" "asked one"
: > $T/said; tell front two; xdotool mousemove 72 10; sleep .5; xdotool click 1; sleep 1.5; [ -z "${SHOT:-}" ] || import -window root "$SHOT-bar.png"; last
is "  and the menu bar's is for the one in front" "$(cat $T/said)" "asked two"
tell open kept; menu kept; last 3
is "New Window, for a program kept in the Dock: it's started" "$(ls $T/opened 2>&1 | sed 's|.*/||')" opened
menu kept; tell shut kept; rm -f $T/opened; last 3
is "  also when its window has closed while the menu was open" "$(ls $T/opened 2>&1 | sed 's|.*/||')" opened
there "the menu bar and Dock are still there"
grep -a 'CRITICAL' $T/log | head -3
echo "The Dock's menu, its program gone: $pass passed, $fail failed"
[ $fail = 0 ]
