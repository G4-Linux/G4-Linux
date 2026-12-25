#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The lock screen on a Mac whose X server stands still for a while (stopped here; a slow disk, too
# little memory or a program holding the server does it, too): after 8 seconds only the screen saver
# is ended, the lock screen itself after 30 (60 in the first two minutes), and it comes back; the
# Mac stays locked, and nothing of the desktop (all in one colour here) is ever on the screen.
# In the forge VM, on a private Xvfb. Takes four and a half minutes.
#   scripts/tests/lock-held.sh [LOCKDIR]      (default apps/lock; an older copy, to see it fail)
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
if [ "$1" != --in ]; then
	cd "$(dirname "$0")/../.." || exit 2
	exec sudo env G4_AS="$(id -u):$(id -g)" unshare --fork --pid --mount --mount-proc bash scripts/tests/lock-held.sh --in "$(realpath "${1:-apps/lock}")"
fi
T=$(mktemp -d /var/tmp/lock-held.XXXXXX); chmod 755 "$T"; fail=0; u=${G4_AS%:*} g=${G4_AS#*:}
trap 'rm -rf --one-file-system "${T:?}"' EXIT        # (its processes end with this one: process 1 of its own)
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mkdir -p "$T"/{home/.config/g4linux,run,fb}; printf 'display-sleep=0\nscreen-saver=2s\nsaver=still\nsaver-on-battery=yes\n' > "$T/home/.config/g4linux/lock"
cp -r "$2" "$T/lock"; printf '#!/bin/sh\nexec sleep 9999\n' > "$T/lock/savers/still"; chmod 755 "$T/lock/savers/still"; chown -R "$G4_AS" "$T/home" "$T/run"; chmod 700 "$T/run"
{ make -C "$T/lock" clean; make -C "$T/lock" -j2 LIBEXECDIR="$T/lock" SAVERDIR="$T/lock/savers" g4-lock g4-lock-ui; } > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
D=; for n in $(seq 140 189); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
Xvfb :$D -screen 0 1024x768x24 -fbdir "$T/fb" -nolisten tcp -noreset -ac > /dev/null 2>&1 & X=$!
for i in $(seq 100); do DISPLAY=:$D xset q > /dev/null 2>&1 && break; sleep 0.1; done; DISPLAY=:$D xsetroot -solid '#ff00ff'
as() { exec setpriv --reuid "$u" --regid "$g" --clear-groups env -i PATH=/usr/bin:/bin HOME="$T/home" XDG_RUNTIME_DIR="$T/run" DISPLAY=:$D LANG=C.UTF-8 "$@"; }
# What's on the screen, read from the server's memory (it can be read while the server's stopped).
cat > "$T/see.py" <<'P'
import sys, time
def look():
    b = open(sys.argv[1], "rb").read(); n = 1024 * 768 * 4; b = b[-n:]; return b
def desktop(b): return any(b[i:i + 3] == b"\xff\x00\xff" for i in range(0, len(b), 4 * 7))
if sys.argv[2] == "colours": b = look(); print(len({b[i:i + 3] for i in range(0, len(b), 4)})); sys.exit()
if sys.argv[2] == "desktop": print("yes" if desktop(look()) else "no"); sys.exit()
while True:
    if desktop(look()): open(sys.argv[2], "a").write("%.1f\n" % time.monotonic())
    time.sleep(0.1)
P
F=$T/fb/Xvfb_screen0; see() { python3 "$T/see.py" "$F" "$1"; }
state() { (as "$T/lock/g4-lock" --status); }
ui() { pgrep -x g4-lock-ui | xargs; }
saver() { pgrep -fx 'sleep 9999' | xargs; }
soon() { local i; for i in $(seq 150); do [ "$(eval "$1")" = "$2" ] && break; sleep 0.1; done; eval "$1"; }
back() { soon '[ -n "$(ui)" ] && [ -n "$(saver)" ] && echo yes' yes; }
said() { grep -c "$1" "$T/log"; }
same() { [ -n "$2" ] && [ "$1" = "$2" ] && echo same || echo "another ($1, $2)"; }
# hold SECONDS: the X server stands still that long; what became of the saver and the lock screen
hold() { u0=$(ui) s0=$(saver); : > "$T/log"; kill -STOP $X; sleep "$1"; kill -CONT $X; sleep 6; back > /dev/null; u1=$(ui) s1=$(saver); }

ok "the desktop is seen before" "$(see desktop)" yes
as "$T/lock/g4-lock" --session >> "$T/log" 2>&1 & start=$SECONDS
ok "the screen saver comes, and it's locked" "$(soon state locked)" locked; ok "both are there" "$(back)" yes; sleep 2
python3 "$T/see.py" "$F" "$T/seen" & W=$!

echo "1. in the first two minutes, 40 seconds"
hold 40; ok "the lock screen is left alone" "$(same "$u0" "$u1")" same; ok "the saver was ended" "$(said 'held up for 8 seconds: ending the screen saver')" 1
ok "still locked" "$(state)" locked
while [ $((SECONDS - start)) -lt 125 ]; do sleep 1; done
echo "2. later, 10 seconds"
hold 10; ok "the lock screen is left alone" "$(same "$u0" "$u1")" same; ok "the saver was ended, and said so" "$(said 'ending the screen saver')" 1; ok "another one runs" "$(same "$s0" "$s1" | cut -c1-7)" another
echo "3. later, 25 seconds"
hold 25; ok "the lock screen is left alone" "$(same "$u0" "$u1")" same; ok "still locked" "$(state)" locked
echo "4. later, 40 seconds"
hold 40; ok "the lock screen was ended, and it's said why" "$(said 'held up for 30 seconds: ending the lock screen')" 1; ok "it came back by itself" "$(same "$u0" "$u1" | cut -c1-7)" another; ok "still locked" "$(state)" locked
echo "5. at the end"
ok "nothing of the desktop was seen" "$(wc -l 2>/dev/null < "$T/seen" || echo 0)" 0; kill -0 $W || ok "somebody looked all the time" no yes
[ $fail = 0 ] || { echo "the last log:"; tail -20 "$T/log"; }
[ $fail = 0 ] && echo ok || echo FAILED; exit $fail
