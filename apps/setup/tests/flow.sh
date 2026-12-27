#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What Install G4 Linux and the Setup Assistant do, walked through with the keyboard as a
# person would, on a headless 1024x768 screen in the forge VM. Run by tests/run.sh flow
# (after tests/run.sh build). Each check prints ok or FAIL; the exit status counts FAILs.
set -u
REPO=$(cd "$(dirname "$0")/../../.." && pwd)
SRC=$REPO/apps/setup
T=${G4SETUP_T:-/tmp/g4setup}
B=$T/build
R=$T/root
LOG=$T/flow.log
fails=0
ok() { echo "ok    $*"; }
bad() { echo "FAIL  $*"; fails=$((fails + 1)); }
check() { local what=$1; shift; if "$@"; then ok "$what"; else bad "$what"; fi; }
page_is() {
	for _ in $(seq $(( ${3:-6} * 10 ))); do [ "$(grep '^page: ' "$1" | tail -n 1)" = "page: $2" ] && return 0; sleep .1; done
	return 1
}
. "$REPO/scripts/tests/own-procs.sh"
APP= XV= WM=
stop() { group_stop "$APP"; APP=; sleep .4; }
DPY=${G4SETUP_DISPLAY:-:61}; BR=$HOME/work/buildroot-ppc; OUT=$REPO/out/setup
. <(sed -n '/^export /p; /^settings_ini()/p; /^pretend() {/,/^}/p; /^xstart() {/,/^}/p; /^wm() /p; /^first_row() {/,/^}/p; /^continue_btn() {/,/^}/p' "$SRC/tests/run.sh")
settings_ini
for p in $REPO/languages/po/*.po; do l=${p##*/}; python3 -B $REPO/languages/g4tr.py compile "$p" "$T/mo/${l%.po}/LC_MESSAGES/g4linux.mo" > /dev/null; done
pretend
xstart 1024x768; wm

echo "== Install G4 Linux"
to_ready() {   # to_ready SCENARIO: start, and go on to "Ready to Install"
	: > "$FAKE_LOG"
	FAKE_SCENARIO=$1 FAKE_SPEED=.05 setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
	page_is $LOG language 10; sleep 2; xdotool key Return; page_is $LOG intro; sleep .3; xdotool key Return; page_is $LOG licence; xdotool key Return; page_is $LOG dest; sleep 1
	xdotool key Return; sleep .5
	[ "$(grep '^page: ' $LOG | tail -n 1)" = "page: macos" ] && { xdotool key Return; sleep .4; }
	page_is $LOG ready
}
to_ready macos-free
check "Mac OS X with room beside it: the free space is offered first, and Mac OS X's page comes" grep -q '^page: macos' $LOG
xdotool key Return; sleep 1; xdotool key Escape; sleep .8
check "Cancel at the sheet: g4-install isn't run at all" test ! -s "$FAKE_LOG"
xdotool key Return; sleep 1; xdotool key Return
page_is $LOG done 20
check "Install (the free space): CONFIRM names the layout and the disk" grep -qx 'CONFIRM=free /dev/sda SER-sda:80026361856:1' "$FAKE_LOG"
check "...and no account is asked for (the Setup Assistant makes it)" grep -qx 'USERNAME=' "$FAKE_LOG"
check "...and it ends on Summary" grep -q '^page: done' $LOG
stop

to_ready macos-full
xdotool key Return; sleep 1; xdotool key Return; sleep 1
check "Erasing: Return at the sheet cancels, nothing is sent" test ! -s "$FAKE_LOG"
check "...and the installer stays on Ready to Install" test "$(grep '^page: ' $LOG | tail -n 1)" = "page: ready"
xdotool key Return; sleep 1; xdotool key Tab Return
page_is $LOG done 20
check "Erase and Install (Tab, then Return): CONFIRM=erase /dev/sda" grep -qx 'CONFIRM=erase /dev/sda SER-sda:[0-9]*:1' "$FAKE_LOG"
stop

for s in changing none; do
	rm -f "$FAKE_LOG.looks"
	FAKE_SCENARIO=$s setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
	page_is $LOG language 10; sleep 2; xdotool key Return; page_is $LOG intro; sleep .3; xdotool key Return; page_is $LOG licence; xdotool key Return; page_is $LOG dest; sleep 1
	import -window root "$T/look-$s.png"
	[ $s = none ] || { xdotool key Return; sleep 2; }                        # Try Again: it changes once more
	check "The disks ($s): the installer stays on Select a Destination" test "$(grep '^page: ' $LOG | tail -n 1)" = "page: dest"
	xdotool key Return; sleep 2; import -window root "$T/look-$s-again.png"
	check "...Return is Try Again, and it looks again" test "$(wc -l < "$FAKE_LOG.looks")" = $([ $s = none ] && echo 2 || echo 3)
	xdotool key Return
	check "...then the disks are there, and Return goes on" page_is $LOG ready
	stop
done

to_ready fail
xdotool key Return; sleep 1; xdotool key Return
page_is $LOG failed 20
check "A failure part way shows the failure page" grep -q '^page: failed' $LOG
stop

: > "$FAKE_LOG"
FAKE_SCENARIO=blank setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
page_is $LOG language 10; sleep 2; xdotool key Return; page_is $LOG intro; sleep .3; xdotool key Return; page_is $LOG licence; xdotool key Return; page_is $LOG dest; sleep 1
xdotool key Return; page_is $LOG ready; xdotool key Return; sleep 1; xdotool key Tab Return
page_is $LOG done 20
check "An empty disk and a USB stick: the Mac's own disk is chosen, not the stick" grep -qx 'DISK=/dev/sda' "$FAKE_LOG"
stop

# German: chosen on the first page, sent on, and what is agreed to stays as it is for g4-install.
. "$REPO/languages/tests/regions.sh"
if regions "$T/regions" en_NZ de_DE; then
	: > "$FAKE_LOG"
	FAKE_SCENARIO=macos-free FAKE_SPEED=.05 setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
	page_is $LOG language 10; sleep 2; xdotool key Down Return; page_is $LOG intro; sleep .4
	xdotool key Return; page_is $LOG licence; xdotool key Return; page_is $LOG dest; sleep 1; xdotool key Return; page_is $LOG macos; xdotool key Return
	page_is $LOG ready; xdotool key Return; sleep 1; xdotool key Return; page_is $LOG done 20
	check "In German: LANGUAGE is sent" grep -qx 'LANGUAGE=de_DE.UTF-8' "$FAKE_LOG"
	check "...and CONFIRM is word for word as in English, with the disk's ID" grep -qx 'CONFIRM=free /dev/sda SER-sda:80026361856:1' "$FAKE_LOG"
	stop
else
	bad "German: not tested, its region can't be made here"
fi

# No catalogue on the disc: no question, and no way back to it.
G4_LOCALEDIR=$T/none FAKE_SCENARIO=macos-free setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
page_is $LOG intro 10
check "With English alone, the language isn't asked for" bash -c "! grep -q '^page: language' $LOG"
stop

# A long install, left alone: the screen is kept awake (the X server's idle time stays short).
xidle() {   # milliseconds since a key or the pointer was last used, as the idle watcher reads it
	python3 -c '
import ctypes
x = ctypes.CDLL("libX11.so.6"); s = ctypes.CDLL("libXss.so.1")
class I(ctypes.Structure):
    _fields_ = [("window", ctypes.c_ulong), ("state", ctypes.c_int), ("kind", ctypes.c_int),
                ("til_or_since", ctypes.c_ulong), ("idle", ctypes.c_ulong), ("mask", ctypes.c_ulong)]
x.XOpenDisplay.restype = ctypes.c_void_p; x.XDefaultRootWindow.restype = ctypes.c_ulong
d = x.XOpenDisplay(None); i = I(); s.XScreenSaverQueryInfo(ctypes.c_void_p(d), ctypes.c_ulong(x.XDefaultRootWindow(ctypes.c_void_p(d))), ctypes.byref(i))
print(i.idle)'
}
: > "$FAKE_LOG"
FAKE_SCENARIO=blank FAKE_SPEED=1.5 setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
page_is $LOG language 10; sleep 2; xdotool key Return; page_is $LOG intro; sleep .3; xdotool key Return; page_is $LOG licence; xdotool key Return; page_is $LOG dest; sleep 1
xdotool key Return; page_is $LOG ready; xdotool key Return; sleep 1; xdotool key Tab Return
check "Installing starts" page_is $LOG install 30; sleep 16; idle=$(xidle)
check "Installing, left alone for 16 s: the screen is kept awake (idle ${idle} ms)" test "${idle:-99999}" -lt 8000
page_is $LOG done 40
stop

# A slow CD: the disks come while Introduction is up, and the only disk is too small.
: > "$FAKE_LOG"
FAKE_SCENARIO=small FAKE_PROBE_DELAY=2 setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
page_is $LOG language 10; w=$(xdotool search --sync --onlyvisible --name "Install G4 Linux" | head -n 1); xdotool key Return; page_is $LOG intro; sleep .3; w=$(xdotool search --sync --onlyvisible --name "Install G4 Linux" | head -n 1)
w1=$(xwininfo -id "$w" | awk '/Width:/ { print $2 }'); sleep 4; w2=$(xwininfo -id "$w" | awk '/Width:/ { print $2 }')
check "A slow CD, the disks found while Introduction is up: the window keeps its width ($w1 px, then $w2 px)" test "$w1" = "$w2"
xdotool key Return
check "...and Continue still goes on, though no disk is big enough" page_is $LOG licence
xdotool key Return; page_is $LOG dest; sleep 1; xdotool key Return; sleep 1
check "...and Destination keeps it there, saying the disk is too small" test "$(grep '^page: ' $LOG | tail -n 1)" = "page: dest"
stop

# A disk over 2 TB only: Destination keeps it there.
: > "$FAKE_LOG"
FAKE_SCENARIO=big setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
page_is $LOG language 10; sleep 2; xdotool key Return; page_is $LOG intro; sleep .3; xdotool key Return; page_is $LOG licence; xdotool key Return; page_is $LOG dest; sleep 1; xdotool key Return; sleep 1
check "A disk over 2 TB can't be chosen" test "$(grep '^page: ' $LOG | tail -n 1)" = "page: dest"
stop

# A SCSI card's disk only, which the installed system couldn't start from: the same.
: > "$FAKE_LOG"
FAKE_SCENARIO=scsi setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
page_is $LOG intro 10; sleep 2; xdotool key Return; page_is $LOG licence; xdotool key Return; page_is $LOG dest; sleep 1; xdotool key Return; sleep 1
check "A disk the installed system couldn't start from can't be chosen" test "$(grep '^page: ' $LOG | tail -n 1)" = "page: dest"
stop

# Started from a copy of the disc on the Mac's own disk: its free space only.
to_ready started-here
import -window root "$T/started-here.png"
xdotool key Return; sleep 1; xdotool key Return; page_is $LOG done 20; sleep .5; import -window root "$T/started-here-done.png"
check "Started from the Mac's own disk: its free space is what's sent" grep -qx 'CONFIRM=free /dev/sda SER-sda:120034123776:1' "$FAKE_LOG"
stop
for s in started-full started-bare; do
	: > "$FAKE_LOG"
	FAKE_SCENARIO=$s setsid $B/g4-installer > $LOG 2>&1 < /dev/null & APP=$!
	page_is $LOG language 10; sleep 2; xdotool key Return; page_is $LOG intro; sleep .3; xdotool key Return; page_is $LOG licence; xdotool key Return; page_is $LOG dest; sleep 1
	import -window root "$T/$s.png"; xdotool key Return; sleep .5; xdotool key Down Down space; sleep .3; xdotool key Return; sleep 1
	check "...and with no room on it ($s), it stays on Select a Destination" test "$(grep '^page: ' $LOG | tail -n 1)" = "page: dest"
	stop
done

echo "== g4-install's copy, rsync stood in for (a scratch folder, nothing mounted)"
copy_case() {   # copy_case EXIT[,EXIT] ERROR-LINE...: copy_system with rsync failing so (the second EXIT: when it's run again); its log -> $T/copy/log
	local code=$1; shift
	rm -rf $T/copy && mkdir -p $T/copy/target/usr/bin $T/copy/target/usr/libexec/g4linux
	touch $T/copy/target/usr/bin/ping $T/copy/target/usr/libexec/g4linux/g4-activity-altivec
	printf '%s\n' "$@" > $T/copy/errors
	(
		eval "$(sed -n '/^FILE_CAPS=(/,/^)/p; /^set_capabilities() {/,/^}/p; /^rsync_attrs_only() {/,/^}/p; /^kernel_said() {/,/^}/p; /^copy_system() {/,/^}/p' $REPO/installer/g4-install)"
		C=$T/copy ui=answers LIVE=$T/copy/live KERNEL_SKIP=() ROOTPART=/dev/g4-test
		T=$C/target
		exec 3>> $C/log
		note() { echo "note: $*" >&3; }; fail() { echo "failed: $*" >&3; exit 1; }
		progress() { :; }; mount() { :; }; same_disk() { :; }
		rsync() { printf '  1,000  50%%  1.00MB/s  0:00:01\r  2,000  100%%  1.00MB/s  0:00:00\r'; echo run >> $C/runs; local c=${code%,*}; [ "$(wc -l < $C/runs)" = 1 ] || c=${code#*,}; [ "$c" = 0 ] || cat "$C/errors" >&2; return "$c"; }
		dmesg() { echo "SQUASHFS error: Failed to read block 0x1234: -5"; }
		setcap() { echo "setcap $1 ${2#$C/target}" >&3; }
		copy_system > /dev/null && echo copied >&3
	)
}
XA='rsync: [receiver] rsync_xal_set: lsetxattr(""/mnt/g4/usr/bin/ping"","security.capability") failed: Operation not supported (95)'
ACL='rsync: [receiver] set_acl: sys_acl_set_file(usr/share/g4linux, ACL_TYPE_ACCESS): Operation not supported (95)'
SUM='rsync error: some files/attrs were not transferred (see previous errors) (code 23) at main.c(1338) [sender=3.2.7]'
IO='rsync: [sender] read errors mapping "/mnt/cdrom/usr/lib/libwebkit2gtk-4.1.so.0": Input/output error (5)'
copy_case 23 "$XA" "$ACL" "$SUM"
check "Only extended attributes and ACLs not set (rsync's 23): the install carries on" grep -qx copied $T/copy/log
check "...and says so in the log (2 of them)" grep -q '^note: copied; 2 extended attributes or ACLs' $T/copy/log
check "...and sets the file capabilities again: cap_perfmon on Activity Monitor's helper, cap_net_raw on ping" \
	bash -c "grep -qx 'setcap cap_perfmon=ep /usr/libexec/g4linux/g4-activity-altivec' $T/copy/log && grep -qx 'setcap cap_net_raw=ep /usr/bin/ping' $T/copy/log"
copy_case 23 "$XA" "$IO" "$SUM"
check "An extended attribute and a read error (23): the copy fails" bash -c "grep -q '^failed: Copying the system failed' $T/copy/log && ! grep -qx copied $T/copy/log"
check "...after one more try, and no third" test "$(wc -l < $T/copy/runs)" = 2
check "...and the log has the memory and the kernel's last messages, each time" test "$(grep -c '^kernel: SQUASHFS error' $T/copy/log)$(grep -c '^note: memory: MemTotal' $T/copy/log)" = 22
copy_case 23,0 "$IO" "$SUM"
check "A read error the first time only: copied, and the log says that a second time was needed, and why" \
	bash -c "grep -qx copied $T/copy/log && [ \$(wc -l < $T/copy/runs) = 2 ] && grep -q 'libwebkit2gtk.*Input/output' $T/copy/log && grep -q '^kernel: SQUASHFS' $T/copy/log && grep -q '^note: copied: the second time nothing was missing' $T/copy/log"
copy_case 23,11 "$IO" "$SUM"
check "A read error, then another failure (11): the copy fails" bash -c "grep -q '^failed: Copying the system failed' $T/copy/log && ! grep -qx copied $T/copy/log"
copy_case 23 "${IO/lib\/libwebkit2gtk-4.1.so.0/include\/sys\/xattr.h}" "$SUM"
check "...and so it does when only the unreadable file's name speaks of attributes (xattr.h)" bash -c "grep -q 'read errors mapping .*xattr.h' $T/copy/log && grep -q '^failed: Copying the system failed' $T/copy/log && ! grep -qx copied $T/copy/log"
copy_case 23 "$SUM"
check "rsync's 23 with no attribute errors named: fails" grep -q '^failed: Copying the system failed' $T/copy/log
copy_case 11 'rsync error: error in file IO (code 11) at receiver.c(381) [receiver=3.2.7]'
check "Any other rsync error (11): fails, at once, with the kernel's last messages" bash -c "grep -q '^failed: Copying the system failed' $T/copy/log && [ \$(wc -l < $T/copy/runs) = 1 ] && grep -q '^kernel: SQUASHFS' $T/copy/log"
copy_case 0
check "A clean copy: copied once, and the capabilities set as well" bash -c "grep -qx copied $T/copy/log && [ \$(wc -l < $T/copy/runs) = 1 ] && ! grep -q '^kernel: ' $T/copy/log && grep -q 'setcap cap_net_raw=ep' $T/copy/log"

echo "== The Setup Assistant, before the login window (changing nothing)"
G4_SETUP_DRY=1 G4_IWD_BUS=session setsid dbus-run-session -- bash -c "
	python3 $REPO/scripts/tests/mock-iwd.py > $T/iwd.log 2>&1 &
	sleep 1
	exec $B/g4-setup-assistant --system" > $LOG 2>&1 < /dev/null & APP=$!
page_is $LOG language 10; sleep 1; xdotool key Return; page_is $LOG welcome; sleep 2
xdotool key Return; page_is $LOG region; sleep .6
# Australia, then Adelaide
xdotool key Down; sleep .3
xdotool key Return; page_is $LOG keyboard
sleep .5
xdotool key Return; page_is $LOG wifi; sleep 2
first_row 1024 768; sleep .6
xdotool type --delay 20 'g4linux2026'; xdotool key Return; sleep 2.5
check "Wi-Fi: \"Kiwi Home\" joined with the password typed in the card" grep -q 'joined Kiwi Home' $T/iwd.log
continue_btn 1024 768; page_is $LOG account
xdotool type --delay 15 'Mere Tasman'; xdotool key Tab Tab; xdotool type --delay 15 'abc'; xdotool key Tab; xdotool type --delay 15 'abc'
xdotool key Return; sleep .6
check "A password shorter than 4: stays on the account page" test "$(grep '^page: ' $LOG | tail -n 1)" = "page: account"
# (the password field has the keyboard again: typed afresh, then Verify)
xdotool key ctrl+a; xdotool type --delay 15 'kauri27'; xdotool key Tab ctrl+a; xdotool type --delay 15 'kauri27'
xdotool key Return
page_is $LOG ready 30
check "It reaches the login window's hand-over" grep -q '^page: ready' $LOG
check "Keyboard: the ISO keyboard in Australia -> British" grep -q 'g4-setup --keyboard gb-mac' $LOG
check "Time zone: Australia's (Sydney)" grep -q -- '--timezone Australia/Sydney' $LOG
check "Computer name from the first name: meres-powerbook" grep -q -- '--hostname meres-powerbook' $LOG
check "Formats: en_AU" grep -q 'LANG="en_AU.UTF-8"' $LOG
check "The account: useradd ... mere, in wheel, its home folder its own" grep -qE 'useradd -m -K HOME_MODE=0700 -c Mere Tasman -G wheel.* mere$' $LOG
check "The password: chpasswd (never on a command line)" bash -c "grep -q 'would run: chpasswd$' $LOG && ! grep -q kauri27 $LOG"
check "The keychain, from that password" grep -q 'would make the keychain of mere' $LOG
check "The marker for after the film" grep -q 'setup-user' $LOG
check "setup-pending and the service's start-up link go" grep -q 'would remove .*setup-pending' $LOG
xdotool key Return; sleep 1
check "Continue on the last page hands the first session to g4-dm (once, through its pipe)" grep -q "would hand mere's first session to the login screen" $LOG
check "Continue on the last page ends it (the login window next)" bash -c "! pgrep -f '^$B/g4-setup-assistant' >/dev/null"
stop

echo "== Bring Your Files From a Backup (tests/fake-backup in g4-backup's place)"
export G4_SETUP_BACKUP=$SRC/tests/fake-backup FAKE_BACKUP=$T/backup
mkdir -p $T/backup
at() { test "$(grep '^page: ' $LOG | tail -n 1)" = "page: $1"; }
asked() { for _ in $(seq 100); do grep -q -- "$1" $T/backup/asked && return 0; sleep .1; done; return 1; }
bring() {   # bring MODE: the page, with what's found on the disks in its list
	stop; echo "$1" > $T/backup/mode; : > $T/backup/asked
	G4_SETUP_DRY=1 setsid $B/g4-setup-assistant --system --page bring > $LOG 2>&1 < /dev/null & APP=$!
	page_is $LOG bring 20; asked scan; sleep 3
}
aroha() { xdotool mousemove 500 372 click 1; sleep .5; continue_btn 1024 768; }     # (the list's second row)
account() {
	page_is $LOG account 20; sleep .6
	xdotool key Tab Tab; xdotool type --delay 15 'kauri27'; xdotool key Tab; xdotool type --delay 15 'kauri27'; xdotool key Return
}
FROM="backup ab0c1d2e-3f40-4152-8637-48596a7b8c9d powerbook-1a2b3c4d latest aroha"
bring none; continue_btn 1024 768
check "No disk with files on it: Continue goes straight on" page_is $LOG account 20
bring ""; continue_btn 1024 768
check "Don't bring anything is what's chosen until something else is" page_is $LOG account 20
check "...and nothing is asked for" bash -c "! grep -q import $T/backup/asked"
bring small; aroha; asked measure; sleep 2
check "Too little space: it stays there" at bring
bring gone; aroha; asked measure; sleep 2
check "The disk has gone: it stays there" at bring
bring ""; aroha
check "Aroha's files: how much there is, first" asked "^import --measure $FROM -$"
account; page_is $LOG ready 30
check "...then they're brought into the account made (its name is the backup's, until another is typed)" asked "^import $FROM aroha$"
bring lost; aroha; account
check "Some couldn't be brought: Ready all the same" page_is $LOG ready 30
bring pulled; aroha; account; asked "^import $FROM aroha$"; sleep 4
check "The disk pulled out: it stays, to try again" at making
xdotool mousemove 512 437 click 1
check "...and Try Again finishes it" page_is $LOG ready 30
check "...having asked for them twice" test "$(grep -c "^import $FROM aroha$" $T/backup/asked)" = 2
bring pulled; aroha; account; asked "^import $FROM aroha$"; sleep 4
xdotool mousemove 512 505 click 1
check "Go On Without Them: Ready" page_is $LOG ready 30
check "...without asking again" test "$(grep -c "^import $FROM aroha$" $T/backup/asked)" = 1
check "...and g4-backup is told that it's over" asked "^import --none aroha$"
bring other; aroha; account; asked "^import $FROM aroha$"; sleep 4
xdotool mousemove 512 471 click 1
check "Choose Other Files: back to the page with the disks" page_is $LOG bring 20
sleep 3; xdotool mousemove 500 432 click 1; sleep .5; continue_btn 1024 768      # (the third row: the copy)
check "...another's are brought, into the same account" asked "^import copy 1234-ABCD Old Mac/home/aroha aroha$"
check "...which isn't asked about again" page_is $LOG ready 30
check "...nor made again" test "$(grep -c 'would run: useradd' $LOG)" = 1
bring other; aroha; account; asked "^import $FROM aroha$"; sleep 4
xdotool mousemove 512 471 click 1; page_is $LOG bring 20; sleep 3; xdotool mousemove 500 312 click 1; sleep .5; continue_btn 1024 768
check "...or none after all" asked "^import --none aroha$"
check "...and it goes on" page_is $LOG ready 30
stop; unset G4_SETUP_BACKUP

echo "== The Setup Assistant, after the welcome film"
rm -rf $T/config/g4linux; mkdir -p $T/config/g4linux
start=$(date +%s%N)
$B/g4-setup-assistant --after-film > $LOG 2>&1
ms=$(( ($(date +%s%N) - start) / 1000000 ))
check "No marker: it exits at once, with no window (${ms} ms)" bash -c "[ $ms -lt 1500 ] && ! grep -q '^page:' $LOG"
echo marker > $T/config/g4linux/setup-user
G4_SETUP_ONLINE=1 setsid $B/g4-setup-assistant --after-film > $LOG 2>&1 < /dev/null & APP=$!
page_is $LOG appearance 10; sleep 2
check "Already online: Wi-Fi is left out" bash -c "! grep -q '^page: wifi' $LOG"
# Dark: the middle picture (the screen is 1024x768)
xdotool mousemove 512 340 click 1; sleep .5
# (a window manager may take the first click to bring the window forward)
[ -e $T/config/g4linux/appearance ] || { xdotool click 1; sleep .5; }
check "Dark, written where System Settings writes it" grep -qx 'mode=dark' $T/config/g4linux/appearance
check "...and no accent, as none was chosen: the desktop's own is used" bash -c "! grep -q '^accent=' $T/config/g4linux/appearance"
xdotool key Return; page_is $LOG wallpaper; sleep 1
check "The wallpaper page starts on Aoraki at sunset, and saves nothing unless changed" test ! -e $T/config/g4linux/wallpaper
xdotool key Return; page_is $LOG diagnostics; sleep .6
xdotool key Return; page_is $LOG done; sleep .6
check "Help Improve G4 Linux: off unless ticked" grep -qx 'share=no' $T/config/g4linux/diagnostics
check "...and nothing sent" bash -c "! grep -q 'pkexec' $LOG"
xdotool key Return; sleep 1
check "Get Started: the marker goes, and it ends" bash -c "[ ! -e $T/config/g4linux/setup-user ] && ! pgrep -f '^$B/g4-setup-assistant' >/dev/null"
stop
group_stop "$WM" "$XV"
echo "== $fails failed"
exit $fails
