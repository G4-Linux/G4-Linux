#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A result of g4-bench on its way to G4 Linux: what goes out (apps/benchmark/g4-bench-send), what the website takes and keeps
# (site/api/help/benchmarks.js, run by help-server.mjs), and the team's side (g4-remote benchmarks). Nothing leaves this computer.
# Needs node (with site/node_modules) and python3.
#   scripts/tests/benchmark-send.sh [RESULT.json...]      also with these results of real Macs
set -u
cd "$(dirname "$0")/../.." || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/benchmark-send.XXXXXX") || exit 1; P=$((20000 + RANDOM % 20000)); f=0
ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
export G4_HELP_MAINTAINER_TOKEN=only-for-this-test CRON_SECRET=cron-word G4_HELP_REPORT_DAYS=90 XDG_DATA_HOME=$T/data
B=http://127.0.0.1:$P/api/help
website() {		# (started anew: what it counted for the limits is gone, the files aren't)
	[ -z "${S:-}" ] || { kill $S; wait $S 2> /dev/null; }
	node scripts/tests/help-server.mjs $P "$T/files" >> "$T/server.log" 2>&1 & S=$!
	for _ in $(seq 50); do curl -s -o /dev/null "$B/benchmarks" && return; sleep .2; done
	echo "the website's side didn't start:"; head -5 "$T/server.log"; exit 1
}
trap 'kill $S 2> /dev/null; wait $S 2> /dev/null; rm -rf "${T:?}"' EXIT
website
SEND=$PWD/apps/benchmark/g4-bench-send
out() { python3 "$SEND" --text "$1"; }
post() { G4_HELP_BASE=${BASE:-$B} python3 "$SEND" --post; }
code() { curl -s -o "$T/answer" -w "%{http_code}" "$@"; }

# A result as g4-bench writes it, made up; then the same with somebody's own things in every place one could come to be.
python3 - "$T" <<'P'
import copy, json, sys
d = sys.argv[1]
t = lambda n, u, b, v: {"name": n, "group": "processor", "title": "A test", "unit": u, "better": b, "state": "ok", "why": None, "flags": ["load"], "median": v, "low": v * .99, "high": v * 1.01, "mad": 0.01,
    "rounds": [{"loops": 100, "mhz": [998.4, 997.1], "other": .004, "again": r == 1, "temperature": 54, "samples": [v, v * 1.5, v * .9]} for r in range(6)]}
j = {"format": "g4-bench", "version": 1, "program": {"version": "1.1", "compiler": "gcc 16.2.1 20260926", "processor": "powerpc"}, "date": "2026-12-25T10:16:40Z",
 "run": {"mode": "quick", "rounds": 6, "seconds": 61.542, "seed": 3989358229, "only": None, "finished": True},
 "mac": {"model": "PowerBook6,2", "processor": "7447/7457, altivec supported", "pvr": "80020101", "processors": 1, "altivec": True, "clock_mhz": 765, "clock_top_mhz": 998.4, "clock_measured_mhz": 998.4,
  "bus_mhz": 132.71, "timebase_mhz": 18.432, "memory_mb": 1244, "caches": [{"level": 1, "type": "data", "kb": 32, "line": 32, "ways": 8}], "graphics": "10de:0329"},
 "system": {"name": "G4 Linux 27 Tasman", "update": 9, "kernel": "7.3.9-g4linux-r6", "kernel_build": "#1 PREEMPT Wed Dec 23 16:38:20 NZDT 2026", "command_line": "root=/dev/sda3 quiet",
  "c_library": "glibc 2.43", "c_library_linked": "dynamic", "c_library_code": "e8335f44", "c_library_tunables": None, "packages": {"glibc": "2.43-r1", "webkit-gtk": "2.52.6-r436", "mesa": "26.0.1", "xorg-server": "21.1.22"}, "page_bytes": 4096},
 "conditions": {"quiet": False, "up_s": 764, "busy_before": .025, "busy_during": .036, "clock_fastest_mhz": 998.4, "clock_slowest_mhz": 997.1, "timed_by": "time base", "power": "mains",
  "temperatures": [{"sensor": "CPU TOPSIDE", "start": 49, "most": 60, "end": 56}]},
 "notes": [{"kind": "heat", "text": "It got warmer: CPU TOPSIDE, from 49 to 60 degrees C."}, {"kind": "failed", "text": "1 of 4 tests failed."}],
 "ratios": [{"title": "x", "test": "cpu.int.sort", "against": "cpu.fp.matrix", "times": 2}],
 "tests": [t("cpu.int.sort", "Mop/s", "higher", 5.84), t("mem.latency.8m", "ns", "lower", 129.0), t("kernel.fork", "us", "lower", 801.5),
  {"name": "disk.read", "group": "disk", "title": "Reading", "unit": "MB/s", "better": "higher", "state": "failed", "why": "a read or write failed", "flags": [], "median": None, "low": None, "high": None, "mad": None, "rounds": []}]}
put = lambda n, j: json.dump(j, open("%s/%s.json" % (d, n), "w"))
put("good", j)
def plant(j):
    j = copy.deepcopy(j); own = "janecitizen tui-mac W84251ABCDE 00:0d:93:ab:cd:ef 3f9b2a10-1c2d-4e5f"
    j["owner"] = own; j["mac"].update(serial_number="W84251ABCDE", host="tui-mac", processor="7447A of janecitizen", graphics="00:0d:93:ab:cd:ef")
    j["run"]["by"] = "janecitizen"; j["program"].update(compiler="gcc 16 (janecitizen@tui-mac)", path="/home/janecitizen/bin")
    j["system"].update(name="janecitizen's G4 Linux", kernel="7.3.9-g4linux-r6-janecitizen", kernel_build="#1 janecitizen@tui-mac", command_line="root=/dev/sda3 user=janecitizen ip=192.168.77.20 g4linux.root=3f9b2a10-1c2d-4e5f", c_library_code="tui-mac",
        c_library_tunables="glibc.janecitizen=1", c_library="glibc of janecitizen")
    j["system"]["packages"] = {"glibc": "2.43-janecitizen", "mesa": "26.0.1", "janecitizen": "1.0"}
    j["conditions"].update(where="tui-mac", up_s=764.123456, power="janecitizen"); j["conditions"]["temperatures"] = [{"sensor": "janecitizen", "start": 49, "most": 57, "end": 56, "at": "tui-mac"}]
    j["notes"] += [{"kind": "load", "text": "janecitizen was at work on tui-mac"}, {"kind": "heat", "text": "It got warmer: janecitizen, from 49 to 60 degrees C."}, {"kind": "failed", "text": "1 of 4 tests failed. W84251ABCDE"}]
    j["ratios"].append({"title": own}); x = j["tests"][0]; x.update(title=own, why=own, flags=["load", "janecitizen"], by=own); x["rounds"][0]["host"] = "tui-mac"
    j["tests"].append({**copy.deepcopy(x), "name": "janecitizen"}); j["tests"].append({**copy.deepcopy(x), "name": "00:0d:93:ab:cd:ef.x"})
    return j
put("planted", plant(j))
for i, p in enumerate(sys.argv[2:]): pass
j["run"]["finished"] = False; put("stopped", j); j["run"]["finished"] = True; j["run"]["only"] = "cpu"; put("some", j); j["run"]["only"] = None
j["program"]["processor"] = "other"; j["mac"]["model"] = "not a Mac with a PowerPC"; put("other", j)
P
i=0; for r in "$@"; do i=$((i + 1)); cp "$r" "$T/real$i.json"; python3 - "$T/real$i.json" "$T/planted$i.json" <<'P'
import json, sys
j = json.load(open(sys.argv[1])); own = "janecitizen tui-mac W84251ABCDE 00:0d:93:ab:cd:ef"
j["owner"] = own; j["mac"]["serial_number"] = "W84251ABCDE"; j["system"]["command_line"] = "user=janecitizen ip=192.168.77.20"; j["system"]["host"] = "tui-mac"; j["mac"]["graphics"] = "00:0d:93:ab:cd:ef"
j["conditions"]["temperatures"].append({"sensor": "tui-mac", "start": 1, "most": 2, "end": 3}); j["notes"].append({"kind": "load", "text": own}); j["tests"][0]["title"] = j["tests"][0]["why"] = own; j["tests"][0]["rounds"][0]["by"] = own
json.dump(j, open(sys.argv[2], "w"))
P
done
echo "-- what goes out"
out "$T/good.json" > "$T/good.txt"; ok "a result is made ready, and is JSON" 'python3 -m json.tool < "$T/good.txt" > /dev/null && [ -s "$T/good.txt" ]'
ok "each round's middle is in it, its conditions, flags, notes and the update" 'python3 - "$T/good.txt" <<P
import json, sys
j = json.load(open(sys.argv[1])); t = {x["name"]: x for x in j["tests"]}
assert t["cpu.int.sort"]["rounds"] == [5.84] * 6 and t["cpu.int.sort"]["flags"] == ["load"] and t["cpu.int.sort"]["measured_again"] == 1 and t["cpu.int.sort"]["rounds_mhz"] == [997.1] * 6, t
assert t["disk.read"] == {"name": "disk.read", "unit": "MB/s", "better": "higher", "state": "failed"}
assert j["system"]["update"] == 9 and j["system"]["packages"] == {"glibc": "2.43-r1", "webkit-gtk": "2.52.6-r436", "mesa": "26.0.1", "xorg-server": "21.1.22"} and j["system"]["kernel"] == "7.3.9-g4linux-r6"
assert j["notes"] == ["It got warmer: CPU TOPSIDE, from 49 to 60 degrees C.", "1 of 4 tests failed."] and j["conditions"]["power"] == "mains" and j["conditions"]["up_minutes"] == 12
P'
ok "no samples, no command line, no random number, no time of the day" '! grep -qE "samples|command_line|seed|3989358229|10:16|kernel_build|7\.592" "$T/good.txt"'
OWN='janecitizen|citizen|tui-mac|W84251ABCDE|0d:93|0d93|192\.168|3f9b2a10|/home/|owner|serial|/dev/|"by"|"host"|tunables'
for r in "$T"/planted*.json; do out "$r" > "$T/planted.txt"; ok "of what's planted (names, numbers, addresses, a command line, unknown fields) nothing is in it: $(basename "$r")" '[ -s "$T/planted.txt" ] && ! grep -niE "$OWN" "$T/planted.txt"'; done
ok "  and the rest is" 'grep -q PowerBook6,2 "$T/planted.txt" && out "$T/planted.json" | grep -q "It got warmer: sensor, from 49 to 60" && out "$T/planted.json" | grep -q "\"kernel\":\"7.3.9-g4linux-r6-other\"\|\"kernel\":\"7.3.9-other\""'
ok "every note g4-bench can make is one that's known" 'python3 - <<P
import importlib.util, importlib.machinery, re, sys
sys.argv = ["x", "--none"]
src = open("apps/benchmark/g4-bench-send").read().split("\ntry:\n    main(")[0]; m = {}; exec(compile(src, "s", "exec"), m)
notes = re.findall(r"note\(r, \"\w+\", \"((?:[^\"\\\\]|\\\\.)*)\"", open("apps/benchmark/engine.c").read())
made = [re.sub(r"%%", "%", re.sub(r"%\.2f", "0.25", re.sub(r"%s", "CPU TOPSIDE", re.sub(r"%\.0f|%d", "12", n)))) for n in notes]
bad = [n for n in made if m["note"]({"text": n}) != n and "stopped before its end" not in n]
print("      %d notes" % len(made)) if made else None
sys.exit(bool(bad) or len(made) < 10 or print(*bad) if bad else len(made) < 10)
P'
for r in stopped some other; do out "$T/$r.json" > "$T/o" 2> "$T/e"; c=$?; ok "refused before anything goes out ($r): $(cut -c1-70 "$T/e")" '[ $c = 3 ] && [ ! -s "$T/o" ] && [ -s "$T/e" ]'; done
echo '{"format":"else"}' > "$T/not.json"; echo '[1,' > "$T/broken.json"; for r in not broken missing; do ok "a file that's no result ($r)" 'out "$T/$r.json" > "$T/o" 2>&1; [ $? = 3 ] && [ "$(wc -l < "$T/o")" -eq 1 ]'; done
ok "nobody has asked the website for anything so far" '! grep -q "POST" "$T/server.log"'

echo "-- the website"
id=$(post < "$T/good.txt"); F="$T/files/benchmarks/${id:2:10}/$id.json"
ok "a good result is taken, and has a number: $id" '[[ $id =~ ^B-[0-9-]{10}-[0-9a-f]{8}$ ]] && [ -s "$F" ]'
ok "it's kept as it was sent, with its number and the day, and nothing about who sent it" 'python3 -c "
import json, sys
a, b = (json.load(open(p)) for p in sys.argv[1:]); assert b.pop(\"id\") and len(b.pop(\"received\")) == 10 and a == b" "$T/good.txt" "$F"'
ok "the Mac remembers its number, and wouldn't send it twice" '[ "$(out "$T/good.json")" = "$id" ]'
ok "sent again after an answer that got lost, it's the same one" '[ "$(post < "$T/good.txt")" = "$id" ] && [ "$(find "$T/files/benchmarks" -type f | wc -l)" -eq 1 ]'
i=0; for r in "$@"; do i=$((i + 1)); out "$T/real$i.json" > "$T/real.txt"; n=$(post < "$T/real.txt"); ok "a real Mac's: $(basename "$r"), $(wc -c < "$T/real.txt" | tr -d ' ') bytes, $n" '[ -s "$T/files/benchmarks/${n:2:10}/$n.json" ]'; done
python3 - "$T" "$B" <<'P'; ok "what isn't right is refused, and what isn't known is left out" '[ $? = 0 ]'
import copy, json, os, sys, urllib.error, urllib.request
d, b = sys.argv[1:]; good = json.load(open(d + "/good.txt")); fails = 0; kept = lambda: sum(len(f) for _, _, f in os.walk(d + "/files/benchmarks")); before = kept()
def ask(j):
    try: return 200, json.load(urllib.request.urlopen(urllib.request.Request(b + "/benchmarks", data=j if isinstance(j, bytes) else json.dumps(j).encode())))
    except urllib.error.HTTPError as e: return e.code, json.loads(e.read())["error"]
def bad(what, change, code=400):
    global fails
    j = copy.deepcopy(good); j = change(j) or j; got = ask(j); fine = got[0] == code; fails += not fine
    print("      %s %s: %s" % ("ok  " if fine else "FAIL", what, got))
def put(*path):
    def change(j):
        for p in path[:-2]: j = j[p]
        j[path[-2]] = path[-1]
    return change
bad("not an object", lambda j: [1]); bad("not JSON", lambda j: b"{"); bad("another format", put("format", "x")); bad("a later version", put("version", 2)); bad("no tests", put("tests", []))
bad("a word for a number", put("tests", 0, "median", "5")); bad("a number below nothing", put("tests", 0, "median", -5)); bad("a huge one", put("tests", 0, "median", 1e300)); bad("a unit it doesn't know", put("tests", 0, "unit", "parsecs"))
bad("a model that's none", put("mac", "model", "janecitizen's Mac")); bad("a list for the memory", put("mac", "memory_mb", [1])); bad("an update that's a word", put("system", "update", "nine")); bad("a day that's none", put("day", "today"))
bad("two tests of one name", lambda j: j["tests"].append(j["tests"][0])); bad("fewer clocks than rounds", put("tests", 0, "rounds_mhz", [1000])); bad("a mode", put("run", "mode", "slow")); bad("a terminal's codes in a note", put("notes", ["\x1b[2J"]))
bad("a word every object has", lambda j: j["system"].pop("packages") and j["mac"].pop("model") and None); bad("five hundred tests", lambda j: j.update(tests=j["tests"] + [{**j["tests"][3], "name": "cpu.x%d" % i} for i in range(500)]))
bad("too large", lambda j: j.update(more="x" * 200000), 413)
fine = kept() == before; fails += not fine; print("      %s none of these is kept" % ("ok  " if fine else "FAIL"))
sys.exit(fails)
P
python3 - "$T" "$B" <<'P'; ok "  unknown fields don't stay, wherever they are" '[ $? = 0 ]'
import json, sys, urllib.request
d, b = sys.argv[1:]; j = json.load(open(d + "/good.txt")); j["day"] = "2026-12-24"
for o in (j, j["mac"], j["system"], j["conditions"], j["conditions"]["temperatures"][0], j["mac"]["caches"][0], j["system"]["packages"], j["run"], j["program"], j["tests"][0], j["tests"][3]): o["zz_owner"] = "janecitizen"
j["tests"][3]["median"] = 7; i = json.load(urllib.request.urlopen(urllib.request.Request(b + "/benchmarks", data=json.dumps(j).encode())))["id"]
t = open("%s/files/benchmarks/%s/%s.json" % (d, i[2:12], i)).read(); assert "zz_" not in t and "jane" not in t and "median" not in json.loads(t)["tests"][3]
P
website; c=; for i in 1 2 3 4 5 6 7 8 9 10 11; do c="$c$(sed "s/\"seconds\":62/\"seconds\":$((100 + i))/" "$T/good.txt" | code -H "x-real-ip: 192.0.2.7" --data-binary @- "$B/benchmarks") "; done
ok "one sender can send ten in an hour, not eleven" '[ "$c" = "200 200 200 200 200 200 200 200 200 200 429 " ]'
ok "  and another still can" '[ "$(code -H "x-real-ip: 192.0.2.8" --data-binary @"$T/good.txt" "$B/benchmarks")" = 200 ]'
ok "  the address isn't kept" '! grep -rq "192\.0\.2" "$T/files"'
c=; for i in $(seq 40); do c=$(code --data-binary @"$T/good.txt" "$B/benchmarks"); [ "$c" = 200 ] || break; done; ok "there's a limit for all together" '[ "$c" = 429 ]'
post < "$T/good.txt" > "$T/o" 2> "$T/e"; ok "  which the Mac says in plain words" '[ $? != 0 ] && grep -q "try again in an hour" "$T/e"'
one="benchmarks/${id:2:10}/$id.json"; K="Authorization: Bearer $G4_HELP_MAINTAINER_TOKEN"
ok "the list, a result and deleting are the team's: refused without its key" '[ "$(code "$B/benchmarks") $(code "$B/benchmarks?op=sent") $(code "$B/benchmarks?op=result&path=$one") $(code -d "{\"path\":\"$one\"}" "$B/benchmarks?op=delete") $(code -H "Authorization: Bearer x" "$B/benchmarks?op=sent")" = "403 403 403 403 403" ] && [ -s "$F" ]'
mkdir -p "$T/files/reports"; echo x > "$T/files/reports/r.json"
ok "no way from there to anything else" '[ "$(code -H "$K" "$B/benchmarks?op=result&path=reports/r.json") $(code -H "$K" -d "{\"path\":\"reports/r.json\"}" "$B/benchmarks?op=delete") $(code -H "$K" -d "{\"path\":\"benchmarks/../reports/r.json\"}" "$B/benchmarks?op=delete")" = "400 400 400" ] && [ -e "$T/files/reports/r.json" ]'
find "$T/files" -type f -exec touch -t 202501010000 {} +; n=$(find "$T/files/benchmarks" -type f | wc -l)
ok "the daily tidy takes an old report away, and no result" '[ "$(code -H "Authorization: Bearer cron-word" "$B/tidy")" = 200 ] && [ ! -e "$T/files/reports/r.json" ] && [ "$(find "$T/files/benchmarks" -type f | wc -l)" -eq "$n" ] && [ "$n" -gt 10 ]'

echo "-- the team"
mkdir -m 700 "$T/team"; printf %s "$G4_HELP_MAINTAINER_TOKEN" > "$T/team/maintainer-token"
openssl genpkey -algorithm ed25519 -out "$T/team/help-key.pem" 2> /dev/null; [ -s "$T/team/help-key.pem" ] || node -e 'console.log(require("crypto").generateKeyPairSync("ed25519").privateKey.export({type:"pkcs8",format:"pem"}).trim())' > "$T/team/help-key.pem"
remote() { G4_HELP_DIR=$T/team G4_HELP_BASE=$B node scripts/g4-remote.mjs "$@"; }
ok "g4-remote benchmarks lists them" 'remote benchmarks | grep -q "$one"'
ok "  get gives one whole" 'remote benchmarks get "$one" | python3 -c "import json,sys; assert json.load(sys.stdin)[\"id\"] == \"$id\""'
remote benchmarks table > "$T/table"; ok "  table has the Mac, the update, how many, and the middle" 'grep "PowerBook6,2" "$T/table" | grep -q "27 u9"'; sed 's/^/      /' "$T/table" | cut -c1-170
ok "  delete takes one away, and only that" 'remote benchmarks delete "$id" | grep -q "is deleted" && [ ! -e "$F" ] && [ "$(find "$T/files/benchmarks" -type f | wc -l)" -eq $((n - 1)) ] && ! remote benchmarks delete "$id" 2> /dev/null'

echo "-- in Terminal"
# terminal ANSWER [LATER]: g4-bench-send asked in a Terminal of its own, and what it said; LATER is typed a second after the answer
terminal() { G4_HELP_BASE=${BASE:-$B} python3 - "$SEND" "$T/new.json" "$1" "${2:-}" <<'P'
import os, pty, sys, time
pid, fd = pty.fork()
if not pid: os.execvp("python3", ["python3"] + sys.argv[1:3])
said = b""; asked = False
while True:
    try: b = os.read(fd, 65536)
    except OSError: break
    if not b: break
    said += b
    if not asked and b"to send it: " in said:
        asked = True; os.write(fd, sys.argv[3].encode().decode("unicode_escape").encode())
        if sys.argv[4]: time.sleep(1); os.write(fd, sys.argv[4].encode().decode("unicode_escape").encode())
os.waitpid(pid, 0); sys.stdout.buffer.write(said.replace(b"\r\n", b"\n"))
P
}
website; sed 's/61\.542/71.5/' "$T/good.json" > "$T/new.json"; out "$T/new.json" > "$T/new.txt"; n=$(find "$T/files/benchmarks" -type f | wc -l)
for a in '\n' 'n\n' 'maybe\n' '\x03' '\x04'; do terminal "$a" > "$T/o"; ok "it shows all of it and asks; $a: nothing is sent" 'grep -q "Nothing was sent" "$T/o" && [ "$(find "$T/files/benchmarks" -type f | wc -l)" -eq $n ] && python3 -c "import sys; sys.exit(open(sys.argv[1]).read() not in open(sys.argv[2]).read())" "$T/new.txt" "$T/o"'; done
mkdir -p "$T/slow"; echo slow > "$T/slow/answer"; python3 apps/benchmark/tests/fake-site.py "$T/slow" & slow=$!
for i in $(seq 40); do [ -s "$T/slow/port" ] && break; sleep .1; done
BASE=http://127.0.0.1:$(cat "$T/slow/port") terminal 'yes\n' '\x03' > "$T/o"; kill $slow; wait $slow 2> /dev/null
ok "Ctrl-C while it's on its way: it doesn't say that nothing was sent" '[ -s "$T/slow/1" ] && grep -q "may have arrived or not" "$T/o" && ! grep -q "Nothing was sent\|Traceback" "$T/o"'
terminal 'yes\n' > "$T/o"; id=$(grep -oE "B-[0-9-]{10}-[0-9a-f]{8}" "$T/o" | head -1); ok "yes: it's sent, thanked for, and its number is $id" 'grep -q "Thank you" "$T/o" && [ -s "$T/files/benchmarks/${id:2:10}/$id.json" ] && [ "$(find "$T/files/benchmarks" -type f | wc -l)" -eq $((n + 1)) ]'
terminal 'yes\n' > "$T/o"; ok "again: it was sent before, and it doesn't ask" 'grep -q "sent before. Its number is $id" "$T/o" && ! grep -q "to send it" "$T/o"'

echo "-- addresses"
for a in http://192.0.2.1/api/help http://g4linux.com/api/help ftp://127.0.0.1/x; do BASE=$a post < "$T/good.txt" > "$T/o" 2> "$T/e"; c=$?; ok "$a: refused, it isn't https" '[ $c = 6 ] && grep -q "begin with https" "$T/e"'; done
BASE=http://127.0.0.1:1 post < "$T/good.txt" 2> "$T/e" > "$T/o"; c=$?; ok "nobody there: it says so" '[ $c = 4 ] && grep -q "reached" "$T/e"'
head -c 500 "$T/good.txt" | post > "$T/o" 2> "$T/e"; c=$?; ok "half a text isn't sent" '[ $c = 3 ]'
python3 "$SEND" "$T/planted.json" < /dev/null > "$T/o" 2>&1; c=$?; ok "without a Terminal to ask in, nothing is sent" '[ $c = 2 ]'
echo "$([ $f = 0 ] && echo all passed || echo "$f failed")"; [ $f = 0 ]
