#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A right-click's menu does what's chosen from it, with the keys and with the pointer; and what syncing takes away while
# its menu is open is left alone, and so is everything else: in Stickies, Notes, Reminders, Calendar and Contacts, built
# here from this tree. Its own screen, bus and folder; it waits for results.
#   scripts/tests/context-menus.sh [APPS [PROGRAM...]]       (the folder with the programs, if it's another tree's; which)
# Needs gcc, GTK 3, SQLite, libical, libsoup 3, libxml2, Xvfb, xdotool, python3 with Pillow. G4_KEEP=1 keeps the folder.
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd) APPS=$(realpath "${1:-$(dirname "$0")/../../apps}")
shift; WANTED=" ${*:-stickies notes reminders calendar contacts} "
wants() { [[ $WANTED = *" $1 "* ]]; }
T=$(mktemp -d "${TMPDIR:-/var/tmp}/context-menus.XXXXXX") H=$T/home
mkdir -p "$T/build" "$H"
. "$REPO/scripts/tests/app-screen.sh"
. "$REPO/scripts/tests/app-checks.sh"
WAIT=15         # (once a program has nothing more to do, what was chosen has happened, or won't)
trap 'stop_screen > /dev/null; [ -n "${G4_KEEP:-}" ] && echo "kept: $T" || rm -rf "${T:?}"' EXIT

cp -a "$APPS/dav" "$APPS/reminders" "$T/build/"         # (Calendar is built with parts of both)
for a in $WANTED; do
	cp -a "$APPS/$a" "$T/build/" && make -s -C "$T/build/$a" clean && make -C "$T/build/$a" -j3 LIBSECRET=0 "g4-$a" > "$T/$a.make" 2>&1 ||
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
windows() { xdotool search --onlyvisible --pid "$(saved_procs app | tail -1)" 2> /dev/null | wc -l; }
alive() { [ -n "$(saved_procs app)" ]; }

build_screen; gtk_look no; start_screen

if wants stickies; then echo "== Stickies"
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
fi

if wants notes; then echo "== Notes"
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
fi

if wants reminders; then echo "== Reminders"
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
fi

if wants calendar; then echo "== Calendar"
# An event today, all day, in a calendar that's pure magenta, and twelve others next month. "Syncing" writes all thirteen again,
# and has come in once Calendar's own list of them has it.
CALS=$H/.local/share/g4linux/calendars C=$CALS/test
mkdir -p "$C" "$CALS/second" "$H/.config/g4linux"; printf '[Calendar]\nview=1\n' > "$H/.config/g4linux/calendar.ini"
echo Test > "$C/displayname"; echo "#ff00ff" > "$C/color"; echo Second > "$CALS/second/displayname"; echo "#00ff00" > "$CALS/second/color"
event() {                                               # UID SUMMARY DAY [RRULE]
	printf '%s\r\n' BEGIN:VCALENDAR VERSION:2.0 "PRODID:-//G4 Linux//tests//EN" BEGIN:VEVENT "UID:$1" DTSTAMP:20261201T000000Z \
		"SUMMARY:$2" "DTSTART;VALUE=DATE:$(date -d "$3" +%Y%m%d)" ${4:-} END:VEVENT END:VCALENDAR > "$C/.new" && mv "$C/.new" "$C/$1.ics"
}
synced() {                                              # WORD [RRULE]: a word they all have then
	local i; for i in $(seq 12); do event "other-$i" "Other $i $1" "+$((30 + i)) days"; done; event today "Today $1" today "${2:-}"
	until_true "[ \"\$(grep -c 'Other [0-9]* $1' '$H/.cache/g4linux/calendar/test.idx' 2> /dev/null)\" = 12 ]" 120; settled
}
colour() {                                              # RRGGBB in the list of calendars, or beside it: where it begins, PX PY
	shot look; read -r PX PY < <(python3 -c "
import sys; from PIL import Image
i = Image.open(sys.argv[1]).convert('RGB'); p = i.load(); x0, x1, c = int(sys.argv[2]), int(sys.argv[3]), tuple(bytes.fromhex(sys.argv[4]))
s = [(x, y) for x in range(x0, min(x1, i.width)) for y in range(i.height) if p[x, y] == c]
print(s[0][0], sorted(y for x, y in s if x == s[0][0])[sum(x == s[0][0] for x, y in s) // 2]) if s else print(0, 0)" \
		"$T/shots/look.png" $([ "$2" = list ] && echo "$X $((X + 190))" || echo "$((X + 250)) 9999") "$1"); [ "$PX" != 0 ]
}
on_event() { colour ff00ff event; xdotool mousemove $((PX + 30)) $((PY + 2)) click "${1:-3}"; settled; }
files() { cat "$C"/*.ics "$CALS/second"/*.ics 2> /dev/null | md5sum; }
lost() { local i l=; for i in today $(seq -f other-%g 12); do [ -e "$C/$i.ics" ] || l+=" $i"; done; [ -z "$l" ] || echo " (lost:$l)"; }
begin calendar; synced first; on_event; shot calendar-event; keys Down Return; shot calendar-open; xdotool type --clearmodifiers Lunch; settled; keys Return
check "Open, from an event's menu: its name can be changed" 'grep -q "^SUMMARY:.*Lunch" "$C/today.ics"'
on_event; keys Down Down Right; shot calendar-calendars; keys Return
check "Calendar, and the other one" '[ -e "$CALS/second/today.ics" ] && [ ! -e "$C/today.ics" ]'
rm "$CALS/second/today.ics"; synced second; on_event; keys Up Return
check "Delete: the event goes, and no other" '[ ! -e "$C/today.ics" ] && [ "$(ls "$C"/*.ics | wc -l)" = 12 ]'
synced third; on_event; synced fourth; f=$(files); keys Up Return; settled; shot calendar-menu-gone
now "one that syncing changes while its menu is open: Delete deletes nothing, and Calendar is still there$(lost)" 'alive && [ "$(files)" = "$f" ]'
alive || begin calendar
synced fifth "RRULE:FREQ=WEEKLY"; n=$(windows); on_event; keys Up Return; shot calendar-asks
check "Delete, of one that repeats: it asks" '[ "$(windows)" = $((n + 1)) ]'
synced sixth "RRULE:FREQ=WEEKLY"; f=$(files); keys Return; settled; shot calendar-asked
now "...and one that syncing changes while it asks stays, as do the others$(lost)" 'alive && [ "$(files)" = "$f" ]'
alive || begin calendar
synced seventh; colour ff00ff event; d=$([ $PX -gt 620 ] && echo -110 || echo 110)
xdotool mousemove $((PX + 30)) $((PY + 2)) mousedown 1; xdotool mousemove_relative -- $((d / 2)) 0; xdotool mousemove_relative -- $((d / 2)) 0; settled
synced eighth; f=$(files); xdotool mousemove_relative 2 0; xdotool mouseup 1; settled; shot calendar-dropped
now "one that syncing changes while it's being dragged isn't moved, nor another" 'alive && [ "$(files)" = "$f" ]'
alive || begin calendar
synced ninth; on_event; keys Down Down Right; mv "$CALS/second" "$T/second"; until_true '! colour 00ff00 list'; f=$(files); keys Return; settled
now "a calendar that goes while it's in the menu: the event stays where it is" 'alive && [ "$(files)" = "$f" ]'
alive || begin calendar
colour ff00ff list; xdotool mousemove $((PX + 40)) $((PY + 2)) click 1; settled; on_event; keys Down Return; xdotool type --clearmodifiers Dinner; settled
mv "$C" "$T/test"; until_true '! colour ff00ff list'; shot calendar-gone; keys Escape; xdotool mousemove $((X + 500)) $((Y + 500)) click 1; settled
now "a calendar that goes while an event of it is open: Calendar is still there, and doesn't bring it back" 'alive && [ ! -e "$C" ]'
fi

if wants contacts; then echo "== Contacts"
P=$H/.local/share/g4linux/contacts/personal; mkdir -p "$P"; echo personal > "$P/displayname"
card() { printf '%s\r\n' BEGIN:VCARD VERSION:3.0 "UID:$1" "N:$3;$2;;;" "FN:$2 $3" END:VCARD > "$P/$1.vcf"; }
card ana Ana Able; card bo Bo Baker; card cy Cy Carter
printf '%s\r\n' BEGIN:VCARD VERSION:3.0 UID:team N:Team FN:Team X-ADDRESSBOOKSERVER-KIND:group END:VCARD > "$P/team.vcf"
cards() { ls "$P"/*.vcf | wc -l; }
# (a sync takes one away, or brings one back. Two seconds are plenty for Contacts to see it; if not, this only proves less)
away() { mv "$P/$1.vcf" "$T/"; sleep 2; settled; }
back() { mv "$T/$1.vcf" "$P/"; sleep 2; settled; }
# (the people: at 83, 110 and 137; the group at 146)
begin contacts; n=$(windows); menu 295 137; shot contacts-person; keys Up Return; shot contacts-delete
check "Delete Card, from a person's menu: it asks" '[ "$(windows)" = $((n + 1)) ]'
keys Tab Return; check "...and the card goes, no other" '[ ! -e "$P/cy.vcf" ] && [ "$(cards)" = 3 ]'
menu 295 83; keys Down Down Right Return
check "Add to Group, and the group from its own menu" 'grep -q "MEMBER.*ana" "$P/team.vcf"'
menu 295 110; keys Up Return; away bo; keys Tab Return; settled; shot contacts-gone
now "a card that goes while it asks: no other does, and Contacts is still there" 'alive && [ -e "$P/ana.vcf" ] && [ "$(cards)" = 2 ]'
alive || begin contacts
menu 89 146; shot contacts-group; keys Down Return; check "Rename Group, from a group's menu: it asks for the name" 'titled "^Rename Group"'
xdotool type --clearmodifiers Crew; settled; keys Return; check "...and the group has it" 'grep -q "^FN:Crew" "$P/team.vcf"'
menu 89 146; keys Down Return; away team; xdotool type --clearmodifiers Band; settled; keys Return; settled
now "a group that goes while its name is asked for stays away" 'alive && [ "$(cards)" = 1 ] && ! grep -qs Band "$P"/*.vcf'
alive || begin contacts
back bo; back team; n=$(windows); keys ctrl+n; xdotool type --clearmodifiers Zed; settled; menu 295 110; shot contacts-typed; keys Up Return; shot contacts-typed-asks
check "another person right-clicked while a card is being typed: it's kept, and their menu works" 'grep -qs "^FN:Zed" "$P"/*.vcf && [ "$(windows)" = $((n + 1)) ]'
keys Escape; alive || begin contacts
keys ctrl+n; xdotool type --clearmodifiers Yan; settled; menu 295 110 1; keys Down Down Up; shot contacts-clicked
check "...the same with a plain click, and the arrow keys after it" 'alive && grep -qs "^FN:Yan" "$P"/*.vcf'
alive || begin contacts
n=$(cards); menu 89 146; keys Up Return; shot contacts-group-asks; keys Tab Return
check "Delete Group: it goes, its people stay" '[ ! -e "$P/team.vcf" ] && [ -e "$P/ana.vcf" ] && [ "$(cards)" = $((n - 1)) ]'
fi

stop_saved app; cat "$T/app.log" >> "$T/all.log"
now "no critical warning" '! grep -E "CRITICAL|AddressSanitizer|runtime error" "$T/all.log"'
echo "context-menus: $pass passed, $fail failed"
[ $fail = 0 ]
