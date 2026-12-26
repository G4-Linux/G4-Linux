#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Contacts and Notes make a list again while it's on the screen: a search, a cleared one, an entry that's deleted, new, or renamed so that it moves.
# The new rows are added hidden and then shown together (g4rows.h); where a screen reader may be, one after the other as ever. Each program is run
# both ways here and the same is done in both: after each step the whole screen, each page of the list, who's chosen, the place in the list and the
# keyboard's focus have to be the same, a screen reader has to find the same, and no picture may be drawn while a row is still hidden.
# Homes and a screen of its own, G4 Linux's theme, no server. In the VM:
#   scripts/tests/lists-refilled.sh [contacts|notes...]       PROGRAMS=FOLDER: g4-contacts and g4-notes, instead of building them
#   BEFORE=FOLDER: compared with an older version's programs instead; then what a screen reader is told meanwhile has to be the same, too
#   SANITIZE=1: with the address and undefined behaviour sanitizers;  PICTURES=FOLDER keeps the pictures that differ;  SLOW=3: waits three times as long, for a computer with much else to do
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/lists-refilled.XXXXXX) || exit 1
X= P= pass=0 fail=0 FONTS=${FONTS:-$HOME/work/buildroot-ppc/usr/share}
trap 'kill $P $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
wait_s() { sleep "$(awk "BEGIN { print $1 * ${SLOW:-1} }")"; }
ok() { pass=$((pass + 1)); echo "ok    $1"; }
no() { fail=$((fail + 1)); echo "FAIL  $1"; }
[ $# -gt 0 ] || set -- contacts notes
if [ -z "${PROGRAMS:-}" ]; then
	PROGRAMS=$W/programs; mkdir $PROGRAMS; cp -r $S/apps $W/apps
	F=; [ -z "${SANITIZE:-}" ] || F="-g -fsanitize=address,undefined -fno-omit-frame-pointer"
	for a in "$@"; do rm -f $W/apps/$a/*.o $W/apps/$a/g4-$a; make -s -C $W/apps/$a CFLAGS="-O1 $F" LDFLAGS="$F" g4-$a > $W/make 2>&1 && cp $W/apps/$a/g4-$a $PROGRAMS/ || { tail -20 $W/make; exit 1; }; done
fi
cc -shared -fPIC -O1 -Wall -Wextra $(pkg-config --cflags gtk+-3.0) -o $W/do.so $S/scripts/tests/lists-refilled.c $(pkg-config --libs gtk+-3.0) -ldl || exit 1
mkdir -p $W/share/themes; cp -r $S/branding/desktop/theme $W/share/themes/G4
cat > $W/fonts.conf <<F
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$FONTS/fonts/inter</dir><cachedir>$W/fonts</cachedir></fontconfig>
F
export XDG_DATA_DIRS=$W/share:$FONTS:/usr/share FONTCONFIG_FILE=$W/fonts.conf LANG=C.UTF-8 LC_ALL=C.UTF-8 TZ=UTC GDK_BACKEND=x11 GTK_OVERLAY_SCROLLING=0 GSETTINGS_BACKEND=memory
export DBUS_SESSION_BUS_ADDRESS=disabled: G4_CONTACTS_NO_UNIQUE=1 G4_NOTES_NO_UNIQUE=1 G4_NO_LINGER=1 LISTS_DO=$W/do ASAN_OPTIONS=detect_leaks=0:verify_asan_link_order=0
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE GTK_MODULES LISTS_TOLD
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 300); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display); xset r off      # (or a busy computer makes two of one key)

home() { # PROGRAM: a new one, with 150 in the list
	export HOME=$W/home XDG_RUNTIME_DIR=$W/home/run; rm -rf "${W:?}/home"; mkdir -p $HOME/.config/gtk-3.0 $XDG_RUNTIME_DIR; chmod 700 $XDG_RUNTIME_DIR
	printf '[Settings]\ngtk-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\ngtk-cursor-blink = false\ngtk-xft-rgba = none\ngtk-xft-hintstyle = hintslight\n' > $HOME/.config/gtk-3.0/settings.ini
	if [ $1 = notes ]; then
		NO_AT_BRIDGE=1 G4_NOTES_TEST=wait,quit timeout 60 $PROGRAMS/g4-notes >> $W/log 2>&1 < /dev/null; conf=$(grep -rl '^\[Notes\]' $HOME/.config | head -1)
		sed -i '/^note=/d; /^gallery=/d' "$conf"; printf 'note=3\ngallery=0\n' >> "$conf"
	fi
	python3 - $1 $HOME/.local/share/g4linux <<'PY'
import sys, os, sqlite3
which, home = sys.argv[1:]
odd = {4: "Zoë", 5: "שרה כהן", 9: "Wolfeschlegelsteinhausenbergerdorff the Younger of Lower Somewhere", 12: "Дмитрий", 14: "李小龙", 19: "a <b> & \"c\"", 33: "x"}
if which == "contacts":
    b = home + "/contacts/home"; os.makedirs(b); open(b + "/displayname", "w").write("Home\n")
    for i in range(1, 151):
        n = odd.get(i, ["Robin", "Sam", "Alex", "Jo"][i % 4]); extra = "ORG:%s\r\nX-ABSHOWAS:COMPANY\r\n" % f"P{i:03} Ltd" if i % 11 == 0 else ""
        open(f"{b}/p{i:03}.vcf", "w").write(f"BEGIN:VCARD\r\nVERSION:3.0\r\nUID:p{i:03}\r\nN:P{i:03};{n};;;\r\nFN:{n} P{i:03}\r\n{extra}END:VCARD\r\n")
else:
    d = sqlite3.connect(home + "/notes/notes.db"); d.execute("delete from notes")
    for i in range(1, 151):
        t, s = odd.get(i, f"Note {i:03}"), odd.get(i * 2 % 35, "and a line under it" if i % 6 else "")
        d.execute("insert into notes (id, folder, title, snippet, plain, body, picture, pinned, created, modified) values (?, 1, ?, ?, ?, ?, ?, ?, ?, ?)",
                  (i, t, s, f"{t}\n{s}", f"{t}\n{s}", None, i in (6, 40), 1700000000 - i, 1700000000 - i * 40000))
    d.commit()
PY
}
start() { # PROGRAM FOLDER NO_AT_BRIDGE      ("01" keeps GTK from looking for a screen reader here, but the programs don't take it for a no)
	export NO_AT_BRIDGE=$3
	LD_PRELOAD=$W/do.so $2/g4-$1 >> $W/log 2>&1 < /dev/null & P=$!; w=
	for _ in $(seq 300); do w=$(xdotool search --all --onlyvisible --pid $P --name "^$title$" 2>/dev/null | head -1); [ -n "$w" ] && break; sleep .1; done
	[ -n "$w" ] || { no "$1 has no window"; tail -5 $W/log; exit 1; }
	xdotool windowmove $w 0 0 windowsize $w 1000 660 windowfocus $w; wait_s 1.5
}
stop() { kill $P; wait $P 2>/dev/null; P=; }
tell() { echo "$*" > $W/do.new; mv $W/do.new $W/do; for _ in $(seq 1200); do [ -e $W/do ] || return; sleep .05; done; no "$title doesn't answer: $*"; }
at() { xdotool mousemove $1 $2; }
search() { at $search; xdotool click 1 key ctrl+a BackSpace; [ -z "$1" ] || xdotool type "$1"; at 1095 695; wait_s 1.5; }
seen() { # WHAT: the screen, what's chosen and where; then each page of the list, and back
	at 1095 695; wait_s .5; tell still; n=$((n + 1)); echo "$1" > $here/$n.what; import -window root $here/$n-0.png; tell list $here/$n.list
	read -r _ _ _ _ _ was _ high _ < $here/$n.list; high=${high%,}
	for ((y = 0; y < high; y += 450)); do tell scroll $y; wait_s .4; tell still; import -window root $here/$n-$((y / 450 + 1)).png; done
	tell scroll $was; wait_s .4; tell still
}
look() { [ -e "$here/$n.told" ] && n=$((n + 1)); tell told $here/$n.told; }
steps() {
	at $row; xdotool click 1; wait_s .8; at $row; xdotool click --repeat 3 --delay 60 5; wait_s .5; seen "one chosen, and scrolled"
	search "$many"; seen "a search that finds many"
	search "$few"; seen "a search that finds a few"
	search ""; seen "the search cleared"
	at $row; xdotool click 1; wait_s .5; delete; wait_s 1.5; seen "one deleted"
	new; wait_s 1.5; seen "a new one"
	at $row; xdotool click 1; wait_s .8; rename; wait_s 2.5; seen "one renamed, so that it's elsewhere"
	if [ $a = contacts ]; then
		tell scroll 1200; wait_s .5; at $row; xdotool click 1; wait_s .8; xdotool key Down Down; wait_s .8
		sed 's/^N:P130;/N:B130;/' $HOME/.local/share/g4linux/contacts/home/p130.vcf > $W/new.vcf; mv $W/new.vcf $HOME/.local/share/g4linux/contacts/home/p130.vcf; wait_s 3
		seen "another program renamed one, while the keyboard is in the list"
	fi
	tell dark 1; wait_s 1; search "$few"; search ""; seen "a search and none again, in Dark"
}
for a in "$@"; do
	case $a in
	contacts) title=Contacts row="300 300" search="320 52" many=P0 few=P07
		delete() { xdotool key Delete; wait_s 1; d=$(xdotool search --onlyvisible --pid $P 2>/dev/null | grep -vx $w | tail -1); xdotool windowfocus $d; wait_s .3; xdotool key Tab space; wait_s 1; xdotool windowfocus $w; }
		new() { xdotool key ctrl+n; wait_s 1; xdotool type Quinn; wait_s .3; xdotool key ctrl+l; }
		rename() { xdotool key ctrl+l; wait_s 1; xdotool type Zz; xdotool key ctrl+l; } ;;
	notes) title=Notes row="300 300" search="910 45" many=Note few=Note\ 07
		delete() { xdotool key ctrl+BackSpace; }
		new() { xdotool key ctrl+n; wait_s 1; xdotool type Quinn; wait_s 1; }
		rename() { at 700 400; xdotool click 1 key ctrl+Home type Zz; } ;;
	esac
	how=(one:$PROGRAMS:01 together:$PROGRAMS:1); [ -z "${BEFORE:-}" ] || how[0]=one:$BEFORE:1
	for h in "${how[@]}"; do IFS=: read -r name from bridge <<< $h; here=$W/$a-$name n=0; mkdir $here; home $a; start $a $from $bridge; steps; stop; done
	old=$W/$a-one new=$W/$a-together
	for i in $(seq $n); do
		what="$title, $(cat $new/$i.what)" bad= pages=0
		for f in $new/$i-*.png; do
			g=${f##*/}; off=$(compare -metric AE -fuzz 0.5% $old/$g $f $W/off.png 2>&1); off=${off%% *}; pages=$((pages + 1))
			[ "$off" = 0 ] || { bad="$bad ${g%.png}: $off pixels;"; [ -z "${PICTURES:-}" ] || { cp $old/$g $PICTURES/$a-${g%.png}-one.png; cp $f $PICTURES/$a-${g%.png}-together.png; cp $W/off.png $PICTURES/$a-${g%.png}-off.png; }; }
		done
		[ $(ls $old/$i-*.png | wc -l) = $pages ] || bad="$bad another number of pages;"
		cmp -s $old/$i.list $new/$i.list || bad="$bad before: $(cat $old/$i.list), now: $(cat $new/$i.list);"
		if [ -z "$bad" ]; then ok "$what: the same ($(cat $new/$i.list); $((pages - 1)) pages)"; else no "$what:$bad"; fi
	done
	read -r all hidden <<< $(cat $new/*.frames | awk '{ a += $1; h += $2 } END { print a, h }')
	if [ $all -gt 50 ] && [ $hidden = 0 ]; then ok "$title: no picture was drawn while a row was hidden ($all pictures)"; else no "$title: $hidden of $all pictures were drawn while a row was hidden"; fi

	# what a screen reader finds, and is told meanwhile
	how=(one:$PROGRAMS:01 together:$PROGRAMS:1); [ -z "${BEFORE:-}" ] || how=(one:$BEFORE:01 now:$PROGRAMS:01 together:$PROGRAMS:1)
	export LISTS_TOLD=1
	for h in "${how[@]}"; do IFS=: read -r name from bridge <<< $h; here=$W/$a-told-$name n=0; mkdir $here; home $a; start $a $from $bridge; at $row; xdotool click 1; wait_s .8; look; search "$many"; look; search "$few"; look; search ""; look; stop; done
	unset LISTS_TOLD; old=$W/$a-told-one new=$W/$a-told-together bad=
	for f in $new/*.told; do cmp -s $old/${f##*/} $f || bad="$bad ${f##*/}: $(diff $old/${f##*/} $f | head -3);"; done
	if [ -z "$bad" ] && [ $(wc -l < $new/$n.told) -gt 150 ]; then ok "$title: a screen reader finds the same rows ($(cat $new/*.told | wc -l) lines)"; else no "$title: a screen reader finds something else:$bad"; fi
	if [ -n "${BEFORE:-}" ]; then
		new=$W/$a-told-now bad=; for f in $new/*.events; do cmp -s $old/${f##*/} $f || bad="$bad ${f##*/}: $(diff $old/${f##*/} $f | head -3);"; done
		if [ -z "$bad" ] && [ $(cat $new/*.events | wc -l) -gt 150 ]; then ok "$title: a screen reader is told the same as before ($(cat $new/*.events | wc -l) things)"; else no "$title: a screen reader is told something else:$bad"; fi
	fi
done
if grep -qaE "runtime error|AddressSanitizer|CRITICAL" $W/log; then no "something went wrong inside: $(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/log | head -2)"; else ok "nothing went wrong inside"; fi
[ -z "${PICTURES:-}" ] || cp $W/log $PICTURES/log
echo "Lists that are filled again: $pass passed, $fail failed"
[ $fail = 0 ]
