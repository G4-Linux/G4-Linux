#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A Mac asked to lock while the desktop is still starting ends up locked: the lid closed, the Mac
# put to sleep, Lock Screen chosen, each before the session's lock screen (g4-lock) is there; and
# at the login window nobody waits for one. In the forge VM, as root in process numbers of its own,
# on a private Xvfb, with stand-ins for g4-session, g4-dm and the login window (only their names).
#   scripts/tests/lock-early.sh [LOCKDIR]      (default apps/lock; an older copy, to see it fail)
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
if [ "$1" != --in ]; then
	cd "$(dirname "$0")/../.." || exit 2
	exec sudo env G4_AS="$(id -u):$(id -g)" unshare --fork --pid --mount --mount-proc bash scripts/tests/lock-early.sh --in "$(realpath "${1:-apps/lock}")"
fi
T=$(mktemp -d /var/tmp/lock-early.XXXXXX); chmod 755 "$T"; fail=0; u=${G4_AS%:*} g=${G4_AS#*:}
trap 'rm -rf --one-file-system "${T:?}"' EXIT        # (its processes end with this one: process 1 of its own)
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
mkdir -p "$T"/{bin,home/.config/g4linux,run}; echo "lock-on-lid=yes" > "$T/home/.config/g4linux/lock"
cp -r "$2" "$T/lock"; chown -R "$G4_AS" "$T/home" "$T/run"; chmod 700 "$T/run"
{ make -C "$T/lock" clean; make -C "$T/lock" -j2 LIBEXECDIR="$T/lock" SAVERDIR="$T/lock/savers" g4-lock g4-lock-ui; } > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
for n in g4-session g4-login g4-lock; do cp /usr/bin/sleep "$T/bin/$n"; done; cp /bin/bash "$T/bin/g4-dm"
D=; for n in $(seq 140 189); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
Xvfb :$D -screen 0 1024x768x24 -nolisten tcp -noreset -ac > /dev/null 2>&1 & X=$!
for i in $(seq 100); do DISPLAY=:$D xset q > /dev/null 2>&1 && break; sleep 0.1; done
# (Always in the background or in brackets: it becomes the program.)
as() { exec setpriv --reuid "$u" --regid "$g" --clear-groups env -i PATH=/usr/bin:/bin HOME="$T/home" XDG_RUNTIME_DIR="$T/run" DISPLAY=:$D LANG=C.UTF-8 "$@"; }
export G4_LOCK_BIN=$T/lock/g4-lock
nap=$T/lock/g4-sleep
# (An older one takes a word it doesn't know as the reason for a real sleep: never asked that.)
lidlock() { grep -q lid-lock "$nap" && "$nap" lid-lock --lid; }
state() { (as "$T/lock/g4-lock" --status); }
# g4-dm, whose worker logs somebody in: their desktop starts, as the worker's child, once there's $T/go.
login() {
	rm -f "$T/go"; export T D u g; export -f as
	echo 'until [ -e "$T/go" ]; do sleep 0.1; done; (as "$T/bin/g4-session" 99) & wait' > "$T/worker"
	"$T/bin/g4-dm" -c '"$T/bin/g4-dm" "$T/worker" & wait' &
	sleep 0.5
}
window() { setpriv --reuid g4-greeter --clear-groups "$T/bin/g4-login" 99 & }
guest() { setpriv --reuid 65534 --regid 65534 --clear-groups "$@" & }
wishes() { pgrep -fc -- '--lid --wait'; }
locker() { as "$T/lock/g4-lock" --session > "$T/locker.log" 2>&1 & }
# What the lid's event does on a Mac that can't sleep (pbbuttonsd-event), without its fixed paths.
sed -e "s|/usr/libexec/g4-lock/g4-sleep|$nap|g; s|/usr/bin/g4-lock|$G4_LOCK_BIN|g; s|g4-sleep can;|g4-sleep never;|" "$T/lock/pbbuttonsd-event" > "$T/event"
sed -i "s|if $nap can|if false|" "$T/event"
lid() { G4_DT=$T sh "$T/event" cover-close; }
locked_soon() { local i; for i in $(seq 100); do [ "$(state)" = locked ] && break; sleep 0.1; done; state; }
reset() { local p; disown -a 2>/dev/null; for p in $(pgrep -x 'g4-lock|g4-lock-ui|g4-session|g4-dm|g4-login'); do kill -9 "$p"; done; sleep 0.3; rm -rf "$T/run/g4-lock"; (as xprop -root -remove _G4_LOCK_STATE); }

echo "1. the lid closes, the lock screen comes three seconds later"
as "$T/bin/g4-session" 99 & lid; sleep 3; ok "not locked yet: there's none" "$(state)" unlocked; locker
ok "then it locks" "$(locked_soon)" locked; reset
as "$T/bin/g4-session" 99 & G4_SLEEP_LIMIT=1 lid; sleep 5; locker
ok "a slow Mac: also when it comes later than a sleep would wait for it" "$(locked_soon)" locked; reset
as "$T/bin/g4-session" 99 & lid; sleep 1; sh "$T/event" cover-open; sleep 2; locker
ok "opened again before it was there: it still locks" "$(locked_soon)" locked; reset
as "$T/bin/g4-session" 99 & lid; locker; ok "asked for by the lid" "$(locked_soon) $(grep -c 'the lid closed: locking' "$T/locker.log")" "locked 1"; reset
as "$T/bin/g4-session" 99 & lid; sleep 5; ok "one process waits, and starts no others" "$(pgrep -fc -- '--lid --wait') $(pgrep -f 'g4-sleep lid-lock' | wc -l)" "1 0"; reset

echo "2. the lid closes while somebody is being logged in, before their session runs"
login; lid; sleep 2; touch "$T/go"; sleep 1; locker
ok "it locks" "$(locked_soon)" locked; sleep 3; ok "once, and the wish is over" "$(grep -c 'the lid closed: locking' "$T/locker.log") $(wishes)" "1 0"; reset

echo "3. the Mac is to sleep, the lock screen comes three seconds later"
as "$T/bin/g4-session" 99 & { "$nap" lock; state > "$T/then"; } & w=$!; sleep 3; ok "it waits" "$(cat "$T/then" 2>/dev/null)" ""; locker
wait $w; ok "and sleeps locked" "$(cat "$T/then")" locked; reset

echo "4. Lock Screen chosen before the session's lock screen is there"
as "$T/bin/g4-session" 99 & as "$T/lock/g4-lock" --now > /dev/null 2>&1 & ok "it locks at once" "$(locked_soon)" locked
n=$(pgrep -x g4-lock); locker; sleep 2; ok "the session's waits behind it" "$(pgrep -x g4-lock | wc -l)" 2
kill -9 $n; sleep 2; ok "and has it locked if that one is killed" "$(state)" locked; reset

echo "5. a lock screen that's only just being started"
as "$T/bin/g4-lock" 99 & p=$!; sleep 0.3; "$G4_LOCK_BIN" --lid; ok "nobody was told" $? 1
ok "and it wasn't ended by it" "$(kill -0 $p 2>/dev/null && pgrep -x g4-lock | wc -l)" 1; reset
as "$T/bin/g4-session" 99 & as "$T/bin/g4-lock" 99 & p=$!; sleep 0.3; rm -f "$T/then"; { "$nap" lock; state > "$T/then"; } & w=$!
sleep 2; ok "the Mac about to sleep waits for it" "$(cat "$T/then" 2>/dev/null)" ""; kill -9 $p 2>/dev/null; wait $p 2>/dev/null; locker
wait $w; ok "and sleeps locked" "$(cat "$T/then")" locked; reset

echo "6. at the login window"
"$T/bin/g4-dm" -c 'sleep 99; :' & window; sleep 0.5
s=$(date +%s%N); "$nap" lock; t=$((($(date +%s%N) - s) / 1000000)); ok "sleep doesn't wait" "$([ $t -lt 1500 ] && echo yes || echo "$t ms")" yes
s=$(date +%s%N); lidlock; t=$((($(date +%s%N) - s) / 1000000)); ok "nor does the lid" "$([ $t -lt 1500 ] && echo yes || echo "$t ms")" yes
reset
login; lid; sleep 3; ok "the lid closed, no login window: the wish waits" "$(wishes)" 1; window; sleep 3
ok "and ends when the login window comes" "$(wishes)" 0
kill -9 "$(pgrep -x g4-login)"; touch "$T/go"; sleep 0.5; locker; sleep 4; ok "whoever logs in later isn't locked out by it" "$(state)" unlocked; reset

echo "   what somebody else's programs can't do, whatever they're called"
login; guest env --block-signal=USR2 "$T/bin/g4-lock" 99; guest "$T/bin/g4-login" 99; sleep 0.3; lid; sleep 3
ok "end the wish: a g4-lock that takes the signal, a g4-login" "$(wishes)" 1; touch "$T/go"; sleep 1; locker; ok "it locks" "$(locked_soon)" locked; reset
"$T/bin/g4-dm" -c 'sleep 99; :' & window; guest "$T/bin/g4-session" 99; guest "$T/bin/g4-dm" -c 'sleep 99; :'
guest "$T/bin/g4-dm" -c 'sleep 99; :'; sleep 1
lid; sleep 1; ok "keep it going at the login window" "$(wishes)" 0; reset

echo "7. the Mac is to sleep: who can hold that up, or hurry it"
# A guest's own g4-lock, which takes the signal, and may say that its screen is covered.
fake() { guest env XDG_RUNTIME_DIR="$T/guest" DISPLAY=:$D env --block-signal=RTMIN+1 "$T/bin/g4-lock" 99; }
mkdir -p "$T/guest/g4-lock"; chown -R 65534:65534 "$T/guest"; slept() { cat "$T/then" 2>/dev/null; }
goes() { rm -f "$T/then"; { s=$(date +%s%N); "$nap" lock; echo "$(state) $((($(date +%s%N) - s) / 1000000))" > "$T/then.new"; mv "$T/then.new" "$T/then"; } & w=$!; }
within() { [ "$1" -lt "$2" ] && echo "within $2 ms" || echo "$1 ms"; }
setpriv --reuid 65534 touch "$T/guest/g4-lock/locked:$D"; login; fake; touch "$T/go"; sleep 1; goes; sleep 3
ok "somebody else's cover isn't yours: it waits for your lock screen" "$(slept)" ""; locker; wait $w; ok "and sleeps locked" "$(slept | cut -d' ' -f1)" locked; reset
rm "$T/guest/g4-lock/locked:$D"; login; touch "$T/go"; sleep 1; locker; sleep 2; fake; sleep 0.3; goes; wait $w; read -r a b < "$T/then"
ok "somebody else's g4-lock that's never covered holds it up for 3 seconds, not for 30" "$a $(within "$b" 6000)" "locked within 6000 ms"; reset
echo "require-password=never" > "$T/home/.config/g4linux/lock"; login; touch "$T/go"; sleep 1; locker; sleep 2; goes; wait $w; read -r a b < "$T/then"
ok "no password ever needed: it sleeps at once, unlocked" "$a $(within "$b" 2500)" "unlocked within 2500 ms"
p=$(pgrep -x g4-lock); kill -STOP "$p"; echo "require-password=0" > "$T/home/.config/g4linux/lock"; goes; sleep 2
ok "one needed since then: what was said before doesn't count" "$(slept)" ""; kill -CONT "$p"; wait $w; ok "and it sleeps locked" "$(slept | cut -d' ' -f1)" locked; reset
echo "lock-on-lid=yes" > "$T/home/.config/g4linux/lock"

# The other way round: a lock screen that never comes mustn't keep a shut Mac awake in a bag.
took() { s=$(date +%s%N); "$@"; t=$((($(date +%s%N) - s) / 1000000)); [ $t -ge 2000 ] && [ $t -le 7000 ] && echo yes || echo "no, $t ms"; }
export G4_SLEEP_LIMIT=4 G4_LID_LIMIT=4
echo "8. no lock screen comes, or it does nothing: the Mac sleeps all the same, after the limit (4 s here, else 30)"
as "$T/bin/g4-session" 99 & sleep 0.2; ok "there is none" "$(took "$nap" lock)" yes
ok "the lid of a Mac that stays awake" "$(took lidlock)" yes; reset
as "$T/bin/g4-session" 99 & locker; sleep 2; kill -STOP "$(pgrep -x g4-lock)"; ok "it hangs" "$(took "$nap" lock)" yes; reset
as "$T/bin/g4-session" 99 & locker; sleep 2; kill -STOP $X; ok "the X server hangs" "$(took "$nap" lock)" yes; kill -CONT $X; reset
as "$T/bin/g4-session" 99 & ( while :; do (as "$T/lock/g4-lock" --nonsense > /dev/null 2>&1); sleep 0.05; done ) & w=$!; ok "it stops as soon as it's started" "$(took "$nap" lock)" yes; kill -9 $w; wait $w 2>/dev/null
reset; kill $X; exit $fail
