#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Two fingers that scroll on an ADB trackpad, around the kernel's driver (which adb-trackpad/run.sh tries): the switch in System
# Settings, there only where the trackpad can; g4-settingsd putting it at login as the account has it, which is off
# unless it was turned on. This tree's own Settings and window manager, the kernel's two files in a pretend system, and a pkexec that
# stands in for the helper's (settings-helper.sh tries the real ones).
#   bin/forge run scripts/tests/isolate.sh bash scripts/tests/settings-two-fingers.sh       (G4_SHOTS=dir: pictures of the pane)
set -u
[ -n "${G4_ISOLATED:-}" ] || { echo "run it through scripts/tests/isolate.sh"; exit 1; }
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)" HERE="$ROOT/scripts/tests"
if [ -z "${T:-}" ]; then
	export T; T=$(mktemp -d "$HOME/work/settings-two-fingers.XXXXXX") || exit 1
	trap 'rm -rf --one-file-system "${T:?}"' EXIT
	mkdir -p "$T/apps" "$T/home" "$T/config/g4linux" "$T/run" "$T/bin" "$T/root/proc/bus/input"; chmod 700 "$T/run"
	cp -r "$ROOT/shell" "$T/"; cp -r "$ROOT/apps/settings" "$ROOT/apps/wm" "$ROOT/apps/keychain" "$T/apps/"
	{ make -s -j2 -C "$T/apps/settings" CFLAGS="-O1 -g" PRINTERS= g4-settings g4-settingsd && make -s -C "$T/apps/wm" CFLAGS=-O1 g4-wm; } > "$T/build.log" 2>&1 ||
		{ echo "FAIL: it doesn't build"; tail -20 "$T/build.log"; exit 1; }
	grep -E "warning:" "$T/build.log" | head
	export HOME="$T/home" XDG_CONFIG_HOME="$T/config" XDG_RUNTIME_DIR="$T/run" LANG=C.UTF-8
	Xvfb -displayfd 3 -screen 0 1100x1400x24 -nolisten tcp -noreset 3> "$T/display" > "$T/xvfb.log" 2>&1 & x=$!
	until [ -s "$T/display" ]; do kill -0 $x 2>/dev/null || { echo "FAIL: no X server"; cat "$T/xvfb.log"; exit 1; }; sleep .2; done
	export DISPLAY; DISPLAY=":$(cat "$T/display")"
	dbus-run-session -- bash "$0" 2> "$T/err.log"; r=$?
	kill $x; wait $x 2>/dev/null; exit $r
fi
pass=0 fail=0 pids=""
trap 'kill $pids 2>/dev/null' EXIT
check() {      # check WHAT COMMAND...: once it's so, however long a busy machine takes
	local what="$1" end=$((SECONDS + ${G4_PATIENCE:-60})); shift
	until "$@"; do [ $SECONDS -lt $end ] || { echo "FAIL $what: $(saw)"; fail=$((fail + 1)); return 1; }; sleep .25; done
	echo "PASS $what"; pass=$((pass + 1))
}
P="$T/root/sys/module/adbhid/parameters" F="$XDG_CONFIG_HOME/g4linux/input"
export G4_SETTINGS_ROOT="$T/root" G4_SETTINGS_NO_UNIQUE=1 G4_LIVE=1 PATH="$T/bin:$PATH"
# pkexec as the helper's would be: takes the one task, notes it, takes a moment, writes what the kernel would say. $T/refuse: its exit status.
cat > "$T/bin/pkexec" <<X
#!/bin/bash
[ "\$1" = --disable-internal-agent ] && shift
echo "\$*" >> "$T/asked"; sleep .4
[ "\$#" = 3 ] && [ "\$2" = two-finger-scroll ] || exit 9
[ ! -e "$T/refuse" ] || { echo "g4-settings-helper: pretend trouble" >&2; exit \$(cat "$T/refuse"); }
case \$3 in on) echo Y ;; off) echo N ;; *) exit 9 ;; esac > "$P/two_finger_scroll"
X
chmod +x "$T/bin/pkexec"
kernel() { rm -rf "$P"; [ "$1" = none ] || { mkdir -p "$P"; echo "$1" > "$P/two_finger_pads"; echo "$2" > "$P/two_finger_scroll"; }; }
so() { [ "$(cat "$P/two_finger_scroll")" = "$1" ]; }
kept() { [ "$(sed -n 's/^two-finger-scroll *= *//p' "$F" 2>/dev/null)" = "$1" ]; }
both() { so "$1" && kept "$2"; }
asked() { [ "$(sed 's/.* //' "$T/asked" 2>/dev/null | tr '\n' ' ')" = "$1" ]; }
saw() { echo "the kernel says $(cat "$P/two_finger_scroll" 2>/dev/null), kept \"$(tr '\n' ' ' < "$F" 2>/dev/null)\", asked \"$(cat "$T/asked" 2>/dev/null | tr '\n' ';')\""; }
"$T/apps/wm/g4-wm" > "$T/wm.log" 2>&1 & pids="$pids $!"

# System Settings
row="Scroll with two fingers"
ui() { python3 "$HERE/ui.py" g4-settings "$@" 2> "$T/ui.log"; }
settings() { rm -f "$T/asked"; GTK_MODULES=gail:atk-bridge "$T/apps/settings/g4-settings" keyboard >> "$T/settings.log" 2>&1 & s=$!; pids="$pids $s"; check "$1" pane; }
shut() { kill $s; wait $s 2>/dev/null; }
pane() { ui click "radio button" Trackpad && ui state "check box" "Right-click by holding Control" > "$T/state"; }
natural() { ui state "check box" "Natural scrolling" > /dev/null; }
says() { [ "$(ui state "check box" "$row")" = "$1" ]; }
seen() { ui state "check box" "$row" > /dev/null; }
unseen() { ! seen; }
picture() { [ -z "${G4_SHOTS:-}" ] || import -window root "$G4_SHOTS/two-fingers-$1.png"; }
kernel none; rm -f "$F"; settings "a Mac without such a trackpad, or with an older kernel: the pane"; check "... has no such row" unseen; picture none; shut
kernel 0 N; settings "a trackpad that can't: the pane"; check "... has no such row" unseen; shut
kernel 1 N; settings "a trackpad that can: the pane"; check "... has the row" seen; check "... and it's off" says off; check "... with nothing asked of the kernel" asked ""
picture off
ui click "check box" "$row"; check "switched on: the kernel is told, and it's kept" both Y yes; check "... and natural scrolling is there to choose" natural; picture on
ui click "check box" "$row"; check "... off again" both N no
ui click "check box" "$row"; check "... and on again" both Y yes
echo 1 > "$T/refuse"; ui click "check box" "$row"; check "it can't be changed: the switch goes back to what is so" says on; check "... and that's what is kept" both Y yes
rm -f "$T/refuse"; shut
# Turned faster than the helper answers: what it says last is what is so
others="layout=nz-mac tap-to-click=no tracking-speed=35 natural-scrolling=yes"; rest() { local o; for o in $others; do grep -qx "$o" "$F" || return 1; done; }
kernel 1 N; printf '%s\n' $others > "$F"; settings "the pane, once more"
ui click "check box" "$row"; ui click "check box" "$row"; ui click "check box" "$row"; check "turned three times in a hurry: on" both Y yes; sleep 2; check "... and it stays" both Y yes; check "... and what else the account chose is kept" rest; shut

# At login: as the account has it
once() { rm -f "$T/asked"; "$T/apps/settings/g4-settingsd" --once >> "$T/once.log" 2>&1; }
kernel 1 N; printf 'two-finger-scroll=yes\n' > "$F"; once; check "chosen, after a restart of the Mac: on at login" so Y
once; sleep 1; check "... and with it on already nothing is asked" asked ""
printf 'layout=us\n' > "$F"; once; check "another account, that never chose: off at its login" so N
kernel 1 N; once; sleep 1; check "... and with it off already nothing is asked" asked ""
printf 'two-finger-scroll=no\n' > "$F"; kernel 1 Y; once; check "switched off: off at login" so N
printf 'two-finger-scroll=yes\n' > "$F"; kernel 0 N; once; sleep 1; check "a trackpad that can't: nothing is asked" asked ""
kernel none; once; sleep 1; check "no such file: nothing is asked" asked ""
kernel 1 N; rm -f "$T/asked"; "$T/apps/settings/g4-settingsd" > "$T/settingsd.log" 2>&1 & d=$!; pids="$pids $d"
check "g4-settingsd, as it stays: on" so Y
printf 'two-finger-scroll=no\n' > "$F.new"; mv "$F.new" "$F"; check "... off as soon as it's chosen" so N
printf 'two-finger-scroll=yes\n' > "$F.new"; mv "$F.new" "$F"; check "... and on" so Y
kill $d; wait $d 2>/dev/null; "$T/apps/settings/g4-settingsd" >> "$T/settingsd.log" 2>&1 & d=$!; pids="$pids $d"; sleep 2; check "g4-settingsd ended and started again: as it was" so Y
! grep -hE "CRITICAL|Gdk-ERROR" "$T/settings.log" "$T/settingsd.log" | grep -v Atk | head -5 | grep . && { echo "PASS nothing for GLib to say"; pass=$((pass + 1)); } || fail=$((fail + 1))
echo "$pass passed, $fail failed"; [ $fail = 0 ]
