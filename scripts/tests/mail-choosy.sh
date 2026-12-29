#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mail and servers that refuse a part of what it asks about the messages ("BAD Command syntax error"): their messages are
# there all the same, and they say the same as from a server that gives everything. In the forge VM; the servers are
# make-believe ones on 127.0.0.1 (mail-choosy-server.py), the certificate is a test authority's, trusted only here.
#   bin/forge run scripts/tests/mail-choosy.sh [SOURCE]      SOURCE: another copy of apps/mail to try
set -u
here=$(cd "$(dirname "$0")/../.." && pwd); D=$(mktemp -d /var/tmp/mail-choosy.XXXXXX); n=0 bad=0
ok() { n=$((n + 1)); if [ "$1" = 0 ]; then echo "PASS $2"; else echo "FAIL $2"; bad=$((bad + 1)); fi; }
end() { [ -z "${srv:-}" ] || kill "$srv" 2> /dev/null; rm -rf --one-file-system "$D"; }
trap end EXIT
same() { diff <(eval "$1") <(eval "$2") > diff.txt && return; head -${3:-4} diff.txt | cut -c1-230 | sed "s/^/     /" >&2; return 1; }
mkdir -p "$D"/{build,home,run}; chmod 700 "$D/run"; cp -a "${1:-$here/apps/mail}/." "$D/build/"; cp "$here"/apps/mail/test.c "$D/build/"
make -s -C "$D/build" -j4 CFLAGS="-O1 -g -fsanitize=address,undefined -Wall -Wextra" LDFLAGS="-fsanitize=address,undefined" mail-test > "$D/build.log" 2>&1 || { grep -E "error" "$D/build.log" | head -20; echo "FAIL Mail's tests build"; exit 1; }
ok "$(grep -cE 'imap.c.*warning' "$D/build.log")" "imap.c builds without a warning"
cd "$D" || exit 1
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -keyout ca.key -out ca.pem -days 3 -subj "/CN=Mail's choosy servers" -addext "keyUsage=critical,keyCertSign,cRLSign" 2> /dev/null
openssl req -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -keyout s.key -out s.csr -subj "/CN=localhost" 2> /dev/null
openssl x509 -req -in s.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out s.pem -days 3 -extfile <(printf 'subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth\nbasicConstraints=CA:FALSE\n') 2> /dev/null
mkfifo in; python3 "$here/scripts/tests/mail-choosy-server.py" s.pem s.key log < in > ports & srv=$!; exec 9> in
for i in $(seq 50); do [ "$(wc -l < ports)" = 8 ] && break; sleep .1; done
export HOME=$D/home XDG_CONFIG_HOME=$D/home/.config XDG_DATA_HOME=$D/home/.local/share XDG_RUNTIME_DIR=$D/run SSL_CERT_FILE=$D/ca.pem G4_MAIL_TEST_PASSWORD=test ASAN_OPTIONS=detect_leaks=0 LC_ALL=C.UTF-8 TZ=UTC
heads() { local p; p=$(awk -v w="$1" '$1 == w { print $2 }' ports); timeout 60 build/mail-test heads localhost "$p" ann@example.org ${2:-} > "$1.out" 2> "$1.err"; grep -c '^[0-9]' "$1.out"; }
asked() { grep -c "^$1 " log; }
plain() { grep '^[0-9]' "$1" | sort -n | sed 's/||.*//'; }          # what the list says, without the parts

attached() { grep '^[0-9]' "$1" | sort -n | sed 's/|.*||/ attached: /; s/|.*//'; }

c=$(heads all); ok "$([ "$c" = 90 ] && [ "$(asked all)" = 1 ]; echo $?)" "a server that gives everything: 90 messages, asked once ($c, $(asked all))"
c=$(heads no-structure); ok "$([ "$c" = 90 ]; echo $?)" "one that refuses BODYSTRUCTURE: 90 messages ($c), asked $(asked no-structure) times"
ok "$(same "plain all.out" "plain no-structure.out"; echo $?)" "...and they say the same"
ok "$(same "attached all.out" "attached no-structure.out"; echo $?)" "...and the same ones have something attached"
c=$(heads no-envelope); ok "$([ "$c" = 90 ]; echo $?)" "one that refuses ENVELOPE as well: 90 messages ($c), asked $(asked no-envelope) times"
ok "$(same "plain all.out" "plain no-envelope.out"; echo $?)" "...and they say the same"
ok "$(same "attached all.out" "attached no-envelope.out"; echo $?)" "...and the same ones have something attached"
c=$(heads short-lines 2,5,11,17,20,26,32,35,41,47,50,56,62,65,71,77,80,86,92,95,101,107,110,116,122,125,131,137,140,146,152,155,161)
ok "$([ "$c" = 33 ]; echo $?)" "one that refuses long lines: 33 of 33 messages ($c), asked $(asked short-lines) times"
c=$(heads one-broken); ok "$([ "$c" = 89 ] && ! grep -q '^140|' one-broken.out; echo $?)" "one that can't give one message: the 89 others ($c), asked $(asked one-broken) times"
ok "$([ "$(plain one-broken.out | uniq | wc -l)" = 89 ]; echo $?)" "...and each once"
c=$(heads newest-broken); ok "$([ "$c" = 90 ]; echo $?)" "one that can't take its newest message apart: 90 messages ($c), asked $(asked newest-broken) times"
c=$(heads nothing); ok "$([ "$c" = 0 ] && grep -q '^no: Command syntax error (refused)' nothing.out && [ "$(asked nothing)" -le 12 ]; echo $?)" "one that refuses everything: its own words, after $(asked nothing) questions"
c=$(heads hangs-up); ok "$([ "$c" = 90 ]; echo $?)" "one that hangs up after two refusals: 90 messages ($c), asked $(asked hangs-up) times"
ok "$(cat ./*.err | grep -cE 'ERROR: AddressSanitizer|runtime error')" "no memory error anywhere"
echo "== $((n - bad)) passed, $bad failed"; [ "$bad" = 0 ]
