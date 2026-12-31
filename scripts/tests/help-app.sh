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
# Writing back to the team: a stand-in for the agent keeps what the window gives it, and puts it among the notes.
r=$(state reply); cp "$d"/{agent.pid,state,notes,log} "$r"
python3 - "$r" "$T/given" <<'P' & L=$!
import os, socket, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); s.bind(sys.argv[1] + "/reply")
while True:
    b = s.recv(8192)
    open(sys.argv[2], "ab").write(b + b"\n"); open(sys.argv[1] + "/notes", "ab").write(b"you\t" + b + b"\n")
P
trap 'kill $X $L 2> /dev/null' EXIT
env G4_HELP_MODEL=PowerBook6,2 G4_HELP_NO_UNIQUE=1 G4_HELP_STATE="$r" G4_HELP_PAGE=mac GTK_A11Y=none NO_AT_BRIDGE=1 dbus-run-session -- "$T/g4-help" > "$T/reply.log" 2>&1 & p=$!
w=; for _ in $(seq 60); do w=$(xdotool search --onlyvisible --name '^Help Improve G4 Linux' 2> /dev/null | head -1); [ -n "$w" ] && break; sleep .5; done; sleep 1.5
eval "$(xdotool getwindowgeometry --shell "$w")"      # (WIDTH and HEIGHT: the line to write in is above Stop Session)
import -window root "$D/reply-asked.png"
xdotool windowfocus --sync "$w" mousemove --window "$w" 150 $((HEIGHT - ${REPLY_UP:-90})) click 1; sleep .3
given() { cat "$T/given" 2> /dev/null; }
xdotool key Return type '   '; xdotool key Return; sleep .5
ok "nothing, or only spaces, isn't sent" '[ -z "$(given)" ]'
xdotool key ctrl+a type --delay 30 'Yes, "go on" $(date) & thanks'; import -window root "$D/reply-typed.png"; xdotool key Return; sleep 1.5
ok "Return sends what was written, as it is ($(given))" '[ "$(given)" = "Yes, \"go on\" \$(date) & thanks" ]'
import -window root "$D/reply-sent.png"
xdotool key Return; sleep .5; ok "...once: the line is empty again" '[ "$(given | wc -l)" = 1 ]'
printf 'fixed\tThe clock is right again.\n' >> "$r/notes"; sleep 1
xdotool type --delay 1 "$(printf 'z%.0s' $(seq 600))"; sleep .5; import -window root "$D/reply-full.png"; xdotool key Tab space; sleep 1.5
ok "Send sends too, and 580 characters are the most" '[ "$(given | tail -1)" = "$(printf "z%.0s" $(seq 580))" ]'
import -window root "$D/reply.png"; was=$WIDTH; eval "$(xdotool getwindowgeometry --shell "$w")"
ok "a long word doesn't widen the window" '[ $WIDTH = $was ]'
kill $L; wait $L 2> /dev/null; xdotool mousemove --window "$w" 150 $((HEIGHT - ${REPLY_UP:-90})) click 1 type 'too late'; xdotool key Return; sleep .5; import -window root "$D/reply-failed.png"
rm "$r/reply"; sleep 1; import -window root "$D/reply-gone.png"
ok "with no team to read it there is no line to write in" '! cmp -s "$D/reply-failed.png" "$D/reply-gone.png"'
ok "reply: it has no complaints of its own" '! grep -E "g4-help:.*(CRITICAL|WARNING)" "$T/reply.log"'
xdotool windowclose "$w"; sleep .5; kill $p 2> /dev/null; wait $p 2> /dev/null

# Who writes, and the lines of a note as they were written: put among the notes by the agent's own code, copied out of the window.
q=$(state lines); cp "$d"/{agent.pid,state,log} "$q"; : > "$q/notes"
G4_HELP_DIR=$q python3 - "$S/help/g4-help-agent" <<'P' > "$T/as-written"
import importlib.machinery, importlib.util, sys
sys.dont_write_bytecode = True; l = importlib.machinery.SourceFileLoader("agent", sys.argv[1]); a = importlib.util.module_from_spec(importlib.util.spec_from_loader("agent", l)); l.exec_module(a)
steps = ["Please try this:", "1. Open <Displays> & look", "2. Close it", "", "Thanks!"]
for note, want in (({"text": "As ever."}, ["As ever."]), ({"text": "a b", "lines": []}, ["a b"]), ({"text": "a b", "lines": "a"}, ["a b"]), ({"text": "x", "lines": [str(i) for i in range(1, 15)]}, [str(i) for i in range(1, 12)] + ["12 13 14"]),
                   ({"text": "x", "lines": ["y" * 500, "z" * 500]}, ["y" * 500, "z" * 99]), ({"text": "Please try this: 1. ...", "lines": steps}, steps)):
    print("same" if a.as_written(note) == want else f"OTHER {a.as_written(note)}")
a.append(a.NOTES, "fixed", a.as_written({"text": "The clock is right.\u2028you\tnot mine"})); a.append(a.NOTES, "info", a.as_written({"text": "...", "lines": steps}))
P
ok "the agent: a note of one line, of several, of too many, and one from an older g4-remote" '[ "$(sort "$T/as-written" | uniq -c | tr -s " ")" = " 6 same" ]'
ok "...each is one line among the notes, whatever is in it" '[ "$(cut -f1 "$q/notes" | tr "\n" " ")" = "fixed info " ] && [ "$(grep -o "$(printf "\342\200\250")" "$q/notes" | wc -l)" = 4 ]'
env G4_HELP_MODEL=PowerBook6,2 G4_HELP_NO_UNIQUE=1 G4_HELP_STATE="$q" G4_HELP_PAGE=mac GTK_A11Y=none NO_AT_BRIDGE=1 dbus-run-session -- "$T/g4-help" > "$T/lines.log" 2>&1 & p=$!
w=; for _ in $(seq 60); do w=$(xdotool search --onlyvisible --name '^Help Improve G4 Linux' 2> /dev/null | head -1); [ -n "$w" ] && break; sleep .5; done; sleep 1.5; import -window root "$D/lines.png"
eval "$(xdotool getwindowgeometry --shell "$w")"; steps=$(printf '%s\n' "Please try this:" "1. Open <Displays> & look" "2. Close it" "" "Thanks!")
xdotool windowfocus --sync "$w" mousemove --window "$w" 100 $((HEIGHT - ${NOTE_UP:-110})) click 1; sleep .3; xdotool key ctrl+a ctrl+c; sleep .5
ok "the window says that it's the G4 Linux team, and has the lines as they were written" '[ "$(timeout 5 xclip -o -selection clipboard)" = "$(printf "G4 Linux team\n%s" "$steps")" ]'
printf 'info\t1. first' >> "$q/notes"; printf '\342\200\250%s' $(seq 2 12) >> "$q/notes"; echo >> "$q/notes"; sleep 1.5; import -window root "$D/lines-twelve.png"
xdotool mousemove --window "$w" 85 $((HEIGHT - ${NOTE_UP:-110} - 103)) click --repeat 2 --delay 60 1; sleep .3; xdotool key ctrl+c; sleep .5      # (a word of "G4 Linux team", if that's at the top)
top=$(timeout 5 xclip -o -selection clipboard); ok "one with more lines than fit is shown from its start ($top)" '[ "$top" = Linux ]'
ok "lines: it has no complaints of its own" '! grep -E "g4-help:.*(CRITICAL|WARNING)" "$T/lines.log"'
xdotool windowclose "$w"; sleep .5; kill $p 2> /dev/null; wait $p 2> /dev/null

# Start a Help Session: how long it may last is chosen there, and it's what the agent is started with.
mkdir -p "$T/bin"; printf '#!/bin/sh\necho "$@" >> "%s/asked"\n' "$T" > "$T/bin/pkexec"; chmod +x "$T/bin/pkexec"
asks() {  # NAME CONF KEYS...: Start, KEYS in the question, Start Session
	name=$1 conf=$2; shift 2; rm -f "$T/asked"
	env PATH="$T/bin:$PATH" G4_HELP_CONF="$conf" G4_HELP_MODEL=PowerBook6,2 G4_HELP_NO_UNIQUE=1 G4_HELP_STATE="$T/none" G4_HELP_PAGE=mac G4_HELP_IDEA="$T/idea" GTK_A11Y=none NO_AT_BRIDGE=1 \
		dbus-run-session -- "$T/g4-help" > "$T/$name.log" 2>&1 & p=$!
	w=; for _ in $(seq 60); do w=$(xdotool search --onlyvisible --name '^Help Improve G4 Linux' 2> /dev/null | head -1); [ -n "$w" ] && break; sleep .5; done; sleep 1.5
	xdotool windowfocus --sync "$w" key alt+s; q=
	for _ in $(seq 20); do q=$(xdotool search --onlyvisible --class g4-help 2> /dev/null | grep -vx "$w" | head -1); [ -n "$q" ] && break; sleep .25; done
	sleep .7; [ -z "$q" ] || xdotool windowfocus --sync "$q"; for k in "$@"; do xdotool key "$k"; sleep .25; done
	import -window root "$D/$name.png"; xdotool key Return; sleep 1; asked=$(cat "$T/asked" 2> /dev/null)
	xdotool windowclose "$w" 2> /dev/null; sleep .4; kill $p 2> /dev/null; wait $p 2> /dev/null
}
asks start-usual /nonexistent
ok "a session is started for four hours if nothing else is chosen ($asked)" '[[ "$asked" = */g4-help-agent" start 4" ]]'
asks start-longest /nonexistent alt+i End Tab Tab
ok "two days can be chosen from the keyboard ($asked)" '[[ "$asked" = */g4-help-agent" start 48" ]]'
echo hours=12 > "$T/help.conf"; asks start-conf "$T/help.conf"
ok "help.conf's hours are the ones offered first ($asked)" '[[ "$asked" = */g4-help-agent" start 12" ]]'
echo hours=7 > "$T/help.conf"; asks start-other "$T/help.conf"
ok "hours the question doesn't have: four ($asked)" '[[ "$asked" = */g4-help-agent" start 4" ]]'
ok "a session doesn't look like none" '! cmp -s "$D/not-connected.png" "$D/session.png"'
ok "Everything Run is another page" '! cmp -s "$D/session.png" "$D/session-log.png"'
ok "Take Part is another page than This Mac" '! cmp -s "$D/take-part.png" "$D/not-connected.png"'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($D)"; [ $f = 0 ]
