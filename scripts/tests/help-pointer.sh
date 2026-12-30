#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The pointer stays in sight while one writes to the team in Help Improve G4 Linux: a text field of GTK's hides it at a key, and it's shown again
# only once the program has seen it move. The real window on a made-up session, on a screen of its own, in the VM itself.
#   scripts/tests/help-pointer.sh [HELP]       HELP: the folder with g4-help.c (default: this tree's)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); H=${1:-$S/help}; mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/help-pointer.XXXXXX") || exit 2; f=0 X= A= G=
trap '[ -z "$G" ] || { kill -CONT "$G"; kill "$G"; sleep 1; } 2> /dev/null; kill $A $X 2> /dev/null; rm -rf "${T:?}" 2> /dev/null' EXIT
ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
# What X shows of the pointer: "hidden", or a number for its picture.
cat > "$T/shown.c" <<'C'
#include <stdio.h>
#include <X11/extensions/Xfixes.h>
int main(void)
{
	Display *d = XOpenDisplay(NULL);
	XFixesCursorImage *i = d ? XFixesGetCursorImage(d) : NULL;
	unsigned long sum = 0, any = 0;
	if (!i)
		return 2;
	for (int k = 0; k < i->width * i->height; k++) {
		any |= i->pixels[k] & 0xff000000UL;
		sum = (sum * 31 + (i->pixels[k] & 0xffffffffUL)) % 1000003;
	}
	if (any)
		printf("%lu\n", sum);
	else
		puts("hidden");
	return 0;
}
C
gcc -O1 -o "$T/shown" "$T/shown.c" -lX11 -lXfixes && gcc -std=gnu11 -O1 -I"$H" -o "$T/g4-help" "$H/g4-help.c" $(pkg-config --cflags --libs gtk+-3.0) -lm || exit 2
exec 3<> <(:); Xvfb -displayfd 3 -screen 0 1280x900x24 -nolisten tcp > /dev/null 2>&1 & X=$!
read -r -t 20 n <&3 || exit 2
mkdir -m 700 "$T/run"; mkdir "$T/s"; export DISPLAY=:$n XDG_RUNTIME_DIR=$T/run XDG_CONFIG_HOME=$T/config HOME=$T
now=$(date +%s); echo $$ > "$T/s/agent.pid"
printf 'status=working\nid=G4-0000-TEST\nstarted=%s\nexpires=%s\nteam_ago=4\nchecked=%s\nerror=\nrunning=\n' $((now - 600)) $((now + 13800)) "$now" > "$T/s/state"
printf 'found\tThe brightness keys did nothing.\nfixed\tThey work now.\n' > "$T/s/notes"; printf 'ran\tuname -a\ndone\t0\t412\n' > "$T/s/log"
python3 - "$T/s" "$T/given" <<'P' & A=$!
import socket, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); s.bind(sys.argv[1] + "/reply")
while True:
    b = s.recv(8192)
    open(sys.argv[2], "ab").write(b + b"\n"); open(sys.argv[1] + "/notes", "ab").write(b"you\t" + b + b"\n")
P
sleep .5
G4_HELP_MODEL=PowerBook6,2 G4_HELP_NO_UNIQUE=1 G4_HELP_STATE="$T/s" G4_HELP_PAGE=mac GTK_A11Y=none NO_AT_BRIDGE=1 \
	dbus-run-session -- sh -c 'echo $$ > "$1/pid"; exec "$1/g4-help"' - "$T" > "$T/log" 2>&1 &
w=; for _ in $(seq 60); do w=$(xdotool search --onlyvisible --name '^Help Improve G4 Linux' 2> /dev/null | head -1); [ -n "$w" ] && break; sleep .5; done
[ -n "$w" ] || { echo "Help's window didn't come"; exit 2; }
G=$(cat "$T/pid"); sleep 2; eval "$(xdotool getwindowgeometry --shell "$w")"
to() { xdotool mousemove --window "$w" "$1" "$2"; sleep "${3:-.4}"; }
shown() { "$T/shown"; }
# The line to write in: from below, the first place in the window where the pointer isn't the arrow any more.
to 150 $((HEIGHT - 4)); arrow=$(shown); y=0
for up in $(seq 20 4 160); do to 150 $((HEIGHT - up)) .1; [ "$(shown)" = "$arrow" ] || { y=$((HEIGHT - up - 8)); break; }; done
[ $y != 0 ] || { echo "the line to write in wasn't found"; exit 2; }
rest=$((y - 200)); [ $rest -gt 60 ] || rest=60
to 150 $y; text=$(shown); xdotool windowfocus --sync "$w" click 1; sleep .3
# write: the pointer back in the field, seen there, and a few letters written
write() { to 150 $y; to 153 $y; xdotool type --delay 30 "hello"; sleep .4; }
write; ok "it stays in sight while one types ($(shown))" '[ "$(shown)" = "$text" ]'
write; to 300 $rest; to 160 $y; ok "it's there after a movement out of the field and one back ($(shown))" '[ "$(shown)" != hidden ]'
write; xdotool mousemove 2 2; sleep .4; kill -STOP "$G"; to 300 $rest; ok "it's there when it comes back to the window while Help is busy ($(shown))" '[ "$(shown)" != hidden ]'; kill -CONT "$G"; sleep .4
write; kill -STOP "$G"; to 300 $rest; ok "it's there wherever it's moved in the window while Help is busy ($(shown))" '[ "$(shown)" != hidden ]'; kill -CONT "$G"; sleep .4
write; xdotool key BackSpace; sleep .2; ok "it stays in sight when a letter is taken away" '[ "$(shown)" != hidden ]'
xdotool key Return; sleep 1; ok "it stays in sight when the answer is sent" '[ "$(shown)" != hidden ]'
ok "what was written is sent, once" '[ "$(cat "$T/given" 2> /dev/null)" = hellohellohellohellohell ]'
to 150 $((HEIGHT - 4)); ok "outside the field it's the arrow" '[ "$(shown)" = "$arrow" ]'
ok "Help has no complaints of its own" '! grep -E "g4-help:.*(CRITICAL|WARNING)" "$T/log"'
[ $f = 0 ] && echo "all passed" || { echo "$f failed"; exit 1; }
