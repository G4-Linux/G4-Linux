#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What Help Improve G4 Linux does for each command the team runs, while its owner looks at Found and Fixed: how often it lays text out, sets a
# label and fills Everything Run; counted, not timed. And Everything Run, opened afterwards, is as if it had been in front all the time. The real
# window on a made-up session, on a screen of its own, in the VM itself.
#   scripts/tests/help-work.sh [HELP [PICTURES]]      HELP: the folder with g4-help.c (default: this tree's); PICTURES: a folder for them
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); H=${1:-$S/help}; mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/help-work.XXXXXX") || exit 2; f=0 X= G=
trap '[ -z "$G" ] || { kill "$G"; sleep 1; }; kill $X 2> /dev/null; rm -rf "${T:?}" 2> /dev/null' EXIT
ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; f=$((f + 1)); fi; }
# How often the program calls some of GTK's and Pango's functions, in a file that can be read at any time.
cat > "$T/count.c" <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <gtk/gtk.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
static int *n;
__attribute__((constructor)) static void start(void)
{
	static int none[4];
	const char *p = getenv("G4_COUNTS");
	int f = p ? open(p, O_RDWR) : -1;
	n = f >= 0 ? mmap(NULL, sizeof none, PROT_READ | PROT_WRITE, MAP_SHARED, f, 0) : MAP_FAILED;
	if (n == MAP_FAILED)
		n = none;
}
#define NEXT(f) ((__typeof__(&f))dlsym(RTLD_NEXT, #f))
PangoLayout *pango_layout_new(PangoContext *c) { n[0]++; return NEXT(pango_layout_new)(c); }
void gtk_label_set_markup(GtkLabel *l, const gchar *t) { n[1]++; NEXT(gtk_label_set_markup)(l, t); }
void gtk_text_buffer_insert(GtkTextBuffer *b, GtkTextIter *i, const gchar *t, gint k) { n[2]++; NEXT(gtk_text_buffer_insert)(b, i, t, k); }
C
F=$(pkg-config --cflags --libs gtk+-3.0)
gcc -O1 -shared -fPIC -o "$T/count.so" "$T/count.c" $F && gcc -std=gnu11 -O1 -I"$H" -o "$T/g4-help" "$H/g4-help.c" $F -lm || exit 2
exec 3<> <(:); Xvfb -displayfd 3 -screen 0 1280x900x24 -nolisten tcp > /dev/null 2>&1 & X=$!
read -r -t 20 n <&3 || exit 2
mkdir -m 700 "$T/run"; mkdir -p "$T/s" "$T/config/gtk-3.0"; export DISPLAY=:$n XDG_RUNTIME_DIR=$T/run XDG_CONFIG_HOME=$T/config HOME=$T GTK_OVERLAY_SCROLLING=0
printf '[Settings]\ngtk-enable-animations = false\n' > "$T/config/gtk-3.0/settings.ini"
echo $$ > "$T/s/agent.pid"
state() {       # RUNNING, as the agent writes it (with always as much time left)
	now=$(date +%s)
	printf 'status=working\nid=G4-0000-TEST\nstarted=%s\nexpires=%s\nteam_ago=4\nchecked=%s\nerror=\nrunning=%s\n' $((now - 600)) $((now + 13830)) "$now" "$1" > "$T/s/new"; mv "$T/s/new" "$T/s/state"
}
C='for f in /sys/class/drm/card0-*/status; do echo "$f: $(cat $f)"; done; dmesg --level=err,warn | tail -40; grep -c . /proc/interrupts'
ran() { printf 'ran\t%s # %s\n' "$C" "$1" >> "$T/s/log"; }; done_() { printf 'done\t0\t%s\n' "$1" >> "$T/s/log"; }
state ''; printf 'found\tThe brightness keys did nothing.\nfixed\tThey work now.\n' > "$T/s/notes"; for i in $(seq 50); do ran "$i"; done_ 412; done
help() {        # [TAB]: Help's window, in $w
	head -c 16 /dev/zero > "$T/counts"
	G4_COUNTS=$T/counts G4_HELP_MODEL=PowerBook6,2 G4_HELP_STATE="$T/s" G4_HELP_PAGE=mac GTK_A11Y=none NO_AT_BRIDGE=1 \
		dbus-run-session -- env ${1:+G4_HELP_TAB="$1"} LD_PRELOAD="$T/count.so" sh -c 'echo $$ > "$1/pid"; echo "$DBUS_SESSION_BUS_ADDRESS" > "$1/bus"; exec "$1/g4-help"' - "$T" > "$T/log" 2>&1 &
	w=; for _ in $(seq 60); do w=$(xdotool search --onlyvisible --name '^Help Improve G4 Linux' 2> /dev/null | head -1); [ -n "$w" ] && break; sleep .5; done
	[ -n "$w" ] || { echo "Help's window didn't come"; exit 2; }
	G=$(cat "$T/pid"); sleep 3; xdotool mousemove 1 1 windowfocus --sync "$w"; sleep .5
}
stop() { ! grep -E "g4-help:.*(CRITICAL|WARNING)" "$T/log"; local r=$?; kill "$G" 2> /dev/null; G=; sleep 1; return $r; }
counts() { od -An -td4 "$T/counts" | xargs; }

help
state "$C"; ran 51; sleep 1.3; state ''; done_ 97; sleep 12        # (one before counting, and the number in its tab is shown)
read -r l m i _ <<< "$(counts)"
for k in 52 53 54 55; do state "$C # $k"; ran $k; sleep 1.3; state ''; done_ 98; sleep 1.3; done
read -r l2 m2 i2 _ <<< "$(counts)"; l=$((l2 - l)) m=$((m2 - m)) i=$((i2 - i))
echo "four commands: $l texts laid out, $m labels set, Everything Run filled $i times"
ok "Everything Run isn't filled while it's out of sight" '[ $i = 0 ]'
ok "no label is set for a command" '[ $m = 0 ]'
ok "little text is laid out" '[ $l -le 12 ]'
sleep 11; import -window "$w" "$T/none.png"; state "$C"; sleep 1.3; import -window "$w" "$T/runs.png"; state ''; sleep 1.3; import -window "$w" "$T/none2.png"
ok "the window says what runs" '! cmp -s <(convert "$T/none.png" rgb:-) <(convert "$T/runs.png" rgb:-)'
ok "...and no more once it has ended" 'cmp -s <(convert "$T/none.png" rgb:-) <(convert "$T/none2.png" rgb:-)'

# Everything Run opened after more came than it keeps, and the same with it in front from the start: the same picture.
to_log() { DBUS_SESSION_BUS_ADDRESS=$(cat "$T/bus") gapplication action org.g4linux.Help tab "'log'"; }
last() { sleep "${1:-12}"; import -window "$w" "$T/x.png"; convert "$T/x.png" -gravity south -crop 100%x33%+0+0 +repage rgb:-; }
for k in $(seq 56 700); do ran "$k"; done_ 99; done; sleep 2
read -r _ _ i _ <<< "$(counts)"; to_log; sleep 1.5; import -window "$w" "$T/at-once.png"; last > "$T/opened"
read -r _ _ i2 _ <<< "$(counts)"; ok "Everything Run is filled as it comes to the front" '[ $((i2 - i)) = 1 ]'
ok "...and is at its end at once" 'cmp -s <(convert "$T/at-once.png" -gravity south -crop 80%x33%+0+0 +repage rgb:-) <(convert "$T/x.png" -gravity south -crop 80%x33%+0+0 +repage rgb:-)'
ran 701; done_ 100; last 3 > "$T/added"; ok "a command shows there while it's in front" '! cmp -s "$T/opened" "$T/added"'
ok "Help has no complaints of its own" 'stop'
help log; last > "$T/front"; [ -z "${2:-}" ] || { cp "$T"/*.png "$2"; }
ok "it's as if it had been in front from the start" 'cmp -s "$T/added" "$T/front"'
ok "Help has no complaints of its own" 'stop'
[ $f = 0 ] && echo "all passed" || { echo "$f failed"; exit 1; }
