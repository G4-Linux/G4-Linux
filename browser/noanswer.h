/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * noanswer.h: a page whose script never lets go. (A part of g4-browser.c.)
 *
 * The window goes on, but the page takes no click and no key, and nothing said why. Now a bar under the address does, with
 * "Wait" and "Stop It".
 *
 * WebKit asks by itself: with a key press, a turn of the wheel and each load it waits for the page's process, and after 3
 * seconds without an answer the tab's "is-web-process-responsive" becomes false; with the first sign of life it's true again.
 * With a click it does so too, but not always: what the mouse does waits in a line, a move that wasn't answered holds up the click
 * behind it, and for a move WebKit doesn't count the time. A page that hangs as it loads is noticed by nobody then. So a click has a
 * question of its own here, a short message that page-part.c answers. As long as pages answer nothing runs: the one timer is
 * set when something is asked, and taken away by the answer, some thousandths of a second later. Whoever doesn't touch
 * a page isn't told that it stands still; it would make no difference to them.
 *
 * For a tab out of sight WebKit stops counting, and calls it responsive: that says nothing. What was known stays, and the tab is
 * asked when it comes to the front.
 *
 * A page that shows a dialog, an alert() say, stands still as well, until somebody presses its button: that's not meant.
 *
 * The bar comes after 15 seconds, not after 3: on a G4 a large page's scripts and layout may well take several seconds in one piece,
 * and a page that's only slow is to be left in peace. (It's what tabsleep.h calls stuck, too.) Only for the tab in front of its window; one that
 * comes to the front later has the time counted from when it fell silent.
 *
 * Pages that belong together (one opened by the other) share a process: they're silent together, and stopped together, and the bar says so.
 * The bar takes its place from the page, rather than lie on it: what lies on a page that doesn't answer makes the window wait for
 * it, half a second each time it's drawn. */
#define SILENT_WEBKIT 3        /* seconds until WebKit says so */
#define SILENT_AFTER 15        /* seconds until the bar does */
#ifndef SILENT_AGAIN           /* (the test has its own) */
#define SILENT_AGAIN 60        /* seconds after "Wait" until it's asked again */
#endif

/* Do they share a process? Known by WebKit's number for it, or by its pid. */
static gboolean same_process(WebKitWebView *a, WebKitWebView *b)
{
	Rest *r = rest_of(a), *s = rest_of(b);
	return a == b || (r->number && r->number == s->number) || (r->pid && r->pid == s->pid);
}

static void silent_close(Browser *b)
{
	g_clear_handle_id(&b->silent_soon, g_source_remove);
	if (b->silent_bar)
		gtk_widget_destroy(g_steal_pointer(&b->silent_bar));
}

static void on_silent(GtkInfoBar *bar, int choice, Browser *b)
{
	(void)bar;
	WebKitWebView *v = current_view(b);
	if (!v)
		return;
	if (choice == GTK_RESPONSE_CLOSE) {
		silent_close(b);
		webkit_web_view_terminate_web_process(v);      /* (on_crashed() has the rest, for each tab of it) */
		return;
	}
	for (GList *l = views; l; l = l->next)
		if (same_process(v, l->data))
			rest_of(l->data)->silent_until = tabs_now() + SILENT_AGAIN;
	silent_look(b);
}

/* Does it show a dialog of its page's? (WebKit puts it inside the view.) */
static void is_dialog(GtkWidget *child, gpointer yes)
{
	GType t = g_type_from_name("WebKitWebViewDialog");
	if (t && g_type_is_a(G_OBJECT_TYPE(child), t))
		*(gboolean *)yes = TRUE;
}

static gboolean has_dialog(WebKitWebView *v)
{
	gboolean yes = FALSE;
	gtk_container_forall(GTK_CONTAINER(v), is_dialog, &yes);
	return yes;
}

/* A bar with a few words, below the toolbar and the bookmarks. Its buttons, and that it's shown, are the caller's. */
static GtkWidget *bar_below(Browser *b, const char *text)
{
	GtkWidget *bar = gtk_info_bar_new(), *l = gtk_label_new(text), *all = gtk_bin_get_child(GTK_BIN(b->window));
	int at = 0;
	gtk_info_bar_set_message_type(GTK_INFO_BAR(bar), GTK_MESSAGE_INFO);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(gtk_info_bar_get_content_area(GTK_INFO_BAR(bar))), l, TRUE, TRUE, 0);
	gtk_container_child_get(GTK_CONTAINER(all), GTK_WIDGET(b->findbar), "position", &at, NULL);
	gtk_box_pack_start(GTK_BOX(all), bar, FALSE, FALSE, 0);
	gtk_box_reorder_child(GTK_BOX(all), bar, at);
	return bar;
}

static gboolean silent_show(gpointer data)
{
	Browser *b = data;
	b->silent_soon = 0;
	WebKitWebView *v = current_view(b);
	if (!v || b->silent_bar)
		return G_SOURCE_REMOVE;
	if (has_dialog(v)) {
		rest_of(v)->silent = 0;
		return G_SOURCE_REMOVE;
	}
	guint others = 0;
	for (GList *l = views; l; l = l->next)
		others += l->data != v && same_process(v, l->data);
	g_autofree char *with = others == 1 ? g_strdup("This page isn’t answering, nor is the tab that belongs with it.") :
	                        others ? g_strdup_printf("This page isn’t answering, nor are the %u tabs that belong with it.", others) : NULL;
	b->silent_bar = bar_below(b, with ? with : "This page isn’t answering.");
	gtk_widget_set_tooltip_text(gtk_info_bar_add_button(GTK_INFO_BAR(b->silent_bar), "Wait", GTK_RESPONSE_OK), "It may only be slow: this goes away when it answers");
	gtk_widget_set_tooltip_text(gtk_info_bar_add_button(GTK_INFO_BAR(b->silent_bar), "Stop It", GTK_RESPONSE_CLOSE), "What’s been typed into the page is lost");
	g_signal_connect(b->silent_bar, "response", G_CALLBACK(on_silent), b);
	gtk_widget_show_all(b->silent_bar);
	return G_SOURCE_REMOVE;
}

/* The page in front has fallen silent, or has answered, or is another one now. */
static void silent_look(Browser *b)
{
	silent_close(b);
	WebKitWebView *v = current_view(b);
	Rest *r = v ? rest_of(v) : NULL;
	if (!r || !r->silent)
		return;
	double wait = MAX(MAX(r->silent + SILENT_AFTER, r->silent_until), r->asked + 1) - tabs_now();      /* (a second for the answer, or the bar would flash) */
	b->silent_soon = g_timeout_add(MAX(wait, 0) * 1000, silent_show, b);
}

/* It answers again, or its process has ended. */
static void silent_over(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	Browser *b = g_object_get_data(G_OBJECT(v), "browser");
	if (!r->silent)
		return;
	r->silent = r->silent_until = 0;
	if (current_view(b) == v)
		silent_look(b);
}

static void on_answers(WebKitWebView *v, GParamSpec *p, Browser *b)
{
	(void)p;
	if (webkit_web_view_get_is_web_process_responsive(v)) {
		if (current_view(b) == v)
			silent_over(v);
	} else if (!rest_of(v)->silent) {
		rest_of(v)->silent = tabs_now() - SILENT_WEBKIT;
		if (current_view(b) == v)
			silent_look(b);
	}
}

/* Is anybody there? (Only where page-part.c has said its number, so that there is somebody to answer.) */
static void silent_ask(WebKitWebView *v)
{
	Rest *r = rest_of(v);
	if (!r->number || has_dialog(v)) {
		r->silent = 0;
		return;
	}
	webkit_web_view_send_message_to_page(v, webkit_user_message_new("g4-there", NULL), NULL, NULL, NULL);
	r->asked = tabs_now();
	if (!r->silent)
		r->silent = r->asked;
}

static gboolean on_press(WebKitWebView *v, GdkEventButton *ev, Browser *b)
{
	(void)ev;
	if (!rest_of(v)->silent) {
		silent_ask(v);
		if (current_view(b) == v)
			silent_look(b);
	}
	return FALSE;
}

/* Another tab has come to the front of its window. */
static void silent_front(Browser *b)
{
	if (current_view(b))
		silent_ask(current_view(b));
	silent_look(b);
}
