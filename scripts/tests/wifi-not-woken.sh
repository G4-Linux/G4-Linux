#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The menu bar asks iwd for the Wi-Fi's signal every half minute. While iwd isn't there yet, asking mustn't
# start it (D-Bus would, ahead of its service and the firewall). When it has run for half a minute and is gone,
# D-Bus may bring it back, a few times; one that ends as soon as it has started isn't started again and again.
# About four minutes: each part waits longer than the time between two questions. The real g4-shell on a screen
# and a bus of its own, with a Wi-Fi card that is only a folder.
#   scripts/tests/wifi-not-woken.sh G4-SHELL      (in the forge VM; a built g4-shell, an older one to see it fail)
set -u
HERE=$(cd "$(dirname "$0")" && pwd); SHELL_BIN=$(readlink -f "$1") || exit 2
if [ -z "${INNER:-}" ]; then exec env INNER=1 unshare -rm "$0" "$SHELL_BIN"; fi
T=$(mktemp -d /var/tmp/wifi-not-woken.XXXXXX); trap 'kill $(jobs -p) 2>/dev/null; rm -r "${T:?}"' EXIT
mount -t tmpfs none /sys/class/net && mkdir -p /sys/class/net/wlan0/phy80211 || exit 2
mkdir -p "$T"/{home,run,share/dbus-1/services}; chmod 700 "$T/run"
# What D-Bus starts for the name: something that ends without taking it, or ("comes") an iwd that ends after a moment.
cat > "$T/iwd" <<S
#!/bin/sh
echo woken >> "$T/woken"
[ -e "$T/comes" ] || exit 1
export DBUS_SESSION_BUS_ADDRESS="\$DBUS_STARTER_ADDRESS"; . "$T/iwd-for"; iwd_for 0.2
S
cat > "$T/iwd-for" <<S
# iwd_for SECONDS: the stand-in has the name for so long, then it ends
iwd_for() {
	python3 "$HERE/mock-iwd.py" > "$T/mock" 2>&1 & mock=\$!; for i in \$(seq 200); do ! grep -q "is up" "$T/mock" || break; sleep 0.1; done
	grep -q "is up" "$T/mock" || cat "$T/mock"; sleep "\$1"; kill \$mock; wait \$mock 2> /dev/null || true; }
S
chmod 755 "$T/iwd"; : > "$T/woken"
printf '[D-BUS Service]\nName=net.connman.iwd\nExec=%s/iwd\n' "$T" > "$T/share/dbus-1/services/net.connman.iwd.service"
export HOME="$T/home" XDG_RUNTIME_DIR="$T/run" XDG_DATA_DIRS="$T/share:/usr/local/share:/usr/share" G4_IWD_BUS=session NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory
D=:$((RANDOM % 5000 + 300)); Xvfb $D -screen 0 1024x768x24 > /dev/null 2>&1 & sleep 1; export DISPLAY=$D
cat > "$T/session" <<'S'
"$SHELL_BIN" > "$T/said" 2>&1 & shell=$!
woken() { grep -c . "$T/woken"; }; . "$T/iwd-for"
sleep 12; echo "before it was there: $(woken) times woken"
iwd_for 0.2; sleep 40; echo "it came and ended at once: $(woken) times woken"
: > "$T/woken"; iwd_for 31; for i in $(seq 40); do [ ! -s "$T/woken" ] || break; sleep 1; done
sleep 12; echo "it had run for a while: $(woken) times woken in 12 seconds"
touch "$T/comes"; : > "$T/woken"; for i in $(seq 40); do [ ! -s "$T/woken" ] || break; sleep 1; done
sleep 40; echo "it was brought back and ended at once: $(woken) times woken"
kill -0 $shell && echo "the menu bar runs"; kill $shell
S
export SHELL_BIN T HERE; out=$(dbus-run-session -- bash "$T/session" 2> "$T/bus"); echo "$out"
[ "$out" = "before it was there: 0 times woken
it came and ended at once: 0 times woken
it had run for a while: 1 times woken in 12 seconds
it was brought back and ended at once: 1 times woken
the menu bar runs" ] && echo "ok" || { echo "FAILED"; exit 1; }
