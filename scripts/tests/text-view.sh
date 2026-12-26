#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GTK's text view with our patches 0015 and 0016: the paragraphs in sight stay laid out, and only the lines that changed are drawn. A letter
# lays its paragraph out once; what's drawn piece by piece is what's there when all of it is drawn; and it's what a GTK without them shows.
#   NOW=FOLDER BEFORE=FOLDER scripts/tests/text-view.sh      in the forge VM (gcc, GTK 3, Xvfb); needs no root. The two folders have the
#                          libraries of GTK with the two patches and without. NOW= is the installed GTK, without BEFORE nothing is compared
#   SOURCE=plain           the same in the Text Editor's view (GtkSourceView 4) with line numbers; SOURCE=c: and with the colours of C
#   SEEDS="1 2 3" STEPS=300 BLINKS="1 2"       by chance, with these seeds, that many things somebody might do; BLINKS: with a blinking cursor
{ # (read whole before it runs)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d "${TMPDIR:-/var/tmp}/text-view.XXXXXX") || exit 1; X=
trap '[ -z "$X" ] || kill "$X" 2>/dev/null; [ -n "${KEEP:-}" ] && echo "kept: $T" || rm -rf "${T:?}"' EXIT
pass=0 fail=0; ok() { pass=$((pass + 1)); echo "ok    $1"; }; no() { fail=$((fail + 1)); echo "FAIL  $1"; }
gcc -std=gnu11 -O1 -Wall -Wextra -Wno-deprecated-declarations -o "$T/text-view" "$S/scripts/tests/text-view.c" $(pkg-config --cflags --libs gtk+-3.0 x11) -ldl || exit 1
mkdir -p "$T/share/themes" "$T/home" "$T/out"; cp -r "$S/branding/desktop/theme" "$T/share/themes/G4"
exec 8> "$T/display"; Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 < /dev/null & X=$!
for i in $(seq 100); do [ -s "$T/display" ] && break; sleep .1; done; D=:$(cat "$T/display")
view() { # now|before, then what the program is to do
	local l=${NOW:-}; [ "$1" = now ] || l=$BEFORE; shift
	env -i PATH="$PATH" LC_ALL=C.UTF-8 HOME="$T/home" XDG_DATA_DIRS="$T/share:/usr/share" DISPLAY="$D" NO_AT_BRIDGE=1 GTK_THEME=G4 GSETTINGS_BACKEND=memory \
		GTK_IM_MODULE=gtk-im-context-simple ${l:+LD_LIBRARY_PATH="$l"} ${PICTURES:+PICTURES="$PICTURES"} ${AT:+AT="$AT"} ${SOURCE:+SOURCE="$SOURCE"} timeout "${LONGEST:-1800}" "$T/text-view" "$@" 2> "$T/errors"
}
[ -z "${BEFORE:-}" ] || view before letters 80 end > /dev/null || { echo "FAIL  it doesn't run with BEFORE"; exit 1; }

for l in 80 400 1500; do for w in end middle; do
	view now letters $l $w > "$T/n"; n=$(sed -n 's/^letters: \([0-9.]*\) .*/\1/p' "$T/n"); was=
	[ -z "${BEFORE:-}" ] || was=" (before: $(view before letters $l $w | sed -n 's/^letters: //p'))"
	if grep -q "^end: 0 stale" "$T/n" && awk "BEGIN { exit !(${n:-99} <= 1.1) }"; then ok "a letter at the $w of $l characters: $(sed -n 's/^letters: //p' "$T/n")$was"
	else no "a letter at the $w of $l characters: $(tr '\n' ' ' < "$T/n")$was"; fi
done; done
view now composing > "$T/n"
if grep -q "^end: 0 stale" "$T/n" && ! [ -s "$T/errors" ]; then ok "the cursor goes to another paragraph while the input method composes, and it's where it belongs"
else no "the cursor in another paragraph while the input method composes: $(head -1 "$T/n"); $(grep -v '^$' "$T/errors" | head -2 | tr '\n' ' ')"; fi
view now numbers > "$T/n"
if grep -q "^end: 0 stale" "$T/n"; then ok "the cursor goes from the third line of a paragraph to the third of another, off and on: nothing old is left, beside the text neither"
else no "the cursor from the third line of a paragraph to the third of another: $(grep -m1 "^STALE" "$T/n")"; fi

stale() { sed -n 's/^STALE \([0-9]*\) .*/\1/p' "$1" | sort -un; }
if [ -n "${BEFORE:-}" ]; then
	for s in ${SEEDS-1 2 3}; do
		for v in now before; do view $v chance "$s" "${STEPS:-300}" > "$T/out/$v-$s"; done; n=$T/out/now-$s b=$T/out/before-$s
		if ! grep -q "^end" "$n" || ! grep -q "^end" "$b"; then no "seed $s: it ended early: $(tail -1 "$n" | cut -c1-150)"; continue; fi
		d=$(diff <(grep '^[0-9]' "$b") <(grep '^[0-9]' "$n") | grep '^>' | head -1 | cut -c3-160)
		if [ -n "${SOURCE:-}" ] && [ "$SOURCE" != plain ]; then ok "seed $s: ${STEPS:-300} steps (their pictures aren't compared: the colours come when there's time)"
		elif [ -z "$d" ]; then ok "seed $s: $(sed -n 's/^end: \([0-9]* steps\), [0-9]* stale, \(.*\)/\1 with the same pictures as before, \2/p' "$n")"; else no "seed $s: another picture than before, the first: $d"; fi
		d=$(comm -13 <(stale "$b" | sort) <(stale "$n" | sort) | sort -n | tr '\n' ' ')
		if [ -z "$d" ]; then ok "...what was on the screen was that too, or wasn't before either ($(stale "$n" | wc -l) steps, before $(stale "$b" | wc -l))"; else no "...steps $d left something old on the screen, not so before: $(grep "^STALE ${d%% *} " "$n" | head -1 | cut -c1-200)"; fi
	done
	for s in ${BLINKS-1 2}; do
		for v in now before; do view $v chance "$s" $((${STEPS:-300} / 2)) blink > "$T/out/$v-$s-blink"; done; n=$T/out/now-$s-blink b=$T/out/before-$s-blink
		k=$(sed -n 's/^end: .*, \([0-9]*\) blinks$/\1/p' "$n")
		# (what's left for a moment depends on when the cursor blinks: so what only the new one left is looked for in the old one again, up to four times)
		for i in 1 2 3 4 5; do d=$(comm -13 <(stale "$b" | sort -u) <(stale "$n" | sort -u) | sort -n | tr '\n' ' '); [ -n "$d" ] && [ $i -lt 5 ] || break
			view before chance "$s" $((${STEPS:-300} / 2)) blink > "$T/again"; cat "$T/again" >> "$b"; done
		if [ "${k:-0}" -lt 20 ]; then no "seed $s: the cursor blinked ${k:-0} times, so this says nothing"
		elif [ -z "$d" ]; then ok "seed $s with a blinking cursor ($k blinks): nothing old on the screen that wasn't before ($(stale "$n" | wc -l) steps, before $(stale "$b" | wc -l))"
		else no "seed $s with a blinking cursor: steps $d left something old, not so before: $(grep "^STALE ${d%% *} " "$n" | head -1 | cut -c1-200)"; fi
	done
fi
[ -z "${KEEP:-}" ] || cp -r "$T/out" "$KEEP"
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]; exit; }
