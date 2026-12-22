#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Backups' window, natively in the forge VM, on a screen of its own (Xvfb :253, 1024x768), with a loop-file disk, a
# made-up home folder and the test engine (a stand-in for pkexec runs it as root for the made-up person).
#   backups-app.sh build | flow | idle | data | start [ARGS] | shot NAME | x CMD... | engine ARGS... | stop | quit
#   BK_DARK=1: Dark.   Screenshots: BK_OUT/NAME.png.   BK_DIR, BK_DISPLAY: for a second run beside another
# Run in the VM: bin/forge run scripts/tests/backups-app.sh build
set -u
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
REPO="${G4_REPO:-$SRC}"
T=${BK_DIR:-/var/tmp/g4-backups-app}
B=$T/build
BR=$HOME/work/buildroot-ppc
OUT="${BK_OUT:-$REPO/out/backups/shots}"
U=$(id -u); G=$(id -g)
H=$T/home
. "$SRC/scripts/tests/own-procs.sh"
mkdir -p $H $T/runtime $T/share/themes $T/bin "$OUT"; chmod 700 $T/runtime
ln -sfn "$SRC/branding/desktop/theme" $T/share/themes/G4
# (its disks' UUIDs are this folder's own: with those of another run at the same time, each would be the other's false one)
[ -s $T/uuids ] || { cat /proc/sys/kernel/random/uuid /proc/sys/kernel/random/uuid > $T/uuids; }
U1=$(sed -n 1p $T/uuids) U2=$(sed -n 2p $T/uuids)
export DISPLAY=${BK_DISPLAY:-:253} HOME=$H XDG_CONFIG_HOME=$H/.config XDG_DATA_HOME=$H/.local/share XDG_CACHE_HOME=$T/cache
export XDG_RUNTIME_DIR=$T/runtime XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/local/share:/usr/share FONTCONFIG_FILE=$T/fonts.conf
export ASAN_OPTIONS=detect_leaks=0
export LANG=en_NZ.UTF-8 LC_ALL=en_NZ.UTF-8 NO_AT_BRIDGE=1 GTK_OVERLAY_SCROLLING=0 TZ=Pacific/Auckland G4_BACKUPS_NO_UNIQUE=1 GIO_USE_VFS=local
export G4_BACKUP_ENGINE=$B/backups/g4-backup-test G4_BACKUP_AS_ROOT=$T/bin/as-root G4_BACKUP_STATE_DIR=$T/root/var/lib/g4linux/backup
export G4_BACKUP_RUN_DIR=$T/root/run/g4-backup
unset DBUS_SESSION_BUS_ADDRESS
[ -f $T/bus ] && export DBUS_SESSION_BUS_ADDRESS="$(cat $T/bus)"
cat > $T/fonts.conf <<CONF
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$BR/usr/share/fonts/inter</dir><cachedir>$T/fccache</cachedir></fontconfig>
CONF
printf '#!/bin/sh\nexec sudo env PKEXEC_UID=%s "$@"\n' $U > $T/bin/as-root; chmod 755 $T/bin/as-root
# (never type into, or photograph, a screen that isn't ours)
ours() { alive xvfb && tr '\0' ' ' < /proc/$(cat $T/xvfb.pid)/cmdline | grep -q "^Xvfb $DISPLAY "; }
alive() { [ -f $T/$1.pid ] && kill -0 "$(cat $T/$1.pid)" 2>/dev/null; }
halt() { alive $1 && group_stop "$(cat $T/$1.pid)"; rm -f $T/$1.pid; }
look() {
	mkdir -p $H/.config/gtk-3.0
	printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\ngtk-shell-shows-menubar = true\ngtk-shell-shows-app-menu = true\n' > $H/.config/gtk-3.0/settings.ini
	[ "${BK_DARK:-0}" = 1 ] && printf 'gtk-application-prefer-dark-theme = true\n' >> $H/.config/gtk-3.0/settings.ini
	return 0
}
disk_off() {
	[ -f $T/loop ] && { sudo losetup -d "$(cat $T/loop)" 2>/dev/null; rm -f $T/loop; }
	return 0
}
disk_on() { sudo losetup --show -f $T/disk.img > $T/loop; sudo udevadm trigger --action=change --name-match="$(cat $T/loop)"; sudo udevadm settle; }
case "${1:-}" in
build)
	rm -rf $B; mkdir -p $B; cp -a "$SRC/apps/backups" "$SRC/apps/wm" $B/
	make -s -C $B/backups clean; make -s -C $B/backups g4-backups CFLAGS="${BK_CFLAGS:--O1 -g}" 2>&1 | tail -20
	# (the engine has a sanitized run of its own, backup-engine.sh --sanitize)
	make -s -C $B/backups test-engine TEST_ROOT=$T/root CPPFLAGS=-DFIRST_UID=500 CFLAGS="-O1 -g" 2>&1 | tail -20
	make -s -C $B/wm clean; make -s -C $B/wm CFLAGS=-O1 2>&1 | grep -E 'error' | head
	mkdir -p $T/share/icons/hicolor/128x128/apps; cp "$SRC/apps/backups/g4-backups.png" $T/share/icons/hicolor/128x128/apps/
	gcc -O1 -o $T/vmshot "$SRC/scripts/tests/vmshot.c" $(pkg-config --cflags --libs gtk+-3.0); ls $B/backups/g4-backups $B/wm/g4-wm ;;
data)
	disk_off; sudo rm -rf $T/root $H; mkdir -p $H/Documents/Letters $H/Pictures $H/Music $T/root/etc $T/root/var/log $T/root/run/g4-backup/desktop
	look
	printf 'aroha:x:%s:%s:Aroha Ngata:%s:/bin/bash\n' $U $G $H > $T/root/etc/passwd
	# (the engine looks for people from 1000 up: this VM's own is lower, so the build is told 500)
	printf '0123456789abcdef\n' > $T/root/etc/machine-id
	printf 'Kia ora Mere,\n\nThe tomatoes are in at last, and the boat is nearly painted.\n\nAroha\n' > $H/Documents/Letters/Mere.txt
	printf 'Milk\nBread\nFeijoas\n' > $H/Documents/Shopping.txt
	printf 'Chapter one.\n\nIt rained all the way to Takaka.\n' > "$H/Documents/The book.txt"
	head -c 900000 /dev/urandom > "$H/Music/Waiata.mp3"
	for w in aoraki-dusk; do convert "$SRC/branding/art/wallpapers/g4/$w.jpg" -resize 900x $H/Pictures/Aoraki.jpg; done
	rm -f $T/disk.img; truncate -s 400M $T/disk.img; mkfs.ext4 -q -F -L "Spare Disk" -U $U1 $T/disk.img; disk_on
	sudo sh -c "echo $((-9*86400)) > $T/root/clock"
	if [ "${2:-}" != bare ]; then
		sudo $G4_BACKUP_ENGINE setup $U1
		for d in 8 3 1 0; do
			sudo sh -c "echo $((-d*86400 - 5400)) > $T/root/clock"
			printf 'Day %s: a page more.\n' $d >> "$H/Documents/The book.txt"
			sudo $G4_BACKUP_ENGINE run
		done
		printf 'Rewritten today.\n' > "$H/Documents/The book.txt"; rm $H/Documents/Shopping.txt
	fi
	sudo rm -f $T/root/clock ;;
start)
	shift; look
	if ! ours; then
		[ -e /tmp/.X11-unix/X${DISPLAY#:} ] && { echo "display $DISPLAY is someone else's"; exit 1; }
		setsid Xvfb $DISPLAY -screen 0 1024x768x24 -nolisten tcp > $T/xvfb.log 2>&1 < /dev/null & echo $! > $T/xvfb.pid
		sleep 2; ours || { echo "display $DISPLAY didn't start"; exit 1; }
	fi
	if ! alive bus; then
		setsid dbus-daemon --session --nofork --print-address=1 > $T/bus 2>/dev/null < /dev/null & echo $! > $T/bus.pid
		sleep 1; export DBUS_SESSION_BUS_ADDRESS="$(cat $T/bus)"
	fi
	halt app; halt wm
	rm -f $T/app.log                # (or its "test: done" would be taken for this one's)
	if [ "${BK_DARK:-0}" = 1 ]; then xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "dark accent=#0a84ff"
	else xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "light accent=#007aff"; fi
	xsetroot -solid '#6d8296' 2>/dev/null
	setsid $B/wm/g4-wm > $T/wm.log 2>&1 < /dev/null & echo $! > $T/wm.pid
	sleep 1
	G4_BACKUPS_SLOW=${BK_SLOW:-1} setsid $B/backups/g4-backups "$@" > $T/app.log 2>&1 < /dev/null & echo $! > $T/app.pid
	# (each step waits for what it needs; then a moment for the last one's window)
	if [ -n "${G4_BACKUPS_TEST:-}" ]; then for i in $(seq 200); do grep -qs "^test: done" $T/app.log && break; alive app || break; sleep 1; done; sleep $((2 * ${BK_SLOW:-1}))
	else sleep $(( ${BK_SETTLE:-4} * ${BK_SLOW:-1} )); fi; alive app && echo started || { echo "not running"; cat $T/app.log; } ;;
shot) ours && $T/vmshot "$OUT/$2.png" && echo "$OUT/$2.png" ;;
x) shift; "$@" ;;
engine) shift; sudo $G4_BACKUP_ENGINE "$@" ;;
flow)
	# The window's own ways through, against the real engine and a loop disk: what a person does, and what's on disk after
	F=0; ok() { local i; for i in $(seq 40); do eval "$2" && { echo "PASS  $1"; return; }; sleep 1; done; if false; then echo "PASS  $1"; else echo "FAIL  $1"; F=1; fi; }
	me() { "$0" "$@" || { [ "$1" != start ] || ours || { echo "FAIL  no screen of our own"; exit 1; }; }; }
	xdotool() { ours || { echo "FAIL  no screen of our own"; exit 1; }; command xdotool "$@"; }
	# (a key is only for a question that's there: on a busy machine it can be a while)
	asked() { local i; for i in $(seq 90); do [ "$(xdotool search --onlyvisible --class g4-backups 2>/dev/null | wc -l)" -gt 1 ] && break; sleep 1; done; sleep 1; }
	D=$H/Documents; R=$G4_BACKUP_RUN_DIR/desktop
	export G4_BACKUP_TRASH=
	me data > /dev/null
	BK_SETTLE=5 me start --versions "$D/The book.txt"; me shot flow-versions
	kept='date=2,go=Documents,find=Documents/The book.txt,do=restore'
	G4_BACKUPS_TEST="$kept" BK_SETTLE=9 me start; asked; me shot flow-ask; xdotool key Return; sleep $((4 * ${BK_SLOW:-1})); me shot flow-kept
	ok "Keep Both: the one that's here stays" '[ "$(cat "$D/The book.txt")" = "Rewritten today." ]'
	ok "and the backup's is beside it" '[ "$(ls "$D" | grep -c "^The book")" = 2 ] && grep -q "Day 0" "$D"/The\ book?*.txt'
	G4_BACKUPS_TEST='date=2,go=Documents,find=Documents/Shopping.txt,do=restore' BK_SETTLE=10 me start
	ok "a deleted file comes back, without a question" 'grep -q Feijoas "$D/Shopping.txt"'
	ok "as its owner's" '[ "$(stat -c %u "$D/Shopping.txt")" = $U ]'
	G4_BACKUPS_TEST="$kept" BK_SETTLE=9 me start; asked; xdotool key Escape; sleep 3
	ok "Cancel changes nothing" '[ "$(ls "$D" | grep -c "^The book")" = 2 ]'
	T_=$H/.local/share/Trash/files
	G4_BACKUPS_TEST="$kept,wait=3,press=Replace" BK_SETTLE=14 me start
	ok "Replace: the backup's is there" 'grep -q "Day 0" "$D/The book.txt"'
	ok "and the one it replaced is in the Trash" 'grep -rqs "Rewritten today" "$T_"'
	# part of it can't be read by her: the one that's here isn't replaced
	mkdir -p $H/Shed; echo old > $H/Shed/a; echo secret > $H/Shed/b; sudo chown 0:0 $H/Shed/b; sudo chmod 600 $H/Shed/b
	sudo $G4_BACKUP_ENGINE run > /dev/null; sudo chown $U:$G $H/Shed/b; echo "newer work" > $H/Shed/b
	part='date=2,find=Shed,do=restore,wait=3,press=Replace,wait=4'
	G4_BACKUPS_TEST="$part" BK_SETTLE=16 me start; asked; me shot flow-part; xdotool key Return; sleep 3
	ok "Replace, and not all of it can be read: the one that's here stays" '[ "$(cat $H/Shed/b)" = "newer work" ] && [ -f $H/Shed/a ]'
	ok "and what could be read is beside it" 'cmp "$H"/Shed\ \(part*/a $H/Shed/a'
	G4_BACKUPS_TEST="$part,press=Move the Partial Copy to the Trash" BK_SETTLE=20 me start
	ok "or in the Trash, if that's chosen" '[ "$(ls -d "$H"/Shed* | wc -l)" = 2 ] && ls "$T_" | grep -q "^Shed (part"'
	# all of it, over the home folder there is
	echo "written since" > "$D/New.txt"; echo changed > "$D/Letters/Mere.txt"
	G4_BACKUPS_TEST='date=2,do=restore-all,press=Put Everything Back,wait=8,press=OK' BK_SETTLE=16 me start; me shot flow-all; me log
	ok "Restore Everything, back in place: what had changed is as it was" 'grep -q tomatoes "$D/Letters/Mere.txt"'
	ok "what it replaced is kept" 'grep -qs changed "$H"/Before\ Restoring*/Documents/Letters/Mere.txt'
	ok "and what's new stays" 'grep -q since "$D/New.txt"'
	# closing the window in the middle of that (its rsync is held up, so that there's a middle)
	kids() { local c; for c in $(cat /proc/${1:-0}/task/$1/children 2>/dev/null); do echo $c; kids $c; done; }
	hold() { local i k p; rm -f $T/held; for i in $(seq 2400); do p=$(for k in $(kids "$(cat $T/app.pid 2>/dev/null)"); do grep -qsx rsync /proc/$k/comm && echo $k; done)
		[ -n "$p" ] && { sudo kill -STOP $p; echo $p > $T/held; return; }; sleep .02; done; }
	go_on() { [ -s $T/held ] && sudo kill -CONT $(cat $T/held); }
	note="$H/Restoring Isn't Finished.txt"; all='date=2,do=restore-all,press=Put Everything Back,wait=5,do=close,wait=1'
	rm -rf "${H:?}"/Before\ Restoring* "${H:?}"/Shed\ \(part*
	head -c 90000000 /dev/urandom > $H/Music/Long.raw; long=$(md5sum < $H/Music/Long.raw); sudo $G4_BACKUP_ENGINE run > /dev/null
	rm $H/Music/Long.raw; hold & G4_BACKUPS_TEST=$all me start; wait $!; asked; me shot flow-closing
	xdotool key Return; sleep 3; go_on
	ok "Closed while everything's being put back: Return means Keep Restoring, and it's all put back" '[ "$(md5sum < $H/Music/Long.raw)" = "$long" ] && [ ! -e "$note" ]'
	ok "and the window's still there to say so" 'alive app'; asked; me shot flow-kept-on
	rm $H/Music/Long.raw; hold & G4_BACKUPS_TEST="$all,press=Stop,wait=1" me start; wait $!; go_on; asked; me shot flow-stopped
	ok "Stop: it isn't put back, and a note says that it isn't finished" '[ ! -e $H/Music/Long.raw ] && [ -s "$note" ] && alive app'
	xdotool key Return; ok "it's said, and then the window closes" '! alive app'
	rm -f "$note"
	mkdir -p $H/Elsewhere
	G4_BACKUPS_TEST="date=2,wait=2,list,do=restore-all,press=Into Another Folder…,wait=1,press=$H/Elsewhere,wait=1,press=Restore Here,wait=8,press=OK" BK_SETTLE=20 me start
	me shot flow-into; me log
	ok "a folder's things are listed by name" 'grep -qx "list: Documents Music Pictures Shed" $T/app.log'
	ok "Restore Everything into another folder" 'cmp "$H"/Elsewhere/Home\ Folder*/Documents/Letters/Mere.txt "$D/Letters/Mere.txt"'
	# named pipes, one of them a picture by its name: opened as files are, they'd keep the window waiting for somebody to write in them
	mkfifo "$D/Pipe" "$D/Pipe.png"; sudo $G4_BACKUP_ENGINE run > /dev/null
	G4_BACKUPS_TEST='date=2,go=Documents,find=Documents/Pipe,wait=1,find=Documents/Pipe.png,wait=1,list' BK_SETTLE=12 me start; me shot flow-pipe
	ok "named pipes are chosen: the window goes on" 'grep -qx "test: done" $T/app.log && grep -q "^list: .*Pipe" $T/app.log'
	rm "$D/Pipe" "$D/Pipe.png"
	# folders left out
	G4_BACKUPS_TEST="do=leave-out,wait=1,press=Add…,wait=1,press=$H/Music,wait=1,press=Leave Out,wait=1,press=Done" BK_SETTLE=10 me start; me shot flow-left
	ok "Leave Out: written down" 'grep -qx Music "$H/.config/g4linux/backup-leave-out"'
	sudo $G4_BACKUP_ENGINE run > /dev/null; new=$(sudo $G4_BACKUP_ENGINE list | tail -1 | cut -d" " -f1)
	rm -rf ${H:?}/Elsewhere/Pictures
	ok "and the next backup leaves it out" '! sudo env PKEXEC_UID=$U $G4_BACKUP_ENGINE restore $new Music --to $T 2> /dev/null && sudo env PKEXEC_UID=$U $G4_BACKUP_ENGINE restore $new Pictures --to $H/Elsewhere > /dev/null'
	# two that look the same (a picture to be looked at)
	truncate -s 400M $T/twin.img; mkfs.ext4 -q -F -L "Spare Disk" $T/twin.img; l4=$(sudo losetup --show -f $T/twin.img)
	sudo udevadm trigger --action=change --name-match=$l4; sudo udevadm settle
	G4_BACKUPS_TEST='do=disk' BK_SETTLE=5 me start; me shot flow-twins; me stop; sudo losetup -d $l4; rm -f $T/twin.img
	# another disk
	truncate -s 300M $T/two.img; mkfs.ext4 -q -F -L "Second Disk" -U $U2 $T/two.img; l2=$(sudo losetup --show -f $T/two.img)
	sudo udevadm trigger --action=change --name-match=$l2; sudo udevadm settle
	G4_BACKUPS_TEST="do=disk,wait=1,find-disk=$U2,press=Use This Disk" BK_SETTLE=14 me start; me shot flow-changed
	ok "Change Disk: backups go on the other one" 'sudo $G4_BACKUP_ENGINE status | grep -q "^uuid=$U2" && [ $(sudo $G4_BACKUP_ENGINE list | wc -l) = 1 ]'
	G4_BACKUPS_TEST="do=disk,wait=1,find-disk=$U1,press=Use This Disk" BK_SETTLE=14 me start
	me log; me shot flow-back
	ok "and back: the first one's backups are all there" '[ $(sudo $G4_BACKUP_ENGINE list | wc -l) -gt 4 ]'
	me stop; sudo losetup -d $l2
	# the commonest disk: FAT
	truncate -s 300M $T/fat.img; mkfs.vfat -n HOLIDAY $T/fat.img > /dev/null; l3=$(sudo losetup --show -f $T/fat.img); before=$(md5sum < $T/fat.img)
	sudo udevadm trigger --action=change --name-match=$l3; sudo udevadm settle
	fat=$(sudo blkid -p -o value -s UUID $l3)
	printf '#!/bin/sh\necho "$@" > %s/du.args\n' $T > $T/bin/g4-diskutil; chmod 755 $T/bin/g4-diskutil; rm -f $T/du.args; export PATH=$T/bin:$PATH
	G4_BACKUPS_TEST="do=disk,wait=1,find-disk=$fat" BK_SETTLE=6 me start; me shot flow-fat
	G4_BACKUPS_TEST="do=disk,wait=1,find-disk=$fat,press=Erase This Disk…,wait=4,press=Cancel" BK_SETTLE=5 me start; me shot flow-erase; sleep 4
	ok "a FAT disk: Cancel opens nothing" '[ ! -e $T/du.args ]'
	G4_BACKUPS_TEST="do=disk,wait=1,find-disk=$fat,press=Erase This Disk…,press=Open Disk Utility" BK_SETTLE=8 me start
	ok "Open Disk Utility: at its own erase sheet for that disk" 'grep -q -- "--erase-for-backups $l3 [0-9]*:314572800:" $T/du.args'
	ok "and nothing on it has changed" '[ "$(md5sum < $T/fat.img)" = "$before" ]'
	me stop; sudo losetup -d $l3
	n=$(sudo $G4_BACKUP_ENGINE list | wc -l)
	G4_BACKUPS_TEST='do=run' BK_SETTLE=12 me start; me shot flow-ran
	ok "Back Up Now makes one more" '[ $(sudo $G4_BACKUP_ENGINE list | wc -l) -gt $n ]'
	me stop; sleep 1
	ok "closing the window lets the disk go" '! grep -q "$(cat $T/loop)" /proc/[0-9]*/mounts 2>/dev/null'
	# a Mac with no backups, and a disk plugged in
	me data bare > /dev/null
	BK_SETTLE=5 me start; me shot flow-none; me stop
	printf 'uuid=%s\nlabel=Spare Disk\nsize=400000000\nusable=1\n' $U1 | sudo tee $R/offer > /dev/null
	BK_SETTLE=4 me start --offer; me shot flow-offer; xdotool key Escape; sleep 1
	ok "Not This Disk: nothing is set up" '! sudo $G4_BACKUP_ENGINE status | grep -q configured=1'
	BK_SETTLE=4 me start --offer; ok "and it isn't asked about again" '! alive app'
	rm -f $H/.config/g4linux/backup-asked
	BK_SETTLE=4 me start --offer; xdotool key Return; sleep 1; ok "Return, meant for something else, answers nothing" 'alive app && ! sudo $G4_BACKUP_ENGINE status | grep -q configured=1'
	xdotool key Tab Tab Return; sleep 14; me shot flow-offered
	ok "Use This Disk: it's set up" 'sudo $G4_BACKUP_ENGINE status | grep -q configured=1'
	ok "and the first backup is made" 'sudo $G4_BACKUP_ENGINE list | grep -q 000001'
	cp $T/app.log $T/flow.log; ok "nothing on the app's stderr" '! grep -E "CRITICAL|WARNING|Sanitizer|runtime error" $T/app.log'
	me stop; exit $F ;;
idle)
	# Left alone with its window open, a backup's files showing: how often it, and the g4-backup that holds the disk open for it, wake up
	"$0" data > /dev/null; G4_BACKUPS_TEST='date=2,go=Documents' BK_SETTLE=8 "$0" start
	woken() { local p n=0 k; for p in $(ps -o pid= -g "$(cat $T/app.pid)") $(pgrep -f "^$G4_BACKUP_ENGINE browse"); do for k in /proc/$p/task/*/status; do n=$((n + $(sed -n 's/^voluntary_ctxt_switches:[^0-9]*//p' $k))); done; done; echo $n; }
	sleep 15; a=$(woken); sleep 60; b=$(woken); echo "$((b - a)) wake-ups in a minute"
	grep -H VmHWM $(ps -o pid= -g "$(cat $T/app.pid)" | sed 's|^ *|/proc/|; s|$|/status|')
	[ $((b - a)) -le 6 ] && echo "PASS  idle" || { echo "FAIL  idle"; exit 1; } ;;
log) cat $T/app.log ;;
stop) halt app ;;
quit) halt app; halt wm; halt xvfb; halt bus; rm -f $T/bus; disk_off ;;
*) sed -n 3,9p "$0" ;;
esac
