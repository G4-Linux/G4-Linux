#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A right-click's menu does what's chosen from it, with the keys and with the pointer: in Stickies, Notes and Reminders,
# built here from this tree. Its own screen, bus and folder; it waits for results.
#   scripts/tests/context-menus.sh [APPS]       (the folder with the three in it, if it's another tree's)
# Needs gcc, GTK 3, SQLite, libical, Xvfb, xdotool, python3. G4_KEEP=1 keeps the folder.
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd) APPS=$(realpath "${1:-$(dirname "$0")/../../apps}")
T=$(mktemp -d "${TMPDIR:-/var/tmp}/context-menus.XXXXXX") H=$T/home
mkdir -p "$T/build" "$H"
. "$REPO/scripts/tests/app-screen.sh"
. "$REPO/scripts/tests/app-checks.sh"
WAIT=15         # (once a program has nothing more to do, what was chosen has happened, or won't)
trap 'stop_screen > /dev/null; [ -n "${G4_KEEP:-}" ] && echo "kept: $T" || rm -rf "${T:?}"' EXIT

for a in stickies notes reminders; do
	cp -a "$APPS/$a" "$T/build/" && make -s -C "$T/build/$a" clean && make -C "$T/build/$a" -j3 "g4-$a" > "$T/$a.make" 2>&1 ||
		{ echo "FAIL  $a doesn't build"; tail -5 "$T/$a.make"; exit 1; }
done

keys() { xdotool key --clearmodifiers "$@"; settled; }
shot() { "$T/build/vmshot" "$T/shots/$1.png" > /dev/null; }
titled() { xdotool search --onlyvisible --name "$1" > /dev/null 2>&1; }
begin() {                                               # NAME [VAR=VALUE...]: started, its window W there, at X Y
	local n=$1; shift
	stop_saved app; cat "$T/app.log" >> "$T/all.log" 2> /dev/null
	setsid env "$@" "$T/build/$n/g4-$n" > "$T/app.log" 2>&1 < /dev/null &
	save_proc app $!
	until_true 'W=$(xdotool search --onlyvisible --pid "$(saved_procs app | tail -1)" 2> /dev/null | head -1); [ -n "$W" ]' 120; settled
	eval "$(xdotool getwindowgeometry --shell "$W")"
}
steps_done() { until_true "grep -q '^test: $1' '$T/app.log'" 120; settled; }
menu() { xdotool mousemove $((X + $1)) $((Y + $2)) click "${3:-3}"; settled; }      # DX DY [BUTTON], from the window's corner

build_screen; gtk_look no; start_screen

echo "== Stickies"
notes() { xdotool search --onlyvisible --name '^Stickies$' 2> /dev/null | wc -l; }
colour() { grep -m1 '^colour=' "$H/.local/share/g4linux/stickies/stickies.ini" 2> /dev/null; }
bar() { xdotool windowactivate --sync "$W"; settled; menu $((WIDTH / 2)) 7; }
begin stickies; n=$(notes)
bar; shot stickies; keys Down Return
check "New Note, with the keys" '[ "$(notes)" = $((n + 1)) ]'
n=$(notes); bar; xdotool mousemove_relative 40 16 click 1; settled
check "...and with the pointer" '[ "$(notes)" = $((n + 1)) ]'
until_true colour > /dev/null; c=$(colour); bar; keys Down Down Right Down Return
check "Colour, and one from its own menu" '[ -n "$(colour)" ] && [ "$(colour)" != "$c" ]'
n=$(notes); bar; keys Up Up Return; shot stickies-delete; keys Return
check "Delete Note: it asks, and the note goes" '[ "$(notes)" = $((n - 1)) ]'

echo "== Notes"
ask() { python3 -c "
import sqlite3, sys
print(*[r[0] for r in sqlite3.connect('file:%s?mode=ro' % sys.argv[1], uri=True).execute(sys.argv[2])])" "$H/.local/share/g4linux/notes/notes.db" "$1" 2> /dev/null; }
begin notes G4_NOTES_TEST="new,type=Shopping,save"; steps_done save; shot notes
body=$(ask "select body from notes where title = 'Shopping'")
menu 414 47 1; shot notes-styles; keys Down Down Return
check "Heading, from the styles" '[ "$(ask "select body from notes where title = '\''Shopping'\''")" != "$body" ]'
menu 268 94; shot notes-note; keys Down Return
check "Pin Note, from the note's menu" '[ "$(ask "select pinned from notes where title = '\''Shopping'\''")" = 1 ]'
f=$(ask "select count(*) from folders"); menu 82 108; shot notes-folder; keys Down Return
check "New Folder, from the folders' menu: it asks for a name" 'titled "^New Folder"'
keys Return; check "...and makes it" '[ "$(ask "select count(*) from folders")" = $((f + 1)) ]'
# (what's below can't be done any other way. Folders: Notes at 108, the next at 131)
in_folder() { [ "$(ask "select count(*) from notes, folders where notes.title = 'Shopping' and notes.deleted = 0 and folders.id = notes.folder and folders.name = '$1'")" = 1 ]; }
menu 82 108 1; menu 268 94; keys Down Down Right Return
check "Move To, and the new folder from its own menu" 'in_folder "New Folder"'
menu 82 131; shot notes-second; keys Down Down Return
check "Rename Folder: it asks for the name" 'titled "^Rename Folder"'
xdotool type --clearmodifiers Shops; settled; keys Return; check "...and has it" 'in_folder Shops'
menu 82 131; keys Down Down Down Return; shot notes-delete; keys Return
check "Delete Folder: it asks, the folder goes, its note to Recently Deleted" \
	'[ "$(ask "select count(*) from folders")" = $f ] && [ "$(ask "select deleted > 0 from notes where title = '\''Shopping'\''")" = 1 ]'
menu 82 131 1; menu 268 94; shot notes-back; keys Down Return
check "Put Back: the deleted note is in Notes again" 'in_folder Notes'
menu 82 108 1; menu 268 94; keys Up Return
check "Delete, from the note's menu" '[ "$(ask "select deleted > 0 from notes where title = '\''Shopping'\''")" = 1 ]'

echo "== Reminders"
R=$H/.local/share/g4linux/reminders
lists() { ls "$R" 2> /dev/null | wc -l; }
begin reminders G4_REMINDERS_TEST="go=0,add=Milk"; steps_done add=; shot reminders
menu 264 112; shot reminders-one; keys Down Down Return
check "Flag, from a reminder's menu" 'grep -rqs "^X-G4LINUX-FLAGGED:TRUE" "$R"'
l=$(lists); menu 99 259; shot reminders-list; keys Down Return
check "New List, from a list's menu: it asks for a name" 'titled "^New List"'
keys Return; check "...and makes it" '[ "$(lists)" = $((l + 1)) ]'
# (nor these. Lists: Reminders at 259, the next at 290)
menu 99 290; shot reminders-second; keys Down Down Return
check "Rename List: it asks for the name" 'titled "^Rename List"'
xdotool type --clearmodifiers Groceries; settled; keys Return; check "...and has it" 'grep -qsx Groceries "$R"/*/displayname'
menu 99 290; keys Down Down Down Return; shot reminders-delete; keys Return
check "Delete List: it asks, and the list goes" '[ "$(lists)" = $l ] && ! grep -qsx Groceries "$R"/*/displayname'
now "...the other, and its reminder, as they were" 'grep -rqs "^SUMMARY:Milk" "$R"'
# (a sync takes a list away while its menu is open. Two seconds are plenty for Reminders to see it; if not, this only proves less)
menu 99 259; keys Down Return; keys Return; until_true '[ "$(lists)" = $((l + 1)) ]'; settled; menu 99 290
mv "$(dirname "$(grep -lsx "New List" "$R"/*/displayname)")" "$T/gone"; sleep 2; settled; keys Down Down Return; settled
now "a list that goes while its menu is open: its Rename does nothing, and Reminders is still there" '[ -d "$T/gone" ] && [ -n "$(saved_procs app)" ] && ! titled "^Rename List"'

stop_saved app; cat "$T/app.log" >> "$T/all.log"
now "no critical warning" '! grep -E "CRITICAL|AddressSanitizer|runtime error" "$T/all.log"'
echo "context-menus: $pass passed, $fail failed"
[ $fail = 0 ]
