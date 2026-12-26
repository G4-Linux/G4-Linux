#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Getting in at the log-in window, by keys and by mouse, in the forge VM: the right password; a wrong one, then
# the right one; and the buttons at the foot reached by Tab or Down, then a click in a field or beside it: the
# password typed next must log in, and never press Shut Down with its first space.
# The window itself (g4-login --g4-dm, under the memory checker) on a screen of its own; a stand-in answers
# for g4-dm, and the accounts are made up. Nothing of the VM's is asked or changed.
#   scripts/tests/login-keys.sh [SHELLDIR]      (default shell; an older copy, to see it fail)
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
cd "$(dirname "$0")/../.." || exit 2
SRC=$(realpath "${1:-shell}"); T=$(mktemp -d /var/tmp/login-keys.XXXXXX); X=; W=; fail=0
trap '[ -n "$W" ] && kill $W 2>/dev/null; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf --one-file-system "$T"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
cp -r "$SRC" $T/shell; mkdir -m 700 $T/run
# The accounts: PEOPLE's (a passwd file), not the VM's.
cat > $T/people.c <<'C'
#define _GNU_SOURCE
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
static FILE *f;
void endpwent(void) { if (f) fclose(f); f = NULL; }
void setpwent(void) { endpwent(); f = fopen(getenv("PEOPLE"), "re"); }
struct passwd *getpwent(void) { return f ? fgetpwent(f) : NULL; }
C
printf 'root:x:0:0:root:/root:/bin/bash\nada:x:1000:1000:Ada:/nowhere:/bin/bash\n' > $T/one
printf 'root:x:0:0:root:/root:/bin/bash\nada:x:1000:1000:Ada:/nowhere:/bin/bash\nbo:x:1001:1001:Bo:/nowhere:/bin/bash\n' > $T/two
# g4-dm's side of the window's socket: what comes, in a word; a wrong password is said so (SIGUSR1), the right one ends it.
cat > $T/dm.py <<'P'
import signal, socket, subprocess, sys
a, b = socket.socketpair()
p = subprocess.Popen([sys.argv[1], "--g4-dm", "-f%d" % b.fileno()], pass_fds=[b.fileno()])
b.close()
signal.signal(signal.SIGTERM, lambda *_: (p.terminate(), p.wait(), sys.exit()))
def take(n):
    d = b""
    while len(d) < n:
        c = a.recv(n - len(d))
        if not c:
            print("gone", flush=True); p.wait(); sys.exit()
        d += c
    return d
def text(): return take(take(1)[0]).decode()
while True:
    name, word, code = text(), text(), take(1)[0]
    text(); take(1)
    if code == 1 and word == sys.argv[2]:
        print("in:", name, flush=True); break
    if code == 1:
        print("wrong:", name, len(word), flush=True); p.send_signal(signal.SIGUSR1)
    else:
        print({5: "Sleep", 2: "Restart", 3: "Shut Down"}.get(code, code), flush=True)
        if code != 5: break
p.terminate(); p.wait()
P
gcc -c -o $T/people.o $T/people.c && make -C $T/shell clean > /dev/null 2>&1
make -C $T/shell CFLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -DMEM_SLEEP='\"$T/mem_sleep\"'" LDFLAGS="-fsanitize=address,undefined $T/people.o" g4-login > $T/build.log 2>&1 || { grep -m5 -iE 'error|undefined' $T/build.log; exit 2; }
Xvfb -displayfd 5 -screen 0 1024x768x24 -noreset -nolisten tcp 5> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .1; done
export DISPLAY=:$(cat $T/display) HOME=$T XDG_RUNTIME_DIR=$T/run LANG=C.UTF-8 GSETTINGS_BACKEND=memory DBUS_SESSION_BUS_ADDRESS=disabled: ASAN_OPTIONS=detect_leaks=0
echo "s2idle [deep]" > $T/mem_sleep       # (a Mac that can sleep, whatever the VM can)
word='two words'                         # (with a space: what pressed the button)
key() { local k; for k; do xdotool key "$k"; sleep .15; done; }
write() { xdotool type --delay 60 "$1"; sleep .2; }
at() { xdotool mousemove $1 $2 click 1; sleep .3; }
# Where things are at 1024x768 (g4-login.c): the password's field, the name's over it (Other…), the arrow in the field,
# the empty wall; Sleep, Restart, Shut Down and Other… along the bottom with one account.
field() { at 450 407; }; name() { at 450 407; }; second() { at 450 443; }; arrow() { at 598 407; }; wall() { at 800 250; }; sleep_button() { at 368 682; }
says() { local i; for i in $(seq 50); do [ "$(wc -l < $T/said)" -ge "$1" ] && break; sleep .2; done; sleep .9; }    # (the shake of the head over)
try() {   # WHAT, ACCOUNTS, WANTED, then the steps
	PEOPLE=$T/$2 python3 $T/dm.py $T/shell/g4-login "$word" > $T/said 2> $T/err & W=$!
	local i; for i in $(seq 150); do grep -q 'g4-login: shown' $T/err && break; sleep .2; done; sleep 1.5
	local what=$1 want=$3; shift 3; local step; for step; do eval "$step"; done
	for i in $(seq 25); do kill -0 $W 2>/dev/null || break; sleep .2; done
	[ -n "$KEEP" ] && import -window root "$KEEP/$(tr -cd 'a-zA-Z' <<< "$what").png"
	kill $W 2>/dev/null; wait $W 2>/dev/null; W=
	ok "$what" "$(paste -sd, $T/said | sed 's/,/, /g')" "$want"
	grep -m2 -E 'ERROR: AddressSanitizer|runtime error' $T/err && fail=1
}
echo "== The ordinary way in"
try "the right password" one "in: ada" "write '$word'" "key Return"
try "a wrong one, then the right one" one "wrong: ada 4, in: ada" "write nope" "key Return" "says 1" "write '$word'" "key Return"
try "the arrow in the field, clicked" one "in: ada" "write '$word'" arrow
try "two accounts: the second chosen by keys" two "in: bo" "key Right Return" "write '$word'" "key Return"
try "Other…: a name, then the password" one "in: cy" "key shift+Tab Return" "write cy" "key Return" "write '$word'" "key Return"
echo "== The buttons, by keys"
try "Tab, Tab, Return: Restart" one "Restart" "key Tab Tab Return"
try "Sleep by its key, then the password" one "Sleep, in: ada" "key Down space" "write '$word'" "key Return"
echo "== A button chosen, then a click"
try "Tab to Shut Down, a click in the field" one "in: ada" "key Tab Tab Tab" field "write '$word'" "key Return"
try "part of it typed, Down, a click in the field, the rest" one "in: ada" "write 'two '" "key Down" field "key End" "write words" "key Return"
try "Down, a click beside the field" one "in: ada" "key Down" wall "write '$word'" "key Return"
try "a wrong one sent by the arrow with a button chosen, then the right one" one "wrong: ada 4, in: ada" "write nope" "key Down" arrow "says 1" "write '$word'" "key Return"
try "Sleep pressed by the mouse with Restart chosen" one "Sleep, in: ada" "key Down Right" sleep_button "says 1" "write '$word'" "key Return"
try "Other…: a click back in the name, and in the password" one "in: cy" "key shift+Tab Return" "key Down" name "write cy" "key Down" second "write '$word'" "key Return"
try "two accounts: Cancel chosen, a click in the field" two "in: ada" "key Return" "key Tab" field "write '$word'" "key Return"
echo "== A Mac that can't sleep"
echo "[s2idle]" > $T/mem_sleep
try "no Sleep: the first button is Restart" one "Restart" "key Down space"
rm $T/mem_sleep
try "...nor where the kernel says nothing of sleep" one "Restart" "key Down space"
[ $fail = 0 ] && echo "LOGIN KEYS: passed" || echo "LOGIN KEYS: FAILED"
exit $fail
