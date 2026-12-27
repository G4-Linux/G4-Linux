#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A program that's open already comes to the front when it's opened again from another one (a link, "Open" in the App
# Store): libg4-appearance with G4 Linux's window manager, by real clicks in the forge VM (half a minute):
#   bin/forge run scripts/tests/opened-again.sh [MODULE.c]          (SAN=1: with the sanitizers; MODULE.c: another one)
# And one that asks by itself still stays behind, and so does one that's told of something and doesn't ask.
cd "$(dirname "$0")/../.." || exit 2
T=$(mktemp -d "${TMPDIR:-/var/tmp}/opened-again.XXXXXX") || exit 2; P="$(pkg-config --cflags --libs gtk+-3.0)"; S=; PRE=; fails=0; pids=
[ -n "${SAN:-}" ] && { S="-fsanitize=address,undefined -fno-omit-frame-pointer"; export ASAN_OPTIONS=detect_leaks=0; PRE=$(gcc -print-file-name=libasan.so); }
cleanup() { for p in $pids; do kill $p 2>/dev/null; done; rm -rf "${T:?}"; }
trap cleanup EXIT
gcc -O1 -g -Wall -Wextra $S -fPIC -shared -o $T/libg4-appearance.so "${1:-apps/settings/appearance-module.c}" $P && gcc -O1 -g -Wall $S -o $T/app scripts/tests/opened-again.c $P || exit 2
cp -r apps/wm $T/wm && make -s -j2 -C $T/wm CFLAGS=-O1 g4-wm > $T/make 2>&1 || { tail -5 $T/make; exit 2; }
Xvfb -displayfd 3 -screen 0 1000x700x24 -nolisten tcp -noreset 3> $T/display > /dev/null 2>&1 & pids="$pids $!"
for i in $(seq 100); do [ -s $T/display ] && break; sleep .2; done; n=$(cat $T/display); [ -n "$n" ] || { echo "Xvfb didn't start"; exit 2; }
mkdir -m 700 $T/runtime; export DISPLAY=:$n HOME=$T XDG_CONFIG_HOME=$T XDG_CACHE_HOME=$T XDG_RUNTIME_DIR=$T/runtime NO_AT_BRIDGE=1 GIO_USE_VFS=local
echo "<busconfig><type>session</type><listen>unix:path=$T/runtime/bus</listen><policy context='default'><allow send_destination='*' eavesdrop='true'/><allow eavesdrop='true'/><allow own='*'/></policy></busconfig>" > $T/bus.conf
dbus-daemon --config-file=$T/bus.conf --nofork --nopidfile > /dev/null 2>&1 & pids="$pids $!"; export DBUS_SESSION_BUS_ADDRESS=unix:path=$T/runtime/bus
for i in $(seq 150); do [ -S $T/runtime/bus ] && break; sleep .2; done
timeout 20 gdbus call --session --dest org.freedesktop.DBus --object-path / --method org.freedesktop.DBus.GetId > /dev/null || { echo "the bus doesn't answer"; exit 2; }
$T/wm/g4-wm > $T/wm.log 2>&1 & pids="$pids $!"; for i in $(seq 150); do xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q window && break; sleep .2; done; : > $T/out
export GTK_MODULES=$T/libg4-appearance.so
run() { ln -sf app $T/$1; GO=$T/go LD_PRELOAD=$PRE $T/$1 "$@" >> $T/out 2>> $T/err & }
# (each under its own name: the window manager takes windows of one class for one program's)
window() { xdotool search --onlyvisible --name "^$1\$" 2>/dev/null | tail -1; }
front() { xdotool getwindowname "$(xdotool getactivewindow 2>/dev/null)" 2>/dev/null; }
said() { local i; for i in $(seq 300); do grep -q "^$1\$" $T/out && return; sleep .2; done; echo "FAIL never said: $1"; fails=$((fails+1)); }     # (a busy machine takes its time)
is() { local g i; for i in $(seq 150); do g=$(front); [ "$g" = "$2" ] && break; sleep .2; done; [ "$g" = "$2" ] && echo "ok   $1" || { echo "FAIL $1: in front is [$g]"; fails=$((fails+1)); }; }
click() { xdotool mousemove --window "$(window "$1")" 20 180 click 1; is "$2" "$1"; }     # (the person clicks in it)
run desk activate; pids="$pids $!"; said "desk starts"; is "the program the person works in" desk
xdotool windowmove "$(window desk)" 30 440; sleep 1     # (beside the others, which come in the middle)
for way in activate open command; do
	run $way $way; pids="$pids $!"; said "$way starts"; is "$way: started, it's in front" $way
	click desk "$way: a click, and the other one is"; sleep .5
	if [ $way = activate ]; then run $way $way; else run $way $way /etc/hosts; fi; said "$way again"; is "$way: opened again, it comes forward" $way
done
run quiet quiet; pids="$pids $!"; said "quiet starts"; is "quiet: started" quiet; click desk "quiet: a click in the other"; run quiet quiet; said "quiet again"; sleep 2
is "quiet: told, but it didn't ask: it stays behind" desk
run pushy pushy; pids="$pids $!"; said "pushy starts"; is "pushy: started" pushy; click desk "pushy: a click in the other"; echo > $T/go; said "pushy asks"; sleep 2; is "pushy: it asks by itself: it stays behind" desk
[ "$(grep -c again $T/out)" = 4 ] || { echo "FAIL told $(grep -c again $T/out) times, not 4"; fails=$((fails+1)); }
grep -E 'CRITICAL|WARNING|Sanitizer|runtime error' $T/err | head -5 | grep . && fails=$((fails+1))
echo "$fails failed"; [ $fails = 0 ]
