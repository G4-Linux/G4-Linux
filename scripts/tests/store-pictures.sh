#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The App Store's shelves and pictures by https, from a stand-in for g4linux.com on this machine: fetched
# once and kept, a page that's no picture not kept, old ones cleared away, an empty list not taken.
#   scripts/tests/store-pictures.sh     (in the VM; its files go in a new folder in ~/work, its screen is :248)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$HOME/work"
T=$(mktemp -d "$HOME/work/store-pictures.XXXXXX") || exit 1
D=${TEST_DISPLAY:-:248}; [ -e "/tmp/.X${D#:}-lock" ] && { echo "display $D is taken"; exit 1; }
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
pids=(); APP=; trap 'for p in $APP "${pids[@]}"; do kill "$p" 2> /dev/null; done' EXIT
cp -a "$S/shell" "$T/shell"; make -s -C "$T/shell" g4-store > "$T/build.log" 2>&1 || { cat "$T/build.log"; exit 1; }
mkdir -p "$T"/{bin,www/store-screens,db,home,run,data/shell}; chmod 700 "$T/run"; : > "$T/Packages"
cp "$S/shell/store.conf" "$T/data/shell/"
python3 -c 'import sys; from PIL import Image; [Image.new("RGB", (900, 600), c).save(f"{sys.argv[1]}/{c}.png") for c in ("red", "blue")]' "$T/www/store-screens"
echo '<html>Sign in to this Wi-Fi</html>' > "$T/www/store-screens/portal.png"
U=https://g4linux.com/store-screens
printf '[Store]\ncategories=Games\n\n[Try]\npackage=app-x/try\ncategory=Games\nblurb=A test.\nscreenshots=%s/red.png;%s/portal.png;%s/missing.png;%s/blue.png\n' $U $U $U $U > "$T/www/store-27.conf"
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$T/k.pem" -out "$T/c.pem" -days 2 -subj /CN=g4linux.com -addext subjectAltName=DNS:g4linux.com 2> /dev/null
cat > "$T/serve.py" <<'P'
import http.server, os, ssl, sys
t = sys.argv[1]
os.chdir(t + "/www")
class H(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *a): open(t + "/asked", "a").write(a[0] % a[1:] + "\n")
h = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); c.load_cert_chain(t + "/c.pem", t + "/k.pem")
h.socket = c.wrap_socket(h.socket, server_side=True)
open(t + "/port", "w").write(str(h.server_address[1])); h.serve_forever()
P
python3 -I "$T/serve.py" "$T" 2> /dev/null & pids+=($!)
Xvfb "$D" -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & pids+=($!); sleep 2
printf '#!/bin/bash\nexec /usr/bin/curl --connect-to ::127.0.0.1:%s --cacert %s "$@"\n' "$(cat "$T/port")" "$T/c.pem" > "$T/bin/curl"
printf '#!/bin/bash\nexit 0\n' > "$T/bin/g4"; chmod +x "$T"/bin/*
C="$T/home/.cache/g4linux"; mkdir -p "$C/store-screens"; touch -d '3 days ago' "$C/store-screens/0123456789abcdef0123456789abcdef01234567"
at() { printf %s "$U/$1.png" | sha1sum | cut -d' ' -f1; }
till() { local i; for i in $(seq 80); do eval "$1" && return 0; sleep .25; done; return 1; }
open_at() { [ -n "$APP" ] && { kill "$APP"; wait "$APP" 2> /dev/null; }
	env -u G4_STORE_OFFLINE -u DBUS_SESSION_BUS_ADDRESS PATH="$T/bin:/usr/bin:/bin" HOME="$T/home" XDG_CACHE_HOME="$T/home/.cache" XDG_RUNTIME_DIR="$T/run" DISPLAY=$D \
		NO_AT_BRIDGE=1 G4_STORE_DATA="$T/data" G4_STORE_PKGDB="$T/db" G4_STORE_INDEX="$T/Packages" G4_STORE_TIMING=1 "$T/shell/g4-store" --page "$1" > "$T/app.log" 2>&1 & APP=$!
	till 'grep -q shown $T/app.log'; }
open_at discover
ok "the website's newest list is taken" 'till "grep -q app-x/try $C/store.conf 2> /dev/null"'
ok "a picture nobody shows any more is cleared away" 'till "! [ -e $C/store-screens/0123456789abcdef0123456789abcdef01234567 ]"'
open_at app:app-x/try
ok "its pictures are fetched and kept" 'till "[ -s $C/store-screens/$(at red) ] && [ -s $C/store-screens/$(at blue) ]"'
till 'grep -q portal $T/asked && grep -q missing $T/asked'; sleep 1.5
ok "a page that's no picture, and one that's missing, aren't" '[ "$(ls $C/store-screens | wc -l)" = 2 ]'
n=$(grep -c "red.png" "$T/asked"); open_at app:app-x/try; sleep 2
ok "seen again, it isn't fetched again" '[ "$(grep -c red.png $T/asked)" = $n ]'
: > "$T/www/store-27.conf"; m=$(grep -c "GET /store-27.conf" "$T/asked"); open_at discover
till '[ "$(grep -c "GET /store-27.conf" $T/asked)" -gt $m ]'; sleep 1
ok "an empty list isn't taken: the shelves stay" 'grep -q app-x/try $C/store.conf && kill -0 $APP'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")   ($T)"; exit $((f > 0))
