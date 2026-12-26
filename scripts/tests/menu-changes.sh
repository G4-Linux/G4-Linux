#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A menu that changes while it's open has all of its entries to be seen, wherever it is, and stays on the screen: libg4-appearance
# (apps/settings/appearance-module.c), which every GTK program loads. In the build VM, on a screen of its own (1440 x 960, or SIZE=1024x768):
#   scripts/tests/menu-changes.sh          MODULE=no: without it, to see it fail
cd "$(dirname "$0")/../.." || exit 2
. scripts/tests/own-screen.sh; own_folder menu-changes; trap own_end EXIT
mkdir -p "$T/gtk/modules" "$T/settings"; cp apps/settings/Makefile apps/settings/appearance-module.c "$T/settings/"
make -s -C "$T/settings" PRINTERS= CFLAGS="-O1 -g ${SANITIZE:+-fsanitize=address,undefined}" libg4-appearance.so && gcc -O1 -Wall -Wextra ${SANITIZE:+-fsanitize=address,undefined} -o "$T/menu" scripts/tests/menu-changes.c $(pkg-config --cflags --libs gtk+-3.0) || exit 2
cp "$T/settings/libg4-appearance.so" "$T/gtk/modules/"; [ "${MODULE:-}" = no ] || export GTK_PATH=$T/gtk GTK_MODULES=g4-appearance
SIZE=${SIZE:-1440x960}; OWN_SIZE=$SIZE own_screen; bottom=$((${SIZE#*x} - 60)); export ASAN_OPTIONS=detect_leaks=0; sleep 1
try() { # HOW WHAT Y TEXT
	xdotool mousemove 500 $3; said=$("$T/menu" $1 $2 2> "$T/err"); LOOKED=$((LOOKED + 1))
	if [[ $said == right* ]] && ! grep -q "runtime error\|Sanitizer\|CRITICAL" "$T/err"; then echo "ok    $4 ${said#right }"; else echo "FAIL  $4: $said"; grep "error\|CRITICAL" "$T/err" | head -3; FAILED=$((FAILED + 1)); fi
}
for how in "pointer:a right click's" "rect:a button's" "sub:a menu's menu" "dock:one over the Dock"; do for y in 300 $bottom; do
	[ "${how%%:*}" = dock ] && [ $y != 300 ] && continue
	for what in "none:nothing changes" "append:six more" "show:six that were hidden" "model:six more in its model" "words:longer words" "hide:four fewer" "many:eighty more"; do
		try ${how%%:*} ${what%%:*} $y "${how#*:}$([ $y = 300 ] || echo ", at the bottom of the screen"), ${what#*:}"
	done
done; done
echo "Menus that change while they're open: $((LOOKED - FAILED)) passed, $FAILED failed"; [ $FAILED = 0 ]
