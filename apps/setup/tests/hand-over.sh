#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: hand-over.sh. After the Setup Assistant's last page the boot screen comes in front again before its X server
# ends, so no text console shows until the login manager's X server is there; and whatever the boot screen does, the first
# start goes on. g4-setup-session itself is run, with every path moved into a folder of the test's own. The X server, the
# assistant, the boot screen and the console in front are stand-ins; xinit is one too, and ends what is left of its client's
# process group, then the server, as the real one does.
set -u; SRC=$(cd "$(dirname "$0")/.." && pwd); ROOT=$(cd "$SRC/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"
own_folder handover; trap 'own_end' EXIT
S=${SESSION:-$SRC/g4-setup-session}
mkdir -p "$T/bin" "$T/run"
sed -e "s|/etc/g4linux/setup-pending|$T/pending|g; s|/etc/profile\.env|$T/profile.env|g; s|/var/log/|$T/|g; s|/usr/libexec/g4linux/g4-setup-assistant|$T/bin/assistant|g" \
	-e "s|/usr/libexec/g4linux/g4-setup-session|$T/session|g; s|/usr/bin/g4-splash|$T/bin/g4-splash|g; s|/usr/bin/X |$T/bin/X |g; s|/run/|$T/run/|g" \
	-e "s|/sys/class/tty/tty0/active|$T/front|g; s|/dev/console|$T/console|g" "$S" > "$T/session"
chmod 755 "$T/session"
left=$(sed 's/#.*//' "$T/session" | grep -oE '(^|[^a-zA-Z0-9_.])/(etc|run|var|sys|proc|usr|dev|home|root)/?[a-zA-Z0-9/._-]*' | sed 's/^[^/]*//' | grep -v "^$T\|^/var/tmp/handover\|^/dev/null$\|^/dev/urandom$\|^/usr/share/fonts/misc/$\|^/root$" | sort -u)
[ -z "$left" ] || { echo "g4-setup-session has a path this test doesn't move: $left"; exit 2; }

cat > "$T/bin/xinit" <<'IN'
#!/usr/bin/env python3
import os, signal, subprocess, sys, time
T = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
def say(s): open(T + "/seen", "a").write(s + "\n")
a = sys.argv[1:]; cut = a.index("--"); open(T + "/front", "w").write("tty7\n")
server = subprocess.Popen(a[cut + 1:], preexec_fn=os.setpgrp); client = subprocess.Popen(a[:cut], preexec_fn=os.setpgrp)
client.wait(); say("the client is through")
try: os.killpg(client.pid, signal.SIGHUP)
except ProcessLookupError: pass
time.sleep(.2)
# (a server whose console is in front when it ends goes back to the one it came from: the text)
if open(T + "/front").read() == "tty7\n": open(T + "/front", "w").write("tty1\n"); say("the text console is in front")
server.terminate(); server.wait()
IN
printf '#!/bin/sh\nexec sleep 60\n' > "$T/bin/X"
# the assistant: as told in "do", a word for each time it runs: made, fails, dies-after (the account is there, then it crashes)
cat > "$T/bin/assistant" <<'IN'
#!/bin/sh
T=${0%/bin/*}; read -r now rest < "$T/do"; echo "$rest" > "$T/do"; echo "the assistant ($now) $*" >> "$T/seen"
case $now in made) rm "$T/pending" ;; dies-after) rm "$T/pending"; kill -SEGV $$ ;; *) exit 1 ;; esac
IN
# the boot screen: as told in "splash"; good: in front after 0.6 seconds, and there until something else is; stuck: from its first picture on
cat > "$T/bin/a-splash" <<'IN'
#!/bin/sh
T=${0%/bin/*}; read -r how < "$T/splash"
if [ "$*" = --still ]; then echo "its picture is drawn" >> "$T/seen"; [ $how = stuck ] || exit 0; fi
[ $how = stuck ] || echo "the boot screen starts (${RC_SVCNAME:+the service's name is $RC_SVCNAME, }$how)" >> "$T/seen"
case $how in
good) sleep 0.6; echo tty8 > "$T/front"; echo "the boot screen is in front" >> "$T/seen"; i=0; while [ "$(cat "$T/front")" = tty8 ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done ;;
no) exit 0 ;;
dies) sleep 0.3; kill -KILL $$ ;;
stuck) i=0; while [ ! -e "$T/enough" ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i + 1)); done ;;
esac
IN
chmod 755 "$T"/bin/*
# go WHAT-THE-ASSISTANT-DOES HOW-THE-BOOT-SCREEN-IS: seen (what happened, in order), time (tenths of a second), said (on the terminal)
go() {
	rm -f "$T"/{seen,front,console,enough,g4-setup-assistant.log} "$T/run/g4-splash.pid"; echo "$1" > "$T/do"; echo "$2" > "$T/splash"; : > "$T/seen"; echo tty1 > "$T/front"
	if [ "$2" = none ]; then rm -f "$T/bin/g4-splash"; else cp "$T/bin/a-splash" "$T/bin/g4-splash"; fi
	[ "$1" = nothing ] || : > "$T/pending"
	local t; t=$(date +%s%N); said=$(PATH=$T/bin:$PATH sh "$T/session" 2>&1 < /dev/null); time=$((($(date +%s%N) - t) / 100000000)); seen=$(paste -sd'|' "$T/seen")
	: > "$T/enough"; pid=$(cat "$T/run/g4-splash.pid" 2>/dev/null)
}
A="the assistant (made) --system"; S="its picture is drawn|the boot screen starts"; TEXT="the client is through|the text console is in front"
within() { [ "$time" -ge "$1" ] && [ "$time" -le "$2" ] && echo yes || echo "no: $time tenths of a second"; }
go made good
ok "the account made: the boot screen is in front before the X server ends" "$seen" "$A|$S (good)|the boot screen is in front|the client is through"
ok "...and is still there afterwards, by the number the shutdown looks for" "$([ -n "$pid" ] && kill -0 "$pid" 2>/dev/null && tr '\0' ' ' < "/proc/$pid/cmdline" | grep -o 'g4-splash')" "g4-splash"
ok "...nothing is said on the console" "$said$(cat "$T/console" 2>/dev/null)" ""
echo tty7 > "$T/front"
go made none;  ok "no boot screen on this Mac: as it was" "$seen" "$A|$TEXT"; ok "...with no wait" "$(within 0 12)" yes
go made no;    ok "a start in text (the boot screen ends by itself): as it was" "$seen" "$A|$S (no)|$TEXT"; ok "...with no wait to speak of" "$(within 0 15)" yes
go made dies;  ok "the boot screen dies: it goes on" "$seen" "$A|$S (dies)|$TEXT"; ok "...as soon as that happens" "$(within 0 18)" yes
go made stuck; ok "the boot screen never comes in front: it goes on" "$seen" "$A|its picture is drawn|$TEXT"; ok "...after some three seconds" "$(within 30 80)" yes
go "fails made" good
ok "the assistant stops early: it starts again, and no boot screen until the account is made" "$seen" "the assistant (fails) --system|$TEXT|$A|$S (good)|the boot screen is in front|the client is through"
echo tty7 > "$T/front"
go "fails fails fails made" good
ok "three times: no boot screen, and no fourth" "$seen" "the assistant (fails) --system|$TEXT|the assistant (fails) --system|$TEXT|the assistant (fails) --system|$TEXT"
ok "...the console says how to carry on" "$(cut -d' ' -f1-5 "$T/console")" "The Setup Assistant didn't finish"
rm -f "$T/pending"
go dies-after good
ok "it crashes with the account made: the boot screen all the same" "$seen" "the assistant (dies-after) --system|$S (good)|the boot screen is in front|the client is through"
echo tty7 > "$T/front"
go nothing good; ok "nothing to set up: nothing is started" "$seen" ""
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
