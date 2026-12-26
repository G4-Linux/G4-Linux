#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-applications-sync in a folder of its own: does it keep /Applications in step, and does it do
# nothing, at once, when nothing changed? In the forge VM, with any system's launchers:
#   scripts/tests/applications-sync.sh [SYSTEM]     default: ~/work/image-root (only read)
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"; SYS=${1:-$HOME/work/image-root}; T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT
fail=0; ok() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1"; fail=1; fi; }
mkdir -p "$T/usr/share" "$T/var/lib/g4linux"; cp "$ROOT/branding/system/g4-applications-sync" "$T/sync"
cp -r "$SYS/usr/share/applications" "$T/usr/share/"; cp -r "$SYS/Applications" "$T/"
S=$T/usr/share/applications; A=$T/Applications
run() { G4_ROOT=$T sh "$T/sync" "$@"; }
programs() { strace -f -qq -e trace=execve -o "$T/trace" env G4_ROOT="$T" sh "$T/sync" >/dev/null; grep -c 'execve(' "$T/trace"; }
launcher() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=%s\nCategories=%s;\n' "$1" "$2" "$3" > "$T/new"; mv "$T/new" "$S/$2.desktop"; }

run > /dev/null; ok "a second pass finds nothing to do" '[ -z "$(run)" ] && [ -s "$T/var/lib/g4linux/applications.same" ]'
n=$(programs); ok "after that it's a handful of programs: $n" '[ "$n" -lt 12 ]'
launcher "A Test Game" test-game Game; ok "a new program appears" 'run | grep -q "^add .*A Test Game" && [ -x "$A/A Test Game.desktop" ]'
launcher "A Test Tool" test-tool System; run > /dev/null; ok "a tool goes into Utilities, and the game stays" '[ -x "$A/Utilities/A Test Tool.desktop" ] && [ -x "$A/A Test Game.desktop" ]'
run > /dev/null; rm "$A/A Test Game.desktop"; run > /dev/null; ok "a launcher that was thrown away comes back, as before" '[ -x "$A/A Test Game.desktop" ]'
run > /dev/null; rm "$S/test-game.desktop"; ok "-n says what it would do and does nothing" 'run -n | grep -q "^remove .*A Test Game" && [ -e "$A/A Test Game.desktop" ]'
run > /dev/null; ok "a removed program goes" '[ ! -e "$A/A Test Game.desktop" ] && [ -e "$A/Utilities/A Test Tool.desktop" ]'
rm "$S/test-tool.desktop"; touch -d '1 January 2001' "$S"; run > /dev/null; ok "also when the folder's date says 2001" '[ ! -e "$A/Utilities/A Test Tool.desktop" ]'
launcher "A Test Rogue" test-rogue Game; sed -i 's/^Exec=.*/Exec=g4-terminal --title=Rogue --geometry=80x26 -x test-rogue/' "$S/test-rogue.desktop"; launcher "A Second Terminal" g4-terminal Utility
run > /dev/null; ok "a game that runs in Terminal appears, and a second launcher of Terminal's own doesn't" '[ -x "$A/A Test Rogue.desktop" ] && [ ! -e "$A/A Second Terminal.desktop" ]'
rm "$S/test-rogue.desktop" "$S/g4-terminal.desktop"; run > /dev/null; ok "and it goes again" '[ ! -e "$A/A Test Rogue.desktop" ]'
launcher "Qt Assistant" assistant6 "Qt;Development"; launcher "Qt D-Bus Viewer" qdbusviewer6 "Qt;Development"; run > /dev/null
ok "Qt's tools for programmers, which come with a game, don't appear" '[ -z "$(ls "$A" | grep "^Qt ")" ]'; rm "$S/assistant6.desktop" "$S/qdbusviewer6.desktop"
launcher Geany geany "GTK;Development"; run > /dev/null; ok "an old disc's Geany, which nobody chose, has no launcher" '[ ! -e "$A/Geany.desktop" ]'
mkdir -p "$T/var/lib/portage"; echo dev-util/geany > "$T/var/lib/portage/world"; run > /dev/null; ok "one from the App Store has" '[ -x "$A/Geany.desktop" ]'
run > /dev/null; ok "and then there's nothing to do again" '[ -z "$(run)" ] && [ "$(programs)" -lt 14 ]'
rm "$S/geany.desktop" "$T/var/lib/portage/world"; run > /dev/null; ok "it goes when Geany is removed" '[ ! -e "$A/Geany.desktop" ]'
run > /dev/null; before=$(cd "$A" && find . -type f | sort | xargs -d '\n' md5sum); rm "$T/var/lib/g4linux/applications.same"; run > /dev/null
ok "the whole pass gives the same folder" '[ "$before" = "$(cd "$A" && find . -type f | sort | xargs -d "\n" md5sum)" ]'
own=$(cd "$SYS/Applications" && find . -name '*.desktop' | wc -l); ok "all $own launchers of the system's own are as they were" '[ "$own" -gt 0 ] && [ "$(cd "$SYS/Applications" && find . -name "*.desktop" -exec cmp -s {} "$A/{}" \; -print | wc -l)" = "$own" ]'
[ $fail = 0 ] && echo "all ok"; exit $fail
