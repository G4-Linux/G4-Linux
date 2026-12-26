#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Contacts: whatever is done at once after a search's last letter is done to who was searched for, and nothing that's typed is lost or goes to somebody
# else (contacts-search-at-once.c). Homes, a screen and people of its own, no server. In the VM:
#   scripts/tests/contacts-search-at-once.sh [CASE...]       APPS=FOLDER: another source tree's apps, with contacts, dav and keychain in it
#   SANITIZE=1: with the address and undefined behaviour sanitizers
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) W=$(mktemp -d /var/tmp/contacts-search.XXXXXX) || exit 1
X=
trap '[ -z "$X" ] || kill $X 2>/dev/null; wait 2>/dev/null; rm -rf "${W:?}"' EXIT
mkdir $W/a $W/bin; cp -r "${APPS:-$S/apps}"/{contacts,dav,keychain} $W/a/ && rm -f $W/a/contacts/*.o $W/a/contacts/g4-contacts
F=; [ -z "${SANITIZE:-}" ] || F="-fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0
make -s -C $W/a/contacts -j2 CFLAGS="-O1 -g $F" LDFLAGS="$F" g4-contacts > $W/make 2>&1 || { tail -20 $W/make; exit 1; }
P="gtk+-3.0 libsoup-3.0 libxml-2.0 x11"; ! pkg-config --exists libsecret-1 || P="$P libsecret-1"
cc -std=gnu11 -O1 -g -Wall -Wextra $F -DHAVE_KEYCHAIN -I$W/a/contacts -I$W/a/keychain $(pkg-config --cflags $P) -o $W/test $S/scripts/tests/contacts-search-at-once.c \
	$(ls $W/a/contacts/*.o | grep -v '/\(main\|window\)\.o$') $(pkg-config --libs $P) -Wl,--wrap=card_print -lm || exit 1
printf '#!/bin/sh\necho "$*" > "$MAPS"\n' > $W/bin/g4-maps; chmod +x $W/bin/g4-maps
printf '#!/bin/sh\necho "$*" > "$MAILED"\n' > $W/bin/mail-for-the-test; chmod +x $W/bin/mail-for-the-test
Xvfb -displayfd 3 -screen 0 1100x700x24 -nolisten tcp -noreset 3> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 900); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) PATH=$W/bin:$PATH LC_ALL=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11 GTK_USE_PORTAL=0 DBUS_SESSION_BUS_ADDRESS=disabled:
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME WAYLAND_DISPLAY LANGUAGE
dot=iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==
pass=0 fail=0 n=0
[ $# -gt 0 ] || { mapfile -t all < <(sed -n 's/^\tCASE("\(.*\)").*/\1/p' $S/scripts/tests/contacts-search-at-once.c); set -- "${all[@]}"; }
for c in "$@"; do
	n=$((n + 1)); H=$W/home$n B=$W/home$n/.local/share/g4linux/contacts/home; mkdir -p $B $H/run $H/files; chmod 700 $H/run
	echo Home > $B/displayname; echo $dot | base64 -d > $H/files/red.png
	mkdir -p $H/.config $H/.local/share/applications; printf '[Default Applications]\nx-scheme-handler/mailto=for-the-test.desktop\n' > $H/.config/mimeapps.list
	printf '[Desktop Entry]\nType=Application\nName=Mail\nExec=mail-for-the-test %%u\nMimeType=x-scheme-handler/mailto;\n' > $H/.local/share/applications/for-the-test.desktop
	for i in $(seq -w 1 60); do
		photo=; case $i in 33|50) photo="PHOTO;ENCODING=b;TYPE=PNG:$dot\r\n" ;; esac
		printf "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:p0$i\r\nN:Person0$i;Robin;;;\r\nFN:Robin Person0$i\r\nEMAIL;TYPE=HOME:p0$i@example.org\r\nADR;TYPE=HOME:;;$((10#$i)) Quay Street;Napier;;;\r\n${photo}END:VCARD\r\n" > $B/p0$i.vcf
	done
	MAPS=$H/files/maps MAILED=$H/files/mail HOME=$H XDG_RUNTIME_DIR=$H/run timeout ${LIMIT:-60} $W/test $B $H/files "$c" > $W/out 2> $W/err; r=$?
	odd=$(grep -aE "runtime error|AddressSanitizer|CRITICAL" $W/err | head -2 | cut -c1-200)
	[ $r -le 1 ] || odd="ended with $r ${odd:+($odd)}"
	if [ $r = 0 ] && [ -z "$odd" ]; then pass=$((pass + 1)); echo "ok   $c"; else fail=$((fail + 1)); echo "FAIL $c"; cat $W/out; [ -z "$odd" ] || echo "     $odd"; fi
	rm -rf "${H:?}"
done
echo "Contacts, at once after a search: $pass passed, $fail failed"
[ $fail = 0 ]
