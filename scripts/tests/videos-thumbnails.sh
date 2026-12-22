#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Videos' thumbnails are made without anyone asking, as soon as the library shows. So a file that's only called a video, and has
# addresses inside (a playlist, a stream's list, an edit list), mustn't make them ask the Internet for anything. The server here
# is on 127.0.0.1, and writes down what it's asked for. A real video still has its thumbnail, its length and its size; so has
# one the helper was held up on, wherever that was, and one that's cut short.
#   scripts/tests/videos-thumbnails.sh       (in the VM: it needs libmpv and ffmpeg, no screen; a minute)
set -u
S=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d "${TMPDIR:-/var/tmp}/videos-thumbnails.XXXXXX") || exit 1; P= H=; bad=0
trap '[ -z "$P" ] || kill "$P" 2> /dev/null; [ -z "$H" ] || kill -9 "$H" 2> /dev/null; rm -rf "${T:?}"' EXIT
check() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; bad=1; fi; }
export HOME="$T/home" TMPDIR="$T" DBUS_SESSION_BUS_ADDRESS=disabled:; mkdir -p "$T/home/Videos"
unset DISPLAY WAYLAND_DISPLAY XDG_CACHE_HOME XDG_CONFIG_HOME XDG_DATA_HOME XDG_VIDEOS_DIR
cp -r "$S/apps/videos" "$T/videos"; make -s -C "$T/videos" clean; make -s -j3 -C "$T/videos" > "$T/build.log" 2>&1 || { tail "$T/build.log"; exit 1; }
cat > "$T/serve.py" <<'P'
import http.server, os, sys
class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        with open(sys.argv[2], "a") as f: f.write(self.path + " ")
        self.send_error(404)
    do_HEAD = do_GET
    def log_message(self, *a): pass
s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
open(sys.argv[1] + ".new", "w").write(str(s.server_port)); os.rename(sys.argv[1] + ".new", sys.argv[1])
s.serve_forever()
P
python3 -I "$T/serve.py" "$T/port" "$T/asked" & P=$!
for i in $(seq 100); do [ -s "$T/port" ] && break; sleep .1; done
U="http://127.0.0.1:$(cat "$T/port")"; cd "$T/home/Videos" || exit 1
python3 -I -c 'import sys, urllib.request, urllib.error
try: urllib.request.urlopen(sys.argv[1] + "/hello")
except urllib.error.HTTPError: pass' "$U"
check "the server is there, and writes down what it's asked for" '[ "$(cat "$T/asked")" = "/hello " ]'
printf '#EXTM3U\n%s/one.mp4\n' "$U" > "a playlist.mp4"
printf '[playlist]\nNumberOfEntries=1\nFile1=%s/one.mp4\n' "$U" > "another kind of playlist.mp4"
printf '#EXTM3U\n#EXT-X-TARGETDURATION:10\n#EXT-X-MEDIA-SEQUENCE:0\n#EXTINF:10,\n%s/one.ts\n#EXT-X-ENDLIST\n' "$U" > "a stream's list.mp4"
printf '# mpv EDL v0\n%s/one.mp4\n' "$U" > "an edit list.mp4"
for f in *.mp4; do
	rm -f "$T/asked"; timeout 100 "$T/videos/g4-videos" --thumbnail "$PWD/$f" "$T/out.png" 256 > "$T/said" 2>&1; r=$?
	check "$f that's called a video: nobody is asked for anything ($(cat "$T/asked" 2> /dev/null || echo "nothing asked"), exit $r)" '[ ! -e "$T/asked" ] && [ $r != 124 ] && [ ! -e "$T/out.png" ]'
done
ffmpeg -v error -f lavfi -i testsrc=duration=12:size=320x240:rate=10 -c:v mpeg4 real.mp4 < /dev/null || exit 1
said=$(timeout 100 "$T/videos/g4-videos" --thumbnail "$PWD/real.mp4" "$T/out.png" 256)
check "a real video: its length and size ($said), and a thumbnail" '[ "$said" = "12.000 320 240 0" ] && [ "$(head -c 4 "$T/out.png" | tail -c 3)" = PNG ]'
# Slow isn't the same as no picture: the helper held up for 16 s, with the video open.
for i in 1 2 3 4 5; do
	rm -f "$T/out.png"; "$T/videos/g4-videos" --thumbnail "$PWD/real.mp4" "$T/out.png" 256 > "$T/said" 2>&1 & H=$!; held=no
	while [ -d "/proc/$H" ] && [ $held = no ]; do ls -l "/proc/$H/fd" 2> /dev/null | grep -q -- "-> $PWD/real.mp4" && kill -STOP "$H" && held=yes; sleep .01; done
	[ $held = yes ] && { sleep 16; kill -CONT "$H"; }
	wait "$H"; r=$?; H=; [ $held = yes ] && break
done
check "held up for 16 s, the video open (held: $held): a thumbnail all the same (exit $r)" '[ $held = yes ] && [ $r = 0 ] && [ -s "$T/out.png" ]'
# ...and held up just as mpv has its picture ready, which it only says once: "late" keeps the helper waiting right there.
cat > "$T/late.c" <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <mpv/client.h>
#include <unistd.h>
mpv_event *mpv_wait_event(mpv_handle *m, double t)
{
	mpv_event *(*real)(mpv_handle *, double) = (mpv_event *(*)(mpv_handle *, double))dlsym(RTLD_NEXT, "mpv_wait_event");
	mpv_event *e = real(m, t);
	if (e->event_id == MPV_EVENT_PLAYBACK_RESTART) {
		sleep(2);
		(void)!write(2, "late\n", 5);
	}
	return e;
}
C
cc -shared -fPIC -o "$T/late.so" "$T/late.c" -ldl || exit 1; rm -f "$T/out.png"
LD_PRELOAD="$T/late.so" timeout 100 "$T/videos/g4-videos" --thumbnail "$PWD/real.mp4" "$T/out.png" 256 > "$T/said" 2>&1; r=$?
check "held up for 2 s as the picture is ready ($(grep -c late "$T/said") time): a thumbnail all the same (exit $r)" 'grep -q late "$T/said" && [ $r = 0 ] && [ -s "$T/out.png" ]'
# A recording cut short: the one whole picture it has is its first.
ffmpeg -v error -f lavfi -i testsrc2=duration=20:size=640x360:rate=25 -f lavfi -i sine=duration=20 -c:v libx264 -pix_fmt yuv420p -c:a aac whole.ts < /dev/null || exit 1
head -c $(($(stat -c %s whole.ts) / 20)) whole.ts > "cut short.ts"; rm -f "$T/out.png"
said=$(timeout 100 "$T/videos/g4-videos" --thumbnail "$PWD/cut short.ts" "$T/out.png" 256)
check "a recording cut short: its first picture ($said)" '[ -s "$T/out.png" ]'
[ $bad = 0 ] && echo "videos-thumbnails: all passed" || echo "videos-thumbnails: FAILED"
exit $bad
