#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The browser's blocker and per-site choices, checked in the forge VM (x86, its own
# WebKitGTK) against a local page:
#   bin/forge run scripts/tests/browser-blocker.sh
# 1. a third-party script and image from a blocked host don't load, the page's own do,
#    and a css-display-none rule hides its box; pages are asked for reduced motion;
# 2. "Turn off blocking for this site" (sites.ini blocking=false): everything loads;
# 3. "Request lighter version" (sites.ini lighter=true): the phone's User-Agent;
#    a site that has its visitors checked (cf-mitigated: challenge) gets the browser's own
#    name instead, once, and keeps it; one that only refuses (403) stays the lighter one;
# 4. lists compiled by another WebKit (the version byte changed): the browser copies them
#    to its cache, WebKit compiles them again from the rules inside, and they block.
# The lists live in a read-only folder, as /usr/share is. Prints PASS or FAIL lines.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
T=$(mktemp -d /tmp/browser-blocker.XXXXXX)
DISPLAY_NUM=${DISPLAY_NUM:-:157}
PORT=${PORT:-8765}
fail=0
trap 'kill $server $xvfb 2>/dev/null; chmod -R u+w $T; rm -rf $T' EXIT

mkdir -p $T/www
cat > $T/www/index.html <<EOF
<!doctype html><title>blocker test</title>
<script src="http://127.0.0.1:$PORT/own.js"></script>
<script src="http://localhost:$PORT/ad.js"></script>
<img src="http://localhost:$PORT/pixel.gif">
<p class="ad-slot">AD BOX</p>
<script>
window.onload = () => setTimeout(() => {
  const box = getComputedStyle(document.querySelector('.ad-slot')).display;
  const motion = matchMedia('(prefers-reduced-motion: reduce)').matches;
  fetch('/report?adbox=' + box + '&reduced=' + motion);
}, 500);
</script>
EOF
echo 'window.OWN = 1;' > $T/www/own.js; echo 'window.AD = 1;' > $T/www/ad.js; printf 'GIF89a' > $T/www/pixel.gif
# localhost is a third party to 127.0.0.1 (another registered name), like an ad server.
cat > $T/blocks.json <<'EOF'
[
{"trigger":{"url-filter":"^[^:]+://+([a-z0-9_-]+\\.)?localhost[/:]"},"action":{"type":"block"}},
{"trigger":{"url-filter":".*","load-type":["first-party"]},"action":{"type":"ignore-previous-rules"}}
]
EOF
echo '[{"trigger":{"url-filter":".*"},"action":{"type":"css-display-none","selector":".ad-slot"}}]' > $T/boxes.json
cat > $T/server.py <<'EOF'
import http.server, os, sys
os.chdir(sys.argv[1])
class H(http.server.SimpleHTTPRequestHandler):
    def log_message(self, fmt, *a):
        print(self.headers.get("Host"), self.path, "UA=" + self.headers.get("User-Agent", ""), flush=True)
    def do_GET(self):
        if self.path.startswith("/report"):
            self.send_response(204); self.end_headers(); self.log_message(""); return
        # a site that lets no phone in: with a check of its visitors, or with a plain refusal
        why = os.path.exists("check") and "check" or os.path.exists("refuse") and "refuse"
        if why and self.path == "/index.html" and "iPhone" in self.headers.get("User-Agent", ""):
            self.send_response(403)
            if why == "check": self.send_header("cf-mitigated", "challenge")
            self.send_header("Content-Type", "text/html"); self.end_headers()
            self.wfile.write(b"<title>Just a moment</title>"); return
        super().do_GET()
http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[2])), H).serve_forever()
EOF

cd "$ROOT/browser"
gcc -O2 -std=gnu11 -Wall -DFILTERS="\"$T/filters\"" -o $T/g4-browser g4-browser.c reader.c \
	$(pkg-config --cflags --libs webkit2gtk-4.1 gtk+-3.0 libsoup-3.0 libxml-2.0) -lm || exit 1
gcc -O2 -o $T/compile-blocklists compile-blocklists.c $(pkg-config --cflags --libs webkit2gtk-4.1) || exit 1
g++ -std=c++20 -O2 -o $T/join-blocklists join-blocklists.cc || exit 1
Xvfb $DISPLAY_NUM -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 & xvfb=$!
python3 $T/server.py $T/www $PORT > $T/server.log 2>&1 & server=$!
sleep 2

lists() {  # [stale]: compile the two lists into the read-only folder
	chmod -R u+w $T/filters 2>/dev/null; rm -rf $T/filters
	$T/compile-blocklists $T/filters $T/blocks.json $T/boxes.json > /dev/null || exit 1
	$T/join-blocklists $T/filters/ContentRuleList-* > /dev/null || exit 1
	printf 'blocks\nboxes\n' > $T/filters/lists; echo "# test" > $T/filters/SOURCES
	# Another WebKit's version number: WebKit then refuses the file as it is.
	[ "${1:-}" = stale ] && printf '\x14' | dd of=$T/filters/ContentRuleList-blocks bs=1 count=1 conv=notrunc 2>/dev/null
	chmod -R a-w $T/filters
}
run() {  # NAME SITES.INI [keep]: one start of the browser on the page
	[ "${3:-}" = keep ] || { chmod -R u+w $T/home 2>/dev/null; rm -rf $T/home; }
	mkdir -p $T/home/config/g4-browser $T/home/config/gtk-3.0
	printf "$2" > $T/home/config/g4-browser/sites.ini
	printf '[Settings]\ngtk-enable-animations = false\n' > $T/home/config/gtk-3.0/settings.ini   # as G4 Linux
	: > $T/server.log
	HOME=$T/home XDG_CONFIG_HOME=$T/home/config XDG_DATA_HOME=$T/home/data XDG_CACHE_HOME=$T/home/cache \
		DISPLAY=$DISPLAY_NUM NO_AT_BRIDGE=1 GIO_USE_VFS=local \
		timeout ${4:-12} dbus-run-session -- $T/g4-browser "http://127.0.0.1:$PORT/index.html" > $T/$1.log 2>&1
}
check() {  # NAME CONDITION-TEXT GREP-PATTERN [present|absent]
	if grep -a -q -- "$3" $T/server.log; then got=present; else got=absent; fi
	if [ "$got" = "${4:-present}" ]; then echo "PASS $1: $2"; else echo "FAIL $1: $2"; fail=1; fi
}

lists
run default ""
check default "the page's own script loads" "127.0.0.1:$PORT /own.js"
check default "the third-party script is blocked" "localhost:$PORT /ad.js" absent
check default "the third-party image is blocked" "localhost:$PORT /pixel.gif" absent
check default "the ad box is hidden" "adbox=none"
check default "pages are asked for reduced motion" "reduced=true"
run allow "[127.0.0.1]\nblocking=false\n"
check allow "with blocking off for the site, the third-party script loads" "localhost:$PORT /ad.js"
check allow "and the box shows" "adbox=block"
run lighter "[127.0.0.1]\nlighter=true\n"
check lighter "the lighter version asks as an iPhone" "/index.html UA=.*iPhone"
check lighter "and blocking stays on" "localhost:$PORT /ad.js" absent
times() { [ "$(grep -a -c -- "$2" $T/server.log)" = "$3" ] && echo "PASS $1: $4" || { echo "FAIL $1: $4 ($(grep -a -c -- "$2" $T/server.log) times, not $3)"; fail=1; }; }
touch $T/www/check
run checked "[127.0.0.1]\nlighter=true\n"
times checked "/index.html UA=.*iPhone" 1 "a site that checks its visitors is asked as an iPhone just once"
check checked "then with the browser's own name, and it lets the page in" "adbox=none"
grep -q lighter $T/home/config/g4-browser/sites.ini && { echo "FAIL checked: the choice is still on"; fail=1; } || echo "PASS checked: the choice is off"
rm $T/www/check; touch $T/www/refuse
run refused "[127.0.0.1]\nlighter=true\n"
times refused "/index.html UA=.*iPhone" 1 "a plain refusal is shown as it is"
grep -q lighter=true $T/home/config/g4-browser/sites.ini && echo "PASS refused: and the choice stays" || { echo "FAIL refused: the choice is gone"; fail=1; }
rm $T/www/refuse
lists stale
run stale "" "" 60
check stale "lists from another WebKit are compiled again and block" "localhost:$PORT /ad.js" absent
[ -f $T/home/cache/g4-browser/filters/stale ] && echo "PASS stale: noted, so the next start goes to the cache" \
	|| { echo "FAIL stale: no note in the cache"; fail=1; }
run stale-again "" keep
check stale-again "the next start blocks from the cache" "localhost:$PORT /ad.js" absent
exit $fail
