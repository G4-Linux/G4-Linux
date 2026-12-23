#!/bin/bash
# First paint and load of the launch page in G4 Linux's browser (the VM's WebKitGTK build),
# cold (a fresh profile) then warm, on a 1024x768 screen of its own: a test copy of
# site/tasman/public with timing-snippet.html added (never on the site), served on 8127.
#   bin/forge run site/tasman/tools/fcp-vm.sh [LABEL]
set -u
. "$(cd "$(dirname "$0")" && pwd)/webkit-screen.sh"
T=$W/fcp
rm -rf $T && mkdir -p $T/home && cp -a $SITE/public $T/www
python3 - "$T/www/index.html" "$SITE/tools/timing-snippet.html" <<'PY'
import sys
p, s = sys.argv[1], open(sys.argv[2]).read()
t = open(p).read(); open(p, "w").write(t.replace("</head>", s + "</head>", 1))
PY
wk_serve $T/www $T/http.log
wk_screen
export HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_CACHE_HOME=$T/home/.cache XDG_DATA_HOME=$T/home/.local/share
for run in first cold warm warm2; do
	port=8127; url="http://127.0.0.1:$port/?run=$run"
	wk_browser "$url" $T/browser-$run.log
	for i in $(seq 1 90); do grep -q "run%3D$run[&%]" $T/http.log && break; sleep 1; done
	wk_browser_stop; sleep 2
	# (cold: the same profile's cache emptied; first: also builds the blocker's lists)
	[ $run = first ] && rm -rf $HOME/.cache/g4-browser/WebKitCache $HOME/.local/share/g4-browser/WebKitCache 2>/dev/null
done
grep -o "GET /r?[^ &]*" $T/http.log | sed "s|GET /r?||" | python3 -c "
import sys, urllib.parse
for l in sys.stdin: print('${1:-}', urllib.parse.unquote(l.strip()))"
wk_stop
