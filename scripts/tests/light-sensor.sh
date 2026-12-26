#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The light of a PowerBook's screen, from pbbuttonsd's start on. The real pbbuttonsd and its real service (OpenRC's), out
# of the disc's system, in a room of their own, with a pretended Mac around them (light-sensor/mac.c): its model,
# light sensor, lid, mains and backlight. Every level that is written is noted, and what radeon's driver (Linux 7.3.9,
# up to our r6) makes of it: a level written when the last one was 0 switches the panel off, any other one switches it on.
#   scripts/tests/light-sensor.sh [ROOT [PBBUTTONSD]]     ROOT: the disc's system (~/work/image-root); PBBUTTONSD: another
#       one than ROOT's, for the G4: ours, from 0.8.1a-r100 on. With one of ours "as it was" is left out, and its own part is added.
# In the VM, about 6 minutes: bin/forge run scripts/tests/light-sensor.sh
set -u
HERE=$(cd "$(dirname "$0")/../.." && pwd); ROOT=${1:-$HOME/work/image-root}; BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}
PBB=${2:-$ROOT/usr/bin/pbbuttonsd}; ours=; [ -z "${2:-}" ] && ! ls -d "$ROOT"/var/db/pkg/app-laptop/pbbuttonsd-0.8.1a-r1?? > /dev/null 2>&1 || ours=yes
CC=$(ls "$HOME"/work/toolchains/gcc-*-nolibc/powerpc-linux/bin/powerpc-linux-gcc | tail -n 1)
T=$(mktemp -d /var/tmp/light-sensor.XXXXXX); fail=0; trap 'rm -rf "${T:?}"' EXIT
"$CC" -O1 -Wall -fPIC -shared -nostartfiles --sysroot="$BR" -isystem "$BR/usr/include" -mlong-double-128 -o "$T/mac.so" \
	"$HERE/scripts/tests/light-sensor/mac.c" -L"$BR/usr/lib" -lc || exit 2
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1: $2"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
number() { printf "\\x$(printf %02x $(($1 >> 8)))\\x$(printf %02x $(($1 & 255)))\\x00\\x00"; }
grep -v 'run as root' "$HERE/branding/system/g4-setup" > "$T/g4-setup"    # (it writes only under $T here)

# mac NAME MODEL SENSOR(i2c, pmu or none) VALUE LEVEL ENV(4: mains, 0: battery): a Mac as the disc has it, with the
# settings of update 10.
mac() {
	M=$T/$1; mkdir -p "$M/mac/pmu" "$M"/sys/class/{backlight,i2c-dev}/ "$M/sys/firmware/devicetree/base" "$M/run/openrc" "$M/usr/share/g4linux" "$M/var/db/pkg"
	cp -a "$ROOT/etc" "$M/etc" 2>/dev/null; chmod -R u+rwX "$M/etc"; cp -r "$HERE/branding/system" "$M/usr/share/g4linux/"
	echo /mac.so > "$M/etc/ld.so.preload"; echo 'rc_env_allow="QEMU_CPU"' >> "$M/etc/rc.conf"
	printf '%s\0' "$2" > "$M/sys/firmware/devicetree/base/model"; ln -s /sys/firmware/devicetree/base "$M/mac/device-tree"
	case $3 in i2c) mkdir -p "$M/sys/firmware/devicetree/base/uni-n@f8000000/i2c@f8001000/lmu-controller@42" "$M/sys/class/i2c-dev/i2c-7"
		printf '\0\0\0\x42' > "$M/sys/firmware/devicetree/base/uni-n@f8000000/i2c@f8001000/lmu-controller@42/reg"; echo "uni-n 0" > "$M/sys/class/i2c-dev/i2c-7/name" ;; esac
	number "$4" > "$M/mac/sensor"; printf "\\x0$6" > "$M/mac/env"; mkfifo "$M/mac/interrupts" "$M/mac/keys"
	printf 'flags : 0000%s\ncharge : 3000\nmax_charge : 4000\ncurrent : 0\nvoltage : 12000\n' "$([ "$6" = 4 ] && echo 0011 || echo 0001)" > "$M/mac/pmu/battery_0"
	printf 'AC Power               : %s\n' "$([ "$6" = 4 ] && echo 1 || echo 0)" > "$M/mac/pmu/info"
	mkdir "$M/sys/class/backlight/radeon_bl0"; echo 255 > "$M/sys/class/backlight/radeon_bl0/max_brightness"; echo "$5" > "$M/sys/class/backlight/radeon_bl0/brightness"
	echo "0.000 $5" > "$M/mac/written"; : > "$M/mac/keyboard"
	sed -i -e '/^# G4 Linux: the \(screen keeps\|desktop dims\)/d' -e 's/^LCD_AutoadjMode=.*/LCD_AutoadjMode=linear/' \
		-e 's/^onBattery_DimTime=.*/onBattery_DimTime=600/' "$M/etc/pbbuttonsd.cnf"
	sed -n '1,/^}/p' > "$M/etc/conf.d/pbbuttonsd" <<-'O'
		start_pre() {
			if find "${G4_DT:-/sys/firmware/devicetree/base}" \( -name 'lmu-controller*' -o -name 'lmu-micro*' \) 2>/dev/null | grep -q .; then modprobe -q i2c-dev; fi
			return 0
		}
	O
	# (An older one of ours: g4-setup may replace it.)
	echo "$(sha256sum < "$M/etc/conf.d/pbbuttonsd" | cut -d' ' -f1)  pbbuttonsd.confd" >> "$M/usr/share/g4linux/system/known-defaults"
}
update() { bash "$T/g4-setup" --root "$M" --update > "$M/said" 2>&1; }
# starts SECONDS [COMMANDS]: the service starts, as at a start of the Mac; COMMANDS then run in there.
starts() {
	bwrap --unshare-user --uid 0 --gid 0 --unshare-pid --unshare-ipc --unshare-net --die-with-parent --ro-bind "$ROOT/usr" /usr --ro-bind "$PBB" /usr/bin/pbbuttonsd --symlink usr/lib /lib --symlink usr/bin /bin \
		--symlink usr/sbin /sbin --bind "$M/etc" /etc --bind "$M/sys" /sys --bind "$M/mac" /mac --bind "$M/run" /run --ro-bind "$T/mac.so" /mac.so --proc /proc --dev /dev \
		--dev-bind /dev/null /dev/pmu --dev-bind /dev/null /dev/adb --tmpfs /tmp --tmpfs /var --setenv PATH /usr/sbin:/usr/bin --setenv QEMU_CPU 7447a \
		sh -c "mkdir -p /run/openrc/started /run/openrc/starting /run/openrc/exclusive /run/openrc/options /run/lock /var/lib/pbbuttons; echo default > /run/openrc/softlevel; /etc/init.d/pbbuttonsd --nodeps start; ${2:-:}; sleep $1" > "$M/start" 2>&1
	# What the driver makes of it: how many levels, the last one, and is the panel on?
	END=$(awk 'NR == 1 {last = $2; on = "on"; next} NF == 2 {n++; on = last > 0 ? "on" : "off"; last = $2} END {print n + 0, "written, then", last, on}' "$M/mac/written")
}
show() { sed 's/^/      /' "$M/start"; awk 'NR == 1 {t0 = 0; next} {if (!t0) t0 = $1; printf "%s%.1f s %d", NR == 2 ? "      " : ", ", $1 - t0, $2} END {print ""}' "$M/mac/written" | cut -c1-${2:-400}; }
only=${G4_ONLY:-}; want() { [ -z "$only" ] || [[ " $only " == *" $1 "* ]]; }

# keys NAME: the levels of the keyboard's light, those that follow each other counted once.
keys() { uniq "$T/$1/mac/keyboard" | xargs; }

rests() { sed -n 's/^onBattery_DimTime=//p' "$M/etc/pbbuttonsd.cnf"; }
set_to() { sed -n 's/^LCD_AutoadjMode=//p' "$M/etc/pbbuttonsd.cnf"; }

echo "== As it was (update 10)"
want before && [ -z "$ours" ] && { mac before PowerBook5,4 i2c 80 255 4; starts 26; show
	last=${END#* then }; case ${last% on} in 1[3-6]) last=dark ;; esac; ok "a 15-inch in an ordinary room ($END)" "$last" dark; }
want off-alone && [ -z "$ours" ] && { mac off-alone PowerBook5,4 i2c 80 255 4; sed -i 's/^LCD_AutoadjMode=.*/LCD_AutoadjMode=off/' "$M/etc/pbbuttonsd.cnf"; starts 8; show
	ok "following switched off and nothing else: the panel stays off" "$END" "2 written, then 255 off"; }

# At rest on the battery (an iBook: no sensor) for 95 seconds, then a key. KEY: seconds from it until the light is at 63 of 255
# again, the least that radeonfb ever gave a panel, and until the last level.
rest() { starts 25 "sleep 95; tail -n 1 /mac/written > /mac/rested; cut -d' ' -f1 /proc/uptime > /mac/pressed
		printf '\\0\\0\\0\\0\\0\\0\\0\\0\\0\\1\\0\\036\\0\\0\\0\\1' > /mac/keys"
	RESTED=$(cut -d' ' -f2 "$M/mac/rested"); KEY=$(awk 'NR == FNR {t = $1; next} $1 > t && $2 >= 63 && !r {r = $1 - t} $1 > t {l = $1 - t} END {printf "%.0f %.0f", r, l}' "$M/mac/pressed" "$M/mac/written"); }
want rest-was && [ -z "$ours" ] && { mac rest-was PowerBook6,5 none 0 255 0; rest; ok "at rest on the battery for 95 seconds" "$RESTED" 1
	echo "      a key then: ${KEY% *} s until the light is at 63, ${KEY#* } s until it's at $(tail -n 1 "$M/mac/written" | cut -d' ' -f2)"; }

echo "== After the update"
n=3; [ -z "$ours" ] || n=1               # (pbbuttonsd's 0 and its level again, and the service's; ours: only the service's)
want rest && { mac rest PowerBook6,5 none 0 255 0; update; sed -i 's/^onBattery_SuspendTime=.*/onBattery_SuspendTime=300/' "$M/etc/pbbuttonsd.cnf"; rest
	ok "at rest on the battery for 95 seconds (and pbbuttonsd's time to sleep after 30 instead of 300), then a key" "$RESTED; $END" "255; 0 written, then 255 on"; }
want running && [ -z "$ours" ] && { mac running PowerBook6,5 none 0 255 0; (sleep 10; update) & rest; wait
	ok "the update while pbbuttonsd runs, on the battery: it goes on as it was until the next start" "$RESTED $(rests)" "1 0"; }
want after && { mac after PowerBook5,4 i2c 80 255 4; update; starts 26; show; ok "the same Mac" "$END" "$n written, then 255 on"
	want before && [ -z "$ours" ] && ok "its keyboard's light, as before" "$(keys after)" "$(keys before)"; }
want battery && { mac battery PowerBook5,4 i2c 80 255 0; update; starts 12; show; ok "on its battery" "$END" "$n written, then 255 on"; }
want night && { mac night PowerBook5,6 i2c 0 255 4; update; starts 12; show; ok "in the dark: the sensor says 0" "$END" "$n written, then 255 on"
	ok "and its keyboard is lit" "$(keys night | sed 's/.* //; s/^[1-9][0-9]*$/lit/')" lit; }
want sunshine && { mac sunshine PowerBook5,6 i2c 1600 255 4; update; starts 12; show; ok "in sunshine, the sensor's most" "$END" "$n written, then 255 on"; }
want level && { mac level PowerBook5,4 i2c 80 201 4; update; starts 12; show; ok "a level of 201 before" "$END" "$n written, then 201 on"; }
want pmu && { mac pmu PowerBook5,8 pmu 80 255 4; update; starts 12; show; ok "the sensor on the PMU (PowerBook5,8)" "$END" "$n written, then 255 on"; }
want by-hand && { mac by-hand PowerBook5,4 i2c 78 201 4; sed -i -e 's/^LCD_AutoadjMode=.*/LCD_AutoadjMode=off\nLCD_Brightness=99/' "$M/etc/pbbuttonsd.cnf"; update; starts 12; show
	ok "one who has set off and 99 % by hand before" "${END#* then }; $(grep -c '^LCD_Brightness=99$' "$M/etc/pbbuttonsd.cnf") $(set_to) $(rests)" "252 on; 1 off 0"; }
want held-up && { mac held-up PowerBook5,4 i2c 80 255 4; echo 3 > "$M/mac/held-up"; update; starts 12; show; ok "pbbuttonsd held up for 3 s before its first level: the service's comes after its two all the same" "$END" "$n written, then 255 on"; }
want lid && { mac lid PowerBook5,4 i2c 80 255 4; update; starts 48 "sleep 3; printf '\\005' > /mac/env; sleep 22; tail -n 1 /mac/written > /mac/closed; cut -d' ' -f1 /proc/uptime > /mac/opened; printf '\\004' > /mac/env"; show "" 200
	ok "its lid closed: dark" "$(cut -d' ' -f2 "$M/mac/closed")" 0; ok "and opened again" "${END#* then }" "255 on"; }

[ -z "$ours" ] || {
echo "== Ours (0.8.1a-r100)"
# since WHAT: seconds from the time noted in /mac/WHAT until the last level, and the levels written.
since() { awk 'NR == FNR {t = $1; next} $1 > t {l = $1 - t; s = s " " $2} END {printf "%.0f s:%s", l, s}' "$M/mac/$1" "$M/mac/written"; }
key() { echo "printf '\\0\\0\\0\\0\\0\\0\\0\\0\\0\\1\\0\\$(printf %03o $1)\\0\\0\\0\\1' > /mac/keys"; }
want lid && { ok "the lid opened: bright in" "$(M=$T/lid; [ "$(since opened | sed 's/ s:.*//')" -le 3 ] && echo "3 s at most" || since opened)" "3 s at most"; (M=$T/lid; echo "      $(since opened)"); }
want keys && { mac keys PowerBook5,4 i2c 80 255 4; update; starts 4 "sleep 5; cut -d' ' -f1 /proc/uptime > /mac/down; $(key 224); sleep 3; $(key 224); sleep 3"
	echo "      $(since down)"; ok "the key for darker, twice" "$(tail -n 1 "$M/mac/written" | cut -d' ' -f2)" 223; }
want keyboard && { mac keyboard PowerBook5,6 i2c 0 255 0; update; starts 6 "sleep 55; tail -n 1 /mac/keyboard > /mac/k1; sleep 15; tail -n 1 /mac/keyboard > /mac/k2; $(key 30); sleep 2; tail -n 1 /mac/keyboard > /mac/k3
		sleep 68; tail -n 1 /mac/keyboard > /mac/k4; printf '\\004' > /mac/env; sleep 4; tail -n 1 /mac/keyboard > /mac/k5"; show "" 200
	lit() { [ "$(cat "$M/mac/$1")" -gt 0 ] && echo lit || echo off; }
	ok "in the dark on the battery, at rest: the keyboard after 55 s, after 70, after a key; again after 68, and on the mains" "$(lit k1) $(lit k2) $(lit k3) $(lit k4) $(lit k5)" "lit off lit off lit"
	ok "and the same light as before" "$(cat "$M/mac/k3" "$M/mac/k5" | uniq)" "$(cat "$M/mac/k1")"; ok "the screen all the time" "$END" "1 written, then 255 on"; }
want own-dim && { mac own-dim PowerBook5,4 i2c 80 255 0; update; sed -i 's/^onBattery_DimTime=.*/onBattery_DimTime=100/' "$M/etc/pbbuttonsd.cnf"; starts 6 "sleep 16; cut -d' ' -f1 /proc/uptime > /mac/pressed; $(key 30)"
	echo "      $(since pressed)"; ok "an owner who has it dim after 10 s: it does, and a key brings it back" "$(awk '$2 == 1 {d = 1} END {print d + 0, $2}' "$M/mac/written")" "1 255"; }
}

echo "== Macs without a sensor: nothing may be written, before or after"
for m in PowerBook6,8 PowerBook6,5 PowerBook3,5 PowerMac10,1; do
	want "$m" || continue
	mac "$m-was" $m none 0 255 4; starts 8; was=$END; mac "$m-is" $m none 0 255 4; update; starts 8; ok "$m" "$was; $END" "0 written, then 255 on; 0 written, then 255 on"
done

echo "== The setting"
want once && { mac once PowerBook5,4 i2c 80 255 4; cp "$M/etc/pbbuttonsd.cnf" "$T/cnf"; update
	ok "two lines change, and for each one says why" "$(diff "$T/cnf" "$M/etc/pbbuttonsd.cnf" | grep -c '^[<>]') $(set_to) $(rests)" "6 off 0"
	cp "$M/etc/pbbuttonsd.cnf" "$T/cnf"; update; ok "again: nothing more" "$(cmp "$T/cnf" "$M/etc/pbbuttonsd.cnf" && set_to)" off
	sed -i -e 's/^LCD_AutoadjMode=.*/LCD_AutoadjMode=linear/' -e 's/^onBattery_DimTime=.*/onBattery_DimTime=600/' "$M/etc/pbbuttonsd.cnf"; update
	ok "an owner who has it follow and dim again afterwards keeps that" "$(set_to) $(rests)" "linear 600"
	mac hand PowerBook5,4 i2c 80 255 4; sed -i 's/^LCD_AutoadjMode=.*/LCD_AutoadjMode=hysteresis/; s/^onBattery_DimTime=.*/onBattery_DimTime=1200/' "$M/etc/pbbuttonsd.cnf"; update
	ok "one who had chosen hysteresis and two minutes too" "$(set_to) $(rests)" "hysteresis 1200"
	mac own PowerBook5,4 i2c 80 255 4; echo 'rc_need="localmount"' >> "$M/etc/conf.d/pbbuttonsd"; update; ok "with a conf.d/pbbuttonsd of the owner's own, which lacks the other half: left alone" "$(set_to)" linear; }
echo; [ $fail = 0 ] && echo "all as it should be" || echo "NOT as it should be"
exit $fail
