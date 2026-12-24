#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What a help session must hold to, whatever the website does: everything on 127.0.0.1, with
# throwaway keys and stand-ins for the database and the files (help-server.mjs). The Macs are
# agents in private mounts; nothing outside a temporary folder is touched.
#   bin/forge run scripts/tests/help-sessions.sh
set -u
cd "$(dirname "$0")/../.."
T=$(mktemp -d /var/tmp/help-sessions.XXXX); fails=0; PIDS=()
free_port() { python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'; }
PORT=$(free_port); EVIL=$(free_port); B=http://127.0.0.1:$PORT/api/help
check() { if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
within() { local n=$1; shift; for ((i = 0; i < n * 4; i++)); do eval "$*" && return 0; sleep 0.25; done; return 1; }
finish() {   # only what this test started, by the numbers it kept
  for a in "$T"/*/agent.pid; do [ -f "$a" ] && kill -9 "$(cut -d' ' -f1 "$a")" 2>/dev/null; done
  for p in "${PIDS[@]}"; do kill "$p" 2>/dev/null; done; rm -rf "$T"
}
trap finish EXIT
mkdir -p "$T"/{keys,files}
openssl genpkey -algorithm ed25519 -out "$T/keys/help-key.pem" 2>/dev/null
openssl pkey -in "$T/keys/help-key.pem" -pubout -out "$T/help.pub"; echo test-token > "$T/keys/maintainer-token"
serve() { G4_HELP_MAINTAINER_TOKEN=test-token node scripts/tests/help-server.mjs "$PORT" "$T/files" > "$T/server.log" 2>&1 & server=$!; PIDS+=($server); within 40 'curl -s -o /dev/null $B'; }
serve
# mac NAME PORT COMMAND: a Mac of that name, and of a model of its own unless MODEL says which. AGENT: another g4-help-agent.
mac() {
  local name=$1 d=$T/$1 port=$2; shift 2
  G4_HELP_CONF=/nonexistent G4_HELP_MODEL="${MODEL:-TEST Mac $name}" G4_HELP_BASE=http://127.0.0.1:$port/api/help G4_HELP_KEY=$T/help.pub G4_HELP_DIR=$d G4_HELP_HALFWAY="$T/pkg*/x/-MERGING-*" \
    unshare -rm sh -c "mount -t tmpfs none /root; exec python3 ${AGENT:-help/g4-help-agent} \"\$@\"" sh "$@"
}
# Stop, as the same root as that Mac's agent (each mac() is a root of its own, who may not
# look into another's processes, as real root may).
stop_beside() {
  G4_HELP_BASE=$B G4_HELP_KEY=$T/help.pub G4_HELP_DIR=$T/$1 G4_HELP_HALFWAY="$T/pkg*/x/-MERGING-*" nsenter -U -m --preserve-credentials -t "$(cat "$T/$1/agent.pid")" \
    sh -c "cd '$PWD' && exec python3 help/g4-help-agent stop"
}
remote() { G4_HELP_DIR=$T/keys G4_HELP_BASE=$B timeout 60 node scripts/g4-remote.mjs "$@"; }
status() { sed -n 's/^status=//p' "$T/$1/state"; }

echo "== Signed for one Mac"
code=$(mac a "$PORT" start | tail -1); id=${code:0:12}
check "a session's code has a check of the Mac's own ($code)" '[[ "$code" =~ ^G4(-[2-9A-Z]{4}){4}$ ]] && grep -qx "id=$code" $T/a/state'
left() { echo $(( $(sed -n 's/^expires=//p' "$T/$1/state") - $(date +%s) )); }
check "without a choice it lasts four hours" '[ "$(left a)" -gt 14300 ] && [ "$(left a)" -le 14400 ]'
mac hours "$PORT" start 48 > /dev/null; check "48 hours chosen: 48 hours" '[ "$(left hours)" -gt 172700 ] && [ "$(left hours)" -le 172800 ]'; mac hours "$PORT" stop
for h in 0 49 -1 8h "8 9" 1e1; do mac bad "$PORT" start "$h" > /dev/null 2>&1; check "\"$h\" hours: no session" '[ ! -e "$T/bad/session" ]'; done
check "the team sees the same one" 'remote sessions | grep -q "^$code "'
remote use "$code"; out=$(remote run "echo ran >> $T/marker; echo hello")
check "a command runs" '[ "$out" = hello ] && [ "$(wc -l < $T/marker)" = 1 ]'
check "a code whose check isn't this Mac's is refused" '! remote run "$id-2222-2222" "echo no >> $T/marker" 2>$T/err && grep -q "another Mac" $T/err && [ "$(wc -l < $T/marker)" = 1 ]'
# The website keeps what the team signed, and gives it to another Mac under the same name.
secret=$(python3 -c "import json; print(json.load(open('$T/a/session'))['secret'])")
curl -s -H "Authorization: Bearer $secret" "$B/poll?id=$id&after=0" > "$T/kept.json"
python3 - "$EVIL" "$id" "$T/kept.json" <<'PY' > "$T/evil.log" 2>&1 & PIDS+=($!)
import http.server, json, sys, time
port, sid, kept = int(sys.argv[1]), sys.argv[2], json.load(open(sys.argv[3]))["messages"]
class H(http.server.BaseHTTPRequestHandler):
    def out(self, d):
        b = json.dumps(d).encode(); self.send_response(200); self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_POST(self):
        d = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        self.out({"id": sid, "secret": "s", "expires": (time.time() + 3600) * 1000, "nonce": d.get("nonce", "")})
    def do_GET(self):
        self.out({"status": "working", "now": 1, "teamSeen": 1, "messages": kept if self.path.endswith("after=0") else []})
    def do_DELETE(self):
        self.out({})
    def log_message(self, *a): pass
s = http.server.ThreadingHTTPServer.__new__(http.server.ThreadingHTTPServer)
import socketserver
socketserver.TCPServer.__init__(s, ("127.0.0.1", port), H); s.serve_forever()
PY
within 20 'curl -s -o /dev/null http://127.0.0.1:$EVIL/'
mac c "$EVIL" start > /dev/null; within 10 'grep -q ^refused $T/c/log'
check "kept messages do nothing on another Mac given the same session" '[ "$(wc -l < $T/marker)" = 1 ] && grep -q "^refused" $T/c/log'
mac c "$EVIL" stop

echo "== Sessions already open (a Help from before this)"
if [ -n "${OLD_AGENT:-}" ]; then
  old=$(AGENT=$OLD_AGENT mac o "$PORT" start | tail -1)
  check "an old Help's session still works" '[[ "$old" =~ ^G4(-[2-9A-Z]{4}){2}$ ]] && [ "$(remote run $old "echo still")" = still ]'
  kill -TERM "$(cat $T/o/agent.pid)"; within 10 '[ "$(status o)" = paused ]'
  mac o "$PORT" resume
  check "...and goes on with the new Help after a restart" '[ "$(remote run $old "echo after")" = after ]'
  mac o "$PORT" stop
  check "...and Stop ends it" '[ "$(status o)" = ended ]'
else echo "(not tested: OLD_AGENT=FILE, a g4-help-agent from before)"; fi

echo "== What the owner sees"
remote run "$(printf '# a check\ntrue %s\ntouch %s/late; true \033[2J\342\200\256' "$(printf 'x%.0s' $(seq 3000))" "$T")" > /dev/null
check "a long command is in the owner's list to its end, line by line" '[ -e $T/late ] && grep "^ran" $T/a/log | grep -q "^ran	# a check ↵ true xxx*xx ↵ touch $T/late; true"'
check "...with nothing in it that could hide some of it" '! LC_ALL=C grep -q "$(printf "\033")" $T/a/log && ! grep -q "$(printf "\342\200\256")" $T/a/log && [ "$(grep -c "touch $T/late" $T/a/log)" = 1 ]'

echo "== Stop ends everything"
remote run "setsid -f nohup sh -c 'while sleep 0.3; do date +%s%N > $T/bg; done' >/dev/null 2>&1; echo started" > /dev/null
remote run "trap '' TERM; setsid -f nohup sh -c 'trap \"\" TERM; while sleep 0.3; do date +%s%N > $T/bg2; done' >/dev/null 2>&1" > /dev/null
within 5 '[ -s $T/bg ] && [ -s $T/bg2 ]'
mac a "$PORT" stop; x=$(cat "$T/bg" "$T/bg2"); sleep 1.5
check "jobs in a session of their own end too, one that ignores the first request as well" '[ "$x" = "$(cat $T/bg $T/bg2)" ] && [ "$(status a)" = ended ]'

mac d "$PORT" start > /dev/null; kill -9 "$(cat "$T/d/agent.pid")"; sleep 300 & by=$!; PIDS+=($by); echo $by > "$T/d/agent.pid"
mac d "$PORT" stop
check "after a power cut, Stop doesn't touch the program that has its number" 'kill -0 $by'
check "...and the session is over, here and on the website" '[ "$(status d)" = ended ] && [ ! -e $T/d/session ] && ! remote sessions | grep -q "^G4-"'
kill $by

# The website takes the connection and never answers.
code=$(mac e "$PORT" start | tail -1); remote run "$code" "setsid -f nohup sh -c 'while sleep 0.3; do date +%s%N > $T/bg3; done' >/dev/null 2>&1" > /dev/null
kill -STOP "$server"; sleep 9; s0=$SECONDS; stop_beside e & st=$!; PIDS+=($st)
within 12 'x=$(cat "$T/bg3"); sleep 1; [ "$x" = "$(cat "$T/bg3")" ]'; took=$((SECONDS - s0)); x=$(cat "$T/bg3"); sleep 1.5
check "what the session started ends at once even if the website never answers ($took s)" '[ "$x" = "$(cat $T/bg3)" ]'
within 20 '[ ! -e $T/e/agent.pid ]'; check "...and the agent soon after ($((SECONDS - s0)) s)" '[ ! -e $T/e/agent.pid ]'
kill -CONT "$server"; wait $st
check "...and the session ends" '[ "$(status e)" = ended ]'

echo "== A package half on the disk"
# A stand-in for Portage, which keeps a package's record under this name until all of it is there.
cat > "$T/emerge" <<'EOF'
#!/bin/bash
for p in one two; do mkdir -p "$1/x/-MERGING-$p"; sleep "$2"; mv "$1/x/-MERGING-$p" "$1/x/$p"; sleep 4; done
EOF
whole() { [ -d "$T/$1/x/one" ] && [ ! -e "$T/$1/x/two" ] && [ ! -e "$T/$1/x/-MERGING-two" ]; }
mkdir -p "$T/pkg0/x/-MERGING-old"; touch -d "2 days ago" "$T/pkg0/x/-MERGING-old"      # (a power cut's: it means nothing now)
code=$(mac f "$PORT" start | tail -1); remote run "$code" "setsid -f nohup bash $T/emerge $T/pkg1 8 >/dev/null 2>&1" > /dev/null
within 5 '[ -d $T/pkg1/x/-MERGING-one ]'; stop_beside f; sleep 5
check "Stop lets an update in the background finish the package it's at, and nothing after it" 'whole pkg1 && [ "$(status f)" = ended ]'
code=$(mac g "$PORT" start | tail -1); remote run "$code" "bash $T/emerge $T/pkg2 8" > /dev/null 2>&1 & r=$!
within 15 '[ -d $T/pkg2/x/-MERGING-one ]'; stop_beside g; sleep 5; wait $r
check "...and one that a command waits for" 'whole pkg2 && [ "$(status g)" = ended ]'
code=$(mac h "$PORT" start | tail -1); out=$(remote run "$code" "$(printf '# timeout=10\necho begun; bash %s/emerge %s/pkg3 14' "$T" "$T")" 2>&1); sleep 5
check "a command whose time is up is ended after that package, and what it said arrives" 'whole pkg3 && [[ "$out" == *begun* ]] && [[ "$out" == *"stopped after 10 seconds"* ]]'
stop_beside h
echo "== One Mac of each model is enough"
for m in a c d e f g h o; do [ ! -e "$T/$m/agent.pid" ] || mac $m "$PORT" stop > /dev/null 2>&1; done
said() { sed -n 's/^error=//p' "$T/$1/state"; }
short() { local n; n=$(said "$1" | tr -d '\n' | wc -m); [ "$n" -gt 40 ] && [ "$n" -lt 200 ] && said "$1" | grep -q '[a-z]\.$'; }
MODEL=PowerBook5,6 mac m1 "$PORT" start > /dev/null; MODEL=PowerBook5,6 mac m2 "$PORT" start > /dev/null 2>&1
check "a second one of a model is told that one is being worked on ($(said m2))" '[ "$(status m1)" != error ] && [ "$(status m2)" = error ] && said m2 | grep -q "^We.re already working on another PowerBook5,6" && short m2'
MODEL=PowerBook6,7 mac m3 "$PORT" start > /dev/null; check "one of another model gets in" '[ "$(status m3)" != error ]'
MODEL=PowerBook5,6 mac m1 "$PORT" stop; MODEL=PowerBook5,6 mac m2 "$PORT" start > /dev/null; check "when the first has gone, the second gets in" '[ "$(status m2)" != error ]'
MODEL=PowerBook5,6 mac m2 "$PORT" stop; remote plan PowerBook5,6 working > /dev/null; MODEL=PowerBook5,6 mac m1 "$PORT" start > /dev/null 2>&1
check "a model the team works on, with nobody connected" '[ "$(status m1)" = error ] && said m1 | grep -q "already working" && remote plan | grep -q "^PowerBook5,6 .*working"'
remote plan PowerBook5,6 done > /dev/null; MODEL=PowerBook5,6 mac m1 "$PORT" start > /dev/null 2>&1
check "a model the team has been through ($(said m1))" 'said m1 | grep -q "been through another" && short m1'
remote plan PowerBook5,6 open > /dev/null; MODEL=PowerBook5,6 mac m1 "$PORT" start > /dev/null; check "opened again, it gets in" '[ "$(status m1)" != error ]'
remote plan places 2 > /dev/null; MODEL=PowerBook5,8 mac m4 "$PORT" start > /dev/null 2>&1
check "every place taken ($(said m4))" 'said m4 | grep -q "places are taken" && short m4'; remote plan places 9 > /dev/null
for i in 5 6 7 8; do MODEL=PowerMac3,6 mac m$i "$PORT" start > /dev/null 2>&1; done
check "three Power Macs of one model, not a fourth" '[ "$(status m5)$(status m6)$(status m7)" = waitingwaitingwaiting ] && [ "$(status m8)" = error ]'
remote plan closed > /dev/null; MODEL=PowerBook5,8 mac m4 "$PORT" start > /dev/null 2>&1; check "nobody there ($(said m4))" 'said m4 | grep -q "^Nobody from" && short m4'
remote plan open > /dev/null; MODEL=PowerBook5,8 mac m4 "$PORT" start > /dev/null; check "somebody there again" '[ "$(status m4)" != error ]'
check "a plan needs the team's token" '[ "$(curl -s -o /dev/null -w "%{http_code}" -X POST -d "{\"places\":1}" "$B/admin?op=plan")" = 403 ]'
for i in 1 2 3 4 5 6 7 8; do mac m$i "$PORT" stop > /dev/null 2>&1; done

echo "help-sessions: $fails failed"; [ $fails = 0 ]
