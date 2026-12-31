#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What a Mac's owner writes back to the team in a help session: from Help's window to g4-remote answers; and the lines of
# what the team writes, from g4-remote to the notes that Help's window shows (help-app.sh has the window). Everything on
# 127.0.0.1, with throwaway keys and stand-ins for the database and the files (help-server.mjs), as in help-sessions.sh.
#   [OLD=FOLDER] scripts/tests/help-answers.sh      (FOLDER: a g4-help-agent and a g4-remote.mjs from before answers)
set -u
cd "$(dirname "$0")/../.."
T=$(mktemp -d /var/tmp/help-answers.XXXX); fails=0 left=0; PIDS=()
free_port() { python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'; }
PORT=$(free_port); GATE=$(free_port); B=http://127.0.0.1:$PORT/api/help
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
G4_HELP_MAINTAINER_TOKEN=test-token node scripts/tests/help-server.mjs "$PORT" "$T/files" > "$T/server.log" 2>&1 & PIDS+=($!)
within 40 'curl -s -o /dev/null $B'
mac() {  # NAME PORT COMMAND: as in help-sessions.sh
  local name=$1 port=$2; shift 2
  G4_HELP_CONF=/nonexistent G4_HELP_MODEL="TEST Mac $name" G4_HELP_BASE=http://127.0.0.1:$port/api/help G4_HELP_KEY=$T/help.pub G4_HELP_DIR=$T/$name \
    unshare -rm sh -c "mount -t tmpfs none /root; exec python3 ${AGENT:-help/g4-help-agent} \"\$@\"" sh "$@"
}
remote() { G4_HELP_DIR=$T/keys G4_HELP_BASE=$B timeout 60 node "${REMOTE:-scripts/g4-remote.mjs}" "$@"; }
status() { sed -n 's/^status=//p' "$T/$1/state"; }
# The window's part: the words, as they are, put into the agent's socket.
write() { python3 -c 'import os, socket, sys; socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM).sendto(os.fsencode(sys.argv[2]), sys.argv[1])' "$T/$1/reply" "$2"; }
words() { cut -c22-; }   # (an answer without its time)
now() { date +%s%N; }

echo "== Writing, and reading it"
code=$(PKEXEC_UID=0 mac a "$PORT" start | tail -1); remote use "$code"
check "nobody can write before the team is there to read it" '[ ! -e $T/a/reply ]'
check "a command runs as ever" '[ "$(remote run "echo hello")" = hello ]'
check "from then on there is a place to write" 'within 5 "[ -S $T/a/reply ]"'
check "...for the one who started the session alone" '[ "$(stat -c %a $T/a/reply)" = 600 ]'
check "...and the owner's list has only the command" '[ "$(cut -f1,2 $T/a/log)" = "$(printf "ran\techo hello\ndone\t0")" ]'
check "nothing written yet: it says so" '[ -z "$(remote answers 2>$T/err)" ] && grep -q "No answers yet" $T/err'
check "...and waiting ends when its time is up, with 124" 'remote answers --wait 1 > $T/out; [ $? = 124 ] && [ ! -s $T/out ]'
remote note found "First note"; within 12 'grep -q First $T/a/notes'; write a "one"
within 5 'grep -q "^you	one" $T/a/notes'; remote note info "Second note"; within 12 'grep -q Second $T/a/notes'; write a "two"
within 5 'grep -q "two" $T/a/notes'
check "the notes and the answers are in order" '[ "$(cat $T/a/notes)" = "$(printf "found\tFirst note\nyou\tone\ninfo\tSecond note\nyou\ttwo")" ]'
sleep 1
check "the team waits for what it hasn't read: both, at once" '[ "$(remote answers --wait 5 | words)" = "$(printf "one\ntwo")" ]'
check "...each with its time" 'remote answers "$code" | grep -Eqx "$(date +%Y)-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}  two"'
remote answers --wait 20 > "$T/next" & p=$!; sleep 3; s=$(now); write a "three"; wait $p; c=$?
check "the next one ends the wait, and only it is printed ($(( ($(now) - s) / 1000000 )) ms)" '[ $c = 0 ] && [ "$(words < $T/next)" = three ]'
check "all of them can be printed again" '[ "$(remote answers | words)" = "$(printf "one\ntwo\nthree")" ]'

echo "== What is in them"
write a "   "; write a "$(printf '\n\t')"; write a ""; write a "$(printf 'y%.0s' $(seq 700))"; sleep 1
check "an empty one isn't sent, a long one is cut at 580" '[ "$(remote answers | words | tail -n +4)" = "$(printf "y%.0s" $(seq 580))" ]'
odd='"it'\''s" $(touch '$T'/ran) `touch '$T'/ran`; touch '$T'/ran & | > \ %s é 🙂'
write a "$odd"$'\n'"next	line"$'\r\n\033'"[2J end"; sleep 1
check "odd characters arrive as they are, on one line, without what a terminal obeys" '[ "$(remote answers | words | tail -1)" = "$odd next line [2J end" ]'
check "...in the window's list too" '[ "$(tail -1 $T/a/notes)" = "you	$odd next line [2J end" ]'
check "...and nothing of them was run" '[ ! -e $T/ran ]'
# A Mac that isn't ours to trust: what it says is what the terminal must not get.
python3 - "$T" "$B" "${code:0:12}" <<'PY'
import json, sys, urllib.request
t, base, sid = sys.argv[1:]
box = next(v["box"] for k, v in json.load(open(t + "/keys/seen.json")).items() if k == sid)
said = json.dumps({"answers": [{"n": 99, "at": 1e300, "text": "a\x1b]0;x\x07b\u009b2Jc\u202ed\ne"}, {"n": 100, "at": "x", "text": {"a": 1}}]})
r = urllib.request.Request(base + "/result", json.dumps({"id": sid, "seq": box, "exit": 0, "stdout": said, "stderr": ""}).encode(),
                           {"Authorization": "Bearer " + json.load(open(t + "/a/session"))["secret"]})
urllib.request.urlopen(r).read()
PY
remote answers > "$T/out"
check "control characters are taken out before anything is printed" '[ "$(wc -l < $T/out)" = 2 ] && [ "$(head -1 $T/out | words)" = "a ]0;x b 2Jc d e" ]'

echo "== While a command runs, and after a restart"
write a "back to ours"; sleep 1; remote answers > /dev/null
remote run 'head -c 200000 /dev/zero | tr "\0" x; sleep 7; echo end' > "$T/long" & p=$!; within 10 'grep -q "^running=head" $T/a/state'
sed -i 's/"read":[0-9]*/"read":0/' "$T/keys/seen.json"; s=$(now); write a "meanwhile"
within 5 'remote answers --wait 5 | grep -q meanwhile'; c=$?; ms=$(( ($(now) - s) / 1000000 ))
check "an answer arrives while a long command runs ($ms ms)" '[ $c = 0 ] && kill -0 $p 2>/dev/null'
wait $p; check "...which ends as it should, with all it wrote" '[ "$(wc -c < $T/long)" = 200004 ] && tail -c 4 $T/long | grep -qx end'
check "a command's time limit is as before" 'remote run --timeout 10 "sleep 30" 2>/dev/null; [ $? = 124 ]'
before=$(remote answers); kill -TERM "$(cat "$T/a/agent.pid")"; within 10 '[ "$(status a)" = paused ]'
check "while the Mac restarts there is no place to write" '[ ! -e $T/a/reply ]'
mac a "$PORT" resume; within 10 '[ -S $T/a/reply ]'; write a "after"; within 5 'grep -q after $T/a/notes'; sleep 1
check "after it there is, and nothing is lost" '[ "$(remote answers)" = "$before
$(remote answers | tail -1)" ] && [ "$(remote answers | words | tail -1)" = after ]'

echo "== Without a network for a while"
gate() { python3 -c '
import socket, sys, threading
def pipe(a, b):
    try:
        while d := a.recv(65536): b.sendall(d)
    except OSError: pass
    for s in (a, b):
        try: s.shutdown(2)
        except OSError: pass
s = socket.create_server(("127.0.0.1", int(sys.argv[1])))
while True:
    c = s.accept()[0]; o = socket.create_connection(("127.0.0.1", int(sys.argv[2])))
    for x in ((c, o), (o, c)): threading.Thread(target=pipe, args=x, daemon=True).start()' "$GATE" "$PORT" & gate=$!; PIDS+=($gate); }
gate; sleep 1; b=$(mac b "$GATE" start | tail -1); remote note "$b" info "Hello"; within 12 '[ -S $T/b/reply ]'
check "a session with nobody's name to it: anyone at the Mac may write" '[ "$(stat -c %a $T/b/reply)" = 666 ]'
sleep 2; kill $gate; wait $gate 2>/dev/null; write b "written without a network"
within 15 '[ "$(status b)" = reconnecting ]'; gate
check "it arrives once the network is back" '[ "$(remote answers "$b" --wait 40 | words)" = "written without a network" ]'

echo "== The lines of what the team writes"
newest() { tail -1 "$T/$1/notes" | sed "s/$(printf '\342\200\250')/|/g"; }      # (as the agent keeps it: | where a new line begins)
remote note "$code" info $'\n  1. Open it\r\n2. Close   it\n\n\n3. "Done" <b> \n\n'; within 12 'newest a | grep -q Done'
check "they arrive as they were written, without what's empty around them" '[ "$(newest a)" = "info	1. Open it|2. Close it||3. \"Done\" <b>" ]'
remote note "$code" fixed "$(seq 12)"; within 12 'newest a | grep -q fixed'
check "...twelve of them" '[ "$(newest a)" = "fixed	1|2|3|4|5|6|7|8|9|10|11|12" ]'
check "thirteen, or 581 characters, aren't sent, and it says why" '! remote note $code info "$(seq 13)" 2>$T/err && grep -q "12 lines at most, this one has 13" $T/err && ! remote note $code info "$(printf "x%.0s" $(seq 290); echo; printf "y%.0s" $(seq 290))" 2>$T/err && grep -q "this one has 581" $T/err && sleep 6 && [ "$(newest a | cut -f1)" = fixed ]'

echo "== Older ones"
if [ -n "${OLD:-}" ]; then
  o=$(AGENT=$OLD/g4-help-agent mac o "$PORT" start | tail -1)
  check "an older Help: commands and notes as ever" '[ "$(remote run $o "echo still")" = still ] && remote note $o info Hello && within 12 "grep -q Hello $T/o/notes"'
  remote note $o found $'1. Open it\n2. Close it'; within 12 'newest o | grep -q Close'
  check "...several lines as one, with nothing odd between them" '[ "$(newest o)" = "found	1. Open it 2. Close it" ]'
  check "...and the team is told that its owner can't write back" '! remote answers $o 2>$T/err && grep -q "from before answers" $T/err && [ ! -e $T/o/reply ]'
  kill -TERM "$(cat "$T/o/agent.pid")"; within 10 '[ "$(status o)" = paused ]'; mac o "$PORT" resume
  check "...until it's updated: then they can, in the same session" 'remote answers $o 2>/dev/null; [ -S $T/o/reply ] && write o "now I can" && [ "$(remote answers $o --wait 10 | words)" = "now I can" ]'
  n=$(mac n "$PORT" start | tail -1)
  check "an older g4-remote: commands and notes as ever" '[ "$(REMOTE=$OLD/g4-remote.mjs remote run $n "echo still")" = still ] && REMOTE=$OLD/g4-remote.mjs remote note $n info Hello && within 12 "grep -q Hello $T/n/notes"'
  REMOTE=$OLD/g4-remote.mjs remote note $n found $'1. Open it\n2. Close it'; within 12 'newest n | grep -q Close'
  check "...several lines as one" '[ "$(newest n)" = "found	1. Open it 2. Close it" ]'
  check "...and nobody writes what wouldn't be read" '[ ! -e $T/n/reply ]'
else echo "(not tested: OLD=FOLDER, a g4-help-agent and a g4-remote.mjs from before answers)"; left=77; fi

echo "== The end"
remote answers --wait 40 2> "$T/err" > /dev/null & p=$!
sed -i 's/"read":[0-9]*/"read":999/' "$T/keys/seen.json"; remote end "$code"
within 15 '[ "$(status a)" = ended ]'
check "the owner's words go with the session, the team's notes stay" '! grep -q "^you" $T/a/notes && [ "$(grep -c note $T/a/notes)" = 2 ] && ! grep -rqs meanwhile $T/a'
check "...and there is no place to write" '[ ! -e $T/a/reply ]'
check "nothing is left to read" '! remote answers "$code" > $T/out 2>&1 && ! grep -q meanwhile $T/out'
wait $p; check "whoever waited is told that it's over" '[ $? = 1 ] && grep -q "session is over" $T/err'
check "the team's folder never had them, nor the website's log" '! grep -rqs meanwhile $T/keys $T/server.log'
echo "$([ $fails = 0 ] && echo all passed || echo "$fails failed")"; [ $fails = 0 ] && exit $left
