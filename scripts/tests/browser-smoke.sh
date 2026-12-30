#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Smoke test: build the browser natively, run it in Xvfb, screenshot the start page.
set -u
SRC="$1"; OUT="$2"
rm -rf /tmp/bt && mkdir -p /tmp/bt/home && cp -r "$SRC"/* /tmp/bt/ && cd /tmp/bt
make CFLAGS="-O2 -DFILTERS='\"/tmp/bt/filters\"' -DSTART_FILE='\"/tmp/bt/start.html\"'" >/dev/null 2>&1 || { echo "build failed"; exit 1; }
Xvfb :5 -screen 0 1024x768x24 >/dev/null 2>&1 & xpid=$!
sleep 2
DISPLAY=:5 HOME=/tmp/bt/home timeout 24 dbus-run-session ./g4-browser > /tmp/bt/run.log 2>&1 & bpid=$!      # (a message bus of its own)
sleep 20
DISPLAY=:5 import -window root "$OUT"
wait $bpid; kill $xpid 2>/dev/null
echo "--- browser output:"; tail -5 /tmp/bt/run.log
[ "$(identify -format %k "$OUT")" -gt 50 ] || { echo "nothing was drawn"; exit 1; }
