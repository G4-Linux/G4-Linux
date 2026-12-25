#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A lock screen that hangs for good (every one that's started, however often): the plain text one
# ends up there and stays, the password always unlocks, also while it still hangs, and the desktop
# (all in one colour here) is never on the screen in between. Two kinds: one that shows black, says
# it's ready and never answers again, and one that never says it's ready.
# In the forge VM, on a private Xvfb. Takes about four minutes.
#   scripts/tests/lock-hung.sh [LOCKDIR]      (default apps/lock; an older copy, to see it fail)
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
if [ "$1" != --in ]; then
	cd "$(dirname "$0")/../.." || exit 2
	exec unshare --user --map-current-user --fork --pid --kill-child --mount-proc bash scripts/tests/lock-hung.sh --in "$(realpath "${1:-apps/lock}")"
fi
T=$(mktemp -d /var/tmp/lock-hung.XXXXXX); X=; L=; W=; fail=0
trap 'kill $W $X 2>/dev/null; rm -rf --one-file-system "${T:?}"' EXIT        # (the others end with this one: process 1 of its own)
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mkdir -p "$T"/{home/.config/g4linux,run,fb}; chmod 700 "$T/run"; printf 'display-sleep=0\nscreen-saver=0\nrequire-password=0\n' > "$T/home/.config/g4linux/lock"
cp -r "$2" "$T/lock"
{ make -C "$T/lock" clean; make -C "$T/lock" -j2 LIBEXECDIR="$T/lock" SAVERDIR="$T/lock/savers" g4-lock; } > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
printf '#!/bin/sh\n[ "$(cat)" = right ] && { echo ok; exit 0; }\necho fail; exit 1\n' > "$T/lock/g4-lock-auth"; chmod +x "$T/lock/g4-lock-auth"
cat > "$T/ui.c" <<'C'
/* The lock screen that hangs: argument 0 says which. It counts the times it was started. */
#include <X11/Xlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
int main(int c, char **v)
{
	Display *d = XOpenDisplay(0); Window w; FILE *f = fopen(COUNT, "a"); if (!d || c < 3) return 1;
	fputs("x\n", f); fclose(f);
	if (READY) { w = XCreateSimpleWindow(d, strtoul(v[2], 0, 0), 0, 0, 1024, 768, 0, 0, 0); XSync(d, 0); printf("ready 0x%lx\n", w); fflush(stdout); }
	for (;;) pause();
}
C
cat > "$T/keys.c" <<'C'
/* The keys of a word and Return, from the X server's own keyboard device (what a person types). */
#include <X11/Xlib.h>
#include <X11/extensions/XInput.h>
#include <X11/extensions/XTest.h>
#include <string.h>
#include <unistd.h>
int main(int c, char **v)
{
	Display *d = XOpenDisplay(0); int n; XDevice *k = 0; XDeviceInfo *l = XListInputDevices(d, &n);
	for (int i = 0; i < n; i++) if (!strcmp(l[i].name, "Xvfb keyboard") || !strcmp(l[i].name, "Xvfb virtual keyboard")) k = XOpenDevice(d, l[i].id);
	if (!k || c < 2) return 2;
	for (char *p = v[1];; p++) {
		KeyCode q = XKeysymToKeycode(d, *p ? (KeySym)*p : 0xff0d);
		for (int down = 1; down >= 0; down--) { XTestFakeDeviceKeyEvent(d, k, q, down, 0, 0, 0); XSync(d, 0); usleep(20000); }
		if (!*p) return 0;
	}
}
C
gcc -DCOUNT="\"$T/count\"" -DREADY=1 -o "$T/black" "$T/ui.c" -lX11 && gcc -DCOUNT="\"$T/count\"" -DREADY=0 -o "$T/mute" "$T/ui.c" -lX11 && gcc -o "$T/keys" "$T/keys.c" -lX11 -lXi -lXtst || exit 2
Xvfb -displayfd 3 -screen 0 1024x768x24 -fbdir "$T/fb" -nolisten tcp -noreset -ac > /dev/null 2>&1 3> "$T/display" & X=$!
for i in $(seq 100); do [ -s "$T/display" ] && break; sleep 0.1; done; export DISPLAY=:$(cat "$T/display") HOME=$T/home XDG_RUNTIME_DIR=$T/run LANG=C.UTF-8; unset XDG_CONFIG_HOME
for i in $(seq 100); do xset q > /dev/null 2>&1 && break; sleep 0.1; done; xsetroot -solid '#ff00ff'; xset r off
# What's on the screen, read from the server's memory: the desktop, black alone, or something written on black.
cat > "$T/see.py" <<'P'
import sys, time
def look():
    b = open(sys.argv[1], "rb").read()[-1024 * 768 * 4:]; c = {b[i:i + 3] for i in range(0, len(b), 4)}
    return "desktop" if b"\xff\x00\xff" in c else "black" if len(c) == 1 else "words"
if len(sys.argv) == 2: print(look()); sys.exit()
while True:
    if look() == "desktop": open(sys.argv[2], "a").write("%.1f\n" % time.monotonic())
    time.sleep(0.1)
P
F=$T/fb/Xvfb_screen0; see() { python3 "$T/see.py" "$F"; }
state() { "$T/lock/g4-lock" --status; }; ui() { pgrep -x g4-lock-ui | wc -l; }; count() { wc -l < "$T/count"; }
soon() { local i; for i in $(seq "${3:-15}"); do [ "$(eval "$1")" = "$2" ] && break; sleep 1; done; eval "$1"; }
watch() { : > "$T/seen"; python3 "$T/see.py" "$F" "$T/seen" & W=$!; sleep 1; }
unwatched() { kill -0 $W || ok "somebody looked all the time" no yes; kill $W; wait $W 2>/dev/null; ok "nothing of the desktop was seen" "$(wc -l < "$T/seen")" 0; }
lock() { : > "$T/count"; "$T/lock/g4-lock" --now > /dev/null 2>&1; ok "locked" "$(soon state locked)" locked; sleep 1; watch; }
types() { "$T/keys" wrong; sleep 2; ok "another word doesn't unlock" "$(state)" locked; unwatched; "$T/keys" right; ok "the password unlocks" "$(soon state unlocked)" unlocked; ok "and the desktop is there" "$(soon see desktop)" desktop; }

ok "the desktop is seen before" "$(see)" desktop
"$T/lock/g4-lock" --session > "$T/log" 2>&1 & L=$!; sleep 1
echo "1. it shows black, says it's ready, and hangs"
cp "$T/black" "$T/lock/g4-lock-ui"; lock; ok "it hangs, black" "$(sleep 3; see)" black; types
echo "2. again, and nobody types: each one that's started hangs"
lock; ok "the plain one ends up there" "$(soon 'echo "$(ui) $(see)"' "0 words" 140)" "0 words"; ok "two were tried" "$(count)" 2
sleep 45; ok "and it stays, 45 s later" "$(ui) $(see) $(count)" "0 words 2"; types
echo "3. one that never says it's ready"
rm -f "$T/lock/g4-lock-ui"; cp "$T/mute" "$T/lock/g4-lock-ui"; lock; ok "the next lock tries again; the plain one is there" "$(count) $(soon see words)" "1 words"; types
ok "the locker is the same all along" "$(kill -0 $L 2>/dev/null && echo yes)" yes
[ $fail = 0 ] || { echo "the log:"; tail -20 "$T/log"; }
[ $fail = 0 ] && echo ok || echo FAILED; exit $fail
