#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The menu bar asks iwd for the Wi-Fi's signal every few seconds. While iwd isn't there yet, asking mustn't
# start it (D-Bus would, ahead of its service and the firewall); once it has been there, D-Bus may bring it
# back. The real g4-shell on a screen and a bus of its own, with a Wi-Fi card that is only a folder.
#   scripts/tests/wifi-not-woken.sh G4-SHELL      (in the forge VM; a built g4-shell, an older one to see it fail)
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SHELL_BIN=$(readlink -f "$1") || exit 2
if [ -z "${INNER:-}" ]; then exec env INNER=1 unshare -rm "$0" "$SHELL_BIN"; fi
T=$(mktemp -d /var/tmp/wifi-not-woken.XXXXXX); trap 'kill $(jobs -p) 2>/dev/null; rm -r "${T:?}"' EXIT
mount -t tmpfs none /sys/class/net && mkdir -p /sys/class/net/wlan0/phy80211 || exit 2
mkdir -p "$T"/{home,run,share/dbus-1/services}; chmod 700 "$T/run"
printf '#!/bin/sh\necho woken >> %s/woken\nexit 1\n' "$T" > "$T/iwd"; chmod 755 "$T/iwd"; : > "$T/woken"
printf '[D-BUS Service]\nName=net.connman.iwd\nExec=%s/iwd\n' "$T" > "$T/share/dbus-1/services/net.connman.iwd.service"
export HOME="$T/home" XDG_RUNTIME_DIR="$T/run" XDG_DATA_DIRS="$T/share:/usr/local/share:/usr/share" G4_IWD_BUS=session NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
D=:$((RANDOM % 5000 + 300)); Xvfb $D -screen 0 1024x768x24 > /dev/null 2>&1 & sleep 1; export DISPLAY=$D
cat > "$T/session" <<'S'
"$SHELL_BIN" > "$T/said" 2>&1 & shell=$!
sleep 12; echo "before: $(grep -c . "$T/woken") times woken"
python3 "$HERE/mock-iwd.py" > "$T/mock" 2>&1 & mock=$!; sleep 7; kill $mock || cat "$T/mock"; wait $mock 2> /dev/null; : > "$T/woken"
for i in $(seq 40); do [ ! -s "$T/woken" ] || break; sleep 1; done
[ -s "$T/woken" ] && echo "after it was there: brought back" || echo "after it was there: not brought back"
kill -0 $shell && echo "the menu bar runs"; kill $shell
S
export SHELL_BIN T HERE; out=$(dbus-run-session -- bash "$T/session" 2> "$T/bus"); echo "$out"
[ "$out" = "before: 0 times woken
after it was there: brought back
the menu bar runs" ] && echo "ok" || { echo "FAILED"; exit 1; }
