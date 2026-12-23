#!/bin/bash
# Which pictures G4 Linux's browser (WebKitGTK, the VM's build of g4-browser) fetches from
# the launch page: a logging server for site/tasman/public on 127.0.0.1:8127, the browser on
# a screen of its own (Xvfb :128), the page scrolled to its end, then the server's log.
set -u
. "$(cd "$(dirname "$0")" && pwd)/webkit-screen.sh"
T=$W/netcheck
mkdir -p $T && rm -f $T/requests.log
wk_serve $SITE/public $T/requests.log
wk_screen
export HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share
mkdir -p $HOME
wk_browser http://127.0.0.1:8127/ $T/browser.log
sleep 20
xdotool mousemove 500 400 click 1; sleep 1
for i in $(seq 1 160); do xdotool key Page_Down; sleep 0.3; done
sleep 8
echo "pictures fetched: $(grep -c 'GET /a/img/' $T/requests.log)"
echo "dark ones: $(grep -o 'GET /a/img/[^ ]*-dark-[^ ]*' $T/requests.log | sed 's|GET /a/img/||' | tr '\n' ' ')"
echo "first 6 requests:"; grep -o 'GET [^ ]*' $T/requests.log | head -6
wk_stop
