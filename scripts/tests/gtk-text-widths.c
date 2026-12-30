/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For gtk-text-widths.sh: a window with a long text is drawn wider and narrower. Counts the paragraphs that are laid out for each width; and once it
 * rests the text must be as high as in a view that has always been so wide. */
#include <gtk/gtk.h>
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#define PARAGRAPHS 2000
static int layouts, failed, was[2000], nwas;
void pango_layout_set_text(PangoLayout *l, const char *t, int n)
{
	static void (*real)(PangoLayout *, const char *, int);
	if (!real) real = (void (*)(PangoLayout *, const char *, int))dlsym(RTLD_NEXT, "pango_layout_set_text");
	if ((n < 0 ? strlen(t) : (size_t)n) > 40) layouts++;
	real(l, t, n);
}
static void ok(const char *what, int yes) { printf("   %s: %s\n", yes ? "ok" : "FAILED", what); failed += !yes; }
static gboolean over(gpointer p) { *(int *)p = 1; return G_SOURCE_REMOVE; }
static void wait_(int ms) { int done = 0; g_timeout_add_full(G_PRIORITY_HIGH, ms, over, &done, NULL); while (!done) gtk_main_iteration(); }
static GtkWidget *window(int w, GtkWidget **scroller)
{
	GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL), *sw = gtk_scrolled_window_new(NULL, NULL), *tv = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD);
	GString *s = g_string_new("");
	for (int i = 0; i < PARAGRAPHS; i++) g_string_append_printf(s, "Paragraph %d, with words enough for two or three lines, however wide the window that it's in may be drawn; and a few more of them.\n", i);
	gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv)), s->str, -1); g_string_free(s, TRUE);
	gtk_container_add(GTK_CONTAINER(sw), tv); gtk_container_add(GTK_CONTAINER(win), sw); gtk_window_set_default_size(GTK_WINDOW(win), w, 400);
	gtk_widget_show_all(win); *scroller = sw; return win;
}
static double height(GtkWidget *sw) { return gtk_adjustment_get_upper(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sw))); }
/* until nothing has been laid out for half a second */
static void settled(void) { for (int n = -1, k = 0; n != layouts && k < 200; k++) { n = layouts; wait_(500); } }
static int top(GtkTextView *tv) { GdkRectangle r; GtkTextIter i; gtk_text_view_get_visible_rect(tv, &r); gtk_text_view_get_line_at_y(tv, &i, r.y, NULL); return gtk_text_iter_get_line(&i); }
int main(int c, char **v)
{
	GtkWidget *sw, *sw2; gtk_init(&c, &v); GtkWidget *win = window(500, &sw); settled();
	printf("   %d paragraphs laid out for the first picture and all below it\n", layouts); ok("all of the text is measured in the end", layouts >= PARAGRAPHS);
	/* one new width by itself: what's below is measured at once */
	layouts = 0; gtk_window_resize(GTK_WINDOW(win), 520, 400); wait_(200); int soon = layouts; settled(); printf("   one new width: %d after 0.2 s, %d in all\n", soon, layouts); ok("a single width is measured without a wait", soon > 200);
	/* thirty, one each 50 ms, as by a hand */
	int most = 0;
	for (int k = 0; k < 30; k++) { int before = layouts; gtk_window_resize(GTK_WINDOW(win), 520 + (k < 15 ? k : 30 - k) * 9 + 9, 400); wait_(50); was[nwas++] = layouts - before; }
	for (int k = 6; k < nwas; k++) most = MAX(most, was[k]);
	printf("   drawn along: %d paragraphs a width at most\n", most); ok("for each width only what's in sight is laid out (30 at most, some of it twice)", most > 0 && most < 80);
	layouts = 0; gtk_window_resize(GTK_WINDOW(win), 611, 400); settled(); ok("at rest the others follow", layouts >= PARAGRAPHS - 200);
	GtkWidget *win2 = window(611, &sw2); settled(); printf("   the text is %.0f high, in a view that was always so wide %.0f\n", height(sw), height(sw2)); ok("as high as it should be", height(sw) == height(sw2));
	/* in the middle of the text: the same paragraph stays at the top */
	GtkTextView *tv = GTK_TEXT_VIEW(gtk_bin_get_child(GTK_BIN(sw))); GtkTextIter i; gtk_text_buffer_get_iter_at_line(gtk_text_view_get_buffer(tv), &i, 1000); gtk_text_view_scroll_to_iter(tv, &i, 0, TRUE, 0, 0); settled();
	int at = top(tv), moved = 0; for (int k = 0; k < 20; k++) { gtk_window_resize(GTK_WINDOW(win), 611 - k * 6, 400); wait_(50); moved += abs(top(tv) - at) > 1; }
	settled(); printf("   scrolled to paragraph %d; after twenty widths and a rest %d\n", at, top(tv)); ok("the text stays where it was scrolled to", at > 900 && !moved && abs(top(tv) - at) <= 1);
	gtk_widget_destroy(win2); gtk_window_resize(GTK_WINDOW(win), 640, 400); wait_(60); gtk_window_resize(GTK_WINDOW(win), 650, 400); wait_(20); gtk_widget_destroy(win); wait_(500); ok("closed while it waits", 1);
	return failed != 0;
}
