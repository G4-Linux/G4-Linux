#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Disk Utility only changes the very disk that was chosen, in the forge VM (as root, x86-64),
# on image files only. A "stick" is unplugged and another put in under the same /dev name
# while Disk Utility asks; the second must be left byte for byte as it was. First the
# helper (erase, restore, First Aid, burn, blank), then the app itself on a screen of its
# own (erase, First Aid, restore, partition), with the swap before the click and again at every step the
# app goes through after it, each beside the same thing without the swap, which must work.
#   bin/forge run sudo scripts/tests/diskutil-identity.sh [helper|app|keys]
# ONLY=erase, firstaid, restore, add, delete, shrink or grow: that part of the app's. SHOTS=a folder for screenshots.
# CFLAGS_EXTRA=-fsanitize=address: built with it.
set -u
[ "$(id -u)" = 0 ] || { echo "run as root, in the VM"; exit 1; }
REPO=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d /var/tmp/du-identity.XXXXXX) || exit 1
S=$T/sticks; mkdir -p $S $T/src $T/bin $T/home $T/run; chmod 700 $T/run
WHO=${SUDO_UID:-1000}
chmod 755 $T; chown $WHO $S       # (the helper works on a stand-in disc as whoever asked)
EV=$T/events; mkdir $EV; : > $T/script.log
# A loop device of its own, with a number nobody's "losetup -f" is given: between two sticks
# the name is free, and in a shared VM another could take it.
loopctl() { python3 -c 'import fcntl, os, sys; fcntl.ioctl(os.open("/dev/loop-control", os.O_RDWR), int(sys.argv[1], 16), int(sys.argv[2]))' $1 ${N#loop}; }
N=loop$((10000 + $$ % 50000)); D=/dev/$N; loopctl 4C80 || exit 1
XPID="" APP="" ok=0 bad=0
detach() { local l; for l in $(losetup -l -n -O NAME,BACK-FILE | awk -v t="$T/" 'index($2, t) == 1 { print $1 }'); do umount $l ${l}p* 2>/dev/null; losetup -d $l; done; }
quit_app() { [ -n "$APP" ] && kill $APP 2>/dev/null && wait $APP 2>/dev/null; APP=""; }
finish() { quit_app; [ -n "$XPID" ] && kill $XPID 2>/dev/null; detach; gone 50; loopctl 4C81; rm -r "${T:?}"; }
trap finish EXIT
pass() { echo "PASS  $*"; ok=$((ok + 1)); }
fail() { echo "FAIL  $*"; bad=$((bad + 1)); }

cp $REPO/apps/diskutil/* $T/src/ && make -s -C $T/src TEST_DIR=$S LIBEXECDIR=$T/bin CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" g4-diskutil-test g4-diskutil-helper-test > $T/make.log 2>&1 || { tail -20 $T/make.log; exit 1; }
cp $T/src/g4-diskutil-helper-test $T/bin/g4-diskutil-helper
# In place of pkexec (the test is root already; diskutil-helper.sh tests the real one).
printf '#!/bin/sh\necho "$*" >> %s/asked\nexec env PKEXEC_UID=%s "$@"\n' $T $WHO > $T/bin/pkexec; chmod +x $T/bin/pkexec

# What the app and the helper must come to by themselves (ident.h)
ident() {
	local d=/sys/class/block/${1##*/} part=""
	[ -f "$1" ] && { echo "file-$(stat -c %i "$1")"; return; }
	[ -e $d/partition ] && { part="@$(cat $d/start)+$(cat $d/size)"; d=$(dirname "$(readlink -f $d)"); }
	echo "$(cat $d/diskseq):$(($(cat $d/size) * 512)):$part"
}
# stick NAME: a stick with one ext4 volume; new each time
stick() {
	rm -f "$S/$1.img"; truncate -s 300M "$S/$1.img"
	printf 'label: dos\n2048,400000,83\n' | sfdisk -q --no-reread "$S/$1.img" 2>/dev/null
	mkfs.ext4 -q -F -L "$1" -E offset=1048576 "$S/$1.img" 200000k 2>/dev/null
}
gone() { for _ in $(seq ${1:-300}); do [ -e /sys/block/$N/loop ] || return 0; sleep .1; done; return 1; }
sum() { sync; sha1sum < "$S/$1.img"; }
plug() { losetup -P $D "$S/$1.img" || exit 1; udevadm settle; }                 # into the same name
swap() { umount ${D}p* 2>/dev/null; losetup -d $D; for _ in $(seq 50); do [ -e /sys/block/$N/loop ] || break; sleep .1; done; plug "$1"; }
H() { env -i PKEXEC_UID=$WHO $T/bin/g4-diskutil-helper "$@" < "${IN:-/dev/null}" > $T/out 2> $T/err; st=$?; msg=$(tail -1 $T/err); }

helper_tests() {
	echo "== the helper"
	stick Chosen; stick Other; plug Chosen
	head -c 20000000 /dev/urandom > $T/image; local before id op dev
	before=$(sum Chosen)
	H erase $D mbr fat32 X;          [ $st = 2 ] && pass "erase without saying which disk: refused" || fail "no id: $st $msg"
	H erase $D mbr fat32 id=1:2:3;   [ $st = 2 ] && pass "a name like an identity isn't taken for one" || fail "name id: $st $msg"
	H first-aid ${D}p1 repair;       [ $st = 2 ] && pass "First Aid without it: refused" || fail "fa no id: $st $msg"
	[ "$(sum Chosen)" = "$before" ] && pass "and nothing was written" || fail "the stick changed"
	for op in "erase $D mbr fat32 X" "erase $D gpt ext4 X" "erase ${D}p1 - fat32 X" "restore $D" "restore $D verify" "first-aid ${D}p1 repair"; do
		set -- $op; dev=$2
		swap Chosen; id=$(ident $dev); swap Other; before=$(sum Other)
		IN=$T/image H $op "id=$id"
		[ $st = 1 ] && [[ $msg == *"isn't the disk that was chosen any more"*"Nothing was changed" ]] && [ "$(sum Other)" = "$before" ] &&
			pass "$1 ${dev##*/} ${3:-}, another stick there now: refused, that stick as it was" || fail "$op after a swap: $st $msg"
	done
	# The same stick taken out and put back is a new one, too: its volumes may have changed
	swap Chosen; id=$(ident $D); swap Chosen; H erase $D mbr fat32 X "id=$id"
	[ $st = 1 ] && pass "the same stick, out and in again: refused" || fail "replugged: $st"
	id=$(ident ${D}p1); printf 'label: dos\n4096,300000,83\n' | sfdisk -q $D 2>/dev/null; udevadm settle; before=$(sum Chosen)
	H erase ${D}p1 - fat32 X "id=$id"
	[ $st = 1 ] && [ "$(sum Chosen)" = "$before" ] && pass "a partition that has moved: refused" || fail "moved partition: $st $msg"
	stick Chosen; swap Chosen
	# hold: the name stays the disk's own while it lasts, and it ends by itself
	local n p2; hold_it() { exec 8> >(exec env -i PKEXEC_UID=${2:-$WHO} $T/bin/g4-diskutil-helper hold $D "id=$1" > $T/held 2> $T/held.err); for n in $(seq 150); do [ -s $T/held ] || [ -s $T/held.err ] && break; sleep .1; done; }
	id=$(ident $D); hold_it "$id"
	grep -q '^I held' $T/held && pass "hold: held" || fail "hold: $(cat $T/held.err)"
	mkdir -p $T/mnt; mount ${D}p1 $T/mnt && umount $T/mnt && pass "... it can still be mounted and unmounted" || fail "mount while held"
	udisksctl mount --no-user-interaction -b ${D}p1 > /dev/null && udisksctl unmount --no-user-interaction -b ${D}p1 > /dev/null && pass "... and through udisks" || fail "udisks mount while held"
	H hold $D "id=$id"; [ $st = 1 ] && [[ $msg == *"another task"* ]] && pass "... a second hold on the same disk: refused" || fail "second hold: $st $msg"
	losetup -d $D; gone 10 && fail "the name was given up while held" || pass "... pulled out: the name stays taken"
	exec 8>&-; gone 100 && pass "... let go: the name is free" || fail "still held after its pipe closed"
	plug Chosen; hold_it "$id"; grep -q "isn't the disk that was chosen" $T/held.err && pass "hold: another disk there now: refused" || fail "hold after a swap: $(cat $T/held $T/held.err)"; exec 8>&-
	touch $S/short-holds; id=$(ident $D); hold_it "$id"; sleep 8; rm $S/short-holds; losetup -d $D; gone 100 && pass "hold: nothing heard for a while (5 s here, 180 s really): it ends" || fail "a silent hold lasts"; exec 8>&-; plug Chosen
	for n in 0 1 2 3; do exec {p2}>> $S/holds/person-$WHO-$n; flock -n $p2; done; hold_it "$(ident $D)"; grep -q "too many" $T/held.err && pass "hold: a fifth for one person: refused" || fail "fifth hold: $(cat $T/held $T/held.err)"; exec 8>&-
	hold_it "$(ident $D)" 65534; grep -q '^I held' $T/held && pass "... another person's isn't counted with them" || fail "other person: $(cat $T/held.err)"; exec 8>&-; for n in $(seq 10 25); do eval "exec $n>&-"; done
	local fixed=$(lsblk -dno NAME,TYPE,RM | awk '$2 == "disk" && $3 == 0 && $1 !~ /^loop/ { print $1; exit }')
	[ -z "$fixed" ] || { H hold /dev/$fixed "id=$(ident /dev/$fixed)"; [ $st = 1 ] && [[ $msg == *"isn't a "* ]] && pass "hold: a disk inside the Mac: refused" || fail "hold $fixed: $st $msg"; }
	H erase ${D}p1 - fat32 VOLUME "id=$(ident ${D}p1)"; [ $st = 0 ] && [ "$(blkid -p -o value -s LABEL ${D}p1)" = VOLUME ] && pass "the right volume: erased" || fail "erase volume: $st $msg"
	H first-aid ${D}p1 repair "id=$(ident ${D}p1)";     [ $st = 0 ] && pass "the right volume: First Aid" || fail "first aid: $st $msg"
	H erase $D gpt ext4 Whole "id=$(ident $D)";         [ $st = 0 ] && [ "$(blkid -p -o value -s LABEL ${D}p1)" = Whole ] && pass "the right disk: erased, with a volume" || fail "erase: $st $msg"
	IN=$T/image H restore $D verify "id=$(ident $D)";   [ $st = 0 ] && cmp -s -n 20000000 $T/image $D && pass "the right disk: restored and read back" || fail "restore: $st $msg"
	if command -v cdrskin > /dev/null && command -v xorriso > /dev/null; then
		local d=$S/A.cdrw.disc; : > $d; chown $WHO $d; H disc-info $d; id=$(sed -n 's/^I id //p' $T/out)
		[ "$id" = "$(ident $d)" ] && pass "disc-info says which disc it is" || fail "disc id: '$id'"
		head -c 3000000 /dev/urandom > $S/another; chown $WHO $S/another; mv $S/another $d; before=$(sha1sum < $d)
		IN=$T/image H burn $d 0 blank "id=$id"; [ $st = 1 ] && [ "$(sha1sum < $d)" = "$before" ] && pass "another disc in the drive: not erased, not burned" || fail "burn: $st $msg"
		H blank $d "id=$id"; [ $st = 1 ] && [ "$(sha1sum < $d)" = "$before" ] && pass "nor blanked" || fail "blank: $st $msg"
		IN=$T/image H burn $d 0 blank "id=$(ident $d)"; [ $st = 0 ] && pass "the disc looked at: erased and burned" || fail "burn right: $st $msg"
		rm -f $d
	else echo "SKIP  discs (no cdrskin and xorriso)"; skipped=1; fi
	losetup -d $D
}

# ---- The app ----
start_x() {
	exec 3< <(exec Xvfb -displayfd 1 -screen 0 1024x768x24 -nolisten tcp 2>/dev/null); XPID=$!; local n; read -r n <&3
	export DISPLAY=:$n HOME=$T/home XDG_RUNTIME_DIR=$T/run XDG_CONFIG_HOME=$T/home XDG_CACHE_HOME=$T/home NO_AT_BRIDGE=1
	export G4_DISKUTIL_NO_UNIQUE=1 G4_DISKUTIL_TEST_STICKS=$S PATH=$T/bin:$PATH
}
# app DEVICE SHEET [STEP]: started with the sheet open. Nothing goes by the clock: its button
# is pressed at press, and at STEP (a "reached" line of its log) it waits for go.
app() { rm -f $EV/*; : > $T/asked; local sheet=$2 part="" format=fat32
	case $2 in hfs) sheet=erase format=hfsplus ;; add|delete|shrink|grow) sheet=partition part=$2 ;; esac
	G4_DISKUTIL_TEST_PART=$part G4_DISKUTIL_TEST_FORMAT=$format G4_DISKUTIL_TEST_EVENTS=$EV G4_DISKUTIL_TEST_STOP=${3:-} G4_DISKUTIL_TEST_PRESS=1 G4_DISKUTIL_TEST_IMAGE=$T/image $T/src/g4-diskutil-test --select "$1" --sheet "$sheet" > $T/app.log 2>&1 & APP=$!
	until_log "\(sheet shown\|reached ${3:-nothing}\$\)"; }
say() { echo "T $(date +%s.%3N) script: $*" >> $T/script.log; }
until_log() { for _ in $(seq 1800); do grep -q "app: $1" $T/app.log && return; kill -0 $APP 2>/dev/null || break; sleep .1; done; echo "note  the app never said: $1"; return 1; }
press() { say press; touch $EV/press; }
go() { say go; touch $EV/go; }
finished() { until_log finished; alive && up=1 || up=0; }
times() { sort -k2n $T/script.log $T/app.log | grep '^T ' | cut -c1-200; }
# The stick is pulled out and another put in, as far as the kernel lets it: a disk that's held
# keeps its name, and the other gets another one.
pull() {
	say "swap begins"; umount ${D}p* 2>/dev/null; losetup -d $D; how="another name"
	gone 20 && losetup -P $D $S/Other.img && how="same name"
	udevadm settle; say "swap done ($how)"
}
# A volume that needs repairing: a wrong count of links to its lost+found
damage() { local o=$T/part; dd if="$S/$1.img" of=$o bs=1M skip=1 count=200 status=none && debugfs -w -R "set_inode_field <11> links_count 9" $o > /dev/null 2>&1 && dd if=$o of="$S/$1.img" bs=1M seek=1 conv=notrunc status=none; rm -f $o; }
sound() { e2fsck -f -n $1 > /dev/null 2>&1; }
shot() { [ -n "${SHOTS:-}" ] && mkdir -p "$SHOTS" && import -window root "$SHOTS/$1.png" 2>/dev/null; }
alive() { kill -0 $APP 2>/dev/null; }
app_tests() {
	echo "== the app"
	systemctl start udisks2; start_x
	head -c 20000000 /dev/urandom > $T/image
	local before up t steps step how
	new_sticks() { quit_app; umount ${D}p* 2>/dev/null; losetup -d $D 2>/dev/null; gone; stick Chosen; stick Other; [ $1 != firstaid ] || { damage Chosen; damage Other; }; plug Chosen; before=$(sum Other); : > $T/script.log; }
	untouched() { [ "$(sum Other)" = "$before" ] && [ $up = 1 ] && grep -q "app: finished failed" $T/app.log && { [ $1 = restore ] || ! grep -qv 'helper hold ' $T/asked; }; }   # (restore is all the helper's, which refuses)
	for t in "$D erase" "${D}p1 erase" "${D}p1 firstaid" "$D restore" "$D add" "$D delete" "$D shrink" "$D grow"; do
		set -- $t
		[ -z "${ONLY:-}" ] || [ "$2" = "$ONLY" ] || continue
		new_sticks $2
		[ $2 != firstaid ] || ! sound ${D}p1 || fail "the test's damaged volume isn't damaged"
		app $1 $2; shot $2-${1#$D}-1; press; finished; shot $2-${1#$D}-2
		steps=$(sed -n 's/.* app: reached //p' $T/app.log); quit_app
		case $2 in
		erase) [ "$(blkid -p -o value -s TYPE ${D}p1)" = vfat ] ;;
		firstaid) sound ${D}p1 ;;
		add) [ "$(blkid -p -o value -s TYPE ${D}p2)" = vfat ] ;;
		delete) [ ! -e ${D}p1 ] ;;
		shrink) [ "$(cat /sys/block/$N/${N}p1/size)" = 307200 ] && sound ${D}p1 ;;
		grow) [ "$(cat /sys/block/$N/${N}p1/size)" = 512000 ] && sound ${D}p1 ;;
		restore) cmp -s -n 20000000 $T/image $D ;;
		esac && [ $up = 1 ] && pass "$2 ${1#/dev/}, the same stick: done" || { fail "$2 $1 didn't work (app $up)"; grep -v "^$" $T/app.log | tail -40; }
		new_sticks $2; app $1 $2; pull; press; finished; shot $2-${1#$D}-3
		untouched $2 && [ "$how" = "same name" ] && pass "$2 ${1#/dev/}, another stick there before the click: left as it was" || { fail "$2 $1 after a swap ($how): the other stick $([ "$(sum Other)" = "$before" ] && echo whole || echo CHANGED), app $up, helper asked: $(cat $T/asked)"; times; }
		for step in $steps; do
			new_sticks $2; app $1 $2 $step; press; until_log "reached $step" || { fail "$2 $1 never came to $step"; continue; }
			pull; go; finished; quit_app
			[ "$(sum Other)" = "$before" ] && [ $up = 1 ] && pass "$2 ${1#/dev/}, swapped at $step (the other got $([ "$how" = "same name" ] && echo the same || echo another) name): the other left as it was" || { fail "$2 $1 swapped at $step ($how): the other stick $([ "$(sum Other)" = "$before" ] && echo whole || echo CHANGED), app $up"; times; }
		done
	done
	# A Mac OS Extended disk made here is noted, for Files (which else warns of what a copy off it may lack)
	if command -v mkfs.hfsplus > /dev/null; then
		new_sticks hfs; app $D hfs; press; finished
		for _ in $(seq 150); do grep -qs "^made ." $T/home/g4linux/mac-disks && break; sleep .1; done; shot hfs
		steps=$(blkid -p -o value -s UUID ${D}p1); [ -n "$steps" ] && grep -qx "made $steps" $T/home/g4linux/mac-disks && pass "a Mac OS Extended disk made here is noted" || { fail "made: '$steps', $(cat $T/home/g4linux/mac-disks 2>&1)"; tail -20 $T/app.log; }
	else echo "SKIP  Mac OS Extended (no mkfs.hfsplus)"; skipped=1; fi
	quit_app; umount ${D}p* 2>/dev/null; losetup -d $D 2>/dev/null
}

# Escape cancels, and Return in a sheet that has just opened erases nothing.
key_tests() {
	echo "== the keyboard"
	systemctl start udisks2; [ -n "$XPID" ] || start_x
	head -c 20000000 /dev/urandom > $T/image; plug_new() { quit_app; umount ${D}p* 2>/dev/null; losetup -d $D 2>/dev/null; gone; stick Chosen; plug Chosen; before=$(sum Chosen); : > $T/script.log; }
	key() { xdotool windowfocus --sync "$(xdotool search --onlyvisible --name '^Disk Utility$' | tail -1)"; xdotool key "$1"; }
	local before t i
	for t in "$D erase" "${D}p1 erase" "$D restore"; do
		set -- $t
		plug_new; app $1 $2; key Escape
		for i in $(seq 300); do grep -q 'app: sheet closed' $T/app.log && break; sleep .1; done; shot key-Escape-$2-${1#$D}
		grep -q 'app: sheet closed' $T/app.log && ! grep -q 'app: finished' $T/app.log && [ "$(sum Chosen)" = "$before" ] && alive && pass "Escape cancels $2 ${1#/dev/}" || { fail "Escape in $2 $1"; times; }
		plug_new; app $1 $2; key Return; sleep 5; shot key-Return-$2-${1#$D}
		grep -q "app: udisks \(Format\|Unmount\)" $T/app.log; i=$?; quit_app
		[ $i != 0 ] && [ ! -s $T/asked ] && [ "$(sum Chosen)" = "$before" ] && pass "Return at once in $2 ${1#/dev/}: nothing written" || { fail "Return in $2 $1: $([ "$(sum Chosen)" = "$before" ] && echo untouched || echo WRITTEN TO)"; times; }
	done
	losetup -d $D
}

case "${1:-all}" in
keys) key_tests ;;
helper) helper_tests ;;
app) app_tests ;;
*) helper_tests; app_tests; key_tests ;;
esac
echo "== $ok passed, $bad failed${skipped:+, SOME SKIPPED}"
[ $bad = 0 ] || exit 1
[ -z "${skipped:-}" ] || exit 77     # (nothing failed, but not all of it was tested)
