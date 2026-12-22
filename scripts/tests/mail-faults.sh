#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mail's sending against servers that go wrong, on a disk that fills up, and killed at any moment; the server
# counts what it took. In the build VM, with a good test mail server running (mail-server.sh, or its like):
#   mail-faults.sh MAIL_TEST SRV IMAPS_PORT USER      SRV: that server's folder (server.pem, server.key, ca.pem);
#                                                     G4_MAIL_TEST_PASSWORD: USER's password; ROUNDS: random kills (60)
#                                                     BREAKS: a connection cut in a big message, over and over (10)
# It signals only processes it started. No root: the small disk is a tmpfs in a user namespace.
set -u
T=$1 SRV=$2 IMAP=$3 USER_=$4
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d /var/tmp/mail-faults.XXXXXX); mkdir $W/srv $W/home
cp $SRV/server.pem $SRV/server.key $W/srv/ || exit 1
python3 $HERE/mail-faults.py $W/srv $IMAP > $W/server.out 2>&1 & S=$!
trap 'kill $S 2>/dev/null; rm -rf $W' EXIT
export SSL_CERT_FILE=$SRV/ca.pem HOME=$W/home G4_MAIL_TEST_FLAGS=$W/srv ASAN_OPTIONS=detect_leaks=0
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME
# (till it listens: on a busy machine that takes over a second, and the first message then finds nobody there)
for _ in $(seq 300); do [ "$(ss -Hltn 'sport = :20466 or sport = :20994' | wc -l)" = 2 ] && break; kill -0 $S 2>/dev/null || break; sleep .1; done
kill -0 $S || { cat $W/server.out; exit 1; }
LOG=$W/srv/faults.log bad=0
unshare -Urm bash -c "mount -t tmpfs -o size=64m tmpfs $W/home && G4_MAIL_TEST_SMALL_DISK=1 exec $T faults localhost 20466 20994 $USER_ $LOG" || { echo "faults: exit $?"; bad=1; }

rm -rf $W/home; mkdir $W/home
$T breaks localhost 20466 20994 $USER_ $LOG ${BREAKS:-10} || { echo "breaks: exit $?"; bad=1; }
rm -rf $W/home; mkdir $W/home
$T damaged || { echo "damaged: exit $?"; bad=1; }

taken() { grep -c "^TAKEN $1 " $LOG; }
fresh() { rm -rf $W/home; mkdir $W/home; $T queue 20466 add $1 Kill || { echo "FAIL add $1"; bad=1; }; }
# run it, kill it when the server logs EVENT for WHO (or after a delay), then start it again twice, as Mail would
judge() { local who=$1 out n
	$T queue 20466 run 6 > /dev/null; out=$($T queue 20466 run 6 | tail -1); n=$(taken $who)
	case "$n:$out" in
	"1:waiting 0 unknown 0"|"1:waiting 0 unknown 1"|"0:waiting 0 unknown 1") echo "  $who: taken $n, $out" ;;
	*) echo "FAIL $who: taken $n, $out"; bad=1 ;; esac; last="$n:$out"; }
for ev in RCPT DATA TAKEN ANSWERED; do
	who=slow-kill-$ev; [ $ev = ANSWERED ] && who=ok-kill-$ev; fresh $who
	$T queue 20466 run 20 > /dev/null 2>&1 & p=$!
	for _ in $(seq 2000); do grep -q "^$ev $who " $LOG && break; sleep .002; done
	kill -9 $p; wait $p 2>/dev/null; echo "killed at $ev"; judge $who
	case $ev in RCPT|DATA) [ $(taken $who) = 1 ] || [ "${last#*:}" = "waiting 0 unknown 1" ] || bad=1 ;; esac
done
k1=0 k0=0 u=0
for i in $(seq ${ROUNDS:-60}); do
	who=ok-r$i; fresh $who
	$T queue 20466 run 20 > /dev/null 2>&1 & p=$!
	sleep 0.0$(printf %02d $((RANDOM % 70))); kill -9 $p 2>/dev/null; wait $p 2>/dev/null
	judge $who > $W/j; grep FAIL $W/j
	case "$last" in "1:"*"unknown 0") k1=$((k1+1)) ;; "1:"*) u=$((u+1)) ;; *) k0=$((k0+1)) ;; esac
done
echo "$i random kills: sent once $k1; sent once and asked about $u; not sent and asked about $k0"
[ $bad = 0 ] && echo "mail-faults: all passed" || echo "mail-faults: FAILED"; exit $bad
