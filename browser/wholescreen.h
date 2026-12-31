/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * wholescreen.h: a page that takes the whole screen, a film most of all. (A part of g4-browser.c.)
 *
 * WebKit makes the window as large as the screen, and leaves what's in the window to the browser: the address, the tabs and the
 * bookmarks stayed above the film. They go now, and come back as they were. They go when the window has really grown, not when the
 * page asks: it's laid out once then, not twice.
 *
 * The pointer goes when it hasn't moved for some seconds, and is back with its first move. (Sites with controls of their own hide
 * it themselves; a film with WebKit's doesn't.) The page may ask for its arrow again meanwhile, when it's laid out anew: that waits
 * for the pointer's next move too.
 *
 * Out of it: Escape, Command with F or Ctrl with F, another tab, and the address box's own key. WebKit asks the page, which is the one that
 * leaves; one that doesn't answer has two seconds. A tab that's closed, or whose process has ended, gives the screen back at once. */
#define POINTER_STAYS 3        /* seconds without a move */
#define PAGE_LEAVES 2          /* seconds a page has to leave the whole screen */

static gboolean window_is_whole(Browser *b)
{
	GdkWindow *w = gtk_widget_get_window(GTK_WIDGET(b->window));
	return w && (gdk_window_get_state(w) & GDK_WINDOW_STATE_FULLSCREEN);
}

static void tab_row(Browser *b) { gtk_notebook_set_show_tabs(b->tabs, !b->bare && gtk_notebook_get_n_pages(b->tabs) > 1); }

static void on_page_pointer(GdkWindow *w, GParamSpec *p, Browser *b)
{
	(void)p;
	GdkCursor *its = gdk_window_get_cursor(w);
	if (its == b->no_pointer)
		return;
	g_set_object(&b->page_pointer, its);
	gdk_window_set_cursor(w, b->no_pointer);
}

static void pointer_goes(Browser *b)
{
	GdkWindow *w = gtk_widget_get_window(b->pointer_from);
	if (b->no_pointer || !w)
		return;
	b->no_pointer = gdk_cursor_new_for_display(gdk_window_get_display(w), GDK_BLANK_CURSOR);
	b->pointer_window = g_object_ref(w);
	on_page_pointer(w, NULL, b);
	g_signal_connect(w, "notify::cursor", G_CALLBACK(on_page_pointer), b);
}

static void pointer_comes(Browser *b)
{
	if (!b->no_pointer)
		return;
	g_signal_handlers_disconnect_by_func(b->pointer_window, on_page_pointer, b);
	if (!gdk_window_is_destroyed(b->pointer_window))
		gdk_window_set_cursor(b->pointer_window, b->page_pointer);
	g_clear_object(&b->pointer_window);
	g_clear_object(&b->page_pointer);
	g_clear_object(&b->no_pointer);
}

static gboolean pointer_still(gpointer data)
{
	Browser *b = data;
	int left = POINTER_STAYS * 1000 - (g_get_monotonic_time() - b->pointer_moved) / 1000;
	b->pointer_soon = left > 50 ? g_timeout_add(left, pointer_still, b) : 0;
	if (!b->pointer_soon)
		pointer_goes(b);
	return G_SOURCE_REMOVE;
}

static gboolean on_pointer(GtkWidget *w, GdkEventMotion *ev, Browser *b)
{
	(void)w; (void)ev;
	b->pointer_moved = g_get_monotonic_time();
	pointer_comes(b);
	if (!b->pointer_soon)
		b->pointer_soon = g_timeout_add_seconds(POINTER_STAYS, pointer_still, b);
	return FALSE;
}

static void pointer_stays(Browser *b)
{
	pointer_comes(b);
	g_clear_handle_id(&b->pointer_soon, g_source_remove);
	if (b->pointer_from)
		g_signal_handlers_disconnect_by_func(b->pointer_from, on_pointer, b);
	g_clear_object(&b->pointer_from);
}

/* A bar that came meanwhile goes as well; it's there afterwards. */
static void bar_goes(GtkWidget *bar)
{
	if (gtk_widget_get_visible(bar)) {
		gtk_widget_hide(bar);
		g_object_set_data(G_OBJECT(bar), "back-after", bar);
	}
}

static void bar_comes(GtkWidget *bar)
{
	if (g_object_steal_data(G_OBJECT(bar), "back-after"))
		gtk_widget_show(bar);
}

/* As it has to be now: called whenever the page's wish or the window has changed. */
static void whole_look(Browser *b)
{
	gboolean bare = b->whole && window_is_whole(b);
	if (bare == b->bare)
		return;
	b->bare = bare;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(gtk_bin_get_child(GTK_BIN(b->window))));
	for (GList *l = kids; l; l = l->next)
		if (l->data != (gpointer)b->tabs)
			(bare ? bar_goes : bar_comes)(l->data);
	g_list_free(kids);
	tab_row(b);
	if (bare) {
		gtk_widget_grab_focus(GTK_WIDGET(b->whole));
		b->pointer_from = GTK_WIDGET(g_object_ref(b->whole));
		g_signal_connect(b->pointer_from, "motion-notify-event", G_CALLBACK(on_pointer), b);
		on_pointer(NULL, NULL, b);
	} else {
		pointer_stays(b);
	}
}

/* Without the page: it's gone, or doesn't answer. */
static void whole_over(Browser *b)
{
	g_clear_handle_id(&b->whole_late, g_source_remove);
	if (window_is_whole(b) && !b->whole_before)
		gtk_window_unfullscreen(GTK_WINDOW(b->window));
	b->whole = NULL;
	whole_look(b);
}

static gboolean whole_late(gpointer data)
{
	Browser *b = data;
	b->whole_late = 0;
	whole_over(b);
	return G_SOURCE_REMOVE;
}

/* With the page: WebKit leaves the whole screen on Escape, and has no other way for a program to ask. */
static void whole_leave(Browser *b)
{
	GdkWindow *w = b->whole ? gtk_widget_get_window(GTK_WIDGET(b->whole)) : NULL;
	if (!w || b->whole_late)
		return;
	b->whole_late = g_timeout_add_seconds(PAGE_LEAVES, whole_late, b);
	for (int up = 0; up < 2; up++) {
		GdkEvent *ev = gdk_event_new(up ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
		ev->key.window = g_object_ref(w);
		ev->key.time = gtk_get_current_event_time();
		ev->key.keyval = GDK_KEY_Escape;
		gdk_event_set_device(ev, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_window_get_display(w))));
		gtk_widget_event(GTK_WIDGET(b->whole), ev);
		gdk_event_free(ev);
	}
}

static gboolean on_whole(WebKitWebView *v, Browser *b)
{
	g_clear_handle_id(&b->whole_late, g_source_remove);
	b->whole = v;
	b->whole_before = window_is_whole(b);
	whole_look(b);
	return FALSE;
}

static gboolean on_whole_left(WebKitWebView *v, Browser *b)
{
	if (b->whole && b->whole != v)
		return FALSE;
	g_clear_handle_id(&b->whole_late, g_source_remove);
	b->whole = NULL;
	if (b->whole_before || !window_is_whole(b))
		whole_look(b);         /* (the window stays as it is; otherwise when it's small again) */
	return FALSE;
}

static gboolean on_window_state(GtkWidget *w, GdkEventWindowState *ev, Browser *b)
{
	(void)w;
	if (ev->changed_mask & GDK_WINDOW_STATE_FULLSCREEN)
		whole_look(b);
	return FALSE;
}
