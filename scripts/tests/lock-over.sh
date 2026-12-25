#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A window that opens while the Mac is locked is never seen, not for one picture: an ordinary one,
# one that stays above, a menu (which no window manager handles), one that raises itself all the
# time, while a password is being checked, and while the locker doesn't get the processor at all
# (stopped for two seconds here), and when the lock screen or the locker itself is killed, until the
# next one is there. The desktop underneath is a window in the same colour. Without a window manager, with g4-wm, with g4-compositor too, and
# with a compositor that only starts when the screen is locked already.
# In the forge VM, on a private Xvfb, whose memory is read all the time (lock-over.c).
#   scripts/tests/lock-over.sh [LOCKDIR]      (default apps/lock; an older copy, to see it fail)
#   SCENES="bare wm comp late": only those; COMPOSITOR=FILE.c: that one
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
if [ "$1" != --scene ]; then
	cd "$(dirname "$0")/../.." || exit 2
	LOCK=$(realpath "${1:-apps/lock}"); T=$(mktemp -d /var/tmp/lock-over.XXXXXX); chmod 755 "$T"; trap 'rm -rf --one-file-system "${T:?}"' EXIT
	. scripts/tests/own-procs.sh
	cp -r "$LOCK" "$T/lock"; cp -r apps/wm "$T/wm"; gcc -O2 -Wall -o "$T/over" scripts/tests/lock-over.c -lX11 || exit 2
	sed 's/if (strstr(renderer, "softpipe") || strstr(renderer, "llvmpipe")) {/if (0) {/' "${COMPOSITOR:-shell/g4-compositor.c}" > "$T/c.c"; patient "$T/c.c"
	{ make -C "$T/lock" clean; make -C "$T/lock" -j2 LIBEXECDIR="$T/lock" SAVERDIR="$T/lock/savers" g4-lock g4-lock-ui && make -C "$T/wm" g4-wm &&
		gcc -O2 -std=gnu11 -Ishell -o "$T/g4-compositor" "$T/c.c" $(pkg-config --cflags --libs gl x11 xcomposite xdamage xfixes xext cairo) -lm; } > "$T/make.log" 2>&1 || { grep -m3 error "$T/make.log"; exit 2; }
	printf '#!/bin/sh\np=$(cat); sleep 3; [ "$p" = g4test ] && { echo ok; exit 0; }; echo fail; exit 1\n' > "$T/lock/g4-lock-auth"; chmod 755 "$T/lock/g4-lock-auth"
	bad=0
	# Each scene in process numbers of its own, without being root: all it started ends with it.
	for s in ${SCENES:-bare wm comp late}; do unshare --user --map-current-user --fork --pid --kill-child --mount-proc bash scripts/tests/lock-over.sh --scene "$T" "$s" || bad=1; done
	[ $bad = 0 ] && echo ok || echo FAILED; exit $bad
fi
T=$2 fail=0; . scripts/tests/own-procs.sh
export HOME=$T/$3/home XDG_RUNTIME_DIR=$T/$3/run NO_AT_BRIDGE=1 LANG=C.UTF-8; unset XDG_CONFIG_HOME DBUS_SESSION_BUS_ADDRESS
mkdir -p "$HOME/.config/g4linux" "$XDG_RUNTIME_DIR" "$T/$3/fb"; chmod 700 "$XDG_RUNTIME_DIR"; echo display-sleep=0 > "$HOME/.config/g4linux/lock"; cd "$T/$3" || exit 2
state() { "$T/lock/g4-lock" --status; }
soon() { local i; for i in $(seq 200); do [ "$(state)" = "$1" ] && return 0; sleep 0.1; done; return 1; }
begin() { echo now >&7; read -r _ <&8; }
look() { echo now >&7; read -r n h l <&8; }
# seen WHAT: nothing of the window may have been
seen() { look; if [ "$h" = 0 ] && [ "$n" -gt 100 ]; then echo "   ok: $1: never seen ($n looks)"; else echo "   SEEN: $1: in $h of $n looks, for $l ms at a stretch"; fail=1; fi; }
win() { begin; "$T/over" open "$1" "$2"; sleep 0.3; seen "$3"; }
comp() { "$T/g4-compositor" --debug > comp.log 2>&1 & comp_up comp.log || { echo "no compositor:"; tail -3 comp.log; exit 2; }; }
case $3 in bare) echo "== no window manager" ;; wm) echo "== g4-wm" ;; comp) echo "== g4-wm and g4-compositor" ;; late) echo "== g4-wm, and g4-compositor starting when it's locked" ;; esac
D=; for n in $(seq 140 189); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done; export DISPLAY=:$D
Xvfb :$D -screen 0 1024x768x24 -fbdir "$T/$3/fb" -nolisten tcp -noreset -ac +extension Composite > /dev/null 2>&1 & X=$!; x_up || { echo "no X server"; exit 2; }
trap 'kill $X; wait $X 2>/dev/null' EXIT            # (it takes its lock and socket away itself)
xsetroot -solid '#3a5a80'
[ "$3" = bare ] || { "$T/wm/g4-wm" > wm.log 2>&1 & wm_up || { echo "no window manager"; exit 2; }; }
[ "$3" != comp ] || comp
"$T/lock/g4-lock" --session > log 2>&1 & L=$!; soon unlocked; sleep 1
mkfifo in out; "$T/over" look fb/Xvfb_screen0 < in > out & exec 7> in 8< out
begin; "$T/over" open plain 600000 &
for i in $(seq 30); do sleep 1; look; [ "$h" = 0 ] || break; done         # (in a busy VM the compositor can take longer than a second over its first picture)
[ "$h" -gt 0 ] && echo "   (unlocked, it's seen: $h of $n looks, in second $i)" || { echo "   FAILED: the looker is blind"; tail -5 comp.log 2>/dev/null; fail=1; }
"$T/lock/g4-lock" --now; soon locked || { echo "   FAILED: not locked"; fail=1; }; begin; sleep 3; seen "the desktop, once it says it's locked"
if [ "$3" = late ]; then begin; "$T/over" open plain 6000 & o=$!; comp; wait $o; sleep 0.5; seen "a compositor starts, a window open"; fi
win plain 1500 "an ordinary window"; win above 1500 "one that stays above"; win menu 1500 "a menu"; win raise 1500 "one that raises itself all the time"
xdotool type --delay 60 wrong; xdotool key Return; sleep 0.3; win plain 1500 "while a password's checked"
sleep 3; begin; kill -STOP $L; "$T/over" open plain 1000; "$T/over" open menu 1000; kill -CONT $L; sleep 0.3; seen "the locker without the processor"
p=$(pgrep -P $L -x g4-lock-ui); begin; kill -9 $p; win plain 1500 "the lock screen killed"; q=$(pgrep -P $L -x g4-lock-ui); [ -n "$p" ] && [ -n "$q" ] && [ "$p" != "$q" ] && echo "   ok: and there's another" || { echo "   FAILED: the lock screen was '$p' and is '$q'"; fail=1; }
begin; kill -9 $L; "$T/over" open plain 1000; "$T/over" open menu 1000
"$T/lock/g4-lock" --session >> log 2>&1 & L=$!; sleep 6; "$T/over" open plain 1000; seen "the locker killed, and started again"
grep -q "locking again" log && echo "   ok: the next one locks again" || { echo "   FAILED: the next one doesn't"; fail=1; }
[ "$(state)" = locked ] || { echo "   FAILED: no longer locked"; fail=1; }
for i in 1 2 3; do sleep 1; xdotool type --delay 60 g4test; xdotool key Return; sleep 4.5; [ "$(state)" = unlocked ] && break; done
begin; "$T/over" open plain 700; look; [ "$(state)" = unlocked ] && [ "$h" -gt 0 ] && echo "   ok: unlocked, and windows are seen again" || { echo "   FAILED: afterwards $(state), $h of $n looks"; fail=1; }
printf 'display-sleep=0\nscreen-saver=2s\nsaver=blank\nrequire-password=never\n' > "$HOME/.config/g4linux/lock"; soon saver || { echo "   FAILED: no screen saver: $(state)"; fail=1; }
begin; "$T/over" open menu 1000; sleep 0.3; seen "a menu over the screen saver"; begin; xdotool mousemove 300 300; sleep 0.1; xdotool mousemove 340 330; soon unlocked; sleep 0.5; look
[ "$(state)" = unlocked ] && [ "$h" -gt 0 ] && echo "   ok: the pointer moves, and the desktop is back" || { echo "   FAILED: afterwards $(state), $h of $n looks"; fail=1; }
exit $fail
