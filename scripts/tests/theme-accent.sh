#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The accent colour is the only one: with pink, and with yellow, no button, list, menu or other control turns blue under
# the pointer, pressed, on, chosen or in focus, in Light and in Dark. Looks at each one's points (theme-accent.c).
#   scripts/tests/theme-accent.sh       in the forge VM
. "$(dirname "$0")/own-screen.sh"; own_folder accent; trap own_end EXIT
gcc -Wall -o "$T/accent" "$OWN_ROOT/scripts/tests/theme-accent.c" $(pkg-config --cflags --libs gtk+-3.0) || exit 2
[ -z "${THEME:-}" ] || cp "$THEME"/*.css "$T/share/themes/G4/gtk-3.0/"      # (an older one, to see it fail)
OWN_SIZE=1024x1600 own_screen; G=$T/share/themes/G4/gtk-3.0
for mode in light dark; do for a in pink:#f74f9e:#ffffff yellow:#ffc600:#1d1d1f; do
	IFS=: read -r name accent words <<< "$a"; d=$T/share/themes/A-$mode-$name/gtk-3.0; mkdir -p "$d"
	printf '@import url("%s/colors-%s.css");\n@import url("%s/base.css");\n@define-color g4_accent %s;\n@define-color g4_on_accent %s;\n' "$G" $mode "$G" "$accent" "$words" > "$d/gtk.css"
	GTK_THEME=A-$mode-$name "$T/accent" > "$T/said" 2> "$T/err"; ok "$name, $mode: none with blue" "$(tail -1 "$T/said")" "561 looks, 0 with blue"; head -n -1 "$T/said" | head -${MOST:-12}
	ok "every one was drawn" "$(grep -c alloc_needed "$T/err")" 0
done; done
echo "$LOOKED looked at, $FAILED failed"; [ $FAILED = 0 ]
