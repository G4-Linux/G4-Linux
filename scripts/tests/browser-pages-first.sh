#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# When the memory is all used, does a page go, and nothing else? Runs INSIDE an emulated Mac with its
# desktop, as root: it has the kernel end the program it would end first (SysRq f, as if there were no
# memory left), so never on a Mac somebody uses.
#
#   browser-pages-first.sh [BROWSER]     default /usr/bin/g4-browser; a new profile each time
#   (the first page it opens is the one in front; the window has that one's name)
#   FILL=1 browser-pages-first.sh ...    and then a page that really fills the memory, until it's ended (minutes)
#
# Checked: each page's process is marked to go first; the largest page is the one that goes, and even a
# small one before a larger program of another kind, which may hold unsaved work; its window says that it
# needed too much memory and offers to load it again; the desktop's own programs, X and the Browser are the
# same processes as before.
set -u
B=${1:-/usr/bin/g4-browser}; T=$(mktemp -d /tmp/pages-first.XXXXXX); bad=0
N=$(basename "$B" | cut -c1-15)     # (the kernel keeps 15 letters of a program's name)
say() { echo "$1: $2"; [ "$1" = ok ] || bad=$((bad + 1)); }
S=$(pgrep -x g4-shell | head -1); [ -n "$S" ] || { echo "no desktop here"; exit 2; }
U=$(stat -c %U "/proc/$S"); chown "$U" "$T"; chmod 755 "$T"
mapfile -t E < <(tr '\0' '\n' < "/proc/$S/environ" | grep -E '^(DISPLAY|XAUTHORITY|HOME|XDG_[A-Z_]*|DBUS_SESSION_BUS_ADDRESS|LANG|PATH)=')
as() { runuser -u "$U" -- env "${E[@]}" "$@"; }
pages() { pgrep -x WebKitWebProces; }
parts() { for n in X Xorg g4-shell g4-wm g4-session "$N" WebKitNetworkPr; do pgrep -x "$n" | sed "s/^/$n /"; done; }
titles() { for w in $(as xprop -root _NET_CLIENT_LIST | grep -o '0x[0-9a-f]*'); do as xprop -id "$w" _NET_WM_NAME | cut -d'"' -f2; done; }
until_true() { local n=$1; shift; while ! "$@"; do n=$((n - 1)); [ $n -gt 0 ] || return 1; sleep 1; done; }
as test -x "$B" || { echo "$U can't run $B"; exit 2; }
[ -z "$(pages)" ] || { echo "a page is open already: close the Browser and Mail first"; exit 2; }

cat > "$T/small.html" <<'H'
<!DOCTYPE html><meta charset=utf-8><title>small page</title><h1>Small</h1>
H
cat > "$T/large.html" <<'H'
<!DOCTYPE html><meta charset=utf-8><title>large page, filling</title><h1>Large</h1><script>
var keep = [], most = 8, i = 0;
(function more() {
	for (var j = 0; j < 20000; j++) keep.push({ n: j, name: "item " + (j + i * 20000), at: [j, i] });
	if (++i < most) setTimeout(more, 50); else document.title = "large page, full";
})();
</script>
H
sed "s/most = 8/most = 100000/" "$T/large.html" > "$T/fill.html"     # (never full)
as env XDG_CONFIG_HOME="$T/c" XDG_DATA_HOME="$T/d" XDG_CACHE_HOME="$T/k" "$B" "file://$T/large.html" "file://$T/small.html" > "$T/log" 2>&1 &
two() { [ "$(pages | wc -l)" -ge 2 ]; }; full() { titles | grep -q 'large page, full'; }
until_true 240 two || say BAD "two pages should have two processes: $(pages | wc -l)"
marked() { local p n=0; for p in $(pages); do [ "$(cat "/proc/$p/oom_score_adj" 2>/dev/null)" = 900 ] || return 1; n=$((n + 1)); done; [ $n -ge 2 ]; }
if until_true 90 marked; then say ok "every page is marked to go first"; else say BAD "not marked: $(for p in $(pages); do cat "/proc/$p/oom_score_adj"; done | tr '\n' ' ')"; fi
for p in $(pgrep -x "$N") $(pgrep -x WebKitNetworkPr) "$S"; do [ "$(cat "/proc/$p/oom_score_adj")" = 0 ] || say BAD "$(cat "/proc/$p/comm") is marked too"; done
until_true 240 full || titles
largest=$(for p in $(pages); do echo "$(awk '/^VmRSS/ {print $2}' "/proc/$p/status") $p"; done | sort -rn | awk 'NR == 1 {print $2}')
parts > "$T/before"

ended() { # ended WHAT: the page has gone, the notice is there, everything else is as it was
	local note='This page stopped working'
	noted() { titles | grep -q "$note"; }
	until_true 120 noted && say ok "$1: the window says \"$note\"" || say BAD "$1: no notice; the windows are: $(titles | tr '\n' ';')"
	parts > "$T/after"
	if cmp -s "$T/before" "$T/after"; then say ok "$1: the desktop, X and the Browser are the same processes as before"; else say BAD "$1: not the same processes: $(diff "$T/before" "$T/after" | tr '\n' ' ')"; fi
}
gone() { ! kill -0 "$1" 2>/dev/null; }
echo f > /proc/sysrq-trigger
if until_true 30 gone "$largest"; then say ok "the kernel ended the larger of the two pages"; else say BAD "the larger page is still there"; fi
dmesg | grep -E 'Killed process|Out of memory' | tail -1
ended "forced"
# once more, with small pages and a program of the same person's that's larger than all of them (unsaved work, say)
as sh -c '{ head -c 150000000 /dev/zero; sleep 900; } | tail > /dev/null' & sleep 30; work=$(pgrep -x -o tail); [ -n "$work" ] || say BAD "no large program"
sleep 10; k=$(dmesg | grep -c 'Killed process'); parts > "$T/before"; until_true 90 marked
echo f > /proc/sysrq-trigger; killed() { [ "$(dmesg | grep -c 'Killed process')" -gt "$k" ]; }
until_true 30 killed; sleep 5; last=$(dmesg | grep 'Killed process' | tail -1); echo "$last"
case $last in *"(WebKitWebProces)"*) say ok "small pages: a page went" ;; *) say BAD "small pages: something else than a page went" ;; esac
kill -0 "$work" 2>/dev/null && say ok "small pages: the larger program with the work lives" || say BAD "small pages: the larger program with the work was ended"
kill "$work" 2>/dev/null
parts > "$T/after"; cmp -s "$T/before" "$T/after" && say ok "small pages: the desktop, X and the Browser are the same processes as before" || say BAD "small pages: not the same processes: $(diff "$T/before" "$T/after" | tr '\n' ' ')"
if [ -n "${FILL:-}" ]; then
	k=$(awk '/^oom_kill / {print $2}' /proc/vmstat); parts > "$T/before"; t=$(date +%s)
	as env XDG_CONFIG_HOME="$T/c" XDG_DATA_HOME="$T/d" XDG_CACHE_HOME="$T/k" "$B" "file://$T/fill.html" >> "$T/log" 2>&1
	more() { [ "$(awk '/^oom_kill / {print $2}' /proc/vmstat)" -gt "$k" ]; }
	if until_true 1800 more; then say ok "filled: the kernel ended something after $(($(date +%s) - t)) s"; else say BAD "filled: nothing was ended in half an hour"; fi
	dmesg | grep -E 'Killed process|Out of memory' | tail -1
	ended "filled"
fi
[ -n "${KEEP:-}" ] || { kill $(pgrep -x "$N"); sleep 2; rm -rf "$T"; }
echo "$bad faults"; exit $((bad > 0))
