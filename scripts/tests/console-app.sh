#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Console: a program that writes without end doesn't fill the memory, the end of the log is what's
# shown, a log can be opened and the messages shown saved, and Command-C copies the chosen one.
#   scripts/tests/console-app.sh     (in the VM; its files go in a new folder in ~/work, its screen is :274)
set -u
D=${TEST_DISPLAY:-:274}; [ -e "/tmp/.X${D#:}-lock" ] && { echo "display $D is taken"; exit 1; }
R=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/console-app.XXXXXX")
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
pids=(); trap 'for p in "${pids[@]}"; do kill "$p" 2> /dev/null; done' EXIT
cp -a "$R/apps/console" "$T/plain"; cp -a "$R/apps/console" "$T/checked"; cp -a "$R/apps/wm" "$T/wm"
make -s -C "$T/wm" CFLAGS=-O2 g4-wm > "$T/build.log" 2>&1 &&
make -s -C "$T/plain" CFLAGS="-O2 -g" >> "$T/build.log" 2>&1 &&
make -s -C "$T/checked" CFLAGS="-O1 -g -fsanitize=address,undefined" LDFLAGS="-fsanitize=address,undefined" >> "$T/build.log" 2>&1 || { cat "$T/build.log"; exit 1; }
export HOME="$T/home" XDG_DATA_HOME="$T/home/.local/share" XDG_CONFIG_HOME="$T/home/.config" DISPLAY=$D NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 GTK_THEME=Adwaita ASAN_OPTIONS=detect_leaks=0
unset XDG_DATA_DIRS; mkdir -p "$T/run"; chmod 700 "$T/run"
# (not the VM's own bus: a Console already there, another test's, would be the one that answers)
export DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR="$T/run"
L=$XDG_DATA_HOME/g4linux/session.log; mkdir -p "${L%/*}" "$HOME/Documents" "$XDG_CONFIG_HOME"; echo 'XDG_DOCUMENTS_DIR="$HOME/Documents"' > "$XDG_CONFIG_HOME/user-dirs.dirs"; : > "$L"
Xvfb "$D" -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & pids+=($!)
for i in $(seq 400); do xdotool getdisplaygeometry > /dev/null 2>&1 && break; sleep .2; done; xset r off
win() { xdotool search --onlyvisible --name "^$(sed 's/[()]/[&]/g' <<< "$1")" 2> /dev/null | tail -1; }
seen() { local i; for i in $(seq 80); do [ -n "$(win "$1")" ] && return 0; sleep .25; done; echo "      (it says: $(xdotool search --onlyvisible --name . getwindowname 2> /dev/null | tr '\n' ';'))"; return 1; }
to() { local i w; for i in $(seq 400); do w=$(win "$1"); [ -n "$w" ] && { sleep .3; xdotool windowfocus "$w"; sleep .3; return 0; }; sleep .25; done; echo "      (no window called $1: $(xdotool search --onlyvisible --name . getwindowname 2> /dev/null | tr '\n' ';'))"; return 1; }
key() { local k; for k in "$@"; do xdotool key --clearmodifiers "$k"; sleep .3; done; }
rss() { awk '/VmRSS/ {print int($2 / 1024)}' /proc/$1/status; }
write() { python3 - "$@" <<'PY'
import sys
a, n = int(sys.argv[1]), int(sys.argv[2])
with open(sys.argv[3], "a") as o:
    for i in range(a, a + n): o.write(f"Dec 22 10:00:{i % 60:02} tasman runaway[77]: message {i} once more, as it has been doing all day{' error' if i % 1000 == 0 else ''}\n")
PY
}
run() { "$T/$1/g4-console" "${@:2}" >> "$T/app.log" 2>&1 & APP=$!; pids+=($APP); }

run plain; to 'Console (0 messages)'; xdotool mousemove 700 500; sleep 1
import -window root "$T/empty.png"; before=$(rss $APP)
for r in $(seq 0 29); do write $((r * 20000)) 20000 "$L"; sleep .8; done     # (about 50 MB, 1.7 MB at a time)
write 600000 1 "$L"; sleep 4; after=$(rss $APP); echo "      memory: $before MB, then $after MB after $(du -m "$L" | cut -f1) MB of messages"
ok "50 MB written while it looks on: it hasn't kept it all" '[ $((after - before)) -lt 45 ]'
ok "...and says how many it has" 'seen "Console ([2-9][0-9],?[0-9]* messages)"'
kill $APP; wait $APP 2> /dev/null

: > "$L"; write 0 30000 "$L"; run checked; to 'Console (30,?000 messages)'
for r in $(seq 1 6); do write $((r * 30000)) 20000 "$L"; sleep 1.5; done; sleep 2
to Console; key ctrl+f; xdotool type --delay 30 "message 199999 "; sleep 2
ok "the newest is found after the oldest went" 'seen "Console (1 message)"'
key ctrl+a; xdotool type --delay 30 "message 5 "; sleep 2
ok "the oldest has gone" 'seen "Console (0 messages)"'; import -window root "$T/none.png"
key ctrl+a BackSpace; sleep 1.5; key ctrl+k; sleep 1; ok "Clear" 'seen "Console (0 messages)"'
echo "Dec 22 11:00:00 tasman one[1]: a last word" >> "$L"; sleep 2.5
ok "...then a new one is shown by itself" 'seen "Console (1 message)"'
xdotool mousemove 500 143 click 1; sleep .5; key ctrl+c; sleep .5
ok "Copy: the chosen message, whole" '[ "$(timeout 5 xclip -selection clipboard -o)" = "Dec 22 11:00:00 tasman one[1]: a last word" ]'
"$T/wm/g4-wm" > "$T/wm.log" 2>&1 & pids+=($!); sleep 3     # (a dialog wants a window manager: Return does nothing without)
to 'Console (1 message)'; key ctrl+s; to "Save the Messages Shown"; sleep 3; key Return     # (the name and folder it suggests)
ok "Save: what's shown" 'for i in $(seq 40); do [ -s "$HOME/Documents/Session.log" ] && break; sleep .25; done; [ "$(cat "$HOME/Documents/Session.log")" = "Dec 22 11:00:00 tasman one[1]: a last word" ]'
kill $APP; wait $APP 2> /dev/null

printf 'one\ntwo error: no\nthree\n' > "$T/Sent by Mere.log"; run checked "$T/Sent by Mere.log"; to 'Console (3 messages)'
ok "a log given to it is opened" 'seen "Console (3 messages)"'; import -window root "$T/given.png"
kill $APP; wait $APP 2> /dev/null

write 0 60000 "$T/big.log"; run checked "$T/big.log"; to 'Console ('; sleep 1
xdotool mousemove --window "$(win 'Console (')" 500 250 click 1; sleep .5
for i in $(seq 20); do kill -0 $APP 2> /dev/null || break; xdotool key ctrl+r Up Down; sleep .2; done; sleep 3
ok "Reload, and another message chosen before it's read again: still running" 'kill -0 $APP && seen "Console ([1-9][0-9],?[0-9]* messages)"'
kill $APP 2> /dev/null; wait $APP 2> /dev/null

# a line that isn't UTF-8, in the log that Console's own complaints would go to
printf "player: can't open Caf\351.ogg\nlater\n" > "$L"; (exec "$T/checked/g4-console" >> "$L" 2>&1) & APP=$!; pids+=($APP); to 'Console ('; sleep 5
ok "a line that isn't UTF-8 is shown, and nothing is said of it" '[ $(grep -ac "" "$L") -le 4 ] && ! grep -aq "UTF-8" "$L"'; tail -n +3 "$L" | head -3
kill $APP; wait $APP 2> /dev/null; run checked "$T/isn't.log"; sleep 1
for i in $(seq 80); do [ -n "$(xdotool search --onlyvisible --name . 2> /dev/null | sed -n 2p)" ] && break; sleep .25; done; sleep 1; import -window root "$T/gone.png"
ok "one that isn't there: still running, and nothing for the sanitizers to say" 'kill -0 $APP && ! grep -qE "ERROR|runtime error|CRITICAL" "$T/app.log"'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($T)"
exit $((f > 0))
