#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# GTK's labels with our patch 0017, which remember what they measured, and Pango's layouts with our patch 0002, which keep their lines at a new
# width that changes none of them. All pictures are what they are without the two. So are the sizes, but for some that hung on the label's past,
# which are now those of a label that was just made. And a window shapes its labels' texts less often.
#   NOW=FOLDER BEFORE=FOLDER scripts/tests/label-sizes.sh      in the forge VM (gcc, GTK 3, Xvfb); needs no root. The two folders have the
#                          libraries of GTK and Pango with the two patches and without; NOW= is what's installed
#   SEEDS="1 2 3" STEPS=300 LAYOUTS=2000       by chance, with these seeds, that many things that happen to labels, and that many layouts
{ # (read whole before it runs)
set -u
[ -n "${BEFORE:-}" ] || { echo "BEFORE=FOLDER: the libraries without the two patches"; exit 2; }
S=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d "${TMPDIR:-/var/tmp}/label-sizes.XXXXXX") || exit 1; X=
trap '[ -z "$X" ] || kill "$X" 2>/dev/null; rm -rf "${T:?}"' EXIT
pass=0 fail=0; ok() { pass=$((pass + 1)); echo "ok    $1"; }; no() { fail=$((fail + 1)); echo "FAIL  $1"; }
gcc -std=gnu11 -D_GNU_SOURCE -O1 -Wall -Wextra -Wno-deprecated-declarations -rdynamic -o "$T/label-sizes" "$S/scripts/tests/label-sizes.c" $(pkg-config --cflags --libs gtk+-3.0) -ldl || exit 1
mkdir -p "$T/share/themes" "$T/home"; cp -r "$S/branding/desktop/theme" "$T/share/themes/G4"
exec 8> "$T/display"; Xvfb -displayfd 8 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 < /dev/null & X=$!
for i in $(seq 100); do [ -s "$T/display" ] && break; sleep .1; done; D=:$(cat "$T/display")
run() { # now|before, then what the program is to do
	local l=${NOW:-}; [ "$1" = now ] || l=$BEFORE; shift
	env -i PATH="$PATH" LC_ALL=C.UTF-8 HOME="$T/home" XDG_DATA_DIRS="$T/share:/usr/share" DISPLAY="$D" NO_AT_BRIDGE=1 GTK_THEME=G4 GSETTINGS_BACKEND=memory \
		${l:+LD_LIBRARY_PATH="$l"} ${AT:+AT="$AT"} timeout "${LONGEST:-1800}" "$T/label-sizes" "$@" 2> "$T/errors"
}
both() { # what it's called, then what the program is to do
	local c=$1 v; shift
	for v in now before; do run $v "$@" > "$T/$v"; [ -z "${KEEP:-}" ] || cp "$T/$v" "$KEEP/${c// /-}-$v"
		if ! grep -q "^end" "$T/$v"; then no "$c: it ended early ($v): $(tail -1 "$T/$v" | cut -c1-150) $(tail -1 "$T/errors")"; return 1; fi; done
}
same() { # what it's called, the lines to be compared
	local d; d=$(diff <(grep "$2" "$T/before") <(grep "$2" "$T/now") | grep '^>' | cut -c3-150)
	if [ -z "$d" ]; then ok "$1: $(sed -n 's/^end: //p' "$T/now"), all the same as before"; else no "$1: $(wc -l <<< "$d") differ, the first: $(head -1 <<< "$d")"; fi
}
for s in ${SEEDS-1 2 3}; do
	both "layouts, seed $s" layouts "$s" "${LAYOUTS:-2000}" spacing && same "layouts, seed $s" '^[0-9]*/'
	for w in "" spacing; do
		c="labels, seed $s${w:+, with letter spacing}"
		both "$c" labels "$s" "${STEPS:-300}" $w || continue
		join <(grep '^[0-9]*\.' "$T/before" | sort) <(grep '^[0-9]*\.' "$T/now" | sort) > "$T/sizes"      # STEP.LABEL, before: SIZES TWIN APART, now: SIZES TWIN APART
		d=$(awk '$2 != $5 && $7 > 0' "$T/sizes" | sort -n)
		if [ -s "$T/sizes" ] && [ -z "$d" ]; then ok "$c, sizes: $(awk '$2 == $5' "$T/sizes" | wc -l) as before, $(awk '$2 != $5' "$T/sizes" | wc -l) are now those of a new label ($(awk '$2 != $5 && $4 > 0' "$T/sizes" | wc -l) weren't before, by up to $(awk '$2 != $5 && $4 > m { m = $4 } END { print m + 0 }' "$T/sizes") points; of all, $(awk '$7 > 0' "$T/sizes" | wc -l) aren't, before $(awk '$4 > 0' "$T/sizes" | wc -l))"
		else no "$c, sizes: $(grep -c . <<< "$d") are neither as before nor those of a new label, the first: $(head -1 <<< "$d")"; fi
		# A picture may be another one only where a size is another one too
		join -v 1 <(diff <(grep '^[0-9]* ' "$T/before") <(grep '^[0-9]* ' "$T/now") | sed -n 's/^> //p' | sort) <(awk '$2 != $5 { sub(/\..*/, "", $1); print $1 }' "$T/sizes" | sort -u) > "$T/pictures"
		if ! [ -s "$T/pictures" ]; then ok "$c: the same pictures as before, but for $(diff <(grep '^[0-9]* ' "$T/before") <(grep '^[0-9]* ' "$T/now") | grep -c '^>') steps with such a size"
		else no "$c: $(wc -l < "$T/pictures") pictures are others though all sizes are the same, the first: $(sort -n "$T/pictures" | head -1)"; fi
	done
done
n=$(run now window 40 | sed -n 's/^end: .*, \([0-9.]*\) times.*/\1/p') b=$(run before window 40 | sed -n 's/^end: .*, \([0-9.]*\) times.*/\1/p')
if awk "BEGIN { exit !(${n:-0} > 0 && ${n:-9} < ${b:-0}) }"; then ok "a window with 120 labels shapes each text $n times (before: $b)"; else no "a window with 120 labels shapes each text ${n:-?} times (before: ${b:-?})"; fi
echo "$pass passed, $fail failed"; [ "$fail" = 0 ]; exit; }
