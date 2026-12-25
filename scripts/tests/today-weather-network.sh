#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Today's weather when the network comes after the panel: nobody answers, then there's a network, and the open panel asks
# again within seconds instead of after five minutes. If MET itself has said no, it doesn't. If the panel is closed it
# asks when it opens. In a network of its own (nothing goes out), with a stand-in for MET.
#   scripts/tests/today-weather-network.sh       in the forge VM; about a minute
[ "${1:-}" = --in ] || exec unshare -rn bash "$0" --in
. "$(dirname "$0")/own-screen.sh"; own_folder today-net; trap own_end EXIT; export G4_TODAY_WEATHER_URL=http://127.0.0.1:8765/ G_MESSAGES_DEBUG=
ip link set lo up; ip link add out type dummy; ip addr add 10.9.9.1/24 dev out
cp -r "$OWN_ROOT/apps" "$T/apps"; [ -z "${WEATHER_C:-}" ] || cp "$WEATHER_C" "$T/apps/today/weather.c"      # (an older one, to see it fail)
nice make -s -j4 -C "$T/apps/today" > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
own_screen; W=$XDG_CACHE_HOME/g4linux
cat > "$T/no.py" <<'P'
import http.server, sys
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self): open(sys.argv[1], 'a').write('asked\n'); self.send_response(503); self.end_headers()
    def log_message(self, *a): pass
http.server.HTTPServer(('127.0.0.1', 8765), H).serve_forever()
P
asked() { [ -f "$T/asked" ] && wc -l < "$T/asked" || echo 0; }
network() { if [ "$1" = on ]; then ip link set out up; ip route add default via 10.9.9.2 dev out; else ip link set out down; fi; }
server() { : > "$T/asked"; if [ "$1" = no ]; then python3 "$T/no.py" "$T/asked" & else python3 "$OWN_ROOT/scripts/tests/today-weather-server.py" - 8765 "$T/asked" 2> /dev/null & fi; SV=$!; own_started $SV; sleep 1; }
today() { rm -rf "$W"; "$T/apps/today/g4-today" --daemon > "$T/today.log" 2>&1 < /dev/null & TD=$!; own_started $TD; sleep 3; }
ask() { "$T/apps/today/g4-today" "$1"; sleep "$2"; }
over() { kill $TD $1 2>/dev/null; wait $TD $1 2>/dev/null; network off; sleep 1; }

echo "1. the panel is open when the network comes"
today; ask --show 3; ok "nobody answered" "$(grep -c 'the forecast:' "$T/today.log")" 1; ok "no forecast yet" "$(ls "$W/weather.json" 2>/dev/null)" ""
server yes; sleep 4; ok "without a network it doesn't ask again" "$(asked)" 0
network on; sleep 6; ok "with one it asks once" "$(asked)" 1; ok "and has a forecast" "$([ -s "$W/weather.json" ] && echo yes)" yes; over $SV

echo "2. the panel is closed when it comes"
today; ask --show 3; ask --hide 1; server yes; network on; sleep 6; ok "closed, it doesn't ask" "$(asked)" 0; ask --show 3; ok "opened, it asks at once" "$(asked)" 1; over $SV

echo "3. MET says no"
network on; server no; today; ask --show 3; ok "it asked once" "$(asked)" 1; network off; sleep 1; network on; sleep 6; ok "a new network doesn't make it ask again" "$(asked)" 1; over $SV
echo "$LOOKED looked at, $FAILED failed"; [ $FAILED = 0 ]
