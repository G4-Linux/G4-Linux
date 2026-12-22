#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The translations' own tests: g4tr.py's, g4tr.h's (compiled with the sanitizers, against real German and New Zealand
# locales made here), and every .po checked and compiled. Needs cc, GLib and localedef; writes to a new folder of its own.
#   languages/tests/run.sh [FOLDER]
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d "${1:-/var/tmp}/g4tr.XXXXXX") || exit 1
fail=0
python3 "$here/tests/tool-test.py" || fail=1
. "$here/tests/regions.sh"; regions "$T" en_NZ de_DE || exit
cat > "$T/de.po" <<'PO'
msgid ""
msgstr "Content-Type: text/plain; charset=UTF-8\nPlural-Forms: nplurals=2; plural=(n != 1);\n"

msgid "Open"
msgstr "Öffnen"

msgctxt "adjective"
msgid "Open"
msgstr "Offen"

#, c-format
msgid "%d disk"
msgid_plural "%d disks"
msgstr[0] "%d Festplatte"
msgstr[1] "%d Festplatten"
PO
python3 "$here/g4tr.py" compile "$T/de.po" "$T/loc/de/LC_MESSAGES/g4linux.mo" > /dev/null || fail=1
if cc -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined $(pkg-config --cflags glib-2.0) -o "$T/t" "$here/tests/g4tr-test.c" $(pkg-config --libs glib-2.0) -lm; then
	# (the C library keeps a little of each language it has seen: its own, not ours)
	echo leak:__argz_add_sep > "$T/lsan"
	env -u LC_ALL -u LC_NUMERIC LSAN_OPTIONS="suppressions=$T/lsan:print_suppressions=0" LOCPATH="$T" G4_LOCALEDIR="$T/loc" "$T/t" || fail=1
else
	fail=1
fi
# a German session: we write 1.5 for programs, and those we start write 1,5 for the person (needs GTK, but no screen)
if cc -std=gnu11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -o "$T/k" "$here/tests/child-test.c" $(pkg-config --cflags --libs gtk+-3.0); then
	for a in first late; do
		env -u LC_ALL -u LC_NUMERIC -u LC_TIME -u DISPLAY -u WAYLAND_DISPLAY ASAN_OPTIONS=detect_leaks=0 LOCPATH="$T" LANG=de_DE.UTF-8 "$T/k" $a || fail=1
	done
else
	fail=1
fi
python3 "$here/tests/read-back-test.py" || fail=1
for p in "$here"/po/*.po; do
	[ -f "$p" ] || continue
	python3 "$here/g4tr.py" check "$p" || fail=1
	python3 "$here/g4tr.py" compile "$p" "$T/mo/$(basename "$p" .po).mo" > /dev/null || fail=1
done
exit $fail
