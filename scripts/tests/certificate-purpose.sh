#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Which servers G4 Linux's programs trust when they connect with GIO (glib-networking: the Browser, Calendar, Contacts, Music and
# others): a certificate that was given for something else than being a server must be refused, and no good server may be locked out.
# A test authority is added the way an owner adds one; then a server for each kind of certificate, over TLS 1.3 and 1.2 and after
# STARTTLS; then sessions that are resumed. The G4's own build runs, under emulation. In the forge VM, a few minutes:
#   scripts/tests/certificate-purpose.sh                  glib-networking as it is in the build root
#   scripts/tests/certificate-purpose.sh FOLDER           another build of it: the folder with libgiognutls.so (and other libraries to try with it)
#   scripts/tests/certificate-purpose.sh FOLDER HOST...   and these servers of the real world, port 443, HOST:PORT or HOST:PORT:imap|smtp
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
# all of it in memory and in a view of its own, so that nothing is left when it ends
if [ "${1:-}" != --in ]; then T=$(mktemp -d "$WORK/certificate-purpose.XXXXXX"); sudo -n nice -n 19 unshare --mount --pid --fork --kill-child --propagation private bash "$0" --in "$T" "$WORK" "$@"; r=$?; rmdir "$T"; exit $r; fi
T=$2 WORK=$3 BR=$3/buildroot-ppc XR=$3/crossroot-amd64 M=${4:-}; shift 3; [ $# = 0 ] || shift
mount -t tmpfs tmpfs "$T" && mount -t proc proc /proc && mkdir "$T"/{up,wk,x,up2,wk2,x2,c,m} || exit 2; fail=0; bad() { echo "FAILED: $*"; fail=1; }
[ -z "$M" ] || { [ -f "$M/libgiognutls.so" ] && cp "$M"/*.so* "$T/m/"; } || exit 2
cp "$ROOT/scripts/tests/tls/connect.c" "$T/"; cp -r "$ROOT/apps/mail" "$T/mail" && make -s -C "$T/mail" clean
cat > "$T/build.sh" <<'B'
cd /mnt/t; export PKG_CONFIG_LIBDIR=/mnt/br/usr/lib/pkgconfig:/mnt/br/usr/share/pkgconfig PKG_CONFIG_SYSROOT_DIR=/mnt/br; cc="$TARGET-gcc --sysroot=/mnt/br -mcpu=7450 -mabi=altivec -D_TIME_BITS=64 -D_FILE_OFFSET_BITS=64"
$cc -O2 -Wall -o connect connect.c $(pkg-config --cflags --libs gio-2.0) && make -s -C mail WEBKIT=0 CC="$cc" mail-test
B
unshare -m bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up2,workdir=$T/wk2" "$T/x2" && mkdir -p "$T/x2/mnt/t" "$T/x2/mnt/br" && mount --bind "$T" "$T/x2/mnt/t" && mount -o bind,ro "$3" "$T/x2/mnt/br" &&
	mount --rbind /dev "$T/x2/dev" && mount -t proc proc "$T/x2/proc" && exec chroot "$T/x2" /usr/bin/env -i HOME=/root PATH=/usr/bin:/bin TARGET="$4" bash /mnt/t/build.sh' bash "$T" "$XR" "$BR" "$TARGET" > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; echo "it doesn't build"; exit 2; }
cd "$T/c" || exit 2
# authorities: the owner's (root), and two between it and the servers' certificates, as real ones have: "web" is for servers only, "mail" for clients only
key() { openssl genpkey -algorithm EC -pkeyopt "ec_paramgen_curve:$2" -out "$1.key"; }
{ openssl req -x509 -newkey rsa:2048 -nodes -keyout root.key -out root.pem -days 3650 -subj "/O=G4 test/CN=The owner's own authority" -addext keyUsage=critical,keyCertSign,cRLSign
  openssl req -x509 -newkey rsa:2048 -nodes -keyout stranger.key -out stranger.pem -days 3650 -subj "/CN=server.example.com" -addext subjectAltName=DNS:server.example.com
between() { key $1-ca P-384; printf 'basicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=critical,digitalSignature,keyCertSign,cRLSign\nextendedKeyUsage=%s\n' $2 > e
  openssl req -new -key $1-ca.key -subj "/O=G4 test/CN=$1" | openssl x509 -req -CA root.pem -CAkey root.key -CAcreateserial -days 2000 -sha256 -extfile e -out $1-ca.pem; }
between web serverAuth; between mail clientAuth; between old serverAuth,clientAuth
# leaf NAME AUTHORITY PURPOSE [NAME-IN-IT [DAYS]]
leaf() { key $1 P-256; { echo basicConstraints=CA:FALSE; echo keyUsage=critical,digitalSignature; echo "subjectAltName=DNS:${4:-server.example.com}"; [ "$3" = none ] || echo "extendedKeyUsage=$3"; } > e
  local a=$2-ca k; [ $2 = root ] && a=root; k=(-days "${5:-90}"); [ "${5:-}" != past ] || k=(-not_before 20250101000000Z -not_after 20250401000000Z)
  openssl req -new -key $1.key -subj "/CN=${4:-server.example.com}" | openssl x509 -req -CA $a.pem -CAkey $a.key -CAcreateserial "${k[@]}" -sha256 -extfile e -out l && cat l $([ $2 = root ] || echo $a.pem) > $1.pem; }
leaf server root serverAuth; leaf both root serverAuth,clientAuth; leaf nothing root none; leaf any root anyExtendedKeyUsage; leaf strict root critical,serverAuth
leaf web web serverAuth; leaf web-both old serverAuth,clientAuth; leaf web-nothing web none
leaf client root clientAuth; leaf client-strict root critical,clientAuth; leaf code root codeSigning; leaf post root emailProtection; leaf mail mail none; leaf mail-server mail serverAuth
leaf elsewhere root serverAuth other.example.com; leaf past root serverAuth server.example.com past; } > keys.log 2>&1 || { tail -5 keys.log; exit 2; }
good="server both nothing any strict web web-both web-nothing"; wrong="client client-strict code post mail mail-server"
{ for n in $good $wrong elsewhere past stranger; do echo "$n $n tls"; echo "$n-1.2 $n tls1.2"; done; for n in server web client; do for k in imap smtp; do echo "$n-$k $n $k"; done; done
  for n in server nothing web client mail elsewhere stranger; do for k in imaps imap smtps smtp; do echo "Mail-$n-$k $n $k"; done; done; echo "big web big"; echo; } > list
mkfifo hold; (cat list; exec cat hold) | python3 "$ROOT/scripts/tests/tls/servers.py" "$T/c" 2> servers.log & exec 7> hold
for _ in $(seq 100); do [ -e ports ] && break; sleep .2; done; [ -e ports ] || { cat servers.log; exit 2; }
port() { awk -v n="$1" '$1 == n { print $2 }' ports; }
# what the G4 does: one line for each server, "NAME answer"
{ echo 'cd /mnt/t; export HOME=/mnt/t'; [ -z "$M" ] || echo 'export GIO_MODULE_DIR=/mnt/t/m LD_LIBRARY_PATH=/mnt/t/m'
echo './connect 127.0.0.1 '"$(port server)"' server.example.com | sed "s/^/before-it-was-added /"'
echo 'mkdir -p /usr/local/share/ca-certificates && cp c/root.pem /usr/local/share/ca-certificates/owner.crt && update-ca-certificates > /dev/null 2>&1'
echo 'grep -q server.example.com /etc/hosts || echo "127.0.0.1 server.example.com" >> /etc/hosts; export G4_MAIL_TEST_PASSWORD=never-right'
mail() { case $1 in *s) echo "$1 server.example.com $2 tls" ;; *) echo "$1 server.example.com $2 starttls" ;; esac; }
while read -r n p; do case $n in big) ;; Mail-*-imap*) echo "mail/mail-test imap $(mail "${n##*-}" "$p" | cut -d' ' -f2-) somebody 2>&1 | tr '\n' ' ' | sed 's/^/$n /; s/\$/\n/'" ;; Mail-*) echo "mail/mail-test smtp $(mail "${n##*-}" "$p" | cut -d' ' -f2-) somebody a@example.com b@example.com 2>&1 | tr '\n' ' ' | sed 's/^/$n /; s/\$/\n/'" ;; *-imap) echo "./connect 127.0.0.1 $p server.example.com imap | sed 's/^/$n /'" ;; *-smtp) echo "./connect 127.0.0.1 $p server.example.com smtp | sed 's/^/$n /'" ;; *) echo "./connect 127.0.0.1 $p server.example.com | sed 's/^/$n /'" ;; esac; done < ports
echo "./connect -n 6 127.0.0.1 $(port web) server.example.com | sed 's/^/again /'; ./connect -n 6 127.0.0.1 $(port web-1.2) server.example.com | sed 's/^/again-1.2 /'"
echo "./connect -g 127.0.0.1 $(port big) server.example.com | sed 's/^/download /'"
for h in "$@"; do IFS=: read -r a p s <<< "$h"; echo "./connect $a ${p:-443} $a ${s:-} | sed 's/^/real:$h /'"; done; } > "$T/in.sh"
bash -c 'T=$1; mount -t overlay overlay -o "lowerdir=$2,upperdir=$T/up,workdir=$T/wk" "$T/x" && mkdir -p "$T/x/mnt/t" && mount --bind "$T" "$T/x/mnt/t" && mount --rbind /dev "$T/x/dev" && mount -t proc proc "$T/x/proc" &&
	{ rm -f "$T/x/etc/resolv.conf"; cp -L /etc/resolv.conf "$T/x/etc/resolv.conf" 2>/dev/null || : > "$T/x/etc/resolv.conf"; } && exec chroot "$T/x" /usr/bin/env -i PATH=/usr/bin:/usr/sbin:/bin:/sbin LC_ALL=C.UTF-8 QEMU_CPU=7447a GIO_USE_VFS=local MALLOC_CHECK_=3 MALLOC_PERTURB_=165 bash /mnt/t/in.sh' bash "$T" "$BR" < /dev/null > "$T/said" 2> "$T/err" || { tail "$T/err"; bad "the test itself didn't run"; }
want() { local a; a=$(grep "^$1 " "$T/said" | cut -d' ' -f2-); case $a in "$2"*) printf '  %-16s %s\n' "$1" "$a" ;; *) bad "$1: \"$a\" instead of \"$2\"" ;; esac; }
echo "good servers:"; for n in $good; do want $n accepted; want $n-1.2 accepted; done; for n in server web; do want $n-imap accepted; want $n-smtp accepted; done
want again accepted; want again-1.2 accepted; grep -q '^again .* 5 of 5 resumed' "$T/said" || bad "TLS 1.3's sessions aren't resumed"  # (GIO doesn't resume TLS 1.2's by itself)
want download "104857600 bytes, SHA-256 $(python3 -c 'import hashlib; print(hashlib.sha256(hashlib.shake_128(b"a large download").digest(1 << 20) * 100).hexdigest())')"
echo "servers with a certificate for something else:"; for n in $wrong; do want $n "refused: not good for this"; want $n-1.2 "refused: not good for this"; done; want client-imap "refused: not good for this"; want client-smtp "refused: not good for this"
echo "and as ever:"; want before-it-was-added "refused: unknown authority"; for v in "" -1.2; do want elsewhere$v "refused: other name"; want past$v "refused: expired"; want stranger$v "refused: unknown authority"; done
echo "Mail, which has a client of its own:"; for k in imaps imap smtps smtp; do for n in server nothing web client mail elsewhere stranger; do a=$(grep "^Mail-$n-$k " "$T/said" | cut -d' ' -f2-); case $n:$a in
	server:*"no further"*|nothing:*"no further"*|web:*"no further"*|server:*"refused to log in"*|nothing:*"refused to log in"*|web:*"refused to log in"*) echo "  $n-$k: trusted, as far as the password" ;; client:*verify*purpose*|mail:*verify*purpose*|elsewhere:*"verify"*"is for “other.example.com”"*|stranger:*"verify"*"signed by the server itself"*) echo "  $n-$k: refused" ;; *) bad "Mail, $n-$k: $a" ;; esac; done; done
[ $# = 0 ] || { echo "real servers:"; for h in "$@"; do want "real:$h" accepted; done; }
[ $fail = 0 ] && echo "== passed"; exit $fail
