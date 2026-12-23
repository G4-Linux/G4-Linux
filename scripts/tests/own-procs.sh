# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by the compositor's tests: the processes a test starts, signalled only through what
# it saved as it started them, never by name or pattern (the forge VM is shared: a pattern,
# even one naming the test's own folder, can reach another builder's work).
#
#   COMP=; ... setsid $T/g4-compositor ... & COMP=$!
#                     the compositor and its watchdog, in a process group of their own
#   comp_signal SIG   that group signalled (USR1: the effects read again)
#   comp_stop         that group stopped, and waited for (5 s, then killed)
#   group_stop PID... each group (started with setsid, PID its leader) stopped the same way
#
#   patient SOURCE.c  the copy of the compositor's source to be built: its watchdog waits 60 s
#                     for a frame and 90 s for the test picture, not 5 and 10. (Those are for
#                     a chip that has stopped; on a busy VM, at low priority, a frame drawn by
#                     the processor can take longer, and the compositor ends, rightly.)
#   x_up; wm_up; comp_up LOG
#                     each right after its program is started, waited for while that runs, 90 s
#                     at most: X answers; the window manager says it's there; the compositor
#                     draws (its log says with what). A fixed second or two is too short when
#                     the forge VM is busy, and the test then fails for nothing. (X with
#                     -noreset: xset, asking, may be the only client there is, and X starts
#                     afresh when the last one leaves.)
#   resting           no thread of the compositor's or X's is running, waiting for its turn,
#                     or for the disk: what it had to draw is drawn. (On a busy VM, at low
#                     priority, they wait for seconds, and the screen stands still meanwhile.)
#
# (A command started in the background by a script, without job control, isn't a process
# group's leader: setsid then makes it one in place, its PID unchanged, and every program it
# starts is in that group.)
COMP=
group_stop() {
	local g k
	for g in "$@"; do
		[ -n "$g" ] || continue
		kill -- -"$g" 2>/dev/null
		for k in $(seq 1 25); do kill -0 -- -"$g" 2>/dev/null || break; sleep 0.2; done
		kill -9 -- -"$g" 2>/dev/null
	done
	return 0
}
patient() {
	sed -i -e 's/struct timeval t = {5, 0};/struct timeval t = {60, 0};/' -e 's/struct timeval t = {10, 0};/struct timeval t = {90, 0};/' "$1"
	grep -q 't = {60, 0}' "$1" && grep -q 't = {90, 0}' "$1" || { echo "the watchdog's times weren't found in $1"; exit 2; }
}
up_when() { local k; for k in $(seq 1 300); do "$@" >/dev/null 2>&1 && return 0; kill -0 $! 2>/dev/null || return 1; sleep 0.3; done; return 1; }
wm_there() { xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q 'window id'; }
x_up() { up_when xset q; }
wm_up() { up_when wm_there; }
comp_up() { up_when grep -q '^g4-compositor: renderer' "$1" && sleep 0.5; }
resting() { local p; ! for p in $X $(pgrep -g "$COMP"); do cat /proc/$p/task/*/status 2>/dev/null; done | grep -q '^State:.[RD]'; }
comp_signal() { [ -n "$COMP" ] && kill -s "$1" -- -"$COMP" 2>/dev/null; return 0; }
comp_stop() { group_stop "$COMP"; COMP=; }
