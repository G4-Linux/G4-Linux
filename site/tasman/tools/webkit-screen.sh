# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by fcp-vm.sh, webkit-netcheck.sh and webkit-navcheck.sh: G4 Linux's browser (the VM's build, in
# ~/work/g4site/build/browser: build-apps.sh) on a 1024x768 screen of its own (Xvfb :128), against a server
# on 127.0.0.1:8127. Each is started in a process group of its own, its pid kept, and stopped only through
# that, the browser with its dbus-run-session bus and all that bus started: never by name or pattern, as the
# forge VM is shared (scripts/tests/own-procs.sh). All stopped as the script ends, however it ends.
. "$(dirname "$0")/repo.sh"
. "$REPO/scripts/tests/own-procs.sh"
W=${G4SITE_TMP:-$HOME/work/g4site}
SITE=$(cd "$(dirname "$0")/.." && pwd)     # (the launch page these tools are part of: its public/)
WK_HTTP= WK_X= WK_BROWSER=
wk_stop() { group_stop $WK_BROWSER $WK_HTTP $WK_X; WK_BROWSER= WK_HTTP= WK_X=; }
trap wk_stop EXIT
wk_serve() {   # DIR LOG: the server, on 8127
	setsid python3 -m http.server 8127 --bind 127.0.0.1 --directory "$1" > "$2" 2>&1 < /dev/null &
	WK_HTTP=$!; sleep 1
	kill -0 $WK_HTTP 2>/dev/null || { echo "the server didn't start (8127 in use?)"; exit 1; }
}
wk_screen() {   # Xvfb :128, unless another program has it (then nothing is touched)
	local o; o=$(cat /tmp/.X128-lock 2>/dev/null | tr -dc 0-9)
	if [ -n "$o" ] && [ -d /proc/$o ]; then echo "display :128 is in use by another program (pid $o): not ours to use"; exit 1; fi
	rm -f /tmp/.X128-lock /tmp/.X11-unix/X128     # (left by a server that's gone)
	setsid Xvfb :128 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 < /dev/null &
	WK_X=$!; sleep 2
	export DISPLAY=:128
}
wk_browser() {   # URL LOG
	setsid dbus-run-session -- $W/build/browser/g4-browser "$1" > "$2" 2>&1 < /dev/null &
	WK_BROWSER=$!
}
wk_browser_stop() { group_stop $WK_BROWSER; WK_BROWSER=; }
