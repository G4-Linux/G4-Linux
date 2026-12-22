#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Backups in the menu bar (g4-shell, backup.h), in the forge VM with a pretend
# /run/g4-backup/desktop, its files written as g4-backup writes them: there only during a
# backup or when something needs looking at; gone when a backup was killed; no folder, no
# watching; and the menu's words and commands. SHOT=PREFIX keeps pictures, light and dark.
#   scripts/tests/backup-bar.sh [SHELLDIR]
cd "$(dirname "$0")/../.."
. scripts/tests/own-procs.sh
SRC=${1:-shell}; BR=$HOME/work/buildroot-ppc
T=$(mktemp -d /var/tmp/backup-bar.XXXXXX); X=; S=; Z=; fail=0; K=$T/desk
cleanup() { group_stop $S; [ -n "$Z" ] && kill $Z 2>/dev/null; [ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf $T; }
trap cleanup EXIT
mkdir -p $T/home/.config/g4linux $T/data/shell $T/run $T/bin; chmod 700 $T/run; touch $T/home/.config/g4linux/welcomed
cp -as $BR/usr/share/g4linux/. $T/data/ 2>/dev/null; rm -f $T/data/shell/dock.conf; cp $SRC/dock.conf $T/data/shell/
cp -r $SRC $T/shell; sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" $T/shell/g4-shell.c
make -C $T/shell CFLAGS="-O1 -g -DBACKUP_DESK=\\\"$K\\\"" g4-shell > $T/build.log 2>&1 || { tail -5 $T/build.log; exit 2; }
grep warning: $T/build.log
for p in g4-backups pkexec; do printf '#!/bin/sh\necho "%s $*" >> %s/ran\n' $p $T > $T/bin/$p; chmod 755 $T/bin/$p; done; : > $T/ran
# (each look at a folder, as GLib asks the kernel for it: a missing one is asked for again and again)
cat > $T/looks.c <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int inotify_add_watch(int fd, const char *p, uint32_t m)
{
	int (*f)(int, const char *, uint32_t) = dlsym(RTLD_NEXT, "inotify_add_watch");
	FILE *o = strstr(p, "desk") ? fopen(getenv("LOOKS"), "a") : NULL;
	if (o) { fprintf(o, "%s\n", p); fclose(o); }
	return f(fd, p, m);
}
C
gcc -shared -fPIC -o $T/looks.so $T/looks.c -ldl || exit 2
export PATH=$T/bin:$PATH LOOKS=$T/looks XDG_DATA_DIRS=$BR/usr/share:/usr/local/share:/usr/share HOME=$T/home XDG_CONFIG_HOME=$T/home/.config XDG_RUNTIME_DIR=$T/run NO_AT_BRIDGE=1 G4_SHELL_TEST=1
D=; for n in $(seq 231 260); do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=$n; break; }; done
Xvfb :$D -screen 0 1024x768x24 -noreset -nolisten tcp > /dev/null 2>&1 & X=$!; sleep 1; export DISPLAY=:$D
# (a busy machine can take longer than any fixed wait to draw the bar: until something is there, and it stays as it is)
settled() { local a= b i; for i in $(seq 60); do b=$(bar); [ "$b" = "$a" ] && [ "$(convert $T/bar.png -format '%k' info:)" -gt 1 ] && { echo "$b" > $T/without; return; }; a=$b; sleep 1; done; echo "the bar never settled"; tail -5 $T/log; exit 2; }
up() { group_stop $S; GTK_THEME=${THEME:-G4} LD_PRELOAD=$T/looks.so setsid dbus-run-session -- $T/shell/g4-shell > $T/log 2>&1 & S=$!; sleep 4; kill -0 $S || { tail -5 $T/log; exit 2; }; settled; }
say() { printf '%s\n' "$2" > $K/$1.new; mv $K/$1.new $K/$1; }        # (as keys_write_at does)
# The bar's right-hand side but for the clock; is the item there: is it wider than without?
bar() { import -window root -crop 360x22+664+0 +repage $T/bar.png; convert $T/bar.png -format '%#' info:; }
there() { sleep ${1:-.6}; [ "$(bar)" = "$(cat $T/without)" ] && echo no || echo yes; }
shot() { [ -n "$SHOT" ] && import -window root -crop 420x200+604+0 +repage $SHOT-$1.png; }
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
# So that the clock doesn't change meanwhile. If it has to wait for the next minute, the bar without the item looks different from then on
minute() { [ $((10#$(date +%S))) -gt 25 ] || return; while [ $((10#$(date +%S))) -gt 25 ]; do sleep 1; done; sleep 6; settled; }
# The item's menu: found by its place, left of the Wi-Fi; opened, and its Nth row chosen with the keys.
choose() { xdotool mousemove $AT 11 click 1; sleep .7; shot "$1"; for i in $(seq $2); do xdotool key Down; done; xdotool key Return; sleep .5; xdotool key Escape; xdotool mousemove 500 400; sleep .3; }
echo "== No Backups folder"
rm -rf $K; : > $LOOKS; up; sleep 9; ok "nothing goes looking for it" "$(wc -l < $LOOKS)" 0
echo "== Nothing going on"
mkdir $K; : > $LOOKS; minute; up; ok "nothing in the bar" "$(there)" no; ok "the folder is watched once" "$(wc -l < $LOOKS)" 1
echo "== A backup"
sleep 600 & Z=$!; say active "pid=$Z"; ok "it's there" "$(there)" yes; shot active-bar
AT=$(convert $T/bar.png -negate -threshold 55% -trim -format '%X' info: | tr -d +); AT=$((664 + ${AT:-0} + 9)); echo "   (at $AT)"
choose active-menu 1; ok "Stop This Backup" "$(tail -n 1 $T/ran)" "pkexec /usr/bin/g4-backup stop"
rm $K/active; ok "over: gone" "$(there)" no
minute; say active "pid=$Z"; ok "another" "$(there)" yes; kill $Z; wait $Z 2>/dev/null; Z=; ok "killed, with no word: gone at the clock's next look" "$(there 6)" no; rm -f $K/active
echo "== Something to look at"
minute; say attention 'text=The disk said: \134 no\012space. This Mac hasn'"'"'t been backed up for 12 days. Connect the backup disk.'; ok "it's there" "$(there)" yes; shot attention-bar
choose attention-menu 1; ok "the sentence opens Backups" "$(tail -n 1 $T/ran)" "g4-backups "
choose attention-menu 2; ok "Back Up Now" "$(tail -n 1 $T/ran)" "pkexec /usr/bin/g4-backup run"
: > $T/ran; choose attention-menu 3; ok "Open Backups" "$(tail -n 1 $T/ran)" "g4-backups "
rm $K/attention; ok "seen to: gone" "$(there)" no
echo "== A disk plugged in"
: > $T/ran; say offer uuid=x; ok "nothing in the bar" "$(there)" no; ok "Backups asks, once" "$(cat $T/ran)" "g4-backups --offer"
: > $T/ran; up; ok "plugged in before logging in: asks then" "$(cat $T/ran)" "g4-backups --offer"; rm $K/offer
if [ -n "$SHOT" ]; then      # Dark, to look at
	xprop -root -f _G4_APPEARANCE 8u -set _G4_APPEARANCE "dark accent=#0a84ff mode=dark"; THEME=G4:dark up
	sleep 600 & Z=$!; say active "pid=$Z"; sleep 1; shot dark-active-bar; choose dark-active-menu 1
	rm $K/active; say attention "text=This Mac hasn't been backed up for 12 days. Connect the backup disk."; sleep 1; shot dark-attention-bar; choose dark-attention-menu 1
fi
[ $fail = 0 ] && echo "BACKUP BAR: passed" || echo "BACKUP BAR: FAILED"
exit $fail
