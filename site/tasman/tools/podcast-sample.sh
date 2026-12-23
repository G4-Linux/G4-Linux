#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The made-up podcasts' server for Podcasts' screenshots, in the forge VM only (sample-podcasts.py makes them):
#   site/tasman/tools/podcast-sample.sh start | where | stop        http://127.0.0.1:28799/
# (Stopped only by the pid kept as it started, while that pid is still it.)
set -u
D=${G4SITE_PODCASTS:-${G4SITE_WORK:-$HOME/work/site27}/podcasts}
PORT=28799
P=$D.pid
up() { local p; p=$(cat $P 2>/dev/null); [ -n "$p" ] && tr '\0' ' ' < /proc/$p/cmdline 2>/dev/null | grep -qF -- "http.server $PORT"; }
case "${1:-start}" in
start)
	[ -f $D/shows.opml ] || python3 "$(dirname "$0")/sample-podcasts.py" $D $PORT || exit 1
	up || { setsid python3 -m http.server $PORT --bind 127.0.0.1 --directory $D > $D.log 2>&1 < /dev/null & echo $! > $P; sleep 1; }
	curl -s -o /dev/null -w "podcasts: %{http_code}\n" http://127.0.0.1:$PORT/shows.opml ;;
where) echo $D ;;
stop) up && kill "$(cat $P)"; rm -f $P; echo stopped ;;
esac
