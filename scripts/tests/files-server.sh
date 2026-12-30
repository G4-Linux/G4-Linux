#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files on a server over SFTP: copies, moves, merges, Undo, Stop and being killed half way,
# as files-copy.sh tests on disks. An sshd of its own on the loopback, inside isolate.sh's
# namespaces (its own network, /usr and processes):
#
#   bin/forge run scripts/tests/isolate.sh bash scripts/tests/files-server.sh
#
# Needs sshd, Xvfb, gvfs, its SFTP backend, and its FUSE, by which G4 Linux has each server as a
# folder too: G4_GVFS_ROOT is where packages with them (Debian's gvfs-backends and gvfs-fuse)
# were unpacked, if they aren't installed. G4_NO_FUSE=1 tests without the FUSE.
set -uo pipefail
[ -n "${G4_ISOLATED:-}" ] || { echo "run it through scripts/tests/isolate.sh"; exit 1; }
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
T="${G4T:-$HOME/g4-files-server}"
if [ -z "${INNER:-}" ]; then
	rm -rf "$T"; mkdir -p "$T/build" "$T/home/.local/share/Trash/files" "$T/home/.local/share/Trash/info" "$T/srv" "$T/ssh"
	if [ -n "${G4_GVFS_ROOT:-}" ]; then
		sudo -n cp -rn "$G4_GVFS_ROOT"/usr/. /usr/ 2>/dev/null
		# (G4 Linux comes without the backend for Windows shares; this /usr is isolate.sh's own)
		mkdir -p "$T/smb"; sudo -n mv -f /usr/share/gvfs/mounts/smb.mount /usr/share/gvfs/mounts/smb-browse.mount "$T/smb/" 2>/dev/null
	fi
	[ -x /usr/libexec/gvfsd-sftp ] || { echo "SKIPPED, nothing tested: no gvfsd-sftp (see G4_GVFS_ROOT)"; exit 77; }
	[ -z "${G4_NO_FUSE:-}" ] || sudo -n rm -f /usr/libexec/gvfsd-fuse
	cp -r "${FILES_SRC:-$ROOT/apps/files}" "$T/build/files"
	make -s -B -j3 -C "$T/build/files" CFLAGS="-O1 -g -Wall -Wextra ${CFLAGS_EXTRA:--Werror}" LDFLAGS="${CFLAGS_EXTRA:-}" >/dev/null || { echo "FAIL: Files doesn't build"; exit 1; }
	sudo -n ip link set lo up 2>/dev/null
	ssh-keygen -q -t ed25519 -N '' -f "$T/ssh/host"; ssh-keygen -q -t ed25519 -N '' -f "$T/ssh/me"; cp "$T/ssh/me.pub" "$T/ssh/ok"
	printf 'Port 2222\nListenAddress 127.0.0.1\nListenAddress 127.0.0.2\nHostKey %s\nAuthorizedKeysFile %s\nPidFile none\nStrictModes no\nUsePAM no\nPasswordAuthentication no\nSubsystem sftp internal-sftp\n' \
		"$T/ssh/host" "$T/ssh/ok" > "$T/ssh/conf"
	/usr/sbin/sshd -f "$T/ssh/conf" -D -E "$T/ssh/log" &
	# (another, that refuses to rename anything)
	sed -e 's/^Port .*/Port 2224/' -e 's/internal-sftp$/internal-sftp -P rename,posix-rename/' "$T/ssh/conf" > "$T/ssh/conf2"
	/usr/sbin/sshd -f "$T/ssh/conf2" -D -E "$T/ssh/log2" &
	# (gvfs runs the ssh in PATH; ssh reads the real home's settings, whatever HOME says)
	mkdir -p "$T/bin"
	printf '#!/bin/sh\nexec /usr/bin/ssh -F /dev/null -i %s -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null "$@"\n' "$T/ssh/me" > "$T/bin/ssh"
	chmod +x "$T/bin/ssh"
	Xvfb :95 -screen 0 1024x768x24 -nolisten tcp >/dev/null 2>&1 &
	sleep 1.5
	INNER=1 G4T="$T" PATH="$T/bin:$PATH" LANG=C.UTF-8 HOME="$T/home" DISPLAY=:95 G4_FILES_NO_UNIQUE=1 NO_AT_BRIDGE=1 \
		dbus-run-session -- bash "$0" 2>&1 | grep -v -e dbus-daemon -e portal -e pw.conf -e fusermount -e "fuse:" -e "^$"
	exit "${PIPESTATUS[0]}"
fi
F="$T/build/files/g4-files"
U="sftp://$(id -un)@127.0.0.1:2222$T/srv"
pass=0 fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1: ${2:-}"; sed 's/^/     | /' "$T/op.log" | head -12; fail=$((fail + 1)); }
check() { local what="$1"; shift; if "$@"; then ok "$what"; else bad "$what" "$*"; fi; }
op() { timeout 60 "$F" --op "$@" > "$T/op.log" 2>&1; }
said() { grep -qF -- "$1" "$T/op.log"; }
same() { diff -r "$1" "$2" > /dev/null 2>&1; }
fresh() { rm -rf "$T/w" "$T/srv"; mkdir -p "$T/w/from" "$T/srv"; cd "$T/w" || exit 1; }
timeout 20 gio mount "sftp://$(id -un)@127.0.0.1:2222/" < /dev/null > "$T/op.log" 2>&1
gio list "$U" >> "$T/op.log" 2>&1 || { bad "connect" ""; tail -5 "$T/ssh/log"; exit 1; }
fuse() { grep -q " $XDG_RUNTIME_DIR/gvfs fuse.gvfsd-fuse " /proc/mounts; }
if [ -n "${G4_NO_FUSE:-}" ]; then check "no FUSE" eval '! fuse'; else check "gvfs's FUSE has the server as a folder, as on G4 Linux" fuse; fi

fresh
mkdir -p from/D/sub; head -c 3M /dev/urandom > from/D/big; echo s > from/D/sub/s; cp -a from ref
op copy "$U" from/D
check "a folder copied to a server: whole, nothing hidden left" eval 'same ref/D "$T/srv/D" && [ "$(ls -A "$T/srv")" = D ]'
op copy "$PWD/from" "$U/D"
check "... and the other way, its name taken, Stop: the one here as it was" same ref/D from/D
rm -rf "$T/srv/D"
op move "$U" from/D
check "a move to a server: there, gone here" eval 'same ref/D "$T/srv/D" && [ ! -e from/D ]'
op move "$PWD/from" "$U/D"
check "a move from a server: here, gone there" eval 'same ref/D from/D && [ ! -e "$T/srv/D" ]'
mkdir "$T/srv/M"; echo one > "$T/srv/M/f"; touch -d '1 hour ago' "$T/srv/M/f"
G4_FILES_TEST_MEANWHILE="echo two > '$T/srv/M/f'" op move "$PWD/from" "$U/M"
check "... but not a file that was changed there meanwhile" eval '[ "$(cat "$T/srv/M/f")" = two ]'
rm -rf "$T/srv/M" from/M
mkdir -p "$T/srv/D"; echo old > "$T/srv/D/big"; echo k > "$T/srv/D/kept"
G4_FILES_TEST_ANSWER=merge,keep op copy "$U" from/D
check "merged into a folder on a server, both kept" eval '[ "$(cat "$T/srv/D/big")" = old ] && cmp -s "$T/srv/D/big 2" ref/D/big && [ -f "$T/srv/D/kept" ] && [ -f "$T/srv/D/sub/s" ]'
rm -rf "$T/srv/D"
G4_FILES_TEST_STOP_AT=1000000 op copy "$U" from/D
check "Stop: nothing of it is left on the server" [ -z "$(ls -A "$T/srv")" ]
G4_FILES_TEST_KILL=part G4_FILES_TEST_STOP_AT=1000000 op move "$U" from/D
check "killed half way: nothing with its name there, all of it here" eval '[ ! -e "$T/srv/D" ] && same ref/D from/D'
left=$(ls -A "$T/srv")
G4_FILES_TEST_ANSWER=keep op copy "$U" from/D
check "... left alone by the next copy: another computer might be at work on it" [ -d "$T/srv/$left" ]
touch -d '8 days ago' "$T/srv/$left"; rm -rf "$T/srv/D"
op copy "$U" from/D
check "... and cleared once it is a week old" [ "$(ls -A "$T/srv")" = D ]
fresh
echo new > from/f; echo old > "$T/srv/f"
G4_FILES_TEST_ANSWER=replace op copy "$U" from/f
check "replace a file on a server (no Trash there)" eval '[ "$(cat "$T/srv/f")" = new ] && [ "$(ls -A "$T/srv")" = f ]'
mkdir "$T/srv/ro"; chmod 555 "$T/srv/ro"
op move "$U/ro" from/f
check "a folder there that can't be written to: said, the original kept" eval 'said "permission" && [ -f from/f ]'
chmod 755 "$T/srv/ro"
fresh
mkdir -p from/D "$T/srv/.g4-copying-0a1b2c/Film"; echo x > from/D/x; echo reel > "$T/srv/.g4-copying-0a1b2c/Film/reel 1"
op copy "$U" from/D
check "another computer's copy, going on in the same folder: not touched" [ -f "$T/srv/.g4-copying-0a1b2c/Film/reel 1" ]
if fuse; then   # (gvfs's FUSE, without gvfs, is a server mounted as a disk)
	rm -rf "$T/srv/D"; GIO_USE_VFS=local op copy "$(echo "$XDG_RUNTIME_DIR"/gvfs/sftp:*)$T/srv" from/D
	check "... nor on a server mounted as a disk" eval 'same from/D "$T/srv/D" && [ -f "$T/srv/.g4-copying-0a1b2c/Film/reel 1" ]'
fi
fresh
mkdir from/R; echo r > from/R/r; chmod 555 from/R
op copy "$U" from/R
check "a read-only folder: there, read-only, nothing hidden left" eval '[ "$(cat "$T/srv/R/r")" = r ] && [ "$(stat -c %a "$T/srv/R")" = 555 ] && [ "$(ls -A "$T/srv")" = R ]'
chmod 755 from/R "$T/srv/R" 2>/dev/null
fresh
mkdir from/D; mkfifo from/D/pipe; echo z > from/D/z
op copy "$U" from/D
check "a pipe in a folder: named, and what comes after it is there" eval 'said "pipe" && [ "$(ls -A "$T/srv/D")" = z ]'
fresh
mkdir -p from/D/sub; head -c 1M /dev/urandom > from/D/big; echo s > from/D/sub/s; echo f > from/f; cp -a from ref
timeout 20 gio mount "sftp://$(id -un)@127.0.0.1:2224/" < /dev/null > "$T/op.log" 2>&1
op copy "${U/:2222/:2224}" from/D from/f
check "a server that can't rename: all there, nothing hidden left" eval 'same ref/D "$T/srv/D" && same ref/f "$T/srv/f" && [ "$(ls -A "$T/srv" | wc -l)" = 2 ]'

# --- One item reached two ways: by a link there (as public_html is to www at many a web host), or
# by the server's other address. Nothing says so, and to replace it by itself would leave neither.
V=${U/127.0.0.1/127.0.0.2} N=${U/:2222/:2224} ONE="both are the same item"
timeout 20 gio mount "sftp://$(id -un)@127.0.0.2:2222/" < /dev/null > "$T/op.log" 2>&1
web() { fresh; mkdir -p "$T/srv/www/D/sub"; ln -s www "$T/srv/public_html"; echo page > "$T/srv/www/f"; echo x > "$T/srv/www/D/x"; cp -a "$T/srv/www" ref; }
web; G4_FILES_TEST_ANSWER=replace op move "$U/public_html" "$U/www/f"
check "a file moved to a link to its own folder, Replace: still there, and said" eval 'same ref "$T/srv/www" && said "$ONE"'
web; G4_FILES_TEST_ANSWER=merge,replace op move "$U/public_html" "$U/www/D" "$U/www/f"
check "... a folder, Merge and Replace: the same" eval 'same ref "$T/srv/www" && said "$ONE"'
web; G4_FILES_TEST_ANSWER=replace op move "$V/www" "$U/www/f"
check "... by the server's other address: the same" eval 'same ref "$T/srv/www" && said "$ONE"'
web; G4_FILES_TEST_ANSWER=replace op copy "$N/public_html" "$N/www/f"
check "... copied, on a server that can't rename: the same" eval 'same ref "$T/srv/www" && said "$ONE"'
web; op copy "$U/public_html/D/sub" "$U/www/D"
check "a folder copied into itself by such a link: once" eval '[ "$(find "$T/srv/www" -name x | wc -l)" = 2 ] && same ref/D/x "$T/srv/www/D/sub/D/x" && [ -z "$(find "$T/srv" -name ".g4-*")" ]'
gio mount -u "sftp://$(id -un)@127.0.0.1:2224/" 2>/dev/null; gio mount -u "sftp://$(id -un)@127.0.0.2:2222/" 2>/dev/null

# Connect to Server, by hand: Go's Command-K, an address with nothing after the name, and the list.
shot() { [ -z "${G4_SHOTS:-}" ] || import -window root "$G4_SHOTS/connect-$1.png"; }
ui() { env -u NO_AT_BRIDGE python3 "$ROOT/scripts/tests/ui.py" g4-files "$@" 2>> "$T/op.log"; }
gio mount -u "sftp://$(id -un)@127.0.0.1:2222/" 2>/dev/null
: > "$T/op.log"
env -u NO_AT_BRIDGE GTK_MODULES=gail:atk-bridge "$F" "$T/w" > "$T/files.log" 2>&1 & fpid=$!
sleep 4
win=$(xdotool search --onlyvisible --pid $fpid 2>/dev/null | tail -1)
xdotool windowfocus "$win"; sleep .3; xdotool key "${CMD_KEY:-super}+k"; sleep 1.5
shot open
ui click text "Server Address"; xdotool type "sftp://me:secret@127.0.0.1:2222"; xdotool key Return; sleep .6
check "a password in the address: said, nothing kept" eval 'ui tree | grep -q "Leave the password out" && [ ! -e "$T/home/.config/g4linux/servers" ]'
shot password
ui click text "Server Address"; xdotool key ctrl+a; xdotool type "smb://nas/share"; xdotool key Return; sleep .8
check "smb:// without the add-on: says what it needs" eval 'ui tree | grep -q "Windows shares need an add-on"'
shot smb
ui click "push button" OK; sleep .4
ui click text "Server Address"; xdotool key ctrl+a; xdotool type "sftp://127.0.0.1:2223"; xdotool key Return
for _ in $(seq 1 20); do ui tree | grep -q "The server is there" && break; sleep .5; done
shot refused
check "nothing answers at that port: said so, and not kept" eval 'ui tree | grep -q "The server is there, but" && [ ! -e "$T/home/.config/g4linux/servers" ]'
ui click text "Server Address"; xdotool key ctrl+a; xdotool type "sftp://$(id -un)@127.0.0.1:2222"; xdotool key Return
for _ in $(seq 1 30); do [ -s "$T/home/.config/g4linux/servers" ] && break; sleep .5; done
check "connected, and in the list" grep -qx "sftp://$(id -un)@127.0.0.1:2222/" "$T/home/.config/g4linux/servers"
sleep 1.5; shot connected
check "... and gvfs has it" eval 'gio mount -l | grep -q "sftp://$(id -un)@127.0.0.1"'
check "... with nothing for GLib or the sanitizers to say" eval '! grep -E "CRITICAL|AddressSanitizer|runtime error" "$T/files.log"'

# Windows Sharing put in while this Files is open and a server connected: its files, and gvfsd told, as its ebuild does.
# (After the check above: the dialog opened a second time, with any address, has GLib complain when ui.py reads the window.)
if [ -f "$T/smb/smb.mount" ] && [ -x "$(sed -n 's/^Exec=//p' "$T/smb/smb.mount")" ]; then
	sudo -n cp "$T"/smb/*.mount /usr/share/gvfs/mounts/; pkill -USR1 -x gvfsd; sleep 1
	check "the add-on put in: what was connected still is" eval 'gio mount -l | grep -q "sftp://$(id -un)@127.0.0.1" && gio list "$U" > /dev/null'
	win=$(xdotool search --onlyvisible --pid $fpid 2>/dev/null | tail -1)
	xdotool windowfocus "$win"; sleep .3; xdotool key "${CMD_KEY:-super}+k"; sleep 1.5
	ui click text "Server Address"; xdotool key ctrl+a; xdotool type "smb://127.0.0.1:2223/share"; xdotool key Return
	for _ in $(seq 1 40); do ui tree > "$T/tree"; grep -q "The server is there\|couldn’t connect\|didn’t a[nc]\|add-on\|can’t connect" "$T/tree" && break; sleep .5; done
	shot smb-there; grep -o "[^\"]*\(The server is there\|couldn’t connect\|didn’t a[nc]\|add-on\|can’t connect\)[^\"]*" "$T/tree" | head -2
	check "... and the same Files tries the server: no word of an add-on" eval '! grep -q "add-on\|can’t connect to" "$T/tree" && grep -q "The server is there\|couldn’t connect\|didn’t a[nc]" "$T/tree"'
else echo "SKIPPED: the add-on put in while Files is open (no gvfsd-smb in G4_GVFS_ROOT)"; fi
kill $fpid 2>/dev/null
echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
