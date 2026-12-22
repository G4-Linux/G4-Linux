#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Photos: an album's menu, in English and in a made-up language that has every word in [brackets]. Rename
# renames, and Delete Album deletes, whatever the words. (It went by the English ones: in any other
# language Rename deleted the album.) And Rename still does when the list beside the photos is made again
# while its window is up, as it is when an import ends or a card is put in (here Undo, asked for over the bus, does that).
#   scripts/tests/photos-album-menu.sh     (in the VM; a folder of its own in ~/work, and a screen of its own)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); . "$S/scripts/tests/own-procs.sh"; mkdir -p "$HOME/work"
T=$(mktemp -d "$HOME/work/photos-album.XXXXXX") || exit 1
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
X= A= B=; trap 'group_stop $A $B $X' EXIT
before() { local i; for i in $(seq 300); do eval "$1" && return 0; sleep .2; done; return 1; }     # a minute at most
cp -a "$S/apps/photos" "$T/photos"; make -s -C "$T/photos" clean; make -s -j3 -C "$T/photos" > "$T/build.log" 2>&1 || { tail "$T/build.log"; exit 1; }
mkdir -p "$T"/{home/Pictures,run,share/themes,loc}; chmod 700 "$T/run"; cp -a "$S/branding/desktop/theme" "$T/share/themes/G4"
python3 -B "$S/languages/g4tr.py" extract "$T/photos.pot" "$S/apps/photos" > "$T/extract.log" 2>&1 || { tail "$T/extract.log"; exit 1; }
python3 - "$T/photos.pot" "$T/xx.po" "$T/home/Pictures/one.png" <<'P'
import re, sys
from PIL import Image
Image.new("RGB", (640, 480), (90, 140, 60)).save(sys.argv[3])
out = ['msgid ""\nmsgstr ""\n"Language: en\\n"\n"Content-Type: text/plain; charset=UTF-8\\n"\n"Plural-Forms: nplurals=2; plural=n != 1;\\n"\n']
text = lambda e, k: "".join(re.findall(r'"(.*)"', m.group(1))) if (m := re.search(r'^%s ((?:".*"\n?)+)' % k, e, re.M)) else None
for e in re.split(r"\n\n+", open(sys.argv[1], encoding="utf-8").read())[1:]:
    e = "\n".join(l for l in e.split("\n") if not l.startswith("#")) + "\n"
    one, many, ctx = text(e, "msgid"), text(e, "msgid_plural"), text(e, "msgctxt")
    if one and "\\n" not in one:
        c = 'msgctxt "%s"\n' % ctx if ctx else ""
        out.append(c + ('msgid "%s"\nmsgid_plural "%s"\nmsgstr[0] "[%s]"\nmsgstr[1] "[%s]"\n' % (one, many, one, many) if many else 'msgid "%s"\nmsgstr "[%s]"\n' % (one, one)))
open(sys.argv[2], "w", encoding="utf-8").write("\n".join(out))
P
python3 -B "$S/languages/g4tr.py" compile "$T/xx.po" "$T/loc/xx/LC_MESSAGES/g4linux.mo" > "$T/compile.log" 2>&1 || { tail "$T/compile.log"; exit 1; }
setsid Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> "$T/display" > /dev/null 2>&1 < /dev/null & X=$!
before '[ -s "$T/display" ]' || exit 1
export DISPLAY=:$(cat "$T/display") HOME="$T/home" XDG_RUNTIME_DIR="$T/run" DBUS_SESSION_BUS_ADDRESS=disabled: XDG_DATA_DIRS="$T/share:/usr/local/share:/usr/share" \
	GTK_THEME=G4 NO_AT_BRIDGE=1 G4_LOCALEDIR="$T/loc" G4_PHOTOS_TEST=1 LANG=en_NZ.UTF-8
unset LC_ALL LC_MESSAGES XDG_DATA_HOME XDG_CONFIG_HOME XDG_CACHE_HOME XDG_PICTURES_DIR; xset r off
DB="$T/home/.local/share/g4linux/photos/library.db"
sql() { python3 -c "import sqlite3, sys; c = sqlite3.connect('$DB', timeout=20); print('|'.join(str(r[0]) for r in c.execute(sys.argv[1])), end=''); c.commit()" "$1"; }
wins() { xdotool search --onlyvisible --class photos 2> /dev/null | wc -l; }
menu() { xdotool mousemove 60 ${ROW:-240} click 3; before '[ $(wins) -gt 1 ]'; sleep 1; [ -n "${SHOT:-}" ] && import -window root "$SHOT-$l.png"; }
"$T/photos/g4-photos" --index > /dev/null 2>&1
for l in en xx; do
	sql "DELETE FROM albums"; sql "INSERT INTO albums(name, created) VALUES('Beach', 1)"
	LANGUAGE=$l setsid "$T/photos/g4-photos" > "$T/$l.log" 2>&1 < /dev/null & A=$!
	w=; before 'w=$(xdotool search --onlyvisible --name "^\[*Photos\]*$" 2> /dev/null | head -1); [ -n "$w" ]'; sleep 5
	ok "$l: the window is in its language" '[ "$(xdotool getwindowname $w)" = "$([ $l = en ] && echo Photos || echo "[Photos]")" ]'
	xdotool windowfocus $w
	menu; xdotool key Down Return
	d=; before 'd=$(xdotool search --onlyvisible --name "^\[*Rename Album\]*$" 2> /dev/null | head -1); [ -n "$d" ] || [ -z "$(sql "SELECT name FROM albums")" ]'
	[ -n "$d" ] && { xdotool windowfocus $d; sleep .5; xdotool key ctrl+a; xdotool type --delay 40 Coast; xdotool key Return; before '[ "$(sql "SELECT name FROM albums")" = Coast ]'; }
	ok "$l: Rename renames, and the album is there" '[ "$(sql "SELECT name FROM albums")" = Coast ]'
	before '[ $(wins) = 1 ]'; sleep 1; xdotool windowfocus $w
	[ -n "$d" ] && { menu; xdotool key Down Down Return; before '[ -z "$(sql "SELECT name FROM albums")" ]'; }
	ok "$l: Delete Album deletes it" '[ -n "$d" ] && [ -z "$(sql "SELECT name FROM albums")" ]'
	group_stop $A; A=
done
echo '<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-BUS Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:path='"$T"'/run/bus</listen><auth>EXTERNAL</auth><policy context="default"><allow own="*"/><allow send_destination="*"/><allow receive_sender="*"/></policy></busconfig>' > "$T/bus.conf"
setsid dbus-daemon --config-file="$T/bus.conf" --nofork > "$T/bus.log" 2>&1 < /dev/null & B=$!
before '[ -S "$T/run/bus" ]'; export DBUS_SESSION_BUS_ADDRESS="unix:path=$T/run/bus"
all() { sql "SELECT name FROM albums ORDER BY name"; }
sql "DELETE FROM albums"; sql "INSERT INTO albums(name, created) VALUES('Beach', 1)"; sql "INSERT INTO albums(name, created) VALUES('Snow', 2)"
l=undo; LANGUAGE=en setsid "$T/photos/g4-photos" > "$T/$l.log" 2>&1 < /dev/null & A=$!
w=; before 'w=$(xdotool search --onlyvisible --name "^Photos$" 2> /dev/null | head -1); [ -n "$w" ]'; sleep 5; xdotool windowfocus $w
menu; xdotool key Down Down Return; before '[ "$(all)" = Snow ]'; before '[ $(wins) = 1 ]'; sleep 1; xdotool windowfocus $w
menu; xdotool key Down Return; d=; before 'd=$(xdotool search --onlyvisible --name "^Rename Album$" 2> /dev/null | head -1); [ -n "$d" ]'
gdbus call --session --dest org.g4linux.Photos --object-path /org/g4linux/Photos --method org.gtk.Actions.Activate undo '[]' '{}' > "$T/undo" 2>&1
before '[ "$(all)" = "Beach|Snow" ]'
ok "the list is made again while the rename window is up" '[ -n "$d" ] && [ "$(all)" = "Beach|Snow" ]'
[ -n "$d" ] && { xdotool windowfocus $d; sleep .5; xdotool key ctrl+a; xdotool type --delay 40 Winter; xdotool key Return; before '[ "$(all)" = "Beach|Winter" ] || [ $(wins) = 1 ]'; sleep 1; }
ok "the album has its new name" '[ "$(all)" = "Beach|Winter" ]'
group_stop $A; A=
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($T)"
exit $((f > 0))
