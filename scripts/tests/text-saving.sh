#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Text saves a document as the file it was: private stays private, a link stays a link, one that's locked isn't written
# over, and the colour tags stay; what another program wrote meanwhile isn't gone over without a question; a file that
# can't be read any more is said once; and Quit doesn't take a document from under Save As.
#   scripts/tests/text-saving.sh        in the forge VM (gcc, GTK 3, GtkSourceView, Xvfb, xdotool, python3); needs no root
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/text-saving.XXXXXX"); mkdir -p "$W/run" "$W/src" "$W/home" "$W/d/real"; chmod 700 "$W/run"
pass=0 fail=0 XV= P=
trap 'for p in $P $XV; do kill "$p" 2>/dev/null; done; rm -rf "${W:?}"' EXIT
ok() { pass=$((pass + 1)); echo "ok    $1"; }
no() { fail=$((fail + 1)); echo "FAIL  $1"; }
is() { if [ "$2" = "$3" ]; then ok "$1"; else no "$1: '$2', not '$3'"; fi; }
export LANG=C.UTF-8 LC_ALL=C.UTF-8 DBUS_SESSION_BUS_ADDRESS=disabled: XDG_RUNTIME_DIR=$W/run NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export HOME=$W/home XDG_DATA_HOME=$W/home/share XDG_CONFIG_HOME=$W/home/config XDG_CACHE_HOME=$W/home/cache GDK_BACKEND=x11 G4_TEXT_NO_UNIQUE=1 G4_NO_LINGER=1

cp -R "$S"/apps/text/. "$W/src/"; rm -f "$W/src/g4-text"
make -s -C "$W/src" CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" g4-text || exit 1
exec 8> "$W/display"
Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for i in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done
[ -s "$W/display" ] || { echo "FAIL  there's no screen to test on"; exit 1; }
DISPLAY=:$(cat "$W/display"); export DISPLAY
text() { local log=$1 steps=$2; shift 2; G4_TEXT_TEST=$steps "$W/src/g4-text" "$@" > "$W/$log.log" 2>&1 < /dev/null & P="$P $!"; last=$!; }
until_said() { local i; for i in $(seq 200); do grep -q -- "$2" "$W/$1.log" && return 0; sleep .2; done; return 1; }
count() { xdotool search --onlyvisible --name . 2>/dev/null | while read -r x; do [ "$(xdotool getwindowpid "$x" 2>/dev/null)" = "$last" ] && echo; done | wc -l; }
finish() { local i p; for p in $P; do for i in $(seq 200); do kill -0 "$p" 2>/dev/null || break; sleep .2; done; kill "$p" 2>/dev/null; wait "$p" 2>/dev/null; done; P=; }

D=$W/d
for f in private.rtf real/shared.rtf fixed.rtf; do printf '{\\rtf1\\ansi Hello\\par}' > "$D/$f"; done; echo Hello > "$D/plain.txt"
chmod 600 "$D/private.rtf" "$D/plain.txt"; ln -s real/shared.rtf "$D/link.rtf"; chmod 444 "$D/fixed.rtf"
tags() { python3 -c 'import os, sys
try: print(os.getxattr(sys.argv[1], "user.xdg.tags").decode())
except OSError: print("none")' "$1"; }
for f in private.rtf plain.txt; do python3 -c 'import os, sys; os.setxattr(sys.argv[1], "user.xdg.tags", b"Red,Work")' "$D/$f" || echo "      (no tags on this disk)"; done
for f in private.rtf link.rtf fixed.rtf plain.txt; do text "$f" "type=NEW ,save,answer=cancel,quit,answer=discard" "$D/$f"; done; finish
is "a private document, saved: still private" "$(stat -c %a "$D/private.rtf"), $(grep -c NEW "$D/private.rtf")" "600, 1"
is "one opened through a link: the link's still there, and its file has what was typed" "$(readlink "$D/link.rtf"), $(grep -c NEW "$D/real/shared.rtf")" "real/shared.rtf, 1"
[ "$(id -u)" = 0 ] || is "one that's locked isn't written over" "$(stat -c %a "$D/fixed.rtf"), $(grep -c NEW "$D/fixed.rtf")" "444, 0"
is "colour tags stay, on rich text and plain" "$(tags "$D/private.rtf"); $(tags "$D/plain.txt") $(grep -c NEW "$D/plain.txt")" "Red,Work; Red,Work 1"

F=$D/both.txt; echo mine > "$F"
text both "type=NEW ,wrap,wrap,save,wrap,answer=cancel,wrap,saveas=$D/ready,wrap,wrap,wrap,quit,answer=discard" "$F"
until_said both "type=NEW"; echo "theirs, and newer" > "$F"; until_said both "saveas="
is "another program changed it meanwhile: Save asks, and Cancel leaves theirs" "$(cat "$F")" "theirs, and newer"; finish
echo mine > "$F"; text both "type=NEW ,wrap,wrap,save,wrap,answer=save,wrap,quit,answer=discard" "$F"
until_said both "type=NEW"; echo "theirs, and newer" > "$F"; finish
is "...and Save Anyway puts mine in its place" "$(cat "$F")" "NEW mine"

F=$D/table.rtf; printf '{\\rtf1\\ansi\\trowd\\cellx1000\\cellx2000\\pard\\intbl Name\\cell Age\\cell\\row\\pard After\\par}' > "$F"; cp "$F" "$D/kept.rtf"; cp "$F" "$D/table2.rtf"
text table "type=NEW ,save,answer=cancel,quit,answer=discard" "$F"; text table2 "type=NEW ,save,answer=save,type=MORE ,save,quit" "$D/table2.rtf"; finish
if cmp -s "$F" "$D/kept.rtf"; then ok "a table that Text can't keep: Save asks, and Cancel leaves the file"; else no "a table: the file was written over"; fi
is "...Save Anyway saves the words, a cell from its neighbour, and asks no more" "$(grep -c 'NEW MORE Name\\tab Age' "$D/table2.rtf")" 1

text bar "saveasdlg,wrap,quit,wrap,wrap,wrap,wrap,answer=save,wrap,answer=save,wrap,quit" "$D/plain.txt"; until_said bar "test: quit"; sleep 2
is "Quit in the menu bar while Save As is open: the document's still there" "$(count)" 2; finish

F=$D/run.log; echo line > "$F"; text again "wrap,wrap" "$F"; for i in $(seq 100); do [ "$(count)" = 1 ] && break; sleep .2; done
w=$(xdotool search --onlyvisible --name . | tail -1); root=$(xdotool search --maxdepth 0 --name '.*' 2>/dev/null | head -1)
look() { xdotool windowfocus "${root:-1}" 2>/dev/null; sleep .5; xdotool windowfocus "$w"; sleep 1.5; }
look; printf 'line\n\0\n' > "$F"; look; is "a file that can't be read any more: it says so" "$(count)" 2
xdotool windowfocus "$(xdotool search --onlyvisible --name . | grep -vx "$w" | tail -1)"; sleep .5; xdotool key Return; sleep 1; look
is "...once" "$(count)" 1; kill "$last" 2>/dev/null; finish

if grep -haE 'runtime error|AddressSanitizer|CRITICAL' "$W"/*.log | sort | uniq -c | head -5 | grep .; then no "nothing went wrong inside"; else ok "nothing went wrong inside"; fi
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]
