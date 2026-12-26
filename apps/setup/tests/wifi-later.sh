#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The Setup Assistant's Wi-Fi page at a first login, when iwd isn't there yet: it mustn't start it (D-Bus would, ahead of
# its service and the firewall), and says that it's looking, not that there's none. iwd that comes after 10 seconds; one that
# never comes; one whose service starts and shows no card; and a Mac without a card. And whether the page is there at all: not
# without a card, where the first half has said already that there's no Wi-Fi. About two minutes.
#   apps/setup/tests/wifi-later.sh ASSISTANT      (in the forge VM; a built g4-setup-assistant)
set -u
HERE=$(cd "$(dirname "$0")" && pwd); export HERE BIN; BIN=$(readlink -f "$1") || exit 2
T=$(mktemp -d /var/tmp/wifi-later.XXXXXX); export T; trap 'kill $(jobs -p) 2>/dev/null; rm -r "${T:?}"' EXIT
mkdir -p "$T"/{home,run,config/g4linux,share/dbus-1/services}; chmod 700 "$T/run"
printf '#!/bin/sh\necho woken >> "%s/woken"; exit 1\n' "$T" > "$T/iwd"; chmod 755 "$T/iwd"
printf '[D-BUS Service]\nName=net.connman.iwd\nExec=%s/iwd\n' "$T" > "$T/share/dbus-1/services/net.connman.iwd.service"
export HOME="$T/home" XDG_RUNTIME_DIR="$T/run" XDG_CONFIG_HOME="$T/config" XDG_DATA_DIRS="$T/share:/usr/local/share:/usr/share" \
	G4_IWD_BUS=session G4_SETUP_ONLINE=0 G4_SETUP_DRY=1 G4_SETUP_SAY_PAGE=1 G4_SETUP_ROOT="$T/root" G4_SETUP_MODEL=PowerBook6,2 NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
D=:$((RANDOM % 5000 + 300)); Xvfb $D -screen 0 1024x768x24 > /dev/null 2>&1 & sleep 1; export DISPLAY=$D
export HALF=--after-film
# one NAME CARD SERVICE-AFTER IWD-AFTER SECONDS: a first login of its own, and what the page said, each once ("-": never)
one() {
	rm -rf "$T/root"; mkdir -p "$T/root/run/openrc/started" "$T/root/sys/class/net/eth0"; : | tee "$T/woken" "$T/said"; echo marker > "$T/config/g4linux/setup-user"
	[ "$2" = - ] || mkdir -p "$T/root/sys/class/net/wlan0/phy80211"
	export AFTER="$3" COMES="$4" LAST="$5"
	dbus-run-session -- bash -c '
		"$BIN" "$HALF" --page wifi > "$T/said" 2>&1 & a=$!; i=0; until grep -q "^page: wifi" "$T/said" || [ $i -ge 600 ]; do sleep 0.1; i=$((i + 1)); done
		[ "$AFTER" = - ] || (sleep "$AFTER"; : > "$T/root/run/openrc/started/iwd") &
		[ "$COMES" = - ] || (sleep "$COMES"; exec python3 "$HERE/../../../scripts/tests/mock-iwd.py" > /dev/null 2>&1) & m=$!
		sleep "$LAST"; kill -0 $a && echo runs > "$T/runs"; kill $a $m 2>/dev/null; pkill -P $m 2>/dev/null' 2> "$T/bus"
	echo "$1: $(grep "^wifi: " "$T/said" | uniq -c | awk '{ printf "%s%s", s, $3 ($4 ? " " $4 : ""); s = ", then " }'), $(grep -c . "$T/woken") times woken"
}
out=$(one "comes after 10 s" card 9 10 22; one "never comes" card - - 42; one "its service starts, but shows no card" card 6 - 22; HALF=--system one "no card at all, in the first half" - 3 - 10); echo "$out"
[ "$out" = "comes after 10 s: looking, then 3 networks, 0 times woken
never comes: looking, then none, 0 times woken
its service starts, but shows no card: looking, then none, 0 times woken
no card at all, in the first half: none, 0 times woken" ] && echo ok || { echo FAILED; exit 1; }
# first CARD ONLINE: the first page of a first login ("-": no card)
first() {
	rm -rf "${T:?}/root"; mkdir -p "$T/root/sys/class/net/eth0"; : > "$T/said"; echo marker > "$T/config/g4linux/setup-user"; [ "$1" = - ] || mkdir -p "$T/root/sys/class/net/wlan0/phy80211"
	G4_SETUP_ONLINE=$2 dbus-run-session -- bash -c '"$BIN" --after-film > "$T/said" 2>&1 & a=$!; i=0; until grep -q "^page: " "$T/said" || [ $i -ge 600 ]; do sleep 0.1; i=$((i + 1)); done; kill $a' 2> "$T/bus"
	sed -n 's/^page: //p' "$T/said" | head -n 1
}
out="a card: $(first card 0), a card and a connection: $(first card 1), no card: $(first - 0)"; echo "$out"
[ "$out" = "a card: wifi, a card and a connection: appearance, no card: appearance" ] && echo ok || { echo FAILED; exit 1; }
