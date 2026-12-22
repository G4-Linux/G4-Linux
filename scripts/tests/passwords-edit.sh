#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Passwords, by keyboard: a password and a note written, one changed and renamed, one that's there already
# not written over unasked, a full disk said so, and what's copied out of a field that shows a secret
# taken off the clipboard. Its login password is checked by a stand-in; that
# the real checker and helper are where the app looks for them is checked against their own Makefiles.
#   scripts/tests/passwords-edit.sh     (in the VM; its files go in a new folder in ~/work, its screen is :247)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"
T=$(mktemp -d "$HOME/work/passwords-edit.XXXXXX") || exit 1
D=${TEST_DISPLAY:-:247}; [ -e "/tmp/.X${D#:}-lock" ] && { echo "display $D is taken"; exit 1; }
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
pids=(); trap 'for p in "${pids[@]}"; do kill "$p" 2> /dev/null; done' EXIT
cp -a "$S/apps" "$T/apps"; mkdir -p "$T"/{home,run}; chmod 700 "$T/run"
printf '#!/bin/bash\nread -r x || true\n[ "$x" = right ] && echo ok || { echo fail; exit 1; }\n' > "$T/auth"; chmod +x "$T/auth"
make -s -C "$T/apps/keychain" > "$T/build.log" 2>&1 && make -s -C "$T/apps/passwords" >> "$T/build.log" 2>&1 || { cat "$T/build.log"; exit 1; }

# 1. As installed: what it was built to run is what the others' Makefiles put on the disc.
strings "$T/apps/passwords/g4-passwords" | grep '^/usr/libexec/' | sort -u > "$T/wants"
{ make -n -C "$S/apps/lock" install PREFIX=/usr DESTDIR=; make -n -C "$S/apps/settings" install PREFIX=/usr DESTDIR=; } 2> /dev/null |
	awk '$1 == "install" && /-m 755/ { d = $NF; for (i = 4; i < NF; i++) { n = $i; sub(".*/", "", n); if (d ~ "/$") print d n; else print d } }' | sort -u > "$T/puts"
ok "it looks for two helpers, and both are installed where it looks" '[ $(wc -l < $T/wants) = 2 ] && [ -z "$(comm -23 $T/wants $T/puts)" ]'

make -s -C "$T/apps/passwords" clean > /dev/null 2>&1
make -s -C "$T/apps/passwords" CFLAGS="-O1 -g -fsanitize=address,undefined -DCLIPBOARD_SECONDS=8 -DLOCK_AUTH='\"$T/auth\"'" LDFLAGS="-fsanitize=address,undefined" >> "$T/build.log" 2>&1 || { cat "$T/build.log"; exit 1; }
export HOME="$T/home" XDG_RUNTIME_DIR="$T/run" XDG_DATA_HOME="$T/home/.local/share" XDG_CONFIG_HOME="$T/home/.config" DISPLAY=$D NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 GTK_THEME=Adwaita ASAN_OPTIONS=detect_leaks=0
unset DBUS_SESSION_BUS_ADDRESS
Xvfb "$D" -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & pids+=($!); sleep 2; xset r off 2> /dev/null    # (a busy machine would repeat keys)
printf right > "$T/pw"; (trap '' XFSZ; exec "$T/apps/keychain/g4-keychaind" --login < "$T/pw" > "$T/keychaind.log" 2>&1) & KD=$!; pids+=($KD); sleep 2
K="$T/apps/keychain/g4-keychain"
printf mailpw | "$K" set mail 3 "" "Mail account"
"$T/apps/passwords/g4-passwords" > "$T/app.log" 2>&1 & APP=$!; pids+=($APP)
# (no window manager: each window is given the keyboard by name)
to() { local i w; for i in $(seq 80); do w=$(xdotool search --onlyvisible --name "^$1\$" 2> /dev/null | tail -1); [ -n "$w" ] && { sleep .4; xdotool windowfocus "$w"; sleep .4; return 0; }; sleep .25; done; echo "      (no window called $1)"; return 1; }
gone() { local i; for i in $(seq 40); do [ -z "$(xdotool search --onlyvisible --name "^$1\$" 2> /dev/null)" ] && return 0; sleep .25; done; return 1; }
key() { local k; for k in "$@"; do xdotool key --clearmodifiers "$k"; sleep .3; done; }
typ() { xdotool type --delay 20 "$1"; sleep .3; }
to Passwords; key ctrl+n; to "New Password"; typ "https://kiri:hunter2@Example.com/login"; key Tab; typ "kiri@example.org"; key Tab; typ "one two"; key Return; gone "New Password"
ok "a website's password, kept by its address" '[ "$($K get web https://example.com kiri@example.org)" = "one two" ]'
to Passwords; key ctrl+n; to "New Password"; typ "example.com"; key Tab; typ "kiri@example.org"; key Tab; typ "second"; key Return; sleep 1
ok "...and a password in the address typed is kept nowhere in the clear" '! grep -rqa hunter2 $T/home/.local'
ok "the same one again: not written over unasked" '[ "$($K get web https://example.com kiri@example.org)" = "one two" ]'
xdotool windowfocus "$(xdotool search --onlyvisible --class g4-passwords | tail -1)"; key Escape; to "New Password"; key Escape; gone "New Password"
to Passwords; key ctrl+n; to "New Password"; typ "Garage door"; key Tab Tab Tab space; key alt+w; xdotool key Return; sleep .5
[ -n "$(xdotool search --onlyvisible --name '^New Password$')" ] && { key shift+Tab Return; }
gone "New Password"
ok "one that's no website, its password suggested: three sixes" '$K get password "Garage door" "" | grep -Eq "^[A-Za-z2-9]{6}-[A-Za-z2-9]{6}-[A-Za-z2-9]{6}$"'
to Passwords; key ctrl+shift+n; to "New Secure Note"; typ "Alarm"; key Tab; typ "Code 4411"; key Return; typ "Ring Aroha first"; key Tab Tab Return; gone "New Secure Note"
ok "a note of two lines" '[ "$($K get note Alarm "")" = "Code 4411
Ring Aroha first" ]'
to Passwords; key ctrl+e; sleep 1; to "Passwords" ; w=$(xdotool search --onlyvisible --class g4-passwords | tail -1); xdotool windowfocus "$w"; typ right; key Return
to "Secure Note"; key shift+Tab ctrl+a; typ "House alarm"; key Tab ctrl+End; typ "!"; key Tab Tab Return; gone "Secure Note"
ok "renamed and changed: the new one's kept, the old one's gone" '$K get note "House alarm" "" | grep -q "first!" && ! $K get note Alarm "" > /dev/null 2>&1'
clip() { timeout 5 xclip -selection clipboard -o 2> /dev/null; }
is() { local i; for i in $(seq 12); do [ "$(clip)" = "$1" ] && return 0; sleep .25; done; return 1; }
goes() { local i; for i in $(seq 80); do [ -z "$(clip)" ] && return 0; sleep .5; done; return 1; }
to Passwords; key ctrl+n; to "New Password"; typ "Clip test"; key Tab Tab; typ sekret; printf before | xclip -selection clipboard > /dev/null 2>&1; key ctrl+a ctrl+c
ok "a password shown as dots isn't copied" 'is before'
key Tab Tab space shift+Tab shift+Tab ctrl+a ctrl+c
ok "one that's shown is, by Control-C in its field" 'is sekret'; ok "...and it's taken off the clipboard" 'goes'
key ctrl+a ctrl+x; ok "...the same when it's cut" 'is sekret && goes'
typ sekret2; key Return; gone "New Password"
to Passwords; xdotool mousemove 575 135 click 1; sleep 1; w=$(xdotool search --onlyvisible --class g4-passwords | tail -1); xdotool windowfocus "$w"; typ right; key Return; sleep 1; to Passwords; xdotool mousemove 440 135 click 1; key ctrl+a ctrl+c
ok "Show Password, then copied out of its field" 'is sekret2'; ok "...taken off the clipboard too" 'goes'
to Passwords; key ctrl+shift+n; to "New Secure Note"; typ "Clip note"; key Tab; typ "Under the pot"; key ctrl+a ctrl+c
ok "a secure note's text" 'is "Under the pot"'; ok "...the same" 'goes'
key Escape; gone "New Secure Note"
for i in $(seq 700); do printf x | "$K" set web "https://a-rather-long-name-number-$i.example.org" "someone.or.other@example.org" "a-rather-long-name-number-$i.example.org"; done
ok "seven hundred more: every one is in the list, once" '[ "$($K list | grep -c a-rather-long)" = 700 ] && [ "$($K list | cut -f1 | sort -u | wc -l)" = "$($K list | wc -l)" ] && [ "$($K list | wc -l)" -ge 704 ]'
prlimit --pid "$KD" --fsize=0
to Passwords; key ctrl+n; to "New Password"; typ "full.example"; key Tab Tab; typ "x"; key Return; sleep 1.5
ok "nothing can be written: its sheet stays, with what was typed" 'kill -0 $KD && [ "$($K status)" = unlocked ] && [ -n "$(xdotool search --onlyvisible --name "^New Password$")" ] && ! $K get web https://full.example "" > /dev/null 2>&1'
ok "still running, and nothing for the sanitizers to say" 'kill -0 $APP && ! grep -qE "ERROR|runtime error|CRITICAL" $T/app.log'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($T)"
exit $((f > 0))
