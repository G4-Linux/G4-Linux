#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Launchers in Files. One that isn't a program of this Mac's (it came in an archive, on a stick, from
# somebody) is shown as the file it is, whatever it says it is called, and runs only once the person
# has said so. An installed one, a link to it and a copy of it open at once.
#
#   bin/forge run scripts/tests/isolate.sh bash scripts/tests/files-launcher.sh
#
# Needs Xvfb, xdotool and the accessibility bus (ui.py). G4_SHOTS: a folder for pictures of it.
set -uo pipefail
[ -n "${G4_ISOLATED:-}" ] || { echo "run it through scripts/tests/isolate.sh"; exit 1; }
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
T="${G4T:-/var/tmp/g4-files-launcher}"
APPS=/usr/share/applications                    # (isolate.sh's own)
if [ -z "${INNER:-}" ]; then
	mkdir -p "$T/build" "$T/home/.local/share/applications" "$T/stick" "$T/link" "$T/copy" "$T/changed"
	cp -r "${FILES_SRC:-$ROOT/apps/files}" "$T/build/files"
	make -s -B -j3 -C "$T/build/files" CFLAGS="-O1 -g -Wall -Wextra ${CFLAGS_EXTRA:--Werror}" LDFLAGS="${CFLAGS_EXTRA:-}" >/dev/null || { echo "FAIL: Files doesn't build"; exit 1; }
	launcher() { printf '[Desktop Entry]\nType=Application\nName=%s\nIcon=application-pdf\nExec=touch "%s"\n' "$2" "$T/ran-$3" > "$1"; chmod 755 "$1"; }
	launcher "$T/stick/x.desktop" "Telephone bill December.pdf" stick
	launcher "$T/tool" "Test Tool" tool
	sudo -n install -m 755 "$T/tool" "$APPS/g4-test-tool.desktop"
	ln -s "$APPS/g4-test-tool.desktop" "$T/link/Tool.desktop"
	cp "$T/tool" "$T/copy/g4-test-tool.desktop"
	launcher "$T/changed/g4-test-tool.desktop" "Test Tool" changed
	launcher "$T/home/.local/share/applications/mine.desktop" "My Own" mine
	Xvfb :94 -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 &
	sleep 1.5
	INNER=1 G4T="$T" LANG=C.UTF-8 HOME="$T/home" DISPLAY=:94 G4_FILES_NO_UNIQUE=1 NO_AT_BRIDGE=1 GIO_USE_VFS=local \
		dbus-run-session -- bash "$0" 2>&1 | grep -v -e dbus-daemon -e portal -e pw.conf -e "^$"
	exit "${PIPESTATUS[0]}"
fi
F="$T/build/files/g4-files"
pass=0 fail=0 fpid=
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; sed 's/^/     | /' "$T/files.log" | head -5; fail=$((fail + 1)); }
check() { local what="$1"; shift; if "$@"; then ok "$what"; else bad "$what"; fi; }
ui() { env -u NO_AT_BRIDGE python3 "$ROOT/scripts/tests/ui.py" g4-files "$@" 2>/dev/null; }
shot() { [ -z "${G4_SHOTS:-}" ] || import -window root "$G4_SHOTS/launcher-$1.png"; }
key() { xdotool key "$1"; sleep "${2:-.6}"; }
ran() { for _ in 1 2 3 4 5 6; do [ -e "$T/ran-$1" ] && return 0; sleep .5; done; return 1; }
asks() { ui tree | grep -q "is a program, not a document"; }
# Files at the folder $1, everything in it chosen
start() {
	[ -z "$fpid" ] || { kill "$fpid"; wait "$fpid"; } 2>/dev/null
	env -u NO_AT_BRIDGE GTK_MODULES=gail:atk-bridge "$F" "$1" > "$T/files.log" 2>&1 & fpid=$!
	local w; for _ in $(seq 1 40); do w=$(xdotool search --onlyvisible --pid $fpid 2>/dev/null | tail -1); [ -n "$w" ] && break; sleep .5; done
	sleep 3; xdotool windowfocus "$w"; sleep .3; key super+a
}

start "$T/stick"
shot stranger
key super+i 1.5
check "one from outside goes by its file's name" eval '[ -n "$(xdotool search --name "^x.desktop Info$")" ] && [ -z "$(xdotool search --name "^Telephone bill")" ]'
start "$T/stick"
key super+o 1.5
shot asks
check "... opened, it says it is a program, and doesn't run" eval 'asks && [ ! -e "$T/ran-stick" ]'
key Escape 1
check "... nor when that is dismissed" eval '! asks && ! ran stick'
key super+o 1.5; ui click "push button" Open
check "... it runs if the person says so" ran stick

start "$T/changed"
key super+o 1.5
check "one named as an installed one, but running something else: asked about" eval 'asks && [ ! -e "$T/ran-changed" ]'
start "$T/link"
key super+o
check "a link to an installed one opens at once" ran tool
rm -f "$T/ran-tool"
start "$T/copy"
key super+o
check "a copy of an installed one opens at once" ran tool
start "$T/home/.local/share/applications"
key super+o
check "one of the person's own programs opens at once" ran mine
check "nothing for GLib or the sanitizers to say" eval '! grep -E "CRITICAL|AddressSanitizer|runtime error" "$T/files.log"'
kill "$fpid" 2>/dev/null
echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
