#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The App Store: a newer list of the repository comes while an app's page is shown, or while it asks whether to remove one. What's installed or removed is
# that app, and no other (store-list-renewed.c). Nothing is installed: its g4 and pkexec are the test's own. In the VM:
#   scripts/tests/store-list-renewed.sh [CASE...]    STORE=FILE: another g4-store.c, with what it includes beside it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/store-list.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
H=$(dirname "${STORE:-$S/shell/g4-store.c}")
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
sed 's/^int main(int argc, char \*\*argv)$/int store_main(int argc, char **argv)/' "$H/g4-store.c" > $W/g4-store.c
cc -std=gnu11 -O2 -g -Wall -Wextra $F -I$W -I"$H" -o $W/test "$S/scripts/tests/store-list-renewed.c" $(pkg-config --cflags --libs gtk+-3.0) -lm || exit 1
mkdir -p $W/bin $W/data/shell $W/db/dev-tool/tool0700-1.0 $W/db/app-shelf/shelf30-1.0
{ printf '[Store]\ncategories=Tools;\n'; for i in $(seq 10 60); do printf '\n[Shelf %s]\npackage=app-shelf/shelf%s\nblurb=One of the shelves\ncategory=Tools\nopen=shelf%s\n' $i $i $i; done; } > $W/data/shell/store.conf
for i in $(seq -w 0 1499); do printf 'dev-tool/tool%s\t1.0\t-\tA tool for this test, and nothing else\n' $i; done > $W/old
{ printf 'app-new/first\t1.0\t-\tNew in the list\n'; sed 's/1\.0/1.1/' $W/old; } > $W/new
printf '#!/bin/bash\n[ "$1" = catalogue ] || exit 1\nsleep 2.5\ncat %s\n' $W/new > $W/bin/g4
printf '#!/bin/bash\nshift\n[ "$2" != --watched ] || set -- "$1" "$3"\necho "$*" > "$PKEXEC_LOG"\nexit 126\n' > $W/bin/pkexec
chmod +x $W/bin/*
: > $W/Packages
Xvfb -displayfd 5 -screen 0 1100x800x24 -nolisten tcp -noreset 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) GDK_BACKEND=x11 NO_AT_BRIDGE=1 LC_ALL=C.UTF-8 GTK_USE_PORTAL=0 PATH=$W/bin:$PATH
export G4_STORE_OFFLINE=1 G4_STORE_DATA=$W/data G4_STORE_PKGDB=$W/db G4_STORE_INDEX=$W/Packages G4_STORE_REPOS=$W/none
[ $# -gt 0 ] || { mapfile -t cases < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' "$S/scripts/tests/store-list-renewed.c"); set -- "${cases[@]}"; }
n=0 bad=0
for c; do
	rm -rf "$W/home"; mkdir -p $W/home/.cache/g4linux; cp $W/old $W/home/.cache/g4linux/catalogue; touch -d '8 hours ago' $W/home/.cache/g4linux/catalogue
	HOME=$W/home XDG_CACHE_HOME=$W/home/.cache PKEXEC_LOG=$W/home/log timeout ${LIMIT:-60} unshare -Urnpf --kill-child --mount-proc \
		dbus-run-session -- $W/test "$c" > $W/out 2>&1; r=$?
	n=$((n + 1))
	if [ $r = 0 ] && ! grep -qE 'CRITICAL|runtime error|ERROR: Addr' $W/out; then echo "ok   $c"; else
		bad=$((bad + 1)); echo "FAIL $c"; [ $r -le 1 ] || echo "     ended with $r"; grep -aE '^     |CRITICAL|runtime error|ERROR: Addr|    #[0-6] ' $W/out | head -${LINES_SHOWN:-8}; fi
done
echo "App Store, a newer list meanwhile: $((n - bad)) passed, $bad failed"
[ $bad = 0 ]
