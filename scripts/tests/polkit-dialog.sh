#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The password prompt's window (g4-polkit-dialog.c, built into a test with the memory checker; no polkitd, nobody
# asked), under G4 Linux's theme in Light and in Dark, and under another: every word on it can be read (its contrast
# with the window is measured), also after a wrong password; and a wrong password, then the right one, each reaches
# the agent as typed. And the program's name for the menu bar (WM_CLASS): the one that asks.
#   scripts/tests/polkit-dialog.sh [DIALOGDIR]      (default apps/polkit; an older copy, to see it fail), in the forge VM
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
cd "$(dirname "$0")/../.." || exit 2
SRC=$(realpath "${1:-apps/polkit}"); T=$(mktemp -d /var/tmp/polkit-dialog.XXXXXX); X=; fail=0
trap '[ -n "$X" ] && kill $X 2>/dev/null; wait 2>/dev/null; rm -rf --one-file-system "$T"' EXIT
mkdir -p $T/share/themes $T/home; mkdir -m 700 $T/run; cp -r branding/desktop/theme $T/share/themes/G4
cat > $T/t.c <<'C'
#define main dialog_main
#include "g4-polkit-dialog.c"
#undef main
#include <fcntl.h>
#include <gdk/gdkx.h>
#include <X11/Xutil.h>
static int bad, answers[2];
static double part(double c) { return c <= .03928 ? c / 12.92 : pow((c + .055) / 1.055, 2.4); }
/* (a see-through colour, over the window) */
static double light(const GdkRGBA *c, const GdkRGBA *b)
{
	return .2126 * part(c->red * c->alpha + b->red * (1 - c->alpha)) + .7152 * part(c->green * c->alpha + b->green * (1 - c->alpha)) +
	       .0722 * part(c->blue * c->alpha + b->blue * (1 - c->alpha));
}
/* Every word on the window itself (a button's are on the button). */
static void words(GtkWidget *w, gpointer behind)
{
	if (GTK_IS_BUTTON(w) || GTK_IS_ENTRY(w))
		return;
	if (GTK_IS_LABEL(w) && *gtk_label_get_text(GTK_LABEL(w))) {
		GdkRGBA c;
		GtkStyleContext *sc = gtk_widget_get_style_context(w);
		gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &c);
		double a = light(&c, behind), b = light(behind, behind), ratio = (MAX(a, b) + .05) / (MIN(a, b) + .05);
		if (ratio < 4) {
			printf("   FAILED: %.1f to 1: “%s”\n", ratio, gtk_label_get_text(GTK_LABEL(w)));
			bad = 1;
		}
	} else if (GTK_IS_CONTAINER(w))
		gtk_container_foreach(GTK_CONTAINER(w), words, behind);
}
static void turns(void) { for (int i = 0; i < 40; i++) { while (gtk_events_pending()) gtk_main_iteration(); g_usleep(10000); } }
static void say_line(const char *s) { g_autofree char *l = g_strdup(s); heard(l); turns(); }
static void read_all(const char *what)
{
	GdkRGBA *behind = NULL;
	int was = bad;
	bad = 0;
	gtk_style_context_get(gtk_widget_get_style_context(D.win), GTK_STATE_FLAG_NORMAL, "background-color", &behind, NULL);
	words(D.win, behind);
	if (!bad)
		printf("   ok: %s: every word can be read\n", what);
	bad |= was;
	gdk_rgba_free(behind);
}
static void type(const char *word, const char *want)
{
	char got[200];
	gtk_entry_set_text(GTK_ENTRY(D.pass), word);
	gtk_button_clicked(GTK_BUTTON(D.ok));
	turns();
	ssize_t n = read(answers[0], got, sizeof got - 1);
	got[MAX(n, 0)] = 0;
	printf(strcmp(got, want) ? "   FAILED: “%s”: the agent got %s" : "   ok: “%s” reaches the agent\n", word, got);
	bad |= !!strcmp(got, want);
}
int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	gtk_init(&argc, &argv);
	D.people = g_ptr_array_new_with_free_func(g_free);
	GtkCssProvider *css = gtk_css_provider_new();
	gtk_css_provider_load_from_data(css, CSS, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	/* (the answers go to standard output: a pipe in its place while they're given) */
	int out = dup(STDOUT_FILENO), e = pipe2(answers, O_NONBLOCK);
	FILE *us = fdopen(out, "w");
	stdout = us;
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (e || dup2(answers[1], STDOUT_FILENO) < 0)
		return 2;
	say_line("program RGlzayBVdGlsaXR5"); say_line("message QXV0aGVudGljYXRpb24gaXMgcmVxdWlyZWQgdG8gZm9ybWF0IGEgZGlzaw==");
	say_line("person QWRh"); say_line("show");
	if (!D.win)
		return 2;
	XClassHint h = {0};
	XGetClassHint(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()), GDK_WINDOW_XID(gtk_widget_get_window(D.win)), &h);
	printf(!g_strcmp0(h.res_class, "Disk Utility") ? "   ok: in the menu bar: %s\n" : (bad = 1, "   FAILED: in the menu bar: %s, not Disk Utility\n"), h.res_class);
	read_all("the question");
	type("nope", "answer 0 bm9wZQ==\n");
	say_line("wrong");
	printf(gtk_widget_get_sensitive(D.pass) && gtk_widget_is_focus(D.pass) && !*gtk_entry_get_text(GTK_ENTRY(D.pass)) ?
	       "   ok: wrong: the field is empty, and has the keyboard\n" : (bad = 1, "   FAILED: wrong: the field isn't ready for another\n"));
	read_all("a wrong password said");
	type("two words", "answer 0 dHdvIHdvcmRz\n");
	return bad;
}
C
gcc -std=gnu11 -O1 -g -fsanitize=address,undefined -I"$SRC" -o $T/t $T/t.c $(pkg-config --cflags --libs gtk+-3.0) -lX11 -lm > $T/build.log 2>&1 || { grep -m3 error $T/build.log; exit 2; }
Xvfb -displayfd 5 -screen 0 800x500x24 -noreset -nolisten tcp 5> $T/display > /dev/null 2>&1 & X=$!
for i in $(seq 100); do [ -s $T/display ] && break; sleep .1; done
export DISPLAY=:$(cat $T/display) HOME=$T/home XDG_RUNTIME_DIR=$T/run XDG_DATA_DIRS=$T/share:/usr/local/share:/usr/share LANG=C.UTF-8
export NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory DBUS_SESSION_BUS_ADDRESS=disabled: ASAN_OPTIONS=detect_leaks=0
for look in Light:G4 Dark:G4:dark 'Another theme:Adwaita'; do
	echo "== ${look%%:*}"
	GTK_THEME=${look#*:} timeout 60 $T/t 2> $T/err; st=$?; [ $st = 0 ] || fail=1; [ $st -le 1 ] || echo "   FAILED: it stopped ($st)"
	grep -m2 -E 'ERROR: AddressSanitizer|runtime error|not a valid color' $T/err && fail=1
done
[ $fail = 0 ] && echo "POLKIT DIALOG: passed" || echo "POLKIT DIALOG: FAILED"
exit $fail
