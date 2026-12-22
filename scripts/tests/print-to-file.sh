#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Print to File in every program that prints with g4print.h: a PDF in Documents (whatever that folder is called), by the
# document's name; then in the folder chosen last; and somewhere sensible when that folder has gone. In the VM:
#   bin/forge run bash scripts/tests/print-to-file.sh [APPSDIR]
set -u
cd "$(dirname "$0")/../.." || exit 2
A=${1:-apps}; T=$(mktemp -d /var/tmp/print-to-file.XXXXXX); X=; fail=0
cleanup() { [ -n "$X" ] && kill "$X" 2>/dev/null; wait 2>/dev/null; rm -rf "${T:?}"; }
trap cleanup EXIT
mkdir -m 700 "$T/run"; mkdir "$T/config"
mkfifo "$T/n"; exec 7<> "$T/n"
Xvfb -displayfd 7 -screen 0 800x600x24 -nolisten tcp > "$T/x.log" 2>&1 & X=$!
read -r -t 30 -u 7 D || { echo "no screen"; exit 2; }
n=0; first=
for h in "$A"/*/g4print.h; do
	a=$(basename "$(dirname "$h")"); n=$((n + 1))
	[ -z "$first" ] || cmp -s "$first" "$h" || { echo "   FAILED: $h isn't the same as $first"; fail=1; }
	first=${first:-$h}
	echo "== $a"
	gcc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -I"$A/$a" \
		-o "$T/t-$a" scripts/tests/print-to-file.c $(pkg-config --cflags --libs gtk+-unix-print-3.0) || { fail=1; continue; }
	H="$T/home-$a"; mkdir -p "$H/Tāhuna 50% #1 docs" "$H/A disk"
	echo "XDG_DOCUMENTS_DIR=\"$H/Tāhuna 50% #1 docs\"" > "$T/config/user-dirs.dirs"
	env -u GTK_MODULES DISPLAY=":$D" HOME="$H" XDG_CONFIG_HOME="$T/config" XDG_RUNTIME_DIR="$T/run" DBUS_SESSION_BUS_ADDRESS=disabled: \
		LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory GTK_THEME=Adwaita ASAN_OPTIONS=detect_leaks=0 \
		timeout 60 "$T/t-$a" "$H/Tāhuna 50% #1 docs" "$H/A disk" "$H" 2> "$T/err"
	r=$?; [ $r = 0 ] || fail=1; [ $r = 124 ] && echo "   FAILED: no end to it in a minute"
	grep -E 'ERROR: AddressSanitizer|runtime error|CRITICAL' "$T/err" && fail=1
done
[ $n -gt 0 ] || fail=1
[ $fail = 0 ] && echo "PRINT TO FILE: passed ($n programs)" || echo "PRINT TO FILE: FAILED"
exit $fail
