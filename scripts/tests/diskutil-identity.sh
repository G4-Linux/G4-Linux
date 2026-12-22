#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Disk Utility only changes the very disk that was chosen, in the forge VM (as root, x86-64),
# on image files only. A "stick" is unplugged and another put in under the same /dev name
# while Disk Utility asks; the second must be left byte for byte as it was. First the
# helper (erase, restore, First Aid, burn, blank), then the app itself on a screen of its
# own (erase, First Aid, restore, partition), with the swap before the click and again at every step the
# app goes through after it, each beside the same thing without the swap, which must work.
#   bin/forge run scripts/tests/isolate.sh --disks sudo scripts/tests/diskutil-identity.sh [helper|app|slow|image|eject|unclear|keys|open]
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
# Loop devices of its own, with numbers nobody's "losetup -f" is given: between two sticks the name
# is free, and in a shared VM another could take it. The sticks go in as $N; $D2 is the name the
# other stick gets while the first one's is still held.
loopctl() { python3 -c 'import fcntl, os, sys; fcntl.ioctl(os.open("/dev/loop-control", os.O_RDWR), int(sys.argv[1], 16), int(sys.argv[2]))' $1 ${2#loop} 2>/dev/null; }
NAMES=""
new_name() { local i; for i in $(seq 20); do NEW=loop$((10000 + (RANDOM * 32768 + RANDOM) % 50000)); loopctl 4C80 $NEW && { NAMES="$NAMES $NEW"; return; }; done; echo "no loop device to be had"; exit 1; }
XPID="" APP="" ok=0 bad=0
detach() { local l; for l in $(losetup -l -n -O NAME,BACK-FILE | awk -v t="$T/" 'index($2, t) == 1 { print $1 }'); do umount $l ${l}p* 2>/dev/null; losetup -d $l; done; }
quit_app() { [ -n "$APP" ] && kill $APP 2>/dev/null && wait $APP 2>/dev/null; APP=""; }
finish() { local n; quit_app; [ -n "$XPID" ] && kill $XPID 2>/dev/null; detach; for n in $NAMES; do gone 50 $n; loopctl 4C81 $n || echo "note  /dev/$n is left: in use"; done; rm -r "${T:?}"; }
trap finish EXIT
new_name; N=$NEW D=/dev/$NEW; new_name; D2=/dev/$NEW
pass() { echo "PASS  $*"; ok=$((ok + 1)); }
fail() { echo "FAIL  $*"; bad=$((bad + 1)); }

cp $REPO/apps/diskutil/* $T/src/ && make -s -C $T/src TEST_DIR=$S LIBEXECDIR=$T/bin CFLAGS="-O1 -g ${CFLAGS_EXTRA:-}" g4-diskutil-test g4-diskutil-helper-test > $T/make.log 2>&1 || { tail -20 $T/make.log; exit 1; }
cp $T/src/g4-diskutil-helper-test $T/bin/g4-diskutil-helper
# In place of pkexec (the test is root already; diskutil-helper.sh tests the real one).
printf '#!/bin/sh\necho "$*" >> %s/asked\nexec env PKEXEC_UID=%s "$@"\n' $T $WHO > $T/bin/pkexec; chmod +x $T/bin/pkexec

# Mac OS Extended's tools: in a system of the test's own (isolate.sh --disks), G4 Linux's, out of the build root (for PowerPC: qemu runs them)
BR=$(getent passwd $WHO | cut -d: -f6)/work/buildroot-ppc
[ ! -f /run/disks ] || for t in mkfs.hfsplus fsck.hfsplus; do
	command -v $t > /dev/null || [ ! -x $BR/sbin/$t ] || { printf '#!/bin/sh\nexec env QEMU_LD_PREFIX=%s %s/sbin/%s "$@"\n' $BR $BR $t > /usr/sbin/$t && chmod 755 /usr/sbin/$t; }
done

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
gone() { local i; for i in $(seq ${1:-300}); do [ -e /sys/block/${2:-$N}/loop ] || return 0; sleep .1; done; return 1; }
# Both sticks out, and Disk Utility ended
away() { quit_app; umount ${D}p* ${D2}p* 2>/dev/null; losetup -d $D 2>/dev/null; losetup -d $D2 2>/dev/null; gone 100 ${D2#/dev/}; gone ${1:-300}; }
# Who has the disk open, or mounted in a namespace of its own (another program of this shared VM may, for a moment)
holders() {
	ls -l /proc/[0-9]*/fd 2>/dev/null | grep "$D" | head -5
	local f p ns seen=" "
	grep -l "$D" /proc/[0-9]*/mountinfo 2>/dev/null | while read -r f; do     # (one program for each namespace)
		p=${f#/proc/}; p=${p%%/*}; ns=$(readlink /proc/$p/ns/mnt 2>/dev/null) || continue
		[[ $seen == *" $ns "* ]] && continue
		seen="$seen$ns "; echo "mounted in $ns$([ "$ns" = "$(readlink /proc/self/ns/mnt)" ] && echo " (this one)"): $(tr '\0\n' '  ' 2>/dev/null < /proc/$p/cmdline | cut -c1-120)"
	done
}
sum() { sync; sha1sum < "$S/$1.img"; }
plug() { gone 900 || { echo "note  $D is still in use:"; holders; }; losetup -P $D "$S/$1.img" || exit 1; udevadm settle; }                 # into the same name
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
	local n p2; hold_it() { : > $T/held; : > $T/held.err; exec 8> >(env -i PKEXEC_UID=${2:-$WHO} $T/bin/g4-diskutil-helper hold $D "id=$1" 2> $T/held.err | cat > $T/held); HP=$!; for n in $(seq 150); do [ -s $T/held ] || [ -s $T/held.err ] && break; sleep .1; done; }
	# a hold that's refused, or soon ends: what it said (both its ends are pipes, as Disk Utility's are)
	hold_said() { msg=$(sleep 1 | env -i PKEXEC_UID=$WHO $T/bin/g4-diskutil-helper hold "$@" 2>&1 | tail -1); }
	holds() { pgrep -fc "^$T/bin/g4-diskutil-helper hold"; }
	id=$(ident $D); hold_it "$id"
	grep -q '^I held' $T/held && pass "hold: held" || fail "hold: $(cat $T/held.err)"
	mkdir -p $T/mnt; mount ${D}p1 $T/mnt && umount $T/mnt && pass "... it can still be mounted and unmounted" || fail "mount while held"
	# (udisks may only now be hearing of the stick)
	for n in $(seq 100); do udisksctl info -b ${D}p1 2>/dev/null | grep -q "MountPoints:" && break; sleep .1; done
	udisksctl mount --no-user-interaction -b ${D}p1 > /dev/null && udisksctl unmount --no-user-interaction -b ${D}p1 > /dev/null && pass "... and through udisks" || fail "udisks mount while held"
	hold_said $D "id=$id"; [[ $msg == *"another task"* ]] && pass "... a second hold on the same disk: refused" || fail "second hold: $st $msg"
	losetup -d $D; gone 10 && fail "the name was given up while held" || pass "... pulled out: the name stays taken"
	exec 8>&-; for n in $(seq 600); do kill -0 $HP 2>/dev/null || break; sleep .1; done; say "the helper ended"
	kill -0 $HP 2>/dev/null && fail "hold: still there a minute after its pipe closed"
	gone 600 && pass "... let go: the name is free" || { fail "the name isn't free a minute after the helper ended"; holders; }
	plug Chosen; hold_it "$id"; grep -q "isn't the disk that was chosen" $T/held.err && pass "hold: another disk there now: refused" || fail "hold after a swap: $(cat $T/held $T/held.err)"; exec 8>&-
	touch $S/short-holds; id=$(ident $D); hold_it "$id"; sleep 8; rm $S/short-holds; losetup -d $D; gone 100 && pass "hold: nothing heard for a while (5 s here, 180 s really): it ends" || fail "a silent hold lasts"; exec 8>&-; plug Chosen
	for n in 0 1 2 3; do exec {p2}>> $S/holds/person-$WHO-$n; flock -n $p2; done; hold_it "$(ident $D)"; grep -q "too many" $T/held.err && pass "hold: a fifth for one person: refused" || fail "fifth hold: $(cat $T/held $T/held.err)"; exec 8>&-
	hold_it "$(ident $D)" 65534; grep -q '^I held' $T/held && pass "... another person's isn't counted with them" || fail "other person: $(cat $T/held.err)"; exec 8>&-; for n in $(seq 10 25); do eval "exec $n>&-"; done
	id=$(ident $D); msg=$(env -i PKEXEC_UID=$WHO timeout 20 $T/bin/g4-diskutil-helper hold $D "id=$id" < /dev/zero 2>&1 | tail -1); [[ $msg == *"only Disk Utility"* ]] && pass "hold: words from /dev/zero, not a pipe: refused" || fail "hold from /dev/zero: $msg"
	sleep 20 | env -i PKEXEC_UID=$WHO timeout 10 $T/bin/g4-diskutil-helper hold $D "id=$id" 2>&1 > $T/out | grep -q "only Disk Utility" && pass "hold: into a file, whose closing isn't seen: refused" || fail "hold into a file"
	hold_it "$id"; n=$(pgrep -f "^$T/bin/g4-diskutil-helper hold"); (( (0x$(sed -n 's/^SigIgn:[[:space:]]*//p' /proc/$n/status) & 0x380000) == 0x380000 )) && pass "hold: Ctrl-Z can't stop it" || fail "hold: SIGTSTP isn't ignored"
	env -i PKEXEC_UID=65534 $T/bin/g4-diskutil-helper hold $D "id=$id" < <(sleep 3) 2>&1 | grep -q '^I held' && pass "hold: another person can hold the same disk" || fail "one person keeps a disk from another"
	exec 8>&-; for n in $(seq 100); do [ "$(holds)" = 0 ] && break; sleep .1; done
	for n in $(seq 20); do sleep 25 | env -i PKEXEC_UID=$WHO $T/bin/g4-diskutil-helper hold $D "id=$id" 2>&1 | cat > $T/many$n & done; for n in $(seq 80); do [ "$(cat $T/many* | grep -c 'too many')" = 16 ] && break; sleep .1; done
	[ "$(holds)" -le 4 ] && [ "$(cat $T/many* | grep -c 'I held')" = 1 ] && [ "$(cat $T/many* | grep -c 'too many')" = 16 ] && pass "hold: twenty at once from one person: one holds, three wait, the rest refused at once" || fail "twenty holds: $(holds) running, $(sort $T/many* | uniq -c)"
	for n in $(seq 600); do [ "$(holds)" = 0 ] && break; sleep .1; done; rm -f $T/many*
	touch $S/short-longest; hold_it "$id"; for n in $(seq 15); do echo >&8; sleep 1; [ "$(holds)" = 0 ] && break; done 2>/dev/null; rm $S/short-longest; [ "$(holds)" = 0 ] && grep -q '^I held' $T/held && pass "hold: a word every second for ever (5 s here, a day really): it ends" || fail "a hold without an end"; exec 8>&-
	# (A loop device on a file that isn't one of the sticks: this test's own, too)
	local fixed; truncate -s 64M $T/inside.img; fixed=$(losetup --show -f $T/inside.img); hold_said $fixed "id=$(ident $fixed)"; losetup -d $fixed
	[[ $msg == *"isn't a removable disk"* ]] && pass "hold: a disk that isn't removable: refused" || fail "hold $fixed: $msg"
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
		for op in "burn $d 0 blank" "blank $d"; do     # (put in when the right one has been read, just before it's written to)
			id=$(ident $d); head -c 3000000 /dev/urandom > $d.next; chown $WHO $d.next; before=$(sha1sum < $d.next)
			IN=$T/image H $op "id=$id"; [ $st = 1 ] && [ ! -e $d.next ] && [ "$(sha1sum < $d)" = "$before" ] && pass "${op%% *}: another disc put in while it was looked at: left as it was" || fail "$op, disc changed: $st $msg"
		done
		IN=$T/image H burn $d 0 blank "id=$(ident $d)"; [ $st = 0 ] && pass "the disc looked at: erased and burned" || fail "burn right: $st $msg"
		rm -f $d
	else echo "SKIP  discs (no cdrskin and xorriso)"; skipped=1; fi
	losetup -d $D
}

# ---- The app ----
start_x() {
	# (-noreset: a server starts afresh when its last program ends, and one started just then can lose its screen)
	exec 3< <(exec Xvfb -displayfd 1 -screen 0 1024x768x24 -nolisten tcp -noreset 2>/dev/null); XPID=$!; local n; read -r n <&3
	export DISPLAY=:$n HOME=$T/home XDG_RUNTIME_DIR=$T/run XDG_CONFIG_HOME=$T/home XDG_CACHE_HOME=$T/home NO_AT_BRIDGE=1
	export G4_DISKUTIL_NO_UNIQUE=1 G4_DISKUTIL_TEST_STICKS=$S PATH=$T/bin:$PATH DBUS_SESSION_BUS_ADDRESS=disabled:
}
# app DEVICE SHEET [STEP]: started with the sheet open. Nothing goes by the clock: its button
# is pressed at press, and at STEP (a "reached" line of its log) it waits for go.
app() { quit_app; rm -f $EV/*; : > $T/asked; : > $T/app.log; local sheet=$2 part="" format=fat32
	case $2 in hfs) sheet=erase format=hfsplus ;; add|delete|shrink|grow) sheet=partition part=$2 ;; esac
	G4_DISKUTIL_TEST_PART=$part G4_DISKUTIL_TEST_FORMAT=$format G4_DISKUTIL_TEST_EVENTS=$EV G4_DISKUTIL_TEST_STOP=${3:-} G4_DISKUTIL_TEST_PRESS=1 G4_DISKUTIL_TEST_IMAGE=$T/image $T/src/g4-diskutil-test --select "$1" --sheet "$sheet" >> $T/app.log 2>&1 & APP=$!
	until_log "\(sheet shown\|reached ${3:-nothing}\$\)"; }
say() { echo "T $(date +%s.%3N) script: $*" >> $T/script.log; }
until_log() { for _ in $(seq 1800); do grep -q "app: $1" $T/app.log && return; kill -0 $APP 2>/dev/null || break; sleep .1; done; echo "note  the app never said: $1 ($(alive && echo running || { wait $APP; echo "ended, $?"; }))"; tail -5 $T/app.log | cut -c1-300; return 1; }
press() { [ -n "${UNSEEN:-}" ] || grep -q 'app: sheet shown: ' $T/app.log || { fail "the test pressed before there was a sheet"; times; }; say press; touch $EV/press; }
go() { say go; touch $EV/go; }
finished() { until_log finished; alive && up=1 || up=0; }
times() { sort -k2n $T/script.log $T/app.log | grep '^T ' | cut -c1-200; }
# The stick is pulled out and another put in, as far as the kernel lets it: a disk that's held
# keeps its name, and the other gets another one.
pull() {
	say "swap begins"; local i
	for i in $(seq 30); do grep -q "^${D}p" /proc/mounts || break; umount ${D}p* 2>$T/umount.err; sleep .1; done
	! grep -q "^${D}p" /proc/mounts || echo "note  $(cat $T/umount.err)"
	losetup -d $D; how="another name"
	if gone 20; then losetup -P $D $S/Other.img && how="same name"
	else losetup -P $D2 $S/Other.img || fail "the other stick couldn't be put in at all"; fi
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
	new_sticks() { away; stick Chosen; stick Other; [ $1 != firstaid ] || { damage Chosen; damage Other; }; plug Chosen; before=$(sum Other); : > $T/script.log; }
	untouched() { [ "$(sum Other)" = "$before" ] && [ $up = 1 ] && grep -q "app: finished failed" $T/app.log && { [ $1 = restore ] || ! grep -qv 'helper hold ' $T/asked; }; }   # (restore is all the helper's, which refuses)
	for t in "$D erase" "${D}p1 erase" "${D}p1 firstaid" "$D restore" "$D add" "$D delete" "$D shrink" "$D grow"; do
		set -- $t
		[ -z "${ONLY:-}" ] || [ "$2" = "$ONLY" ] || continue
		new_sticks $2
		[ $2 != firstaid ] || ! sound ${D}p1 || fail "the test's damaged volume isn't damaged"
		app $1 $2; shot $2-${1#$D}-1; press; finished; shot $2-${1#$D}-2
		steps=$(sed -n 's/.* app: reached //p' $T/app.log | grep -v '^list$'); quit_app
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
			new_sticks $2; app $1 $2 $step; [ $step = drawn ] || grep -q "app: reached $step\$" $T/app.log || press; until_log "reached $step" || { fail "$2 $1 never came to $step"; continue; }
			pull; go; [ -e $EV/press ] || { until_log "sheet shown"; press; }; finished; quit_app
			[ "$(sum Other)" = "$before" ] && [ $up = 1 ] && pass "$2 ${1#/dev/}, swapped at $step (the other got $([ "$how" = "same name" ] && echo the same || echo another) name): the other left as it was" || { fail "$2 $1 swapped at $step ($how): the other stick $([ "$(sum Other)" = "$before" ] && echo whole || echo CHANGED), app $up"; times; }
		done
	done
	# A Mac OS Extended disk made here is noted, for Files (which else warns of what a copy off it may lack)
	if command -v mkfs.hfsplus > /dev/null; then
		new_sticks hfs; app $D hfs; press; finished
		for _ in $(seq 150); do grep -qs "^made ." $T/home/g4linux/mac-disks && break; sleep .1; done; shot hfs
		steps=$(blkid -p -o value -s UUID ${D}p1); [ -n "$steps" ] && grep -qx "made $steps" $T/home/g4linux/mac-disks && pass "a Mac OS Extended disk made here is noted" || { fail "made: '$steps', $(cat $T/home/g4linux/mac-disks 2>&1)"; tail -20 $T/app.log; }
	else echo "SKIP  Mac OS Extended (no mkfs.hfsplus)"; skipped=1; fi
	away
}

# A slow Mac: the app is held up while the stick is swapped, before it makes its list again and
# opens the sheet from it (list), when the sheet has been drawn, and when the click is waiting.
# Whatever the sheet says, only the stick it names may change.
slow_tests() {
	echo "== a slow Mac"
	systemctl start udisks2; [ -n "$XPID" ] || start_x
	head -c 20000000 /dev/urandom > $T/image; local n t step how before first said i
	for i in $(seq ${TIMES:-4}); do for step in list drawn pressed; do for t in "$D erase" "${D}p1 erase" "$D restore" "$D delete"; do
		set -- $t; away; stick Chosen; stick Other; plug Chosen; : > $T/script.log
		before=$(sum Other); first=$(sum Chosen)
		app $1 $2 $step; [ $step != pressed ] || press; until_log "reached $step" || { fail "$2 never came to $step"; continue; }
		pull; go
		until_log 'sheet shown'; [ -e $EV/press ] || press; for n in $(seq 600); do grep -q "app: \(finished\|sheet closed\)" $T/app.log && break; sleep .1; done; quit_app
		said=$(sed -n 's/.*app: sheet shown: //p' $T/app.log | head -1); n="$i. $2 ${1#/dev/}, held up at $step ($how): the sheet said “$said”"
		if [ "$(sum Other)" = "$before" ] && [ "$(sum Chosen)" = "$first" ]; then pass "$n; nothing changed"
		elif [[ $said == *Other* ]] && [[ $said != *Chosen* ]] && [ "$(sum Chosen)" = "$first" ]; then pass "$n, and that one changed"
		else fail "$n; Other $([ "$(sum Other)" = "$before" ] && echo whole || echo CHANGED), Chosen $([ "$(sum Chosen)" = "$first" ] && echo whole || echo CHANGED)"; times; fi
	done; done; done
	away
}

# New Image: what is saved as "Chosen" is Chosen, whole, or there's no image. (Someone may
# erase the stick afterwards, sure that it's all in there.)
image_tests() {
	echo "== an image of a stick"
	systemctl start udisks2; [ -n "$XPID" ] || start_x
	head -c 20000000 /dev/urandom > $T/image; mkdir -p $T/saved; export G4_DISKUTIL_TEST_SAVE=$T/saved
	local step f n i how before
	for step in same drawn pressed checked1 checked2; do
		away; stick Chosen; stick Other; plug Chosen; : > $T/script.log; rm -f $T/saved/*
		if [ $step = same ]; then app $D newimage; press; how=none
		else app $D newimage $step; [ $step = drawn ] || press; until_log "reached $step" || { fail "New Image never came to $step"; continue; }; pull; go; [ -e $EV/press ] || press; fi
		until_log finished; quit_app; f=$(ls $T/saved); n="New Image, swapped at $step ($how)"
		if [ -n "$f" ]; then cmp -s "$T/saved/$f" $S/Chosen.img && pass "$n: the image is of the stick that was chosen" || { fail "$n: “$f” isn't the chosen stick$(cmp -s "$T/saved/$f" $S/Other.img && echo ", it's the other")"; times; }
		elif [ $step != same ] && grep -q 'app: finished failed' $T/app.log; then pass "$n: no image made"
		else fail "$n: no image"; times; fi
	done
	# One volume, which was mounted: it's mounted again afterwards, but another stick's is left alone (mounting writes to it).
	for step in same drawn checked1 checked2 checked3; do
		away; stick Chosen; stick Other; plug Chosen; : > $T/script.log; rm -f $T/saved/*; before=$(sum Other); how=none
		for i in $(seq 100); do udisksctl mount --no-user-interaction -b ${D}p1 > /dev/null 2>&1 && break; sleep .1; done; grep -q "^${D}p1 " /proc/mounts || { fail "the test couldn't mount its volume"; continue; }
		if [ $step = same ]; then app ${D}p1 newimage; press
		else app ${D}p1 newimage $step; [ $step = drawn ] || press; until_log "reached $step" || { fail "New Image of a volume never came to $step"; continue; }; pull; go; [ -e $EV/press ] || press; fi
		until_log finished; for i in $(seq 100); do [ $step = same ] && ! grep -q "^${D}p1 " /proc/mounts || break; sleep .1; done; [ $step = same ] || sleep 2
		f=$(ls $T/saved); n="New Image of a mounted volume, swapped at $step ($how)"
		if [ $step = same ]; then [ "$(blkid -p -o value -s LABEL "$T/saved/$f")" = Chosen ] && grep -q "^${D}p1 " /proc/mounts && pass "$n: made, and the volume is mounted again" || { fail "$n: “$f”, $(grep -c "^${D}p1 " /proc/mounts) mounted"; times; }
		elif [ "$(sum Other)" = "$before" ] && ! grep -q "app: udisks Mount" $T/app.log && { [ -z "$f" ] || [ "$(blkid -p -o value -s LABEL "$T/saved/$f")" = Chosen ]; }; then pass "$n: the other stick wasn't mounted, and is as it was"
		else fail "$n: the other stick $([ "$(sum Other)" = "$before" ] && echo whole || echo CHANGED), $(grep "app: udisks Mount" $T/app.log), image: “$f”"; times; fi
	done
	unset G4_DISKUTIL_TEST_SAVE
	away
}

# Unmount and Eject leave another stick alone: someone may be copying to it. (Swapped in the instant between
# the check and udisks's work, it can still be unmounted, if nothing on it is open; it isn't ejected then.)
eject_tests() {
	echo "== Unmount and Eject"
	systemctl start udisks2; [ -n "$XPID" ] || start_x
	local t step n try M=/run/media/du-test-$$; mkdir -p $M
	# (Another program of this shared VM can copy the mount into a namespace of its own just then: the stick
	# is still in use, and the other gets another name. Then it's done again.)
	for t in eject unmount; do for step in same list checked1; do for try in 1 2 3 4 5 6; do
		away 20 || { new_name; N=$NEW D=/dev/$NEW; }; stick Chosen; stick Other; plug Chosen; : > $T/script.log
		mount ${D}p1 $M; udevadm settle; sleep 1; n="$t, swapped at $step"
		if [ $step = same ]; then app $D $t list; go; for _ in $(seq 600); do grep -q " $M " /proc/mounts || [ $t = eject -a -e /sys/block/$N/loop ] || break; ! grep -q "app: error: " $T/app.log || break; sleep .1; done; sleep 1
			if grep -q "app: error: .*\(busy\|in use\)" $T/app.log && [ $try -lt 6 ]; then echo "note  $t: $(sed -n "s/.*app: error: //p" $T/app.log)"; continue; fi
			! grep -q " $M " /proc/mounts && { [ $t = unmount ] || [ ! -e /sys/block/$N/loop ]; } && pass "$t, the same stick: done" || { fail "$t, the same stick"; times; }; break; fi
		[ "$t $step" != "unmount checked1" ] || break
		app $D $t $step; grep -q "reached $step\$" $T/app.log || { fail "$t never came to $step"; times; break; }
		pull; [ "$how" = "same name" ] || { echo "note  $n: the stick was still in use by:"; holders; [ $try -lt 6 ] || { echo "SKIP  $n"; skipped=1; }; continue; }
		mount ${D}p1 $M; go; sleep 6
		[ "$how" = "same name" ] && { [ $step = checked1 ] || grep -q " $M " /proc/mounts; } && [ "$(cat /sys/block/$N/loop/backing_file)" = $S/Other.img ] && pass "$n: the other is still there$([ $step = checked1 ] || echo ", and mounted")" || { fail "$n ($how): the other was $(grep -q " $M " /proc/mounts || echo unmounted) $([ -e /sys/block/$N/loop ] || echo ejected)"; times; }
		break
	done; done; done
	quit_app; umount $M 2>/dev/null; away; rmdir $M 2>/dev/null
}

# udev or udisks never says which disk its record is about: nothing is written, and after a
# while the person is told what to do, not to wait for ever.
unclear_tests() {
	echo "== a disk that can't be told for certain"
	systemctl start udisks2; [ -n "$XPID" ] || start_x
	head -c 20000000 /dev/urandom > $T/image; export G4_DISKUTIL_TEST_UNCLEAR=1
	local t before
	for t in "$D erase" "${D}p1 erase" "$D restore" "${D}p1 firstaid" "$D delete" "$D newimage"; do
		set -- $t; away; stick Chosen; plug Chosen; : > $T/script.log; before=$(sum Chosen)
		app $1 $2; grep -q 'sheet shown: This disk is still being looked at' $T/app.log && pass "$2 ${1#/dev/}, at first: still being looked at" || { fail "$2 $1 at first"; times; }
		app $1 $2 list; sleep 11; go; until_log 'sheet shown'; shot unclear-$2-${1#$D}; press; sleep 2
		grep -q "sheet shown: Disk Utility can't tell for certain which disk" $T/app.log && alive && pass "$2 ${1#/dev/}, after 11 seconds: says what to do" || { fail "$2 $1 after 11 seconds"; times; }
		grep -q 'udisks Rescan' $T/app.log || fail "$2 $1: udisks wasn't asked to look again"
		quit_app; [ "$(sum Chosen)" = "$before" ] && [ ! -s $T/asked ] && ! grep -q 'app: udisks \(Format\|Unmount\|CreatePartition\|Delete\|Repair\|OpenForBackup\)' $T/app.log && pass "$2 ${1#/dev/}: nothing written" || { fail "$2 $1 went on"; times; }
	done
	unset G4_DISKUTIL_TEST_UNCLEAR
	away
}

# Started again with --select while it's open: the one that's open chooses that disk (not under a sheet).
open_tests() {
	echo "== --select, when it's open already"
	systemctl start udisks2; [ -n "$XPID" ] || start_x
	local bus b st; exec 4< <(exec dbus-daemon --session --nofork --print-address=1 2>/dev/null); bus=$!; read -r b <&4
	again() { env -u G4_DISKUTIL_NO_UNIQUE DBUS_SESSION_BUS_ADDRESS=$b timeout 60 $T/src/g4-diskutil-test --select "$1" > $T/again.log 2>&1; st=$?; }
	one() { quit_app; : > $T/app.log; env -u G4_DISKUTIL_NO_UNIQUE DBUS_SESSION_BUS_ADDRESS=$b G4_DISKUTIL_TEST_EVENTS=$EV $T/src/g4-diskutil-test "$@" >> $T/app.log 2>&1 & APP=$!; }
	away; stick Chosen; plug Chosen; : > $T/script.log
	one --select $D; until_log "selected $D\$"; again ${D}p1
	[ $st = 0 ] && until_log "selected ${D}p1\$" && [ ! -s $T/again.log ] && alive && pass "--select with a volume: chosen in the one that's open, and the second start ends" || { fail "--select while open: $st, $(cat $T/again.log)"; times; }
	one --select $D --sheet erase; until_log "sheet shown"; again ${D}p1
	[ $st = 0 ] && until_log "busy: nothing selected" && ! grep -q "selected ${D}p1\$" $T/app.log && alive && pass "... but not under an open sheet" || { fail "--select under a sheet: $st"; times; }
	# udisks held up for longer than the 25 seconds a program waits for its answer
	local u; u=$(cat /run/udisks2.pid); quit_app; kill -STOP $u; one
	for _ in $(seq 900); do grep -q "can't reach udisks" $T/app.log && break; sleep .1; done; kill -CONT $u
	for _ in $(seq 30); do again ${D}p1; grep -q "selected ${D}p1\$" $T/app.log && break; sleep 1; done
	grep -q "can't reach udisks" $T/app.log && grep -q "selected ${D}p1\$" $T/app.log && alive && pass "udisks slow to answer: the disks are listed once it does" || { fail "a slow udisks: the disks were never listed"; times; }
	away; exec 4<&-; kill $bus 2>/dev/null
}

# Escape cancels, and Return in a sheet that has just opened erases nothing.
key_tests() {
	echo "== the keyboard"
	systemctl start udisks2; [ -n "$XPID" ] || start_x
	head -c 20000000 /dev/urandom > $T/image; plug_new() { away; stick Chosen; plug Chosen; before=$(sum Chosen); : > $T/script.log; }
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
	away
}

case "${1:-all}" in
keys) key_tests ;;
open) open_tests ;;
slow) slow_tests ;;
image) image_tests ;;
eject) eject_tests ;;
unclear) unclear_tests ;;
helper) helper_tests ;;
app) app_tests ;;
*) helper_tests; app_tests; slow_tests; image_tests; eject_tests; unclear_tests; key_tests; open_tests ;;
esac
echo "== $ok passed, $bad failed${skipped:+, SOME SKIPPED}"
[ $bad = 0 ] || exit 1
[ -z "${skipped:-}" ] || exit 77     # (nothing failed, but not all of it was tested)
