#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Benchmark's window, natively in the forge VM, on a screen of its own (Xvfb, 1024x768). It's built with the address and undefined-behaviour checks.
# A stand-in that measures nothing plays g4-bench (apps/benchmark/tests/fake-bench.py), and at the end the real one, once.
#   benchmark-app.sh build | flow | send | shots | quit          BM_DARK=1: Dark.   Pictures: BM_OUT/NAME.png.   BM_DIR, BM_DISPLAY: for a second run beside another. BM_APP: what starts the window, for a PowerPC build of it
# send: "Send this result to G4 Linux?", against a stand-in for the website (apps/benchmark/tests/fake-site.py). Nothing leaves the computer.
# Run in the VM: bin/forge run scripts/tests/benchmark-app.sh build
set -u
SRC="$(cd "$(dirname "$0")/../.." && pwd)"; T=${BM_DIR:-/var/tmp/g4-benchmark-app}; B=$T/build; BR=$HOME/work/buildroot-ppc
OUT="${BM_OUT:-$SRC/out/benchmark}"; H=$T/home; D=$B/benchmark
. "$SRC/scripts/tests/own-procs.sh"
mkdir -p $B $H/Documents $H/.config/gtk-3.0 $T/runtime $T/share/themes $T/share/icons/hicolor/128x128/apps "$OUT"; chmod 700 $T/runtime
ln -sfn "$SRC/branding/desktop/theme" $T/share/themes/G4
export DISPLAY=${BM_DISPLAY:-:257} HOME=$H XDG_CONFIG_HOME=$H/.config XDG_DATA_HOME=$H/.local/share XDG_CACHE_HOME=$T/cache XDG_RUNTIME_DIR=$T/runtime
export XDG_DATA_DIRS=$T/share:$BR/usr/share:/usr/local/share:/usr/share FONTCONFIG_FILE=$T/fonts.conf ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1
export LANG=en_NZ.UTF-8 LC_ALL=en_NZ.UTF-8 NO_AT_BRIDGE=1 GTK_OVERLAY_SCROLLING=0 TZ=Pacific/Auckland G4_BENCHMARK_NO_UNIQUE=1 GIO_USE_VFS=local
export REAL_BENCH=$D/g4-bench G4_BENCHMARK_ENGINE=$D/tests/fake-bench.py G4_BENCHMARK_MODELS=$SRC/branding/system/models.txt FAKE_LOG=$T/fake.log
unset DBUS_SESSION_BUS_ADDRESS
cat > $T/fonts.conf <<CONF
<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig><include ignore_missing="yes">/etc/fonts/fonts.conf</include><dir>$BR/usr/share/fonts/inter</dir><cachedir>$T/fccache</cachedir></fontconfig>
CONF
# (a program that isn't running has an empty .pid file)
alive() { [ -s $T/$1.pid ] && kill -0 "$(cat $T/$1.pid)" 2>/dev/null; }
halt() { alive $1 && group_stop "$(cat $T/$1.pid)"; : > $T/$1.pid; }
# (never type into, or photograph, a screen that isn't ours)
ours() { alive xvfb && tr '\0' ' ' < /proc/$(cat $T/xvfb.pid)/cmdline | grep -q "^Xvfb $DISPLAY "; }
screen() {
	local dark=${BM_DARK:-0}
	printf '[Settings]\ngtk-theme-name = G4\ngtk-icon-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\ngtk-shell-shows-menubar = true\ngtk-shell-shows-app-menu = true\n' > $H/.config/gtk-3.0/settings.ini
	[ $dark = 1 ] && printf 'gtk-application-prefer-dark-theme = true\n' >> $H/.config/gtk-3.0/settings.ini
	if ! ours; then
		[ -e /tmp/.X11-unix/X${DISPLAY#:} ] && { echo "display $DISPLAY is someone else's"; exit 1; }
		setsid Xvfb $DISPLAY -screen 0 1024x768x24 -noreset -nolisten tcp > $T/xvfb.log 2>&1 < /dev/null & echo $! > $T/xvfb.pid
		for i in $(seq 40); do sleep 0.5; xprop -root > /dev/null 2>&1 && break; done; ours || { echo "display $DISPLAY didn't start"; exit 1; }
	fi
	halt wm
	if [ $dark = 1 ]; then xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "dark accent=#0a84ff"; else xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "light accent=#007aff"; fi
	xsetroot -solid '#6d8296' 2>/dev/null
	setsid $B/wm/g4-wm > $T/wm.log 2>&1 < /dev/null & echo $! > $T/wm.pid; sleep 1
}
# app STEPS [ARGS]: started, and its steps gone through (or it's still at one: a question on the screen)
app() {
	local s="$1"; shift; halt app; : > $T/app.log; : > $T/fake.log
	G4_BENCHMARK_TEST="$s" setsid ${BM_APP:-$D/g4-benchmark} "$@" > $T/app.log 2>&1 < /dev/null & echo $! > $T/app.pid
	[ -n "${NOWAIT:-}" ] || for i in $(seq ${WAIT:-240}); do grep -qsx "test: done" $T/app.log && break; alive app || break; sleep 0.5; done; sleep 1
}
shot() { ours && $T/vmshot "$OUT/$1${2:-}.png" > /dev/null && echo "      $OUT/$1${2:-}.png"; }
F=0; ok() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1"; F=1; tail -n 5 $T/app.log | cut -c1-200; fi; }
clean() { ! grep -q "WARNING\|CRITICAL\|runtime error\|AddressSanitizer" $T/app.log; }
fake() { sed -n 1p $T/fake.log; }				# its process
# every page must fit the 12-inch's screen, with the panel and the Dock
fits() { local w; w=$(xdotool search --onlyvisible --class g4-benchmark 2>/dev/null | tail -n 1); eval "$(xdotool getwindowgeometry --shell "$w" 2>/dev/null)"; echo "      the window: ${WIDTH:-?} x ${HEIGHT:-?}"; [ "${WIDTH:-9999}" -le 800 ] && [ "${HEIGHT:-9999}" -le 640 ]; }
gone() { local i; for i in $(seq 40); do kill -0 "$1" 2>/dev/null || return 0; sleep 0.25; done; return 1; }
question() { [ "$(xdotool search --onlyvisible --class g4-benchmark 2>/dev/null | wc -l)" -ge 2 ]; }
LAST=$H/.local/share/g4linux/benchmark/last.json
fresh() { rm -f "${LAST:?}"; }
case "${1:-}" in
build)
	rsync -a --delete "$SRC/apps/benchmark" "$SRC/apps/wm" $B/
	make -s -C $D clean; make -s -C $D g4-bench 2>&1 | tail -20
	make -s -C $D g4-benchmark CFLAGS="${BM_CFLAGS:--O1 -g -fsanitize=address,undefined}" 2>&1 | tail -20
	make -s -C $B/wm clean; make -s -C $B/wm CFLAGS=-O1 2>&1 | grep -E 'error' | head
	cp "$SRC/apps/benchmark/g4-benchmark.png" $T/share/icons/hicolor/128x128/apps/
	gcc -O1 -o $T/vmshot "$SRC/scripts/tests/vmshot.c" $(pkg-config --cflags --libs gtk+-3.0); ls $D/g4-bench $D/g4-benchmark $B/wm/g4-wm ;;
flow)
	screen; fresh
	FAKE_MS=20 app "do=quick,page=result,answer=not,save=$H/Documents/one.json"
	ok "a quick test ends with its result" 'grep -q "^test: page=result$" $T/app.log && clean'
	ok "  kept, and saved the same" '[ -s "$LAST" ] && cmp -s "$LAST" $H/Documents/one.json && [ ! -e "$LAST.new" ]'
	ok "  g4-bench has ended" 'gone $(fake)'
	# 294 measurements in 6 s and more: the window may draw at the start and every 4 s, and answers all others at once
	s=$(awk 'NR > 1 && $1 > 40' $T/fake.log | wc -l); n=$(($(wc -l < $T/fake.log) - 1)); ok "  it drew a few times only: $s of $n answers took longer than 40 ms" '[ $n = 296 ] && [ $s -le 6 ]'
	FAKE_MS=30 app "do=quick,done=20,do=stop,page=start"; ok "stopped: back at the start, nothing kept of it" 'clean && grep -q "^test: page=start$" $T/app.log && cmp -s "$LAST" $H/Documents/one.json && [ ! -e "$LAST.new" ] && gone $(fake)'
	FAKE_MS=30 NOWAIT=1 app "do=quick,done=20,do=close"; for i in $(seq 60); do alive app || break; sleep 0.5; done
	ok "the window closed half way: both have ended" '! alive app && gone $(fake) && [ ! -e "$LAST.new" ] && clean'
	FAKE_MS=30 NOWAIT=1 app "do=quick"; for i in $(seq 40); do [ "$(wc -l < $T/fake.log)" -gt 20 ] && break; sleep 0.5; done
	kill -9 "$(cat $T/app.pid)"; ok "the window killed: g4-bench ends too" 'gone $(fake)'
	FAKE_DIE=30 WAIT=24 app "do=quick,page=start"; ok "g4-bench ends badly: it says so" question; shot failed
	xdotool key Return; sleep 1; ok "  and is back at the start" 'alive app && clean && cmp -s "$LAST" $H/Documents/one.json'
	FAKE_MS=1 FAKE_SEED=2 FAKE_SPEED="disk.=1.5,kernel.exec=0.8" app "do=quick,page=result,answer=not,compare=$H/Documents/one.json,page=compare,do=every,do=every,do=back,page=result"
	ok "  the window fits the screen" fits
	ok "compared with the saved one" 'clean && grep -q "^test: page=compare$" $T/app.log'
	ok "  g4-bench's own judgement: the disk's three faster, one slower" '"$REAL_BENCH" compare --json $H/Documents/one.json "$LAST" | python3 -c "
import json,sys; j=json.load(sys.stdin); f={t[\"name\"] for t in j[\"tests\"] if t[\"verdict\"]==\"faster\"}; s={t[\"name\"] for t in j[\"tests\"] if t[\"verdict\"]==\"slower\"}
assert f=={\"disk.read\",\"disk.write\",\"disk.read.random\"} and s=={\"kernel.exec\"},(f,s)"'
	FAKE_MS=1 app "do=full,page=result,answer=not,do=every"; ok "with every test of a full one, it still fits" fits; cp "$LAST" $H/Documents/full.json; ok "a full test, and every test of it" 'clean && [ $(python3 -c "import json;print(len(json.load(open(\"$LAST\"))[\"tests\"]))") -gt 180 ]'
	WAIT=16 app "open=$H/Documents/one.json,compare=$H/Documents/full.json"; ok "a quick one against a full one: refused, and why" 'question && clean'; shot refused; xdotool key Return; sleep 1
	sed 's/"name": "made up", "version": "0.1"/"name": "made up", "version": "older"/' $H/Documents/one.json > $H/Documents/older.json
	WAIT=16 app "open=$H/Documents/one.json,compare=$H/Documents/older.json"; ok "one of another version: refused, and why" 'question && clean && ! cmp -s $H/Documents/one.json $H/Documents/older.json'; xdotool key Return; sleep 1
	printf '{"format":"else"}' > $H/Documents/not.json; printf '{"a":[1,' > $H/Documents/broken.json; head -c 3000 "$LAST" > $H/Documents/half.json; : > $H/Documents/empty.json
	for f in not broken half empty missing; do WAIT=10 app "open=$H/Documents/$f.json"; ok "a file that's no result ($f): it says so" 'question && clean'; done; xdotool key Return; sleep 1
	app "page=result" $H/Documents/one.json; ok "opened with a file: its result" 'clean && grep -q "^test: page=result$" $T/app.log'
	app "page=result,words" $H/Documents/one.json
	ok "the clock as About This Mac writes it: the top speed" 'clean && grep -qx "words: PowerBook G4 (15-inch, Early 2005), 1.5 GHz" $T/app.log && ! grep -q "full speed all the time" $T/app.log'
	python3 -c "import json,sys; j=json.load(open(sys.argv[1])); j['mac']={'model':'PowerBook6,2','pvr':'80020101','clock_mhz':765,'clock_measured_mhz':984.065}
for t in j['tests']:
    for r in t['rounds']: r['mhz']=[984.0,984.065]
json.dump(j,open(sys.argv[2],'w'))" $H/Documents/one.json $H/Documents/before.json
	app "page=result,words" $H/Documents/before.json
	ok "  and from a result that doesn't say it" 'clean && grep -qx "words: PowerBook G4 (12-inch, Late 2003), 1 GHz" $T/app.log && ! grep -q "full speed all the time" $T/app.log'
	FAKE_MHZ=749 app "do=quick,page=result,answer=not,words,save=$H/Documents/saving.json,compare=$H/Documents/one.json,page=compare,words"
	ok "a Mac that saved power all the time: it says so" 'clean && grep -q "^words: The processor didn’t run at its full speed all the time" $T/app.log && grep -qx "words: PowerBook G4 (15-inch, Early 2005), 1.5 GHz" $T/app.log'
	ok "  and beside one that didn't" 'grep -qx "words: The processor ran at 1.5 GHz before, and at 749 MHz after. That alone changes the numbers." $T/app.log'
	G4_BENCHMARK_ENGINE=$REAL_BENCH WAIT=900 app "do=quick,page=result"; ok "the real g4-bench, a quick test" 'clean && grep -q "^test: page=result$" $T/app.log'
	ok "  as the format says" 'python3 -c "import json,jsonschema,sys; j=json.load(open(sys.argv[1])); jsonschema.validate(j,json.load(open(sys.argv[2]))); assert len(j[\"tests\"])==49 and j[\"run\"][\"finished\"]" "$LAST" "$SRC/apps/benchmark/schema/g4-bench-1.schema.json"'
	halt app; [ $F = 0 ] && echo "all ok"; exit $F ;;
send)
	screen; fresh; S=$T/site; SENT=$H/.local/share/g4linux/benchmark/sent.txt
	halt site; mkdir -p "$S"; find "$S" -type f -delete; : > "$S/asked"; find $H/.local/share/g4linux/benchmark -name sent.txt -delete
	setsid $D/tests/fake-site.py "$S" > $T/site.log 2>&1 < /dev/null & echo $! > $T/site.pid; for i in $(seq 40); do [ -s "$S/port" ] && break; sleep 0.25; done
	export G4_HELP_BASE=http://127.0.0.1:$(cat "$S/port")/api/help FAKE_MS=2
	came() { wc -l < "$S/asked"; }				# how often anybody asked the website for anything
	open_q() { grep -q "^test: answer=wait$" $T/app.log; }	# the question came, and could be answered
	app "do=quick,page=result,answer=wait"; ok "after a run it asks, and the website hasn't heard a thing" 'question && open_q && clean && [ $(came) = 0 ]'; shot ask
	xdotool key Return; sleep 1; ok "Return: not sent, and the question is gone" '! question && alive app && [ $(came) = 0 ]'
	app "do=quick,page=result,answer=wait"; xdotool key Escape; sleep 1; ok "Esc: the same" 'open_q && ! question && alive app && [ $(came) = 0 ]'
	app "do=quick,page=result,answer=focus"; xdotool key Return; sleep 1; ok "Return with the keyboard on Send: the same" 'grep -q "^test: answer=focus$" $T/app.log && ! question && [ $(came) = 0 ]'
	app "do=quick,page=result,answer=wait,do=quit"; for i in $(seq 20); do alive app || break; sleep 0.5; done; ok "Quit, with the question open: the same" 'open_q && ! alive app && [ $(came) = 0 ] && clean'
	app "do=quick,page=result,answer=not,do=quick,page=measure,page=result,answer=wait"; ok "it asks after the next run too" 'question && open_q && [ $(came) = 0 ] && clean'
	FAKE_MS=30 app "do=quick,done=20,do=stop,page=start"; ok "not after a run that was stopped" '! question && clean && [ $(came) = 0 ]'
	FAKE_HALF=1 app "do=quick,page=result"; sleep 2; ok "nor after one that says so itself" '! question && clean && [ $(came) = 0 ]'
	FAKE_SEED=3 app "do=quick,page=result,answer=not,save=$H/Documents/later.json"
	app "page=result,open=$H/Documents/later.json,do=every,do=every" $H/Documents/later.json; sleep 2; ok "nor when a result is opened" '! question && clean && [ $(came) = 0 ]'
	app "page=result,do=send,answer=show,answer=$T/shown.txt" $H/Documents/later.json; ok "from the menu: it asks, and shows all of it" 'clean && [ -s $T/shown.txt ] && [ $(came) = 0 ]'; shot shown
	xdotool key Escape; sleep 1; ok "  Esc goes back to the question" 'question && [ $(came) = 0 ]'
	app "page=result,do=send,answer=show,answer=$T/shown.txt,answer=send,sent,words,said" $H/Documents/later.json; shot thanks
	ok "Send: what was shown is what came, byte for byte" 'clean && [ $(came) = 1 ] && cmp -s $T/shown.txt "$S/1" && "$D/g4-bench-send" --text $H/Documents/later.json 2>/dev/null | grep -qx B-2026-12-25-0a1b2c3d'
	ok "  to one address, with nothing of this computer in the request" 'grep -q "^POST /api/help/benchmarks " "$S/asked" && ! grep -qi "$(hostname)\|$(id -un)" "$S/asked" "$S/1"'
	app "page=result,do=send,sent,words,said" $H/Documents/later.json; grep "^words: This result was sent before" $T/app.log; ok "again: it was sent before, and isn't twice" 'question && [ $(came) = 1 ] && clean'; shot before; xdotool key Return
	# (each with a result of its own: the numbers of those that were sent are kept)
	for i in 4 5; do FAKE_SEED=$i app "do=quick,page=result,answer=not,save=$H/Documents/r$i.json"; done
	G4_HELP_BASE=http://127.0.0.1:1/api/help app "page=result,do=send,answer=send,sent,words,said" $H/Documents/r4.json
	ok "no network: it says so, and that nothing is lost" 'clean && grep -q "^words: The result wasn’t sent" $T/app.log && grep -q "^words: G4 Linux’s website can’t be reached. Is this Mac online" $T/app.log && [ -s $H/Documents/r4.json ]'; shot offline
	xdotool key Return; sleep 1; ok "  and is back at the result" '! question && alive app'
	said() { echo "$1" > "$S/answer"; app "page=result,do=send,answer=send,sent,words,said" $H/Documents/r4.json; clean && grep -q "^words: The result wasn’t sent" $T/app.log && grep -q "$2" $T/app.log; }
	ok "too many at once (429)" 'said 429 "try again in an hour"'
	ok "refused (400): with the website's reason" 'said 400 "its day isn.t right"'
	n=$(came); ok "another address (308): said, and not followed" 'said 308 "probably wrong" && [ $(($(came) - n)) = 1 ] && ! grep -q elsewhere "$S/asked"'
	ok "nonsense for an answer" 'said nonsense "can.t be read"'
	ok "the line cut" 'said nothing "can’t be reached"'
	n=$(came); echo slow > "$S/answer"; NOWAIT=1 app "page=result,do=send,answer=send,sent,words,said" $H/Documents/r5.json; for i in $(seq 240); do [ $(came) -gt $n ] && break; sleep .25; done; shot sending; xdotool key Escape; sleep .3
	ok "while it's being sent Esc changes nothing" '! grep -q "^test: sent" $T/app.log && question'; for i in $(seq 60); do grep -qx "test: done" $T/app.log && break; sleep .5; done
	ok "  and then it says thank you" 'question && clean && grep -q "^words: Thank you for sending the result" $T/app.log && [ "$(wc -l < "$SENT")" = 2 ]'
	echo ok > "$S/answer"; app "page=result,do=send,answer=send,sent,words,said" $H/Documents/r4.json; ok "what couldn't be sent can be later" 'clean && grep -q "^words: Thank you for sending the result" $T/app.log && grep -q "B-2026-12-25-0a1b2c3d" $T/app.log'
	ok "  the window fits the screen with it" fits
	halt app; halt site; [ $F = 0 ] && echo "all ok"; exit $F ;;
shots)
	s=; [ "${BM_DARK:-0}" = 1 ] && s=-dark
	screen; fresh; export FAKE_MS=1 FAKE_MODEL=PowerBook5,6
	app ""; shot start $s
	FAKE_MS=40 NOWAIT=1 app "do=quick"; sleep 9; shot measure $s
	FAKE_DATE=2026-12-23T01:14:06Z FAKE_SPEED="disk.=0.62,cpu.vec.=1.28,cpu.=1.31,mem.=1.12,kernel.=1.22" app "do=quick,page=result,answer=not,save=$H/Documents/one.json"; shot result $s
	app "open=$H/Documents/one.json,scroll=700"; shot result-2 $s
	FAKE_BUSY=0.12 FAKE_POWER=battery FAKE_SPEED="libc.=2.6" app "do=quick,page=result,answer=not"; shot busy $s
	FAKE_SEED=2 FAKE_SPEED="disk.=1.5,cpu.vec.=1.28,cpu.=1.31,mem.=1.12,libc.memcpy=3.9,kernel.exec=1.1,kernel.=1.22" app "do=quick,page=result,answer=not,compare=$H/Documents/one.json,page=compare"; shot compare $s
	FAKE_MHZ=749 FAKE_SPEED="cpu.=0.66,mem.=0.9" app "do=quick,page=result,answer=not"; shot saving $s; app "page=result,compare=$H/Documents/one.json,page=compare" "$LAST"; shot saving-compare $s
	FAKE_DATE=2026-12-23T01:15:52Z app "do=full,page=result,answer=not,do=every,scroll=1500"; shot every $s; halt app ;;
quit) for p in app site wm xvfb; do halt $p; done ;;
*) sed -n 3,9p "$0"; exit 2 ;;
esac
