#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Font Book's window made narrower and wider: the samples, and a font's characters, take more or fewer lines then. Can they be scrolled
# to their end each time, and no further? And is the window drawn once for each new size, not twice? Built here; its own screen, bus and folder.
#   scripts/tests/fontbook-narrow.sh [APPS/FONTBOOK]       (another tree's, if given)
# Needs gcc, GTK 3, FreeType, Xvfb, xdotool. G4_KEEP=1 keeps the folder.
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd) A=$(realpath "${1:-$(dirname "$0")/../../apps/fontbook}")
T=$(mktemp -d "${TMPDIR:-/var/tmp}/fontbook-narrow.XXXXXX") H=$T/home
mkdir -p "$T/build" "$H"
. "$REPO/scripts/tests/app-screen.sh"
. "$REPO/scripts/tests/app-checks.sh"
trap 'stop_screen > /dev/null; [ -n "${G4_KEEP:-}" ] && echo "kept: $T" || rm -rf "${T:?}"' EXIT
cp -a "$A" "$T/build/fontbook" && make -s -C "$T/build/fontbook" clean
make -C "$T/build/fontbook" -j3 CFLAGS="${CFLAGS:--O1 -g}" LDFLAGS="${LDFLAGS:-}" g4-fontbook > "$T/make.log" 2>&1 || { echo "FAIL  Font Book doesn't build"; tail -5 "$T/make.log"; exit 1; }
# Told by SIGUSR1: how tall what's shown would have to be, how tall the window's part of it is, and how far it scrolls
cat > "$T/ask.c" <<'C'
#include <gtk/gtk.h>
#include <glib-unix.h>
static void seek(GtkWidget *w, gpointer u)
{
	GtkWidget *c = GTK_IS_VIEWPORT(w) ? gtk_bin_get_child(GTK_BIN(w)) : NULL;
	if (!gtk_widget_get_mapped(w))
		return;
	if (c && GTK_IS_DRAWING_AREA(c)) {
		int wants;
		gtk_widget_get_preferred_height_for_width(c, gtk_widget_get_allocated_width(c), NULL, &wants);
		g_printerr("\nSHOWN %d %d %.0f\n", wants, gtk_widget_get_allocated_height(w), gtk_adjustment_get_upper(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(w))));
	} else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), seek, u);
}
static gboolean ask(gpointer u)
{
	GList *tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		seek(l->data, u);
	g_list_free(tops);
	return G_SOURCE_CONTINUE;
}
G_MODULE_EXPORT void gtk_module_init(gint *argc, gchar ***argv)
{
	static gboolean once;
	if (!once)
		once = TRUE, g_unix_signal_add(SIGUSR1, ask, NULL);
}
C
gcc -O1 -fPIC -shared -o "$T/ask.so" "$T/ask.c" $(pkg-config --cflags --libs gtk+-3.0) 2> "$T/make.log" || { cat "$T/make.log"; exit 1; }
# Says of each drawing how much of the window it was, in hundredths
cat > "$T/count.c" <<'C'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gtk/gtk.h>
GdkDrawingContext *gdk_window_begin_draw_frame(GdkWindow *w, const cairo_region_t *part)
{
	static GdkDrawingContext *(*real)(GdkWindow *, const cairo_region_t *);
	cairo_rectangle_int_t r;
	if (!real)
		real = dlsym(RTLD_NEXT, "gdk_window_begin_draw_frame");
	cairo_region_get_extents(part, &r);
	g_printerr("\nDRAWN %.0f\n", 100. * r.width * r.height / gdk_window_get_width(w) / gdk_window_get_height(w));
	return real(w, part);
}
C
gcc -O1 -fPIC -shared -o "$T/count.so" "$T/count.c" $(pkg-config --cflags --libs gtk+-3.0) -ldl 2> "$T/make.log" || { cat "$T/make.log"; exit 1; }
drawn() {                                               # WORDS SIZE...: each new size drawn once
	local w="$1" s n r=; shift
	for s in "$@"; do
		settled; n=$(grep -ac '^DRAWN' "$T/app.log"); size ${s/x/ }; settled
		r="$r$(grep -a '^DRAWN' "$T/app.log" | tail -n +$((n + 1)) | awk '{s += $2} END {print s + 0}') "
	done
	now "$w, each new size drawn once (hundredths of the window: ${r% })" '[ "$(printf "%s\n" '"$r"' | awk "\$1 >= 100 && \$1 <= 125" | wc -l)" = '$#' ]'
}
shown() {                                               # WORDS: it scrolls as far as it has to
	local n wants part to; settled; n=$(grep -ac '^SHOWN' "$T/app.log"); kill -USR1 "$(saved_procs app)" 2> /dev/null
	until_true '[ "$(grep -ac "^SHOWN" "$T/app.log")" -gt '"$n"' ]' 30; read -r _ wants part to <<< "$(grep -a '^SHOWN' "$T/app.log" | sed -n "$((n + 1))p")"
	now "$1 (${wants:-?} tall, scrolls to ${to:-?})" '[ -n "${to:-}" ] && [ "$wants" -gt 100 ] && [ "$to" = $((wants > part ? wants : part)) ]'
}
build_screen; gtk_look no; start_screen
setsid env GTK_MODULES="$T/ask.so" LD_PRELOAD="$T/count.so${LD_PRELOAD:+:$LD_PRELOAD}" ASAN_OPTIONS=detect_leaks=0 "$T/build/fontbook/g4-fontbook" > "$T/app.log" 2>&1 < /dev/null &
save_proc app $!
until_true 'W=$(xdotool search --onlyvisible --pid "$(saved_procs app)" 2> /dev/null | tail -1); [ -n "$W" ]' 300 || { echo "FAIL  no window"; tail -3 "$T/app.log"; exit 1; }
size() { xdotool windowsize "$W" "$1" "$2"; }
shown "the samples"
size 700 480; shown "...narrower"
size 980 640; shown "...and wider"
size 640 560; shown "...and narrower again"
SIZES="700x480 708x486 860x486 980x640 760x640 640x560 648x566"
drawn "the samples" $SIZES
xdotool key ctrl+2; shown "the font's characters"
size 980 640; shown "...wider"
size 640 560; shown "...and narrower"
drawn "the characters" $SIZES; shown "...and still to their end"
xdotool key ctrl+1; shown "the samples again"
size 900 560; xdotool key ctrl+w; until_true '[ -z "$(saved_procs app)" ]' 30
now "nothing for GTK or the sanitizers to say" '! grep -aqE "CRITICAL|ERROR: AddressSanitizer|runtime error" "$T/app.log"'
echo "fontbook-narrow: $pass passed, $fail failed"
[ "$fail" = 0 ]
