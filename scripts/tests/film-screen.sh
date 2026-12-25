#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: film-screen.sh [asks] [page] [videos]. The screen stays on, and the Mac unlocked, while a program asks for it (shell/keepawake.h: org.freedesktop.ScreenSaver, as
# a film in a web page does), and not a moment longer: the real g4-shell and g4-lock on a screen and a bus of their own, with the setting "the display
# sleeps after 35 seconds" (it dims then, and 15 seconds later the Mac locks). "asks": a small program asks, 9 minutes. "page":
# films in web pages, by this computer's WebKit: with sound, then paused; over and over; 4 minutes (that a silent one or one in a tab behind doesn't
# count is our own engine's doing). "videos": Videos (apps/videos) plays a film, by mpv into its window and by the processor, and then waits, paused; 5 minutes. None: all. VIDEOS=FOLDER: another Videos' source.
set -u; ROOT=$(cd "$(dirname "$0")/../.." && pwd); . "$ROOT/scripts/tests/own-screen.sh"
PARTS=" ${*:-asks page videos} "; own_folder filmscreen; trap own_end EXIT; BR=$OWN_BR
cp -r "$ROOT/apps/lock" "$T/lock"; cp -r "$ROOT/shell" "$T/shell"; mkdir "$T/data"; cp -as "$BR"/usr/share/g4linux/. "$T/data/" 2> /dev/null
make -s -C "$T/lock" LIBEXECDIR="$T/lock" SAVERDIR="$T/lock/savers" CFLAGS=-O1 g4-lock g4-lock-ui > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
sed -i "s|^#define DATA \"/usr/share/g4linux\"|#define DATA \"$T/data\"|" "$T/shell/g4-shell.c"
make -s -C "$T/shell" g4-shell CFLAGS="-O1 -g" > "$T/make.log" 2>&1; grep -E 'warning|error' "$T/make.log" && exit 2
printf '#!/bin/sh\npw=$(cat)\n[ "$pw" = g4test ] && { echo ok; exit 0; }\necho fail; exit 1\n' > "$T/lock/g4-lock-auth"; chmod +x "$T/lock/g4-lock-auth"   # (the real one asks PAM)
# ask: "a" asks, "b NUMBER" takes a request back, "i" says how long the X server has been left alone, in ms; and it stays on the bus
cat > "$T/ask.c" <<'C'
#include <X11/extensions/scrnsaver.h>
#include <gio/gio.h>
#include <stdio.h>
#include <unistd.h>
int main(void) {
	char l[80]; guint n; Display *d = XOpenDisplay(0); XScreenSaverInfo *i = XScreenSaverAllocInfo();
	GDBusConnection *b = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL); GError *e = NULL; if (!b || !d) return 1;
	while (fgets(l, sizeof l, stdin)) {
		if (*l == 'i') { XScreenSaverQueryInfo(d, DefaultRootWindow(d), i); printf("%lu\n", i->idle); fflush(stdout); continue; }
		sscanf(l + 1, "%u", &n);
		GVariant *r = g_dbus_connection_call_sync(b, "org.freedesktop.ScreenSaver", *l == 'a' ? "/org/freedesktop/ScreenSaver" : "/ScreenSaver", "org.freedesktop.ScreenSaver", *l == 'a' ? "Inhibit" : "UnInhibit",
			*l == 'a' ? g_variant_new("(ss)", "test", "a film") : g_variant_new("(u)", n), NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &e);
		if (!r) { printf("no: %s\n", e->message); g_clear_error(&e); } else if (*l == 'a') { g_variant_get(r, "(u)", &n); printf("%u\n", n); } else puts("back");
		fflush(stdout);
	}
	pause(); return 0; }
C
gcc -O1 -o "$T/ask" "$T/ask.c" $(pkg-config --cflags --libs gio-2.0 x11 xscrnsaver) || exit 2
own_screen; export G4_SHELL_TEST=1
mkdir -p "$XDG_CONFIG_HOME/g4linux"; touch "$XDG_CONFIG_HOME/g4linux/welcomed"; printf 'display-sleep=35s\nscreen-saver=never\nrequire-password=0\n' > "$XDG_CONFIG_HOME/g4linux/lock"
"$T/lock/g4-lock" --session > "$T/lock.log" 2>&1 < /dev/null & own_started $!
shell() { "$T/shell/g4-shell" > "$T/shell.log" 2>&1 < /dev/null & SHELL_PID=$!; own_started $SHELL_PID; for i in $(seq 100); do gdbus introspect --session --dest org.freedesktop.ScreenSaver --object-path /ScreenSaver 2> /dev/null | grep -q UnInhibit && break; sleep .2; done; }
state() { "$T/lock/g4-lock" --status 2>&1 | grep -qw locked && echo locked || echo open; }
opens() { xdotool mousemove_relative 3 3; sleep 1; xdotool type --delay 40 g4test; xdotool key Return; for i in $(seq 40); do [ "$(state)" = open ] && break; sleep .2; done; xdotool mousemove_relative 2 2; }
locks() { local a=$SECONDS; while [ $((SECONDS - a)) -lt "$1" ]; do [ "$(state)" = locked ] && { echo $((SECONDS - a)); return; }; sleep .5; done; echo never; }   # after so many seconds, or never within $1
between() { [ "$1" != never ] && [ "$1" -ge "$2" ] && [ "$1" -le "$3" ] && echo yes; }
asker() { rm -f "$T/in" "$T/out"; mkfifo "$T/in"; "$T/ask" < "$T/in" > "$T/out" & ASK=$!; own_started $ASK; exec 7> "$T/in"; }
say() { local n; n=$(wc -l < "$T/out"); echo "$1" >&7; for i in $(seq 50); do [ "$(wc -l < "$T/out")" -gt "$n" ] && break; sleep .1; done; tail -1 "$T/out"; }
shell; sleep 3; asker; xdotool mousemove 300 300
if [[ $PARTS = *" asks "* ]]; then
n=$(locks 80); ok "nobody asks: the Mac locks at its time (after $n s)" "$(between "$n" 46 56)" yes; opens
one=$(say a); ok "a program asks and gets a number ($one)" "$([ "$one" -gt 0 ] && echo yes)" yes
n=$(locks 100); ok "while it asks the Mac stays unlocked: 100 s" "$n" never; ok "and isn't dimmed on the way there" "$([ "$(say i)" -lt 34000 ] && echo yes)" yes
other=$(gdbus call --session --dest org.freedesktop.ScreenSaver --object-path /ScreenSaver --method org.freedesktop.ScreenSaver.UnInhibit "$one"); n=$(locks 60); ok "another program can't take it back" "$n" never
two=$(say a); say "b $one" > /dev/null; n=$(locks 60); ok "of two requests one is left: still unlocked" "$n" never
say "b $two" > /dev/null; n=$(locks 80); ok "both taken back: it locks (after $n s)" "$(between "$n" 16 56)" yes; opens
gdbus call --session --dest org.freedesktop.ScreenSaver --object-path /org/freedesktop/ScreenSaver --method org.freedesktop.ScreenSaver.Inhibit gone "a program that has ended" > /dev/null
n=$(locks 80); ok "one that asked and ended at once counts for nothing (after $n s)" "$(between "$n" 40 56)" yes; opens
say a > /dev/null; sleep 5; kill -9 $ASK; wait $ASK 2> /dev/null; exec 7>&-; n=$(locks 80); ok "the program is ended hard: it locks at its time (after $n s)" "$(between "$n" 16 56)" yes; opens
asker; say a > /dev/null; "$T/lock/g4-lock" --now > /dev/null 2>&1 < /dev/null; sleep 40; ok "Lock Screen during a film: it's locked, and stays so" "$(state)" locked
i=$(say i); ok "and nothing keeps that screen on (left alone for $i ms)" "$([ "$i" -gt 36000 ] && echo yes)" yes; opens
kill $SHELL_PID; wait $SHELL_PID 2> /dev/null; shell; n=$(locks 80); ok "the shell has started again: the request is gone (after $n s)" "$(between "$n" 16 56)" yes; opens
one=$(say a); n=$(locks 60); ok "asked again, it stays unlocked" "$n" never
say "b $one" > /dev/null
fi
if [[ $PARTS = *" page "* ]]; then
	# page FILE: a window with that page, whose films may begin by themselves; SIGUSR1 pauses them
	cat > "$T/page.c" <<'C'
#include <webkit2/webkit2.h>
#include <glib-unix.h>
static gboolean halt(gpointer v) { webkit_web_view_evaluate_javascript(v, "document.querySelector('video').pause()", -1, NULL, NULL, NULL, NULL, NULL); return TRUE; }
int main(int n, char **a) { gtk_init(&n, &a); GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	GtkWidget *v = g_object_new(WEBKIT_TYPE_WEB_VIEW, "website-policies", webkit_website_policies_new_with_policies("autoplay", WEBKIT_AUTOPLAY_ALLOW, NULL), NULL);
	gtk_window_set_default_size(GTK_WINDOW(w), 500, 400); gtk_container_add(GTK_CONTAINER(w), v); gtk_widget_show_all(w); webkit_web_view_load_uri(WEBKIT_WEB_VIEW(v), a[1]);
	g_unix_signal_add(SIGUSR1, halt, v); gtk_main(); return 0; }
C
	gcc -O1 -o "$T/page" "$T/page.c" $(pkg-config --cflags --libs webkit2gtk-4.1) || exit 2
	ffmpeg -nostdin -loglevel error -f lavfi -i testsrc=size=240x136:rate=10 -f lavfi -i sine=f=300:sample_rate=44100,volume=0.05 -t 200 -c:v libx264 -pix_fmt yuv420p -c:a aac "$T/page.mp4" < /dev/null
	page() { echo "<!DOCTYPE html><title>film</title><video src=page.mp4 autoplay $1></video>" > "$T/page.html"; WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS=1 "$T/page" "file://$T/page.html" > "$T/page.log" 2>&1 < /dev/null & P=$!; own_started $P; own_shown page 2; xdotool mousemove_relative 2 2; }
	page ""; most=0; for i in $(seq 48); do sleep 1; n=$(say i); [ "$n" -gt $most ] && most=$n; done
	ok "a film with sound in a web page: the Mac stays unlocked" "$(state)" open; ok "and undimmed (left alone for $((most / 1000)) s at most)" "$([ $most -lt 34000 ] && echo yes)" yes
	kill -USR1 $P; n=$(locks 80); ok "paused, it locks at its time (after $n s)" "$(between "$n" 16 56)" yes; opens; kill $P; wait $P 2> /dev/null
	page loop; n=$(locks 80); ok "a film that's played over and over: it locks at its time (after $n s)" "$(between "$n" 40 56)" yes; opens; kill $P; wait $P 2> /dev/null
fi
if [[ $PARTS = *" videos "* ]]; then
	cp -r "${VIDEOS:-$ROOT/apps/videos}" "$T/videos"; make -s -C "$T/videos" CFLAGS=-O1 g4-videos > "$T/make.log" 2>&1 || { tail -5 "$T/make.log"; exit 2; }
	film="$HOME/Videos/film.mkv"; ffmpeg -nostdin -loglevel error -f lavfi -i testsrc=size=320x240:rate=10 -f lavfi -i sine=f=300:sample_rate=22050 -t 300 -c:v mpeg4 -c:a mp2 -ac 1 "$film" < /dev/null
	export G4_VIDEOS_AO=null
	for way in xv sw; do
		[ $way = xv ] && what="drawn by mpv" || what="drawn by Videos"; G4_VIDEOS_RENDER=$way "$T/videos/g4-videos" "$film" > "$T/videos.log" 2>&1 < /dev/null & V=$!; own_started $V
		own_shown g4-videos 3; xdotool mousemove 400 330; most=0; for i in $(seq 48); do sleep 1; n=$(say i); [ "$n" -gt $most ] && most=$n; done
		ok "a film plays, $what: the Mac stays unlocked" "$(state)" open; ok "and undimmed (left alone for $((most / 1000)) s at most)" "$([ $most -lt 34000 ] && echo yes)" yes
		xdotool key space; n=$(locks 80); ok "paused, it locks at its time (after $n s)" "$(between "$n" 40 56)" yes; opens; kill $V; wait $V 2> /dev/null
	done
fi
echo "$LOOKED looked at, $FAILED failed"; [ "$FAILED" = 0 ]
