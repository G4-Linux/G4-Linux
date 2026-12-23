#!/bin/bash
# The sample keychain for Passwords' screenshot: made-up sites (example domains) and
# networks, in the screenshot session's own keychain. Run with shots.sh x.
set -u
T=${G4SITE_TMP:-$HOME/work/site27/s1}
B=$T/build
K=$B/keychain/g4-keychain
# (the daemon by the pid kept as it started, while it's still that: shots.sh quit stops it)
kd=$(cat $T/keychaind.pid 2>/dev/null)
if ! { [ -n "$kd" ] && cat /proc/$kd/cmdline 2>/dev/null | tr '\0' '\n' | grep -qxF -- "$B/keychain/g4-keychaind"; }; then
	XDG_DATA_HOME=$(readlink -f $HOME)/.local/share setsid $B/keychain/g4-keychaind > $T/keychaind.log 2>&1 < /dev/null &
	echo $! > $T/keychaind.pid; sleep 1
fi
echo 'kōwhai-sample' | $K unlock
add() { printf '%s\n' "$5" | $K set "$1" "$2" "$3" "$4"; }
add web https://library.example.org aroha.tane "Public Library" 'pukapuka-42'
add web https://tramping.example.org aroha "Tramping Club" 'huts-and-tracks'
add web https://kayaks.example.com aroha.tane@example.com "Kayak Hire" 'paddle-on-2027'
add web https://school.example.net aroha.tane "School Portal" 'report-cards'
add web https://photos.example.org aroha "Photo Club" 'golden-hour'
add web https://choir.example.com aroha.tane "Choir Rehearsals" 'alto-section'
add mail aroha "" "Mail account aroha" 'pōhutukawa-2026'
add account https://calendar.example.com aroha.tane "Calendar & Contacts" 'dav-sample'
$K list | cut -f2-5
