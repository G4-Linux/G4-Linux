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
 * With the address gone a page can look like anything, a login window or the desktop. So for the first seconds a notice says whose page
 * it is and how to leave. It's a window of its own above the Browser's: no page can draw over it, move it or end it, and clicks go through it.
 * The name is that of the page that's really there: the address box shows the next one as soon as it's asked for, and a page may ask for
 * any address and stay. The notice isn't see-through: the compositor stands aside for a window as large as the screen, but not with a see-through one
 * above it, and drew the whole screen again for each picture of a film until the notice was gone.
 *
 * Out of it: Escape, Command with F or Ctrl with F, another tab, and the address box's own key. WebKit asks the page, which is the one that
 * leaves; one that doesn't answer has two seconds. A tab that's closed, or whose process has ended, gives the screen back at once. */
#define POINTER_STAYS 3        /* seconds without a move */
#define PAGE_LEAVES 2          /* seconds a page has to leave the whole screen */
#define NOTICE_STAYS 3         /* seconds, from when it's drawn */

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

/* A site by its name, without what an address may have before it ("bank.example@"); a page from the disk by its file's. */
static char *whole_name(const char *uri)
{
	g_autoptr(GUri) u = uri ? g_uri_parse(uri, G_URI_FLAGS_NONE, NULL) : NULL;
	const char *host = u ? g_uri_get_host(u) : NULL, *path = u ? g_uri_get_path(u) : NULL;
	if (u && !strcmp(g_uri_get_scheme(u), "file") && path)
		return g_path_get_basename(path);
	if (!host || !*host)
		return g_strdup("This page");
	return g_uri_get_port(u) > 0 ? g_strdup_printf("%s:%d", host, g_uri_get_port(u)) : g_strdup(host);
}

static void notice_goes(Browser *b)
{
	g_clear_handle_id(&b->notice_tick, g_source_remove);
	g_clear_pointer(&b->whole_notice, gtk_widget_destroy);
}

static gboolean notice_drawn(GtkWidget *w, cairo_t *cr, Browser *b)
{
	(void)w; (void)cr;
	if (!b->notice_seen)
		b->notice_seen = g_get_monotonic_time();
	return FALSE;
}

/* A page's own menus and questions are windows too: it's above them again at once. */
static gboolean notice_stays(gpointer data)
{
	Browser *b = data;
	if (b->notice_seen && g_get_monotonic_time() - b->notice_seen >= NOTICE_STAYS * G_USEC_PER_SEC) {
		b->notice_tick = 0;
		notice_goes(b);
		return G_SOURCE_REMOVE;
	}
	gdk_window_raise(gtk_widget_get_window(b->whole_notice));
	return G_SOURCE_CONTINUE;
}

static void notice_comes(Browser *b)
{
	const char *name = g_object_get_data(G_OBJECT(b->whole), "whole-name");
	GtkWidget *page = GTK_WIDGET(b->window), *w = gtk_window_new(GTK_WINDOW_POPUP), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3), *site = gtk_label_new(name ? name : "This page"), *how = gtk_label_new("Press Escape to leave full screen.");
	GdkRectangle screen;
	int width, height;
	notice_goes(b);
	b->whole_notice = w;
	b->notice_seen = 0;
	gtk_window_set_type_hint(GTK_WINDOW(w), GDK_WINDOW_TYPE_HINT_NOTIFICATION);
	gtk_window_set_transient_for(GTK_WINDOW(w), GTK_WINDOW(b->window));
	gtk_window_set_accept_focus(GTK_WINDOW(w), FALSE);
	gtk_style_context_add_class(gtk_widget_get_style_context(w), "whole-notice");
	gtk_style_context_add_class(gtk_widget_get_style_context(site), "site");
	gtk_label_set_ellipsize(GTK_LABEL(site), PANGO_ELLIPSIZE_START);   /* (whose site it is stands at a name's end) */
	gtk_label_set_max_width_chars(GTK_LABEL(site), 48);
	gtk_container_add(GTK_CONTAINER(box), site);
	gtk_container_add(GTK_CONTAINER(box), how);
	gtk_container_add(GTK_CONTAINER(w), box);
	g_signal_connect_after(w, "draw", G_CALLBACK(notice_drawn), b);
	gtk_widget_show_all(box);
	gdk_monitor_get_geometry(gdk_display_get_monitor_at_window(gtk_widget_get_display(page), gtk_widget_get_window(page)), &screen);
	gtk_window_get_size(GTK_WINDOW(w), &width, &height);
	gtk_window_move(GTK_WINDOW(w), screen.x + (screen.width - width) / 2, screen.y + 36);
	gtk_widget_show(w);
	cairo_region_t *none = cairo_region_create();
	gdk_window_input_shape_combine_region(gtk_widget_get_window(w), none, 0, 0);   /* (GTK sets its own while the window is shown) */
	cairo_region_destroy(none);
	b->notice_tick = g_timeout_add(150, notice_stays, b);
#if ATK_CHECK_VERSION(2, 50, 0)
	g_autofree char *spoken = g_strdup_printf("%s. %s", gtk_label_get_text(GTK_LABEL(site)), gtk_label_get_text(GTK_LABEL(how)));
	g_signal_emit_by_name(gtk_widget_get_accessible(page), "notification", spoken, ATK_LIVE_ASSERTIVE);
#endif
}

/* A page has arrived in a tab. */
static void whole_arrived(WebKitWebView *v, const char *uri, Browser *b)
{
	char *name = whole_name(uri);
	gboolean other = g_strcmp0(name, g_object_get_data(G_OBJECT(v), "whole-name"));
	g_object_set_data_full(G_OBJECT(v), "whole-name", name, g_free);
	if (other && b->bare && v == b->whole)
		notice_comes(b);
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
		notice_comes(b);
	} else {
		notice_goes(b);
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
