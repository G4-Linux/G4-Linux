#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A file of cards comes in whatever it's written in: UTF-8, UTF-16 (as some older programs write a name with an accent) and
# Windows-1252; with --import, and in the window, which asks first. A home and a screen of its own, no server. In the VM:
#   make -C apps/contacts && scripts/tests/contacts-import.sh apps/contacts/g4-contacts
set -u
G=$(realpath "$1")
W=$(mktemp -d /var/tmp/contacts-import.XXXXXX) || exit 1
mkdir $W/run; chmod 700 $W/run
export XDG_RUNTIME_DIR=$W/run LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 G4_CONTACTS_NO_UNIQUE=1 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY
S=
trap '[ -z "$S" ] || kill $S 2>/dev/null; wait 2>/dev/null; [ "${all_passed:-}" ] && rm -rf "${W:?}" || echo "left in $W"' EXIT
pass=0 fail=0
ok() { if eval "$2"; then pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
there() { cat $HOME/.local/share/g4linux/contacts/*/*.vcf 2>/dev/null | tr -d '\r' | grep -c "^FN:Zoë Müller$\|^FN:Bob Smith$"; }

printf 'BEGIN:VCARD\r\nVERSION:3.0\r\nN:Müller;Zoë;;;\r\nFN:Zoë Müller\r\nTEL;type=CELL:021 555 0100\r\nEND:VCARD\r\nBEGIN:VCARD\r\nVERSION:3.0\r\nN:Smith;Bob;;;\r\nFN:Bob Smith\r\nEND:VCARD\r\n' > $W/utf8.vcf
as() { printf "$2"; iconv -f UTF-8 -t $1 $W/utf8.vcf; }
as UTF-8 '\xef\xbb\xbf' > $W/utf8-marked.vcf
as UTF-16BE '\xfe\xff' > $W/utf16be.vcf
as UTF-16LE '\xff\xfe' > $W/utf16le.vcf
as UTF-16BE '' > $W/utf16be-unmarked.vcf
as UTF-16LE '' > $W/utf16le-unmarked.vcf
as WINDOWS-1252 '' > $W/windows.vcf
for f in utf8 utf8-marked utf16be utf16le utf16be-unmarked utf16le-unmarked windows; do
	export HOME=$W/home-$f; mkdir $HOME
	timeout 20 "$G" --import $W/$f.vcf > $W/log-$f 2>&1
	ok "$f: both cards are in, with their names" '[ "$(there)" = 2 ]'
done
# (cut in the middle of a letter, or with nothing in it: no cards, and no harm)
head -c 101 $W/utf16be.vcf > $W/cut.vcf; printf '\xfe\xff' > $W/mark.vcf; : > $W/empty.vcf; printf '\0' > $W/nul.vcf
for f in cut mark empty nul; do
	export HOME=$W/home-$f; mkdir $HOME
	timeout 20 "$G" --import $W/$f.vcf > $W/log-$f 2>&1; r=$?
	ok "$f: it says there are no cards" '[ $r = 1 ] && grep -q "no cards" $W/log-$f'
done

export HOME=$W/home-window; mkdir $HOME
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & S="$S $!"
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display)
"$G" $W/utf16be.vcf > $W/log 2>&1 & S="$S $!" p=$!
for _ in $(seq 100); do [ "$(xdotool search --all --onlyvisible --pid $p --name '.*' 2>/dev/null | wc -l)" -gt 1 ] && break; sleep .1; done
sleep 1.5
xdotool windowfocus $(xdotool search --all --onlyvisible --pid $p --name '.*' | tail -1); sleep .3; xdotool key Return
for _ in $(seq 50); do [ "$(there)" = 2 ] && break; sleep .1; done
ok "in the window too" '[ "$(there)" = 2 ]'
echo "cards from a file: $pass passed, $fail failed"
[ $fail = 0 ] && all_passed=1
