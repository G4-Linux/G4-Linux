#!/bin/bash
# The floating bar in G4 Linux's browser (the VM's WebKitGTK g4-browser): the page scrolled
# down a long way, then a picture of the window's top (out/site27/preview/webkit-nav.png).
set -u
. "$(dirname "$0")/repo.sh"; R=$REPO
. "$(cd "$(dirname "$0")" && pwd)/webkit-screen.sh"
T=$W/netcheck
mkdir -p $T/home
wk_serve $SITE/public $T/requests.log
wk_screen
export HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share
wk_browser http://127.0.0.1:8127/ $T/browser.log
sleep 18
xdotool mousemove 500 400 click 1; sleep 1
for i in $(seq 1 25); do xdotool key Page_Down; sleep .25; done; sleep 3
import -window root -crop 1024x260+0+0 $R/out/site27/preview/webkit-nav.png
wk_stop
echo done
