#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The screen locks whoever holds the keyboard and pointer, and nothing typed at the lock screen
# reaches them: in the forge VM, on a private Xvfb, under g4-wm and g4-compositor.
#   scripts/tests/lock-menu.sh [LOCKDIR]      (default apps/lock; an older copy, to see it fail)
# For each of: a GTK program's menu open; g4-shell's own menu open; a program holding the root
# window's keyboard and pointer (nothing makes it let go):
#   the Mac about to sleep: g4-sleep's own `lock` goes on only with the cover up, and at once;
#   the screen isn't the desktop any more; keys (from the X server's real keyboard, as the person's
#   are, not XTEST's) unlock it, and none of them reaches the program; afterwards the program still
#   gets keys, and the X server's keyboards are as they were.
# Then: the locker killed while locked; a lock screen that's broken; no password ever needed.
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh
SRC=$(realpath "${1:-apps/lock}"); BR=$HOME/work/buildroot-ppc
T=$(mktemp -d /var/tmp/lock-menu.XXXXXX); X=; G=(); L=; fail=0
cleanup() { [ -n "$L" ] && kill -9 $L 2>/dev/null; group_stop "${G[@]}"; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf --one-file-system "$T"; }
trap cleanup EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mkdir -p $T/{home/.config/g4linux,run,bin,data/shell}; chmod 700 $T/run; touch $T/home/.config/g4linux/welcomed
cp -r "$SRC" $T/lock; cp -r apps/wm $T/wm; cp -r shell $T/shell
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null; rm -f $T/data/shell/dock.conf; cp shell/dock.conf $T/data/shell/
DATA=$T/data; [ -n "$BUILT" ] && { mkdir -p $BUILT; DATA=$BUILT/data; rm -rf $DATA; cp -a $T/data $DATA; }
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$DATA\"|" $T/shell/g4-shell.c
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' shell/g4-compositor.c > $T/c.c
{ make -C $T/lock clean; make -C $T/lock -j2 LIBEXECDIR=$T/lock SAVERDIR=$T/lock/savers g4-lock g4-lock-ui && if [ -x "$BUILT/g4-shell" ]; then
	cp $BUILT/g4-shell $T/shell/; cp $BUILT/g4-wm $T/wm/; cp $BUILT/g4-compositor $T/; else   # (BUILT=FOLDER: those three kept there between runs)
	make -C $T/wm g4-wm && make -C $T/shell CFLAGS="-O1" g4-shell &&
	gcc -O2 -std=gnu11 -o $T/g4-compositor $T/c.c $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm && { [ -z "$BUILT" ] || cp $T/shell/g4-shell $T/wm/g4-wm $T/g4-compositor $BUILT/; }; fi; } > $T/build.log 2>&1 || { grep -m3 error $T/build.log; exit 2; }
printf '#!/bin/sh\np=$(cat); [ "$p" = "$(cat %s/password)" ] && { echo ok; exit 0; }\necho "$p" >> %s/wrong; echo fail; exit 1\n' $T $T > $T/lock/g4-lock-auth; chmod +x $T/lock/g4-lock-auth; printf g4testz > $T/password; : > $T/wrong
opens() { local i; for i in $(seq 60); do [ "$(state)" = unlocked ] && break; [ -s $T/wrong ] && { sleep 1; break; }; sleep .5; done; state; [ -s $T/wrong ] && echo "(what came: $(tr '\n' ' ' < $T/wrong))"; : > $T/wrong; }   # (a busy machine is slow; a wrong password isn't waited for)
# The keys, from the server's own keyboard device; and the program that won't let go.
# They're found in the person's own layout, the one in use, with Shift or AltGr where the letter needs it.
cat > $T/keys.c <<'C'
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XInput.h>
#include <X11/extensions/XTest.h>
#include <xkbcommon/xkbcommon.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
static Display *d; static XDevice *k;
static void go(KeyCode c, int down) { XTestFakeDeviceKeyEvent(d, k, c, down, 0, 0, 0); XSync(d, 0); usleep(15000); }
int main(int c, char **v)
{
	setlocale(LC_ALL, "C.UTF-8"); d = XOpenDisplay(0);
	int n, lo, hi, bad = 0;
	XkbStateRec st; XkbGetState(d, XkbUseCoreKbd, &st);
	if (c > 1 && !strcmp(v[1], "--state")) { printf("layout %d, locks %x\n", st.group, st.locked_mods); return 0; }
	XDeviceInfo *l = XListInputDevices(d, &n);
	for (int i = 0; i < n; i++)
		if (!strcmp(l[i].name, "Xvfb keyboard") || !strcmp(l[i].name, "Xvfb virtual keyboard")) k = XOpenDevice(d, l[i].id);
	if (!k || c < 2) return 2;
	XDisplayKeycodes(d, &lo, &hi);
	wchar_t w[200]; mbstowcs(w, v[1], 200);
	for (wchar_t *p = w; *p; p++) {
		KeySym want = *p == '\n' ? XK_Return : *p == '\t' ? XK_Caps_Lock : 0, got;
		int code = 0, level = 0;
		for (int lv = 0; lv < 4 && !code; lv++)
			for (int kc = lo; kc <= hi && !code; kc++)
				if ((got = XkbKeycodeToKeysym(d, kc, want ? 0 : st.group, lv)) && (want ? got == want : xkb_keysym_to_utf32(got) == (unsigned)*p)) code = kc, level = lv;
		if (!code) { fprintf(stderr, "no key for %x\n", (unsigned)*p); bad = 1; continue; }
		KeyCode sh = XKeysymToKeycode(d, XK_Shift_L), gr = XKeysymToKeycode(d, XK_ISO_Level3_Shift);
		if (level & 1) go(sh, 1);
		if (level & 2) go(gr, 1);
		go(code, 1); go(code, 0);
		if (level & 2) go(gr, 0);
		if (level & 1) go(sh, 0);
	}
	return bad;
}
C
cat > $T/hold.c <<'C'
#include <X11/Xlib.h>
#include <stdio.h>
#include <unistd.h>
int main(void)
{
	Display *d = XOpenDisplay(0);
	Window r = DefaultRootWindow(d);
	int k, p;
	while ((k = XGrabKeyboard(d, r, False, GrabModeAsync, GrabModeAsync, CurrentTime)) | (p = XGrabPointer(d, r, False, ButtonPressMask, GrabModeAsync, GrabModeAsync, None, None, CurrentTime))) usleep(50000);
	puts("holding"); fflush(stdout);
	for (XEvent e;;) { XNextEvent(d, &e); if (e.type == KeyPress) { printf("key %s\n", XKeysymToString(XLookupKeysym(&e.xkey, 0))); fflush(stdout); } }
}
C
# A program with a menu bar and a field; it says every key it's given, in the menu or not.
cat > $T/app.py <<'P'
import gi, sys
gi.require_version("Gtk", "3.0")
from gi.repository import Gtk
def key(w, e): print("key", e.string or e.keyval, flush=True)
w = Gtk.Window(title="app"); w.set_default_size(500, 200); b = Gtk.Box(orientation=1); w.add(b)
bar = Gtk.MenuBar(); top = Gtk.MenuItem(label="File"); m = Gtk.Menu(); top.set_submenu(m); bar.append(top)
for t in ("_Give it away", "4 of them", "_Test", "_Erase"):
    i = Gtk.MenuItem(label=t, use_underline=True); i.connect("activate", lambda i: print("chose", i.get_label(), flush=True)); m.append(i)
m.connect("key-press-event", key); m.connect("map", lambda *a: print("menu open", flush=True)); m.connect("unmap", lambda *a: print("menu closed", flush=True))
b.pack_start(bar, 0, 0, 0); en = Gtk.Entry(); b.add(en); w.connect("key-press-event", key)
w.show_all(); w.move(300, 300); en.grab_focus(); print("up", flush=True); Gtk.main()
P
# A program that sets its cursor on every pointer it has heard of, as GTK does: it hears of them now,
# and sets them once told. (One that's gone by then is an X error, which stops a program.)
cat > $T/heard.c <<'C'
#include <X11/extensions/XInput2.h>
#include <stdio.h>
int main(void)
{
	Display *d = XOpenDisplay(0);
	int a = 2, b = 2, n;
	XIQueryVersion(d, &a, &b);
	XIDeviceInfo *l = XIQueryDevice(d, XIAllMasterDevices, &n);
	Window w = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 9, 9, 0, 0, 0);
	Cursor c = XCreateFontCursor(d, 2);
	puts("heard"); fflush(stdout); getchar();
	for (int i = 0; i < n; i++)
		if (l[i].use == XIMasterPointer) XIDefineCursor(d, l[i].deviceid, w, c);
	XSync(d, 0); puts("fine"); return 0;
}
C
gcc -o $T/heard $T/heard.c -lX11 -lXi && gcc -o $T/keys $T/keys.c -lX11 -lXi -lXtst -lxkbcommon && gcc -o $T/hold $T/hold.c -lX11 || exit 2
# g4-sleep as root would run it, with a stand-in for root's g4-lock --sleep --covered: it signals the locker, only ours, and
# waits for its note. (The real one: lock-early.sh. pgrep is for an older g4-sleep, which looked for itself.)
printf '#!/bin/sh\n[ "$2" = g4-lock ] && [ -n "$(cat %s/pid)" ] && exec cat %s/pid\nexit 1\n' $T $T > $T/bin/pgrep
cat > $T/bin/tell <<TELL
#!/bin/sh
n=0; while :; do [ \$((n % 20)) != 0 ] || kill -s RTMIN+1 \$(cat $T/pid); [ "\$2" = --covered ] || exit 0; sleep .05
	[ -z "\$(ls $T/run/g4-lock/locked* $T/run/g4-lock/open* 2>/dev/null)" ] || exit 0; n=\$((n + 1)); [ \$n -lt \$((G4_SLEEP_LIMIT * 20)) ] || exit 1; done
TELL
 printf '#!/bin/sh\nshift 2; echo "$*" >> %s/log.sleep\n' $T > $T/bin/logger; chmod +x $T/bin/*
gosleep() { local a=$(date +%s%N); PATH=$T/bin:$PATH G4_LOCK_BIN=$T/bin/tell G4_SLEEP_LIMIT=$1 sh $T/lock/g4-sleep lock; TOOK=$((($(date +%s%N) - a) / 1000000)); }
export HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_RUNTIME_DIR=$T/run XDG_DATA_DIRS=$BR/usr/share:/usr/local/share:/usr/share NO_AT_BRIDGE=1 LANG=C.UTF-8 G4_SHELL_TEST=1
D=; for n in $(seq 261 290); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
Xvfb :$D -screen 0 1024x768x24 -noreset -nolisten tcp +extension Composite > /dev/null 2>&1 & X=$!; sleep 2; export DISPLAY=:$D
xsetroot -solid '#3a5a80'; setxkbmap de; xset r off   # (z and y change places: the lock screen must have the person's layout; and no key repeat, on a busy machine)
setsid $T/wm/g4-wm > $T/log.wm 2>&1 & G+=($!); sleep 1
setsid $T/g4-compositor --debug > $T/log.comp 2>&1 & G+=($!); sleep 2
GTK_THEME=Adwaita setsid python3 $T/app.py > $T/app 2>&1 & APP=$!; G+=($APP)
GTK_THEME=G4 setsid dbus-run-session -- $T/shell/g4-shell > $T/log.shell 2>&1 & G+=($!)
for i in $(seq 60); do grep -q up $T/app && [ "$(import -window root -crop 300x22+0+0 +repage png:- | convert - -format %k info:)" -gt 2 ] && break; sleep 1; done; sleep 3
conf() { printf 'display-sleep=0\nscreen-saver=0\nrequire-password=%s\n' $1 > $T/home/.config/g4linux/lock; }
locker() { (exec -a g4-lock $T/lock/g4-lock --session) >> $T/log.lock 2>&1 & L=$!; echo $L > $T/pid; for i in $(seq 40); do $T/keys "" 2>/dev/null; xprop -root _G4_LOCK_STATE 2>/dev/null | grep -q '"' && break; sleep .1; done; sleep 1; }
state() { $T/lock/g4-lock --status; }
devices() { xinput list --short | grep -v g4-lock | sed 's/id=[0-9]*//' | tr -s ' \t' ' '; }
same() { import -window root $T/now.png; local d=$(compare -metric AE -fuzz 4% $T/desk.png $T/now.png /dev/null 2>&1); echo $((100 - ${d%%.*} * 100 / (1024 * 768))); }
at() { xdotool mousemove $1 $2 click 1; sleep 1.5; }
grabbed() { python3 - <<'P'
import ctypes as C
x = C.CDLL("libX11.so.6"); x.XOpenDisplay.restype = C.c_void_p; d = C.c_void_p(x.XOpenDisplay(None)); r = C.c_ulong(x.XDefaultRootWindow(d))
print("held" if x.XGrabKeyboard(d, r, 0, 1, 1, C.c_ulong(0)) else "free")
P
}
board() { setxkbmap -query | tr -s ' \n' ' '; xset q | grep -E 'auto repeat|LED|repeating' | tr -s ' \n' ' '; $T/keys --state; xkbcomp -w0 -xkb :$D - 2>/dev/null | sed '/^xkb_geometry/,$d' | md5sum; }
conf 0; locker; before=$(devices); whole=$(board)
one() {   # NAME; the log of what it's given; the menu is open, or it's holding
	import -window root $T/desk.png; ok "$1 has the keyboard" "$(grabbed)" held; : > $T/log.sleep
	gosleep 5; st=$(state); ok "g4-sleep goes on with the screen locked (${TOOK} ms)" "$st" locked
	ok "and nothing to complain of" "$(cat $T/log.sleep)" ""
	rm -f $T/go; mkfifo $T/go; $T/heard < $T/go > $T/heard.log 2>&1 & W=$!; exec 9> $T/go
	for i in $(seq 40); do grep -q heard $T/heard.log && break; sleep .2; done
	s=$(same); ok "the desktop is covered ($s% the same)" "$([ $s -lt 60 ] && echo yes || echo no)" yes
	n=$(wc -l < $2); $T/keys g4te; sleep .3; $T/keys 'stz
'; sleep 2.5
	ok "none of what's typed reaches it" "$(tail -n +$((n + 1)) $2 | grep -E '^(key|chose)' | tr '\n' ' ')" ""
	ok "the password unlocks" "$(opens)" unlocked; ok "the X server's keyboards are as they were" "$(devices)" "$before"
	ok "and the layout, key repeat and map (what Settings reads, too)" "$(board)" "$whole"
	echo go >&9; exec 9>&-; wait $W; ok "a program that sets its cursor on every pointer carries on" "$(tail -1 $T/heard.log)" fine
	[ "$(state)" = unlocked ] || { kill -9 $L; rm -f $T/run/g4-lock/*; xprop -root -remove _G4_LOCK_STATE; locker; }
}
echo "== A GTK program's menu"
A=$(xdotool search --name '^app$' | tail -1); n=$(wc -l < $T/app); for i in $(seq 40); do xdotool windowactivate $A; sleep 1; $T/keys y; sleep .5; tail -n +$((n + 1)) $T/app | grep -q key && break; done; ok "(a key typed does reach the program before)" "$(tail -n +$((n + 1)) $T/app | head -1)" "key y"
x=$(($(xwininfo -id $A | awk '/Absolute upper-left X/ {print $NF}') + 20)); y=$(($(xwininfo -id $A | awk '/Absolute upper-left Y/ {print $NF}') + 12))   # (xdotool counts the frame twice)
for i in $(seq 20); do at $x $y; sleep 1; [ "$(grep -c 'menu open' $T/app)" -gt "$(grep -c 'menu closed' $T/app)" ] && [ "$(grabbed)" = held ] && break; done
[ -n "$KEEP" ] && import -window root $KEEP/menu.png; grep -q 'menu open' $T/app || echo "   (the menu didn't open)"
one "The menu" $T/app
sleep 1; $T/keys x; xdotool key Escape; sleep .5; xdotool windowactivate $A; sleep .5; n=$(wc -l < $T/app); $T/keys q; sleep .5
ok "the program carries on: a key typed reaches it" "$(tail -n +$((n + 1)) $T/app | tr '\n' ' ')" "key q "
echo "== g4-shell's menu"
for i in $(seq 20); do at 20 11; sleep 1; [ "$(grabbed)" = held ] && break; done
one "The menu" $T/log.shell; ok "the menu has closed" "$(grabbed)" free
if [ -f shell/keynav.h ]; then for k in "m the menu bar" "d the Dock"; do
	echo "== The shell holding the keyboard: ${k#* } chosen by key"
	for i in $(seq 20); do xdotool key ctrl+alt+${k%% *}; sleep 1; [ "$(grabbed)" = held ] && break; done
	one "It" $T/log.shell; ok "the shell has let go" "$(grabbed)" free
done; fi
# The person's own keyboard: the password in their layout, and everything about it as it was.
# (What's said to the lock screen's window is kept, for the Caps Lock warning.)
mv $T/lock/g4-lock-ui $T/lock/ui.real; printf '#!/bin/sh\ntee -a %s/ui.in | exec %s/lock/ui.real "$@"\n' $T $T > $T/lock/g4-lock-ui; chmod +x $T/lock/g4-lock-ui
# (Held by a program that never lets go: g4-shell's menu does by itself, and then our own keyboard isn't used.)
menu() { local i; setsid $T/hold > $T/held 2>&1 & HB=$!; for i in $(seq 60); do grep -q holding $T/held && return; sleep .5; done; echo "   (nothing holds it)"; }
let_go() { group_stop $HB; wait $HB 2>/dev/null; }
ours() { xinput list --short | awk '/g4-lock keyboard/ {f = 1; next} f && /Xvfb/ {print "yes"}'; }
layout() {   # NAME, LAYOUT, OPTION, LAYOUT IN USE (0, 1), PASSWORD
	echo "== The person's keyboard: $1"; setxkbmap -layout "$2" -option "" ${3:+-option "$3"}; xset r rate 333 27; xset r off; $T/group $4; printf %s "$5" > $T/password
	b1=$(board); menu; gosleep 5; ok "locked, on our own keyboard" "$(state) $(ours)" "locked yes"; $T/keys "$5
"; sleep 2.5; ok "the password, typed in that layout, unlocks" "$(opens)" unlocked
	b2=$(board); ok "layout, options, the one in use, key repeat, map: as they were" "$b2" "$b1"
	[ "$(state)" = unlocked ] || { kill -9 $L; rm -f $T/run/g4-lock/*; xprop -root -remove _G4_LOCK_STATE; locker; }; let_go; }
printf '#include <X11/XKBlib.h>\n#include <stdlib.h>\nint main(int c, char **v) { Display *d = XOpenDisplay(0); XkbLockGroup(d, XkbUseCoreKbd, atoi(v[1])); XSync(d, 0); return 0; }\n' > $T/group.c; gcc -o $T/group $T/group.c -lX11
layout "German, with an AltGr sign" de "" 0 'zyß@Z'
layout "German, Command and Control changed over" de ctrl:swap_lwin_lctl 0 'zyß@Z'
layout "two layouts, the second in use" us,de grp:alt_shift_toggle 1 'zyß@Z'
layout "Russian beside US, the second in use" us,ru "" 1 'яЖё'
echo "== Caps Lock"; setxkbmap -layout de -option ""; xset r off; $T/group 0; printf 'abZ' > $T/password; $T/keys "$(printf '\t')"
ok "it's on" "$($T/keys --state)" "layout 0, locks 2"; : > $T/ui.in; menu; gosleep 5; ok "locked, on our own keyboard" "$(state) $(ours)" "locked yes"; $T/keys a; sleep .5
ok "the lock screen warns of it" "$(grep '^caps' $T/ui.in | tail -1)" "caps 1"; $T/keys 'bZ
'; sleep 3; ok "typed with it on: not the password" "$(state) $(cat $T/wrong)" "locked ABz"; : > $T/wrong
sleep 6; $T/keys "$(printf '\t')"; sleep .3; $T/keys 'abZ
'; sleep 3; ok "the warning goes, switched off there" "$(grep '^caps' $T/ui.in | tail -1)" "caps 0"; ok "and the password unlocks" "$(opens)" unlocked
ok "it's off for everyone then" "$($T/keys --state)" "layout 0, locks 0"; let_go
[ "$(state)" = unlocked ] || { kill -9 $L; rm -f $T/run/g4-lock/*; xprop -root -remove _G4_LOCK_STATE; locker; }
setxkbmap -layout de -option ""; xset r off; printf g4testz > $T/password; whole=$(board)
echo "== A program holding the root window"
setsid $T/hold > $T/hold.log & H=$!; sleep 1; one "It" $T/hold.log; n=$(wc -l < $T/hold.log); $T/keys z; sleep .3
ok "unlocked, it has the keyboard again" "$(tail -n +$((n + 1)) $T/hold.log)" "key z"
echo "== The locker killed while locked, that program still holding"
gosleep 5; kill -9 $L; wait $L 2>/dev/null; n=$(wc -l < $T/hold.log); $T/keys abc; locker; ok "locked again" "$(state)" locked
$T/keys 'g4testz
'; sleep 2.5; ok "none of it reached the program" "$(tail -n +$((n + 1)) $T/hold.log)" ""; ok "the password unlocks" "$(opens)" unlocked; ok "the keyboards are back" "$(devices)" "$before"
group_stop $H; [ "$(state)" = unlocked ] || { kill -9 $L; rm -f $T/run/g4-lock/*; xprop -root -remove _G4_LOCK_STATE; locker; }
echo "== A broken lock screen, and no password"
: > $T/log.sleep; kill -STOP $L; gosleep 4; kill -CONT $L; ok "one that never answers: waited for, to the limit (${TOOK} ms)" "$([ $TOOK -ge 4000 ] && [ $TOOK -lt 20000 ] && echo yes)" yes
ok "and said so" "$(grep -c 'sleeping all the same' $T/log.sleep)" 1; sleep 1; $T/keys 'g4testz
'; sleep 2
conf never; sleep 1; gosleep 8; ok "no password ever needed: no wait (${TOOK} ms), not locked" "$([ $TOOK -lt 3000 ] && state)" unlocked
ok "the first program is still running" "$(kill -0 $APP 2>/dev/null && echo yes)" yes
[ -n "$KEEP" ] && cp -r $T/log* $T/app $T/hold.log $KEEP/
[ $fail = 0 ] && echo "LOCK MENU: passed" || echo "LOCK MENU: FAILED"
exit $fail
