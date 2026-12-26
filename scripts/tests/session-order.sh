#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The order in which g4-session starts things, with stand-ins that only note when: the lock screen
# first, then what the desktop's first picture needs, and the rest once g4-shell has said that the
# desktop is there (g4-desktop-up). After an automatic login the boot screen is left alone.
#   scripts/tests/session-order.sh [TREE]        (default: this one; an older one, to see it fail). About 35 seconds.
set -u
cd "${1:-$(dirname "$0")/../..}" || exit 2
T=$(mktemp -d /var/tmp/session-order.XXXXXX); fail=0; trap 'rm -r "${T:?}"' EXIT; mkdir "$T/bin"
ok() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 (got '$2', wanted '$3')"; fail=1; fi; }
stand() {   # stand NAME [COMMANDS]
	printf '#!/bin/bash\necho "%s $FREETYPE_PROPERTIES ${G4_SCREEN_KEPT:+kept}" >> "%s/order"\n%s\n' "$1" "$T" "${2:-}" > "$T/bin/$1"; chmod 755 "$T/bin/$1"
}
for n in g4-login xrdb xdg-user-dirs-update g4-passwords pkill; do stand $n; done
for n in g4-lock g4-files g4-stickies g4-today g4-calendar; do stand $n 'exec sleep 60'; done
stand dbus-launch 'echo "DBUS_SESSION_BUS_ADDRESS=none"'
stand g4-shell 'sleep 2; echo up >> "'"$T"'/order"; echo "drawn 1 answers 2" > "$XDG_RUNTIME_DIR/g4-desktop-up"; exec sleep 60'
stand g4-wm 'sleep 15'
run() {     # run [VAR=x]: a whole session; its programs, in order
	rm -rf "$T/home" "$T/run" "$T/order"; mkdir -p "$T/home/.config/g4linux" "$T/run"; echo "old" > "$T/run/g4-desktop-up"
	env -i PATH="$T/bin:$PATH" HOME="$T/home" XDG_RUNTIME_DIR="$T/run" DISPLAY=:0 USER=x G4_MEMINFO="$T/mem" "$@" \
		setsid branding/desktop/g4-session > "$T/log" 2>&1 &
	local s=$!; wait $s; command pkill -s "$s" 2>/dev/null; sleep 0.2
	order=$(cut -d' ' -f1 "$T/order" | tr '\n' ' ')
}
at() { local i=0 w; for w in $order; do i=$((i + 1)); [ "$w" = "$1" ] && { echo $i; return; }; done; echo 0; }
before() { local a b; a=$(at "$1"); b=$(at "$2"); [ "$a" -gt 0 ] && [ "$a" -lt "$b" ] && echo yes || echo "no: $order"; }
echo "MemTotal: 1290000 kB" > "$T/mem"
run
ok "the lock screen after the settings its text needs" "$(before xrdb g4-lock)" yes
ok "...and before the menu bar" "$(before g4-lock g4-shell)" yes
ok "the login window's picture is there meanwhile" "$(before g4-login g4-shell)" yes
for n in g4-files g4-stickies g4-today g4-calendar g4-passwords; do ok "$n after the desktop" "$(before up $n)" yes; done
ok "each only once" "$(echo "$order" | tr ' ' '\n' | grep '^g4-' | sort | uniq -d | xargs)" ""
ok "all of them with the fuller text" "$(grep -E '^g4-(lock|files|shell|calendar)' "$T/order" | grep -vc no-stem-darkening=0)" 0
run G4_SCREEN_KEPT=1
ok "after an automatic login the boot screen stays" "$(at g4-login)" 0
ok "...and no program is told of it" "$(grep -c 'kept$' "$T/order")" 0
exit $fail
