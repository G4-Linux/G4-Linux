# SPDX-License-Identifier: GPL-2.0-or-later
# shellcheck shell=bash
# The window manager of the tests that draw on a screen of their own, for them to source:
# always this tree's, never one an earlier run left (it would hide a mistake made since).
#   build_wm DIR     build apps/wm in DIR, from an empty folder; "build failed" (and 1) if it doesn't
#   old_wm_out DIR   stop DIR's on $DISPLAY if it was started before the last build_wm
build_wm() {
	rm -rf "${1:?}" && mkdir -p "$1" && cp -a "$REPO/apps/wm/." "$1/" || { echo "build failed: g4-wm"; return 1; }
	(cd "$1" && make -s clean > /dev/null 2>&1; rm -f g4-wm; make -s CFLAGS="-O1" > build.log 2>&1)
	[ -x "$1/g4-wm" ] && return 0
	grep -E 'error|Error' "$1/build.log" | head -5
	echo "build failed: g4-wm ($1/build.log)"
	return 1
}
old_wm_out() {
	local p
	for p in $(pgrep -f "^$1/g4-wm"); do
		tr '\0' '\n' < "/proc/$p/environ" 2>/dev/null | grep -qx "DISPLAY=$DISPLAY" || continue
		[ "/proc/$p/exe" -ef "$1/g4-wm" ] && continue     # (the program as last built)
		kill "$p"
		for _ in 1 2 3 4 5 6 7 8 9 10; do kill -0 "$p" 2>/dev/null || break; sleep .1; done
		xprop -root -remove _NET_SUPPORTING_WM_CHECK 2>/dev/null
	done
}
