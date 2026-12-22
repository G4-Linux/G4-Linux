#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What Backups' "Erase This Disk…" opens in Disk Utility: the Erase sheet for the very disk that was chosen, or none.
# In the forge VM, on a screen of its own (G4BE_DISPLAY), with image files in a folder of its own only: never a real disk.
# Disk Utility's test build (make test) shows the images as USB sticks. Each check prints ok or FAIL.
#   bin/forge run scripts/tests/backups-erase.sh
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
DPY=${G4BE_DISPLAY:-:255}; BR=$HOME/work/buildroot-ppc; OUT=${G4BE_OUT:-$REPO/out/backups-erase}
[ ! -e "/tmp/.X11-unix/X${DPY#:}" ] || { echo "display $DPY is in use"; exit 1; }
T=$(mktemp -d /var/tmp/g4-backups-erase.XXXXXX) || exit 1
S=$T/sticks; mkdir -p $S $T/home $T/config/gtk-3.0 $T/runtime $OUT; chmod 700 $T/runtime
. "$REPO/scripts/tests/own-procs.sh"
cp -r "$REPO/apps/diskutil" $T/diskutil
nice make -s -C $T/diskutil CFLAGS=-O1 test TEST_DIR=$S LIBEXECDIR=$T/bin > $T/make.log 2>&1 || { cat $T/make.log; exit 1; }
# Disk Utility's helper, its test build, and in pkexec's place (as in diskutil-identity.sh: it's root already)
mkdir $T/bin; cp $T/diskutil/g4-diskutil-helper-test $T/bin/g4-diskutil-helper
printf '#!/bin/sh\nexec env PKEXEC_UID=%s "$@"\n' $(id -u) > $T/bin/pkexec; chmod 755 $T/bin/pkexec
printf '#include "ident.h"\nint main(int c, char **v) { char b[IDENT_MAX]; ident_of(v[c - 1], b, sizeof b); puts(b); return 0; }\n' > $T/ident.c
gcc -I"$REPO/apps/backups" -o $T/ident $T/ident.c
unset G4_DISKUTIL_NO_UNIQUE
export DISPLAY=$DPY HOME=$T/home XDG_CONFIG_HOME=$T/config XDG_RUNTIME_DIR=$T/runtime XDG_CACHE_HOME=$T/cache LANG=C.UTF-8 NO_AT_BRIDGE=1
export XDG_DATA_DIRS=$BR/usr/share:/usr/local/share:/usr/share G4_DISKUTIL_SAY=1 G4_DISKUTIL_TEST_STICKS=$S
printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > $T/config/gtk-3.0/settings.ini
setsid Xvfb $DPY -screen 0 1024x768x24 -nolisten tcp > $T/xvfb.log 2>&1 < /dev/null & XV=$!
setsid dbus-daemon --session --nofork --print-address=1 > $T/bus 2> /dev/null < /dev/null & BUS=$!
sleep 2; export DBUS_SESSION_BUS_ADDRESS=$(cat $T/bus)
fails=0 APP= LOOPS=
ok() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1"; fails=$((fails + 1)); fi; }
stop() { [ -n "$APP" ] && group_stop "$APP"; APP=; sleep 1; }
finish() {
	stop; group_stop "$BUS" "$XV"
	for l in $LOOPS; do sudo losetup -d $l 2> /dev/null; loopctl 4C81 ${l#/dev/loop}; done
	[ $fails = 0 ] && sudo rm -rf --one-file-system "${T:?}" || echo "(left in $T)"
}
trap finish EXIT
image() {   # image NAME LABEL: 200 MB, a FAT partition called LABEL, and another
	truncate -s 200M $S/$1.img
	printf 'label: dos\nstart=2048, size=200000, type=c\nstart=204800, size=100000, type=c\n' | sfdisk -q $S/$1.img
	mkfs.vfat --offset 2048 -F 32 -n $2 $S/$1.img 100000 > /dev/null 2>&1; mkfs.vfat --offset 204800 -n KEEP $S/$1.img 50000 > /dev/null 2>&1
}
# (a number high up: whoever else attaches an image here takes the lowest that's free, which could be the one that has to stay ours)
loopctl() { sudo python3 -c 'import fcntl, sys; fcntl.ioctl(open("/dev/loop-control"), int(sys.argv[1], 16), int(sys.argv[2]))' $1 $2 2> /dev/null; }
attach() {
	local n
	for _ in 1 2 3 4 5; do n=$((200 + RANDOM % 700)); loopctl 4C80 $n; L=/dev/loop$n; sudo losetup -P $L $S/$1.img && break; done
	LOOPS="$LOOPS $L"; sudo udevadm settle; sleep 1
}
sum() { md5sum < $S/$1.img; }
said() { for _ in $(seq 60); do [ "$(grep -c '^backups: ' $T/app.log)" -ge "$2" ] && break; sleep .5; done; [ "$(grep '^backups: ' $T/app.log | tail -1)" = "backups: $1" ]; }
disku() { setsid ${AS:-} $T/diskutil/g4-diskutil-test "$@" >> $T/app.log 2>&1 < /dev/null & }
open_() { stop; : > $T/app.log; disku "$@"; APP=$!; }     # the first, that stays
again() { timeout 20 $T/diskutil/g4-diskutil-test "$@" >> $T/app.log 2>&1 < /dev/null; }     # a second start, as Backups does it
shot() { sleep 2; import -window root $OUT/$1.png; }

image a HOLIDAY; image b OTHER; attach a; P=${L}p1; id=$($T/ident $P); wasa=$(sum a) wasb=$(sum b)
ok "there's an identity to go by ($id)" '[[ "$id" == *:209715200:*@2048+200000 ]]'

open_ --erase-for-backups $P "$id"
ok "the FAT volume chosen: its Erase sheet" 'said "sheet $P" 1'; shot sheet
again --erase-for-backups $P "$id"
ok "asked again with that sheet open: says it's in use" 'said "busy $P" 2'; shot busy
stop
open_; sleep 4; again --erase-for-backups $P "$id"; r=$?
ok "Disk Utility open already: the sheet opens there" 'said "sheet $P" 1 && [ $r = 0 ]'; shot running
stop

open_; sleep 4; sudo losetup -d $L; sudo udevadm settle; sleep 1
again --erase-for-backups $P "$id"
ok "the disk has gone: no sheet, and it says so" 'said "gone $P" 1'; shot gone
sudo losetup -P $L $S/b.img; sudo udevadm settle; sleep 3
ok "another disk has its name now, with another identity" '[ -b $P ] && [ "$($T/ident $P)" != "$id" ]'
stop; open_; sleep 4; again --erase-for-backups $P "$id"
ok "...and gets no sheet, in the one that's running" 'said "gone $P" 1'
open_ --erase-for-backups $P "$id"
ok "...nor in a new one" 'said "gone $P" 1'; shot other
stop
idb=$($T/ident $P); sudo partx -d --nr 1 $L; sudo udevadm settle; sleep 1
open_ --erase-for-backups $P "$idb"
ok "a volume that's gone from a disk that's still there: no sheet for the whole disk" 'said "gone $P" 1'
stop
open_ --erase-for-backups $L ""
ok "no identity: no sheet" 'said "gone $L" 1'
stop; sudo losetup -d $L; sudo udevadm settle
ok "nothing was written to either" '[ "$(sum a)" = "$wasa" ] && [ "$(sum b)" = "$wasb" ]'

# And one erased, by hand: Tab from Name to Format, Cancel, Erase. (As root, whom nothing asks for a password.)
attach a; P=${L}p1; id=$($T/ident $P); keep=$(sudo md5sum ${L}p2)
AS="sudo -E env PATH=$T/bin:$PATH" open_ --erase-for-backups $P "$id"
if said "sheet $P" 1; then
	sleep 2; xdotool key Tab Tab Tab; shot before-erase; xdotool key space
	for _ in $(seq 60); do [ "$(sudo blkid -p -o value -s TYPE $P)" = ext4 ] && break; sleep 1; done
fi
shot erased
ok "Erase: the volume is ext4, called Backups" '[ "$(sudo blkid -p -o value -s TYPE $P)" = ext4 ] && [ "$(sudo blkid -p -o value -s LABEL $P)" = Backups ]'
ok "and the disk's other volume is as it was" '[ ${#keep} -gt 32 ] && [ "$(sudo md5sum ${L}p2)" = "$keep" ]'
sudo umount $P 2> /dev/null
echo "== $fails failed"
exit $fails
