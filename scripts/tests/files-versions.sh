#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# "Restore an Earlier Version…" in Files: what it opens Backups with, and when the right-click menu has it.
#   bin/forge run scripts/tests/files-versions.sh          G4_SHOTS=FOLDER keeps pictures of the menu, light and dark
# In the forge VM, on a screen, a session bus and a home folder of its own. (CFLAGS_EXTRA: e.g. -fsanitize=address.)
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
# (Files makes its sidebar again for every disk that's mounted, and in the VM other people's come and go all the time)
[ -n "${G4_ISOLATED:-}" ] || exec "$ROOT/scripts/tests/isolate.sh" bash "$ROOT/scripts/tests/files-versions.sh"
. "$ROOT/scripts/tests/own-procs.sh"
BR=$HOME/work/buildroot-ppc
T=$(mktemp -d "$HOME/work/files-versions.XXXXXX") || exit 1      # (not /var/tmp: GIO keeps no Trash there)
XV= BUS= APP= fail=0 pass=0
halt() { [ -n "$APP" ] && group_stop "$APP"; APP=; }
trap 'halt; [ -n "$BUS" ] && group_stop "$BUS"; [ -n "$XV" ] && group_stop "$XV"; rm -rf "${T:?}"' EXIT
check() { if eval "$2"; then echo "PASS $1"; pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
mkdir -p "$T/home/Documents/Letters" "$T/home/.config/gtk-3.0" "$T/run" "$T/bin" "$T/share/themes" "$T/etc"; chmod 700 "$T/run"
ln -s "$ROOT/branding/desktop/theme" "$T/share/themes/G4"
echo "Kia ora" > "$T/home/Documents/Letters/Mere 100%.txt"; echo x > "$T/outside.txt"
cp -r "$ROOT/apps/files" "$T/src"
sed -i "s|\"/etc/g4linux/backup.conf\"|\"$T/etc/backup.conf\"|" "$T/src/window.c"; grep -q "$T/etc/backup.conf" "$T/src/window.c" || { echo "FAIL the file that says there are backups has moved"; exit 1; }
nice make -s -B -j2 -C "$T/src" CFLAGS="-O1 -g -Wall -Wextra ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" > "$T/make.log" 2>&1 || { tail -20 "$T/make.log"; echo "FAIL Files doesn't build"; exit 1; }
printf '#!/bin/sh\nprintf "%%s\\n" "$#" "$@" > "%s/new" && mv "%s/new" "%s/opened"\n' "$T" "$T" "$T" > "$T/bin/g4-backups"; chmod 755 "$T/bin/g4-backups"
gcc -O1 -o "$T/vmshot" "$ROOT/scripts/tests/vmshot.c" $(pkg-config --cflags --libs gtk+-3.0) 2> /dev/null

exec 3< <(exec setsid Xvfb -displayfd 1 -screen 0 1024x768x24 -nolisten tcp 2> /dev/null); XV=$!; read -r N <&3
exec 4< <(exec setsid dbus-daemon --session --nofork --print-address=1 2> /dev/null); BUS=$!; read -r DBUS_SESSION_BUS_ADDRESS <&4
export DBUS_SESSION_BUS_ADDRESS DISPLAY=:$N HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_DATA_HOME=$T/home/.local/share XDG_CACHE_HOME=$T/cache
export XDG_RUNTIME_DIR=$T/run XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/local/share:/usr/share NO_AT_BRIDGE=1 LANG=C.UTF-8 PATH=$T/bin:$PATH ASAN_OPTIONS=detect_leaks=0
export GIO_USE_VFS=local               # (gvfsd isn't on this bus, and Files would wait for it)
look() { printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\ngtk-application-prefer-dark-theme = %s\n' "$1" > "$HOME/.config/gtk-3.0/settings.ini"
	xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "$([ "$1" = true ] && echo 'dark accent=#0a84ff' || echo 'light accent=#007aff')"; }
# (the menu bar's items are actions of the window's, on the session bus; an answer also means that it has dealt with what came before)
answers() { gdbus call --session --dest org.g4linux.Files --object-path /org/g4linux/Files/window/1 --method org.gtk.Actions.List 2> /dev/null | grep -q versions; }
settle() { sleep 1; for _ in $(seq 60); do answers && break; sleep 1; done; sleep 1; }
files() { halt; setsid "$T/src/g4-files" --view=list "$@" > "$T/app.log" 2>&1 < /dev/null & APP=$!; settle
	W=$(xdotool search --onlyvisible --pid "$APP" 2> /dev/null | tail -1); [ -n "$W" ] && xdotool windowfocus "$W"; xdotool mousemove 512 400; settle; }
all() { xdotool key --clearmodifiers ctrl+a; settle; }
# picture NAME: of the right-click menu, once it's there
picture() { [ -n "${G4_SHOTS:-}" ] || return 0
	"$T/vmshot" "$T/before.png"; xdotool mousemove 300 96 click 3       # (the first row)
	for _ in $(seq 20); do sleep 1; "$T/vmshot" "$G4_SHOTS/$1.png"; cmp -s "$T/before.png" "$G4_SHOTS/$1.png" || break; done
	sleep 1; "$T/vmshot" "$G4_SHOTS/$1.png"; xdotool key Escape; settle; }
item() { rm -f "$T/opened"; gdbus call --session --dest org.g4linux.Files --object-path /org/g4linux/Files/window/1 --method org.gtk.Actions.Activate versions '[]' '{}' > /dev/null; for _ in $(seq 20); do [ -e "$T/opened" ] && break; sleep .2; done; cat "$T/opened" 2> /dev/null; }
look false
L="$HOME/Documents/Letters"
files "$L"
check "nothing chosen: the folder itself" '[ "$(item)" = "$(printf "2\n--versions\n%s" "$L")" ]'
all
check "a file chosen: that file, whatever its name" '[ "$(item)" = "$(printf "2\n--versions\n%s" "$L/Mere 100%.txt")" ]'
picture files-none
files "$T"
check "a folder that Backups doesn't keep: Backups opens, and that's all" '[ "$(item)" = 0 ]'
touch "$T/etc/backup.conf"; files "$L"; all; picture files-menu
[ -n "${G4_SHOTS:-}" ] && { look true; files "$L"; all; picture files-menu-dark; }
check "nothing on its stderr" '! grep -E "CRITICAL|WARNING|Sanitizer|runtime error" "$T/app.log"'
echo "== $pass passed, $fail failed"
[ "$fail" = 0 ]
