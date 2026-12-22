#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Books' places and bookmarks, and Font Book's collections, outlast a damaged line in their file and a read of it that
# fails: what can still be read is there, the damaged file is kept, and one that can't be read isn't written over. Nor are
# the words that somebody taught the spelling. The accounts of Mail, and those of Calendar and Contacts, the same way; and a
# new one in Mail doesn't take the place of one that's lost, whose mail is still here.
#   scripts/tests/kept-lists.sh        in the forge VM (gcc, GTK 3, fontconfig, sqlite, curl, python3); not as root; no screen
set -u
here=$(cd "$(dirname "$0")" && pwd); S=$(cd "$here/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/kept-lists.XXXXXX"); pass=0 fail=0
trap 'rm -rf "${W:?}"' EXIT
is() { if [ "$2" = "$3" ]; then pass=$((pass + 1)); echo "ok    $1"; else fail=$((fail + 1)); echo "FAIL  $1: '$2', not '$3'"; fi; }
[ "$(id -u)" != 0 ] || { echo "not as root: a file that can't be read is part of it"; exit 1; }
export HOME=$W/home XDG_DATA_HOME=$W/home/share XDG_CONFIG_HOME=$W/home/config XDG_CACHE_HOME=$W/home/cache LC_ALL=C.UTF-8; mkdir -p "$HOME"
build() { gcc -std=gnu11 -g -O1 -Wall -Wextra ${CFLAGS_EXTRA:-} -o "$W/$1" "${@:3}" "$here/kept-lists.c" $(pkg-config --cflags --libs $2) -lm || exit 1; }
build books "gtk+-3.0 libarchive libxml-2.0 x11" -I"$S/apps/books" "$S/apps/books/state.c"
build fonts "gtk+-3.0 pangoft2 fontconfig freetype2" -DFONTS -I"$S/apps/fontbook" "$S/apps/fontbook/fonts.c"
run() { "$W/$1" "$2" 2>> "$W/log"; }
hurt() { python3 - "$@" <<'PY'
import sys
path, what, with_ = sys.argv[1], sys.argv[2].encode(), sys.argv[3].encode().decode("unicode_escape").encode("latin-1")
b = open(path, "rb").read()
assert b.count(what) == 1, (what, b)
open(path, "wb").write(b.replace(what, with_))
PY
}
check() {       # check PROGRAM FILE ALL NAME-OF-THE-SECOND ITS-HEADER LINE LINE-LOST NAME-LOST
	local p=$1 f=$2 all=$3
	run "$p" make; cp "$f" "$W/good"; is "$p: three are kept" "$(run "$p" show)" "$all"
	hurt "$f" "$5"$'\n' "${5%=*}"'\n'; cp "$f" "$W/hurt"; run "$p" change
	is "...a line of the second damaged: the rest is there after a change" "$(run "$p" show)" "$6"
	is "...and the damaged file is kept" "$(cmp -s "$(ls "$f"-damaged-* 2>/dev/null | head -1)" "$W/hurt" && echo same)" same
	rm -f "$f"-damaged-*; cp "$W/good" "$f"; hurt "$f" "$4" '\0\0\0\0'; run "$p" change
	is "...the second's name gone: the others are as they were" "$(run "$p" show)" "$7"
	rm -f "$f"-damaged-*; cp "$W/good" "$f"; chmod 000 "$f"; run "$p" change; chmod 600 "$f"
	is "...and one that can't be read just now isn't written over" "$(cmp -s "$f" "$W/good" && echo same)" same
}
check books "$XDG_DATA_HOME/g4linux/books/books.ini" "id:one chapter 1, 1 marks; id:two chapter 2, 2 marks; id:three chapter 3, 3 marks; " \
	"[book id:two]" "Bookmarks=1:0:5;2:10:5;" \
	"id:one chapter 1, 1 marks; id:two chapter 2, 0 marks; id:three chapter 3, 3 marks; " \
	"id:one chapter 1, 1 marks; id:two chapter 0, 0 marks; id:three chapter 3, 3 marks; "
check fonts "$XDG_CONFIG_HOME/g4linux/font-collections" "Posters 2, Letters 2, Screens 2, " \
	"[2]" "Families=DejaVu Serif;Letters;" \
	"Posters 2, Letters 0, Screens 2, New Collection 0, " "Posters 2, Screens 2, New Collection 0, "
build accounts gio-2.0 -DACCOUNTS -I"$S/apps/dav" "$S/apps/dav/accounts.c"
check accounts "$XDG_CONFIG_HOME/g4linux/accounts.ini" "one one@example.invalid, two two@example.invalid, three three@example.invalid, " \
	"[Account fastmail-two]" "name=two" \
	"one one@example.invalid, Fastmail two@example.invalid, three three@example.invalid, four four@example.invalid, " \
	"one one@example.invalid, three three@example.invalid, four four@example.invalid, "
mkdir -p "$W/src"; cp -R "$S/apps/mail" "$S/apps/keychain" "$W/src/"; rm -f "$W"/src/*/*.o
make -s -C "$W/src/mail" WEBKIT=0 CFLAGS="-g -O1 ${CFLAGS_EXTRA:-}" LDFLAGS="${CFLAGS_EXTRA:-}" mail-test || exit 1
printf '#!/bin/sh\nexec "%s" accounts "$1"\n' "$W/src/mail/mail-test" > "$W/mail"; chmod +x "$W/mail"
m() { echo "$1 $2@g4test.nz \"Kia ora, $2\""; }
check mail "$XDG_CONFIG_HOME/g4linux/mail/accounts.conf" "$(m a1 one), $(m a2 two), $(m a3 three), " "[Account a2]" "Description=two" \
	"$(m a1 one), $(m a2 two), $(m a3 three), $(m a4 four), " "$(m a1 one), $(m a3 three), $(m a5 four), "
mkdir -p "$W/dict"; printf '2\nthe\nfriend\n' > "$W/dict/en_GB.dic"; echo 'SET UTF-8' > "$W/dict/en_GB.aff"; : > "$W/dict/nz.txt"
gcc -std=gnu11 -O1 -w -o "$W/mkwords" "$S/apps/words/mkwords.c" $(pkg-config --cflags --libs glib-2.0) && "$W/mkwords" "$W/dict/words" "$W/dict/nz.txt" "$W/dict/en_GB" > /dev/null
export G4_WORDS=$W/dict/words G4_SPELL_LANG=en_GB.UTF-8; f=$XDG_CONFIG_HOME/g4linux/words
build words gtk+-3.0 -DWORDS -I"$S/apps/words"
run words make; is "words that were taught are known" "$(run words show)" "yes yes yes"; cp "$f" "$W/good"
chmod 000 "$f"; run words change; chmod 600 "$f"; is "...and one more doesn't cost them, when they can't be read just now" "$(cmp -s "$f" "$W/good" && echo same)" same
run words change; is "...and it's added when they can be" "$(run words show) $(tail -1 "$f")" "yes yes yes another"
if grep -aE 'runtime error|AddressSanitizer|CRITICAL' "$W/log" | head -5 | grep .; then fail=$((fail + 1)); fi
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]
