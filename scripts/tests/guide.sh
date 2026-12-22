#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The guide (apps/guide), step by step on a screen of its own in the forge VM (x86-64), built with the
# address and undefined-behaviour sanitizers: its reader and search (make check, the pages' links too), then
# its window. Its own home; nothing of the VM's user's is used. Only what it started is stopped, by PID.
#   bin/forge run scripts/tests/guide.sh
set -u
SRC=$(cd "$(dirname "$0")/../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/var/tmp}/guide-test.XXXXXX")
XV= P= pass=0 fail=0
cleanup() {
	[ -n "$P" ] && kill "$P" 2>/dev/null
	[ -n "$XV" ] && kill "$XV" 2>/dev/null
	[ -n "${KEEP:-}" ] && echo "kept: $W" || rm -rf "${W:?}"
}
trap cleanup EXIT
ok() { pass=$((pass + 1)); echo "pass  $1"; }
no() { fail=$((fail + 1)); echo "FAIL  $1"; }

mkdir -p "$W/src" && cp -R "$SRC/apps/guide/." "$W/src/"
(cd "$W/src" && rm -f ./*.o && nice make -s check) && ok "the reader, the search and the pages" || no "make check"
(cd "$W/src" && nice make -s -j3 CFLAGS="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined" 2>&1) | grep -E 'warning|error' && { echo "FAIL build"; exit 1; }

exec 8> "$W/display"
setsid Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > "$W/xvfb.log" 2>&1 < /dev/null & XV=$!
for k in $(seq 1 100); do [ -s "$W/display" ] && break; sleep .1; done
[ -s "$W/display" ] || { echo "no screen"; exit 1; }
export DISPLAY=:$(cat "$W/display")
mkdir -p "$W/home" "$W/run" "$W/share/themes"; chmod 700 "$W/run"
cp -R "$SRC/branding/desktop/theme" "$W/share/themes/G4"
export HOME=$W/home XDG_CONFIG_HOME=$W/config XDG_DATA_HOME=$W/data XDG_CACHE_HOME=$W/cache XDG_RUNTIME_DIR=$W/run GDK_BACKEND=x11 GTK_THEME=G4
export XDG_DATA_DIRS=$W/share:/usr/local/share:/usr/share LANG=C.UTF-8 LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
export G4_GUIDE_NO_UNIQUE=1 ASAN_OPTIONS=detect_leaks=0:exitcode=77 G4_GUIDE_DIR=$W/pages PATH=$W/bin:$PATH
unset DBUS_SESSION_BUS_ADDRESS
# Pages of its own, so that the guide's words can change; g4-settings says how it was asked.
mkdir -p "$W/pages/de" "$W/bin"
printf '#!/bin/sh\necho "$*" > "%s/settings"\n' "$W" > "$W/bin/g4-settings"; chmod 755 "$W/bin/g4-settings"
cat > "$W/pages/topics" <<'T'
[one]
Title=First
Title[de]=Erste
Section=A
Words=begin
[two]
Title=Second
Section=A
Words=tables
Apps=g4-files;g4-text#deep
[gone]
Title=Gone
Section=B
Words=none
T
{ echo '# First'; echo; echo 'Go to [the second](two), [its end](two#deep) or [Wi-Fi](settings:wifi).'; echo; echo 'Press {Command-Shift-G}.'
  for i in $(seq 1 60); do echo; echo "Line $i of the first page."; done; } > "$W/pages/one.md"
{ echo '# Second'; echo; echo '| To do this | Press |'; echo '|---|---|'
  for i in $(seq 1 40); do echo "| Thing $i with rather a long name to it, so it may not fit | {Command-$i} |"; done
  echo; echo '## Deep {#deep}'; echo; echo "The caf\xc3\xa9's quokka."; for i in $(seq 1 40); do echo; echo "After $i."; done; } | sed 's/\\xc3\\xa9/é/' > "$W/pages/two.md"
printf '# Erste\n\nDeutsch.\n' > "$W/pages/de/one.md"

# app STEPS [ARGS]: run them, then "dump" is in $W/out
app() {
	local steps=$1 k=0 how=0; shift
	: > "$W/log"; rm -f "$W/out" "$W/settings"
	G4_GUIDE_TEST="$steps|dump=$W/out" G4_GUIDE_TEST_MS=${MS:-250} setsid "$W/src/g4-guide" "$@" > "$W/log" 2>&1 < /dev/null & P=$!
	while kill -0 $P 2>/dev/null && ! grep -q 'test: finished' "$W/log" && [ $k -lt 300 ]; do sleep .2; k=$((k + 1)); done
	[ $k -ge 300 ] && no "it took too long"
	kill -0 $P 2>/dev/null || { wait $P; how=$?; no "it ended by itself ($how)"; }
	kill $P 2>/dev/null; wait $P 2>/dev/null; P=
	if grep -E 'runtime error|AddressSanitizer|CRITICAL|WARNING \*\*|Gtk-WARNING' "$W/log"; then no "it said the above"; sed -n '/AddressSanitizer/,+12p' "$W/log" | head -14; fi
}
has() { grep -qE -- "$2" "$W/out" 2>/dev/null && ok "$1" || { no "$1 (no $2)"; grep -vE '^(Line|After|Thing)' "$W/out" 2>/dev/null | head -14; }; }
hasnt() { grep -qE -- "$2" "$W/out" 2>/dev/null && no "$1" || ok "$1"; }

app ""; has "opens at the first page" '^page one$'; has "the keys are words too" 'Command.+Shift.+G'
app "" two; has "a page by name" '^page two$'
app "" two#deep; has "...at a heading" '^top Deep'
app "" nonsense; has "a page that isn't there: the first" '^page one$'
app "" ../../etc/passwd; has "...nor a file elsewhere" '^page one$'
app "" --for g4-files; has "a program's page" '^page two$'
app "" --for g4-text; has "...at its heading" '^top Deep'
app "" --for unknown; has "a program with no page: the first" '^page one$'
app "" gone; has "a page whose file is missing says so" 't on this Mac'
app "" --search quokka; has "asked to search, the page found opens" '^page two$'
app "search=quokka"; has "finds as you type" '^found .*Second'; has "...with the words round it" 'found .*quokka'
app "search=CAFE quokka"; has "...in any case, accents or not" '^found .*Second'
app "search=quokka zebra"; has "every word must be there" '^list none$'
app "search=quokka|key=Down|wait"; has "Down opens what's found" '^page two$'; has "...where it was found" '^top .*(Deep|quokka)'
app "search=quokka|search="; has "nothing looked for: the topics again" '^list topics$'
app "follow=two|do=back"; has "back" '^page one$'; has "...one of two" '^at 1 of 2$'
app "follow=two|do=back|do=forward"; has "forward" '^page two$'
app "follow=two#deep|wait|follow=one|wait|do=back|wait"; has "back to the place, not only the page" '^top Deep'
app "follow=two|do=back|follow=two|do=back|do=back"; has "back at the beginning stays there" '^at 1 of 2$'
app "page|key=Tab|key=Return"; has "Tab to a link, Return follows it" '^page two$'
app "page|key=Tab|key=Tab|key=Return"; has "...the second one" '^top Deep'
app "page|key=Tab|key=Tab|key=Tab|key=Return|wait"; [ "$(cat "$W/settings" 2>/dev/null)" = wifi ] && ok "a link to System Settings" || no "a link to System Settings"
app "page|key=Down|key=Down"; has "Down moves the caret" '^caret (Go to|Press)'
app "follow=https:x|follow=javascript:1|follow=/etc/passwd|follow=settings:a;b"; has "other links do nothing" '^at 1 of 1$'
app "do=bigger|do=bigger|do=smaller"; has "bigger and smaller words" '^size 12$'
app ""; has "...kept for next time" '^size 12$'
app "do=normal|key=<Primary>plus|key=<Super>plus"; has "Command and Control both" '^size 13$'
app "size=560x500|wait|follow=two|size=900x600|wait|do=bigger|size=520x400|wait"; has "a table in any width" 'Thing 40'
rm -rf "$W/config"
LANGUAGE=de LC_ALL= LANG=de_DE.UTF-8 app ""
has "a translated page" 'Deutsch'
echo '['  > "$W/pages/topics"; MS=100 app "wait"; grep -q 'g4-guide: ' "$W/log" && ok "a spoilt list of pages: said, no crash" || no "a spoilt list of pages"

echo "guide: $pass passed, $fail failed"
[ $fail = 0 ]
