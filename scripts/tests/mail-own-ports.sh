#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mail and a mail server on ports of one's own, set up with "TLS (SSL)" chosen: whether the port begins with TLS or wants
# STARTTLS is found out; a server without either is refused, and no password goes out in the clear. In the forge VM, with
# make-believe servers on 127.0.0.1 (mail-own-ports.py) and a test authority's certificate, trusted only here.
#   bin/forge run scripts/tests/mail-own-ports.sh [SOURCE]      SOURCE: another copy of apps/mail to try
set -u
here=$(cd "$(dirname "$0")/../.." && pwd); D=$(mktemp -d /var/tmp/mail-own-ports.XXXXXX); n=0 bad=0
ok() { n=$((n + 1)); if [ "$1" = 0 ]; then echo "PASS $2"; else echo "FAIL $2"; bad=$((bad + 1)); fi; }
end() { [ -z "${srv:-}" ] || kill "$srv" 2> /dev/null; rm -rf --one-file-system "$D"; }
trap end EXIT
mkdir -p "$D"/{build,home,run}; chmod 700 "$D/run"; cp -a "${1:-$here/apps/mail}/." "$D/build/"; cp "$here"/apps/mail/test.c "$D/build/"
make -s -C "$D/build" -j4 CFLAGS="-O1 -g -fsanitize=address,undefined -Wall -Wextra" LDFLAGS="-fsanitize=address,undefined" mail-test > "$D/build.log" 2>&1 || { grep -E "error" "$D/build.log" | head; echo "FAIL mail-test doesn't build"; exit 1; }
ok "$(grep -cE '(account|prefs).c.*warning' "$D/build.log")" "account.c and prefs.c build without a warning"
cd "$D" || exit 1
ec="-pkeyopt ec_paramgen_curve:P-256 -nodes"
# shellcheck disable=SC2086
{ openssl req -x509 -newkey ec $ec -keyout ca.key -out ca.pem -days 3 -subj "/CN=Mail's own ports" -addext "keyUsage=critical,keyCertSign"
openssl req -newkey ec $ec -keyout s.key -out s.csr -subj "/CN=localhost"
openssl x509 -req -in s.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out s.pem -days 3 -extfile <(printf 'subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth\nbasicConstraints=CA:FALSE\n')
openssl req -x509 -newkey ec $ec -keyout b.key -out b.pem -days 3 -subj "/CN=localhost" -addext "subjectAltName=DNS:localhost"; } 2> /dev/null
mkfifo in; python3 "$here/scripts/tests/mail-own-ports.py" s.pem s.key b.pem b.key < in > ports & srv=$!; exec 9> in
for i in $(seq 50); do [ "$(wc -l < ports)" = 8 ] && break; sleep .1; done
export HOME=$D/home XDG_CONFIG_HOME=$D/home/.config XDG_DATA_HOME=$D/home/.local/share XDG_RUNTIME_DIR=$D/run SSL_CERT_FILE=$D/ca.pem ASAN_OPTIONS=detect_leaks=0
try() { G4_MAIL_TEST_PASSWORD=$2 timeout 40 build/mail-test own-ports localhost "$(awk -v w="imap-$1" '$1 == w { print $2 }' ports)" "$(awk -v w="smtp-$1" '$1 == w { print $2 }' ports)" > out.txt 2> err.txt; cat err.txt >> errs; for w in imap smtp; do grep "^$w " out.txt; done; }
says() { [ "$(try "$1" "$2" | cut -d' ' -f2-4 | paste -sd'|')" = "$3" ]; r=$?; [ $r = 0 ] || sed 's/^/     /' out.txt; return $r; }
says tls test "ok tls -1|ok tls -1"; ok $? "a port with TLS from the start: signed in, by TLS"
says starttls test "ok starttls -1|ok starttls -1"; ok $? "a port that wants STARTTLS: signed in, by STARTTLS"
try starttls wrong > /dev/null; ok "$([ "$(grep -c '^[a-z]* no starttls' out.txt)" = 2 ] && [ "$(grep -ciE 'password|refused' out.txt)" = 2 ]; echo $?)" "...with a wrong password: it's the password that's told, for both"
try plain test > /dev/null; ok "$([ "$(grep -c '^[a-z]* no tls' out.txt)" = 2 ] && ! grep -qi ' ok ' out.txt; echo $?)" "a port without any secure connection: refused, both"
sed 's/^/     /' out.txt | cut -c1-150
try badcert test > /dev/null; ok "$([ "$(grep -c '^[a-z]* no starttls' out.txt)" = 2 ] && [ "$(grep -c 'identity' out.txt)" = 2 ]; echo $?)" "STARTTLS with a certificate nobody signed: the certificate is told, both"
exec 9>&-; for i in $(seq 30); do grep -q "^in the clear" ports && break; sleep .1; done
ok "$(sed -n 's/^in the clear: //p' ports)" "no password went out in the clear"
ok "$(grep -cE 'ERROR: AddressSanitizer|runtime error' errs)" "no memory error"
echo "== $((n - bad)) passed, $bad failed"; [ "$bad" = 0 ]
