# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by ready-programs.sh and ready-dock.sh, after own-screen.sh: the programs that can be started ahead of time
# (shell/g4ready.h), built from this tree into $T/bin, and what their windows are up to.
READY_WAITS=2147483646          # (g4-wm's workspace of windows that wait: WAITING_DESKTOP)
# An ordinary user's programs may come back from nice 19 only as far as this lets them: g4-dm says 20 at login.
ready_limit() { sudo -n prlimit --nice=20:20 --pid $$ || { echo "can't set RLIMIT_NICE"; exit 2; }; }
ready_build() {
	local a; mkdir -p "$T/bin" "$T/src"
	for a in "$@"; do
		cp -r "$ROOT/apps/$a" "$T/src/$a"; rm -f "$T/src/$a"/*.o
		nice make -s -j2 -C "$T/src/$a" CFLAGS=-O1 > "$T/src/$a.log" 2>&1 || { echo "g4-$a doesn't build"; grep error "$T/src/$a.log" | head -5; exit 2; }
		mv "$T/src/$a/g4-$a" "$T/bin/"
	done
	export PATH=$T/bin:$PATH G4_TEXT_DATA=$T/src/text
}
until_() { local n=$(($1 * 20)); shift; while ! "$@" > /dev/null 2>&1; do ((n-- > 0)) || return 1; sleep .05; done; }
# The windows of a program (its WM_CLASS): "all" of them, or those in the list that the Dock reads
listed() { xprop -root _NET_CLIENT_LIST | tr -d ',' | grep -o '0x[0-9a-f]*' | while read -r w; do xprop -id "$w" WM_CLASS 2>/dev/null | grep -q "\"$1\"" && echo "$w"; done; }
waits() { local w; for w in $(xdotool search --class "^$1\$" 2>/dev/null); do xprop -id "$w" _G4_WAITING 2>/dev/null | grep -q '= 1' && printf '0x%x\n' "$w"; done; }
count() { "$@" | grep -c .; }
is_waiting() { [ "$(count waits "$1")" -ge 1 ]; }
is_listed() { [ "$(count listed "$1")" -ge 1 ]; }
in_front() { [ -n "$1" ] && xprop -root _NET_ACTIVE_WINDOW | grep -qw "$1"; }
gone() { [ ! -d "/proc/$1" ] || grep -q '^State:.Z' "/proc/$1/status"; }
# The lowest priority any of its threads has (nice), and what the kernel thinks of ending it
nices() { ps -L -o ni= -p "$1" | tr -d ' ' | sort -u | tr '\n' ' ' | sed 's/ $//'; }
oom() { cat "/proc/$1/oom_score_adj"; }
ask() { gdbus call --session --dest "org.g4linux.$1" --object-path "/org/g4linux/$1" --method org.gtk.Application.Activate '{}' > /dev/null; }
