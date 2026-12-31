#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mail itself with nobody at it: mail-windows.c opens its windows, presses what's in them and answers its sheets. Each scenario has a home, a
# bus and a network of its own, on a screen of the test's: no server is reached, and a script stands in for g4-calendar. In the build VM:
#   scripts/tests/mail-windows.sh [SCENARIO...]     MAIL_OBJS: a folder where apps/mail has been built this way already, to save the time
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/mail-windows.XXXXXX) X= bad=0
trap '[ -n "$X" ] && kill $X 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir $W/apps $W/bin
cp -a $S/apps/keychain $W/apps/ && cp -a ${MAIL_OBJS:-$S/apps/mail} $W/apps/mail && cd $W/apps/mail || exit 1
C="-O1 -g -fsanitize=address -fno-omit-frame-pointer"
make -s -j3 WEBKIT=0 CFLAGS="$C" LDFLAGS="$C" g4-mail > $W/build.log 2>&1 || { tail -20 $W/build.log; exit 1; }
P="gtk+-3.0 x11 gio-2.0 sqlite3 openssl libcurl"
F="-std=gnu11 -Wall -Wextra -I. -I../keychain -DHAVE_KEYCHAIN $(pkg-config --cflags $P)"
cc $C $F '-DMAIL_OAUTH_CONF="/nowhere"' -Dmain=mail_main -c -o main-test.o main.c &&
	cc $C $F -o mail-windows $S/scripts/tests/mail-windows.c -Wl,--wrap=account_try_in -Wl,--wrap=account_try_smtp -Wl,--wrap=sqlite3_open_v2 -Wl,--wrap=g_get_monotonic_time $(ls *.o | grep -vE '^(main|test|bar-test)\.o$') $(pkg-config --libs $P) -lm || exit 1

cat > $W/bin/g4-calendar <<'E'
#!/bin/bash
# as slow as it can be on an old Mac
cat > /dev/null
case "$1" in
--invitation) sleep .5; printf 'method\trequest\nuid\tdinner-1\ntitle\tDinner\nwhen\tSunday\nstart\t1799560800\norganizer\tmere@example.org\norganizer-name\tMere Ngata\nme\tana@g4test.nz\nstate\tnew\n'; echo looked >> ~/calendar.log ;;
--answer=*) sleep 1.5; echo "$1" >> ~/calendar.log; printf 'BEGIN:VCALENDAR\r\nVERSION:2.0\r\nMETHOD:REPLY\r\nEND:VCALENDAR\r\n' ;;
esac
E
chmod 755 $W/bin/g4-calendar
Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) PATH=$W/bin:$PATH GDK_BACKEND=x11 G_DEBUG=fatal-criticals NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 TZ=Pacific/Auckland ASAN_OPTIONS=detect_leaks=0
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME DBUS_SESSION_BUS_ADDRESS WAYLAND_DISPLAY LANGUAGE
for s in ${@:-$(./mail-windows)}; do
	H=$W/home-$s; mkdir -p -m 700 $H/run
	HOME=$H XDG_RUNTIME_DIR=$H/run timeout -k 3 90 unshare -Urnpf --kill-child --mount-proc bash -c 'ip link set lo up; dbus-run-session -- ./mail-windows $0' $s 2> $H/err; r=$?
	[ $r = 0 ] && continue
	echo "  FAIL $s: exit $r"; bad=1
	grep -m3 -A6 'ERROR: AddressSanitizer\|CRITICAL' $H/err | cut -c1-150
done
[ $bad = 0 ] && echo "mail-windows: all passed" || echo "mail-windows: FAILED"; exit $bad
