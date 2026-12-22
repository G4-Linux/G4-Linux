#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A recording in Voice Memos that ends while the disk doesn't answer: the window isn't held, and what was recorded is kept, as far
# as the disk took it. No screen or sound card needed; it takes most of a minute.
#   scripts/tests/voicememos-disk.sh            (built with AddressSanitizer and UBSan)
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/../../apps/voicememos"
T="$(mktemp -d /var/tmp/voicememos-disk.XXXXXX)" || exit 1; trap 'rm -rf "${T:?}"' EXIT
gcc -std=gnu11 -g -O1 -Wall -Wextra -fsanitize=address,undefined -I"$SRC" -o "$T/t" "$HERE/voicememos-disk.c" \
	$(pkg-config --cflags --libs gtk+-3.0 gstreamer-1.0 x11) -lm || exit 1
export HOME="$T" XDG_DATA_HOME="$T/share" XDG_CONFIG_HOME="$T/config" XDG_CACHE_HOME="$T/cache"
export DBUS_SESSION_BUS_ADDRESS=disabled: ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 LC_ALL=C.UTF-8
"$T/t" well "$T/first.opus" > "$T/first" 2> "$T/first.err"      # (alone: it writes GStreamer's list of plugins, which the others read)
bad=0
for w in stuck full cancel; do for i in 1 2 3; do timeout -s KILL 120 "$T/t" $w "$T/$w$i.opus" > "$T/$w$i" 2> "$T/$w$i.err" & done; done; wait
check() {
	local got; got=$(cat "$T/$2")
	if [ "$got" = "$3" ] && ! grep -q 'runtime error\|AddressSanitizer' "$T/$2.err"; then echo "PASS  $1"; else
		echo "FAIL  $1"; echo "      it is:     $got"; echo "      should be: $3"; tail -20 "$T/$2.err"; bad=1; fi
}
check "Done" first "not held, ended well, the sound is there"
for i in 1 2 3; do	# (three at once: what depends on which thread is first may show in one of them)
	check "Done while the disk doesn't answer for 15 seconds" stuck$i "not held, ended well, the sound is there"
	check "...and then it's full" full$i "not held, ended, not well, the sound is there"
	check "given up while the disk doesn't answer, and then it's full" cancel$i "it comes back, and no file: yes"
done
cat "$T"/*.err | grep "held for" | sort | uniq
[ $bad = 0 ] && echo "voicememos-disk: all passed" || echo "voicememos-disk: FAILED"
exit $bad
