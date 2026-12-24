#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# An authority can be limited to certain sites, and to certain organisations. What do programs that use GLib's encryption (the
# Browser) make of a certificate from one? Small authorities made for this, with the build root's libraries under emulation, and
# OpenSSL (Mail, Software Update) beside it. The verdicts are written down here, so that a change is noticed: since 3.8.14 GnuTLS
# holds to a limit to organisations, but can't compare their names, and refuses what it can't check. When a later version can,
# this test says so. In the forge VM, a few seconds:
#   scripts/tests/certificate-limits.sh [FOLDER]      (FOLDER: libraries to take instead of the build root's, to try them before)
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
T=$(mktemp -d "$WORK/certificate-limits.XXXXXX"); trap 'sudo rm -rf "${T:?}"' EXIT; mkdir "$T/x" "$T/t" "$T/t/lib"; chmod 755 "$T" "$T/t"; fail=0
[ $# = 0 ] || cp -L "$1"/*.so* "$T/t/lib/" || exit 2
cd "$T/t"; run() { "$@" >> "$T/log" 2>&1 || { cat "$T/log"; exit 2; }; }
run openssl req -x509 -newkey rsa:2048 -nodes -keyout root.key -out root.pem -days 3650 -subj "/C=NZ/O=Test/CN=Root" -addext keyUsage=critical,keyCertSign
SITE="permitted;DNS:example.com"; COMPANY="permitted;dirName:company"
# NAME | what the authority is limited to | the certificate's owner | what GLib is to say | what OpenSSL is to say
cat > cases <<C
no-limit|||/O=Company/CN=www.example.com|good|good
site-allowed|$SITE||/O=Company/CN=www.example.com|good|good
site-not-allowed|permitted;DNS:example.org||/O=Company/CN=www.example.com|refused|refused
company-right|$SITE,$COMPANY||/O=Company/CN=www.example.com|refused|good
company-wrong|$SITE,$COMPANY||/O=Another/CN=www.example.com|refused|refused
company-not-named|$SITE,$COMPANY||/|good|good
C
while IFS='|' read -r n limit _ owner _ _; do
	printf 'basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign\n%s\n[company]\nO=Company\n' "${limit:+nameConstraints=critical,$limit}" > a.ext
	run openssl req -newkey rsa:2048 -nodes -keyout a.key -out a.csr -subj "/O=Test/CN=Authority $n"; run openssl x509 -req -in a.csr -CA root.pem -CAkey root.key -CAcreateserial -days 3000 -extfile a.ext -out a.pem
	printf 'basicConstraints=CA:FALSE\nextendedKeyUsage=serverAuth\nsubjectAltName=DNS:www.example.com\n' > s.ext
	run openssl req -newkey rsa:2048 -nodes -keyout s.key -out s.csr -subj "$owner"; run openssl x509 -req -in s.csr -CA a.pem -CAkey a.key -CAcreateserial -days 300 -extfile s.ext -out s.pem
	cat s.pem a.pem > "$n.chain"; openssl verify -CAfile root.pem -untrusted a.pem -verify_hostname www.example.com s.pem > "$n.openssl" 2>&1 && echo "$n good" || echo "$n refused"
done < cases > openssl.said
cat > ask.py <<'P'
import sys, gi
from gi.repository import Gio
db = Gio.TlsFileDatabase.new("/mnt/root.pem"); site = Gio.NetworkAddress.new("www.example.com", 443)
for line in open("/mnt/cases"):
    n = line.split("|")[0]; c = Gio.TlsCertificate.new_from_file("/mnt/" + n + ".chain")
    f = db.verify_chain(c, Gio.TLS_DATABASE_PURPOSE_AUTHENTICATE_SERVER, site, None, Gio.TlsDatabaseVerifyFlags.NONE, None)
    print(n, "refused" if f else "good", int(f))
P
sudo unshare -m --propagation private bash -c 'mount --rbind "$2" "$1/x" && mount -o remount,bind,ro "$1/x" && mount --bind "$1/t" "$1/x/mnt" && exec chroot "$1/x" /usr/bin/env -i PATH=/usr/bin:/bin QEMU_CPU=7447a GIO_USE_VFS=local LD_LIBRARY_PATH=/mnt/lib nice -n 19 python3 /mnt/ask.py' bash "$T" "$BR" > glib.said 2> glib.err || { cat glib.err; echo "FAILED: GLib's encryption didn't answer"; exit 1; }
while IFS='|' read -r n _ _ _ glib openssl; do
	g=$(awk -v n="$n" '$1 == n { print $2 }' glib.said) o=$(awk -v n="$n" '$1 == n { print $2 }' openssl.said)
	printf '%-18s GLib: %-8s OpenSSL: %s\n' "$n" "$g" "$o"
	if [ "$n/$g" = company-right/good ]; then echo "CHANGED: GnuTLS accepts an authority that is limited to an organisation. If company-wrong is still refused, it compares their names now: write \"good\" here"; fail=1
	elif [ "$g" != "$glib" ]; then echo "FAILED: GLib should say: $glib"; fail=1; fi
	[ "$o" = "$openssl" ] || { echo "FAILED: OpenSSL should say: $openssl"; fail=1; }
done < cases
[ $fail = 0 ] && echo "== passed"; exit $fail
