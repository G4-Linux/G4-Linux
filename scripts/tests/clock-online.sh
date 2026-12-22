#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A Mac whose clock is wrong, and the network that comes up some time after it has started:
# how long until chrony has the right time? The build root's own chronyd (it never touches a
# clock here: -x), in a network and a /run of its own, with a name server and a time server
# that are there only once "the network is up". Then dhcpcd's hook runs, or doesn't.
#   scripts/tests/clock-online.sh     (inside the forge VM)
set -u
cd "$(dirname "$0")/../.." || exit 2
. forge/lib.sh
Q=$(command -v qemu-ppc-static || command -v qemu-ppc)
[ -n "$Q" ] && [ -x "$BR/usr/sbin/chronyd" ] || { echo "needs qemu-ppc, and chrony in the build root" >&2; exit 2; }
if [ "${1:-}" != inside ]; then
	exec unshare -rnm --propagation private "$0" inside "$BR" "$Q" "$PWD/${HOOK:-installer/clock.dhcpcd-hook}"
fi
BR=$2 Q=$3 HOOK=$4
mount -t tmpfs tmpfs /run && mkdir -p -m 750 /run/t/s || exit 2
# (a mount of this test's own, nobody else sees it: the build root's programs read its /etc)
echo "nameserver 127.0.0.1" > /run/t/resolv.conf && mount --bind /run/t/resolv.conf "$BR/etc/resolv.conf" || exit 2
ip link set lo up || exit 2
printf 'pool time.test iburst maxsources 1\nmakestep 1.0 3\ndriftfile /run/t/drift\npidfile /run/t/pid\nbindcmdaddress /run/t/s/chronyd.sock\n' > /run/t/chrony.conf
# (the hook calls /usr/bin/chronyc: here that's the build root's)
printf '#!/bin/sh\nexec %s -cpu 7447a -L %s %s/usr/bin/chronyc -h /run/t/s/chronyd.sock "$@"\n' "$Q" "$BR" "$BR" > /run/t/chronyc
chmod 755 /run/t/chronyc; sed 's|/usr/bin/chronyc|/run/t/chronyc|' "$HOOK" > /run/t/hook

net='
import socket, struct, threading, time
def dns():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 53))
    while True:
        q, a = s.recvfrom(512); i = 12
        while q[i]: i += q[i] + 1
        t = struct.unpack(">H", q[i+1:i+3])[0]; one = t == 1
        r = q[:2] + b"\x81\x80" + struct.pack(">HHHH", 1, one, 0, 0) + q[12:i+5]
        if one: r += b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 60, 4) + bytes([127, 0, 0, 1])
        s.sendto(r, a)
def ntp():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 123))
    while True:
        q, a = s.recvfrom(512)
        def ts(): n = time.time() + 2208988800 + 1000000; return struct.pack(">II", int(n) & 0xffffffff, int(n % 1 * 2**32))
        r = ts()
        s.sendto(struct.pack(">BBbbII4s", 0x24, 1, q[2], -20, 0, 0, b"TEST") + r + q[40:48] + r + ts(), a)
threading.Thread(target=dns, daemon=True).start(); ntp()
'
fail=0
# trial yes|no: with the hook or without: seconds from the network's coming up until chrony has
# measured the time
trial() {
	local d n s t0
	"$Q" -cpu 7447a -L "$BR" "$BR/usr/sbin/chronyd" -d -x -U -u root -f /run/t/chrony.conf > /run/t/log 2>&1 & d=$!
	sleep 8                                  # (it has asked once, for nothing; next at 28 s, 84 s, ...)
	python3 -c "$net" & n=$!
	sleep 1; t0=$SECONDS
	[ "$1" = no ] || (reason=BOUND; interface=wlan0; . /run/t/hook)
	s=never
	while [ $((SECONDS - t0)) -lt 60 ]; do
		grep -q "System clock wrong by\|Selected source" /run/t/log && { s=$((SECONDS - t0)); break; }
		sleep .2
	done
	kill $d $n; wait $d $n 2>/dev/null
	[ "$s" != never ] || sed 's/^/   /' /run/t/log >&2
	echo "$s"
}
a=$(trial no); b=$(trial yes)
echo "without the hook: the time is there $a s after the network"
if [ "$b" != never ] && [ "$b" -le 12 ]; then echo "PASS  with it: $b s"; else echo "FAIL  with it: $b s"; fail=1; fi
exit $fail
