#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# polkit slower to start than D-Bus waits (25 seconds; an old Mac starting from a disc): the password
# prompt's agent still becomes the session's, with the real polkitd and dbus-daemon, in the forge VM.
#   scripts/tests/polkit-agent-late.sh [AGENTDIR]     (default apps/polkit; an older copy gives up)
# 1. The first start of polkitd takes 40 seconds. 2. There is none for the time all the asking takes;
# then a program starts it. Its own mount namespace (sudo), on tmpfs: no live system folder is written.
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
if [ "$2" != inner ]; then
	cd "$(dirname "$0")/../.."; SRC=$(realpath "${1:-apps/polkit}"); T=$(mktemp -d /var/tmp/polkit-late.XXXXXX); trap 'rm -rf --one-file-system "$T"' EXIT
	chmod 755 $T; cp -r "$SRC" $T/a; sed 's/{5, 15, 30, 60, 60, 60, 60, 60}/{2, 2}/' "$SRC/g4-polkit-agent.c" > $T/short.c
	{ make -C $T/a clean; make -C $T/a g4-polkit-agent && cp $T/a/g4-polkit-agent $T/agent && cp $T/short.c $T/a/g4-polkit-agent.c && make -C $T/a g4-polkit-agent && cp $T/a/g4-polkit-agent $T/agent-short; } > $T/log 2>&1 || { tail -4 $T/log; exit 2; }
	sudo unshare -m --propagation private bash "$PWD/scripts/tests/${0##*/}" $T inner; exit $?
fi
T=$1; U=$SUDO_UID; SID=$(sed 's/.*session-\([0-9a-z]*\)\.scope.*/\1/' /proc/self/cgroup); fail=0; K=()
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mount -t tmpfs -o mode=755 tmpfs /mnt; mkdir /mnt/s; mount -t tmpfs -o mode=755 tmpfs /run; mkdir -p /run/dbus /run/systemd/{sessions,seats,users,machines}
printf 'UID=%s\nUSER=x\nACTIVE=1\nIS_DISPLAY=1\nSTATE=active\nREMOTE=0\nTYPE=x11\nCLASS=user\nSEAT=seat0\nVTNR=7\n' $U > /run/systemd/sessions/$SID
printf 'NAME=x\nSTATE=active\nDISPLAY=%s\nSESSIONS=%s\nACTIVE_SESSIONS=%s\nSEATS=seat0\n' $SID $SID $SID > /run/systemd/users/$U
cat > /mnt/start <<'S'
#!/bin/sh
[ -e /mnt/never ] && exit 1
[ -e /mnt/once ] || { : > /mnt/once; sleep 40; }
exec /usr/lib/polkit-1/polkitd --no-debug
S
chmod 755 /mnt/start; printf '[D-BUS Service]\nName=org.freedesktop.PolicyKit1\nExec=/mnt/start\nUser=root\n' > /mnt/s/org.freedesktop.PolicyKit1.service
mount --bind /mnt/s /usr/share/dbus-1/system-services
trap 'kill "${K[@]}" 2>/dev/null' EXIT
person() { setpriv --reuid $U --regid $U --init-groups "$@"; }
registered() { grep -c 'password prompt now' /mnt/agent.log; }
bus() { dbus-daemon --system --nofork --nopidfile > /mnt/dbus.log 2>&1 & BUS=$!; K+=($BUS); sleep 2; }
asks() {   # does a check now reach the agent? (With no display its dialog closes at once: "dismissed" is the agent's answer. With no agent there's none.)
	person sleep 60 & local p=$!; K+=($p); sleep .5
	timeout 6 pkcheck -u -a org.freedesktop.policykit.exec -p $p,$(sed 's/.*) //' /proc/$p/stat | cut -d' ' -f20),$U > /mnt/asks 2>&1; local r=$?
	kill $p; { [ $r = 124 ] || grep -q dismissed /mnt/asks; } && echo asked || echo "not asked: $r $(head -1 /mnt/asks)"; }
echo "== polkitd's first start takes 40 seconds"
bus; person $T/agent > /mnt/agent.log 2>&1 & A=$!; K+=($A)
for i in $(seq 120); do [ "$(registered)" -gt 0 ] && break; kill -0 $A 2>/dev/null || break; sleep 1; done
sed 's/^/      /' /mnt/agent.log | cut -c1-190; ok "the agent is still there" "$(kill -0 $A 2>/dev/null && echo yes)" yes; ok "and a program that needs a password asks through it" "$(asks)" asked
kill $A 2>/dev/null; kill $(pgrep -P $BUS) $BUS 2>/dev/null; sleep 1
echo "== No polkitd until long after the last try"
: > /mnt/never; bus; person $T/agent-short > /mnt/agent.log 2>&1 & A=$!; K+=($A); sleep 12
j() { sed 's/.*) //' /proc/$A/stat 2>/dev/null | awk '{print $12 + $13}'; w=$(awk '/^voluntary/ {print $2}' /proc/$A/status 2>/dev/null); }
j > /dev/null; a=$w; sleep 15; j > /dev/null; ok "nothing runs while it waits (wake-ups in 15 s)" "$((w - a))" 0
rm /mnt/never; asks > /dev/null; sleep 4; ok "polkit started by a program: the agent is the prompt" "$(registered)" 1; ok "and is asked" "$(asks)" asked
[ $fail = 0 ] && echo "POLKIT AGENT LATE: passed" || echo "POLKIT AGENT LATE: FAILED"
exit $fail
