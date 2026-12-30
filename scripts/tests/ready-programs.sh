#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The Dock's programs started ahead of time (linger.h, G4_WAITING=1), each by itself: its window is drawn and in no list,
# the next start of any kind shows it, once, up to date and as fast as any other program, and SIGUSR1 ends only one that
# still waits. With g4-wm, on a screen, a bus and a home of its own (own-screen.sh). In the build VM:
#   scripts/tests/ready-programs.sh
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"; . "$ROOT/scripts/tests/ready-lib.sh"; . "$ROOT/languages/tests/regions.sh"
own_folder ready; trap own_end EXIT
ready_limit; ready_build calculator text notes settings; own_screen
start() { G4_WAITING=1 setpriv --pdeathsig clear nice -n 19 "$T/bin/g4-$1" > "$T/$1.log" 2>&1 < /dev/null & P=$!; own_started $P; echo 900 > /proc/$P/oom_score_adj; }
xterm -geometry 40x10+20+500 -e sleep 1000 > /dev/null 2>&1 & own_started $!; until_ 10 is_listed XTerm; xt=$(listed XTerm)
for n in calculator:Calculator:Calculator text:Text:Text notes:Notes:Notes settings:Settings:G4-settings; do
	IFS=: read -r a id class <<< "$n"; set -- "$a" "$class"; echo "$id"
	start "$1"
	until_ 20 is_waiting "$2"; sleep 1
	ok "its window is drawn, and waits" "$(count waits "$2")" 1
	w=$(waits "$2")
	ok "in no list" "$(count listed "$2")" 0
	ok "on no workspace" "$(xprop -id "$w" _NET_WM_DESKTOP | sed 's/.*= //')" $READY_WAITS
	ok "the window in front stays there" "$(in_front "$xt" && echo yes)" yes
	ok "it gives way to everything" "$(nices $P), $(oom $P)" "19, 900"
	# A second waiting start: ends at once, and shows nothing.
	G4_WAITING=1 timeout 20 "$T/bin/g4-$1" > /dev/null 2>&1; ok "another that would wait ends by itself" $? 0
	sleep .5; ok "and brings nothing forward" "$(count listed "$2") $(count waits "$2")" "0 1"
	sleep 2; n=$(own_wakes $P 10); ok "it sleeps: woken at most once a second ($n times in 10 s)" "$([ "$n" -le 10 ] && echo yes)" yes
	# Wanted.
	ask "$id"; until_ 10 is_listed "$2"
	ok "asked for: there, the same window" "$(listed "$2")" "$w"
	ok "in front" "$(until_ 5 in_front "$w" && echo yes)" yes
	ok "none waits any more" "$(count waits "$2")" 0
	ok "as fast as any other, every thread" "$(nices $P), $(oom $P)" "0, 0"
	sleep 1; ok "still one window" "$(count listed "$2")" 1
	kill -USR1 $P; sleep 1; ok "SIGUSR1 does nothing to one that has been shown" "$(gone $P && echo gone || echo there)" there
	gdbus call --session --dest "org.g4linux.$id" --object-path "/org/g4linux/$id" --method org.gtk.Actions.Activate quit '[]' '{}' > /dev/null
	ok "Quit ends it" "$(until_ 10 gone $P && echo yes)" yes
	# Not wanted after all.
	start "$1"; until_ 20 is_waiting "$2"; sleep .5; kill -USR1 $P
	ok "SIGUSR1 ends one that waits" "$(until_ 10 gone $P && echo yes)" yes
	ok "and it said nothing" "$(grep -vE '^$|dconf|Gtk-WARNING.*(theme|module)' "$T/$1.log" | head -2)" ""
	wait $P 2>/dev/null
	# Asked for before it's there: held up as it starts, as by a busy Mac.
	start "$1"; until_ 20 gdbus call --session --dest "org.g4linux.$id" --object-path / --method org.freedesktop.DBus.Peer.Ping; kill -STOP $P
	ask "$id" & one=$!; ask "$id" & two=$!; sleep .5; kill -CONT $P; wait $one $two; until_ 10 is_listed "$2"; sleep 1
	if [ "$1" = text ]; then ok "asked for twice while it starts: the second is a second document, as ever" "$(count listed "$2") $(count waits "$2")" "2 0"
	else ok "asked for twice while it starts: one window" "$(count listed "$2") $(count waits "$2")" "1 0"; fi
	kill $P; until_ 10 gone $P; wait $P 2>/dev/null
done
echo "Text, with a file"
printf 'Ready or not\n' > "$HOME/Documents/one.txt"; start text; until_ 20 is_waiting Text; sleep .5; w=$(waits Text)
"$T/bin/g4-text" "$HOME/Documents/one.txt"; until_ 10 is_listed Text; sleep 1
ok "opened in the window that waited" "$(listed Text)" "$w"
ok "with its name" "$(xprop -id "$w" _NET_WM_NAME | grep -c 'one')" 1
kill $P; wait $P 2>/dev/null
echo "Calculator, its paper tape on"
mkdir -p "$XDG_CONFIG_HOME/g4linux"; printf '[Calculator]\npaper-tape=true\n' > "$XDG_CONFIG_HOME/g4linux/calculator.conf"
start calculator; until_ 20 is_waiting Calculator; sleep 1; ok "nothing to be seen of either" "$(count listed Calculator)" 0
ask Calculator; until_ 10 eval '[ "$(count listed Calculator)" = 2 ]'; ok "asked for: the tape comes with it" "$(count listed Calculator)" 2
kill $P; wait $P 2>/dev/null
echo "System Settings, at a pane"
start settings; until_ 20 is_waiting G4-settings; sleep .5; w=$(waits G4-settings); "$T/bin/g4-settings" desktop > /dev/null 2>&1; until_ 10 is_listed G4-settings; sleep 1
ok "the window that waited, at that pane" "$(listed G4-settings) $(xprop -id "$w" _NET_WM_NAME | grep -c 'Desktop & Dock')" "$w 1"
kill $P; wait $P 2>/dev/null
echo "Dark meanwhile, with another accent"
# (System Settings' daemon and its GTK module, which change the colours of programs that are open)
(cd "$T/src/settings" && nice make -s -j2 CFLAGS=-O1 g4-settingsd libg4-appearance.so) > "$T/settings.log" 2>&1 || { grep error "$T/settings.log" | head -3; exit 2; }
mkdir -p "$T/gtk/modules" "$XDG_CONFIG_HOME/g4linux"; mv "$T/src/settings/libg4-appearance.so" "$T/gtk/modules/"; export GTK_PATH=$T/gtk; unset GTK_THEME
"$T/src/settings/g4-settingsd" > "$T/settingsd.log" 2>&1 < /dev/null & own_started $!; sleep 2
same() { compare -metric AE "$1" "$2" null: 2>&1 | cut -d' ' -f1; }
quit_notes() { gdbus call --session --dest org.g4linux.Notes --object-path /org/g4linux/Notes --method org.gtk.Actions.Activate quit '[]' '{}' > /dev/null; until_ 10 gone $P; wait $P 2>/dev/null; }
part() { convert "$1" -crop "$(xdotool getwindowgeometry --shell "$w" | awk -F= '{v[$1]=$2} END {print int(v["WIDTH"] * .45) "x" v["HEIGHT"] - 60 "+" v["X"] "+" v["Y"] + 60}')" +repage "$2"; }
shown() { w=$(listed Notes); until_ 10 in_front "$w"; xdotool mousemove 5 5; sleep 1.5; own_shot "$T/$1.png"; part "$T/$1.png" "$T/$1-part.png"; }
G4_NOTES_TEST=new,type=Milk,save "$T/bin/g4-notes" > /dev/null 2>&1 < /dev/null & P=$!; own_started $P; until_ 20 is_listed Notes; sleep 4; shown light; quit_notes
start notes; until_ 20 is_waiting Notes; sleep 1
printf 'mode=dark\naccent=orange\n' > "$XDG_CONFIG_HOME/g4linux/appearance"; until_ 10 eval 'xprop -root _G4_APPEARANCE | grep -q dark'; sleep 2
ask Notes; until_ 10 is_listed Notes; shown dark; quit_notes
"$T/bin/g4-notes" > /dev/null 2>&1 < /dev/null & P=$!; own_started $P; until_ 20 is_listed Notes; shown dark-new; quit_notes
ok "it was light" "$(convert "$T/light-part.png" -colorspace Gray -format '%[fx:mean>.7]' info:)" 1
ok "it's dark now" "$(convert "$T/dark-part.png" -colorspace Gray -format '%[fx:mean<.3]' info:)" 1
ok "and just like one opened now" "$(same "$T/dark-part.png" "$T/dark-new-part.png")" 0
echo "The next day"
cat > "$T/clock.c" <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
/* the computer's clock, a day on once the file is there */
static long on(void) { struct stat s; const char *f = getenv("CLOCK_ON"); return f && !stat(f, &s) ? 86400 : 0; }
int clock_gettime(clockid_t c, struct timespec *t) { static int (*real)(clockid_t, struct timespec *); if (!real) real = dlsym(RTLD_NEXT, "clock_gettime"); int r = real(c, t); if (c == CLOCK_REALTIME && !r) t->tv_sec += on(); return r; }
int gettimeofday(struct timeval *t, void *z) { struct timespec s; (void)z; clock_gettime(CLOCK_REALTIME, &s); t->tv_sec = s.tv_sec; t->tv_usec = s.tv_nsec / 1000; return 0; }
time_t time(time_t *t) { struct timespec s; clock_gettime(CLOCK_REALTIME, &s); if (t) *t = s.tv_sec; return s.tv_sec; }
C
cc -shared -fPIC -O1 -o "$T/clock.so" "$T/clock.c" -ldl || exit 2
rm -f "$T/tomorrow"; CLOCK_ON=$T/tomorrow LD_PRELOAD=$T/clock.so G4_WAITING=1 "$T/bin/g4-notes" > "$T/day.log" 2>&1 < /dev/null & P=$!; own_started $P; until_ 20 is_waiting Notes; sleep 1
touch "$T/tomorrow"; ask Notes; until_ 10 is_listed Notes; shown day; quit_notes
CLOCK_ON=$T/tomorrow LD_PRELOAD=$T/clock.so "$T/bin/g4-notes" > /dev/null 2>&1 < /dev/null & P=$!; own_started $P; until_ 20 is_listed Notes; shown day-new; quit_notes
ok "its list says another day" "$([ "$(same "$T/day-part.png" "$T/dark-part.png")" -gt 0 ] && echo yes)" yes
ok "and is just like one opened now" "$(same "$T/day-part.png" "$T/day-new-part.png")" 0
[ -z "${G4_SHOT:-}" ] || cp "$T"/*.png "$G4_SHOT"
echo "What it starts"
cat > "$T/kid.c" <<'C'
#include "linger.h"
/* (HOOKS: as GLib 2.88 does, and 2.84 doesn't, the two hooks called round the first start, which is its own) */
static void on(GApplication *a, gpointer u) { (void)u; gtk_widget_show(gtk_application_window_new(GTK_APPLICATION(a))); printf("%s, its own: %s\n", linger_waiting() ? "waits" : "doesn't", g_getenv("G4_WAITING") ? "told to wait" : "not told"); fflush(stdout); }
static GVariant *none(void) { return g_variant_ref_sink(g_variant_new("a{sv}", NULL)); }
static void before(GApplication *a, gpointer u) { (void)u; G_APPLICATION_GET_CLASS(a)->before_emit(a, none()); }
static void after(GApplication *a, gpointer u) { (void)u; G_APPLICATION_GET_CLASS(a)->after_emit(a, none()); }
int main(int c, char **v) { GtkApplication *a = gtk_application_new("org.g4linux.Kid", G_APPLICATION_DEFAULT_FLAGS); linger_install(a, NULL); linger_can_wait(a, NULL); if (g_getenv("HOOKS")) { g_signal_connect(a, "activate", G_CALLBACK(before), NULL); g_signal_connect(a, "activate", G_CALLBACK(on), NULL); g_signal_connect(a, "activate", G_CALLBACK(after), NULL); } else g_signal_connect(a, "activate", G_CALLBACK(on), NULL); return g_application_run(G_APPLICATION(a), c, v); }
C
cc -O1 -I"$ROOT/apps/notes" -o "$T/bin/kid" "$T/kid.c" $(pkg-config --cflags --libs gtk+-3.0) || exit 2
G4_WAITING=1 "$T/bin/kid" > "$T/kid.log" 2>/dev/null < /dev/null & P=$!; own_started $P; until_ 20 grep -q own "$T/kid.log"; ok "isn't told to wait" "$(cat "$T/kid.log")" "waits, its own: not told"
kill $P; wait $P 2>/dev/null
HOOKS=1 G4_WAITING=1 "$T/bin/kid" > "$T/kid.log" 2>/dev/null < /dev/null & P=$!; own_started $P; until_ 20 grep -q own "$T/kid.log"; sleep 1; ok "it waits with a GLib that takes its own first start for one from the bus, too" "$(cat "$T/kid.log") $(count waits Kid) $(count listed Kid)" "waits, its own: not told 1 0"
kill $P; wait $P 2>/dev/null
"$T/bin/kid" > "$T/kid.log" 2>/dev/null < /dev/null & P=$!; own_started $P; until_ 20 grep -q own "$T/kid.log"; ok "started as ever, it doesn't wait" "$(cat "$T/kid.log")" "doesn't, its own: not told"
kill $P; wait $P 2>/dev/null
echo "Without a bus nobody could ask for it"
DBUS_SESSION_BUS_ADDRESS=disabled: G4_CALCULATOR_NO_UNIQUE=1 G4_WAITING=1 timeout 10 "$T/bin/g4-calculator" > /dev/null 2>&1; ok "it ends" $? 0
echo "In German"
regions "$T/regions" de_DE && {
	python3 -B "$ROOT/languages/g4tr.py" compile "$ROOT/languages/po/de.po" "$T/mo/de/LC_MESSAGES/g4linux.mo" > /dev/null
	env -u LC_ALL LANG=de_DE.UTF-8 LANGUAGE= G4_LOCALEDIR="$T/mo" G4_WAITING=1 "$T/bin/g4-calculator" > /dev/null 2>&1 < /dev/null & P=$!; own_started $P
	until_ 20 is_waiting Calculator; ask Calculator; until_ 10 is_listed Calculator
	ok "it speaks German" "$(xprop -id "$(listed Calculator | head -1)" _NET_WM_NAME | grep -c Rechner)" 1; }
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
