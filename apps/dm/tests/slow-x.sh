#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-dm's X start wait, with three stand-ins for the X server: one busy for 75 s, one that waits 75 s for a child that's
# busy (as the X server does for xkbcomp), and one asleep for 75 s. The first two are waited for ("still working", then
# ready); the last is stuck, and started again at 60 s. Side by side, under two minutes. As root in the forge VM, after
# vm.sh build:  sudo bash apps/dm/tests/slow-x.sh   (stops only what it starts)
set -u
W=$(mktemp -d /var/tmp/slow-x.XXXXXX) || exit 1; chmod 755 $W; bad=0; n=149; DM=${DM:-/tmp/g4dm/bin/g4-dm}
printf '%s\n' '#!/bin/bash' 'end=$((SECONDS+75)); while [ $SECONDS -lt $end ]; do :; done' > $W/work
{ echo '#!/bin/bash'; tail -n +2 $W/work; echo 'exec /usr/bin/Xvfb "$@"'; } > $W/busy
printf '%s\n' '#!/bin/bash' "$W/work" 'exec /usr/bin/Xvfb "$@"' > $W/child
printf '%s\n' '#!/bin/bash' 'sleep 75' 'exec /usr/bin/Xvfb "$@"' > $W/asleep
chmod 755 $W/work $W/busy $W/child $W/asleep
declare -A PID SCREEN
for kind in busy child asleep; do
	while [ -e /tmp/.X$n-lock ] || [ -e /tmp/.X11-unix/X$n ]; do n=$((n + 1)); done
	printf 'display=:%s\nvt=0\nx-server=%s\nx-options=-screen 0 800x600x24\ngreeter=/bin/false\nsession=/bin/false\nlog=%s\n' $n $W/$kind $W/$kind.log > $W/$kind.conf
	chmod 644 $W/$kind.conf; SCREEN[$kind]=$n; n=$((n + 1))
	# (only one g4-dm runs at a time: each has a /run/g4-dm of its own)
	setsid unshare -m sh -c 'mkdir -p /run/g4-dm; mount -t tmpfs -o mode=700 none /run/g4-dm && exec "$@"' sh "$DM" -n -c $W/$kind.conf < /dev/null > $W/$kind.out 2>&1 & PID[$kind]=$!
done
sleep 100
for kind in busy child asleep; do
	echo "== $kind"; grep -E 'X server' $W/$kind.log | sed 's/^[^]]*] //' | head -5; grep -iE 'fatal|error|cannot|already' $W/$kind.out | head -3
	if [ $kind = asleep ]; then grep -q 'still working' $W/$kind.log && { echo "WRONG: a stuck server was waited for"; bad=1; }
	else grep -q 'X server is ready' $W/$kind.log || { echo "WRONG: not waited for"; bad=1; }; fi
	kill -TERM -${PID[$kind]} 2>/dev/null
done
sleep 3; for kind in busy child asleep; do kill -KILL -${PID[$kind]} 2>/dev/null; rm -f /tmp/.X${SCREEN[$kind]}-lock /tmp/.X11-unix/X${SCREEN[$kind]}; done
rm -rf "${W:?}"; [ $bad = 0 ] && echo "slow-x: all passed"; exit $bad
