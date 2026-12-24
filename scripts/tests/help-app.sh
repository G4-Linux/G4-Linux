#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Help Improve G4 Linux's window in the states its owner sees: not connected, not able to, a session under way (with what the
# team found and fixed), and everything that ran. Built and run in the VM itself, on a screen and a bus of its own.
#   scripts/tests/help-app.sh [FOLDER]       (the pictures go there; default: a new folder in ~/work)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"
T=$(mktemp -d "$HOME/work/help-app.XXXXXX") || exit 1
D=${1:-$T}; mkdir -p "$D"; f=0
ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
${CC:-gcc} -std=gnu11 -O1 -g -Wall -Wextra -Werror=format -I"$S/help" -o "$T/g4-help" "$S/help/g4-help.c" $(pkg-config --cflags --libs gtk+-3.0) -lm 2> "$T/cc"
c=$?; cat "$T/cc"; ok "it builds, without a warning" '[ $c = 0 ] && [ ! -s "$T/cc" ]'; [ $c = 0 ] || exit 1

exec 3<> <(:); Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & X=$!
read -r -t 20 n <&3; export DISPLAY=:$n; mkdir -m 700 "$T/run"; export XDG_RUNTIME_DIR=$T/run XDG_CONFIG_HOME=$T/config HOME=$T
trap 'kill $X 2> /dev/null' EXIT
xsetroot -solid '#3a5f8f' 2> /dev/null
state() { mkdir -p "$T/$1"; echo "$T/$1"; }

# A session, as the agent writes it.
now=$(date +%s); d=$(state session); echo $$ > "$d/agent.pid"
printf 'status=working\nid=G4-0000-TEST\nstarted=%s\nexpires=%s\nteam_ago=4\nchecked=%s\nerror=\nrunning=dmesg --level=err,warn | tail -40\n' $((now - 600)) $((now + 13800)) "$now" > "$d/state"
printf '%b' 'found\tThe brightness keys did nothing: the graphics driver had no control for this backlight.\nfixed\tThe brightness keys work now (F1 and F2). Try them!\ninfo\tRestarting the Mac in a minute to try a new kernel. The session carries on afterwards.\n' > "$d/notes"
printf '%b' 'ran\tuname -a; cat /proc/cpuinfo\ndone\t0\t412\nran\tcat /sys/class/backlight/*/max_brightness\ndone\t1\t120\nput\t/boot/g4-test-vmlinux\t9437184\nrefused\ta message not signed by the G4 Linux team\nran\tdmesg --level=err,warn | tail -40\n' > "$d/log"

shot() {  # NAME STATE [TAB] [PAGE]: opens the window on that state, pictures it, and closes it
	name=$1
	env G4_HELP_MODEL=PowerBook6,2 G4_HELP_NO_UNIQUE=1 G4_HELP_STATE="$T/$2" ${3:+G4_HELP_TAB="$3"} ${4:+G4_HELP_PAGE="$4"} G4_HELP_IDEA="$T/idea" GTK_A11Y=none NO_AT_BRIDGE=1 \
		dbus-run-session -- "$T/g4-help" > "$T/$name.log" 2>&1 & p=$!
	w=; for _ in $(seq 60); do w=$(xdotool search --onlyvisible --name '^Help Improve G4 Linux' 2> /dev/null | head -1); [ -n "$w" ] && break; sleep .5; done
	sleep 2; import -window root "$D/$name.png"
	ok "$name: its window is there" '[ -n "$w" ]'
	ok "$name: there is something in it" '[ "$(identify -format %k "$D/$name.png")" -gt 40 ]'
	ok "$name: it has no complaints of its own" '! grep -E "g4-help:.*(CRITICAL|WARNING)" "$T/$name.log"'
	[ -z "$w" ] || xdotool windowclose "$w"; sleep .5; kill $p 2> /dev/null; wait $p 2> /dev/null
}
state none > /dev/null
# What g4-idea says, without the website (scripts/tests/help-ideas.sh tries the real one).
cat > "$T/idea" <<'I'
#!/bin/sh
echo "$@" >> "$(dirname "$0")/idea-asked"
case $1 in list) printf 'a\tbuilding\t0\tFaster web pages with a lot of JavaScript\tThe Browser turns scripts into the G4\047s own instructions. Being tested.\n'
	printf 'b\tlooking\t4\tSmooth effects on large screens with 32 MB of graphics memory\tThe Mac mini and other Radeon Macs.\n'
	printf 'c\tdone\t9\tFaster scrolling on long web pages\tIn G4 Linux 27, update 1.\n' ;;
like) echo 5 ;; send) cat > "$(dirname "$0")/idea-sent"; echo I-2026-12-24-00000000 ;; esac
I
chmod +x "$T/idea"
shot take-part none
ok "nothing was asked of the website by then" '[ ! -e "$T/idea-asked" ]'
shot ideas none "" ideas
ok "the list was fetched, once" '[ "$(cat "$T/idea-asked")" = list ]'
shot not-connected none "" mac
# The website's address given wrong: the agent's whole sentence can be read.
printf "status=error\nerror=The address for G4 Linux's website is probably wrong: http instead of https, or a slash too many (308). The address: http://g4linux.com//api/help\n" > "$(state wrong)/state"
shot wrong-address wrong "" mac
shot session session
shot session-log session log
ok "a session doesn't look like none" '! cmp -s "$D/not-connected.png" "$D/session.png"'
ok "Everything Run is another page" '! cmp -s "$D/session.png" "$D/session-log.png"'
ok "Take Part is another page than This Mac" '! cmp -s "$D/take-part.png" "$D/not-connected.png"'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($D)"; [ $f = 0 ]
