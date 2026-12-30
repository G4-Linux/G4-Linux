/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Command-X, C, V and A, and the arrow keys, in GTK's fields, by real key presses. cc command-keys.c $(pkg-config --cflags --libs gtk+-3.0)
 * (command-keys.sh drives it.) Prints "text|clipboard|times the program had its own Command-C" for each "say". */
#include <gtk/gtk.h>
static GtkWidget *w[5]; static const char *n[] = {"entry", "view", "label", "password", "own"}; static int own_c;
static gboolean mine(GtkWidget *x, GdkEventKey *e, gpointer u) { if (e->keyval == GDK_KEY_c && (e->state & GDK_SUPER_MASK) && gtk_window_get_focus(GTK_WINDOW(x)) == w[4]) { own_c++; return TRUE; } (void)u; return FALSE; }
static char *text(int i) { if (i == 1) { GtkTextIter a, b; GtkTextBuffer *t = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w[1])); gtk_text_buffer_get_bounds(t, &a, &b); return g_strdelimit(gtk_text_buffer_get_text(t, &a, &b, FALSE), "\n", '/'); } return g_strdup(i == 2 ? gtk_label_get_text(GTK_LABEL(w[2])) : gtk_entry_get_text(GTK_ENTRY(w[i]))); }
/* a command a line on the standard input: focus NAME | set NAME TEXT | clip TEXT | say NAME; in the text view "/" is a new line */
static gboolean line(GIOChannel *c, GIOCondition k, gpointer u) { g_autofree char *l = NULL; (void)k; (void)u; if (g_io_channel_read_line(c, &l, NULL, NULL, NULL) != G_IO_STATUS_NORMAL) { gtk_main_quit(); return FALSE; } g_strchomp(l); char **p = g_strsplit(l, " ", 3); GtkClipboard *b = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD); int i = 0;
	if (!strcmp(p[0], "clip")) gtk_clipboard_set_text(b, p[1], -1);
	else { while (i < 4 && strcmp(n[i], p[1])) i++;
		if (!strcmp(p[0], "focus")) { gtk_widget_grab_focus(w[i]); if (i != 2 && i != 1) gtk_editable_set_position(GTK_EDITABLE(w[i]), -1); }
		else if (!strcmp(p[0], "set")) { if (i == 1) gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w[1])), g_strdelimit(p[2], "/", '\n'), -1); else gtk_entry_set_text(GTK_ENTRY(w[i]), p[2]); }
		else { g_autofree char *t = text(i), *cl = gtk_clipboard_wait_for_text(b); g_print("%s|%s|%d\n", t, cl ? cl : "", own_c); fflush(stdout); } }
	g_strfreev(p); return TRUE; }
int main(int c, char **a) { gtk_init(&c, &a); GtkWidget *win = gtk_window_new(0), *b = gtk_box_new(1, 6); gtk_window_set_title(GTK_WINDOW(win), "cmdkeys"); gtk_container_add(GTK_CONTAINER(win), b);
	w[0] = gtk_entry_new(); w[1] = gtk_text_view_new(); gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(w[1]), GTK_WRAP_CHAR); gtk_widget_set_size_request(w[1], 200, 120); w[2] = gtk_label_new("a label's words"); gtk_label_set_selectable(GTK_LABEL(w[2]), TRUE); w[3] = gtk_entry_new(); gtk_entry_set_visibility(GTK_ENTRY(w[3]), FALSE); w[4] = gtk_entry_new();
	for (int i = 0; i < 5; i++) gtk_container_add(GTK_CONTAINER(b), w[i]); g_signal_connect(win, "key-press-event", G_CALLBACK(mine), NULL); gtk_widget_show_all(win); g_io_add_watch(g_io_channel_unix_new(0), G_IO_IN | G_IO_HUP, line, NULL); g_print("ready\n"); fflush(stdout); gtk_main(); return 0; }
