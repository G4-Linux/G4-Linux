#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files on a server over SFTP: copies, moves, merges, Undo, Stop and being killed half way,
# as files-copy.sh tests on disks. An sshd of its own on the loopback, inside isolate.sh's
# namespaces (its own network, /usr and processes):
#
#   bin/forge run scripts/tests/isolate.sh bash scripts/tests/files-server.sh
#
# Needs sshd, Xvfb, gvfs, and its SFTP backend: G4_GVFS_ROOT is where a package with it
# (Debian's gvfs-backends) was unpacked, if it isn't installed.
set -uo pipefail
[ -n "${G4_ISOLATED:-}" ] || { echo "run it through scripts/tests/isolate.sh"; exit 1; }
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
T="${G4T:-$HOME/g4-files-server}"
if [ -z "${INNER:-}" ]; then
	rm -rf "$T"; mkdir -p "$T/build" "$T/home/.local/share/Trash/files" "$T/home/.local/share/Trash/info" "$T/srv" "$T/ssh"
	if [ -n "${G4_GVFS_ROOT:-}" ]; then
		sudo -n cp -rn "$G4_GVFS_ROOT"/usr/. /usr/ 2>/dev/null
		# (G4 Linux comes without the backend for Windows shares; this /usr is isolate.sh's own)
		sudo -n rm -f /usr/share/gvfs/mounts/smb.mount /usr/share/gvfs/mounts/smb-browse.mount
	fi
	[ -x /usr/libexec/gvfsd-sftp ] || { echo "SKIPPED, nothing tested: no gvfsd-sftp (see G4_GVFS_ROOT)"; exit 77; }
	cp -r "${FILES_SRC:-$ROOT/apps/files}" "$T/build/files"
	make -s -B -j3 -C "$T/build/files" CFLAGS="-O1 -g -Wall -Wextra ${CFLAGS_EXTRA:--Werror}" LDFLAGS="${CFLAGS_EXTRA:-}" >/dev/null || { echo "FAIL: Files doesn't build"; exit 1; }
	sudo -n ip link set lo up 2>/dev/null
	ssh-keygen -q -t ed25519 -N '' -f "$T/ssh/host"; ssh-keygen -q -t ed25519 -N '' -f "$T/ssh/me"; cp "$T/ssh/me.pub" "$T/ssh/ok"
	printf 'Port 2222\nListenAddress 127.0.0.1\nHostKey %s\nAuthorizedKeysFile %s\nPidFile none\nStrictModes no\nUsePAM no\nPasswordAuthentication no\nSubsystem sftp internal-sftp\n' \
		"$T/ssh/host" "$T/ssh/ok" > "$T/ssh/conf"
	/usr/sbin/sshd -f "$T/ssh/conf" -D -E "$T/ssh/log" & 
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
kill $fpid 2>/dev/null
check "... with nothing for GLib or the sanitizers to say" eval '! grep -E "CRITICAL|AddressSanitizer|runtime error" "$T/files.log"'
echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
