#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The menu bar with a menu open, and the pointer sliding along it: each menu opens as the pointer comes to its name, the
# G4's, the program's own (its name, File, Edit…), Go, Window and the ones on the right, there and back, with one menu
# open at a time; also with the button held down. In the build VM, on a screen and a bus of its own, with Text in front.
#   scripts/tests/menu-slide.sh       (SHOTS=FOLDER: pictures on the way; SHELL_FROM=COMMIT's shell folder: an older one)
. "$(dirname "$0")/own-screen.sh"; own_folder menu-slide; trap own_end EXIT
mkdir -p "$T/data" "$XDG_CONFIG_HOME/g4linux"; touch "$XDG_CONFIG_HOME/g4linux/welcomed"; cp -as "$OWN_BR/usr/share/g4linux/." "$T/data/" 2>/dev/null
cp -r "${SHELL_FROM:-$OWN_ROOT/shell}" "$T/shell"; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" "$T/shell/g4-shell.c"; cp -r "$OWN_ROOT/apps" "$T/apps"
{ nice make -s -j6 -C "$T/shell" g4-shell CFLAGS="-O1 -g" && nice make -s -j6 -C "$T/apps/text" CFLAGS="-O1 -g"; } > "$T/make.log" 2>&1 || { grep -E 'error' "$T/make.log" | head -5; exit 2; }
grep -E 'keynav.h.*warning' "$T/make.log"; own_screen; export G4_SHELL_TEST=1
"$T/shell/g4-shell" > "$T/log" 2>&1 < /dev/null & own_started $!; SH=$!
for i in $(seq 100); do xdotool search --name '^menubar$' > /dev/null 2>&1 && break; sleep .2; done; sleep 2
cat > "$T/lines.py" <<'P'
# the dividing lines in the menu that's open, by their rows (from its top): rows of one colour that isn't the menu's own
from Xlib import display, X
d = display.Display(); r = d.screen().root
for c in r.query_tree().children:
    a = c.get_attributes(); g = c.get_geometry()
    if a.map_state == X.IsViewable and a.override_redirect and g.width > 60 and g.height > 100 and g.y < 60 and (c.get_wm_name() or '') not in ('menubar', 'dock'):
        p = r.get_image(g.x + 24, g.y, g.width - 48, g.height, X.ZPixmap, 0xffffffff).data; w = (g.width - 48) * 4
        rows = [p[y * w:y * w + w] for y in range(g.height)]; plain = [q[:3] if q == q[:4] * (len(q) // 4) else None for q in rows]; own = max(set(filter(None, plain)), key=plain.count)
        print(' '.join(str(y) for y in range(6, g.height - 6) if plain[y] and plain[y] != own)); break
P
# no window open yet: the Window menu has its three items, a line and the desktops
for x in $(seq 60 10 260); do xdotool mousemove $x 11 click 1; sleep .5; L=$(python3 "$T/lines.py"); [ -z "${SHOTS:-}" ] || own_shot "$SHOTS/line-$x.png"; xdotool key Escape; sleep .2; case " $SEEN " in *" [$L] "*) ;; *) SEEN="$SEEN [$L]" ;; esac; done
echo "   lines in the menus without a window: $SEEN"
ok "no two dividing lines with nothing between them" "$(python3 -c "
import re, sys
print(sum(b - a < 18 for m in re.findall(r'\[([^]]*)\]', sys.argv[1]) for r in [list(map(int, m.split()))] for a, b in zip(r, r[1:])))" "$SEEN")" 0
"$T/apps/text/g4-text" > /dev/null 2>&1 < /dev/null & own_started $!; sleep 4
cat > "$T/menus.py" <<'P'
# the shell's menus that are open: the place of each one's left edge, from the left
from Xlib import display, X
d = display.Display(); r = d.screen().root
def walk(w):
    for c in w.query_tree().children:
        a = c.get_attributes(); g = c.get_geometry()
        if a.map_state == X.IsViewable and a.override_redirect and g.width > 60 and g.height > 40 and g.y < 60 and (c.get_wm_class() or ('', ''))[0] == 'g4-shell' and (c.get_wm_name() or '') not in ('menubar', 'dock'): yield g.x
print(' '.join(str(x) for x in sorted(walk(r))))
P
menus() { sleep .5; python3 "$T/menus.py"; }; shot() { [ -z "${SHOTS:-}" ] || own_shot "$SHOTS/$1.png"; }
# where the names are: each place along the bar whose menu, clicked, opens somewhere new
last=; PLACES=(); LEFT=()
for x in $(seq 12 14 560); do xdotool mousemove $x 11 click 1; m=$(menus); xdotool key Escape; sleep .2; [ -n "$m" ] && [ "$m" != "$last" ] && { PLACES+=($x); LEFT+=("$m"); last=$m; }; done
echo "   names at ${PLACES[*]}; their menus at ${LEFT[*]}"; ok "more than the G4, the program and its own menus" "$([ ${#PLACES[@]} -ge 6 ] && echo yes)" yes
shot slide-1; n=${#PLACES[@]}
xdotool mousemove "${PLACES[0]}" 11 click 1; ok "a click opens the first" "$(menus)" "${LEFT[0]}"
for ((i = 1; i < n; i++)); do xdotool mousemove "${PLACES[i]}" 11; ok "slid to number $((i + 1))" "$(menus)" "${LEFT[i]}"; done; shot slide-2
for ((i = n - 2; i >= 0; i--)); do xdotool mousemove "${PLACES[i]}" 11; ok "and back to number $((i + 1))" "$(menus)" "${LEFT[i]}"; done
xdotool mousemove "${PLACES[n - 1]}" 11; ok "straight from the first to the last" "$(menus)" "${LEFT[n - 1]}"
xdotool click 1; ok "a click on its name closes it" "$(menus)" ""
xdotool mousemove "${PLACES[2]}" 11; ok "none open: sliding opens nothing" "$(menus)" ""; xdotool mousemove "${PLACES[0]}" 11; ok "nor this way" "$(menus)" ""
xdotool mousemove "${PLACES[2]}" 11 mousedown 1; sleep .7; ok "the button held down on the third" "$(menus)" "${LEFT[2]}"
xdotool mousemove "${PLACES[1]}" 11; ok "held, to the program's name" "$(menus)" "${LEFT[1]}"; xdotool mousemove "${PLACES[n - 1]}" 11; ok "held, to the last" "$(menus)" "${LEFT[n - 1]}"; sleep .3
xdotool mousemove 400 500 mouseup 1; ok "let go elsewhere: closed" "$(menus)" ""
xdotool mousemove "${PLACES[2]}" 11 click 1; sleep .4; xdotool mousemove "${PLACES[1]}" 11; sleep .5; xdotool key Escape; ok "slid, then Escape: closed" "$(menus)" ""
xdotool mousemove "${PLACES[1]}" 11 click 1; ok "and a click opens it again" "$(menus)" "${LEFT[1]}"; xdotool key Escape; sleep .3
kill -0 $SH 2>/dev/null; ok "the shell is still up" $? 0; ok "without a complaint" "$(grep -c 'CRITICAL\|assertion' "$T/log")" 0; grep -m3 'CRITICAL\|assertion' "$T/log"
echo "$LOOKED looked at, $FAILED failed"; [ $FAILED = 0 ]
