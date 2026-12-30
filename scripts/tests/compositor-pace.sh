#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# How often the compositor shows the screen (in the forge VM): sixty a second for what the desktop itself
# moves while such pictures are ready in time, thirty else, one pace for a whole movement, and a program's
# own drawing (a film, a page) never more than thirty.
#   1. the rule alone, against a chip and a refresh worked out on paper (nothing here depends on how busy the VM is);
#   2. the compositor itself, with a refresh by the clock (G4_FAKE_REFRESH, twenty a second, for a busy VM) and a
#      chip that takes so long (G4_FAKE_CHIP): a window said to move (_G4_MOVE_TO), a program drawing, both.
#   scripts/tests/compositor-pace.sh [COMPOSITOR.c]
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh   # (processes stopped only by what was saved: no pattern kills)
SRC=${1:-shell/g4-compositor.c}
T=$(mktemp -d /tmp/compositor-pace.XXXXXX); mkdir -p $T/home/.config/g4linux; chmod 700 $T/home
cleanup() { comp_stop; kill $FILM $W 2>/dev/null; sleep 0.3; kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
LIBS="$(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm"
sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "$SRC" > $T/c.c; patient $T/c.c
gcc -O2 -std=gnu11 -o $T/g4-compositor $T/c.c $LIBS 2>&1 | grep error && exit 2
fail=0
echo "1. the rule"
cat > $T/rule.c <<'C'
#define main compositor_main
#include "c.c"
#undef main
static int bad;
static void check(int ok, const char *what) { printf("   %s: %s\n", ok ? "ok" : "WRONG", what); if (!ok) bad = 1; }
static double T = 100;                 /* the clock on paper */
static double R = 1 / 60.0;
static struct { int ones, twos, changes, ups, late; } got;
/* A movement of N pictures of this kind, SHARE of the screen, each taking COST(i) seconds from its beginning,
 * begun as the last was shown (what moves is always ahead); then a pause. */
static double cost_a, cost_b; static int cost_from; static int noisy;
static double share_to;                  /* (its last picture's share, if it grows or shrinks on the way: slowly at first) */
static double cost(int i) { double c = i >= cost_from ? cost_b : cost_a; return noisy ? c * (0.6 + 0.9 * (rand() % 1000) / 1000.0) : c; }
static void movement(int kind, double from, int n)
{
	double shown = T; int was = 0;
	memset(&got, 0, sizeof got);
	for (int i = 0; i < n; i++) {
		double p = i / (n - 1.0), wide = sqrt(from) + (sqrt(share_to) - sqrt(from)) * p * p * (3 - 2 * p), share = share_to > 0 ? wide * wide : from, c = share_to > 0 ? cost_a + cost_b * share : cost(i);
		int every = pace_every(kind, share, T + 0.0003);
		if (every == 1) got.ones++; else got.twos++;
		if (was && every != was) { got.changes++; if (every < was) got.ups++; }
		was = every;
		if (pace_timed()) pace_took(kind, share, c);
		double due = shown + every * R;
		if (i == 0) due = shown + R;
		if (every == 1 && i > 0 && T + c > due) { pace_late(); got.late++; due += R; }
		while (T + c > due) due += R;
		T = shown = due;
	}
	T += 0.5;
}
static void fresh(void) { memset(paces, 0, sizeof paces); memset(&mv, 0, sizeof mv); memset(streamed, 0, sizeof streamed); cost_from = 1 << 30; noisy = 0; T += 10; }
int main(void)
{
	refresh_len = R;
	fresh(); cost_a = 0.007;
	movement(M_DRAG, 0.4, 40);
	check(got.ones == 0, "the first window dragged: nothing known yet, every second refresh");
	movement(M_DRAG, 0.4, 40);
	check(got.twos == 0 && got.late == 0, "the next, 7 ms a picture: every refresh, all of them");
	movement(M_DRAG, 0.45, 40);
	check(got.twos == 0, "a somewhat larger one: the same");
	movement(M_EFFECT, 0.4, 13);
	check(got.ones == 0, "an effect, not known yet: every second one");
	movement(M_EFFECT, 0.4, 13);
	check(got.twos == 0, "the next effect: every one");
	fresh(); cost_a = 0.0124;
	for (int k = 0; k < 5; k++) { movement(M_EFFECT, 1, 30); if (got.ones) break; }
	check(got.ones == 0, "all of the screen at 12.4 ms: every second one, always");
	fresh(); cost_a = 0.010;
	movement(M_DRAG, 0.4, 40); movement(M_DRAG, 0.4, 40);
	int q = got.twos == 0;
	cost_a = 0.0125; movement(M_DRAG, 0.4, 40); movement(M_DRAG, 0.4, 40);
	check(q && got.twos == 0, "near the limit: what went at every refresh goes on so");
	fresh(); cost_a = 0.0125;
	movement(M_DRAG, 0.4, 40); movement(M_DRAG, 0.4, 40);
	check(got.ones == 0, "...and what didn't doesn't begin to");
	fresh(); cost_a = 0.007;
	movement(M_DRAG, 0.4, 40); movement(M_DRAG, 0.4, 40);
	cost_b = 0.020; cost_from = 10; movement(M_DRAG, 0.4, 60);
	check(got.late == 2 && got.changes == 1 && got.ups == 0, "too slow all at once: two late, then every second one to the end");
	cost_from = 1 << 30;
	movement(M_DRAG, 0.4, 40); int a = got.ones; movement(M_DRAG, 0.4, 40); a += got.ones; movement(M_DRAG, 0.4, 40);
	check(a == 0 && got.twos == 0, "quick again: two movements don't try, the third does");
	cost_b = 0.020; cost_from = 5; movement(M_DRAG, 0.4, 60);
	cost_from = 1 << 30; int tries = 0;
	for (int k = 0; k < 2; k++) { movement(M_DRAG, 0.4, 5); tries += got.ones > 0; }
	check(tries == 0, "too slow a second time: again not at once");
	fresh(); srand(30); noisy = 1;
	int worst = 0, ups = 0, both = 0, ones = 0;
	for (int k = 0; k < 3000; k++) {
		cost_a = 0.004 + 0.010 * (rand() % 1000) / 1000.0;
		movement(rand() % M_KINDS, (1 + rand() % 100) / 100.0, 3 + rand() % 80);
		worst = MAX(worst, got.changes); ups += got.ups; both += got.ones && got.twos; ones += got.ones;
	}
	printf("   (3000 movements, 2 to 21 ms a picture at random: %d changed pace on the way)\n", both);
	check(worst <= 1 && ups == 0 && ones > 0, "never more than one change in a movement, and never up");
	fresh(); cost_a = 0.007;
	movement(M_DRAG, 0.4, 40);
	int n1 = 0;
	for (int i = 0; i < 200; i++) { n1 += pace_every(M_NONE, 0.4, T) != 2; T += R; }
	check(n1 == 0, "nothing the desktop moves (a page, a film, the Dock): every second one, always");
	n1 = 0;
	for (int i = 0; i < 40; i++) { pace_streamed(T); T += 1 / 24.0; }
	for (int i = 0; i < 48; i++) { if (i % 2 == 0) pace_streamed(T); n1 += pace_every(M_DRAG, 0.4, T) != 2; T += 1 / 48.0; }
	check(n1 == 0, "a window dragged while a film plays (24 a second): every second one");
	T += 2; movement(M_DRAG, 0.4, 40); movement(M_DRAG, 0.4, 40);
	check(got.twos == 0, "...and without it every one again");
	for (int i = 0; i < 40; i++) { pace_streamed(T); T += 1 / 10.0; }
	movement(M_DRAG, 0.4, 40);
	check(got.twos == 0, "letters typed or a small thing blinking (10 a second) isn't a film");
	fresh(); cost_a = 0.0017; cost_b = 0.012;
	int slow = 0;
	for (int k = 0; k < 12; k++) {       /* (into the Dock: from a third of the screen to the size of an icon; and out of it) */
		share_to = k % 2 ? 0.35 : 0.002; movement(M_EFFECT, k % 2 ? 0.002 : 0.35, 19);
		if (k > 1) slow += got.twos;
	}
	share_to = 0;
	check(slow == 0, "a window shrunk straight into the Dock and back, 2 to 6 ms a picture: every refresh, to its end");
	R = refresh_len = 1 / 85.0; fresh(); cost_a = 0.009;
	movement(M_DRAG, 0.4, 40); movement(M_DRAG, 0.4, 40);
	check(got.ones == 0, "a screen at 85 a second, 9 ms a picture: every second one");
	pace_two = 1; R = refresh_len = 1 / 60.0; fresh(); cost_a = 0.003;
	movement(M_DRAG, 0.1, 40); movement(M_DRAG, 0.1, 40);
	check(got.ones == 0, "turned off (G4_REFRESHES=2, pace-30): every second one");
	return bad;
}
C
gcc -O1 -std=gnu11 -w -o $T/rule $T/rule.c $LIBS || exit 2
$T/rule || fail=1

echo "2. the compositor, a refresh twenty times a second"
# A window that is said to move, for so long, forty times a second; and one that is drawn in, so often.
cat > $T/mover.c <<'C'
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static void nap(double s) { struct timespec t = {(time_t)s, (long)((s - (time_t)s) * 1e9)}; nanosleep(&t, NULL); }
int main(int argc, char **argv)
{
	Display *d = XOpenDisplay(NULL); if (!d || argc < 5) return 2;
	int film = !strcmp(argv[1], "film"), x = atoi(argv[2]); double hz = atof(argv[3]), secs = atof(argv[4]);
	XSetWindowAttributes a = {.override_redirect = True, .background_pixel = 0xe0e0e0};
	Window w = XCreateWindow(d, DefaultRootWindow(d), x, 100, 240, 180, 0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel, &a);
	GC gc = XCreateGC(d, w, 0, NULL);
	Atom to = XInternAtom(d, "_G4_MOVE_TO", False);
	XMapWindow(d, w); XSync(d, False); nap(0.6);
	for (int k = argc > 5 ? atoi(argv[5]) : 1; k > 0; k--) {
		for (int i = 0; i < secs * hz; i++) {
			if (film) { XSetForeground(d, gc, i & 1 ? 0xff0000 : 0x00ff00); XFillRectangle(d, w, gc, 10, 10, 200, 150); }
			else { long v[2] = {x + i % 200, 100 + i % 50}; XChangeProperty(d, w, to, XA_CARDINAL, 32, PropModeReplace, (unsigned char *)v, 2); }
			XSync(d, False); nap(1 / hz);
		}
		if (!film) { XDeleteProperty(d, w, to); XSync(d, False); nap(1.2); }
	}
	return 0;
}
C
gcc -O2 -o $T/mover $T/mover.c -lX11 || exit 2
export HOME=$T/home
D=; for n in $(seq 40 89); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
[ -z "$D" ] && { echo "no free display"; exit 2; }
Xvfb :$D -screen 0 1024x768x24 -nolisten tcp -noreset +extension Composite >/dev/null 2>&1 & X=$!
export DISPLAY=:$D; x_up || { echo "Xvfb :$D didn't start"; exit 2; }
start() { env G4_FAKE_REFRESH=20 "$@" setsid $T/g4-compositor --debug 2>$T/comp.log & COMP=$!; comp_up $T/comp.log || { echo "the compositor didn't start: $(tail -1 $T/comp.log)"; exit 2; }; sleep 1; }
paces() { grep '^g4-compositor: pace: a window dragged: ' $T/comp.log | sed 's/^g4-compositor: pace: /      /'; }
last() { paces | tail -n 1 | grep -q "$1" && echo "   ok: $2" || { echo "   WRONG: $2"; paces; fail=1; }; }
said() { xprop -id "$(xprop -root 2>/dev/null >/dev/null; $T/owner)" _G4_MOVE_TO 2>/dev/null | grep -c '= 1'; }
cat > $T/owner.c <<'C'
#include <X11/Xlib.h>
#include <stdio.h>
int main(void) { Display *d = XOpenDisplay(NULL); printf("0x%lx\n", d ? XGetSelectionOwner(d, XInternAtom(d, "_NET_WM_CM_S0", False)) : 0); return 0; }
C
gcc -o $T/owner $T/owner.c -lX11 || exit 2
start G4_FAKE_CHIP=5
[ "$(said)" = 1 ] && echo "   ok: it says that it draws windows where they're said to go" || { echo "   WRONG: _G4_MOVE_TO isn't on the window that holds _NET_WM_CM_S0"; fail=1; }
$T/mover drag 100 40 2.5 3; sleep 0.6
paces
last "at every refresh" "a quick chip: the third movement at every refresh"
# How often it shows a program's own drawing: at most every second refresh, ten a second here.
frames() {
	local at=$(wc -l < $T/comp.log)
	$T/mover film 600 40 4; sleep 0.6
	tail -n +$((at + 1)) $T/comp.log | sed -n 's/.*redraws.*, \([0-9.]*\) a second;.*/\1/p' | sort -n | tail -n 1
}
r=$(frames); awk "BEGIN {exit !(${r:-0} > 5 && ${r:-0} <= 10.6)}" && echo "   ok: a program that draws forty times a second is shown $r times a second (every second refresh: 10)" || { echo "   WRONG: a program's drawing is shown ${r:-no} times a second"; fail=1; }
$T/mover film 600 24 9 & FILM=$!; sleep 1.5
$T/mover drag 100 40 2.5 2; wait $FILM; FILM=; sleep 0.6
last "at every second refresh" "beside a program that draws all the time: every second refresh"
comp_stop
start G4_FAKE_CHIP=600
$T/mover drag 100 40 2.5 3; sleep 0.6
last "at every second refresh" "a slow chip: the third movement still at every second refresh"
comp_stop
start G4_FAKE_CHIP=5 G4_REFRESHES=2
[ "$(said)" = 0 ] && echo "   ok: turned off, it doesn't ask for moves to be said" || { echo "   WRONG: turned off, and _G4_MOVE_TO is there"; fail=1; }
$T/mover drag 100 40 2.5 3; sleep 0.6
last "at every second refresh" "turned off: every second refresh"
[ $fail = 0 ] && echo "PACE: passed" || echo "PACE: FAILED"
exit $fail
