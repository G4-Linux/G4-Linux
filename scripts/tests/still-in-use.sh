#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A row, a panel or a window that goes while something still uses it. Each program is built with the address
# sanitizer, which here also fills what's given back (GTK, which isn't built with it, finds that too), and is worked
# with real clicks and keys by hands.c. Each has a home, a bus and a screen of its own. In the build VM:
#   scripts/tests/still-in-use.sh [photos] [reminders] [books] [music] [notes] [fontbook] [text] [files] [printers]
# (printers: with CUPS's headers in /usr/include, or CUPS_INC=/folder/that/has/cups)
set -u
SRC=$(cd "$(dirname "$0")/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/still-in-use.XXXXXX")
X= B= pass=0 fail=0
trap 'for p in $B $X; do kill "$p" 2>/dev/null; done; [ -n "${KEEP:-}" ] && echo "kept: $W" || rm -rf "${W:?}"' EXIT
ok() { pass=$((pass + 1)); echo "ok   $1"; }
no() { fail=$((fail + 1)); echo "FAIL $1"; }
want() { case " $groups " in *" $1 "*) ;; *) return 1 ;; esac; }
groups=${*:-photos reminders books music notes fontbook text files printers}

mkdir -p "$W/apps" "$W/bin"
gcc -Wall -Wextra -O1 -fPIC -shared $(pkg-config --cflags gtk+-3.0) -o "$W/hands.so" "$SRC/scripts/tests/hands.c" $(pkg-config --libs gtk+-3.0) -lX11 -lXtst || exit 1
exec 5> "$W/display"; Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp -noreset > "$W/xvfb.log" 2>&1 < /dev/null 5>&5 & X=$!
exec 5>&-; for _ in $(seq 100); do [ -s "$W/display" ] && break; sleep .1; done
export DISPLAY=:$(cat "$W/display") PATH=$W/bin:$PATH GDK_BACKEND=x11 GTK_THEME=Adwaita NO_AT_BRIDGE=1 LANG=C.UTF-8 LC_ALL=C.UTF-8 GSETTINGS_BACKEND=memory \
	ASAN_OPTIONS=detect_leaks=0:exitcode=77:max_free_fill_size=65536:free_fill_byte=165
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE
# (a bus that starts nothing of the VM's: no portals, which take seconds and leave a mount behind)
cat > "$W/bus.conf" <<C
<busconfig><type>session</type><listen>unix:path=$W/bus</listen><auth>EXTERNAL</auth>
<policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>
C
dbus-daemon --config-file="$W/bus.conf" --nofork > "$W/bus.log" 2>&1 < /dev/null & B=$!
export DBUS_SESSION_BUS_ADDRESS=unix:path=$W/bus

build() { cp -R "$SRC/shell" "$W/" 2>/dev/null; cp -R "$SRC/apps/$1" "$W/apps/" && make -s -j${JOBS:-3} -C "$W/apps/$1" CFLAGS="-O1 -g -fsanitize=address -fno-omit-frame-pointer" LDFLAGS=-fsanitize=address > "$W/$1.build" 2>&1 || { tail -5 "$W/$1.build"; no "$1 builds"; return 1; }; }
home() { export HOME=$W/home-$1 XDG_RUNTIME_DIR=$W/run-$1; mkdir -p "$HOME/Pictures" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"; mkdir -p "$HOME/.config/gtk-3.0"; printf '[Settings]\ngtk-enable-animations = false\n' > "$HOME/.config/gtk-3.0/settings.ini"; }
hands() {       # NAME STEPS PROGRAM ARGS...: the program is still there after the steps (ENDS=1: or they end it, and it ends well)
	local n=$1 s=$2 r; shift 2
	HANDS=$s GTK_MODULES=$W/hands.so timeout -k 5 120 "$@" > "$W/log" 2>&1 < /dev/null; r=$?
	if [ $r = 0 ] && { [ -n "${ENDS:-}" ] || grep -q '^hands: done' "$W/log"; } && ! grep -q AddressSanitizer "$W/log"; then ok "$n"; else
		no "$n (ended with $r after: $(grep '^hands:' "$W/log" | tail -1))"; grep -m1 -A9 'ERROR: AddressSanitizer' "$W/log" | cut -c1-140; fi
}

# A new album makes the side bar's rows again: not while the list is still at the row that was clicked
if want photos && build photos; then
	home photos
	hands "Photos: New Album… from the side bar, then the arrow keys" $'row New Album\nwait 1\ntype trip\nkey Return\nwait 1\nkey Down\nkey Up\nkey Up\nwait 1' "$W/apps/photos/g4-photos"
	n=$(python3 -c "import sqlite3; print(sqlite3.connect('$HOME/.local/share/g4linux/photos/library.db').execute('SELECT count(*) FROM albums').fetchone()[0])")
	[ "$n" = 1 ] && ok "...and there's one album" || no "...and there's one album (there are $n)"
	home photos-info
	python3 - "$HOME/Pictures" <<'P'
import struct, sys, zlib
c = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
for n in range(3):
    open("%s/%d.png" % (sys.argv[1], n), "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", 64, 48, 8, 2, 0, 0, 0)) +
                                                    c(b"IDAT", zlib.compress((b"\0" + bytes([n * 80, 90, 60]) * 64) * 48)) + c(b"IEND", b""))
P
	for k in "key Control+w" "close"; do      # (close: as its red button does)
		ENDS=1 hands "Photos: closed while the Info panel is open ($k)" $'wait 6\nkey Control+a\nwait 1\nkey Right\nwait 1\nact info\nwait 2\n'"$k"$'\nwait 3' "$W/apps/photos/g4-photos"
	done
fi

# Choosing a list makes the lists' rows again
if want reminders && build reminders; then
	home reminders
	hands "Reminders: a list chosen with the mouse, then the arrow keys" $'act new-list\nwait 1\ntype work\nkey Return\nwait 1\nact new-list\nwait 1\ntype shop\nkey Return\nwait 1\nrow work\nwait 1\nkey Down\nkey Up\nwait 1\nrow shop\nkey Up\nwait 1' "$W/apps/reminders/g4-reminders"
	home reminders-info
	ENDS=1 hands "Reminders: closed while a reminder's info is open" $'wait 2\nrow Reminders\nkey Tab\nwait 1\nact new-reminder\nwait 1\ntype milk\nwait 1\nact show-info\nwait 1\nkey Tab\nkey Control+w\nwait 5' "$W/apps/reminders/g4-reminders"
	grep -rqi milk "$HOME/.local/share/g4linux/reminders" && ok "...and the reminder is kept" || no "...and the reminder is kept"
fi

# A book closed (Control-W) while a panel is open in its window, which gives the keyboard back as it goes
if want books && build books; then
	home books; mkdir "$HOME/Books"
	python3 - "$HOME/Books/" <<'P'
import sys, zipfile
for n in "Kea", "Tui":
    z = zipfile.ZipFile(sys.argv[1] + n + ".epub", "w")
    z.writestr("mimetype", "application/epub+zip")
    z.writestr("META-INF/container.xml", '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles>'
               '<rootfile full-path="c.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
    z.writestr("c.opf", '<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="2.0" unique-identifier="i"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
               '<dc:title>%s</dc:title><dc:creator>Someone</dc:creator><dc:identifier id="i">%s</dc:identifier></metadata><manifest><item id="a" href="a.xhtml" '
               'media-type="application/xhtml+xml"/></manifest><spine><itemref idref="a"/></spine></package>' % (n, n))
    z.writestr("a.xhtml", '<html xmlns="http://www.w3.org/1999/xhtml"><head><title>One</title></head><body><h1>One</h1><p>Words.</p></body></html>')
    z.close()
P
	for p in "Table of Contents" Bookmarks Appearance; do
		hands "Books: one of two books closed with its $p open" $'wait 2\ntip '"$p"$'\nwait 1\nkey Control+w\nwait 2' "$W/apps/books/g4-books" "$HOME/Books/Kea.epub" "$HOME/Books/Tui.epub"
	done
	# (Quit, and what logging out sends: each book's place is kept)
	for q in "key Control+q" "run sh -c 'kill \$HANDS_PID'"; do
		rm -rf "$HOME/.local"
		ENDS=1 hands "Books: ended with two books and a panel open (${q%% *})" $'wait 2\ntip Bookmarks\nwait 1\n'"$q"$'\nwait 9' "$W/apps/books/g4-books" "$HOME/Books/Kea.epub" "$HOME/Books/Tui.epub"
		n=$(grep -c '^Chapter=' "$HOME/.local/share/g4linux/books/books.ini" 2>/dev/null)
		[ "$n" = 2 ] && ok "...and both places are kept" || no "...and both places are kept (${n:-none})"
	done
fi

# Up Next, a panel with rows and a button, and the keyboard sent elsewhere
if want music && build music; then
	home music; mkdir "$HOME/Music"
	python3 - "$HOME/Music" <<'P'
import sys, wave
for n in "one", "two", "three":
    w = wave.open(sys.argv[1] + "/" + n + ".wav", "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(8000); w.writeframes(b"\0\0" * 160000); w.close()
P
	hands "Music: Find while Up Next is open" $'wait 3\nrow Songs\nwait 1\nact play\nwait 1\ntip Up Next\nwait 1\nkey Tab\nkey Control+f\nwait 2' "$W/apps/music/g4-music"
fi

# Notes closed while Share's panel is open. (It stays running for a while after that.)
if want notes && build notes; then
	for k in "key Control+w" "close"; do
		home "notes-${k%% *}"
		ENDS=1 hands "Notes: closed while Share's panel is open ($k)" $'wait 3\nkey Control+n\nwait 2\ntype kea\nwait 1\ntip Share the note\nwait 1\nkey Tab\n'"$k"$'\nwait 3' "$W/apps/notes/g4-notes"
		grep -rqi kea "$HOME/.local/share" && ok "...and the note is kept" || no "...and the note is kept"
	done
fi

# Its window closed while the system's list of fonts is made again (seconds, on an old Mac)
if want fontbook && build fontbook; then
	home fontbook
	printf '#!/bin/sh\nsleep 3\n' > "$W/bin/fc-cache"; chmod +x "$W/bin/fc-cache"
	set -- $(fc-list -f '%{file}\n' | grep -E '\.ttf$' | sort -u | sed -n '1p;9p')
	cp "$1" "$HOME/one.ttf"; cp "$2" "$HOME/two.ttf"; echo >> "$HOME/one.ttf"; echo >> "$HOME/two.ttf"    # (not quite the installed ones, then)
	hands "Font Book: a font's window closed while it's being installed" $'wait 1\nbutton Install Font\nclose\nwait 6' "$W/apps/fontbook/g4-fontbook" "$HOME/one.ttf" "$HOME/two.ttf"
	[ -n "$(find "$HOME/.local/share/fonts" -name '*.ttf' 2>/dev/null)" ] && ok "...and the font is installed" || no "...and the font is installed"
fi

# One of two documents closed (Control-W) while a panel of its format bar is open
if want text && build text; then
	home text; printf '{\\rtf1\\ansi Kia ora\\par}' > "$HOME/one.rtf"; cp "$HOME/one.rtf" "$HOME/two.rtf"
	hands "Text: one of two documents closed with a panel open" $'wait 2\ntip Line spacing\nwait 1\nkey Tab\nkey Control+w\nwait 2' "$W/apps/text/g4-text" "$HOME/one.rtf" "$HOME/two.rtf"
fi

# The Tags panel, and the keyboard sent elsewhere (GIO_USE_VFS: gvfsd isn't on this bus)
if want files && build files; then
	home files; mkdir "$HOME/Some"; echo kea > "$HOME/Some/kea.txt"
	GIO_USE_VFS=local hands "Files: Find while the Tags panel is open" $'wait 3\nkey Control+a\nwait 1\ntip Tags\nwait 1\nkey Tab\nkey Control+f\nwait 2' "$W/apps/files/g4-files" "$HOME/Some"
	for k in "key Control+w" "close"; do      # (close: as its red button does)
		GIO_USE_VFS=local ENDS=1 hands "Files: a window closed while its Tags panel is open ($k)" $'wait 3\nkey Control+a\nwait 1\ntip Tags\nwait 1\nkey Tab\n'"$k"$'\nwait 3' "$W/apps/files/g4-files" "$HOME/Some"
	done
fi

# Settings: a printer's window closed before the helper has answered (or while the password is asked for)
if want printers; then
	inc=${CUPS_INC:-/usr/include} pk="gtk+-3.0 gmodule-export-2.0 x11 xrandr xi xkbfile" A=$SRC/apps/settings
	if [ ! -e "$inc/cups/cups.h" ]; then echo "NOT TESTED: printers (no CUPS headers in $inc)"; else
		home printers; mkdir "$W/inc"; cp -R "$inc/cups" "$W/inc/"
		printf '#!/bin/sh\nsleep 3\n' > "$W/bin/pkexec"; chmod +x "$W/bin/pkexec"
		if gcc -std=gnu11 -O1 -g -fsanitize=address -fno-omit-frame-pointer -I"$A" -I"$W/inc" $(pkg-config --cflags $pk) -o "$W/printer-queue" \
			"$SRC/scripts/tests/printer-queue.c" "$A/util.c" "$A/ui.c" $(pkg-config --libs $pk) -l:libcups.so.2 -lm > "$W/printers.build" 2>&1; then
			CUPS_SERVER=$W/no-server hands "Printers: a printer's window closed while it's being paused" $'wait 1\nbutton Pause\nclose\nwait 6' "$W/printer-queue"
		else tail -5 "$W/printers.build"; no "the printer's window builds"; fi
	fi
fi

echo "still-in-use: $pass passed, $fail failed"
[ "$fail" = 0 ]
