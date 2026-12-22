#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Small things about passwords at log-in, in the forge VM: the locker leaves no core file (it holds
# what's typed); once a password is asked for again, a sleep waits for the lock screen; an update
# leaves the administrator's password as the owner set it; and a Setup Assistant that didn't finish
# doesn't send anyone to a log-in that can't work.
#   scripts/tests/login-small.sh [TREE]      (default: this one)
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
cd "${1:-$(dirname "$0")/../..}" || exit 2
T=$(mktemp -d /var/tmp/login-small.XXXXXX); X=; L=; fail=0
trap '[ -n "$L" ] && kill -9 $L; [ -n "$X" ] && kill $X; wait 2>/dev/null; rm -rf --one-file-system "$T"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
cp -r apps/lock $T/lock; { make -C $T/lock clean; make -C $T/lock LIBEXECDIR=$T/lock g4-lock; } > $T/build.log 2>&1 || { grep -m3 error $T/build.log; exit 2; }
D=; for n in $(seq 261 290); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
Xvfb :$D -nolisten tcp > /dev/null 2>&1 & X=$!; sleep 2; mkdir -m 700 $T/run; ulimit -c unlimited 2>/dev/null
mkdir -p $T/.config/g4linux; conf() { echo "require-password=$1" > $T/.config/g4linux/lock; }; conf never
DISPLAY=:$D HOME=$T XDG_RUNTIME_DIR=$T/run $T/lock/g4-lock --session 2> $T/log & L=$!; sleep 2
ok "no core file from the locker" "$(awk '/Max core file size/ {print $5 "/" $6}' /proc/$L/limits)" 0/0
# Going to sleep (root's signal) while no password is ever asked for, it leaves a note, and g4-sleep doesn't wait for it.
kill -s RTMIN+1 $L; sleep 1; ok "no password ever asked for: g4-sleep is told so" "$(ls $T/run/g4-lock)" "open:$D"
conf 0; sleep 2; ok "asked for again in Settings: it isn't told so any more" "$(ls $T/run/g4-lock)" ""
# The lines about root's password, from g4-setup itself.
sed -n '/# ---- Accounts ----/,/# ---- Desktop ----/p' branding/system/g4-setup | grep -v 'sudoers' > $T/accounts
root() { mkdir -p $T/r/etc; echo "root:$1:20000:0:::::" > $T/r/etc/shadow; (R=$T/r; in_root() { echo "$*"; }; put() { :; }; exec 3>&1; . $T/accounts >&3) > $T/did; tr -d '\n' < $T/did; }
sed -i 's/ >\/dev\/null 2>&1//' $T/accounts
ok "an update: the owner's password stays" "$(root '$y$j9T$abc$def')" ""
ok "a new system: none, and locked" "$(root '*')" "passwd -l root"; ok "locked already: stays so" "$(root '!')" "passwd -l root"
mkdir $T/bin; printf '#!/bin/sh\nexit 1\n' > $T/bin/xinit; chmod +x $T/bin/xinit; touch $T/pending
sed "s|^PENDING=.*|PENDING=$T/pending|; s|^LOG=.*|LOG=$T/setup.log|; s|/run/g4-setup|$T/g4-setup|; s|/dev/console|$T/console|" apps/setup/g4-setup-session > $T/session
PATH=$T/bin:$PATH sh $T/session; ok "a Setup Assistant that stops: three tries" "$(grep -c '(try' $T/setup.log)" 3
ok "and it says something, but not to log in as root" "$(wc -l < $T/console) $(grep -c 'as root' $T/console)" "1 0"
[ $fail = 0 ] && echo "LOGIN SMALL: passed" || echo "LOGIN SMALL: FAILED"
exit $fail
