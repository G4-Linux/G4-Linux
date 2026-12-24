#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# ChaCha20 is the first cipher that G4 Linux's programs offer, and nothing else in what they say first has changed:
# the same ciphers, the others in the same order, the same key exchanges, extensions and signatures, for GnuTLS (the
# Browser) and OpenSSL (curl, Python). Then a handshake with servers that follow the client's order. Inside the forge VM:
#   scripts/tests/cipher-order.sh [IMAGE_ROOT]      (default: $WORK/image-root, whose files stay as they are)
#   BROWSER=1  the Browser itself, GnuTLS's part of this, on a screen of its own (some minutes)      REAL="host host"  real servers too
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
IMG="${1:-$WORK/image-root}"; T=$(mktemp -d /var/tmp/cipher-order.XXXXXX); fail=0
chmod 755 "$T"; mkdir "$T/new" "$T/root" "$T/up" "$T/wk"; trap 'sudo rm -rf "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
# Today's settings are those in the image; the new ones are this tree's. (An image that has the new ones already: the plain ones.)
printf '[overrides]\ndefault-priority-string = NORMAL:%s\n' "$(sed -n 's/^default-priority-string.*\(-GROUP-ALL.*\)/\1/p' "$ROOT/branding/system/gnutls.config")" > "$T/old.gnutls"
cp "$ROOT/branding/system/gnutls.config" "$T/new.gnutls"
sed '/^ssl_conf = g4linux_ssl$/d; /^# G4 Linux: programs that/,/^CipherString = /d' "$IMG/etc/ssl/openssl.cnf" > "$T/old.openssl"; mkdir "$T/new/apps"; cp "$T/old.openssl" "$T/new/apps/openssl.cnf"
patch -s -p1 -d "$T/new" < "$(ls "$ROOT"/forge/portage/patches/dev-libs/openssl/*chacha*.patch)" || { echo "   FAILED: the patch doesn't fit OpenSSL's settings file"; exit 1; }
cp "$T/new/apps/openssl.cnf" "$T/new.openssl"
# The image with one of the two pairs of settings, in a view of its own.
in_image() {
	local w="$1"; shift
	sudo unshare -m --propagation private bash -c 'T=$1 I=$2 w=$3; shift 3; mount -t overlay overlay -o "lowerdir=$I,upperdir=$T/up,workdir=$T/wk" "$T/root" || exit 99
		mount -t proc proc "$T/root/proc"; mount --rbind /dev "$T/root/dev"; mkdir -p "$T/root/t"; mount --bind "$T" "$T/root/t"; cp /etc/resolv.conf "$T/root/etc/resolv.conf"
		cat "$T/$w.gnutls" > "$T/root/etc/gnutls/config"; cat "$T/$w.openssl" > "$T/root/etc/ssl/openssl.cnf"
		exec chroot "$T/root" /usr/bin/env -i HOME=/root QEMU_CPU=7447a PATH=/usr/bin:/bin:/usr/sbin:/sbin "$@"' bash "$T" "$IMG" "$w" "$@"
}
port=$((20000 + RANDOM % 9000))
# hello NAME WHICH COMMAND...: the ClientHello of COMMAND, where PORT stands for the listener's
hello() {
	local n="$1" w="$2" l i; shift 2; port=$((port + 1)); python3 "$ROOT/scripts/tests/tls-hello.py" $port "$T/$n.$w" & l=$!; sleep 1
	in_image "$w" "${@//PORT/$port}" >> "$T/said" 2>&1 < /dev/null; for i in 1 2 3 4 5 6 7 8 9 10; do [ -s "$T/$n.$w" ] && break; sleep 1; done; kill $l 2>/dev/null; wait $l 2>/dev/null
}
compare() {
	local n="$1"; shift; hello "$n" old "$@"; hello "$n" new "$@"; echo "$n:"
	if [ -s "$T/$n.old" ] && [ -s "$T/$n.new" ]; then python3 "$ROOT/scripts/tests/tls-hello.py" --same "$T/$n.old" "$T/$n.new" || fail=1; else echo "   FAILED: nothing was sent"; tail -3 "$T/said"; fail=1; fi
}
compare curl curl -sk -m 20 https://localhost:PORT/
compare curl-tls1.2 curl -sk -m 20 --tls-max 1.2 https://localhost:PORT/
compare python python3 -c 'import urllib.request, ssl; urllib.request.urlopen("https://localhost:PORT/", timeout=20, context=ssl.create_default_context())'
compare openssl openssl s_client -connect localhost:PORT
if [ -n "${BROWSER:-}" ]; then
	Xvfb :79 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & x=$!; sleep 2
	compare Browser timeout -k 5 "${BROWSER_WAIT:-100}" env DISPLAY=:79 NO_AT_BRIDGE=1 dbus-run-session g4-browser https://localhost:PORT/
	kill $x
fi
# Servers that follow the client's order: TLS 1.3 and 1.2.
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$T/k.pem" -out "$T/c.pem" -days 2 -subj /CN=localhost -addext subjectAltName=DNS:localhost 2>/dev/null; chmod 644 "$T/k.pem"
for v in tls1_3 tls1_2; do
	port=$((port + 1)); openssl s_server -accept $port -cert "$T/c.pem" -key "$T/k.pem" -$v -www > /dev/null 2>&1 & s=$!; sleep 1
	for w in old new; do ok "curl, $v, $w settings" "$(in_image $w curl -s -m 60 --cacert /t/c.pem https://localhost:$port/ 2>/dev/null | sed -n 's/^ *Cipher *: *//p' | sed 's/.*\(CHACHA20\|AES[_]*256\).*/\1/;s/_//' | head -1)" "$([ $w = new ] && echo CHACHA20 || echo AES256)"; done
	kill $s; wait $s 2>/dev/null
done
for h in ${REAL:-}; do printf '   %-28s' "$h"; for w in old new; do printf ' %-46s' "$(in_image $w curl -s -o /dev/null -m 60 -w '%{http_code} ' -v "https://$h/" 2>&1 | sed -n 's/.*SSL connection using \([^/]*\/ *[^ ]*\).*/\1/p; $p' | tr '\n' ' ')"; done; echo; done
[ -n "${BROWSER:-}" ] || echo "(GnuTLS not tried: BROWSER=1)"; [ $fail = 0 ] && echo "all right"; exit $fail
