#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A laptop on its battery, left alone: the locker (g4-lock) lowers the screen's light to a quarter, once, and
# puts it back, once, when someone's there; not during a film, not on the power adapter, not where there's
# nothing to lower; and the dimming before the display sleeps (the gamma's) is left out where the light is
# down. In the forge VM, as root in a mount space of its own, with a pretended light, elogind and power
# adapter, on a private Xvfb. The times are seconds instead of minutes. Three minutes.
#   scripts/tests/lock-light.sh [LOCKDIR]
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
if [ "$1" != --in ]; then
	cd "$(dirname "$0")/../.." || exit 2
	exec sudo env G4_AS="$(id -u):$(id -g)" G4_ONLY="$G4_ONLY" unshare --fork --pid --mount --mount-proc bash scripts/tests/lock-light.sh --in "$(realpath "${1:-apps/lock}")"
fi
T=$(mktemp -d /var/tmp/lock-light.XXXXXX); chmod 755 "$T"; fail=0; u=${G4_AS%:*} g=${G4_AS#*:}
trap 'umount -l "$T/etc" 2>/dev/null; rm -rf --one-file-system "${T:?}"' EXIT        # (its processes end with this one: process 1 of its own)
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mkdir -p "$T"/{home/.config/g4linux,run,light,g4,etc,up,work}; cp -r "$2" "$T/lock"; chown -R "$G4_AS" "$T/home" "$T/run"; chmod 700 "$T/run"
{ make -C "$T/lock" clean; make -C "$T/lock" -j2 LIBEXECDIR="$T/lock" SAVERDIR="$T/lock/savers" g4-lock g4-lock-ui; } > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
# (The VM's own aren't touched: these are only this test's.)
mount --make-rprivate /; mount -t tmpfs light /sys/class && mkdir /sys/class/backlight && mount --bind "$T/light" /sys/class/backlight || exit 2
mkdir -p /run/g4linux; mount --bind "$T/g4" /run/g4linux || exit 2
mount -t overlay overlay -o "lowerdir=/etc,upperdir=$T/up,workdir=$T/work" "$T/etc" && mount --bind "$T/etc" /etc || exit 2
Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp -noreset -ac 3> "$T/display" > /dev/null 2>&1 &
for i in $(seq 200); do [ -s "$T/display" ] && break; sleep 0.1; done; D=$(cat "$T/display"); [ -n "$D" ] || { echo "no Xvfb"; exit 2; }
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=$T/bus
cat > "$T/bus.conf" <<X
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>system</type><listen>unix:path=$T/bus</listen><policy context="default"><allow user="*"/><allow own="*"/><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/></policy></busconfig>
X
dbus-daemon --config-file="$T/bus.conf" --nofork > /dev/null 2>&1 & sleep 0.5; chmod 666 "$T/bus"
elogind() { [ -z "$E" ] || { kill "$E"; wait "$E" 2>/dev/null; }; python3 -I scripts/tests/lock-light/elogind.py "$T/asked" "$@" & E=$!; disown; for i in $(seq 50); do dbus-send --system --print-reply --dest=org.freedesktop.DBus / org.freedesktop.DBus.NameHasOwner string:org.freedesktop.login1 2>/dev/null | grep -q true && break; sleep 0.1; done; }
as() { exec setpriv --reuid "$u" --regid "$g" --clear-groups env -i PATH=/usr/bin:/bin HOME="$T/home" XDG_RUNTIME_DIR="$T/run" DISPLAY=:$D LANG=C.UTF-8 DBUS_SYSTEM_BUS_ADDRESS="$DBUS_SYSTEM_BUS_ADDRESS" "$@"; }
x() { DISPLAY=:$D "$@"; }
light() { rm -rf "$T/light"/*; [ -z "$1" ] || { mkdir "$T/light/$1"; echo "${4:-raw}" > "$T/light/$1/type"; echo "$2" > "$T/light/$1/max_brightness"; echo "$3" > "$T/light/$1/brightness"; }; }
power() { echo "source=$1" > "$T/g4/power.new"; mv "$T/g4/power.new" "$T/g4/power"; }
level() { cat "$T"/light/*/brightness; }
asked() { awk '{printf "%s%s", s, $3; s = " "}' "$T/asked"; }
touch_() { x xdotool mousemove_relative -- 3 1; x xdotool mousemove_relative -- -3 -1; }
times() { printf '%s\n' "$@" require-password=never > "$T/home/.config/g4linux/lock"; }
locker() { as "$T/lock/g4-lock" --session > "$T/locker.log" 2>&1 & L=$!; disown; sleep 0.5; touch_; }
gone() { kill $1 "$L" 2>/dev/null; for i in $(seq 40); do [ -e /proc/$L ] || break; sleep 0.1; done; }
stop() { gone; }
# A case begins: LIGHT MAX LEVEL, on the battery, light down after 3 s, the display asleep never.
new() { stop; rm -rf "$T/run/g4-lock"; light $1 $2 $3 $4; power "${P:-battery}"; : > "$T/asked"; times dim-on-battery=3s display-sleep="${S:-0}"; touch_; locker; }
gamma() { x xrandr --verbose | awk '/Brightness/ {print $2; exit}'; }
want() { [ -z "$ONLY" ] || case " $ONLY " in *" $1 "*) ;; *) return 1 ;; esac; }
ONLY=$G4_ONLY; elogind; x xrandr --output screen --gamma 1:1:1 --brightness 1

want radeon && { echo "1. on the battery, left alone"
new radeon_bl0 255 255; sleep 2; ok "after 2 of 3 seconds: as it was" "$(level)" 255; sleep 2; ok "after 4: a quarter, in one write" "$(level) ($(asked))" "64 (64)"
sleep 4; ok "and nothing more" "$(asked)" 64; touch_; sleep 0.8; ok "a touch: back at once, in one write" "$(level) ($(asked))" "255 (64 255)"
sleep 1.8; ok "in use again: still 255" "$(level) ($(asked))" "255 (64 255)"; sleep 2; ok "left alone again: the same again" "$(level) ($(asked))" "64 (64 255 64)"; touch_; sleep 0.8
new aty128bl0 255 180; sleep 4; ok "a Rage 128, from 180: not below 63" "$(level)" 63; touch_; sleep 0.8; ok "back" "$(level) ($(asked))" "180 (63 180)"
new nv_backlight 100 80; sleep 4; ok "a GeForce, 80 of 100: not below a quarter of the scale" "$(level)" 25; touch_; sleep 0.8; ok "back" "$(level) ($(asked))" "80 (25 80)"; }

want sleep && { echo "2. the display's sleep, 6 seconds in: dimmed once"
S=6s new radeon_bl0 255 255; sleep 9.5; ok "on the battery: the light is down, the gamma as it was" "$(level) $(gamma)" "64 1.0"
sleep 13; ok "15 seconds later, past the display's sleep: nothing else was written" "$(level) $(gamma) ($(asked))" "64 1.0 (64)"; x xdotool key shift; sleep 0.8; ok "a key: bright" "$(level) $(gamma) ($(asked))" "255 1.0 (64 255)"
S=6s new radeon_bl0 255 255; sleep 23; power adapter; sleep 1.5; ok "plugged in while the display sleeps: written when it wakes, not before" "$(level) ($(asked))" "64 (64)"; x xdotool key shift; sleep 0.8; ok "a key: bright" "$(level) ($(asked))" "255 (64 255)"
S=6s P=adapter new radeon_bl0 255 255; sleep 9.5; ok "on the power adapter: the light as it was, the gamma dimmed" "$(level) ($(asked)) $(gamma | awk '{print $1 < 1 ? "dimmed" : "full"}')" "255 () dimmed"; touch_; sleep 0.5; ok "a touch: full" "$(gamma)" 1.0
S=2s new radeon_bl0 255 255; sleep 5; ok "the display's sleep set earlier than the light: the gamma only" "$(level) ($(asked)) $(gamma | awk '{print $1 < 1 ? "dimmed" : "full"}')" "255 () dimmed"; touch_; }

want film && { echo "3. a film asks for the screen every 2 seconds"
new radeon_bl0 255 255; for i in 1 2 3 4 5; do x xset s reset; sleep 2; done; ok "for 10 seconds: as it was" "$(level) ($(asked))" "255 ()"; sleep 2; ok "and at its end: down" "$(level)" 64; }

want again && { echo "4. the locker ends while the light is down"
new radeon_bl0 255 255; sleep 4; gone -9; ok "killed: the light stays down, what it was is noted" "$(level) $(cat "$T/run/g4-lock/light")" "64 radeon_bl0 255 64"
as "$T/lock/g4-lock" --session > "$T/locker.log" 2>&1 & L=$!; disown; sleep 1.5; ok "started again, nobody there: still down, nothing written" "$(level) ($(asked))" "64 (64)"; touch_; sleep 0.8; ok "a touch: what it was before" "$(level) ($(asked))" "255 (64 255)"
sleep 1.6; ok "and the note is gone" "$(ls "$T/run/g4-lock" | grep -c '^light$')" 0
new radeon_bl0 255 255; sleep 4; gone -9; touch_; as "$T/lock/g4-lock" --session > "$T/locker.log" 2>&1 & sleep 5.2; L=$(pgrep -f 'g4-lock --session' | tail -1); ok "somebody there before it's started again: back by itself" "$(asked | cut -d' ' -f1,2)" "64 255"
new radeon_bl0 255 255; sleep 4; stop; ok "asked to stop: back before it's gone" "$(level) ($(asked))" "255 (64 255)"; }

want plug && { echo "5. the power adapter, waking, the lid"
new radeon_bl0 255 255; sleep 4; power battery; sleep 0.8; ok "g4-power's note renewed, still on the battery: down" "$(level) ($(asked))" "64 (64)"
power adapter; sleep 0.8; ok "plugged in: back at once" "$(level) ($(asked))" "255 (64 255)"; sleep 4; ok "and it stays so" "$(level) ($(asked))" "255 (64 255)"
power battery; touch_; sleep 4; ok "on the battery again, a touch, and left alone: down" "$(level) ($(asked))" "64 (64 255 64)"
P=adapter new radeon_bl0 255 255; sleep 5; touch_; power battery; sleep 4; ok "left alone on the power adapter, then on the battery: down, too" "$(level) ($(asked))" "64 (64)"
new radeon_bl0 255 255; sleep 4; "$T/lock/g4-lock" --awake; sleep 0.8; ok "awake again (g4-lock --awake): back" "$(level) ($(asked))" "255 (64 255)"; sleep 1.4; ok "and not down again before its time" "$(level)" 255
new radeon_bl0 255 255; sleep 4; for i in 40 16 0; do echo $i > "$T/light/radeon_bl0/brightness"; done; sleep 0.5; "$T/lock/g4-lock" --awake; for i in $(seq 4 4 64); do echo $i > "$T/light/radeon_bl0/brightness"; sleep 0.2; done
sleep 1.5; ok "the lid, shut and opened with the light down (pbbuttonsd's 0, then slowly up to 64): full in the end" "$(level) ($(asked))" "255 (64 255 255)"; }

want keys && { echo "6. the brightness keys, and an owner's own level"
new radeon_bl0 255 255; sleep 4; touch_; for i in 67 70 73 76 79; do echo $i > "$T/light/radeon_bl0/brightness"; sleep 0.15; done; sleep 2; ok "the key that wakes it is a brightness key, which counts from 64: full in the end" "$(level)" 255
b="$T/light/nv_backlight/brightness"
new nv_backlight 15 15; sleep 4; touch_; echo 3 > "$b"; sleep 2; ok "the key for darker wakes it, and counts from 4, before the light is back: full in the end" "$(level)" 15
new nv_backlight 15 15; sleep 4; touch_; sleep 0.35; echo 14 > "$b"; sleep 2; ok "or after it's back: one step darker" "$(level) ($(asked))" "14 (4 15)"
new nv_backlight 15 8; sleep 4; touch_; sleep 0.35; echo 7 > "$b"; sleep 2; ok "the same from 8" "$(level) ($(asked))" "7 (4 8)"
new nv_backlight 15 15; sleep 4; touch_; sleep 0.35; echo 3 > "$b"; for i in $(seq 60); do [ "$(asked)" = "4 15 15" ] && [ "$(level)" = 15 ] && break; sleep 0.05; done; echo 2 > "$b"; touch_; sleep 2.5
ok "pressed twice, the second time in the moment it's put right: full in the end" "$(level) ($(asked))" "15 (4 15 15 15)"
new nv_backlight 15 15; sleep 4; touch_; sleep 0.35; echo 3 > "$b"; for i in $(seq 60); do [ "$(asked)" = "4 15 15" ] && [ "$(level)" = 15 ] && break; sleep 0.05; done; sleep 0.8; echo 3 > "$b"; sleep 2.5
ok "put right, seen up, and then set to 3 by somebody: that stays" "$(level) ($(asked))" "3 (4 15 15)"
new radeon_bl0 255 255; sleep 4; touch_; sleep 0.5; echo 207 > "$T/light/radeon_bl0/brightness"; sleep 2; ok "set from the full light just after: that stays" "$(level) ($(asked))" "207 (64 255)"
new radeon_bl0 255 255; sleep 4; echo 150 > "$T/light/radeon_bl0/brightness"; touch_; sleep 2; ok "set from elsewhere while it's down: that stays" "$(level) ($(asked))" "150 (64)"
for l in 0 40 63 70; do new radeon_bl0 255 $l; sleep 4; touch_; sleep 1.5; ok "a dark room, the owner's own $l: neither lowered nor raised" "$(level) ($(asked))" "$l ()"; done
new radeon_bl0 255 100; sleep 4; touch_; sleep 0.8; ok "100: back to 100, not more" "$(level) ($(asked))" "100 (63 100)"
echo onBattery_DimTime=1200 >> /etc/pbbuttonsd.cnf; new radeon_bl0 255 255; sleep 4; ok "an owner who has pbbuttonsd dim: left to it" "$(level) ($(asked))" "255 ()"; echo onBattery_DimTime=0 > /etc/pbbuttonsd.cnf
new radeon_bl0 255 255; sleep 4; ok "and with 0 there: lowered" "$(level)" 64; }

want none && { echo "7. a Mac whose light can't be set"
new; strace -f -qq -e trace=openat,execve -o "$T/trace" -p $L & sleep 0.5; touch_; sleep 8; ok "no backlight: asks nobody" "$(asked)" ""; ok "looked for once, not again and again" "$(grep -c sys/class/backlight "$T/trace") $(grep -c execve "$T/trace")" "1 0"; ok "and says nothing" "$(grep -ci light "$T/locker.log")" 0
P=adapter new; strace -f -qq -e trace=openat,execve -o "$T/trace" -p $L & sleep 0.5; touch_; sleep 5; ok "on the power adapter not even that" "$(grep -c sys/class/backlight "$T/trace")" 0
SLOW=3 elogind; new radeon_bl0 255 255; sleep 7; touch_; sleep 2.8; ok "an elogind that takes 3 seconds: asked once each way all the same" "$(asked)" "64 255"
elogind refuse; new radeon_bl0 255 255; sleep 9; ok "elogind refuses: asked once, and nothing said" "$(level) ($(asked)) $(grep -ci light "$T/locker.log")" "255 (64) 0"; touch_; sleep 1.5; ok "a touch: nothing to put back" "$(asked)" 64
kill "$E"; E=; new radeon_bl0 255 255; sleep 5; touch_; sleep 1; ok "no elogind at all: nothing happens" "$(level) $(grep -ci light "$T/locker.log")" "255 0"; elogind; }

stop
[ $fail = 0 ] && echo "all as it should be" || echo "NOT all as it should be"
exit $fail
