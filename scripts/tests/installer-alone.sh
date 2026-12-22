#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: sudo installer-alone.sh PATH/TO/g4-install. One install at a time: a second g4-install is told so and
# leaves the disk alone, whichever way it was started, and once the first has ended, killed or not, the next may begin.
# The script itself is run, twice at once, on a loop device: only its places, the list of disks and the long steps
# (the copy and what follows it) are this test's.
set -u; INST=$1
[ "$(id -u)" = 0 ] || { echo "installer-alone.sh: run it with sudo (it needs a loop device)" >&2; exit 2; }
W=$(mktemp -d /var/tmp/alone.XXXX); L=""; PIDS=(); pass=0; failed=0
end() {
	local p
	for p in "${PIDS[@]}"; do kill -9 "$p" 2>/dev/null; done; for p in 1 2 3; do go; done; wait 2>/dev/null; exec 7>&-
	[ -z "$L" ] || losetup -d "$L"
	rm -f "$W/disk.img" "$W/go" "$W/out" "$W/two" "$W/log" "$W/lock" "$W/g4-install" "$W/child" "$W/at" "$W/answers" "$W/answered" "$W/said" "$W/dialog" "$W/live/etc/init.d/g4-setup-assistant" "$W/live/usr/libexec/g4linux/g4-setup-assistant"
	rmdir "$W/live/etc/init.d" "$W/live/etc" "$W/live/usr/libexec/g4linux" "$W/live/usr/libexec" "$W/live/usr" "$W/live" "$W/target" "$W"
}
trap end EXIT
check() { if eval "$2"; then echo "ok    $1"; pass=$((pass + 1)); else echo "FAIL  $1: $(tail -n 2 "$W/two" 2>/dev/null)"; failed=$((failed + 1)); fi; }
mkdir -p "$W/live/etc/init.d" "$W/live/usr/libexec/g4linux" "$W/target"
for f in etc/init.d usr/libexec/g4linux; do install -m 755 /dev/null "$W/live/$f/g4-setup-assistant"; done; mkfifo "$W/go"; exec 7<>"$W/go"
install -m 755 /dev/null "$W/dialog"; PATH=$PATH:$W   # (the text installer asks for it)
truncate -s 9G "$W/disk.img"; mkfs.ext4 -q -F -E nodiscard -N 1000 -O ^has_journal -L mine "$W/disk.img"; L=$(losetup --show -f "$W/disk.img") || exit 2
export W L
# A step waits until this test says go: what waits is a child of g4-install's, as rsync is.
cat > "$W/steps" <<'STEPS'
hold() { echo "$1" > "$W/at"; bash -c 'echo $$ > "$W/child"; read -r _ < "$W/go"'; }
disks() { printf '%s\t9G\ttest\t%s\n' "$L" "$(disk_id "$L")"; }
installs() { :; }
check_disc() { hold check; }
partition() { hold partition; same_disk; wipefs -aq "$DISK"; note "erased by $$"; }
for f in format choose_kernel copy_system configure bootloader finish; do eval "$f() { hold $f; }"; done
if [ "$ui" = dialog ]; then   # the text installer: what it says goes into a file, and its questions are answered when this test says so
	D() { printf '%s\n' "$*" >> "$W/said"; }
	choose_disk() { echo asking >> "$W/said"; while [ ! -e "$W/answered" ]; do sleep .1; done; DISK=$L; }
	for f in found_installs choose_layout ask_keyboard ask_account ask_timezone ask_wifi ask_dvd confirm; do eval "$f() { :; }"; done
fi
STEPS
sed -e "s|^LIVE=[^ ]*|LIVE=$W/live|; s|^T=[^ ]*|T=$W/target|; s|^LOG=.*|LOG=$W/log|; s|^LOCK=[^ ]*|LOCK=$W/lock|" \
	-e "/^# ---- The questions, then the work ----/r $W/steps" "$INST" > "$W/g4-install"; rm "$W/steps"
grep -q "^LOG=$W/log" "$W/g4-install" && grep -q '^hold()' "$W/g4-install" && bash -n "$W/g4-install" || exit 2
ID=$(. <(sed -n '/^disk_id() {/,/^}/p' "$INST"); disk_id "$L")
answers() { printf 'DISK=%s\nLAYOUT=erase\nCONFIRM=erase %s %s\n' "$L" "$L" "$ID"; }
first() { rm -f "$W/at" "$W/child"; answers > "$W/answers"; bash "$W/g4-install" --answers < "$W/answers" > "$W/out" 2>&1 & ONE=$!; PIDS+=($ONE); at check; }
at() { local i; for i in $(seq 100); do [ "$(cat "$W/at" 2>/dev/null)" = "$1" ] && [ -s "$W/child" ] && return 0; sleep .1; done; return 1; }
go() { rm -f "$W/child"; echo >&7; }
ended() { local i; for i in $(seq 100); do kill -0 "$1" 2>/dev/null || { wait "$1"; return; }; sleep .1; done; kill -9 "$1"; wait "$1" 2>/dev/null; return 99; }   # its exit status
second() { timeout 20 "$@" < "$W/answers" > "$W/two" 2>&1; }   # (it and what it started: without the lock it would go to work)
sum() { sync; sha256sum < "$W/disk.img" | cut -d' ' -f1; }
label() { blkid -p -s LABEL -o value "$L"; }
told='[ "$(cat "$W/two")" = "ERROR G4 Linux is already being installed." ]'

first; check "the first install begins, and stands at its first step" 'at check'
[ "$failed" = 0 ] || { tail -n 3 "$W/out" "$W/log"; exit 1; }
was=$(sum); second bash "$W/g4-install" --answers
check "a second one, meant for the same disk: told that G4 Linux is already being installed" "$told"
check "...the disk is as it was, to the last byte" '[ "$(sum)" = "$was" ] && [ "$(label)" = mine ]'
second bash "$W/g4-install" --auto; check "the emulator's kind (--auto): the same" 'grep -qx "G4 Linux is already being installed." "$W/two" && [ "$(sum)" = "$was" ]'
go; at partition; go; at format; second bash "$W/g4-install" --answers
check "later on, with the first at work on the disk: the same" "$told && [ -z \"\$(label)\" ] && [ \$(grep -c 'erased by' '$W/log') = 1 ]"
check "the log of the one at work says that another was started" 'grep -q "another g4-install (answers) was started" "$W/log" && ! grep -q FAILED "$W/log"'
second bash "$W/g4-install"; check "the text installer: told so before its first question" 'grep -q "G4 Linux is already being installed" "$W/said" && ! grep -q "Welcome\|asking" "$W/said"'
second bash "$W/g4-install" --probe; check "looking at the disks (--probe) isn't an install: allowed" 'grep -q "^disk" "$W/two" && ! grep -q "already being" "$W/two"'
kid=$(cat "$W/child"); kill -9 $ONE; wait $ONE 2>/dev/null; second bash "$W/g4-install" --answers
check "the first killed (-9), but its copy still writing: the next waits its turn" "$told"
kill -9 "$kid"; sleep .5; mkfs.ext4 -q -F -E nodiscard -N 1000 -O ^has_journal -L mine "$L"; first
check "...that ended too: a new install begins, with the old file still there" 'at check && [ -e "$W/lock" ] && ! grep -q ERROR "$W/out"'
for s in partition format choose_kernel copy_system configure bootloader finish; do go; at $s || break; done; go; ended $ONE
check "...and goes on to its end" 'grep -qx DONE "$W/out"'
rm -f "$W/said"; bash "$W/g4-install" > "$W/two" 2>&1 < /dev/null & TEXT=$!; PIDS+=($TEXT)
for i in $(seq 100); do grep -qs asking "$W/said" && break; sleep .1; done; first
check "the next after one that ended well, with the text installer at its questions meanwhile: begins" 'grep -q asking "$W/said" && at check && ! grep -q ERROR "$W/out"'
was=$(sum); touch "$W/answered"; ended $TEXT; code=$?
check "...and the text installer, once its questions are answered: told so, the disk as it was" 'grep -q "G4 Linux is already being installed" "$W/said" && [ $code = 1 ] && [ "$(sum)" = "$was" ] && [ "$(cat "$W/at")" = check ]'
echo "$pass passed, $failed failed"; [ "$failed" = 0 ]
