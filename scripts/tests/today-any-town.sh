#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Today's weather for any town, in the forge VM: a click on the place's name opens the choice, a town is found by the
# start of its name, of a later word or without its accents, and the forecast asked for is that town's. It stays chosen,
# Escape leaves it as it was, and the first line goes back to where the clock is. A stand-in answers for MET; nothing goes out.
#   scripts/tests/today-any-town.sh       (SHOTS=FOLDER: pictures on the way)
[ "${1:-}" = --in ] || exec unshare -rn bash "$0" --in
. "$(dirname "$0")/own-screen.sh"; own_folder today-town; trap own_end EXIT; export G4_TODAY_WEATHER_URL=http://127.0.0.1:8765/compact G_MESSAGES_DEBUG= G4_TODAY_NO_SLIDE=1
ip link set lo up; ip link add out type dummy; ip addr add 10.9.9.1/24 dev out; ip link set out up; ip route add default via 10.9.9.2 dev out
cp -r "$OWN_ROOT/apps" "$T/apps"; nice make -s -j4 -C "$T/apps/today" > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
export G4_TOWNS=$T/apps/today/towns; own_screen
cat > "$T/like.c" <<'C'
#include "today.h"
TodaySettings tset;
int main(int n, char **v) { setlocale(LC_ALL, ""); GPtrArray *a = towns_like(v[1], 5); for (guint i = 0; i < a->len; i++) { Town *t = a->pdata[i]; g_print("%s%s", i ? "; " : "", t->name); if (n > 2) g_print(" (%s, %.2f %.2f, %s)", t->region, t->lat, t->lon, t->tzid); } return 0; }
C
gcc -I"$T/apps/today" -o "$T/like" "$T/like.c" "$T/apps/today/towns.c" $(pkg-config --cflags --libs gtk+-3.0 json-glib-1.0) || exit 2
echo "1. what is found"
ok "Motueka, whole" "$("$T/like" motueka x)" "Motueka (Tasman District, New Zealand, -41.13 173.02, Pacific/Auckland)"
ok "the largest first" "$("$T/like" welli | cut -d';' -f1)" "Wellington"
ok "with its region" "$("$T/like" 'wellington, new z' x)" "Wellington (Wellington Region, New Zealand, -41.29 174.78, Pacific/Auckland)"
ok "by a later word" "$("$T/like" 'plymouth, taranaki')" "New Plymouth"
ok "without its accents" "$("$T/like" 'sao paulo' | cut -d';' -f1)" "São Paulo"
ok "with them" "$("$T/like" 'São Paulo' | cut -d';' -f1)" "São Paulo"
ok "by its English name" "$("$T/like" cologne | cut -d';' -f1)" "Köln"
ok "nothing typed" "$("$T/like" '  ')" ""; ok "no such town" "$("$T/like" qqqqq)" ""; ok "signs" "$("$T/like" '%s	,,\')" ""
echo "2. in the panel"
C=$XDG_CONFIG_HOME/g4linux/today.ini; mkdir -p "$XDG_CONFIG_HOME/g4linux"; printf '[Today]\nwidgets=weather;calendar;clock;reminders;\nhidden=calendar;clock;reminders;\nweather-place=\n' > "$C"
python3 "$OWN_ROOT/scripts/tests/today-weather-server.py" - 8765 "$T/asked" 2> /dev/null & own_started $!
"$T/apps/today/g4-today" --daemon > "$T/today.log" 2>&1 < /dev/null & own_started $!; sleep 3
"$T/apps/today/g4-today" --show; sleep 3; shot() { [ -z "${SHOTS:-}" ] || own_shot "$SHOTS/$1.png"; }; shot town-1
last() { tail -1 "$T/asked" | grep -oE 'lat=[-0-9.]*&lon=[-0-9.]*'; }
ok "asked for where the clock is" "$(last)" "lat=-36.8485&lon=174.7633"
X=845 Y=382; xdotool mousemove $X $Y; sleep .3; xdotool click 1; sleep .6; xdotool type --delay 60 motu; sleep 1; shot town-2
xdotool type --delay 60 eka; sleep .1; xdotool key Return; sleep 2; shot town-3
ok "Return takes the first" "$(last)" "lat=-41.1300&lon=173.0200"
ok "it's kept" "$(grep ^weather-town "$C")" "weather-town=Motueka;Tasman District, New Zealand;-41.13;173.02;Pacific/Auckland;"
xdotool click 1; sleep .6; xdotool type --delay 60 paris; sleep .6; xdotool key Escape; sleep 1; shot town-4
ok "Escape: still the same" "$(grep -c '^weather-town=Motueka' "$C") $(last)" "1 lat=-41.1300&lon=173.0200"
xdotool click 1; sleep .6; xdotool key Return; sleep 2
ok "back to where the clock is" "$(grep -c ^weather-town "$C") $(last)" "0 lat=-36.8485&lon=174.7633"
ok "it's still running" "$(kill -0 "${OWN_PIDS[-1]}" && echo yes)" yes; grep -E "CRITICAL|WARNING" "$T/today.log" | head -3
echo "$LOOKED looked at, $FAILED failed"; [ $FAILED = 0 ]
