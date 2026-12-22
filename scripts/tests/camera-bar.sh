#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The camera's sign in the menu bar (g4-shell, camsign.h), in the forge VM with a pretend /dev:
# there only while a program has a camera open, and saying which; not for a quick look; for one
# plugged in later, and opened in that moment; for a program that closed it and still has its
# pictures; for a FireWire camera but not a disk; and in the corner of the screen over a window
# that fills it.
# SHOT=PREFIX keeps pictures. SANITIZE=1 builds the bar with the address and undefined behaviour sanitizers.
#   scripts/tests/isolate.sh scripts/tests/camera-bar.sh [SHELLDIR]     (in the VM; a bus of its own for each bar)
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh
SRC=${1:-shell}; BR=$HOME/work/buildroot-ppc
T=$(mktemp -d /var/tmp/camera-bar.XXXXXX); X=; S=; Z=; F=; fail=0; K=$T/dev
cleanup() { group_stop $S; [ -n "$Z" ] && kill $Z 2>/dev/null; [ -n "$F" ] && kill $F 2>/dev/null; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf ${T:?}; }
trap cleanup EXIT
mkdir -p $T/home/.config/g4linux $T/data/shell $T/run $T/bin $T/apps/applications $K $T/fw/fw0.0 $T/fw/fw1.0; chmod 700 $T/run; touch $T/home/.config/g4linux/welcomed
echo 0x00609e > $T/fw/fw0.0/specifier_id; echo 0x00a02d > $T/fw/fw1.0/specifier_id
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null; rm -f $T/data/shell/dock.conf; cp $SRC/dock.conf $T/data/shell/
cp -r $SRC $T/shell; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
C="-O1 -g"; [ -n "${SANITIZE:-}" ] && { C="$C -fsanitize=address,undefined -fno-omit-frame-pointer"; export ASAN_OPTIONS=detect_leaks=0; }
make -C $T/shell CFLAGS="$C -DCAM_DEV=\\\"$K\\\" -DCAM_FIREWIRE=\\\"$T/fw\\\"" g4-shell > $T/build.log 2>&1 || { tail -5 $T/build.log; exit 2; }
grep warning: $T/build.log
printf '#!/bin/sh\necho "g4-camera" >> %s/ran\n' $T > $T/bin/g4-camera; chmod 755 $T/bin/g4-camera; : > $T/ran
cp /bin/sleep $T/bin/holder; printf '[Desktop Entry]\nType=Application\nName=Party Booth\nExec=%s\n' $T/bin/holder > $T/apps/Booth.desktop  # (in Applications, by another name)
cp /bin/sleep $T/bin/phone; printf '[Desktop Entry]\nType=Application\nName=Picture Phone\nExec=phone\n' > $T/apps/applications/phone.desktop
export G4_APPLICATIONS=$T/apps PATH=$T/bin:$PATH XDG_DATA_DIRS=$T/apps:$BR/usr/share:/usr/local/share:/usr/share HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_RUNTIME_DIR=$T/run NO_AT_BRIDGE=1 G4_SHELL_TEST=1
mkfifo $T/n; exec 6<> $T/n
Xvfb -displayfd 6 -screen 0 1024x768x24 -noreset -nolisten tcp > /dev/null 2>&1 & X=$!
read -r -t 30 -u 6 D || { echo "no screen"; exit 2; }; export DISPLAY=:$D
settled() { local a= b i; for i in $(seq 60); do b=$(bar); [ "$b" = "$a" ] && [ "$(convert $T/bar.png -format '%k' info:)" -gt 1 ] && { echo "$b" > $T/without; return; }; a=$b; sleep 1; done; echo "the bar never settled"; tail -5 $T/log; exit 2; }
up() { group_stop $S; GTK_THEME=${THEME:-G4} setsid dbus-run-session -- $T/shell/g4-shell >> $T/log 2>&1 & S=$!; sleep 4; kill -0 $S || { tail -5 $T/log; exit 2; }; }
bar() { import -window root -crop 360x22+664+0 +repage $T/bar.png; convert $T/bar.png -format '%#' info:; }
# (green, which nothing else there is)
green() { import -window root -crop 360x22+664+0 +repage -depth 8 $T/g.png; convert $T/g.png -depth 8 txt:- | awk -F'[(),]' '{r=$3;g=$4;b=$5; if (g>150 && r<90 && b<120) n++} END{print n+0}'; }
there() { sleep ${1:-1.6}; [ "$(green)" -gt 20 ] && echo yes || echo no; }
shot() { [ -n "$SHOT" ] && import -window root -crop 420x200+604+0 +repage $SHOT-$1.png; }
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
hold() { exec 9< $1; holder 600 & Z=$!; exec 9<&-; }
drop() { kill $Z; wait $Z 2>/dev/null; Z=; }
# A program with the camera open twice, that can't be looked into if asked ("hidden": as another
# account's), ended at once: the kernel may tell of its two closings as one
cat > $T/two.py <<'P'
import ctypes, os, sys, time
if sys.argv[2] == "hidden":
    ctypes.CDLL(None).prctl(4, 0, 0, 0, 0)
a = os.open(sys.argv[1], os.O_RDWR); time.sleep(.3); b = os.open(sys.argv[1], os.O_RDWR); time.sleep(600)
P
# A program that opens the camera, takes its pictures' memory and closes it: it still films
cat > $T/mapped.py <<'P'
import ctypes, os, sys, time
c = ctypes.CDLL(None, use_errno=True)
c.mmap.restype = ctypes.c_void_p
c.mmap.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_long]
f = os.open(sys.argv[1], os.O_RDWR)
if c.mmap(None, 4096, 1, 1, f, 0) == ctypes.c_void_p(-1).value:
    sys.exit("not mapped")
os.close(f); time.sleep(600)
P
# A window that fills the screen, in front (there's no window manager here to say so)
cat > $T/full.py <<'P'
import ctypes, time
x = ctypes.CDLL("libX11.so.6"); V = ctypes.c_void_p; L = ctypes.c_ulong; I = ctypes.c_int; U = ctypes.c_uint
x.XOpenDisplay.restype = V; x.XOpenDisplay.argtypes = [V]; x.XDefaultRootWindow.argtypes = [V]; x.XDefaultRootWindow.restype = L
x.XCreateSimpleWindow.argtypes = [V, L, I, I, U, U, U, L, L]; x.XCreateSimpleWindow.restype = L
x.XInternAtom.argtypes = [V, ctypes.c_char_p, I]; x.XInternAtom.restype = L
x.XChangeProperty.argtypes = [V, L, L, L, I, I, V, I]; x.XMapRaised.argtypes = [V, L]; x.XSync.argtypes = [V, I]
d = x.XOpenDisplay(None); root = x.XDefaultRootWindow(d); atom = lambda n: x.XInternAtom(d, n, 0)
def put(w, name, kind, value):
    v = (L * 1)(value); x.XChangeProperty(d, w, atom(name), atom(kind), 32, 0, v, 1)
w = x.XCreateSimpleWindow(d, root, 0, 0, 1024, 768, 0, 0, 0x402010)
put(w, b"_NET_WM_STATE", b"ATOM", atom(b"_NET_WM_STATE_FULLSCREEN")); x.XMapRaised(d, w)
put(root, b"_NET_ACTIVE_WINDOW", b"WINDOW", w); x.XSync(d, 0); time.sleep(600)
P
corner() { xwininfo -root -tree | grep -c ' 34x18+982+6 '; }
two() { local i got=; for i in 1 2 3 4 5; do python3 -I $T/two.py $1 $2 & Z=$!; sleep 1.5; got="$got$(there 1.5)"; drop; got="$got-$(there 2) "; done; echo "$got"; }
echo "== No camera"
: > $K/fw0; : > $K/null; up; settled; ok "nothing in the bar" "$(there)" no
sp=; for p in $(ls /proc | grep '^[0-9]*$'); do [ "$(readlink /proc/$p/exe)" = $T/shell/g4-shell ] && sp=$p; done
exec 8< $K/fw0; ok "a FireWire disk in use: nothing" "$(there)" no; exec 8<&-
echo "== One plugged in"
: > $K/video0; ok "only there: nothing" "$(there)" no
for i in 1 2 3; do cat $K/video0; done; ok "looked at for a moment: nothing" "$(there)" no
hold $K/video0; ok "in use: the sign" "$(there)" yes; shot bar
AT=$(green > /dev/null; convert $T/g.png -depth 8 txt:- | awk -F'[(),]' '/^[0-9]/{if ($4>150 && $3<90 && $5<120) {s+=$1;n++}} END{print 664+int(s/(n?n:1))}'); echo "   (at $AT)"
xdotool mousemove $AT 11 click 1; sleep .8; shot menu; xdotool key Down Down Return; sleep .6; xdotool key Escape; xdotool mousemove 500 400
ok "its menu opens Camera" "$(cat $T/ran)" g4-camera
drop; ok "let go: gone" "$(there)" no
Y="yes-no yes-no yes-no yes-no yes-no "
ok "open twice, ended at once, five times" "$(two $K/video0 seen)" "$Y"
ok "the same, by a program that can't be looked into" "$(two $K/video0 hidden)" "$Y"
hold $K/video0; exec 7< $K/video0; exec 7<&-; ok "in use while another looks: the sign" "$(there)" yes; drop; sleep 2
head -c 4096 /dev/zero > $K/video0; sleep 1
python3 -I $T/mapped.py $K/video0 & Z=$!; ok "closed, but its pictures still come: the sign" "$(there)" yes; exec 7< $K/video0; exec 7<&-
ok "...and still, when another looked meanwhile" "$(there)" yes; drop; ok "ended: gone" "$(there 5)" no
hold $K/video0; there > /dev/null; rm $K/video0; drop; ok "unplugged while in use: gone" "$(there)" no
: > $K/video2; hold $K/video2; ok "another, opened the moment it's plugged in: the sign" "$(there)" yes; drop; ok "let go: gone" "$(there)" no
echo "== A window that fills the screen"
python3 -I $T/full.py & F=$!; sleep 2; ok "no camera in use: nothing over it" "$(there)" no
hold $K/video2; ok "in use: the sign, in the corner" "$(there 4) $(corner)" "yes 1"; shot corner
drop; ok "let go: gone" "$(there) $(corner)" "no 0"
hold $K/video2; sleep 4; kill $F; wait $F 2>/dev/null; F=; ok "the window gone: only the menu bar's" "$(there 4) $(corner)" "yes 0"; drop; ok "let go: gone" "$(there)" no
echo "== A FireWire camera"
: > $K/fw1; sleep .3; hold $K/fw1; ok "in use: the sign" "$(there)" yes
echo "== The bar started again meanwhile"
up; sleep 3; ok "it's there" "$(there)" yes; drop; ok "let go: gone" "$(there)" no
[ -n "$SHOT" ] && { xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "dark accent=#0a84ff mode=dark"; THEME=G4:dark up; sleep 3; hold $K/fw1; sleep 2; shot dark-bar; drop
  exec 9< $K/fw1; phone 600 & Z=$!; exec 9<&-; sleep 2; xdotool mousemove $AT 11 click 1; sleep .8; shot dark-menu; xdotool key Escape; drop; }
[ -n "${SANITIZE:-}" ] && { ok "no fault in the bar" "$(grep -c 'runtime error\|AddressSanitizer' $T/log)" 0; grep -m4 'runtime error\|ERROR: Add' $T/log; }
[ $fail = 0 ] && echo "CAMERA BAR: passed" || echo "CAMERA BAR: FAILED"
exit $fail
