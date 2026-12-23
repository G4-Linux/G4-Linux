#!/bin/bash
# A made-up magazine site for the Browser's screenshot, in the forge VM only:
# www.tramping.example (a reserved name: .example is never anyone's) pointed at this VM
# in /etc/hosts, served on port 80 from the sample home's Documents/coast-track.html.
#   bin/forge run site/tasman/tools/web-sample.sh start | stop
# (The server, root's for port 80, is stopped only by the pid kept as it started, while that pid is still
# it: never by name or pattern, as the forge VM is shared.)
set -u
T=${G4SITE_WORK:-$HOME/work/site27}      # (one server for every screen)
D=$T/web
P=$T/web.pid
SERVE="-m http.server 80 --bind 127.0.0.1 --directory $D"
up() { local p; p=$(cat $P 2>/dev/null); [ -n "$p" ] && cat /proc/$p/cmdline 2>/dev/null | tr '\0' ' ' | grep -qF -- "$SERVE"; }
case "${1:-start}" in
start)
	grep -q 'tramping.example' /etc/hosts || echo '127.0.0.1 tramping.example www.tramping.example' | sudo -n tee -a /etc/hosts > /dev/null
	mkdir -p $D && cp "$T/home/aroha/.web/coast-track.html" $D/coast-track.html
	up || sudo -n sh -c "python3 $SERVE > $T/web.log 2>&1 < /dev/null & echo \$! > $P"
	sleep 1; curl -s -o /dev/null -w "www.tramping.example: %{http_code}\n" http://www.tramping.example/coast-track.html ;;
stop)
	up && sudo -n kill "$(cat $P)"; sudo -n rm -f $P
	sudo -n sed -i '/tramping.example/d' /etc/hosts; echo stopped ;;
esac
