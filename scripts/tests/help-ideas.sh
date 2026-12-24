#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Help's Ideas, end to end: g4-idea against the website's own code (scripts/tests/help-server.mjs), with
# nothing leaving this computer. Needs node and python3.      scripts/tests/help-ideas.sh
set -u
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/help-ideas.XXXXXX") || exit 1; P=$((20000 + RANDOM % 20000)); f=0
ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
export G4_HELP_MAINTAINER_TOKEN=only-for-this-test
node scripts/tests/help-server.mjs $P "$T/files" > "$T/server.log" 2>&1 & S=$!
python3 - $((P + 1)) > /dev/null 2>&1 <<'PY' & W=$!
import http.server, sys
class H(http.server.BaseHTTPRequestHandler):      # an address that sends everybody on to another one
    def do_GET(self): self.send_response(308); self.send_header("Location", "http://127.0.0.1:%d/stolen" % int(sys.argv[1])); self.end_headers()
    do_POST = do_GET
http.server.HTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
PY
trap 'kill $S $W 2> /dev/null; wait $S $W 2> /dev/null; rm -rf "$T"' EXIT
B=http://127.0.0.1:$P/api/help; for _ in $(seq 50); do curl -s -o /dev/null "$B/ideas" && break; sleep .2; done
curl -s -o /dev/null "$B/ideas" || { echo "the website's side didn't start:"; head -5 "$T/server.log"; exit 1; }
idea() { G4_HELP_BASE=${BASE:-$B} G4_HELP_MODEL=PowerBook6,2 python3 help/g4-idea "$@"; }

n=$(idea list | wc -l); ok "the list comes, a line for each idea" '[ $n -ge 1 ] && [ $n = "$(grep -c "{ id:" site/lib/ideas.js)" ]'
ok "each line has its five parts, and a state the app knows" '! idea list | awk -F"\t" "NF != 5 || (\$2 != \"looking\" && \$2 != \"building\" && \$2 != \"done\")" | grep -q .'
ok "no title or detail is cut short" '[ "$(node -e "import(\"./site/lib/ideas.js\").then(m => console.log(m.IDEAS.filter(i => i.title.length > 90 || i.detail.length > 160).length + new Set(m.IDEAS.map(i => i.id)).size - m.IDEAS.length))")" = 0 ]'
id=$(printf 'A bigger clock\nin the \033[31mmenu bar, please \342\200\256.\n' | idea send); ok "an idea is taken, and has a number" '[[ $id =~ ^I-[0-9-]{10}-[0-9a-f]{8}$ ]]'
F=$(find "$T/files" -name "$id.json"); ok "it's kept, with its words and the Mac's model" 'python3 -c "import json,sys;d=json.load(open(sys.argv[1]));sys.exit(not(d[\"text\"].startswith(\"A bigger clock\nin the \") and d[\"model\"]==\"PowerBook6,2\"))" "$F"'
ok "without anything a terminal obeys" '! LC_ALL=C grep -q "u001b\|u202e" "$F" && ! python3 -c "import json,sys;sys.exit(any(ord(c)<32 and c!=chr(10) or c==chr(0x202e) for c in json.load(open(sys.argv[1]))[\"text\"]))" "$F" | grep .'
ok "and nothing about who sent it" '[ "$(python3 -c "import json,sys;print(*sorted(json.load(open(sys.argv[1]))))" "$F")" = "edition id model name received text version" ]'
ok "it isn't on the list" '! idea list | grep -q "bigger clock"'
ok "nothing isn't an idea" '! echo " " | idea send 2> "$T/e" && grep -q "nothing in it" "$T/e"'
ok "a book isn't either" '! head -c 5000 /dev/zero | tr "\0" a | idea send 2> "$T/e" && grep -q "too long" "$T/e"'
ok "nor for somebody who asks the website directly" '[ "$(head -c 5000 /dev/zero | tr "\0" a | sed "s/.*/{\"text\":\"&\"}/" | curl -s -o /dev/null -w "%{http_code}" --data-binary @- "$B/ideas")" = 413 ]'
one=$(idea list | head -1 | cut -f1); a=$(idea like "$one"); b=$(idea like "$one"); ok "likes are counted" '[ "$a" = 1 ] && [ "$b" = 2 ] && [ "$(idea list | head -1 | cut -f3)" = 2 ]'
ok "but not for an idea that isn't there" '! idea like nonsense 2> "$T/e" && grep -q "on the list any more" "$T/e"'
ok "nor for a word every object has" '! idea like constructor 2> /dev/null'
ok "the ideas sent in are the team's to read" '[ "$(curl -s -o /dev/null -w "%{http_code}" "$B/ideas?op=sent")" = 403 ] && [ "$(curl -s -o /dev/null -w "%{http_code}" "$B/ideas?op=idea&path=ideas/x")" = 403 ]'
ok "and the team can" 'curl -s -H "Authorization: Bearer $G4_HELP_MAINTAINER_TOKEN" "$B/ideas?op=sent" | grep -q "$id"'
mkdir -m 700 "$T/team"; printf %s "$G4_HELP_MAINTAINER_TOKEN" > "$T/team/maintainer-token"
[ -s "$T/team/help-key.pem" ] || openssl genpkey -algorithm ed25519 -out "$T/team/help-key.pem" 2> /dev/null || node -e 'console.log(require("crypto").generateKeyPairSync("ed25519").privateKey.export({type:"pkcs8",format:"pem"}).trim())' > "$T/team/help-key.pem"
ok "g4-remote ideas shows its words" 'G4_HELP_DIR=$T/team G4_HELP_BASE=$B node scripts/g4-remote.mjs ideas | grep -A1 "$id" | grep -q "    A bigger clock"'
ok "nobody but the team can delete one" '[ "$(curl -s -o /dev/null -w "%{http_code}" -d "{\"path\":\"ideas/${id:2:10}/$id.json\"}" "$B/ideas?op=delete")" = 403 ] && [ -e "$F" ]'
ok "and nothing else goes that way" '[ "$(curl -s -o /dev/null -w "%{http_code}" -H "Authorization: Bearer $G4_HELP_MAINTAINER_TOKEN" -d "{\"path\":\"reports/x.json\"}" "$B/ideas?op=delete")" = 400 ]'
ok "the team deletes it, and it's gone" 'G4_HELP_DIR=$T/team G4_HELP_BASE=$B node scripts/g4-remote.mjs ideas delete "$id" | grep -q "is deleted" && [ ! -e "$F" ]'
c=; for _ in 1 2 3 4 5 6; do c="$c $(curl -s -o /dev/null -w "%{http_code}" -H "x-real-ip: 192.0.2.7" -d '{"text":"the same again"}' "$B/ideas")"; done
ok "one sender can send five in an hour, not six" '[ "$c" = " 200 200 200 200 200 429" ]'
ok "an address that sends it elsewhere is said to be wrong, and isn't followed" '! echo "An idea for you" | BASE=http://127.0.0.1:$((P + 1)) idea send 2> "$T/e" && grep -q "probably wrong" "$T/e"'
ok "no website: it says so" '! BASE=http://127.0.0.1:1 idea list 2> "$T/e" && grep -q "reached" "$T/e"'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")"; [ $f = 0 ]
