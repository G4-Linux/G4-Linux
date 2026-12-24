#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A right-click in the Browser opens its menu and leaves the Browser running: on a link, a picture, a text field and
# the bare page; and "Open Link in Reader", our own item, is there and does it. Built here, on the VM's WebKitGTK 4.1.
#   bin/forge run scripts/tests/browser-right-click.sh [TREE]      (default: this one; an older one, to see it fail)
# Prints PASS or FAIL lines; exit status 1 on any FAIL. G4_KEEP=1 keeps the folder, with a picture of each menu.
set -u
ROOT=$(cd "${1:-$(dirname "$0")/../..}" && pwd)
T=$(mktemp -d /var/tmp/browser-right-click.XXXXXX); fail=0 app='' xvfb='' server=''
D=:$((200 + $$ % 700)); PORT=$((20000 + $$ % 20000))
stop() { [ -n "$app" ] && kill -- "-$app" 2>/dev/null && sleep 1; [ -n "$app" ] && kill -9 -- "-$app" 2>/dev/null; app=''; }
trap 'stop; kill $server $xvfb 2>/dev/null; [ -n "${G4_KEEP:-}" ] && echo "kept: $T" || rm -rf "${T:?}"' EXIT
check() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1 (got '$2', wanted '$3')"; fail=1; fi; }

mkdir -p "$T/www"
{
	echo '<!doctype html><html><head><meta charset="utf-8"><title>Right-click</title><style>body{margin:0;font:20px sans-serif}'
	echo 'a,img,input{position:absolute;left:40px;width:300px;height:60px;display:block}</style></head><body style="height:600px">'
	echo '<a style="top:40px;background:#cde" href="/story.html">A story</a><img style="top:140px" src="/p.svg"><input style="top:240px" value="words">'
	echo '</body></html>'
} > "$T/www/index.html"
echo '<svg xmlns="http://www.w3.org/2000/svg" width="300" height="60"><rect width="300" height="60" fill="teal"/></svg>' > "$T/www/p.svg"
{
	echo '<!doctype html><html><head><meta charset="utf-8"><title>The kauri - Test News</title><meta property="og:type" content="article"></head><body><article><h1>The kauri</h1>'
	for i in 1 2 3 4 5 6 7 8; do echo "<p>Paragraph $i of the story: the kauri, the great forest giants of the north, are dying of a disease in the soil, and the rangers who look after them say that walkers' boots, which carry the soil from one tree to the next, are most of what can be done something about.</p>"; done
	echo '</article></body></html>'
} > "$T/www/story.html"

cd "$ROOT/browser" && gcc -O1 -std=gnu11 -Wall -DFILTERS="\"$T/no-filters\"" -o "$T/g4-browser" g4-browser.c reader.c \
	$(pkg-config --cflags --libs webkit2gtk-4.1 gtk+-3.0 libsoup-3.0 libxml-2.0) -lm > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
Xvfb "$D" -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & xvfb=$!
(cd "$T/www" && exec python3 -m http.server "$PORT" --bind 127.0.0.1) > "$T/server.log" 2>&1 & server=$!
export DISPLAY=$D NO_AT_BRIDGE=1 GIO_USE_VFS=local
for _ in $(seq 50); do xdotool getmouselocation > /dev/null 2>&1 && break; sleep 0.1; done

window() { xdotool search --onlyvisible --class g4-browser 2>/dev/null | while read -r w; do
	xwininfo -id "$w" 2>/dev/null | grep -q "Override Redirect State: $1" && echo "$w" && break; done; }
title() { local w; w=$(window no); [ -n "$w" ] && xdotool getwindowname "$w"; }
await() { local n; for n in $(seq "$1"); do [ "$("${@:3}")" = "$2" ] && break; sleep 0.25; done; }
start() {
	stop; rm -rf "${T:?}/home"; mkdir -p "$T/home/config"
	HOME=$T/home XDG_CONFIG_HOME=$T/home/config XDG_DATA_HOME=$T/home/data XDG_CACHE_HOME=$T/home/cache \
		setsid dbus-run-session -- "$T/g4-browser" "http://127.0.0.1:$PORT/" > "$T/browser.log" 2>&1 & app=$!
	await 120 Right-click title; sleep 1.5
	# where the page begins: the first row of the link's own colour, #cde
	import -window root "$T/start.png"; Y=$(python3 -c "
from PIL import Image
p = Image.open('$T/start.png').convert('RGB')
print(next((y for y in range(p.height) if p.getpixel((330, y)) == (0xcc, 0xdd, 0xee)), 0) - 40)")
}
click() { xdotool mousemove 330 "$((Y + $1))" click 3; for _ in $(seq 24); do [ -n "$(window yes)" ] && break; [ -n "$(title)" ] || break; sleep 0.25; done; sleep 0.4; import -window root "$T/menu-$1.png"; }

for at in "70 a link" "170 a picture" "270 a text field" "450 the bare page"; do
	[ -n "$app" ] && [ -n "$(title)" ] || start
	click "${at%% *}"
	check "a right-click on ${at#* } opens a menu" "$([ -n "$(window yes)" ] && echo menu)" menu
	xdotool key Escape; sleep 0.6
	check "   and the Browser goes on" "$(title)" Right-click
done
[ -n "$(title)" ] || start
click 70; xdotool key Down Down Return; await 40 "The kauri" title
check "Open Link in Reader opens the story in Reader" "$(title)" "The kauri"
echo "== $([ $fail = 0 ] && echo passed || echo failed)"
exit $fail
