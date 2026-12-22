#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Files' sidebar is made again whenever a disk comes, goes or changes. Is it there afterwards, with the window in front, behind a sheet
# (Go to Folder, View Options), and once the sheet is closed? A screen, a bus and a home of its own. In the build VM:
#   scripts/tests/files-sidebar.sh [APPS/FILES]
set -u
S=$(cd "$(dirname "$0")/../.." && pwd) A=$(cd "${1:-$S/apps/files}" && pwd) W=${SIDEBAR_DIR:-}
if [ -z "$W" ]; then      # (the bus too starts in the test's own folders: so does whatever it starts)
	W=$(mktemp -d /var/tmp/files-sidebar.XXXXXX); mkdir -p $W/home; mkdir -m 700 $W/run
	SIDEBAR_DIR=$W HOME=$W/home XDG_RUNTIME_DIR=$W/run GIO_USE_VFS=local GIO_USE_VOLUME_MONITOR=unix GTK_USE_PORTAL=0 dbus-run-session -- bash "$0" "$A" 3>&2 2> $W/bus.log; r=$?
	for _ in 1 2 3 4 5; do rm -rf "${W:?}" 2> /dev/null && break; sleep 1; done; exit $r      # (what the bus had started goes a moment after it)
fi
exec 2>&3 3>&-
X= P= M= bad=0
trap 'kill $P $M $X 2>/dev/null; wait 2>/dev/null' EXIT
mkdir -p $W/share/themes; cp -r $A $W/files && cp -r $S/apps/wm $W/wm && cp -r $S/branding/desktop/theme $W/share/themes/G4 || exit 1
C="-O1 -g -fsanitize=address -fno-omit-frame-pointer"
make -s -B -j3 -C $W/files CFLAGS="$C" LDFLAGS="$C" > $W/build.log 2>&1 && make -s -B -j3 -C $W/wm >> $W/build.log 2>&1 || { tail -20 $W/build.log; exit 1; }
# Told by SIGUSR1, says to Files that a disk has changed; and what became of the sidebar's first row, once Files has nothing left to do.
cat > $W/disk.c <<'C'
#include <gtk/gtk.h>
#include <glib-unix.h>
static void seek(GtkWidget *w, gpointer p)
{
	GtkWidget **list = p, *up = GTK_IS_LIST_BOX(w) ? gtk_widget_get_ancestor(w, GTK_TYPE_SCROLLED_WINDOW) : NULL;
	if (up && gtk_style_context_has_class(gtk_widget_get_style_context(up), "g4-sidebar"))
		*list = w;
	else if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), seek, p);
}
static gboolean look(gpointer u)
{
	GtkWidget *list = NULL, *row;
	GList *tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		seek(l->data, &list);
	g_list_free(tops);
	row = list ? GTK_WIDGET(gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 0)) : NULL;
	g_printerr("\nFIRST ROW %dx%d\n", row ? gtk_widget_get_allocated_width(row) : 0, row ? gtk_widget_get_allocated_height(row) : 0);
	return G_SOURCE_REMOVE;
}
static gboolean disk(gpointer u)
{
	g_signal_emit_by_name(g_volume_monitor_get(), "volume-changed", NULL);
	g_timeout_add_full(G_PRIORITY_LOW + 100, 700, look, NULL, NULL);
	return G_SOURCE_CONTINUE;
}
G_MODULE_EXPORT void gtk_module_init(gint *argc, gchar ***argv)
{
	static gboolean once;
	if (!once && !g_strcmp0(g_get_prgname(), "g4-files"))
		once = TRUE, g_unix_signal_add(SIGUSR1, disk, NULL);
}
C
gcc -O1 -fPIC -shared -o $W/disk.so $W/disk.c $(pkg-config --cflags --libs gtk+-3.0) 2> $W/build.log || { cat $W/build.log; exit 1; }
mkdir -p "$HOME/.config/gtk-3.0" "$HOME/Documents"; for i in 1 2 3; do echo hello > "$HOME/Documents/$i.txt"; done
printf '[Settings]\ngtk-theme-name = G4\ngtk-font-name = Inter 10\ngtk-enable-animations = false\n' > "$HOME/.config/gtk-3.0/settings.ini"
Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp -noreset -r 5> $W/display > /dev/null 2>&1 & X=$!
for _ in $(seq 100); do [ -s $W/display ] && break; sleep .1; done
export DISPLAY=:$(cat $W/display) LANG=C.UTF-8 NO_AT_BRIDGE=1 GDK_BACKEND=x11 ASAN_OPTIONS=detect_leaks=0 XDG_DATA_DIRS=$W/share:/usr/local/share:/usr/share
unset XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME WAYLAND_DISPLAY GTK_MODULES
$W/wm/g4-wm > /dev/null 2>&1 & M=$!
sleep 1
GTK_MODULES=$W/disk.so $W/files/g4-files "$HOME/Documents" > $W/log 2>&1 & P=$!
for _ in $(seq 240); do xdotool search --onlyvisible --name '^Documents$' > /dev/null 2>&1 && break; sleep .25; done; sleep 2
w=$(gdbus introspect --session --dest org.g4linux.Files --object-path /org/g4linux/Files/window --recurse --only-properties 2>/dev/null | sed -n 's|.*node \(/org/g4linux/Files/window/[0-9]*\).*|\1|p' | head -1)
shown() { xdotool search --onlyvisible --name '..' 2>/dev/null | sort -u | wc -l; }
disk() { # disk WHEN: three times a disk changes; the sidebar's first row must have its place each time
	local i n r=; for i in 1 2 3; do
		n=$(grep -ac '^FIRST ROW' $W/log); kill -USR1 $P 2>/dev/null || break
		for _ in $(seq 150); do [ "$(grep -ac '^FIRST ROW' $W/log)" -gt $n ] && break; sleep .2; done
		r="$r$(grep -a '^FIRST ROW' $W/log | sed -n "$((n + 1))s/.*ROW //p") "
	done
	if [ "$(printf '%s\n' $r | grep -cE '^[0-9]{2,}x[0-9]{2,}$')" = 3 ]; then echo "   ok: $1"; else echo "   FAILED: $1: the sidebar's first row is $r"; bad=1; fi
}
[ -n "$w" ] || { echo "   FAILED: Files' window didn't open"; bad=1; }
disk "the window in front"
for a in goto view-options; do
	n=$(shown)
	gdbus call --session --dest org.g4linux.Files --object-path "$w" --method org.gtk.Actions.Activate $a '[]' '{}' > /dev/null 2>&1
	for _ in $(seq 60); do [ $(shown) -gt $n ] && break; sleep .25; done; sleep 2
	[ $(shown) -gt $n ] || { echo "   FAILED: $a didn't open"; bad=1; }
	disk "$a open"; xdotool key Escape; sleep 2; disk "$a closed"
done
if ! kill -0 $P 2>/dev/null || grep -aqE 'ERROR: AddressSanitizer|CRITICAL' $W/log; then echo "   FAILED: Files stopped, or was told off"; grep -aE -m1 -A7 'ERROR: AddressSanitizer|CRITICAL' $W/log | cut -c1-150; bad=1; fi
[ $bad = 0 ] && echo "FILES' SIDEBAR: passed" || echo "FILES' SIDEBAR: FAILED"
exit $bad
