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
		nice make -s -j2 -C "$T/src/$a" CFLAGS=-O1 "g4-$a" > "$T/src/$a.log" 2>&1 || { echo "g4-$a doesn't build"; grep error "$T/src/$a.log" | head -5; exit 2; }
		mv "$T/src/$a/g4-$a" "$T/bin/"
	done
	export PATH=$T/bin:$PATH G4_TEXT_DATA=$T/src/text
}
until_() { local n=$(($1 * 20)); shift; while ! "$@" > /dev/null 2>&1; do ((n-- > 0)) || return 1; sleep .05; done; }
# The windows of a program (its WM_CLASS): those in the list that the Dock reads (Files' desktop isn't one that it shows), and
# those that wait
listed() { xprop -root _NET_CLIENT_LIST | tr -d ',' | grep -o '0x[0-9a-f]*' | while read -r w; do xprop -id "$w" WM_CLASS _NET_WM_WINDOW_TYPE 2>/dev/null | tr '\n' ' ' | grep "\"$1\"" | grep -qv TYPE_DESKTOP && echo "$w"; done; }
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

# --- With g4-shell: its own, built from this tree, a Dock with the programs given (NAME:ICON...), and what it says of them
ready_shell() {
	cp -r "$ROOT/shell" "$T/shell"; rm -f "$T"/shell/*.o; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$OWN_BR/usr/share/g4linux\"|" "$T/shell/g4-shell.c"
	nice make -s -j2 -C "$T/shell" g4-shell CFLAGS=-O1 > "$T/make.log" 2>&1 || { grep error "$T/make.log" | head -5; exit 2; }
}
ready_dock() {
	local a; C=$XDG_CONFIG_HOME/g4linux; mkdir -p "$C"; touch "$C/welcomed"; : > "$C/dock.conf"; : > "$T/shell.log"; mark
	for a; do printf '[%s]\nIcon=%s\nExec=g4-%s\nMatch=g4-%s;\n' "${a%:*}" "${a#*:}" "$(tr 'A-Z' 'a-z' <<< "${a%:*}")" "$(tr 'A-Z' 'a-z' <<< "${a%:*}")" >> "$C/dock.conf"; done
	printf '[Trash]\nIcon=trash\nExec=true\n' >> "$C/dock.conf"; export G4_SHELL_TEST=1 G4_READY_TEST=$T/how G4_MEMINFO=$T/mem
}
# what g4-shell is told of the Mac (ready.h): how [AGAIN [BUSY [BATTERY]]], mem [TOTAL [AVAILABLE]]
how() { printf 'after 1\ntick 1\nagain %s\nbusy %s\nbattery %s\n' "${1:-2}" "${2:-0}" "${3:--1}" > "$T/how"; }
mem() { printf 'MemTotal: %s kB\nMemFree: 1 kB\nMemAvailable: %s kB\n' "${1:-1030000}" "${2:-800000}" > "$T/mem"; }
shell() { "$T/shell/g4-shell" >> "$T/shell.log" 2>&1 < /dev/null & SH=$!; own_started $SH; until_ 30 eval '[ -n "$(xdotool search --onlyvisible --name "^menubar\$" 2>/dev/null)" ]'; }
says() { tail -n "+$((MARK + 1))" "$T/shell.log" | grep -c "ready: $1"; }; mark() { MARK=$(wc -l < "$T/shell.log"); }
said() { until_ "$1" eval "[ \$(says '$2') -ge ${3:-1} ]"; }
# the pointer to a program's icon in the Dock
at() { local x; xdotool mousemove 500 300; sleep .3; for x in $(seq 380 5 660); do xdotool mousemove "$x" 745; sleep .06; tail -1 "$T/shell.log" | grep -q "dock: over $1" && { sleep .3; return; }; done; echo "   $1 isn't in the Dock"; return 1; }
