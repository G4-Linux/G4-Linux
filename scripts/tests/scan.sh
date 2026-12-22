#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Scan, built with the address and undefined behaviour sanitizers and tried. First its parts (scanners' XML, pages, PDFs),
# then what it makes of a scanner's answers, from apps/scan/tests/scanner.py: a good one, a busy one, and ones that never
# answer, never stop, or send what isn't a page. Then the program on a screen of its own: found by a pretend Avahi, part
# of the glass, a feeder, several pages, stopped, a scanner that hangs up, a full disk. In the forge VM:
#   bin/forge run scripts/tests/scan.sh [parts|app]            (both; about five minutes)
#   SHOTS=FOLDER   keeps pictures of the window, light and dark      KEEP=1   keeps the folder it worked in
set -u
. "$(dirname "$0")/own-screen.sh"
what=${1:-both}
own_folder scan-test; trap own_end EXIT
F="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
export ASAN_OPTIONS=detect_leaks=0:abort_on_error=0 UBSAN_OPTIONS=print_stacktrace=1
cp -r "$OWN_ROOT/apps/scan" "$T/scan"; cd "$T/scan" || exit 2; make -s clean
nice make -s -j2 CFLAGS="$F" LDFLAGS="-fsanitize=address,undefined" all tests/check > "$T/build.log" 2>&1 || { tail -20 "$T/build.log"; exit 2; }
grep -E 'warning|error' "$T/build.log"
fault() { grep -m1 'runtime error\|ERROR: AddressSanitizer' "$1"; }
# scanner QUIRK [--avahi]: the stand-in, its port in $port and its log in $T/scanner.log
scanner() {
	: > "$T/scanner.log"; rm -f "$T/port"
	python3 -I "$T/scan/tests/scanner.py" 0 "$T/scanner.log" ${2:-} --quirk "$1" > "$T/port" 2> "$T/scanner.err" & SP=$!
	for i in $(seq 200); do [ -s "$T/port" ] && break; sleep .1; done; port=$(head -1 "$T/port")
	[ -z "${2:-}" ] || for i in $(seq 200); do grep -q '^AVAHI here' "$T/scanner.log" && break; sleep .1; done
}
# (what went wrong in the stand-in itself; that Scan hung up isn't)
scanner_end() { kill $SP 2>/dev/null; wait $SP 2>/dev/null; grep -E '^[A-Za-z.]+(Error|Exception)' "$T/scanner.err" | grep -v 'BrokenPipe\|ConnectionReset' | head -3; }
if [ "$what" != app ]; then
	echo "== The parts"
	nice tests/check "$T/two.pdf" > "$T/parts.log" 2>&1; ok "XML, addresses, pages, PDFs" "$? $(fault "$T/parts.log")" "0 "; grep 'FAIL\|checks' "$T/parts.log" | head -12 | sed 's/^/      /'
	[ -x "$(command -v mutool)" ] && ok "the PDF, as another program reads it" "$(mutool info "$T/two.pdf" 2>&1 | sed -n 's/^Pages: //p') $(mutool draw -o /dev/null "$T/two.pdf" 2>&1 | grep -v 'ICC support' | grep -c 'error\|warning')" "2 0"
	echo "== What scanners answer"
	# answers WHAT QUIRK WANTED [feeder]
	answers() {
		scanner "$2"; local a=$SECONDS got
		got=$(timeout 100 tests/check net "http://127.0.0.1:$port/eSCL" ${4:-} 2> "$T/net.log" | tr '\n' ';'); a=$((SECONDS - a))
		ok "$1 ($a s)" "$got$(fault "$T/net.log")" "$3"; scanner_end
	}
	E="scanner Example Office 100;" A="page 850x1169 drawn;"
	answers "a page" "" "$E${A}all sent;"
	answers "three from the feeder" "" "$E$A$A${A}all sent;" feeder
	answers "a busy one" busy "$E${A}all sent;"
	answers "one that calls itself localhost" localhost "$E${A}all sent;"
	answers "a page that comes slowly" crawl "$E${A}all sent;"
	answers "no paper" empty "${E}There’s no paper in the feeder. Put the pages in, and scan again.;" feeder
	answers "one that hangs up" gone "${E}The scanner stopped answering.;"
	answers "one with a password" deny "The scanner asks for a password, which Scan can’t give yet.;"
	N="The scanner doesn’t answer. Is it on, and on the same network as this Mac?;"
	answers "one that never answers" silent "$N"
	answers "a byte a second" drip "$N"
	answers "an answer without end" endless "$N"
	answers "sent to another address" away "$N"; ok "which isn't asked" "$(grep -c elsewhere "$T/scanner.log")" 0
	answers "words that stand for words" dtd "Scan doesn’t understand what this scanner says it can do.;"
	answers "noise" garbage "${E}not a page;all sent;"
	answers "a page of four gigapixels" giant "${E}page 65500x65500 can't be drawn;all sent;"
	answers "a page of 200 MB" huge "${E}The page is too large for this Mac. Try a lower resolution.;"
	ok "nobody there" "$(timeout 60 tests/check net http://127.0.0.1:9/eSCL 2>&1)" "${N%;}"
fi
if [ "$what" != parts ]; then
	own_screen; export G4_SCAN_BUS=session
	# run NAME QUIRK STEPS [SECOND of a picture]: what the program said last, in $said
	run() {
		scanner "$2" ${AVAHI---avahi}
		G4_SCAN_STEPS=$3 timeout 90 "$T/scan/g4-scan" ${WITH:-} > "$T/$1.log" 2>&1 & local p=$!
		[ -n "${SHOTS:-}" ] && [ -n "${4:-}" ] && { own_shown Scan "$4"; own_shot "$SHOTS/$1.png"; }
		wait $p; local r=$?; said=$(grep '^scanner=' "$T/$1.log" | tail -1)
		[ $r = 0 ] && [ -z "$(fault "$T/$1.log")" ] || ok "$1 ends well" "exit $r: $(fault "$T/$1.log")" ""
		scanner_end
	}
	says() { echo "${said##*says=}"; }
	last() { local l=${said#*last=}; echo "${l%% status=*}"; }
	files() { find "$HOME/Documents" "$HOME/Pictures" -type f | wc -l; }
	pages() { mutool info "$1" 2>&1 | sed -n 's/^Pages: //p'; }
	W3=wait,wait,wait
	echo "== The program"
	AVAHI= run none "" "$W3,$W3,say,close" 3; ok "no scanner: it says so" "$(says)" "No Scanner Found"
	run page "" "$W3,scan,wait,say,close"; ok "a page: a PDF" "$(files) $(file -b --mime-type "$(last)") $(pages "$(last)")" "1 application/pdf 1"
	run part "" "$W3,overview,wait,mark590:1660:1350:880,res200,format1,scan,wait,say,$W3,close" 9
	ok "part of the glass, at 200 dots an inch: a JPEG" "$(files) $(identify -format '%m %wx%h' "$(last)")" "2 JPEG 900x586"
	run whole whole "$W3,overview,wait,mark590:1660:1350:880,res200,format1,scan,wait,say,close"
	ok "a scanner that always sends all of it: the same" "$(files) $(identify -format '%m %wx%h' "$(last)")" "3 JPEG 900x586"
	run feeder "" "$W3,input1,scan,wait,say,$W3,close" 8; ok "a feeder" "$(files) $(pages "$(last)")" "4 3"
	run several "" "$W3,several,scan,wait,scan,wait,say,$W3,save,wait,say,close" 7; ok "two, one after the other" "$(files) $(pages "$(last)")" "5 2"
	run unsaved "" "$W3,several,scan,wait,close,wait,say,$W3,ok,wait,close" 6; ok "closed with a page not saved: it asks" "$(says)" "Save the pages scanned so far? They’re lost if you don’t."
	ok "and saves it" "$(files)" 6
	run stopped "" "$W3,input1,scan,stop,$W3,say,close"; ok "stopped: the scanner is told" "$(files) $(grep -c '^DELETE' "$T/scanner.log")" "6 1"
	run away gone "$W3,scan,wait,wait,say,ok,close"; ok "a scanner that hangs up: it says so" "$(files) $(says)" "6 The scan didn’t work. The scanner stopped answering."
	run empty empty "$W3,input1,scan,wait,wait,say,$W3,ok,close" 5; ok "an empty feeder: it says so" "$(says)" "The scan didn’t work. There’s no paper in the feeder. Put the pages in, and scan again."
	WITH=--photos run photos "" "$W3,scan,wait,say,close"; ok "asked for by Photos: a picture, in Pictures" "$(dirname "$(last)") $(file -b --mime-type "$(last)")" "$HOME/Pictures image/jpeg"
	scanner "" --avahi; "$T/scan/g4-scan" > "$T/idle.log" 2>&1 & p=$!; sleep 15; n=$(own_wakes $p 10); kill $p; wait $p 2>/dev/null; scanner_end
	ok "nothing to do: it sleeps (woke $n times in ten seconds)" "$([ "$n" -le 10 ] && echo yes)" yes
	if unshare -Urm true 2>/dev/null; then
		export T W3; export -f run ok says last files pages scanner scanner_end fault own_shot own_shown
		# (a folder of 4 MB, filled; then back to being oneself, or the bus wouldn't have us)
		unshare -Urm bash -c 'mount -t tmpfs -o size=4m,mode=777 none "$HOME/Documents"; exec unshare -U --map-user='$(id -u)' --map-group='$(id -g)' bash -c "$1"' - 'FAILED=0 LOOKED=0
			dd if=/dev/zero of="$HOME/Documents/fill" bs=64k 2> /dev/null; : > "$T/full.log"
			(for i in $(seq 160); do [ "$(grep -c "^scanner=" "$T/full.log")" -ge 2 ] && break; sleep .5; done; rm "$HOME/Documents/fill") &
			room=$!; run full "" "$W3,$W3,scan,wait,wait,say,ok,wait,close,wait,ok,wait,say,ok,$W3,$W3,save,wait,say,close"; wait $room
			ok "a full disk: it says so" "$(sed -n "s/.*status=//p" "$T/full.log" | head -1)" "Not saved yet. Choose another folder, then Save. says=The scan couldn’t be saved. The disk is full."
			ok "the page is kept, also when the window is closed; then saved" "$(grep -o "kept=[0-9]*" "$T/full.log" | tr "\n" " ")$(ls "$HOME/Documents")" "kept=1 kept=1 kept=0 Scan.pdf"
			echo "$FAILED $LOOKED" > "$T/counts"'
		read -r a b < "$T/counts" && FAILED=$((FAILED + a)) LOOKED=$((LOOKED + b))
	else echo "   (no namespaces here: a full disk isn't tried)"; fi
	if [ -n "${SHOTS:-}" ]; then
		own_look dark
		AVAHI= run dark-none "" "$W3,$W3,$W3,close" 3; run dark-part "" "$W3,overview,wait,mark590:1660:1350:880,format1,$W3,$W3,close" 6
		run dark-several "" "$W3,several,scan,wait,scan,wait,$W3,$W3,save,close" 9
	fi
fi
[ $FAILED = 0 ] && echo "SCAN: passed ($LOOKED)" || echo "SCAN: $FAILED of $LOOKED FAILED"
exit $((FAILED > 0))
