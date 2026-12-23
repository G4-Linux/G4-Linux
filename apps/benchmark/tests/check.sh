#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# g4-bench's own tests: is what it says true, is every test's work right, does it stop, and does it leave nothing behind?
#   tests/check.sh                     everything, with sanitizers too (on the machine that builds it)
#   BENCH=/path/g4-bench RUN="qemu-ppc -L ROOT" tests/check.sh --short    another build, through an emulator. For the parts with sanitizers it
#       needs those builds too, as they're made below: SAN=/path/g4-bench TRUTH=/path/truth, else they're left out
# No number in here is about speed: an emulator or a busy build machine can't say anything about that.
set -u
cd "$(dirname "$0")/.." || exit 2
T=$(mktemp -d /var/tmp/g4-bench-check.XXXXXX); trap 'rm -r "${T:?}"' EXIT
BENCH=${BENCH:-$PWD/g4-bench}; RUN=${RUN:-}; CC=${CC:-cc}; short=; [ "${1:-}" = --short ] && short=1
fails=0
ok() { echo "ok    $1"; }
bad() { echo "FAIL  $1"; fails=$((fails + 1)); }
is() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1: $2, not $3"; fi; }
json() { python3 - "$@"; }

if [ -z "$short" ]; then
	TRUTH=$T/truth SAN=$T/san/g4-bench
	"$CC" -std=gnu11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -o "$TRUTH" tests/truth.c stats.c noise.c json.c report.c private.c -lm || bad "the build of tests/truth.c"
	mkdir "$T/san"; cp ./*.c ./*.h Makefile "$T/san"
	make -s -C "$T/san" CC="$CC" CFLAGS="-g -fsanitize=address,undefined -fno-sanitize-recover=undefined" LDFLAGS="-fsanitize=address,undefined" g4-bench > "$T/san.log" 2>&1 || { bad "the build with sanitizers"; tail "$T/san.log"; }
fi
export ASAN_OPTIONS=detect_leaks=0
if [ -n "${TRUTH:-}" ]; then
	$RUN "$TRUTH" $([ -z "$RUN" ] || echo --short) > "$T/truth.log" 2>&1
	if [ $? = 0 ]; then ok "statistics, compare, damaged files: $(tail -1 "$T/truth.log")"; else bad "tests/truth.c"; tail -20 "$T/truth.log"; fi
fi
python3 tests/golden.py cpu.c > "$T/golden.log" && ok "the known answers are Python's too" || { bad "tests/golden.py"; cat "$T/golden.log"; }

# Every test once: each right, or skipped with a reason; and the file is as the schema says.
$RUN "$BENCH" run --quiet --full --rounds 1 --seconds ${SECONDS_FOR_ALL:-8} --dir "$T" --output "$T/all.json"
is "every test's work is right" $? 0
is "each round started g4-bench afresh" "$(grep -c "can't start itself again" "$T/all.json")" 0
json "$T/all.json" schema/g4-bench-1.schema.json <<'P' && ok "the result is as its schema says" || bad "the result isn't as its schema says"
import json, sys
j = json.load(open(sys.argv[1])); s = json.load(open(sys.argv[2]))
print("      %d tests: %d right, skipped: %s" % (len(j["tests"]), sum(t["state"] == "ok" for t in j["tests"]), sorted({t["why"] for t in j["tests"] if t["state"] == "skipped"})))
for t in j["tests"]:
    if t["state"] == "failed": print("      failed:", t["name"], t["why"])
assert len({t["name"] for t in j["tests"]}) == len(j["tests"]), "two tests have one name"
try: import jsonschema
except ImportError: print("      NOT CHECKED: no python3-jsonschema here"); sys.exit(0)
jsonschema.Draft202012Validator.check_schema(s); jsonschema.validate(j, s)
P
json "$T/all.json" <<'P' && ok "nothing in it says whose computer this is" || bad "the result names this computer"
import getpass, glob, os, re, socket, sys
t = open(sys.argv[1]).read().lower()
own = [socket.gethostname(), getpass.getuser(), os.path.expanduser("~")] + [os.path.basename(p) for p in glob.glob("/dev/disk/by-uuid/*") + glob.glob("/dev/disk/by-label/*")]
for a in glob.glob("/sys/class/net/*/address"):
    m = open(a).read().strip()
    if m.strip("0:"): own.append(m)
for f in ("/etc/machine-id", "/proc/device-tree/serial-number", "/sys/class/dmi/id/product_uuid"):
    try: own.append(open(f, errors="replace").read().strip("\0\n "))
    except OSError: pass
found = [o for o in own if len(o) > 3 and o.lower() in t]
if found: print("      found:", len(found), "of its names"); sys.exit(1)
P

# A wrong answer is a failed test, whatever its speed.
G4_BENCH_SPOIL=cpu.int.mix $RUN "$BENCH" run --quiet --rounds 3 --seconds 1 --only cpu.int.mix,cpu.hash.crc32 --output "$T/spoilt.json"
is "a wrong answer makes the run fail" $? 1
is "  and has no speed" "$(json "$T/spoilt.json" <<'P'
import json, sys
print(*("%s:%s:%s" % (t["name"], t["state"], t["median"] is None) for t in json.load(open(sys.argv[1]))["tests"]))
P
)" "cpu.int.mix:failed:True cpu.hash.crc32:ok:False"

G4_BENCH_SPOIL=all $RUN "$BENCH" run --quiet --full --rounds 1 --seconds 4 --dir "$T" --output "$T/spoilt.json"
is "every test's own check sees wrong work" "$(json "$T/spoilt.json" <<'P'
import json, sys
t = json.load(open(sys.argv[1]))["tests"]
print("failed %s, let it pass: %s" % (sum(x["state"] == "failed" for x in t) > 100, [x["name"] for x in t if x["state"] == "ok"]))
P
)" "failed True, let it pass: []"

# What a window lives by: every line of --events is JSON, and it counts up to the end; and every test in the list has a name of its own.
$RUN "$BENCH" run --events --rounds 2 --seconds 2 --only cpu.int,kernel.call --output "$T/events.json" > "$T/events"
$RUN "$BENCH" list --json > "$T/list"
json "$T/events" "$T/events.json" "$T/list" <<'P' && ok "--events and list --json" || bad "--events or list --json"
import json, sys
e = [json.loads(l) for l in open(sys.argv[1])]; j = json.load(open(sys.argv[2])); l = json.load(open(sys.argv[3]))
assert e[0]["event"] == "start" and e[-1]["event"] == "end" and e[-1]["done"] == e[-1]["all"] == len(j["tests"]) * 2 == len(e) - 2, (e[0], e[-1])
assert [x["done"] for x in e[1:-1]] == list(range(1, len(e) - 1))
assert {x["name"] for x in e[1:-1]} == {t["name"] for t in j["tests"]} and len({x["name"] for x in l}) == len(l) >= len(j["tests"])
P

# --wait: it goes on when it's told to, not before (the window draws in that time), it says what comes next, and it ends when nobody's there any more.
json "$RUN" "$BENCH" "$T/wait.json" <<'P' && ok "--events --wait" || bad "--events --wait"
import json, os, select, subprocess, sys, time
run = sys.argv[1].split() + [sys.argv[2], "run", "--events", "--wait", "--rounds", "2", "--seconds", "2", "--only", "cpu.int", "--output", sys.argv[3]]
def start(): return subprocess.Popen(run, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
def line(p):
    b = b""
    while not b.endswith(b"\n"):
        c = os.read(p.stdout.fileno(), 1)
        if not c: return None
        b += c
    return json.loads(b)
p = start(); n = 0; expected = None
while True:
    e = line(p); n += 1
    assert e and (expected is None or e.get("name") == expected), (e, expected)
    expected = e.get("next")
    if e["event"] == "end": break
    if n in (1, 3): assert not select.select([p.stdout], [], [], 1.5)[0], "it didn't wait"
    p.stdin.write(b"\n")
assert p.wait(30) == 0 and n == e["all"] + 2 and json.load(open(sys.argv[3]))["run"]["finished"]
os.remove(sys.argv[3]); p = start(); line(p); p.stdin.write(b"\n"); line(p); p.stdin.close(); t = time.time()
assert p.wait(30) in (1, 3) and time.time() - t < 5, "it went on alone"
P

# Stopped half way, and killed: what it has is kept, and nothing goes on running. Its processes are known by the folder they're in.
mine() { ls -l /proc/[0-9]*/cwd 2>/dev/null | grep -c -- "-> $T/in\$"; }		# one command: a busy machine has thousands to look at
mkdir "$T/in"
B=$BENCH; case $B in /*) ;; *) B=$PWD/$B ;; esac
(cd "$T/in" && exec $RUN "$B" run --quiet --only kernel,disk --dir "$T" --output ../stopped.json) & p=$!
for i in $(seq 60); do sleep 0.5; n=$(mine); [ "$n" -ge 2 ] && break; done; kill -INT $p; wait $p; e=$?
[ "$n" -ge 2 ] || bad "it had no processes to stop ($n)"
[ $e = 3 ] || [ $e = 1 ] && ok "stopped: status $e" || bad "stopped: status $e"
sleep 0.5; is "  nothing still runs" "$(mine)" 0
is "  what it had is a result" "$(json "$T/stopped.json" <<'P'
import json, sys
j = json.load(open(sys.argv[1])); print(j["run"]["finished"], any(n["kind"] == "stopped" for n in j["notes"]))
P
)" "False True"
(cd "$T/in" && exec $RUN "$B" run --quiet --only kernel.switch,kernel.pipe,kernel.tcp --output ../killed.json) & p=$!
for i in $(seq 60); do sleep 0.5; n=$(mine); [ "$n" -ge 2 ] && break; done; kill -KILL $p; wait $p 2>/dev/null
[ "$n" -ge 2 ] || bad "it had no processes to kill ($n)"
sleep 1; is "killed: nothing still runs" "$(mine)" 0
rm -f "$T"/killed.json.part
(cd "$T/in" && exec $RUN "$B" run --quiet --full --only disk --dir "$T" --output ../early.json) & p=$!
sleep 2.3; kill -INT $p; s=$(date +%s); wait $p; [ $(($(date +%s) - s)) -le 4 ] && ok "stopped while it writes the disk's file: at once" || bad "it took $(($(date +%s) - s)) s to stop while it wrote the disk's file"
is "no file left behind" "$(ls "$T" | grep -c '^g4-bench-')" 0

for a in "run --only nosuchtest" "run --rounds 0" "run --seconds x" "show /etc/passwd" "compare $T/all.json" "show $T/nothing" "frobnicate"; do
	$RUN "$BENCH" $a > /dev/null 2>&1; is "g4-bench ${a##*/}: refused" $? 2
done
# (--anyway: on a busy computer it would say "disturbed" of most of them)
$RUN "$BENCH" compare --all --anyway "$T/all.json" "$T/all.json" > "$T/one.txt"; is "one round isn't judged" "$(grep -c 'too few rounds' "$T/one.txt" | awk '{print ($1 > 50)}')" 1

# Another kernel, and one side's results all from one start of the Mac: compare says so. From two starts: it doesn't.
json "$T/all.json" "$T" <<'P'
import json, sys
j = json.load(open(sys.argv[1]))
def put(name, date, up, kernel):
    j["date"] = date; j["conditions"]["up_s"] = up; j["system"]["kernel_build"] = kernel
    json.dump(j, open("%s/%s.json" % (sys.argv[2], name), "w"))
put("s1", "2026-12-23T01:00:00Z", 3600, "one"); put("s2", "2026-12-23T03:00:05Z", 10800, "one"); put("s3", "2026-12-24T00:30:00Z", 700, "one"); put("n1", "2026-12-24T02:00:00Z", 600, "two")
P
is "results from one start are told from two" "$(for s in s2 s3; do $RUN "$BENCH" compare "$T/s1.json,$T/$s.json" "$T/n1.json" | grep -c "first side's results are all from one start"; done | tr '\n' ' ')" "1 0 "

is "in turns or not is told" "$(for s in "s1,s3 s2,n1" "s1,s2 s3,n1"; do set -- $s; $RUN "$BENCH" compare "$T/${1%,*}.json,$T/${1#*,}.json" "$T/${2%,*}.json,$T/${2#*,}.json" | grep -c "taken in turns: 21.5 hours"; done | tr '\n' ' ')" "0 1 "

# A quick run and a full one aren't held against each other, unless somebody insists.
json "$T/all.json" "$T" <<'P'
import json, sys
j = json.load(open(sys.argv[1])); j["run"]["mode"] = "quick" if j["run"]["mode"] == "full" else "full"
json.dump(j, open(sys.argv[2] + "/other.json", "w"))
P
$RUN "$BENCH" compare "$T/all.json" "$T/other.json" > "$T/mixed.txt" 2>&1; is "a quick run against a full one: refused" "$? $(grep -c "can't be compared" "$T/mixed.txt")" "2 1"
$RUN "$BENCH" compare --anyway "$T/all.json" "$T/other.json" > "$T/mixed.txt" 2>&1; is "  and with --anyway it's said" "$? $(grep -c '^! Quick runs and full ones' "$T/mixed.txt")" "0 1"
sed 's/"version":"1.1"/"version":"1.0"/' "$T/all.json" > "$T/old.json"
$RUN "$BENCH" compare "$T/all.json" "$T/old.json" > "$T/mixed.txt" 2>&1; is "two versions of g4-bench: refused" "$? $(grep -c "two versions" "$T/mixed.txt")" "2 1"

if [ -n "${SAN:-}" ]; then
	$RUN "$SAN" run --quiet --full --rounds 1 --seconds 8 --dir "$T" --output "$T/san.json" > "$T/san.out" 2>&1
	is "every test, with the sanitizers watching" $? 0
	grep -m5 "runtime error\|AddressSanitizer" "$T/san.out" && bad "the sanitizers found something"
	json "$T/san.json" <<'P'
import json, sys
for t in json.load(open(sys.argv[1]))["tests"]:
    if t["state"] == "failed": print("      failed:", t["name"], t["why"])
P
fi
echo; [ $fails = 0 ] && echo "All right." || echo "$fails failed."
exit $((fails > 0))
