#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Never a black screen (in the forge VM): with OpenGL broken on purpose, each way it can be
# (glbroken.c), g4-compositor leaves the desktop to X, says why for System Settings
# (~/.config/g4linux/effects-problem), and comes back by itself once OpenGL works.
#   scripts/tests/compositor-proof.sh [COMPOSITOR.c]
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh
SRC=${1:-shell/g4-compositor.c}
T=$(mktemp -d /var/tmp/compositor-proof.XXXXXX); C=$T/home/.config/g4linux; mkdir -p $C
X=; COMP=; fail=0
cleanup() { [ -n "$COMP" ] && group_stop "$COMP"; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
L="$(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm"
# (The VM has only software OpenGL: allowed here. Trusted after 3 seconds, not 15. The console in front: as $T/active says.)
unset XDG_VTNR; sed -e "s#/sys/class/tty/tty0/active#$T/active#" -e 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' -e 's/^#define TRIAL 15/#define TRIAL 3/' "$SRC" > $T/c.c
gcc -O2 -std=gnu11 -w -o $T/g4-compositor $T/c.c $L || exit 2
gcc -O2 -std=gnu11 -w -o $T/strict "$SRC" $L || exit 2
gcc -O2 -shared -fPIC -o $T/broken.so scripts/tests/glbroken.c -ldl -lX11 || exit 2
gcc -O2 -o $T/firstframes scripts/tests/firstframes.c -lX11 || exit 2
export HOME=$T/home
xup() {
	[ -n "$X" ] && kill -0 $X 2>/dev/null && return
	D=; for n in $(seq 190 230); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
	Xvfb :$D -screen 0 1024x768x24 -noreset -nolisten tcp +extension Composite >/dev/null 2>&1 & X=$!; sleep 1; export DISPLAY=:$D
	$T/firstframes --wallpaper ff00ff
}
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
start() {    # BREAK [ARGS]: started, and given SECS to settle
	local b=$1; shift
	G4_XPID=$X G4_BREAK=$b LD_PRELOAD=${b:+$T/broken.so} setsid $T/${BIN:-g4-compositor} --debug "$@" 2> $T/log & COMP=$!
	sleep ${SECS:-3}
}
up() { kill -0 $COMP 2>/dev/null && echo drawing || echo "left to X"; }
why() { sed -n 's/^why=//p' $C/effects-problem 2>/dev/null; }
centre() { xwd -root -silent 2>/dev/null | convert xwd:- -crop 1x1+500+400 -format '%[hex:p{0,0}]' info: 2>/dev/null; }
stop() { group_stop "$COMP"; COMP=; sleep 0.3; }
have() { [ -e $C/$1 ] && echo yes || echo no; }
xup
echo "== OpenGL working"
start ""; ok "the compositor draws" "$(up)" drawing
ok "the first frame was seen on the screen" "$(grep -c 'first frame reached' $T/log)" 1
ok "and its mark is gone from the corner" "$(xwd -root -silent | convert xwd:- -crop 1x1+8+2 -format '%[hex:p{0,0}]' info: | cut -c1-6)" FF00FF
ok "on trial until it has drawn a while" "$(have effects-trying)" yes; sleep 3
ok "then trusted" "$(have effects-trying) $(have effects-problem)" "no no"; stop
start ""; ok "the next login doesn't draw the test picture again" "$(grep -c 'test picture' $T/log) $(up)" "0 drawing"
kill $COMP; sleep 0.5; ok "logging out at once isn't held against it" "$(have effects-trying) $(up)" "no left to X"; COMP=
echo "== Frames never reach X (the Radeon 9700's black screen)"
rm -f $C/effects-checked; start noshow; ok "left to X" "$(up)" "left to X"
ok "and why" "$(why)" "what the graphics chip draws doesn't reach the screen"
ok "the desktop is still there" "$(centre | cut -c1-6)" FF00FF
start noshow; ok "again at the next login" "$(up)" "left to X"
SECS=6 start ""; ok "OpenGL fixed: it draws by itself at the next login" "$(up) $(have effects-problem)" "drawing no"; stop
echo "== Passed before, but the whole screen isn't shown"
start noscreen; ok "left to X" "$(up)" "left to X"; ok "the desktop is still there" "$(centre | cut -c1-6)" FF00FF
ok "and why" "$(why)" "what the graphics chip draws doesn't reach the screen"
echo "== The driver crashes, or never answers"
start crash; ok "a crash: left to X" "$(up)" "left to X"; ok "and why" "$(why)" "the graphics driver stopped by itself"
SECS=12 start hang; ok "a hang: left to X in ten seconds" "$(up)" "left to X"; ok "and why" "$(why)" "the graphics chip stopped answering"
echo "== Another console is in front: X answers no OpenGL until this one is back"
export XDG_VTNR=7 G4_HELD=$T/held; away() { echo tty8 > $T/active; touch $T/held; }; back() { rm -f $T/held; echo tty7 > $T/active; }
rm -f $C/effects-*; away; SECS=13 start held; ok "as it starts: it waits, past its ten seconds" "$(up)" drawing
back; sleep 6; ok "back: it draws, and is trusted" "$(up) $(grep -c 'first frame reached' $T/log) $(have effects-trying) $(have effects-problem)" "drawing 1 no no"
away; $T/firstframes --wallpaper 00ff00; sleep 8; ok "while it draws: it waits, past the watchdog's five" "$(up)" drawing
back; sleep 1; ok "back: what changed meanwhile is on the screen" "$(up) $(centre | cut -c1-6)" "drawing 00FF00"
touch $T/held; $T/firstframes --wallpaper ff00ff; sleep 8; ok "but with this console in front, a chip that stops is left to X" "$(up)" "left to X"
back; unset XDG_VTNR; stop; rm -f $C/effects-*
echo "== Settings changes an effect while the test picture is drawn"
SECS=1 start hang; comp_signal USR1; sleep 1; ok "it isn't ended by that" "$(up)" drawing; stop
echo "== Windows' own pictures don't arrive"
start notfp; ok "it draws, copying them" "$(up) $(grep -c 'zero copy no' $T/log)" "drawing 1"; stop
echo "== X itself goes down with it"
SECS=6 start ""; stop; start killx; wait $X 2>/dev/null; X=; xup
ok "remembered" "$(have effects-trying)" yes
start ""; ok "the next login: left to X, no second crash" "$(up)" "left to X"; ok "and why" "$(why)" "the screen or the Mac stopped the last time they started"
SECS=6 start "" --try; ok "turned on by hand: tried again, and drawing" "$(up) $(have effects-problem) $(have effects-trying)" "drawing no no"; stop
start killx; wait $X 2>/dev/null; X=; xup; sed -i 's/^./x/' $C/effects-trying
start ""; ok "after a graphics update: tried again by itself" "$(up)" drawing; stop
echo "== Software OpenGL only (as it is on a real Mac without a 3D driver)"
rm -f $C/effects-*; BIN=strict start ""; ok "left to X" "$(up)" "left to X"
ok "and why" "$(why)" "OpenGL is drawn by the processor here, not the graphics chip"
[ $fail = 0 ] && echo "PROOF: passed" || { echo "PROOF: FAILED"; tail -5 $T/log; }
exit $fail
